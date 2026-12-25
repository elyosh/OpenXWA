#include "xwa/frontend/frontend_screen.h"
#ifdef XWA_MODERN
#include "xwa_runtime/snapshot/snapshot.h"
#endif

#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/util/memory.h"

#include <stdlib.h>
#include <string.h>

// FUNCTION: XWA 0x541810
void FrontendScreen_SetCallbacks(FrontendScreenUpdateFn updateFn, FrontendScreenExitFn exitFn) {
	FrontendScreenState* state;

	state = &g_frontState.screenStates[g_frontState.screenStackTop];
	state->updateFn = updateFn;
	state = &g_frontState.screenStates[g_frontState.screenStackTop];
	state->exitFn = exitFn;
	g_frontState.frameCounter = -1;
	g_frontState.screenCallbacksDirty = 1;
}

// FUNCTION: XWA 0x541860
int FrontendScreen_QueuePush(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect) {
	g_frontState.pendingScreenUpdateFn = updateFn;
	FrontendDraw_RectCopy(&g_frontState.pendingScreenRect, screenRect);
	return 1;
}

#ifndef XWA_MODERN
/* The port's version is in xwa_runtime/frontend/modal_screen.c. */
// FUNCTION: XWA 0x541890
int FrontendScreen_RunModal(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect) {
	int result;

	FrontendDisplay_UnlockBackBuffer();
	FrontendScreen_PushState(updateFn, screenRect);
	g_frontState.frameCounter = 0;
	memset(&g_frontState.joystickButtonReleased[0], 0, 32);
	memset(&g_frontState.joystickButtonReleased[32], 0, 32);
	if (g_frontState.glyphScratchTtl) {
		--g_frontState.glyphScratchTtl;
	}
	g_frontState.mouseClickLatch.leftClick = 0;
	g_frontState.mouseClickLatch.rightClick = 0;

	while (1) {
		result = FrontendDisplay_RunFrame();
		if (result == 1) {
			break;
		}
		if (result == 2) {
			exit(0);
		}
	}

	Keyboard_FlushCharBuffer();
	FrontendScreen_PopState();
	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	g_frontState.mouseClickLatch.leftClick = 0;
	g_frontState.mouseClickLatch.rightClick = 0;
	return 1;
}
#endif

// FUNCTION: XWA 0x541930
int FrontendScreen_PushState(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect) {
	FrontendRect rect;
	int slot;
	int width;
	int height;
	int wasBackBufferLocked;
	unsigned char* pixels;
	int x;
	int y;

	if (g_frontState.screenStackTop >= FRONTEND_SCREEN_MAX_STACK - 1) {
		return 0;
	}

	slot = g_frontState.screenStackTop;
	g_frontState.screenStates[slot].savedFrameCounter = g_frontState.frameCounter;
	g_frontState.screenStates[slot].savedClipRect.left = g_frontState.clipMinX;
	g_frontState.screenStates[slot].savedClipRect.right = g_frontState.clipMaxX;
	g_frontState.screenStates[slot].savedClipRect.top = g_frontState.clipMinY;
	g_frontState.screenStates[slot].savedClipRect.bottom = g_frontState.clipMaxY;

	if (screenRect != 0) {
		if (screenRect->left < 0) {
			screenRect->left = 0;
		}
		if (screenRect->top < 0) {
			screenRect->top = 0;
		}
		if (screenRect->right >= 640) {
			screenRect->right = 639;
		}
		if (screenRect->bottom >= 480) {
			screenRect->bottom = 479;
		}
		if (screenRect->right < screenRect->left || screenRect->bottom < screenRect->top) {
			return 0;
		}

		FrontendDraw_RectCopy(&g_frontState.screenStates[slot].savedRect, screenRect);
		width = screenRect->right - screenRect->left + 1;
		height = screenRect->bottom - screenRect->top + 1;
		if (g_frontState.displayBpp != 8) {
			if (g_frontState.displayBpp == 16) {
				unsigned short* dst;
				unsigned short* src;

				pixels = (unsigned char*)Mem_Alloc(2 * width * height);
				if (pixels == 0) {
					return 0;
				}

				wasBackBufferLocked = g_frontState.backBufferLocked;
				if (g_frontState.offscreenRestoreEnabled) {
					FrontendDisplay_LockOffscreenSurface();
				} else {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}

				dst = (unsigned short*)pixels;
				src = (unsigned short*)(g_drawSurfacePtr + 2 * screenRect->left +
										screenRect->top * g_frontState.drawSurfacePitch);
				for (y = 0; y < height; ++y) {
					for (x = 0; x < width; ++x) {
						dst[x] = src[x];
					}
					src += g_frontState.drawSurfacePitch >> 1;
					dst += width;
				}

				if (g_frontState.offscreenRestoreEnabled) {
					FrontendDisplay_UnlockOffscreenSurface(1);
				}
				if (!wasBackBufferLocked) {
					FrontendDisplay_UnlockBackBuffer();
				}
			}
		} else {
			unsigned char* dst;
			unsigned char* src;

			pixels = (unsigned char*)Mem_Alloc(width * height);
			if (pixels == 0) {
				return 0;
			}

			wasBackBufferLocked = g_frontState.backBufferLocked;
			if (g_frontState.offscreenRestoreEnabled) {
				FrontendDisplay_LockOffscreenSurface();
			} else {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}

			dst = pixels;
			src = g_drawSurfacePtr + screenRect->left + screenRect->top * g_frontState.drawSurfacePitch;
			for (y = 0; y < height; ++y) {
				memcpy(dst, src, width);
				src += g_frontState.drawSurfacePitch;
				dst += width;
			}

			if (g_frontState.offscreenRestoreEnabled) {
				FrontendDisplay_UnlockOffscreenSurface(1);
			}
			if (!wasBackBufferLocked) {
				FrontendDisplay_UnlockBackBuffer();
			}
		}

#ifdef XWA_MODERN
		/* Remaster: the engine saved this region of the persistent
		 * surface before the new screen paints over it. */
		XwaSnapshot_EmitSurfaceEvent(XWA_SURFACE_EVENT_SCREEN_PUSH_SAVE, screenRect->left, screenRect->top,
									 screenRect->right, screenRect->bottom);
#endif
		g_frontState.screenStates[slot].savedImage.width = width;
		g_frontState.screenStates[slot].savedImage.height = height;
		g_frontState.screenStates[slot].savedImage.pixels = pixels;
		if (g_frontState.displayBpp != 8) {
			if (g_frontState.displayBpp == 16) {
				g_frontState.screenStates[slot].savedImage.pixelCount = 2 * width * height;
				g_frontState.screenStates[slot].savedImage.isCompressed = 0;
			}
		} else {
			g_frontState.screenStates[slot].savedImage.pixelCount = width * height;
			g_frontState.screenStates[slot].savedImage.isCompressed = 0;
			FrontImage_CompressRLE(&g_frontState.screenStates[slot].savedImage);
		}

		if (g_frontState.offscreenRestoreEnabled) {
			FrontendDisplay_SaveBackBuffer();
		}
		FrontendDisplay_SetScreenClipRect640x480(screenRect);
	} else {
		g_frontState.screenStates[slot].savedImage.width = 0;
		g_frontState.screenStates[slot].savedImage.height = 0;
		g_frontState.screenStates[slot].savedImage.pixels = 0;
		g_frontState.screenStates[slot].savedImage.pixelCount = 0;
		FrontendDraw_RectAssign(&rect, 0, 0, 639, 479);
		FrontendDisplay_SetScreenClipRect640x480(&rect);
	}

	++g_frontState.screenStackTop;
	g_frontState.screenStates[g_frontState.screenStackTop].updateFn = updateFn;
	g_frontState.frameCounter = -1;
	return 1;
}

