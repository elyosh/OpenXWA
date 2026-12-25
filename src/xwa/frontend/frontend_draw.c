// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_draw.h"
#ifdef XWA_MODERN
#include "xwa_runtime/snapshot/snapshot.h"
#endif

#include <string.h>

#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_state.h"

// GLOBAL: XWA 0x9F60D4
unsigned char* g_drawSurfacePtr = 0;
// GLOBAL: XWA 0x7830A8
int g_savedDrawSurfacePitch = 0;

// FUNCTION: XWA 0x558C90
void FrontendDraw_RectAssign(FrontendRect* rc, int left, int top, int right, int bottom) {
	rc->left = left;
	rc->top = top;
	rc->right = right;
	rc->bottom = bottom;
}

// FUNCTION: XWA 0x558CB0
void FrontendDraw_RectCopy(FrontendRect* dst, const FrontendRect* src) {
	dst->left = src->left;
	dst->top = src->top;
	dst->right = src->right;
	dst->bottom = src->bottom;
}

// FUNCTION: XWA 0x558CD0
void FrontendDraw_RectOffsetXY(FrontendRect* rect, int dx, int dy) {
	rect->left += dx;
	rect->right += dx;
	rect->top += dy;
	rect->bottom += dy;
}

// FUNCTION: XWA 0x558CF0
void FrontendDraw_RectInsetXY(FrontendRect* rect, int dx, int dy) {
	rect->left += dx;
	rect->right -= dx;
	rect->top += dy;
	rect->bottom -= dy;
}

// FUNCTION: XWA 0x558D10
int FrontendDraw_RectClipToBounds(FrontendRect* rect) {
	int left;
	int clipMinX;
	int result;
	int right;
	int clipMaxX;
	int top;
	int clipMinY;
	int clipMaxY;

	left = rect->left;
	clipMinX = g_frontState.clipMinX;
	result = 0;
	if (rect->left < g_frontState.clipMinX) {
		right = rect->right;
		left = g_frontState.clipMinX;
		rect->left = g_frontState.clipMinX;
		if (right < clipMinX) {
			rect->right = clipMinX - 1;
		}
		result = 1;
	}

	clipMaxX = g_frontState.clipMaxX;
	if (rect->right > g_frontState.clipMaxX) {
		rect->right = g_frontState.clipMaxX;
		if (left > clipMaxX) {
			rect->left = clipMaxX + 1;
		}
		result |= 4u;
	}

	top = rect->top;
	clipMinY = g_frontState.clipMinY;
	if (top < g_frontState.clipMinY) {
		top = g_frontState.clipMinY;
		rect->top = g_frontState.clipMinY;
		if (rect->bottom < clipMinY) {
			rect->bottom = top - 1;
		}
		result |= 2u;
	}

	clipMaxY = g_frontState.clipMaxY;
	if (rect->bottom > g_frontState.clipMaxY) {
		rect->bottom = g_frontState.clipMaxY;
		if (top > clipMaxY) {
			rect->top = clipMaxY + 1;
		}
		return result | 8;
	}

	return result;
}

// FUNCTION: XWA 0x5592E0
int FrontendDraw_PointInRect(FrontendRect* rect, int x, int y) {
	return x >= rect->left && x <= rect->right && y >= rect->top && y <= rect->bottom;
}

// FUNCTION: XWA 0x5593B0
int FrontendDraw_ForceFullScreenPresent(void) {
	g_frontState.dirtyRectOverflow = 1;
	return 1;
}

