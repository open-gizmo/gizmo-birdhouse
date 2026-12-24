#ifndef VISIT_ROOM_H
#define VISIT_ROOM_H

#include <stddef.h>
#include <stdint.h>
#include "visit_index.h"

// Which visits make room for a new one, kept free of hardware headers so the native tests can use it

// Room to leave free on the card after a visit, when the older visits can make it
constexpr uint64_t SPARE_BYTES = 4ULL * 1024 * 1024;

// Extra room a visit takes on the card: its two files fill whole blocks, of up to 64 KB each on the bigger cards
constexpr uint64_t BLOCK_BYTES = 2 * 64 * 1024;

// Most visits removed only to get the spare room back, for one new visit (the web server waits meanwhile: the next visits remove the rest)
constexpr size_t MAX_SPARE_REMOVALS = 20;

// Most visits the card may refuse to remove (protected on a computer, for example) before giving up on it
constexpr size_t MAX_REFUSED_REMOVALS = 5;

// What making room needs from the card
struct VisitCard {
	bool (*readFreeBytes)(uint64_t &freeBytes); // False when the card doesn't say
	bool (*removeVisit)(const VisitEntry &entry); // Remove the files of a visit (false when the card refuses)
};

// Remove the oldest visits until a new one fits, in the list and on the card (false when it can't fit, with no visit removed for nothing: a card that doesn't answer keeps its visits, and so does one filled by other files)
bool makeRoomForVisit(VisitIndex &visitIndex, uint64_t visitBytes, const VisitCard &card);

#endif
