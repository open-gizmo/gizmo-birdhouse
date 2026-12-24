#ifndef VISIT_STORE_H
#define VISIT_STORE_H

#include <FS.h>
#include <stddef.h>
#include <stdint.h>
#include "visit_index.h"
#include "visit_files.h"

// The microSD card and what the birdhouse stores on it
struct StorageStatus {
	bool isAvailable; // False without a card, or with a card that couldn't be read
	bool hasSaveFailed; // The last visit couldn't be saved: the card is full of other files, worn out or pulled out
	uint64_t totalBytes;
	uint64_t usedBytes;
	size_t visitCount;
};

// A page of the visits, newest first
struct VisitPage {
	size_t offset; // Position of its first visit in the whole list
	size_t count; // Visits in the page
	size_t total; // Visits on the card
};

// Why a visit couldn't be saved or removed
enum class VisitStoreResult : uint8_t {
	Ok,
	Unavailable, // No card
	NotFound, // No visit with this number
	Busy, // The visits deleted all at once are still being removed
	Failed // The card couldn't be written, or has no room
};

// Mount the microSD card (1-bit mode, so the flash LED stays free) and read the visits on it (the firmware keeps running without a card)
void setupVisitStore();

// The card and its visits
StorageStatus getStorageStatus();

// Whether there is a card to save the visits on (quicker than getStorageStatus)
bool isStorageAvailable();

// Save a visit: its photo, and the small picture it was seen in (optional), making room first by removing the oldest visits
VisitStoreResult saveVisit(const uint8_t *photo, size_t photoSize, const uint8_t *thumbnail, size_t thumbnailSize, uint32_t timestamp, VisitEntry &entry);

// Copy a page of visits into entries, newest first: up to limit of them, after leaving out offset ones, from the newest visit or from the ones older than beforeId (0 for all)
VisitPage copyVisitPage(uint32_t beforeId, size_t offset, size_t limit, VisitEntry *entries);

// Open the photo of a visit, or its small picture (the photo when it has none): nothing is open without the visit, or when the card can't read it
File openVisitFile(uint32_t id, bool isThumbnail);

// Remove a visit, or every visit (quick: the files of every visit are removed later, by purgeDeletedVisits)
VisitStoreResult deleteVisit(uint32_t id);
VisitStoreResult deleteAllVisits();

// Remove some of the files of the visits deleted all at once, if there are any: true when there are more to remove right away (slow: call it from a task that can wait)
bool purgeDeletedVisits();

#endif