// FUNCTION: XWA 0x559310
int FrontendDraw_AddDirtyRect(FrontendRect* rect) {
	FrontendRect dst;

	if ((unsigned int)g_frontState.dirtyRectCount >= FRONTEND_DRAW_MAX_DIRTY_RECTS) {
		g_frontState.dirtyRectOverflow = 1;
		return 0;
	}

	FrontendDraw_RectCopy(&dst, rect);
	FrontendDraw_RectClipToBounds(&dst);
	++dst.right;
	++dst.bottom;
	dst.left &= 0xfffffffe;
	++dst.right;
	dst.right &= 0xfffffffe;
	dst.top &= 0xfffffffe;
	++dst.bottom;
	dst.bottom &= 0xfffffffe;
	FrontendDraw_RectCopy(&g_frontState.dirtyRects[g_frontState.dirtyRectCount], &dst);
	++g_frontState.dirtyRectCount;
	return 1;
}

// FUNCTION: XWA 0x5420D0
int FrontendDraw_BeginExternalSurface(unsigned char* pixels, int pitch) {
#ifdef XWA_MODERN
	/* The snapshot records the 2D draws that follow against the scratch surface
	   (for example the source of the briefing map), not the screen. */
	XwaSnapshot_SetEmitTarget(XWA_EMIT_TARGET_EXTERNAL);
#endif
	FrontendDisplay_UnlockBackBuffer();
	g_drawSurfacePtr = pixels;
	g_savedDrawSurfacePitch = g_frontState.drawSurfacePitch;
	g_frontState.drawSurfacePitch = pitch;
	return 1;
}

// FUNCTION: XWA 0x542100
int FrontendDraw_EndExternalSurface(void) {
#ifdef XWA_MODERN
	XwaSnapshot_SetEmitTarget(XWA_EMIT_TARGET_MAIN);
#endif
	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	g_frontState.drawSurfacePitch = g_savedDrawSurfacePitch;
	return 1;
}

// FUNCTION: XWA 0x543490
void FrontendDraw_HorizontalLineClipped(int x0, int x1, int y, int color) {
	int pixelShift;
	unsigned char* row;
	unsigned char* dst;
	int count;
	int wordCount;

#ifdef XWA_MODERN
	XwaSnapshot_EmitPaint(XWA_PAINT_HLINE, x0, y, x1, y, 0, 0, (uint32_t)color);
#endif

	pixelShift = g_frontState.displayBpp >> 4;
	if (y < g_frontState.clipMinY || y > g_frontState.clipMaxY) {
		return;
	}

	if (x0 <= x1) {
		if (x1 > g_frontState.clipMaxX) {
			x1 = g_frontState.clipMaxX;
			if (x1 < x0) {
				return;
			}
		}

		if (x0 < g_frontState.clipMinX) {
			x0 = g_frontState.clipMinX;
			if (x1 < x0) {
				return;
			}
		}

		row = &g_drawSurfacePtr[g_frontState.drawSurfacePitch * y];
		dst = &row[x0 << pixelShift];
		switch (pixelShift) {
			case 0:
				count = x1;
				count -= x0;
				goto fillBytes;

			case 1:
				count = x1 - x0 + 1;
				color = (unsigned short)color;
				if (count <= 0) {
					return;
				}

				wordCount = count;
				do {
					dst[0] = (unsigned char)color;
					dst[1] = (unsigned char)(color >> 8);
					dst += 2;
					--wordCount;
				} while (wordCount);
		}
		return;
	}

	if (x1 < g_frontState.clipMinX) {
		x1 = g_frontState.clipMinX;
		if (x1 >= x0) {
			return;
		}
	}

	if (x0 > g_frontState.clipMaxX) {
		x0 = g_frontState.clipMaxX;
	}

	if (x1 >= x0) {
		return;
	}

	row = &g_drawSurfacePtr[g_frontState.drawSurfacePitch * y];
	dst = &row[x1 << pixelShift];
	switch (pixelShift) {
		case 0:
			count = x0;
			count -= x1;
			goto fillBytes;

		case 1:
			count = x0 - x1 + 1;
			color = (unsigned short)color;
			if (count <= 0) {
				return;
			}

			wordCount = count;
			do {
				dst[0] = (unsigned char)color;
				dst[1] = (unsigned char)(color >> 8);
				dst += 2;
				--wordCount;
			} while (wordCount);
	}
	return;

fillBytes:
	++count;
	color = (unsigned short)color;
	memset(dst, color, count);
}

