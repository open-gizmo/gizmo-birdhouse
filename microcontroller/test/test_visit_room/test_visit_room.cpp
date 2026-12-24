#include <unity.h>

#include "visits/visit_room.h"

namespace {
	// A card with some free room, and what it was asked to remove
	uint64_t cardFreeBytes;
	bool isCardReadable;
	uint32_t refusedUpToId; // The card refuses to remove the visits up to this number
	size_t askedCount;

	// The list under test (static: it holds every visit the birdhouse can keep)
	VisitIndex visitIndex;

	// Size of the photo of every visit on the card, and of a new visit
	constexpr uint32_t PHOTO_BYTES = 150000;

	// Room a new visit needs, without and with the spare room
	constexpr uint64_t NEEDED_BYTES = PHOTO_BYTES + BLOCK_BYTES;
	constexpr uint64_t NEEDED_WITH_SPARE_BYTES = NEEDED_BYTES + SPARE_BYTES;

	// Say how much is free, like the card
	bool readFreeBytes(uint64_t &freeBytes) {
		freeBytes = cardFreeBytes;
		return isCardReadable;
	}

	// Remove a visit, like the card
	bool removeVisit(const VisitEntry &entry) {
		askedCount++;
		if (entry.id <= refusedUpToId) {
			return false;
		}
		cardFreeBytes += entry.sizeBytes;
		return true;
	}

	// Put visits on the card, numbered from 1
	void addVisits(uint32_t count) {
		for (uint32_t id = 1; id <= count; id++) {
			visitIndex.add({ id, 1763721600 + id, PHOTO_BYTES });
		}
	}

	// Make room for a visit of the usual size
	bool makeRoom() {
		return makeRoomForVisit(visitIndex, PHOTO_BYTES, { readFreeBytes, removeVisit });
	}
}

// Start each test with an empty card that works
void setUp() {
	visitIndex.clear();
	cardFreeBytes = 1024ULL * 1024 * 1024;
	isCardReadable = true;
	refusedUpToId = 0;
	askedCount = 0;
}

// Nothing to clean up after each test
void tearDown() {}

// A card with room keeps every visit
void test_keeps_every_visit_with_room() {
	addVisits(30);
	TEST_ASSERT_TRUE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(30, visitIndex.count());
}

// A full card loses its oldest visits, and only as many as it takes to leave the spare room
void test_removes_the_oldest_visits_first() {
	addVisits(60);
	cardFreeBytes = NEEDED_WITH_SPARE_BYTES - 2 * PHOTO_BYTES;
	TEST_ASSERT_TRUE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(58, visitIndex.count());
	TEST_ASSERT_EQUAL_UINT32(3, visitIndex.getOldest().id);
}

// A full list makes room too, on a card with plenty of it
void test_makes_room_in_a_full_list() {
	addVisits(MAX_VISITS);
	TEST_ASSERT_TRUE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(MAX_VISITS - 1, visitIndex.count());
	TEST_ASSERT_EQUAL_UINT32(2, visitIndex.getOldest().id);
}

// A card that couldn't say how much was free read as full, and every visit was removed for one new photo
void test_a_card_that_doesnt_answer_keeps_its_visits() {
	addVisits(30);
	isCardReadable = false;
	TEST_ASSERT_FALSE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(30, visitIndex.count());
	TEST_ASSERT_EQUAL_UINT(0, askedCount);
}

// On a card filled by other files, every visit was removed for a spare room they could never make: only the last one was left
void test_a_card_filled_by_other_files_keeps_its_visits() {
	// The visits take less than the spare room: a new one only replaces what it needs
	addVisits(20);
	cardFreeBytes = 0;
	TEST_ASSERT_TRUE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(18, visitIndex.count());

	// Even removing them all wouldn't make room: none is removed
	visitIndex.clear();
	addVisits(1);
	cardFreeBytes = 0;
	askedCount = 0;
	TEST_ASSERT_FALSE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(1, visitIndex.count());
	TEST_ASSERT_EQUAL_UINT(0, askedCount);
}

// A visit the card can't remove (protected on a computer) was forgotten with its photo still there: it stays, and the next ones go
void test_skips_a_visit_the_card_refuses_to_remove() {
	addVisits(MAX_VISITS);
	refusedUpToId = 2;
	TEST_ASSERT_TRUE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(MAX_VISITS - 1, visitIndex.count());
	TEST_ASSERT_EQUAL_UINT32(1, visitIndex.getOldest(0).id);
	TEST_ASSERT_EQUAL_UINT32(2, visitIndex.getOldest(1).id);
	TEST_ASSERT_EQUAL_UINT32(4, visitIndex.getOldest(2).id);
}

// A card that refuses everything (pulled out, worn out) isn't asked about every visit, and none is forgotten
void test_gives_up_on_a_card_that_refuses_everything() {
	addVisits(MAX_VISITS);
	refusedUpToId = MAX_VISITS;
	TEST_ASSERT_FALSE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(MAX_VISITS, visitIndex.count());
	TEST_ASSERT_EQUAL_UINT(MAX_REFUSED_REMOVALS, askedCount);
}

// Getting the spare room back never takes many removals at once, which would hold the web server for too long
void test_gets_the_spare_room_back_a_few_visits_at_a_time() {
	for (uint32_t id = 1; id <= 900; id++) {
		visitIndex.add({ id, 0, 10000 });
	}
	cardFreeBytes = NEEDED_BYTES;
	TEST_ASSERT_TRUE(makeRoom());
	TEST_ASSERT_EQUAL_UINT(900 - MAX_SPARE_REMOVALS, visitIndex.count());
}

// Run the tests
int main() {
	UNITY_BEGIN();
	RUN_TEST(test_keeps_every_visit_with_room);
	RUN_TEST(test_removes_the_oldest_visits_first);
	RUN_TEST(test_makes_room_in_a_full_list);
	RUN_TEST(test_a_card_that_doesnt_answer_keeps_its_visits);
	RUN_TEST(test_a_card_filled_by_other_files_keeps_its_visits);
	RUN_TEST(test_skips_a_visit_the_card_refuses_to_remove);
	RUN_TEST(test_gives_up_on_a_card_that_refuses_everything);
	RUN_TEST(test_gets_the_spare_room_back_a_few_visits_at_a_time);
	return UNITY_END();
}
