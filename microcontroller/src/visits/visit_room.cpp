#include "visit_room.h"

// Remove the oldest visits until a new one fits
bool makeRoomForVisit(VisitIndex &visitIndex, uint64_t visitBytes, const VisitCard &card) {
	const uint64_t neededBytes = visitBytes + BLOCK_BYTES;
	size_t removedCount = 0;
	size_t refusedCount = 0; // Visits the card refused to remove: they stay in the list, as its oldest ones
	for (;;) {
		// Never remove a visit when the card doesn't say how much is free
		uint64_t freeBytes = 0;
		if (!card.readFreeBytes(freeBytes)) {
			return false;
		}

		// Stop once the visit fits, and leaves the spare room free (or can't: the visits don't take that much, or enough were removed for now)
		const uint64_t reachableBytes = freeBytes + visitIndex.getTotalBytes();
		const bool isFitting = !visitIndex.isFull() && freeBytes >= neededBytes;
		const bool canMakeSpare = reachableBytes >= neededBytes + SPARE_BYTES && removedCount < MAX_SPARE_REMOVALS;
		if (isFitting && (freeBytes >= neededBytes + SPARE_BYTES || !canMakeSpare)) {
			return true;
		}

		// Give up when removing every visit wouldn't be enough, or when the card keeps refusing
		if (reachableBytes < neededBytes || refusedCount >= visitIndex.count() || refusedCount >= MAX_REFUSED_REMOVALS) {
			return isFitting;
		}

		// Remove the oldest visit the card hasn't refused to remove, and forget it once its photo is gone
		const VisitEntry oldest = visitIndex.getOldest(refusedCount);
		if (card.removeVisit(oldest)) {
			visitIndex.remove(oldest.id);
			removedCount++;
		} else {
			refusedCount++;
		}
	}
}