// FUNCTION: XWA 0x5435E0
void FrontendDraw_VerticalLineClipped(int y0, int y1, int x, int color) {
	int pixelShift;
	unsigned char* dst;
	int count;
	int startY;
	int endY;

#ifdef XWA_MODERN
	XwaSnapshot_EmitPaint(XWA_PAINT_VLINE, x, y0, x, y1, 0, 0, (uint32_t)color);
#endif

	if (x < g_frontState.clipMinX || x > g_frontState.clipMaxX) {
		return;
	}

	startY = y0;
	endY = y1;
	pixelShift = g_frontState.displayBpp >> 4;
	if (startY <= endY) {
		if (endY > g_frontState.clipMaxY) {
			endY = g_frontState.clipMaxY;
			if (startY > endY) {
				return;
			}
		}

		if (startY < g_frontState.clipMinY) {
			startY = g_frontState.clipMinY;
			if (startY > endY) {
				return;
			}
		}

		dst = &g_drawSurfacePtr[g_frontState.drawSurfacePitch * startY + (x << pixelShift)];
		switch (pixelShift) {
			case 0:
				if (startY > endY) {
					return;
				}

				count = endY - startY + 1;
				do {
					*dst = (unsigned char)color;
					dst += g_frontState.drawSurfacePitch;
					--count;
				} while (count);
				return;

			case 1:
				if (startY > endY) {
					return;
				}

				count = endY - startY + 1;
				do {
					*(unsigned short*)dst = (unsigned short)color;
					dst += 2 * (g_frontState.drawSurfacePitch >> 1);
					--count;
				} while (count);
				return;
		}
		return;
	}

	if (endY < g_frontState.clipMinY) {
		endY = g_frontState.clipMinY;
		if (startY <= endY) {
			return;
		}
	}

	if (startY > g_frontState.clipMaxY) {
		startY = g_frontState.clipMaxY;
		if (startY <= endY) {
			return;
		}
	}

	dst = &g_drawSurfacePtr[g_frontState.drawSurfacePitch * endY + (x << pixelShift)];
	switch (pixelShift) {
		case 0:
			if (endY > startY) {
				return;
			}

			count = startY - endY + 1;
			do {
				*dst = (unsigned char)color;
				dst += g_frontState.drawSurfacePitch;
				--count;
			} while (count);
			return;

		case 1:
			if (endY > startY) {
				return;
			}

			count = startY - endY + 1;
			do {
				*(unsigned short*)dst = (unsigned short)color;
				dst += 2 * (g_frontState.drawSurfacePitch >> 1);
				--count;
			} while (count);
			return;
	}
}

