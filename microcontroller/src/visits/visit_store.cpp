#include "visit_store.h"
#include <Arduino.h>
#include <SD_MMC.h>
#include <atomic>
#include <ff.h>
#include <freertos/semphr.h>
#include "visit_room.h"
#include "../storage/storage.h"
#include "../serial/serial.h"

namespace {
	// Mount point of the card in the file system of the ESP32, and its drive in FatFs (the only one)
	constexpr const char *MOUNT_POINT = "/sdcard";
	constexpr const char *FATFS_DRIVE = "0:";

	// Files open at the same time: a browser reads six pictures at once, another phone may be reading too, and the detection writes a photo meanwhile (past the limit a picture isn't sent, or a visit isn't saved, and the default of 5 is short of one browser)
	constexpr uint8_t MAX_OPEN_FILES = 10;

	// Read buffer of a picture sent to a browser (above 4 KB it goes in the PSRAM, so many pictures at once leave the internal memory to the Wi-Fi)
	constexpr size_t READ_BUFFER_SIZE = 8192;

	// Files of the visits deleted all at once removed in one go, so the detection keeps watching between two goes
	constexpr size_t PURGE_BATCH_SIZE = 20;

	// Longest path of any file in the folders of the visits (one put there by hand can have any name)
	constexpr size_t ANY_PATH_SIZE = 300;

	// Visits on the card (in PSRAM: the list is 12 KB), and the lock that guards it and the writes to the card
	VisitIndex *visitIndex = nullptr;
	SemaphoreHandle_t storeLock = nullptr;
	bool isCardAvailable = false;
	std::atomic<bool> hasDeletedVisits(false); // Files of visits deleted all at once are still on the card
	std::atomic<bool> hasSaveFailed(false); // The last visit couldn't be saved

	// Hold the store for the time of a block
	class StoreLock {
	public:
		StoreLock() {
			xSemaphoreTake(storeLock, portMAX_DELAY);
		}
		~StoreLock() {
			xSemaphoreGive(storeLock);
		}
	};

	// Read the free bytes on the card (false when the card can't be read: both sizes are 0 then, which isn't a full card)
	bool readFreeBytes(uint64_t &freeBytes) {
		const uint64_t totalBytes = SD_MMC.totalBytes();
		if (totalBytes == 0) {
			return false;
		}
		const uint64_t usedBytes = SD_MMC.usedBytes();
		freeBytes = totalBytes > usedBytes ? totalBytes - usedBytes : 0;
		return true;
	}

	// Go through a folder of the card, calling visitFile(name, size, isFolder) until it returns false (straight from FatFs: the file API opens each file it lists, which looks for it again from the start of the folder, and takes about a minute with 1000 visits)
	template <typename FileVisitor>
	bool listFolder(const char *folderName, FileVisitor visitFile) {
		char drivePath[VISIT_PATH_SIZE];
		snprintf(drivePath, sizeof(drivePath), "%s%s", FATFS_DRIVE, folderName);
		FF_DIR folder = {};
		if (f_opendir(&folder, drivePath) != FR_OK) {
			return false;
		}

		// Read every entry (an empty name is the end of the folder)
		FILINFO file = {};
		while (f_readdir(&folder, &file) == FR_OK && file.fname[0] != '\0') {
			if (!visitFile(file.fname, static_cast<uint32_t>(file.fsize), (file.fattrib & AM_DIR) != 0)) {
				break;
			}
		}
		f_closedir(&folder);
		return true;
	}

	// Remove the files of a visit (the small picture may be missing)
	bool removeVisitFiles(const VisitEntry &entry) {
		char path[VISIT_PATH_SIZE];
		bool isRemoved = formatVisitPath(path, sizeof(path), entry.id, entry.timestamp, false) && SD_MMC.remove(path);
		if (formatVisitPath(path, sizeof(path), entry.id, entry.timestamp, true) && SD_MMC.exists(path)) {
			SD_MMC.remove(path);
		}
		return isRemoved;
	}

	// Remove the files of an old visit, to make room for a new one
	bool removeOldVisit(const VisitEntry &entry) {
		const bool isRemoved = removeVisitFiles(entry);
		printLogfln(isRemoved ? "Removed visit %lu to make room" : "Failed to remove visit %lu to make room", static_cast<unsigned long>(entry.id));
		return isRemoved;
	}

	// Write a file, removing it when it couldn't be written whole
	bool writeFile(const char *path, const uint8_t *data, size_t size) {
		File file = SD_MMC.open(path, FILE_WRITE);
		if (!file) {
			return false;
		}

		// Write it, and flush it before checking its size (the last bytes wait in a buffer, and closing the file doesn't say whether they fit)
		const size_t written = file.write(data, size);
		file.flush();
		const bool isWhole = written == size && file.size() == size;
		file.close();
		if (!isWhole) {
			SD_MMC.remove(path);
		}
		return isWhole;
	}

