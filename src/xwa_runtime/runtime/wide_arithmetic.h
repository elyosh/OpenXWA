#ifndef XWA_RUNTIME_RUNTIME_WIDE_ARITHMETIC_H
#define XWA_RUNTIME_RUNTIME_WIDE_ARITHMETIC_H

/* Wide arithmetic used by the recovered code. The original wrote these as inline
 * assembly helpers and VC5 inlined them at every use, so they have no address in
 * the executable. They live here, outside src/xwa, because every function defined
 * there must have an original address.
 *
 * Each helper has a C form for native builds and the original assembly for the
 * matching build. Do not add one without finding its instruction sequence in the
 * executable. */

#include <stdint.h>

/* a * b >> 15, with a 64-bit product. */
static inline int Math_MulQ15(int a, int b) {
#ifdef XWA_MODERN
	return (int)(((int64_t)a * b) >> 15);
#else
	__asm {
		push edx
		mov eax, a
		imul b
		shrd eax, edx, 15
		mov a, eax
		pop edx
	}
	return a;
#endif
}

/* Dot product. Each 64-bit product is shifted before the sum. */
static inline int Math_Dot3Q15(int leftX, int leftY, int leftZ, int rightX, int rightY, int rightZ) {
#ifdef XWA_MODERN
	return Math_MulQ15(leftX, rightX) + Math_MulQ15(leftY, rightY) + Math_MulQ15(leftZ, rightZ);
#else
	__asm {
		mov eax, leftX
		imul rightX
		shrd eax, edx, 15
		mov ebx, eax
		mov eax, leftY
		imul rightY
		shrd eax, edx, 15
		add ebx, eax
		mov eax, leftZ
		imul rightZ
		shrd eax, edx, 15
		add eax, ebx
		mov leftX, eax
	}
	return leftX;
#endif
}

#ifdef XWA_MODERN
/* The limits the original applies to a wrapped 32-bit Q30 sum before the shift. */
static inline int Math_ClampQ30ToQ15(uint32_t sum) {
	int32_t value = (int32_t)sum;

	if (value >= 0x40000000) {
		value = 0x3FFFFFFF;
	}
	if (value <= -0x40000000) {
		value = -0x3FFF0000;
	}
	return value >> 15;
}
#endif

/* Dot product with 32-bit wrapping products. The sum is clamped, then shifted. */
static inline int Math_Dot3Q15Wrapped(int leftX, int leftY, int leftZ, int rightX, int rightY, int rightZ) {
#ifdef XWA_MODERN
	return Math_ClampQ30ToQ15((uint32_t)leftX * (uint32_t)rightX + (uint32_t)leftY * (uint32_t)rightY +
							  (uint32_t)leftZ * (uint32_t)rightZ);
#else
	__asm {
		mov eax, leftX
		mov ebx, leftY
		mov ecx, leftZ
		imul eax, rightX
		imul ebx, rightY
		imul ecx, rightZ
		add eax, ebx
		add eax, ecx
		cmp eax, 40000000h
		jl dot3WrappedPositiveOk
		mov eax, 3fffffffh
	dot3WrappedPositiveOk:
		cmp eax, 0c0000000h
		jg dot3WrappedNegativeOk
		mov eax, 0c0010000h
	dot3WrappedNegativeOk:
		sar eax, 15
		mov leftX, eax
	}
	return leftX;
#endif
}

/* One term of a rotation matrix around an axis (Rodrigues' formula), for a
 * rotation whose cosine is zero or positive. */
static inline int Math_RodriguesTermNonnegativeCos(int axisA_Q15, int axisB_Q15, int oneMinusCos_Q15,
												   int crossTerm_Q15) {
#ifdef XWA_MODERN
	int32_t product = (int32_t)((uint32_t)axisA_Q15 * (uint32_t)axisB_Q15);

	return Math_ClampQ30ToQ15((uint32_t)(product >> 15) * (uint32_t)oneMinusCos_Q15 +
							  ((uint32_t)crossTerm_Q15 << 15));
#else
	__asm {
		mov eax, axisA_Q15
		imul eax, axisB_Q15
		sar eax, 15
		imul eax, oneMinusCos_Q15
		mov edx, crossTerm_Q15
		shl edx, 15
		add eax, edx
		cmp eax, 40000000h
		jl rodriguesNonnegativePositiveOk
		mov eax, 3fffffffh
	rodriguesNonnegativePositiveOk:
		cmp eax, 0c0000000h
		jg rodriguesNonnegativeNegativeOk
		mov eax, 0c0010000h
	rodriguesNonnegativeNegativeOk:
		sar eax, 15
		mov axisA_Q15, eax
	}
	return axisA_Q15;
#endif
}