// FUNCTION: XWA 0x542C90
void FrontendDraw_Line(int x0, int y0, int x1, int y1, int color) {
	unsigned char clipped;
	int error;
	int pixelShift;
	int step;
	int frac;
	int rows;
	int run;
	int i;
	unsigned char* dst;

#ifdef XWA_MODERN
	XwaSnapshot_EmitPaint(XWA_PAINT_LINE, x0, y0, x1, y1, 0, 0, (uint32_t)color);
#endif

	/* Positions along the line are in 1/4096 of a pixel. */
	error = 2048;
	clipped = 0;
	if (y0 == y1) {
		FrontendDraw_HorizontalLineClipped(x0, x1, y0, color);
		return;
	}
	if (x0 == x1) {
		FrontendDraw_VerticalLineClipped(y0, y1, x0, color);
		return;
	}

	pixelShift = g_frontState.displayBpp >> 4;
	if (y1 > y0 && x0 < x1) {
		step = ((x1 - x0 + 1) << 12) / (y1 - y0 + 1);
		if (x0 < g_frontState.clipMinX) {
			y0 += ((g_frontState.clipMinX - x0) << 12) / step;
			x0 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y0 < g_frontState.clipMinY) {
			x0 += (step * (g_frontState.clipMinY - y0)) >> 12;
			y0 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (x1 > g_frontState.clipMaxX) {
			y1 += ((g_frontState.clipMaxX - x1) << 12) / step;
			x1 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y1 > g_frontState.clipMaxY) {
			x1 -= (step * (y1 - g_frontState.clipMaxY)) >> 12;
			y1 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (clipped) {
			if (x1 < x0 || y1 < y0) {
				return;
			}
			step = ((x1 - x0 + 1) << 12) / (y1 - y0 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y0 * g_frontState.drawSurfacePitch + (x0 << pixelShift);
		step >>= 12;
		rows = y1 - y0 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						break;

					case 0:
						memset(dst, color, run);
						break;
				}
				dst += (run << pixelShift) + g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst += g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	} else if (y1 > y0 && x1 < x0) {
		step = ((x0 - x1 + 1) << 12) / (y1 - y0 + 1);
		if (x0 > g_frontState.clipMaxX) {
			y0 += ((x0 - g_frontState.clipMaxX) << 12) / step;
			x0 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y0 < g_frontState.clipMinY) {
			x0 -= (step * (g_frontState.clipMinY - y0)) >> 12;
			y0 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (x1 < g_frontState.clipMinX) {
			y1 += ((x1 - g_frontState.clipMinX) << 12) / step;
			x1 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y1 > g_frontState.clipMaxY) {
			x1 += (step * (y1 - g_frontState.clipMaxY)) >> 12;
			y1 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (clipped) {
			if (x0 < x1 || y1 < y0) {
				return;
			}
			step = ((x0 - x1 + 1) << 12) / (y1 - y0 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y1 * g_frontState.drawSurfacePitch + (x1 << pixelShift);
		step >>= 12;
		rows = y1 - y0 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						break;

					case 0:
						memset(dst, color, run);
						break;
				}
				dst += (run << pixelShift) - g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst -= g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	} else if (y1 < y0 && x0 < x1) {
		step = ((x1 - x0 + 1) << 12) / (y0 - y1 + 1);
		if (x0 < g_frontState.clipMinX) {
			y0 += ((x0 - g_frontState.clipMinX) << 12) / step;
			x0 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y0 > g_frontState.clipMaxY) {
			x0 += (step * (y0 - g_frontState.clipMaxY)) >> 12;
			y0 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (x1 > g_frontState.clipMaxX) {
			y1 += ((x1 - g_frontState.clipMaxX) << 12) / step;
			x1 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y1 < g_frontState.clipMinY) {
			x1 -= (step * (g_frontState.clipMinY - y1)) >> 12;
			y1 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (clipped) {
			if (x1 < x0 || y0 < y1) {
				return;
			}
			step = ((x1 - x0 + 1) << 12) / (y0 - y1 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y0 * g_frontState.drawSurfacePitch + (x0 << pixelShift);
		step >>= 12;
		rows = y0 - y1 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						break;

					case 0:
						memset(dst, color, run);
						break;
				}
				dst += (run << pixelShift) - g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst -= g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	} else {
		step = ((x0 - x1 + 1) << 12) / (y0 - y1 + 1);
		if (x0 > g_frontState.clipMaxX) {
			y0 += ((g_frontState.clipMaxX - x0) << 12) / step;
			x0 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y0 > g_frontState.clipMaxY) {
			x0 -= (step * (y0 - g_frontState.clipMaxY)) >> 12;
			y0 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (x1 < g_frontState.clipMinX) {
			y1 += ((g_frontState.clipMinX - x1) << 12) / step;
			x1 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y1 < g_frontState.clipMinY) {
			x1 += (step * (g_frontState.clipMinY - y1)) >> 12;
			y1 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (clipped) {
			if (x0 < x1 || y0 < y1) {
				return;
			}
			step = ((x0 - x1 + 1) << 12) / (y0 - y1 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y1 * g_frontState.drawSurfacePitch + (x1 << pixelShift);
		step >>= 12;
		rows = y0 - y1 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						break;

					case 0:
						memset(dst, color, run);
						break;
				}
				dst += (run << pixelShift) + g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst += g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	}
}

// FUNCTION: XWA 0x542120
void FrontendDraw_LineAntialiased(int x0, int y0, int x1, int y1, unsigned int color) {
	unsigned char clipped;
	int error;
	int pixelShift;
	int step;
	int frac;
	int rows;
	int run;
	int i;
	unsigned char* dst;

#ifdef XWA_MODERN
	XwaSnapshot_EmitPaint(XWA_PAINT_LINE_AA, x0, y0, x1, y1, 0, 0, color);
#endif

	/* Positions along the line are in 1/4096 of a pixel. */
	error = 2048;
	clipped = 0;
	if (y0 == y1) {
		FrontendDraw_HorizontalLineClipped(x0, x1, y0, (int)color);
		return;
	}
	if (x0 == x1) {
		FrontendDraw_VerticalLineClipped(y0, y1, x0, (int)color);
		return;
	}

	pixelShift = g_frontState.displayBpp >> 4;
	if (y1 > y0 && x0 < x1) {
		step = ((x1 - x0 + 1) << 12) / (y1 - y0 + 1);
		if (x0 < g_frontState.clipMinX) {
			y0 += ((g_frontState.clipMinX - x0) << 12) / step;
			x0 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y0 < g_frontState.clipMinY) {
			x0 += (step * (g_frontState.clipMinY - y0)) >> 12;
			y0 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (x1 > g_frontState.clipMaxX) {
			y1 += ((g_frontState.clipMaxX - x1) << 12) / step;
			x1 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y1 > g_frontState.clipMaxY) {
			x1 -= (step * (y1 - g_frontState.clipMaxY)) >> 12;
			y1 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (clipped) {
			if (x1 < x0 || y1 < y0) {
				return;
			}
			step = ((x1 - x0 + 1) << 12) / (y1 - y0 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y0 * g_frontState.drawSurfacePitch + (x0 << pixelShift);
		step >>= 12;
		rows = y1 - y0 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x7befu));
						}
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x7befu));
						}
						break;

					case 0:
						memset(dst, (int)color, run);
						break;
				}
				dst += (run << pixelShift) + g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x7befu));
						}
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst += g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	} else if (y1 > y0 && x1 < x0) {
		step = ((x0 - x1 + 1) << 12) / (y1 - y0 + 1);
		if (x0 > g_frontState.clipMaxX) {
			y0 += ((x0 - g_frontState.clipMaxX) << 12) / step;
			x0 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y0 < g_frontState.clipMinY) {
			x0 -= (step * (g_frontState.clipMinY - y0)) >> 12;
			y0 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (x1 < g_frontState.clipMinX) {
			y1 += ((x1 - g_frontState.clipMinX) << 12) / step;
			x1 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y1 > g_frontState.clipMaxY) {
			x1 += (step * (y1 - g_frontState.clipMaxY)) >> 12;
			y1 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (clipped) {
			if (x0 < x1 || y1 < y0) {
				return;
			}
			step = ((x0 - x1 + 1) << 12) / (y1 - y0 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y1 * g_frontState.drawSurfacePitch + (x1 << pixelShift);
		step >>= 12;
		rows = y1 - y0 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x7befu));
						}
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x7befu));
						}
						break;

					case 0:
						memset(dst, (int)color, run);
						break;
				}
				dst += (run << pixelShift) - g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x7befu));
						}
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst -= g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	} else if (y1 < y0 && x0 < x1) {
		step = ((x1 - x0 + 1) << 12) / (y0 - y1 + 1);
		if (x0 < g_frontState.clipMinX) {
			y0 += ((x0 - g_frontState.clipMinX) << 12) / step;
			x0 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y0 > g_frontState.clipMaxY) {
			x0 += (step * (y0 - g_frontState.clipMaxY)) >> 12;
			y0 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (x1 > g_frontState.clipMaxX) {
			y1 += ((x1 - g_frontState.clipMaxX) << 12) / step;
			x1 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y1 < g_frontState.clipMinY) {
			x1 -= (step * (g_frontState.clipMinY - y1)) >> 12;
			y1 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (clipped) {
			if (x1 < x0 || y0 < y1) {
				return;
			}
			step = ((x1 - x0 + 1) << 12) / (y0 - y1 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y0 * g_frontState.drawSurfacePitch + (x0 << pixelShift);
		step >>= 12;
		rows = y0 - y1 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x7befu));
						}
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x7befu));
						}
						break;

					case 0:
						memset(dst, (int)color, run);
						break;
				}
				dst += (run << pixelShift) - g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x7befu));
						}
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst -= g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	} else {
		step = ((x0 - x1 + 1) << 12) / (y0 - y1 + 1);
		if (x0 > g_frontState.clipMaxX) {
			y0 += ((g_frontState.clipMaxX - x0) << 12) / step;
			x0 = g_frontState.clipMaxX;
			clipped = 1;
		}
		if (y0 > g_frontState.clipMaxY) {
			x0 -= (step * (y0 - g_frontState.clipMaxY)) >> 12;
			y0 = g_frontState.clipMaxY;
			clipped = 1;
		}
		if (x1 < g_frontState.clipMinX) {
			y1 += ((g_frontState.clipMinX - x1) << 12) / step;
			x1 = g_frontState.clipMinX;
			clipped = 1;
		}
		if (y1 < g_frontState.clipMinY) {
			x1 += (step * (g_frontState.clipMinY - y1)) >> 12;
			y1 = g_frontState.clipMinY;
			clipped = 1;
		}
		if (clipped) {
			if (x0 < x1 || y0 < y1) {
				return;
			}
			step = ((x0 - x1 + 1) << 12) / (y0 - y1 + 1);
		}
		frac = step & 0xfff;
		dst = g_drawSurfacePtr + y1 * g_frontState.drawSurfacePitch + (x1 << pixelShift);
		step >>= 12;
		rows = y0 - y1 + 1;
		if (step != 0) {
			while (rows > 0) {
				run = step;
				error += frac;
				if (error >= 4096) {
					++run;
					error -= 4096;
				}
				switch (pixelShift) {
					case 1:
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst - 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst - 2) >> 1) & 0x7befu));
						}
						for (i = 0; i < run; ++i) {
							((unsigned short*)dst)[i] = (unsigned short)color;
						}
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2 * run) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2 * run) >> 1) & 0x7befu));
						}
						break;

					case 0:
						memset(dst, (int)color, run);
						break;
				}
				dst += (run << pixelShift) + g_frontState.drawSurfacePitch;
				--rows;
			}
		} else {
			while (rows > 0) {
				switch (pixelShift) {
					case 1:
						*(unsigned short*)dst = (unsigned short)color;
						if (g_frontState.pixelFormat555) {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x3defu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x3defu));
						} else {
							*(unsigned short*)(dst + 2) =
								(unsigned short)(((color >> 1) & 0x7befu) +
												 ((*(unsigned short*)(dst + 2) >> 1) & 0x7befu));
						}
						break;

					case 0:
						*dst = (unsigned char)color;
						break;
				}
				error += frac;
				if (error >= 4096) {
					error -= 4096;
					dst += pixelShift + 1;
				}
				dst += g_frontState.drawSurfacePitch;
				--rows;
			}
		}
	}
}