// FUNCTION: XWA 0x541CB0
void FrontendScreen_PopState(void) {
	FrontendScreenState* states = g_frontState.screenStates;
	int newStackTop = g_frontState.screenStackTop;
	FrontendRect fullRect;

	if (newStackTop == 0) {
		return;
	}

	--newStackTop;
	FrontendDraw_RectAssign(&fullRect, 0, 0, 640, 480);
	FrontendDisplay_SetScreenClipRect640x480(&fullRect);

	if (states[newStackTop].savedImage.pixelCount > 0) {
#ifdef XWA_MODERN
		/* Remaster: both bpp branches below restore the saved region of the
		   persistent surface. They copy raw pixels or call BlitOpaque, which
		   the snapshot can't record as draws, so one event covers the whole
		   pop. */
		XwaSnapshot_EmitSurfaceEvent(XWA_SURFACE_EVENT_SCREEN_POP_RESTORE, states[newStackTop].savedRect.left,
									 states[newStackTop].savedRect.top, states[newStackTop].savedRect.right,
									 states[newStackTop].savedRect.bottom);
#endif
		if (g_frontState.displayBpp != 8) {
			if (g_frontState.displayBpp == 16) {
				int x;
				int width;
				int height;
				int rows;
				int wasBackBufferLocked;
				unsigned short* source;
				unsigned char* destRow;

				wasBackBufferLocked = g_frontState.backBufferLocked;
				if (g_frontState.offscreenRestoreEnabled) {
					FrontendDisplay_LockOffscreenSurface();
				} else {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}

				height = g_frontState.screenStates[newStackTop].savedImage.height;
				width = g_frontState.screenStates[newStackTop].savedImage.width;
				source = (unsigned short*)g_frontState.screenStates[newStackTop].savedImage.pixels;
				destRow =
					g_drawSurfacePtr +
					g_frontState.screenStates[newStackTop].savedRect.top * g_frontState.drawSurfacePitch +
					g_frontState.screenStates[newStackTop].savedRect.left * 2;
				if (height > 0) {
					rows = height;
					do {
						if (width > 0) {
							unsigned short* dst = (unsigned short*)destRow;
							const unsigned short* src = source;

							x = width;
							while (x--) {
								*dst++ = *src++;
							}
						}
						destRow += g_frontState.drawSurfacePitch;
						source += width;
						--rows;
					} while (rows != 0);
				}

				if (g_frontState.offscreenRestoreEnabled) {
					FrontendDisplay_UnlockOffscreenSurface(1);
				}
				if (!wasBackBufferLocked) {
					FrontendDisplay_UnlockBackBuffer();
				}
			}
		} else {
			int wasBackBufferLocked;

			wasBackBufferLocked = g_frontState.backBufferLocked;
			if (g_frontState.offscreenRestoreEnabled) {
				FrontendDisplay_LockOffscreenSurface();
			} else {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
			FrontImage_BlitOpaque(&g_frontState.screenStates[newStackTop].savedImage,
								  g_frontState.screenStates[newStackTop].savedRect.left,
								  g_frontState.screenStates[newStackTop].savedRect.top);
			if (g_frontState.offscreenRestoreEnabled) {
				FrontendDisplay_UnlockOffscreenSurface(1);
			}
			if (!wasBackBufferLocked) {
				FrontendDisplay_UnlockBackBuffer();
			}
		}

		Mem_Free(states[newStackTop].savedImage.pixels);
		states[newStackTop].savedImage.pixels = 0;
	}

	FrontendDisplay_SetScreenClipRect640x480(&states[newStackTop].savedClipRect);
	g_frontState.screenStackTop = newStackTop;
	g_frontState.frameCounter = states[newStackTop].savedFrameCounter;
}