	// Read the visits in the photos folder into the list
	void loadVisits() {
		size_t leftOutCount = 0;
		listFolder(VISITS_FOLDER, [&leftOutCount](const char *name, uint32_t sizeBytes, bool isFolder) {
			// The other files and folders are left alone
			uint32_t id = 0;
			uint32_t timestamp = 0;
			if (isFolder || !parseVisitFileName(name, id, timestamp)) {
				return true;
			}

			// Remove the empty photo of a visit cut short by a power loss
			const VisitEntry entry = { id, timestamp, sizeBytes };
			if (sizeBytes == 0) {
				removeVisitFiles(entry);
				return true;
			}

			// Add every other photo
			if (!visitIndex->addNewest(entry)) {
				leftOutCount++;
			}
			return true;
		});

		// Say how many were found (beyond the limit, the oldest ones are left out of the list)
		printLogfln("Visits on the card: %u", static_cast<unsigned>(visitIndex->count()));
		if (leftOutCount > 0) {
			printLogfln("Visits left out of the list: %u", static_cast<unsigned>(leftOutCount));
		}
	}

	// Write the photo and the small picture of a visit, making room first, and add it to the list (held by the caller)
	bool writeVisit(const uint8_t *photo, size_t photoSize, const uint8_t *thumbnail, size_t thumbnailSize, uint32_t timestamp, VisitEntry &entry) {
		// Make room: the list has a limit, and the card must keep some space free
		if (!makeRoomForVisit(*visitIndex, photoSize + thumbnailSize, { readFreeBytes, removeOldVisit })) {
			printLogln("No room for the visit on the card");
			return false;
		}

		// Write the photo under the next number (kept in the flash, so a deleted number is never given again)
		const uint32_t id = visitIndex->getNextId(getLastVisitId());
		char path[VISIT_PATH_SIZE];
		if (!formatVisitPath(path, sizeof(path), id, timestamp, false) || !writeFile(path, photo, photoSize)) {
			printLogln("Failed to write the visit photo");
			return false;
		}
		saveLastVisitId(id);

		// Write the small picture (without it, the web app shows the photo instead)
		if (thumbnail != nullptr && thumbnailSize > 0 && formatVisitPath(path, sizeof(path), id, timestamp, true)) {
			writeFile(path, thumbnail, thumbnailSize);
		}

		// Add the visit to the list
		entry = { id, timestamp, static_cast<uint32_t>(photoSize) };
		visitIndex->add(entry);
		return true;
	}

	// Remove the visit files of a deleted folder, up to a limit, and move the rest to the folder that took its place (true once the folder is gone)
	bool purgeFolder(const char *deletedFolder, const char *newFolder, size_t &remainingCount) {
		char path[ANY_PATH_SIZE];
		char keptPath[ANY_PATH_SIZE];
		listFolder(deletedFolder, [&](const char *name, uint32_t, bool isFolder) {
			// Keep a file or folder that isn't a visit: it isn't the birdhouse's to delete, and the deleted folder can't go while it's there
			uint32_t id = 0;
			uint32_t timestamp = 0;
			snprintf(path, sizeof(path), "%s/%s", deletedFolder, name);
			if (strcmp(path, DELETED_THUMBNAILS_FOLDER) == 0) {
				return true; // Still there when the card refused to remove a small picture
			}
			if (isFolder || !parseVisitFileName(name, id, timestamp)) {
				snprintf(keptPath, sizeof(keptPath), "%s/%s", newFolder, name);
				SD_MMC.rename(path, keptPath);
				return true;
			}

			// Remove a visit file, unless the limit is reached (a file the card refuses to remove, like a read-only one, doesn't count, or a few of them would hide the others)
			if (remainingCount == 0) {
				return false;
			}
			if (SD_MMC.remove(path)) {
				remainingCount--;
			}
			return true;
		});

		// Remove the folder (the card refuses while something is still in it)
		return SD_MMC.rmdir(deletedFolder) || !SD_MMC.exists(deletedFolder);
	}
}

// Mount the microSD card and read the visits on it
void setupVisitStore() {
	storeLock = xSemaphoreCreateMutex();
	visitIndex = new VisitIndex();

	// Mount the card in 1-bit mode: the 4-bit mode also takes GPIO4, the flash LED, which would light up with every write (never formatted, at the usual speed)
	if (!SD_MMC.begin(MOUNT_POINT, true, false, BOARD_MAX_SDMMC_FREQ, MAX_OPEN_FILES)) {
		printLogln("No microSD card: the visits won't be saved");
		return;
	}
	if (SD_MMC.cardType() == CARD_NONE) {
		printLogln("No microSD card: the visits won't be saved");
		SD_MMC.end();
		return;
	}

	// Create the folders of the visits
	if (!SD_MMC.exists(VISITS_FOLDER) && !SD_MMC.mkdir(VISITS_FOLDER)) {
		printLogln("Failed to create the visits folder on the card");
		return;
	}
	if (!SD_MMC.exists(THUMBNAILS_FOLDER)) {
		SD_MMC.mkdir(THUMBNAILS_FOLDER);
	}

	// Read the visits already on the card (and finish removing the ones deleted before a restart)
	isCardAvailable = true;
	hasDeletedVisits = SD_MMC.exists(DELETED_VISITS_FOLDER);
	printLogfln("microSD card: %llu MB", SD_MMC.totalBytes() / (1024 * 1024));
	loadVisits();
}