// FUNCTION: XWA 0x558D90
void FrontendDraw_FillRectTranslucent(FrontendRect* rect, int dx, int dy, unsigned int color) {
	FrontendRect dst;
	int width;
	int pitch;
	int bottomEnd;
	int rows;
	int col;
	unsigned int halfColor;
	unsigned int blend;
	unsigned char* ptr;
	unsigned char* pixel;

#ifdef XWA_MODERN
	XwaSnapshot_EmitPaint(XWA_PAINT_FILL_TRANSLUCENT, rect->left, rect->top, rect->right, rect->bottom, dx,
						  dy, color);
#endif

	if (rect->right > rect->left && rect->bottom > rect->top) {
		FrontendDraw_RectCopy(&dst, rect);
		FrontendDraw_RectOffsetXY(&dst, dx, dy);
		if (dst.left <= 640 && dst.right >= 0 && dst.top <= 480 && dst.bottom >= 0) {
			FrontendDraw_RectClipToBounds(&dst);
			bottomEnd = dst.bottom + 1;
			width = dst.right - dst.left + 1;
			pitch = g_frontState.drawSurfacePitch;
			if (g_frontState.displayBpp != 8) {
				if (g_frontState.displayBpp == 16) {
					ptr = &g_drawSurfacePtr[2 * dst.left + dst.top * pitch];
					if (g_frontState.pixelFormat555) {
						halfColor = (color >> 1) & 0x3defu;
						if (dst.top < bottomEnd) {
							rows = bottomEnd - dst.top;
							do {
								if (width > 0) {
									pixel = ptr;
									col = width;
									do {
										blend = ((*(unsigned short*)pixel >> 1) & 0x3defu) + halfColor;
										*(unsigned short*)pixel = (unsigned short)blend;
										pixel += 2;
										--col;
									} while (col);
								}
								ptr += 2 * (pitch >> 1);
								--rows;
							} while (rows);
						}
					} else {
						halfColor = (color >> 1) & 0x7befu;
						if (dst.top < bottomEnd) {
							rows = bottomEnd - dst.top;
							do {
								if (width > 0) {
									pixel = ptr;
									col = width;
									do {
										blend = ((*(unsigned short*)pixel >> 1) & 0x7befu) + halfColor;
										*(unsigned short*)pixel = (unsigned short)blend;
										pixel += 2;
										--col;
									} while (col);
								}
								ptr += 2 * (pitch >> 1);
								--rows;
							} while (rows);
						}
					}
				}
			} else {
				ptr = &g_drawSurfacePtr[dst.left + dst.top * pitch];
				if (dst.top < bottomEnd) {
					rows = bottomEnd - dst.top;
					do {
						memset(ptr, (int)color, width);
						ptr += pitch;
						--rows;
					} while (rows);
				}
			}
		}
	}
}

