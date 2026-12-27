#include "xwa_runtime/compat/crt_random.h"

#include <stdint.h>

/* The original has one value per thread. Only the game's thread uses it here. */
static uint32_t g_state = 1;

void XwaCrtRandom_Seed(unsigned int seed) { g_state = seed; }

int XwaCrtRandom_Next(void) {
	g_state = g_state * 214013u + 2531011u;
	return (int)((g_state >> 16) & 0x7fff);
}
