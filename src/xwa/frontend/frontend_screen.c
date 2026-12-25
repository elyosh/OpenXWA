#include "xwa/frontend/frontend_screen.h"
#ifdef XWA_MODERN
#include "xwa_runtime/frontend/frontend_screens.h"
#include "xwa_runtime/snapshot/snapshot.h"
#endif

#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/util/memory.h"

#include <string.h>

int g_modalScreenActive;
int g_modalScreenDepth;
FrontendScreenModalStatus g_modalScreenStatus = FRONTEND_SCREEN_MODAL_INACTIVE;
static int g_frontendScreenRunFrameActive;
static FrontendScreenModalCleanupFn g_modalScreenCleanupFns[FRONTEND_SCREEN_MAX_STACK];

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

/* State-machine replacement for the setup portion of original
   FrontendScreen_RunModal @ 0x541890. */
int FrontendScreen_BeginModalWithCleanup(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect,
										 FrontendScreenModalCleanupFn cleanupFn) {
	if (g_modalScreenDepth >= FRONTEND_SCREEN_MAX_STACK) {
		return 0;
	}

	FrontendDisplay_UnlockBackBuffer();
	if (!FrontendScreen_PushState(updateFn, screenRect)) {
		g_modalScreenStatus = FRONTEND_SCREEN_MODAL_FAILED;
		return 0;
	}

	g_frontState.frameCounter = g_frontendScreenRunFrameActive ? -1 : 0;
	memset(g_frontState.joystickButtonReleased, 0, sizeof(g_frontState.joystickButtonReleased));
	if (g_frontState.glyphScratchTtl) {
		--g_frontState.glyphScratchTtl;
	}
	FrontendMouse_ClearClicks();
	g_modalScreenCleanupFns[g_modalScreenDepth] = cleanupFn;
	++g_modalScreenDepth;
	g_modalScreenActive = 1;
	g_modalScreenStatus = FRONTEND_SCREEN_MODAL_RUNNING;
	return 1;
}

int FrontendScreen_BeginModal(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect) {
	return FrontendScreen_BeginModalWithCleanup(updateFn, screenRect, 0);
}

/* State-machine replacement for the per-frame FrontendDisplay_RunFrame @ 0x53FD00
   calls inside original FrontendScreen_RunModal @ 0x541890. */
FrontendScreenModalStatus FrontendScreen_TickModal(void) {
	int result;

	if (!g_modalScreenActive) {
		return FRONTEND_SCREEN_MODAL_INACTIVE;
	}

	if (g_modalScreenStatus != FRONTEND_SCREEN_MODAL_RUNNING) {
		return g_modalScreenStatus;
	}

	result = FrontendScreen_RunFrame();
	if (result == 1) {
		g_modalScreenStatus = FRONTEND_SCREEN_MODAL_DONE;
	} else if (result == 2) {
		g_modalScreenStatus = FRONTEND_SCREEN_MODAL_QUIT;
	}

	return g_modalScreenStatus;
}

/* State-machine replacement for the cleanup portion of original
   FrontendScreen_RunModal @ 0x541890. */
void FrontendScreen_EndModal(void) {
	FrontendScreenModalCleanupFn cleanupFn;

	if (!g_modalScreenActive) {
		return;
	}

	cleanupFn = 0;
	if (g_modalScreenDepth > 0) {
		--g_modalScreenDepth;
		cleanupFn = g_modalScreenCleanupFns[g_modalScreenDepth];
		g_modalScreenCleanupFns[g_modalScreenDepth] = 0;
	}

	Keyboard_FlushCharBuffer();
	FrontendScreen_PopState();
	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	FrontendMouse_ClearClicks();
	if (cleanupFn) {
		cleanupFn();
	}

	if (g_modalScreenDepth > 0) {
		g_modalScreenActive = 1;
		g_modalScreenStatus = FRONTEND_SCREEN_MODAL_RUNNING;
	} else {
		g_modalScreenActive = 0;
		g_modalScreenStatus = FRONTEND_SCREEN_MODAL_INACTIVE;
	}
}

int FrontendScreen_IsModalActive(void) { return g_modalScreenDepth > 0; }

FrontendScreenModalStatus FrontendScreen_GetModalStatus(void) { return g_modalScreenStatus; }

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

/* Reimplements the retained screen update/cursor slice shared by original
   FrontendDisplay_RunMainLoop @ 0x53E760 and FrontendDisplay_RunFrame @ 0x53FD00.
   Aeron/XwaFrontendTask own the original Win32 message pump, frame throttle,
   keyboard-state refresh, presentation, and legacy CD-audio boundary work. */
int FrontendScreen_RunFrame(void) {
	FrontendScreenState* state;
	FrontendScreenExitFn exitFn;
	int result;

	state = &g_frontState.screenStates[g_frontState.screenStackTop];
	if (state->updateFn == 0) {
		return 0;
	}

	g_frontState.cursorLabelText[0] = 0;
	if (g_frontState.glyphScratchTtl) {
		memset(g_frontState.glyphScratchBuffer, 0, sizeof(g_frontState.glyphScratchBuffer));
	}

	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	if (g_drawSurfacePtr == 0) {
		return 0;
	}

	exitFn = state->exitFn;
	g_frontendScreenRunFrameActive = 1;
#ifdef XWA_MODERN
	/* Records the screen that runs this tick, since its layout is the frontend
	   frame's layout, and counts the frame. */
	XwaFrontendScreens_NoteRun();
#endif
	result = state->updateFn(g_frontState.frameCounter);
#ifdef XWA_MODERN
	XwaFrontendScreens_NoteDrawn();
#endif
	if (g_frontState.screenCallbacksDirty == 1 || result == 1) {
		g_frontState.screenCallbacksDirty = 0;
		if (exitFn != 0) {
			exitFn(g_frontState.frameCounter);
		}
	}
	g_frontendScreenRunFrameActive = 0;

	FrontendDisplay_UnlockBackBuffer();
	FrontendDisplay_ClearReactivatedFlag();

	if (g_frontState.pendingScreenUpdateFn != 0) {
		FrontendScreen_PushState(g_frontState.pendingScreenUpdateFn, &g_frontState.pendingScreenRect);
		g_frontState.pendingScreenUpdateFn = 0;
	}

	if (g_frontState.cursorVisible == 1) {
		FrontendCursor_Draw();
	}

	memset(g_frontState.joystickButtonReleased, 0, sizeof(g_frontState.joystickButtonReleased));
	++g_frontState.frameCounter;
	if (g_frontState.glyphScratchTtl) {
		--g_frontState.glyphScratchTtl;
	}
	memset(&g_frontState.mouseClickLatch, 0, sizeof(g_frontState.mouseClickLatch));
	return result;
}