// FUNCTION: XWA 0x5590D0
void FrontendDraw_RectOutline(FrontendRect* rect, int dx, int dy, int color) {
	FrontendRect original;
	FrontendRect dst;
	int drawTopEdge;
	int drawBottomEdge;
	int drawLeftEdge;
	int drawRightEdge;
	int width;
	int pitch;
	unsigned char* ptr;
	int y;
	int i;

#ifdef XWA_MODERN
	XwaSnapshot_EmitPaint(XWA_PAINT_RECT_OUTLINE, rect->left, rect->top, rect->right, rect->bottom, dx, dy,
						  (uint32_t)color);
#endif

	drawTopEdge = 1;
	drawBottomEdge = 1;
	drawLeftEdge = 1;
	drawRightEdge = 1;
	if (rect->right > rect->left && rect->bottom > rect->top) {
		FrontendDraw_RectCopy(&dst, rect);
		FrontendDraw_RectOffsetXY(&dst, dx, dy);
		if (dst.left <= 640 && dst.right >= 0 && dst.top <= 480 && dst.bottom >= 0) {
			FrontendDraw_RectCopy(&original, &dst);
			FrontendDraw_RectClipToBounds(&dst);
			if (dst.left != original.left) {
				drawLeftEdge = 0;
			}
			if (dst.right != original.right) {
				drawRightEdge = 0;
			}
			if (dst.top != original.top) {
				drawTopEdge = 0;
			}
			if (dst.bottom != original.bottom) {
				drawBottomEdge = 0;
			}
			width = dst.right - dst.left + 1;
			pitch = g_frontState.drawSurfacePitch;
			switch (g_frontState.displayBpp) {
				case 16:
					ptr = g_drawSurfacePtr + dst.top * pitch + 2 * dst.left;
					if (drawTopEdge) {
						for (i = 0; i < width; ++i) {
							((unsigned short*)ptr)[i] = (unsigned short)color;
						}
						ptr += pitch;
					}
					for (y = dst.top + 1; y < dst.bottom; ++y) {
						if (drawLeftEdge) {
							*(unsigned short*)ptr = (unsigned short)color;
						}
						if (drawRightEdge) {
							((unsigned short*)ptr)[width - 1] = (unsigned short)color;
						}
						ptr += pitch;
					}
					if (drawBottomEdge) {
						for (i = 0; i < width; ++i) {
							((unsigned short*)ptr)[i] = (unsigned short)color;
						}
					}
					break;

				case 8:
					ptr = g_drawSurfacePtr + dst.top * pitch + dst.left;
					if (drawTopEdge) {
						memset(ptr, color, width);
						ptr += pitch;
					}
					for (y = dst.top + 1; y < dst.bottom; ++y) {
						if (drawLeftEdge) {
							*ptr = (unsigned char)color;
						}
						if (drawRightEdge) {
							ptr[width - 1] = (unsigned char)color;
						}
						ptr += pitch;
					}
					if (drawBottomEdge) {
						memset(ptr, color, width);
					}
					break;
			}
		}
	}
}