// The card and its visits
StorageStatus getStorageStatus() {
	StoreLock lock;
	if (!isCardAvailable) {
		return { false, false, 0, 0, 0 };
	}
	return { true, hasSaveFailed, SD_MMC.totalBytes(), SD_MMC.usedBytes(), visitIndex->count() };
}

// Whether there is a card to save the visits on (set once at boot)
bool isStorageAvailable() {
	return isCardAvailable;
}

// Save a visit
VisitStoreResult saveVisit(const uint8_t *photo, size_t photoSize, const uint8_t *thumbnail, size_t thumbnailSize, uint32_t timestamp, VisitEntry &entry) {
	StoreLock lock;
	if (!isCardAvailable) {
		return VisitStoreResult::Unavailable;
	}

	// Write it, and remember whether the card took it (so the web app can say that something is wrong with the card)
	const bool isSaved = writeVisit(photo, photoSize, thumbnail, thumbnailSize, timestamp, entry);
	hasSaveFailed = !isSaved;
	return isSaved ? VisitStoreResult::Ok : VisitStoreResult::Failed;
}

// Copy a page of visits, newest first
VisitPage copyVisitPage(uint32_t beforeId, size_t offset, size_t limit, VisitEntry *entries) {
	StoreLock lock;
	if (!isCardAvailable) {
		return { offset, 0, 0 };
	}

	// Start from the newest visit, or after the visit given
	VisitPage page = { offset, 0, visitIndex->count() };
	if (beforeId != 0) {
		page.offset += visitIndex->countFrom(beforeId);
	}

	// Copy the visits
	for (size_t position = page.offset; position < page.total && page.count < limit; position++) {
		entries[page.count++] = visitIndex->getNewest(position);
	}
	return page;
}

// Open one of the files of a visit
File openVisitFile(uint32_t id, bool isThumbnail) {
	StoreLock lock;
	VisitEntry entry;
	if (!isCardAvailable || !visitIndex->find(id, entry)) {
		return File();
	}

	// Open the small picture, or the photo when the small one is missing or empty (a power loss can leave it so)
	char path[VISIT_PATH_SIZE];
	File file;
	if (isThumbnail && formatVisitPath(path, sizeof(path), entry.id, entry.timestamp, true)) {
		file = SD_MMC.open(path);
	}
	if ((!file || file.size() == 0) && formatVisitPath(path, sizeof(path), entry.id, entry.timestamp, false)) {
		file = SD_MMC.open(path);
	}

	// Return the file, with the buffer it's read through
	if (file) {
		file.setBufferSize(READ_BUFFER_SIZE);
	}
	return file;
}

// Remove a visit
VisitStoreResult deleteVisit(uint32_t id) {
	StoreLock lock;
	if (!isCardAvailable) {
		return VisitStoreResult::Unavailable;
	}
	VisitEntry entry;
	if (!visitIndex->find(id, entry)) {
		return VisitStoreResult::NotFound;
	}

	// Remove its files, then forget it
	if (!removeVisitFiles(entry)) {
		return VisitStoreResult::Failed;
	}
	visitIndex->remove(id);
	return VisitStoreResult::Ok;
}

// Remove every visit: the folder is renamed at once, and its files are removed later by purgeDeletedVisits
VisitStoreResult deleteAllVisits() {
	StoreLock lock;
	if (!isCardAvailable) {
		return VisitStoreResult::Unavailable;
	}

	// Wait for the files of an earlier removal to be gone
	if (hasDeletedVisits) {
		return VisitStoreResult::Busy;
	}

	// Move the folder away, and start a new empty one
	if (!SD_MMC.rename(VISITS_FOLDER, DELETED_VISITS_FOLDER)) {
		return VisitStoreResult::Failed;
	}
	SD_MMC.mkdir(VISITS_FOLDER);
	SD_MMC.mkdir(THUMBNAILS_FOLDER);
	visitIndex->clear();
	hasDeletedVisits = true;
	return VisitStoreResult::Ok;
}

// Remove some of the files of the visits deleted all at once
bool purgeDeletedVisits() {
	if (!isCardAvailable || !hasDeletedVisits) {
		return false;
	}

	// Remove the small pictures, then the photos, up to the limit (the new visits are in another folder, so the store isn't held meanwhile)
	size_t remainingCount = PURGE_BATCH_SIZE;
	purgeFolder(DELETED_THUMBNAILS_FOLDER, THUMBNAILS_FOLDER, remainingCount);
	if (remainingCount > 0 && purgeFolder(DELETED_VISITS_FOLDER, VISITS_FOLDER, remainingCount)) {
		hasDeletedVisits = false;
		printLogln("Deleted visits removed from the card");
		return false;
	}

	// More to do right away, unless the card refused (the limit wasn't reached, but something is still there)
	if (remainingCount == 0) {
		return true;
	}
	printLogln("Some deleted visits are still on the card");
	return false;
}
