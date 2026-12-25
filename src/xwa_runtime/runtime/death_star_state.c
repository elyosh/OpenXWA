#include "xwa_runtime/runtime/death_star_state.h"

#include "xwa/flight/death_star.h"
#include "xwa/flight/film.h"
#include "xwa/util/memory.h"

#include <stddef.h>
#include <string.h>

XwaDeathStarReactorState g_xwaDeathStarReactor;

int XwaDeathStar_ScaleWithRemainder(int value, int elapsedTicks, int divisor, int* remainder) {
	const int numerator = value * elapsedTicks + *remainder;

	*remainder = numerator % divisor;
	return numerator / divisor;
}

/* The records of the original's films. They are the structs of the exe, with
   32-bit addresses. The fields before the addresses have the same offsets in
   the port. */
enum {
	FILM_SETS = 8,
	FILM_SET_SIZE = 0x10,
	FILM_SET_FIELDS = 4,
	FILM_SET_FIELDS_SIZE = 8,
	FILM_SEGMENT_SIZE = 0x70,
	FILM_SEGMENT_CHILDREN = 0x20,
	FILM_RULE_SIZE = 0x20,
	FILM_ADDRESS = 0x1C
};

_Static_assert(offsetof(DeathStarSegmentSet, rules) - offsetof(DeathStarSegmentSet, count) ==
				   FILM_SET_FIELDS_SIZE,
			   "the fields of a segment set must be contiguous");
_Static_assert(offsetof(DeathStarSegmentDef, updateFn) == FILM_ADDRESS,
			   "the fields of a segment must have the offsets of the exe");
_Static_assert(sizeof(((DeathStarSegmentDef*)0)->childObjects) == FILM_SEGMENT_SIZE - FILM_SEGMENT_CHILDREN,
			   "the child objects of a segment must have the size of the exe");
_Static_assert(offsetof(DeathStarSegmentRule, nextSegmentIdx) + sizeof(int16_t) == FILM_ADDRESS,
			   "the fields of a rule must have the offsets of the exe");

/* The entries of each rule table, with the empty last one. */
static const uint8_t s_ruleCounts[FILM_SETS] = { 9, 21, 9, 17, 12, 12, 12, 14 };

void XwaDeathStar_WriteFilmTables(void) {
	uint8_t bytes[FILM_SEGMENT_SIZE];
	int i;
	int j;

	for (i = 0; i < FILM_SETS + 1; ++i) {
		memset(bytes, 0, FILM_SET_SIZE);
		memcpy(bytes + FILM_SET_FIELDS, &g_deathStarSegmentSets[i].count, FILM_SET_FIELDS_SIZE);
		Film_WriteBytesBuffered(bytes, FILM_SET_SIZE);
	}
	for (i = 0; i < FILM_SETS; ++i) {
		for (j = 0; j < g_deathStarSegmentSets[i].count; ++j) {
			const DeathStarSegmentDef* segment = &g_deathStarSegmentSets[i].segments[j];

			memset(bytes, 0, FILM_SEGMENT_SIZE);
			memcpy(bytes, segment, FILM_ADDRESS);
			memcpy(bytes + FILM_SEGMENT_CHILDREN, segment->childObjects, sizeof segment->childObjects);
			Film_WriteBytesBuffered(bytes, FILM_SEGMENT_SIZE);
		}
	}
	for (i = 0; i < FILM_SETS; ++i) {
		for (j = 0; j < s_ruleCounts[i]; ++j) {
			memset(bytes, 0, FILM_RULE_SIZE);
			memcpy(bytes, &g_deathStarSegmentSets[i].rules[j], FILM_ADDRESS);
			Film_WriteBytesBuffered(bytes, FILM_RULE_SIZE);
		}
	}
}

void XwaDeathStar_ReadFilmTables(void) {
	uint8_t bytes[FILM_SEGMENT_SIZE];
	int i;
	int j;

	for (i = 0; i < FILM_SETS + 1; ++i) {
		DeathStarSegmentSet* set = &g_deathStarSegmentSets[i];
		const uint16_t oldCount = set->count;

		if (!Film_ReadBytes(bytes, FILM_SET_SIZE)) {
			return;
		}
		memcpy(&set->count, bytes + FILM_SET_FIELDS, FILM_SET_FIELDS_SIZE);
		if (i < FILM_SETS && set->count != 0 && (set->segments == NULL || set->count != oldCount)) {
			if (set->segments != NULL) {
				Memory_FreeTagged("DSSEGMENT", set->segments);
			}
			set->segments = Memory_AllocTagged("DSSEGMENT", sizeof *set->segments * set->count);
			memset(set->segments, 0, sizeof *set->segments * set->count);
		}
	}
	for (i = 0; i < FILM_SETS; ++i) {
		for (j = 0; j < g_deathStarSegmentSets[i].count; ++j) {
			DeathStarSegmentDef* segment = &g_deathStarSegmentSets[i].segments[j];

			if (!Film_ReadBytes(bytes, FILM_SEGMENT_SIZE)) {
				return;
			}
			memcpy(segment, bytes, FILM_ADDRESS);
			segment->updateFn = NULL;
			memcpy(segment->childObjects, bytes + FILM_SEGMENT_CHILDREN, sizeof segment->childObjects);
		}
	}
	for (i = 0; i < FILM_SETS; ++i) {
		const DeathStarSegmentSet* set = &g_deathStarSegmentSets[i];

		for (j = 0; j < s_ruleCounts[i]; ++j) {
			DeathStarSegmentRule* rule = &set->rules[j];
			int segmentIdx;

			if (!Film_ReadBytes(bytes, FILM_RULE_SIZE)) {
				return;
			}
			/* The rule keeps its own update function, and gives it to its
			   segment, as in DeathStar_BuildSegmentSets. */
			memcpy(rule, bytes, FILM_ADDRESS);
			segmentIdx = rule->segmentIdx < 0 ? rule->segmentIdx + set->count : rule->segmentIdx;
			if (rule->updateFn != NULL && segmentIdx >= 0 && segmentIdx < set->count) {
				set->segments[segmentIdx].updateFn = rule->updateFn;
			}
		}
	}
}