/* The same term for a negative cosine. 1 - cos is then above 1 and does not fit in
 * Q15, so the formula uses |cos| and adds the product once more. */
static inline int Math_RodriguesTermNegativeCos(int axisA_Q15, int axisB_Q15, int absCos_Q15,
												int crossTerm_Q15) {
#ifdef XWA_MODERN
	int32_t product = (int32_t)((uint32_t)axisA_Q15 * (uint32_t)axisB_Q15);

	return Math_ClampQ30ToQ15((uint32_t)(product >> 15) * (uint32_t)absCos_Q15 + (uint32_t)product +
							  ((uint32_t)crossTerm_Q15 << 15));
#else
	__asm {
		mov eax, axisA_Q15
		imul eax, axisB_Q15
		mov ebx, eax
		sar eax, 15
		imul eax, absCos_Q15
		mov edx, crossTerm_Q15
		shl edx, 15
		add eax, ebx
		add eax, edx
		cmp eax, 40000000h
		jl rodriguesNegativePositiveOk
		mov eax, 3fffffffh
	rodriguesNegativePositiveOk:
		cmp eax, 0c0000000h
		jg rodriguesNegativeNegativeOk
		mov eax, 0c0010000h
	rodriguesNegativeNegativeOk:
		sar eax, 15
		mov axisA_Q15, eax
	}
	return axisA_Q15;
#endif
}

/* a * b / divisor with a 64-bit product. The result is 0x7FFFFFFF when the quotient
 * does not fit in 32 bits, or when the divisor is zero. */
static inline int Math_MulDivU32(int a, int b, int divisor) {
#ifdef XWA_MODERN
	uint64_t product = (uint64_t)(uint32_t)a * (uint32_t)b;

	if ((uint32_t)(product >> 32) >= (uint32_t)divisor) {
		return 0x7fffffff;
	}
	return (int)(uint32_t)(product / (uint32_t)divisor);
#else
	__asm {
		mov eax, a
		mul b
		cmp edx, divisor
		jnb short mulDivOverflow
		div divisor
		jmp short mulDivDone
	mulDivOverflow:
		mov eax, 7fffffffh
	mulDivDone:
		mov a, eax
	}
	return a;
#endif
}

/* Defined in renderer.c. */
extern uint8_t perspShift;
extern int g_projScaleHalfInt;

/* Perspective projection: ((value << perspShift) + g_projScaleHalfInt) / z with a 64-bit numerator.
 * The result is 0x7FFFFF00 when the quotient does not fit in 32 bits. */
static inline int Math_ProjectDivSaturated(int value, int z) {
#ifdef XWA_MODERN
	uint64_t numerator = ((uint64_t)(uint32_t)value << (perspShift & 0x1f)) + (uint32_t)g_projScaleHalfInt;

	if ((uint32_t)(numerator >> 32) >= (uint32_t)z) {
		return 0x7fffff00;
	}
	return (int)(uint32_t)(numerator / (uint32_t)z);
#else
	__asm {
		mov eax, value
		mov cl, perspShift
		xor edx, edx
		shld edx, eax, cl
		shl eax, cl
		add eax, g_projScaleHalfInt
		adc edx, 0
		cmp edx, z
		jb short projectDivide
		mov eax, 0x7fffff00
		jmp short projectDone
	projectDivide:
		div z
	projectDone:
		mov value, eax
	}
	return value;
#endif
}

/* ((value << 8) + 128) / divisor with a 64-bit numerator. The result is 0x7FFFFF00 when the quotient does
 * not fit in 32 bits. */
static inline int Math_RatioQ8Saturated(int value, int divisor) {
#ifdef XWA_MODERN
	uint64_t numerator = ((uint64_t)(uint32_t)value << 8) + 128;

	if ((uint32_t)(numerator >> 32) >= (uint32_t)divisor) {
		return 0x7fffff00;
	}
	return (int)(uint32_t)(numerator / (uint32_t)divisor);
#else
	__asm {
		mov eax, value
		xor edx, edx
		shld edx, eax, 8
		shl eax, 8
		add eax, 0x80
		adc edx, 0
		cmp edx, divisor
		jb short ratioDivide
		mov eax, 0x7fffff00
		jmp short ratioDone
	ratioDivide:
		div divisor
	ratioDone:
		mov value, eax
	}
	return value;
#endif
}

#endif /* XWA_RUNTIME_RUNTIME_WIDE_ARITHMETIC_H */
