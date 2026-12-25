#include "xwa_runtime/timing/object_movement.h"

#include "xwa/flight/flight.h"
#include "xwa/math/trig2.h"
#include "xwa/util/time.h"

void XwaObjectMovement_ResetFraction(MobileObject* mobj) {
	mobj->moveFractionX = 0;
	mobj->moveFractionY = 0;
	mobj->moveFractionZ = 0;
}

/* Keeps the fraction of an object's per-axis Q15 step. The original
 * integer-only step drops it every frame. That floors every small negative
 * component to -1 while the matching positive one becomes 0, so slow objects
 * drift toward negative world axes (craft sink at low speed) when modern
 * flight simulation uses short steps. */
static int StepQ15(int16_t direction, uint16_t distance, uint16_t* fraction) {
	int64_t moved = (int64_t)direction * distance + *fraction;

	*fraction = (uint16_t)(moved & 0x7fff);
	return (int)(moved >> 15);
}

void XwaObjectMovement_AddForwardMove(MobileObject* mobj, uint16_t distance) {
	trig2_xmovedist += StepQ15(mobj->moveX, distance, &mobj->moveFractionX);
	trig2_ymovedist += StepQ15(mobj->moveY, distance, &mobj->moveFractionY);
	trig2_zmovedist += StepQ15(mobj->moveZ, distance, &mobj->moveFractionZ);
}

/* The original truncates elapsedTicks * unitsPerSecond / 236 on every step,
 * so with short steps slow craft lose most of their movement and docking
 * approaches crawl or stall. Measuring the step against the game clock's
 * position within its 236-tick second keeps the remainder without per-object
 * state: every second still covers exactly unitsPerSecond, whatever the step
 * size. */
int XwaObjectMovement_ForwardDistance(uint16_t speed) {
	uint64_t unitsPerSecond = (4660u * (uint32_t)speed + 128u) >> 8;
	uint64_t start = (uint32_t)g_gameTime % 236u;
	uint64_t end = start + (uint16_t)g_elapsedTicks;

	return (int)(end * unitsPerSecond / 236u - start * unitsPerSecond / 236u);
}
