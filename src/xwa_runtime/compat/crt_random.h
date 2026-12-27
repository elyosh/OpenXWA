#ifndef XWA_RUNTIME_COMPAT_CRT_RANDOM_H
#define XWA_RUNTIME_COMPAT_CRT_RANDOM_H

/* rand() and srand() of the original's C library. The functions of the
 * systems' libraries give other numbers for the same seed, but each computer
 * of a multiplayer game builds the skirmish mission with them, and all must
 * build the same one. Recovered files that call them include this header. */

#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

/* srand @ 0x59BEA0 */
void XwaCrtRandom_Seed(unsigned int seed);
/* rand @ 0x59BEB0: 0 to 32767. */
int XwaCrtRandom_Next(void);

#ifdef __cplusplus
}
#endif

#define srand XwaCrtRandom_Seed
#define rand XwaCrtRandom_Next

#endif