#ifndef XWA_MODERN
#pragma optimize("y", off)
#endif
// FUNCTION: XWA 0x558F60
void FrontendDraw_Rect(FrontendRect* rect, int dx, int dy, int color, int filled) {
	FrontendRect dst;

	if (!filled) {
		FrontendDraw_RectOutline(rect, dx, dy, color);
		return;
	}

#ifdef XWA_MODERN
	/* Only a filled rectangle is recorded here. An outline is recorded by
	   FrontendDraw_RectOutline, called above. */
	XwaSnapshot_EmitPaint(XWA_PAINT_FILL_RECT, rect->left, rect->top, rect->right, rect->bottom, dx, dy,
						  (uint32_t)color);
#endif
	if (rect->right > rect->left && rect->bottom > rect->top) {
		FrontendDraw_RectCopy(&dst, rect);
		FrontendDraw_RectOffsetXY(&dst, dx, dy);
		if (dst.left <= 640 && dst.right >= 0 && dst.top <= 480 && dst.bottom >= 0) {
			int bottomEnd;
			int width;
			int pitch;

			FrontendDraw_RectClipToBounds(&dst);
			bottomEnd = dst.bottom + 1;
			width = dst.right - dst.left + 1;
			pitch = g_frontState.drawSurfacePitch;
			if (g_frontState.displayBpp != 8) {
				if (g_frontState.displayBpp == 16) {
					unsigned char* ptr;

					ptr = &g_drawSurfacePtr[2 * dst.left + dst.top * g_frontState.drawSurfacePitch];
					if (dst.top < bottomEnd) {
						int rows;
						int i;

						rows = bottomEnd - dst.top;
						do {
							for (i = 0; i < width; ++i) {
								((unsigned short*)ptr)[i] = (unsigned short)color;
							}
							ptr += pitch;
							--rows;
						} while (rows);
					}
				}
			} else {
				unsigned char* ptr;

				ptr = &g_drawSurfacePtr[dst.left + dst.top * pitch];
				if (dst.top < bottomEnd) {
					int rows;

					rows = bottomEnd - dst.top;
					do {
						memset(ptr, color, (size_t)width);
						ptr += pitch;
						--rows;
					} while (rows);
				}
			}
		}
	}
}
#ifndef XWA_MODERN
#pragma optimize("y", on)
#endif
