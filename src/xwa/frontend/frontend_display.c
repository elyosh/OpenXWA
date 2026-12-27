// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_display.h"
#ifdef XWA_MODERN
#include "xwa_runtime/snapshot/snapshot.h"
#endif

#include "xwa/assets/model_texture.h"
#include "xwa/audio/cd_audio.h"
#include "xwa/audio/music.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/flight_display.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_file_stream.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/net/net.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/time.h"
#include "xwa/xwa_options.h"
#include "xwa_runtime/compat/win32_api.h"
#ifdef XWA_MODERN
#include "xwa_runtime/runtime/frontend_task.h"
#endif

#include <stdio.h>
#include <string.h>

enum {
	FRONTEND_DISPLAY_WIDTH = 640,
	FRONTEND_DISPLAY_HEIGHT = 480,
	FRONTEND_DISPLAY_COLOR_KEY = 0x2000,
	FRONTEND_DISPLAY_SURFACE_FLAG = AERON_SURFACE_CPU_LOCKABLE | AERON_SURFACE_OFFSCREEN,
};

// GLOBAL: XWA 0x5FFDB0
int g_pixelFormatCode = 565;
// GLOBAL: XWA 0x5FFD9C
int g_flightRenderToFrontend;
// GLOBAL: XWA 0x783008
static int g_frontendDisplaySavedPixelFormat555;
// GLOBAL: XWA 0x603960
const unsigned int g_colorDistLUT[256] = {
	0,     1,     4,     9,     16,    25,    36,    49,    64,    81,    100,   121,   144,   169,   196,
	225,   256,   289,   324,   361,   400,   441,   484,   529,   576,   625,   676,   729,   784,   841,
	900,   961,   1024,  1089,  1156,  1225,  1296,  1369,  1444,  1521,  1600,  1681,  1764,  1849,  1936,
	2025,  2116,  2209,  2304,  2401,  2500,  2601,  2704,  2809,  2916,  3025,  3136,  3249,  3364,  3481,
	3600,  3721,  3844,  3969,  4096,  4225,  4356,  4489,  4624,  4761,  4900,  5041,  5184,  5329,  5476,
	5625,  5776,  5929,  6084,  6241,  6400,  6561,  6724,  6889,  7056,  7225,  7396,  7569,  7744,  7921,
	8100,  8281,  8464,  8649,  8836,  9025,  9216,  9409,  9604,  9801,  10000, 10201, 10404, 10609, 10816,
	11025, 11236, 11449, 11664, 11881, 12100, 12321, 12544, 12769, 12996, 13225, 13456, 13689, 13924, 14161,
	14400, 14641, 14884, 15129, 15376, 15625, 15876, 16129, 16384, 16641, 16900, 17161, 17424, 17689, 17956,
	18225, 18496, 18769, 19044, 19321, 19600, 19881, 20164, 20449, 20736, 21025, 21316, 21609, 21904, 22201,
	22500, 22801, 23104, 23409, 23716, 24025, 24336, 24649, 24964, 25281, 25600, 25921, 26244, 26569, 26896,
	27225, 27556, 27889, 28224, 28561, 28900, 29241, 29584, 29929, 30276, 30625, 30976, 31329, 31684, 32041,
	32400, 32761, 33124, 33489, 33856, 34225, 34596, 34969, 35344, 35721, 36100, 36481, 36864, 37249, 37636,
	38025, 38416, 38809, 39204, 39601, 40000, 40401, 40804, 41209, 41616, 42025, 42436, 42849, 43264, 43681,
	44100, 44521, 44944, 45369, 45796, 46225, 46656, 47089, 47524, 47961, 48400, 48841, 49284, 49729, 50176,
	50625, 51076, 51529, 51984, 52441, 52900, 53361, 53824, 54289, 54756, 55225, 55696, 56169, 56644, 57121,
	57600, 58081, 58564, 59049, 59536, 60025, 60516, 61009, 61504, 62001, 62500, 63001, 63504, 64009, 64516,
	65025
};

// FUNCTION: XWA 0x50C640
static unsigned char FrontendDisplay_Init3DDeviceForSurface(IDirectDrawSurface* renderSurface) {
	g_frontendD3DInitialized = 0;
	if (renderSurface == 0) {
		return 0;
	}

	g_flightDirectDraw = FrontendDisplay_GetDirectDraw();
	width = FRONTEND_DISPLAY_WIDTH;
	g_surfaceWidth = FRONTEND_DISPLAY_WIDTH;
	g_useHardware3D = 1;
	height = FRONTEND_DISPLAY_HEIGHT;
	g_surfaceHeight = FRONTEND_DISPLAY_HEIGHT;
	g_pixelFormatCode = 565;
	g_flightPrimaryPitch = FrontendDisplay_GetDrawSurfacePitch();
	g_surfacePitch = g_flightPrimaryPitch;
	{
		signed char pixelFormatAdjustment = (signed char)-!!FrontendDisplay_GetPixelFormat555();
		pixelFormatAdjustment &= -10;
		g_pixelFormatCode = 565 + pixelFormatAdjustment;
	}

#ifdef XWA_MODERN
	/* The flight graphics settings may still be set here. Restore the frontend settings before the device
	 * is created, because the render state presets use them. */
	XwaFrontendTask_InitRenderSettings();
#endif

	/* Create the std3D device on the frontend render surface. std3D QIs the shim
	 * surface for its IDirect3DDevice; on any failure Renderer_InitD3DDevice clears
	 * g_useHardware3D and the frontend falls back to the software 2D path. */
	Renderer_InitD3DDevice(g_flightDirectDraw, renderSurface);
	if (!g_useHardware3D) {
		return 0;
	}

	g_frontendD3DInitialized = 1;
	g_useHardware3D = Config_GetSinglePlayerHardware3D();
	RenderBatch_AllocMeshPassBatches();
	return 1;
}

// FUNCTION: XWA 0x50C6F0
int Frontend3D_ShutdownDevice(void) {
	if (g_frontendD3DInitialized) {
		g_useHardware3D = 1;
		RenderBatch_FreeDataPoolsThunk();
		D3DInfo_ReleaseAll();
		std3D_Close(0);
		std3D_Shutdown();
		g_useHardware3D = 0;
		g_frontendD3DInitialized = 0;
	}
	return 1;
}

// FUNCTION: XWA 0x57E7C0
static HRESULT FrontendDisplay_SetSurfaceColorKey(IDirectDrawSurface* surface, uint32_t colorKey) {
	DDCOLORKEY key;
	key.dwColorSpaceLowValue = colorKey;
	key.dwColorSpaceHighValue = colorKey;
	return surface->lpVtbl->SetColorKey(surface, DDCKEY_SRCBLT, &key);
}

// FUNCTION: XWA 0x53E120
HRESULT FrontendDisplay_RestoreLostSurfaces(void) {
	HRESULT result;

	result = g_frontState.primarySurface->lpVtbl->Restore(g_frontState.primarySurface);
	if (!result) {
		if (g_optNoFullscreen || g_noPageFlip) {
			return g_frontState.backBufferSurface->lpVtbl->Restore(g_frontState.backBufferSurface);
		}
		return g_frontState.offscreenSurface->lpVtbl->Restore(g_frontState.offscreenSurface);
	}
	return result;
}

// FUNCTION: XWA 0x53E6C0
int FrontendDisplay_ReportDirectDrawInitFailure(void* hWnd, int stage) {
	char text[256];

	sprintf(text, "DirectDraw Init FAILED at %d", stage);
	MessageBoxA(hWnd, text, "X-Wing Alliance", 0);
#ifndef XWA_MODERN
	/* In the port, frontend_task.c shuts down when the display can't start. */
	FrontendDisplay_Shutdown(1);
#endif
	return 0;
}

/* Builds g_frontState.displayPalette (default 3-3-2 ramp; original also read a BMP resource
 * via Win32 - dropped for the port) and creates the DirectDraw palette. */
// FUNCTION: XWA 0x57E5A0
IDirectDrawPalette* FrontendDisplay_LoadPalette(IDirectDraw* pDD, const char* lpName) {
	FrontendPaletteEntry table[256];
	IDirectDrawPalette* palette = 0;
	int i;
	(void)lpName;

	for (i = 0; i < 256; ++i) {
		table[i].peRed = (unsigned char)(255 * ((i >> 5) & 7) / 7);
		table[i].peGreen = (unsigned char)(255 * ((i >> 2) & 7) / 7);
		table[i].peBlue = (unsigned char)(255 * (i & 3) / 3);
		table[i].peFlags = 0;
	}

	pDD->lpVtbl->CreatePalette(pDD, DDPCAPS_8BIT | DDPCAPS_ALLOW256, table, &palette, NULL);
	if (palette) {
		memcpy(g_frontState.displayPalette, table, sizeof(g_frontState.displayPalette));
		g_frontState.displayPalette[0].peRed = 0;
		g_frontState.displayPalette[0].peGreen = 0;
		g_frontState.displayPalette[0].peBlue = 0;
		g_frontState.displayPalette[255].peRed = 0xff;
		g_frontState.displayPalette[255].peGreen = 0xff;
		g_frontState.displayPalette[255].peBlue = 0xff;
	}
	return palette;
}

// FUNCTION: XWA 0x540370
int FrontendDisplay_InitSurfaces(void) {
	DDSCAPS caps;
	DDSURFACEDESC desc;
	void* hwnd = g_frontState.hWnd;
	IDirectDrawPalette* palette;

	if (g_frontState.directDraw->lpVtbl->SetCooperativeLevel(
			g_frontState.directDraw, hwnd, DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN | DDSCL_ALLOWMODEX)) {
		return FrontendDisplay_ReportDirectDrawInitFailure(hwnd, 1);
	}
	if (g_frontState.directDraw->lpVtbl->SetDisplayMode(g_frontState.directDraw, 640, 480,
														(uint32_t)g_frontState.displayBpp)) {
		return FrontendDisplay_ReportDirectDrawInitFailure(hwnd, 2);
	}

	if (g_optNoFullscreen) {
		memset(&desc, 0, sizeof(desc));
		desc.dwSize = 108;
		desc.dwFlags = DDSD_CAPS;
		desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
	} else {
		if (g_noPageFlip) {
		}
		memset(&desc, 0, sizeof(desc));
		desc.dwSize = 108;
		desc.dwFlags = DDSD_CAPS | DDSD_BACKBUFFERCOUNT;
		desc.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE | DDSCAPS_FLIP | DDSCAPS_COMPLEX | DDSCAPS_3DDEVICE;
		desc.dwBackBufferCount = 1;
	}
	if (g_frontState.directDraw->lpVtbl->CreateSurface(g_frontState.directDraw, &desc,
													   &g_frontState.primarySurface, NULL)) {
		return FrontendDisplay_ReportDirectDrawInitFailure(hwnd, 3);
	}
	g_frontState.primarySurface->lpVtbl->GetSurfaceDesc(g_frontState.primarySurface, &desc);
	g_frontState.pixelFormat555 = (desc.ddpfPixelFormat.dwGBitMask & 0x400) == 0;

	if (g_optNoFullscreen) {
		memset(&desc, 0, sizeof(desc));
		desc.dwSize = 108;
		desc.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH;
		desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
		desc.dwWidth = 640;
		desc.dwHeight = 480;
		if (!g_frontState.directDraw->lpVtbl->CreateSurface(g_frontState.directDraw, &desc,
															&g_frontState.frontSurface, NULL)) {
			g_frontState.frontSurface->lpVtbl->GetSurfaceDesc(g_frontState.frontSurface, &desc);
			g_frontState.frontSurfacePitch = desc.lPitch;
		}
	} else {
		caps.dwCaps = DDSCAPS_BACKBUFFER;
		if (!g_frontState.primarySurface->lpVtbl->GetAttachedSurface(g_frontState.primarySurface, &caps,
																	 &g_frontState.frontSurface)) {
			g_frontState.frontSurface->lpVtbl->GetSurfaceDesc(g_frontState.frontSurface, &desc);
			g_frontState.frontSurfacePitch = desc.lPitch;
		}
	}

	memset(&desc, 0, sizeof(desc));
	desc.dwSize = 108;
	desc.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH;
	desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
	desc.dwWidth = 640;
	desc.dwHeight = 480;
	if (g_frontState.directDraw->lpVtbl->CreateSurface(g_frontState.directDraw, &desc,
													   &g_frontState.backBufferSurface, NULL)) {
		return FrontendDisplay_ReportDirectDrawInitFailure(hwnd, 4);
	}
	FrontendDisplay_SetSurfaceColorKey(g_frontState.backBufferSurface, 0x2000);
	FrontendDisplay_Init3DDeviceForSurface(g_frontState.frontSurface);
	g_frontState.unusedFrontendSurfaceAlias = g_frontState.frontSurface;
	if (Config_GetSinglePlayerHardware3D() && !g_frontState.frontSurface) {
		Config_SetSinglePlayerHardware3D(0);
	}
	g_frontState.backBufferSurface->lpVtbl->GetSurfaceDesc(g_frontState.backBufferSurface, &desc);
	g_frontState.backBufferPitch = desc.lPitch;

	memset(&desc, 0, sizeof(desc));
	desc.dwSize = 108;
	desc.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH;
	if (g_optNoFullscreen || (desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN, g_noPageFlip)) {
		desc.ddsCaps.dwCaps = DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY;
	}
	desc.dwWidth = 640;
	desc.dwHeight = 480;
	if (g_frontState.directDraw->lpVtbl->CreateSurface(g_frontState.directDraw, &desc,
													   &g_frontState.offscreenSurface, NULL)) {
		return FrontendDisplay_ReportDirectDrawInitFailure(hwnd, 5);
	}
	g_frontState.offscreenSurface->lpVtbl->GetSurfaceDesc(g_frontState.offscreenSurface, &desc);
	g_frontState.offscreenSurfacePitch = desc.lPitch;

	palette = FrontendDisplay_LoadPalette(g_frontState.directDraw, NULL);
	g_frontState.ddPalette = palette;
	if (g_optNoFullscreen || g_noPageFlip) {
		if (palette && g_frontState.displayBpp == 8) {
			g_frontState.primarySurface->lpVtbl->SetPalette(g_frontState.primarySurface, palette);
			FrontendDisplay_SetPalette();
		}
		if (g_optNoFullscreen && g_frontState.directDraw->lpVtbl->SetCooperativeLevel(g_frontState.directDraw,
																					  hwnd, DDSCL_NORMAL)) {
			return FrontendDisplay_ReportDirectDrawInitFailure(hwnd, 1);
		}
	} else {
		if (palette && g_frontState.displayBpp == 8) {
			g_frontState.primarySurface->lpVtbl->SetPalette(g_frontState.primarySurface, palette);
		}
	}

	g_frontState.textColorCodes[0] = 0xffff;
	g_frontState.textColorCodes[1] = FrontendDisplay_PackRGB(0x60, 0x80, 0xff);
	g_frontState.textColorCodes[2] = FrontendDisplay_PackRGB(0xff, 0, 0);
	g_frontState.textColorCodes[3] = FrontendDisplay_PackRGB(0xff, 0xff, 0);
	g_frontState.textColorCodes[4] = FrontendDisplay_PackRGB(0x32, 0x32, 0xff);
	g_frontState.textColorCodes[5] = FrontendDisplay_PackRGB(0x80, 0x80, 0xff);
	SetCursorPos(0, 0);
	FrontendDisplay_ClearBackBuffer();
	FrontendDisplay_ClearOffscreenSurface();
	FrontendDisplay_PresentFrame();
	return 1;
}

// FUNCTION: XWA 0x53F800
void FrontendDisplay_DisableEscapeClose(void) { g_frontState.escapeCloseEnabled = 0; }

// FUNCTION: XWA 0x53F5B0
void FrontendDisplay_ClearPresentFrameReady(void) { g_frontState.presentFrameReady = 0; }

// FUNCTION: XWA 0x53F5C0
int FrontendDisplay_SetSurfaceClearColor(int color) {
	g_frontState.surfaceClearColor = color;
	return color;
}

// FUNCTION: XWA 0x540050
IDirectDraw* FrontendDisplay_GetDirectDraw(void) { return g_frontState.directDraw; }

// FUNCTION: XWA 0x53FB60
unsigned char* FrontendDisplay_LockSurfaceForFlight(void) {
	HRESULT hr;
	DDSURFACEDESC desc;

	if (g_frontState.frontSurface) {
		if (Config_GetSinglePlayerHardware3D()) {
			memset(&desc, 0, sizeof(desc));
			desc.dwSize = 108;
			do {
				while (1) {
					hr = g_frontState.frontSurface->lpVtbl->Lock(g_frontState.frontSurface, NULL, &desc, 0,
																 NULL);
					if (hr != DX_DDERR_SURFACELOST) {
						break;
					}
					g_frontState.frontSurface->lpVtbl->Restore(g_frontState.frontSurface);
				}
			} while (hr == DX_DDERR_WASSTILLDRAWING || hr == (HRESULT)0x887601AE ||
					 hr == (HRESULT)0x887601B8);
			return (unsigned char*)desc.lpSurface;
		}
	}
	return g_drawSurfacePtr;
}

// FUNCTION: XWA 0x53FBE0
int FrontendDisplay_UnlockSurfaceForFlight(void) {
	if (g_frontState.frontSurface && Config_GetSinglePlayerHardware3D() == 1) {
		g_frontState.frontSurface->lpVtbl->Unlock(g_frontState.frontSurface, NULL);
	}
	return 1;
}

// FUNCTION: XWA 0x53EF80
unsigned char* FrontendDisplay_LockBackBuffer(void) {
	HRESULT hr;

#ifdef XWA_MODERN
	/* Remaster: draw records emitted from here on target the back
	 * buffer (per-frame transients while offscreen restore is on). */
	XwaSnapshot_SetEmitTarget(XWA_EMIT_TARGET_MAIN);
#endif

	if (!g_frontState.directDraw) {
		return 0;
	}
	if (!g_frontState.backBufferSurface) {
		return 0;
	}
	g_frontState.drawSurfacePitch = g_frontState.backBufferPitch;
	if (!g_frontState.backBufferLocked) {
		g_frontState.backBufferDesc.dwSize = 108;
		while (1) {
			hr = g_frontState.backBufferSurface->lpVtbl->Lock(g_frontState.backBufferSurface, NULL,
															  &g_frontState.backBufferDesc, 0, NULL);
			if (hr == DX_DDERR_SURFACELOST) {
				g_frontState.backBufferSurface->lpVtbl->Restore(g_frontState.backBufferSurface);
				continue;
			}
			if (hr != DX_DDERR_WASSTILLDRAWING && hr != (HRESULT)0x887601AE && hr != (HRESULT)0x887601B8) {
				break;
			}
		}
		g_frontState.backBufferLocked = 1;
	}
	return (unsigned char*)g_frontState.backBufferDesc.lpSurface;
}

// FUNCTION: XWA 0x53F010
int FrontendDisplay_UnlockBackBuffer(void) {
	int result;

	result = (int)(intptr_t)g_frontState.directDraw;
	if (g_frontState.directDraw) {
		result = (int)(intptr_t)g_frontState.backBufferSurface;
		if (g_frontState.backBufferSurface) {
			result = g_frontState.backBufferSurface->lpVtbl->Unlock(g_frontState.backBufferSurface, NULL);
			g_frontState.backBufferLocked = 0;
		}
	}
	return result;
}

// FUNCTION: XWA 0x53F5D0
int FrontendDisplay_ClearBackBuffer(void) {
	int result;
	int wasLocked;
	FrontendRect rc;
	DDBLTFX fx;

#ifdef XWA_MODERN
	/* Remaster: back-buffer colorfill (the shim's COLORFILL clears only
	 * classic CPU pixels). */
	XwaSnapshot_EmitSurfaceEventAux(XWA_SURFACE_EVENT_BACKBUFFER_CLEAR, 0, 0, 639, 479,
									(int)(uint16_t)g_frontState.surfaceClearColor, 0);
#endif

	result = (int)(intptr_t)g_frontState.directDraw;
	if (g_frontState.directDraw) {
		result = (int)(intptr_t)g_frontState.backBufferSurface;
		if (g_frontState.backBufferSurface) {
			wasLocked = g_frontState.backBufferLocked;
			FrontendDisplay_UnlockBackBuffer();
			FrontendDraw_RectAssign(&rc, 0, 0, 640, 480);
			memset(&fx, 0, sizeof(fx));
			fx.dwSize = 100;
			fx.dwFillColor = (uint32_t)g_frontState.surfaceClearColor;
			while (1) {
				result = g_frontState.backBufferSurface->lpVtbl->Blt(g_frontState.backBufferSurface, &rc,
																	 NULL, NULL, DDBLT_COLORFILL, &fx);
				if (!result) {
					break;
				}
				if (result == DX_DDERR_SURFACELOST) {
					result = FrontendDisplay_RestoreLostSurfaces();
					if (result) {
						goto relock;
					}
				} else if (result != DX_DDERR_WASSTILLDRAWING) {
					goto relock;
				}
			}
			if (wasLocked) {
#ifdef XWA_MODERN
				/* A pointer doesn't fit in an int on 64-bit hosts. */
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				result = (int)(intptr_t)g_drawSurfacePtr;
#else
				result = (int)(intptr_t)FrontendDisplay_LockBackBuffer();
				g_drawSurfacePtr = (unsigned char*)(intptr_t)result;
#endif
			}
			return result;
		relock:
			if (wasLocked) {
#ifdef XWA_MODERN
				/* A pointer doesn't fit in an int on 64-bit hosts. */
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				result = (int)(intptr_t)g_drawSurfacePtr;
#else
				result = (int)(intptr_t)FrontendDisplay_LockBackBuffer();
				g_drawSurfacePtr = (unsigned char*)(intptr_t)result;
#endif
			}
		}
	}
	return result;
}

// FUNCTION: XWA 0x53F980
void FrontendDisplay_ClearOffscreenSurface(void) {
	int result;
	int wasLocked;
	FrontendRect rc;
	DDBLTFX fx;

#ifdef XWA_MODERN
	XwaSnapshot_EmitSurfaceEventAux(XWA_SURFACE_EVENT_OFFSCREEN_CLEAR, 0, 0, 639, 479,
									(int)(uint16_t)g_frontState.surfaceClearColor, 0);
#endif

	if (g_frontState.directDraw) {
		if (g_frontState.offscreenSurface) {
			wasLocked = g_frontState.backBufferLocked;
			FrontendDisplay_UnlockBackBuffer();
			FrontendDraw_RectAssign(&rc, 0, 0, 640, 480);
			memset(&fx, 0, sizeof(fx));
			fx.dwSize = 100;
			fx.dwFillColor = (uint32_t)g_frontState.surfaceClearColor;
			while (1) {
				result = g_frontState.offscreenSurface->lpVtbl->Blt(g_frontState.offscreenSurface, &rc, NULL,
																	NULL, DDBLT_COLORFILL, &fx);
				if (!result) {
					break;
				}
				if (result == DX_DDERR_SURFACELOST) {
					result = FrontendDisplay_RestoreLostSurfaces();
					if (result) {
						goto error_relock;
					}
				} else if (result != DX_DDERR_WASSTILLDRAWING) {
					goto error_relock;
				}
			}
			if (wasLocked) {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
			return;
		error_relock:
			if (wasLocked) {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
		}
	}
}

// FUNCTION: XWA 0x53F830
int FrontendDisplay_LockOffscreenSurface(void) {
	HRESULT hr;
	DDSURFACEDESC desc;

#ifdef XWA_MODERN
	XwaSnapshot_SetEmitTarget(XWA_EMIT_TARGET_OFFSCREEN);
#endif

	if (!g_frontState.directDraw) {
		return 0;
	}
	if (!g_frontState.offscreenSurface) {
		return 0;
	}
	memset(&desc, 0, sizeof(desc));
	desc.dwSize = 108;
	while (1) {
		hr = g_frontState.offscreenSurface->lpVtbl->Lock(g_frontState.offscreenSurface, NULL, &desc, 0, NULL);
		if (!hr) {
			break;
		}
		if (hr == DX_DDERR_SURFACELOST) {
			g_frontState.offscreenSurface->lpVtbl->Restore(g_frontState.offscreenSurface);
		} else if (hr != DX_DDERR_WASSTILLDRAWING) {
			return 0;
		}
	}
	g_frontState.drawSurfacePitch = g_frontState.offscreenSurfacePitch;
	g_drawSurfacePtr = (unsigned char*)desc.lpSurface;
	return 1;
}

// FUNCTION: XWA 0x53F8D0
int FrontendDisplay_UnlockOffscreenSurface(int saveToBackup) {
	unsigned char* drawSurfacePtr;

#ifdef XWA_MODERN
	/* Remaster: the draw target reverts to the back buffer (the
	 * internal LockBackBuffer call below only fires when it was not
	 * already locked, so tag explicitly). */
	XwaSnapshot_SetEmitTarget(XWA_EMIT_TARGET_MAIN);
#endif

	if (!g_frontState.directDraw) {
		return 0;
	}
	if (!g_frontState.offscreenSurface) {
		return 0;
	}
	if (g_drawSurfacePtr && g_frontState.offscreenBackupBuffer && saveToBackup) {
		memcpy(g_frontState.offscreenBackupBuffer, g_drawSurfacePtr,
			   (size_t)FRONTEND_DISPLAY_HEIGHT * (size_t)g_frontState.offscreenSurfacePitch);
	}
	g_frontState.offscreenSurface->lpVtbl->Unlock(g_frontState.offscreenSurface, NULL);
	g_frontState.drawSurfacePitch = g_frontState.backBufferPitch;
	if (g_frontState.backBufferLocked) {
		drawSurfacePtr = (unsigned char*)g_frontState.backBufferDesc.lpSurface;
	} else {
		drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	g_drawSurfacePtr = drawSurfacePtr;
	return 1;
}

// FUNCTION: XWA 0x53F960
int FrontendDisplay_EnableOffscreenRestore(void) {
	g_frontState.offscreenRestoreEnabled = 1;
	return 1;
}

// FUNCTION: XWA 0x53F970
int FrontendDisplay_DisableOffscreenRestore(void) {
	g_frontState.offscreenRestoreEnabled = 0;
	return 0;
}

// FUNCTION: XWA 0x541E90
int FrontendDisplay_SaveBackBuffer(void) {
	unsigned char* src;
	unsigned char* dst;
	int row;
	int wasLocked;

#ifdef XWA_MODERN
	/* Remaster: back -> offscreen promote (composed frame becomes the
	 * persistent screen). */
	XwaSnapshot_EmitSurfaceEvent(XWA_SURFACE_EVENT_BACKBUFFER_SAVE, 0, 0, 639, 479);
#endif

	wasLocked = g_frontState.backBufferLocked;
	src = FrontendDisplay_LockBackBuffer();
	FrontendDisplay_LockOffscreenSurface();
	dst = g_drawSurfacePtr;
	for (row = 480; row; --row) {
		memcpy(dst, src, 640 * (size_t)(g_frontState.displayBpp >> 3));
		dst += g_frontState.offscreenSurfacePitch;
		src += g_frontState.backBufferPitch;
	}
	FrontendDisplay_UnlockOffscreenSurface(0);
	if (!wasLocked) {
		FrontendDisplay_UnlockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x541F10
int FrontendDisplay_RestoreBackBuffer(void) {
	unsigned char* dst;
	unsigned char* src;
	int row;
	int wasLocked;

#ifdef XWA_MODERN
	XwaSnapshot_EmitSurfaceEvent(XWA_SURFACE_EVENT_OFFSCREEN_RESTORE, 0, 0, 639, 479);
#endif

	wasLocked = g_frontState.backBufferLocked;
	dst = FrontendDisplay_LockBackBuffer();
	FrontendDisplay_LockOffscreenSurface();
	src = g_drawSurfacePtr;
	for (row = 480; row; --row) {
		memcpy(dst, src, 640 * (size_t)(g_frontState.displayBpp >> 3));
		src += g_frontState.offscreenSurfacePitch;
		dst += g_frontState.backBufferPitch;
	}
	FrontendDisplay_UnlockOffscreenSurface(0);
	if (!wasLocked) {
		FrontendDisplay_UnlockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x541F90
int FrontendDisplay_CopyFrontToBackBuffer(void) {
	FrontendRect rc;
	HRESULT hr;
	int wasLocked;

	if (!g_frontState.directDraw) {
		return 0;
	}
	if (!g_frontState.backBufferSurface) {
		return 0;
	}
	if (!g_frontState.frontSurface) {
		return 0;
	}
	wasLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	FrontendDraw_RectAssign(&rc, 0, 0, 640, 480);
	while (1) {
		hr = g_frontState.backBufferSurface->lpVtbl->BltFast(g_frontState.backBufferSurface, 0, 0,
															 g_frontState.frontSurface, &rc, 0);
		if (!hr) {
			break;
		}
		if (hr == DX_DDERR_SURFACELOST) {
			if (FrontendDisplay_RestoreLostSurfaces()) {
				break;
			}
		} else if (hr != DX_DDERR_WASSTILLDRAWING) {
			break;
		}
	}
	if (wasLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x542050
int FrontendDisplay_BlitOffscreenToFront(void) {
	FrontendRect rc;
	HRESULT hr;

	if (!g_frontState.directDraw) {
		return 0;
	}
	if (!g_frontState.frontSurface) {
		return 0;
	}
	FrontendDraw_RectAssign(&rc, 0, 0, 640, 480);
	while (1) {
		hr = g_frontState.frontSurface->lpVtbl->BltFast(g_frontState.frontSurface, 0, 0,
														g_frontState.offscreenSurface, &rc, 0);
		if (!hr) {
			break;
		}
		if (hr == DX_DDERR_SURFACELOST) {
			if (FrontendDisplay_RestoreLostSurfaces()) {
				break;
			}
		} else if (hr != DX_DDERR_WASSTILLDRAWING) {
			break;
		}
	}
	return 1;
}

// FUNCTION: XWA 0x5408F0
int FrontendDisplay_SwitchDriver(int driverId) {
	int wasLocked;
	int wasPixelFormat555;

	wasLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	if (Config_GetDisplayDriverIndex(driverId) == 0) {
		if (g_frontState.directDraw == g_frontState.directDrawSecondary) {
			wasPixelFormat555 = g_frontState.pixelFormat555;
			FrontendDisplay_ReleaseSurfaces();
			FrontendDisplay_SelectPrimaryDirectDrawDevice();
			FrontendDisplay_InitSurfaces();
			if (g_frontState.pixelFormat555 != wasPixelFormat555) {
				FrontImage_FreeAtlasResources();
				FrontImage_InitAtlasSprites();
				FrontendCursor_FreeResources();
				FrontendCursor_LoadResources();
				FrontImage_RebuildPaletteCache();
			}
		}
	} else if (g_frontState.selectedDisplayDriver != (unsigned int)Config_GetDisplayDriverIndex(driverId)) {
		wasPixelFormat555 = g_frontState.pixelFormat555;
		FrontendDisplay_ReleaseSurfaces();
		FrontendDisplay_SelectDriver(Config_GetDisplayDriverIndex(driverId));
		FrontendDisplay_SelectActiveDirectDrawDevice();
		FrontendDisplay_InitSurfaces();
		if (g_frontState.pixelFormat555 != wasPixelFormat555) {
			FrontImage_FreeAtlasResources();
			FrontImage_InitAtlasSprites();
			FrontendCursor_FreeResources();
			FrontendCursor_LoadResources();
			FrontImage_RebuildPaletteCache();
		}
	} else if (g_frontState.directDraw != g_frontState.directDrawSecondary) {
		wasPixelFormat555 = g_frontState.pixelFormat555;
		FrontendDisplay_ReleaseSurfaces();
		FrontendDisplay_SelectActiveDirectDrawDevice();
		FrontendDisplay_InitSurfaces();
		if (g_frontState.pixelFormat555 != wasPixelFormat555) {
			FrontImage_FreeAtlasResources();
			FrontImage_InitAtlasSprites();
			FrontendCursor_FreeResources();
			FrontendCursor_LoadResources();
			FrontImage_RebuildPaletteCache();
		}
	}
	if (wasLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x55CCF0
int FrontendDisplay_SelectDriver(int driverIndex) {
	DisplayDriverEntry* driver;
	DxGuid* guid;
	HRESULT result;
	HRESULT success;

	if ((unsigned int)driverIndex < g_frontState.displayDriverCount &&
		(unsigned int)driverIndex != g_frontState.selectedDisplayDriver) {
		if (g_frontState.directDrawSecondary) {
			g_frontState.directDrawSecondary->lpVtbl->Release(g_frontState.directDrawSecondary);
			g_frontState.directDrawSecondary = 0;
			g_frontState.secondaryDirectDrawActive = 0;
		}
		driver = &g_frontState.displayDriverTable[driverIndex];
		g_frontState.selectedDisplayDriver = (unsigned int)driverIndex;
		guid = driver->guid;
		if (guid) {
			success = 0;
			result = DirectDrawCreate(guid, &g_frontState.directDrawSecondary, 0);
			if (result != success) {
				g_frontState.directDrawSecondary = 0;
				g_frontState.secondaryDirectDrawActive = 0;
				return 1;
			}
			g_frontState.secondaryDirectDrawActive = 1;
		}
	}
	return 1;
}

// FUNCTION: XWA 0x540890
int FrontendDisplay_SelectActiveDirectDrawDevice(void) {
	if (g_frontState.directDrawSecondary) {
		g_frontState.directDraw = g_frontState.directDrawSecondary;
		return 1;
	}
	g_frontState.directDraw = g_frontState.directDrawPrimary;
	return 0;
}

// FUNCTION: XWA 0x5408C0
int FrontendDisplay_SelectPrimaryDirectDrawDevice(void) {
	g_frontState.directDraw = g_frontState.directDrawPrimary;
	return 1;
}

// FUNCTION: XWA 0x540110
int FrontendDisplay_SetWndProcMode(unsigned int mode) {
	g_frontState.frontendDisplayWndProcMode = mode & 0xffu;
	return (int)g_frontState.frontendDisplayWndProcMode;
}

// FUNCTION: XWA 0x5408D0
int FrontendDisplay_IsSecondaryDirectDrawActive(void) {
	return g_frontState.directDraw == g_frontState.directDrawSecondary;
}

// FUNCTION: XWA 0x540A00
int FrontendDisplay_RestorePrimaryDriver(void) {
	int wasLocked;
	int wasPixelFormat555;

	wasLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	if (g_frontState.directDraw != g_frontState.directDrawPrimary) {
		wasPixelFormat555 = g_frontState.pixelFormat555;
		FrontendDisplay_ReleaseSurfaces();
		FrontendDisplay_SelectPrimaryDirectDrawDevice();
		FrontendDisplay_InitSurfaces();
		if (g_frontState.pixelFormat555 != wasPixelFormat555) {
			FrontImage_FreeAtlasResources();
			FrontImage_InitAtlasSprites();
			FrontendCursor_FreeResources();
			FrontendCursor_LoadResources();
			FrontImage_RebuildPaletteCache();
		}
	}
	if (wasLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x540080
int FrontendDisplay_ReinitSurfaces(void) {
	IDirectDraw* directDraw;
	void* hwnd;

	directDraw = g_frontState.directDrawSecondary;
	hwnd = g_frontState.hWnd;
	if (directDraw) {
		directDraw->lpVtbl->SetCooperativeLevel(directDraw, hwnd, DDSCL_NORMAL);
	}
	FrontendDisplay_InitSurfaces();
	SetCursorPos(0, 0);
	FrontendDisplay_ClearOffscreenSurface();
	FrontendDisplay_ClearBackBuffer();
	FrontendDisplay_PresentFrame();
	if (!g_frontState.offscreenBackupBuffer) {
		g_frontState.offscreenBackupBuffer =
			(unsigned char*)Mem_Alloc(g_frontState.offscreenSurfacePitch * FRONTEND_DISPLAY_HEIGHT);
		if (g_frontState.offscreenBackupBuffer) {
			memset(g_frontState.offscreenBackupBuffer, 0,
				   g_frontState.offscreenSurfacePitch * FRONTEND_DISPLAY_HEIGHT);
		}
	}
	return 1;
}

// FUNCTION: XWA 0x5407F0
int FrontendDisplay_ReleaseSurfaces(void) {
	IDirectDraw* directDraw;
	void* hwnd;

	Frontend3D_ShutdownDevice();
	if (g_frontState.ddPalette) {
		g_frontState.ddPalette->lpVtbl->Release(g_frontState.ddPalette);
		g_frontState.ddPalette = 0;
	}
	if (g_frontState.offscreenSurface) {
		g_frontState.offscreenSurface->lpVtbl->Release(g_frontState.offscreenSurface);
		g_frontState.offscreenSurface = 0;
	}
	if (g_frontState.backBufferSurface) {
		g_frontState.backBufferSurface->lpVtbl->Release(g_frontState.backBufferSurface);
		g_frontState.backBufferSurface = 0;
	}
	if (g_optNoFullscreen && g_frontState.frontSurface) {
		g_frontState.frontSurface->lpVtbl->Release(g_frontState.frontSurface);
		g_frontState.frontSurface = 0;
	}
	if (g_frontState.primarySurface) {
		g_frontState.primarySurface->lpVtbl->Release(g_frontState.primarySurface);
		g_frontState.primarySurface = 0;
		g_frontState.frontSurface = 0;
	}
	hwnd = g_frontState.hWnd;
	directDraw = g_frontState.directDraw;
	directDraw->lpVtbl->SetCooperativeLevel(directDraw, hwnd, DDSCL_NORMAL);
	return 1;
}

// FUNCTION: XWA 0x540060
int FrontendDisplay_ReleaseSurfacesForFlight(void) {
	FrontendDisplay_UnlockBackBuffer();
	CDAudio_CloseDevice();
	FrontendDisplay_ReleaseSurfaces();
	return 1;
}

// FUNCTION: XWA 0x540B00
int FrontendDisplay_AttachExternalSurfaces(IDirectDrawSurface* primarySurface,
										   IDirectDrawSurface* frontSurface,
										   IDirectDrawSurface* backBufferSurface,
										   IDirectDrawSurface* offscreenSurface, int surfaceWidth,
										   int surfaceHeight) {
	DDSURFACEDESC desc;

	g_frontState.primarySurface = primarySurface;
	g_frontState.backBufferSurface = backBufferSurface;
	g_frontState.offscreenSurface = offscreenSurface;
	memset(&desc, 0, sizeof(desc));
	g_frontState.frontSurface = frontSurface;
	desc.dwSize = 108;
	g_frontState.frontSurface->lpVtbl->GetSurfaceDesc(g_frontState.frontSurface, &desc);
	g_frontState.frontSurfacePitch = desc.lPitch;
	g_frontState.backBufferSurface->lpVtbl->GetSurfaceDesc(g_frontState.backBufferSurface, &desc);
	g_frontState.backBufferPitch = desc.lPitch;
	g_frontState.offscreenSurface->lpVtbl->GetSurfaceDesc(g_frontState.offscreenSurface, &desc);
	g_frontState.offscreenSurfacePitch = desc.lPitch;
	g_frontState.primarySurface->lpVtbl->GetSurfaceDesc(g_frontState.primarySurface, &desc);
	g_frontendDisplaySavedPixelFormat555 = (unsigned char)g_frontState.pixelFormat555;
	if (((~desc.ddpfPixelFormat.dwGBitMask >> 10) & 1) != (uint32_t)g_frontState.pixelFormat555) {
		g_frontState.pixelFormat555 = (~desc.ddpfPixelFormat.dwGBitMask & 0x400) != 0;
		FrontImage_BuildAtlasBlendLut();
		FrontImage_RebuildPaletteCache();
	}
	g_frontState.drawSurfacePitch = g_frontState.backBufferPitch;
	g_frontState.presentBlitX = 0;
	g_frontState.presentBlitY = 0;
	if (g_frontState.offscreenBackupBuffer) {
		Mem_Free(g_frontState.offscreenBackupBuffer);
		g_frontState.offscreenBackupBuffer = 0;
	}
	g_frontState.offscreenBackupBuffer =
		(unsigned char*)Mem_Alloc(480 * (size_t)g_frontState.offscreenSurfacePitch);
	if (g_frontState.offscreenBackupBuffer) {
		memset(g_frontState.offscreenBackupBuffer, 0, 480 * (size_t)g_frontState.offscreenSurfacePitch);
	}
	if (g_frontState.frontendDisplayLifecycleScratch) {
		Mem_Free(g_frontState.frontendDisplayLifecycleScratch);
		g_frontState.frontendDisplayLifecycleScratch = 0;
	}
	g_frontState.frontendDisplayLifecycleScratch = Mem_Alloc(307200 * (size_t)(g_frontState.displayBpp >> 2));
	g_frontState.presentBlitX = (surfaceWidth - 640) >> 1;
	g_frontState.presentBlitY = (surfaceHeight - 480) >> 1;
	FrontendDisplay_SetWndProcMode(0);
	return 1;
}

// FUNCTION: XWA 0x540CB0
int FrontendDisplay_DetachExternalSurfaces(void) {
	FrontendDisplay_SetWndProcMode(1);
	g_frontState.primarySurface = 0;
	g_frontState.backBufferSurface = 0;
	g_frontState.frontSurface = 0;
#ifdef XWA_MODERN
	/* The external owner releases this surface immediately after detaching. */
	g_frontState.offscreenSurface = 0;
#endif
	g_frontState.presentBlitX = 0;
	g_frontState.presentBlitY = 0;

	if (g_frontendDisplaySavedPixelFormat555 != (int)g_frontState.pixelFormat555) {
		FrontImage_BuildAtlasBlendLut();
		FrontImage_RebuildPaletteCache();
	}
	if (g_frontState.offscreenBackupBuffer) {
		Mem_Free(g_frontState.offscreenBackupBuffer);
		g_frontState.offscreenBackupBuffer = 0;
	}
	if (g_frontState.frontendDisplayLifecycleScratch) {
		Mem_Free(g_frontState.frontendDisplayLifecycleScratch);
		g_frontState.frontendDisplayLifecycleScratch = 0;
	}
	return 1;
}

// FUNCTION: XWA 0x55D190
int FrontendDisplay_SetPalette(void) {
	/* Fullscreen path: push g_frontState.displayPalette to the DirectDraw palette. The
	 * original windowed VGA-DAC path (out 0x3C8/0x3C9) is dropped. */
	if (!g_optNoFullscreen) {
		if (g_frontState.ddPalette) {
			return g_frontState.ddPalette->lpVtbl->SetEntries(g_frontState.ddPalette, 0, 0, 256,
															  g_frontState.displayPalette);
		}
	}
	return 0;
}

// FUNCTION: XWA 0x53F040
int FrontendDisplay_PresentFrame(void) {
	HRESULT result;
	int count;
	int vblank = 0;
	FrontendRect dst;

	result = (int)(intptr_t)g_frontState.directDraw;
	if (!g_frontState.directDraw) {
		return result;
	}
	if (g_frontState.backBufferLocked) {
		FrontendDisplay_UnlockBackBuffer();
	}
	FrontendDraw_RectAssign(&dst, 0, 0, 640, 480);

	if (g_optNoFullscreen) {
		/* Windowed: dirty BltFast(front<-back), then BltFast(primary<-front). */
		if (!g_frontState.dirtyRectOverflow && g_frontState.dirtyRectBlitEnabled &&
			(count = g_frontState.dirtyRectCount) != 0) {
			FrontendDraw_RectCopy(&dst, &g_frontState.dirtyRects[g_frontState.dirtyRectCount - 1]);
		} else {
			count = 1;
		}
		while (count > 0) {
			while (1) {
				if (g_frontState.dirtyRectBlitEnabled == 1) {
					result = g_frontState.frontSurface->lpVtbl->BltFast(
						g_frontState.frontSurface, g_frontState.presentBlitX + dst.left,
						g_frontState.presentBlitY + dst.top, g_frontState.backBufferSurface, &dst, 1);
					dst.top = 0;
				} else {
					result = g_frontState.frontSurface->lpVtbl->BltFast(
						g_frontState.frontSurface, g_frontState.presentBlitX + dst.left,
						g_frontState.presentBlitY + dst.top, g_frontState.backBufferSurface, &dst, 0);
				}
				if (!result) {
					goto win_advance;
				}
				if (result == DX_DDERR_SURFACELOST) {
					break;
				}
				if (result != DX_DDERR_WASSTILLDRAWING) {
					goto win_advance;
				}
			}
			if (FrontendDisplay_RestoreLostSurfaces()) {
			win_advance:
				if (--count == 0) {
					break;
				}
				FrontendDraw_RectCopy(&dst, &g_frontState.dirtyRects[count - 1]);
			}
		}
		FrontendDraw_RectAssign(&dst, 0, 0, 640, 480);
		while (1) {
			result = g_frontState.primarySurface->lpVtbl->BltFast(g_frontState.primarySurface, 0, 0,
																  g_frontState.frontSurface, NULL, 0);
			if (!result) {
				goto restore;
			}
			if (result == DX_DDERR_SURFACELOST) {
				if (FrontendDisplay_RestoreLostSurfaces()) {
					goto restore;
				}
			} else if (result != DX_DDERR_WASSTILLDRAWING) {
				goto restore;
			}
		}
	}

	if (g_noPageFlip) {
		/* Fullscreen, no page flip: dirty BltFast(front<-back), then Flip(primary<-front). */
		if (!g_frontState.dirtyRectOverflow && g_frontState.dirtyRectBlitEnabled &&
			(count = g_frontState.dirtyRectCount) != 0) {
			FrontendDraw_RectCopy(&dst, &g_frontState.dirtyRects[g_frontState.dirtyRectCount - 1]);
		} else {
			count = 1;
		}
		while (count > 0) {
			while (1) {
				if (g_frontState.dirtyRectBlitEnabled == 1) {
					result = g_frontState.frontSurface->lpVtbl->BltFast(
						g_frontState.frontSurface, g_frontState.presentBlitX + dst.left,
						g_frontState.presentBlitY + dst.top, g_frontState.backBufferSurface, &dst, 1);
					dst.top = 0;
				} else {
					result = g_frontState.frontSurface->lpVtbl->BltFast(
						g_frontState.frontSurface, g_frontState.presentBlitX + dst.left,
						g_frontState.presentBlitY + dst.top, g_frontState.backBufferSurface, &dst, 0);
				}
				if (!result) {
					goto flip_advance;
				}
				if (result == DX_DDERR_SURFACELOST) {
					break;
				}
				if (result != DX_DDERR_WASSTILLDRAWING) {
					goto flip_advance;
				}
			}
			if (FrontendDisplay_RestoreLostSurfaces()) {
			flip_advance:
				if (--count == 0) {
					break;
				}
				FrontendDraw_RectCopy(&dst, &g_frontState.dirtyRects[count - 1]);
			}
		}
		while (1) {
			result = g_frontState.primarySurface->lpVtbl->Flip(g_frontState.primarySurface,
															   g_frontState.frontSurface, 1);
			if (!result) {
				break;
			}
			if (result == DX_DDERR_SURFACELOST) {
				if (FrontendDisplay_RestoreLostSurfaces()) {
					break;
				}
			} else if (result != DX_DDERR_WASSTILLDRAWING) {
				break;
			}
		}
	} else {
		/* Fullscreen page flip: wait for vertical blank, then Flip(primary<-back). */
		while (!g_frontState.directDraw->lpVtbl->GetVerticalBlankStatus(g_frontState.directDraw, &vblank) &&
			   !vblank) {
		}
		if (g_frontState.paletteNeedsSet == 1 && g_frontState.displayBpp == 8) {
			FrontendDisplay_SetPalette();
			g_frontState.paletteNeedsSet = 0;
		}
		while (1) {
			result = g_frontState.primarySurface->lpVtbl->Flip(g_frontState.primarySurface,
															   g_frontState.backBufferSurface, 1);
			if (!result) {
				break;
			}
			if (result == DX_DDERR_SURFACELOST) {
				if (FrontendDisplay_RestoreLostSurfaces()) {
					break;
				}
			} else if (result != DX_DDERR_WASSTILLDRAWING) {
				break;
			}
		}
	}

restore:
	FrontendDraw_RectAssign(&dst, 0, 0, 640, 480);
	if (g_frontState.offscreenRestoreEnabled) {
		/* XWA_MODERN note: this per-present restore is the FRAME
		 * BOUNDARY wipe — the presented frame keeps its transients;
		 * the reconstruction models it structurally (output rebuilds
		 * from the persistent RT at the start of every tick), so no
		 * surface event is emitted here. Mid-tick restores
		 * (FrontendDisplay_RestoreBackBuffer) do emit one. */
		if (g_frontState.restoreOffscreenOverlayAfterActivate) {
			g_frontState.restoreOffscreenOverlayAfterActivate = 0;
			if (g_frontState.offscreenBackupBuffer && g_frontState.offscreenSurface) {
				DDSURFACEDESC desc;

				memset(&desc, 0, sizeof(desc));
				desc.dwSize = 108;
				while (1) {
					result = g_frontState.offscreenSurface->lpVtbl->Lock(g_frontState.offscreenSurface, NULL,
																		 &desc, 0, NULL);
					if (!result) {
						break;
					}
					if (result == DX_DDERR_SURFACELOST) {
						g_frontState.offscreenSurface->lpVtbl->Restore(g_frontState.offscreenSurface);
					} else if (result != DX_DDERR_WASSTILLDRAWING) {
						break;
					}
				}
				if (desc.lpSurface) {
					memcpy(desc.lpSurface, g_frontState.offscreenBackupBuffer,
						   (size_t)480 * (size_t)g_frontState.offscreenSurfacePitch);
					g_frontState.offscreenSurface->lpVtbl->Unlock(g_frontState.offscreenSurface, NULL);
				}
			}
		}
		if (g_optNoFullscreen || g_noPageFlip) {
			if (g_frontState.dirtyRectBlitEnabled && g_frontState.frontSurface) {
				while (1) {
					result = g_frontState.frontSurface->lpVtbl->BltFast(
						g_frontState.frontSurface, 0, 0, g_frontState.offscreenSurface, &dst, 0);
					if (!result) {
						break;
					}
					if (result == DX_DDERR_SURFACELOST) {
						if (FrontendDisplay_RestoreLostSurfaces()) {
							goto done;
						}
					} else if (result != DX_DDERR_WASSTILLDRAWING) {
						g_frontState.dirtyRectBlitEnabled = 0;
						return result;
					}
				}
			} else {
				result = FrontendDisplay_RestoreBackBuffer();
			}
		} else {
			while (1) {
				result = g_frontState.backBufferSurface->lpVtbl->BltFast(
					g_frontState.backBufferSurface, 0, 0, g_frontState.offscreenSurface, &dst, 0);
				if (!result) {
					break;
				}
				if (result == DX_DDERR_SURFACELOST) {
					if (FrontendDisplay_RestoreLostSurfaces()) {
						goto done;
					}
				} else if (result != DX_DDERR_WASSTILLDRAWING) {
					g_frontState.dirtyRectBlitEnabled = 0;
					return result;
				}
			}
		}
	}
	if (g_frontState.presentFrameReady) {
		result = FrontendDisplay_ClearBackBuffer();
	}
done:
	g_frontState.dirtyRectBlitEnabled = 0;
	return result;
}

// FUNCTION: XWA 0x540160
void FrontendDisplay_FlipDirectDrawToGDISurface(void) {
	if (g_frontState.directDraw) {
		g_frontState.directDraw->lpVtbl->FlipToGDISurface(g_frontState.directDraw);
	}
}

// FUNCTION: XWA 0x540170
int FrontendDisplay_DrawGdiTextOnSecondaryDisplay(const FrontendRect* unusedRect, const char* text,
												  const char* overlayText) {
#ifdef XWA_MODERN
	(void)unusedRect;
	(void)text;
	(void)overlayText;
	return 0;
#else
	void* screenDc;
	void* font;
	void* oldFont;
	FrontendRect screenRect;

	(void)unusedRect;

	if (!g_frontState.secondaryDirectDrawActive) {
		return 0;
	}
	screenDc = CreateDCA("DISPLAY", NULL, NULL, NULL);
	if (screenDc == NULL) {
		return 0;
	}
	FrontendDraw_RectAssign(&screenRect, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
	font = CreateFontA(-12, 0, 0, 0, 400, 0, 0, 0, 0, 4, 0, 3, 18, "times new roman");
	if (font == NULL) {
		DeleteDC(screenDc);
		return 0;
	}
	oldFont = SelectObject(screenDc, font);
	SetMapMode(screenDc, MM_TEXT);
	SetTextCharacterExtra(screenDc, 0);
	SetTextColor(screenDc, 0xFFFFFF);
	SetBkColor(screenDc, 0);
	SetBkMode(screenDc, OPAQUE);
	DrawTextA(screenDc, text, strlen(text), (RECT*)&screenRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
	if (overlayText != NULL) {
		SetTextColor(screenDc, 0x0000FF);
		DrawTextA(screenDc, overlayText, -1, (RECT*)&screenRect, DT_CENTER | DT_SINGLELINE);
		DrawTextA(screenDc, overlayText, -1, (RECT*)&screenRect, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
	}
	SelectObject(screenDc, oldFont);
	DeleteObject(font);
	DeleteDC(screenDc);
	return 1;
#endif
}

// FUNCTION: XWA 0x5402C0
int FrontendDisplay_ClearSecondaryDisplayGdi(const FrontendRect* unusedRect) {
#ifdef XWA_MODERN
	(void)unusedRect;
	return 0;
#else
	void* screenDc;
	FrontendRect screenRect;

	(void)unusedRect;

	if (!g_frontState.secondaryDirectDrawActive) {
		return 0;
	}
	screenDc = CreateDCA("DISPLAY", NULL, NULL, NULL);
	if (screenDc == NULL) {
		return 0;
	}
	SelectObject(screenDc, GetStockObject(BLACK_BRUSH));
	FrontendDraw_RectAssign(&screenRect, 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
	Rectangle(screenDc, screenRect.left, screenRect.top, screenRect.right, screenRect.bottom);
	DeleteDC(screenDc);
	return 1;
#endif
}

// FUNCTION: XWA 0x53E710
int FrontendDisplay_ShowGameMessageBox(const char* message) {
	int wasLocked;

	wasLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	if (g_frontState.directDraw) {
		g_frontState.directDraw->lpVtbl->FlipToGDISurface(g_frontState.directDraw);
	}
	MessageBoxA(g_frontState.hWnd, message, "X-Wing Alliance", 0x30);
	if (wasLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x53F730
void FrontendDisplay_GetScreenClipRect(FrontendRect* outRect) {
	FrontendDraw_RectAssign(outRect, g_frontState.clipMinX, g_frontState.clipMinY, g_frontState.clipMaxX,
							g_frontState.clipMaxY);
}

// FUNCTION: XWA 0x53F760
void FrontendDisplay_ResetScreenClipRect(void) {
	g_frontState.clipMinX = 0;
	g_frontState.clipMinY = 0;
	g_frontState.clipMaxX = FRONTEND_DISPLAY_WIDTH - 1;
	g_frontState.clipMaxY = FRONTEND_DISPLAY_HEIGHT - 1;
}

// FUNCTION: XWA 0x53F790
void FrontendDisplay_SetScreenClipRect640x480(const FrontendRect* src) {
	FrontendRect rect;

	FrontendDraw_RectCopy(&rect, src);
	if (rect.left < 0) {
		rect.left = 0;
	}

	if (rect.top < 0) {
		rect.top = 0;
	}

	if (rect.right >= 640) {
		rect.right = 639;
	}

	if (rect.bottom >= 480) {
		rect.bottom = 479;
	}

	if (rect.right >= rect.left && rect.bottom >= rect.top) {
		g_frontState.clipMinX = rect.left;
		g_frontState.clipMinY = rect.top;
		g_frontState.clipMaxX = rect.right;
		g_frontState.clipMaxY = rect.bottom;
	}
}

/* Reimplements FrontendDisplay_GetReactivatedFlag @ 0x540D30. The flag is set
   when the frontend regains focus and cleared after one screen update slice. */
// FUNCTION: XWA 0x540D30
int FrontendDisplay_GetReactivatedFlag(void) { return g_frontState.frontendDisplayReactivated; }

// FUNCTION: XWA 0x540360
int FrontendDisplay_SetDirtyRectBlitEnabled(unsigned char enabled) {
	g_frontState.dirtyRectBlitEnabled = enabled;
	return 1;
}

// FUNCTION: XWA 0x53F820
int FrontendDisplay_SetFrameRate(int fps) {
	g_frontState.frameIntervalMs = 1000 / fps;
	return g_frontState.frameIntervalMs;
}

#ifndef XWA_MODERN
/* Handles the window messages, and waits while another program is in front. */
// FUNCTION: XWA 0x540A80
int FrontendDisplay_PumpMessagesUntilAppActive(void) {
	MSG message;

	for (;;) {
		if (PeekMessageA(&message, NULL, 0, 0, 0)) {
			if (!GetMessageA(&message, NULL, 0, 0)) {
				return message.wParam;
			}
			TranslateMessage(&message);
			DispatchMessageA(&message);
		} else if (g_frontState.appActive) {
			return 1;
		}
	}
}

/* Waits for the time of the next frame, shows the last frame, then draws the
   new one. Returns 1 when the screen is done, 2 when the window has closed, and
   0 otherwise. The port runs its frames in xwa_runtime. */
// FUNCTION: XWA 0x53FD00
int FrontendDisplay_RunFrame(void) {
	FrontendScreenExitFn exitFn;
	MSG message;
	int lastTick;
	int tick;
	int framePresented;
	int result;

	framePresented = 0;
	lastTick = GetTickCount();
	while (1) {
		if (g_frontState.appActive) {
			if (framePresented) {
				break;
			}

			FrontendFileStream_ServiceSlots();
			if (PeekMessageA(&message, NULL, 0, 0, 0)) {
				if (g_configRestrictedOptionsModalActive) {
					if (message.message != WM_ACTIVATEAPP && message.message != WM_KILLFOCUS &&
						message.message != WM_ACTIVATE && message.message != WM_CANCELMODE &&
						message.message != WM_NCACTIVATE && message.message != WM_MOUSEACTIVATE) {
						if (!GetMessageA(&message, NULL, 0, 0)) {
							return 2;
						}
						TranslateMessage(&message);
						DispatchMessageA(&message);
					} else {
						PeekMessageA(&message, NULL, 0, 0, PM_REMOVE);
					}
				} else {
					if (!GetMessageA(&message, NULL, 0, 0)) {
						return 2;
					}
					TranslateMessage(&message);
					DispatchMessageA(&message);
				}
			} else {
				tick = GetTickCount();
				if (tick - lastTick >= g_frontState.frameIntervalMs) {
					lastTick = tick;
					FrontendDisplay_PresentFrame();
					g_frontState.dirtyRectCount = 0;
					g_frontState.dirtyRectOverflow = 0;
					framePresented = 1;
					Joystick_UpdateState(0);
					Joystick_UpdateState(1);
				}
			}
		} else {
			if (g_configRestrictedOptionsModalActive && GetForegroundWindow() != g_frontState.hWnd) {
				SetForegroundWindow(g_frontState.hWnd);
			}
			if (PeekMessageA(&message, NULL, 0, 0, 0)) {
				if (g_configRestrictedOptionsModalActive) {
					if (!GetMessageA(&message, NULL, 0, 0)) {
						return 2;
					}
					TranslateMessage(&message);
					DispatchMessageA(&message);
				} else {
					if (!GetMessageA(&message, NULL, 0, 0)) {
						return 2;
					}
					TranslateMessage(&message);
					DispatchMessageA(&message);
				}
			}
		}
	}

	if (g_frontState.glyphScratchTtl) {
		memset(g_frontState.glyphScratchBuffer, 0, sizeof(g_frontState.glyphScratchBuffer));
	}
	g_frontState.cursorLabelText[0] = '\0';
	Net_PumpIncomingPackets();
	DebugPrintf();
	Music_Update();
	if (g_frontState.screenStates[g_frontState.screenStackTop].updateFn != NULL) {
		GetKeyboardState(g_frontState.keyState);
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		exitFn = g_frontState.screenStates[g_frontState.screenStackTop].exitFn;
		result = g_frontState.screenStates[g_frontState.screenStackTop].updateFn(g_frontState.frameCounter);
		if (g_frontState.screenCallbacksDirty == 1 || result == 1) {
			g_frontState.screenCallbacksDirty = 0;
			if (exitFn != NULL) {
				exitFn(g_frontState.frameCounter);
			}
		}
		FrontendDisplay_UnlockBackBuffer();
		g_frontState.frontendDisplayReactivated = 0;
		if (g_frontState.cursorVisible == 1) {
			FrontendCursor_Draw();
		}

		memset(&g_frontState.joystickButtonReleased[0], 0, 32);
		memset(&g_frontState.joystickButtonReleased[32], 0, 32);
		++g_frontState.frameCounter;
		if (result == 1) {
			return 1;
		}

		if (g_frontState.glyphScratchTtl) {
			--g_frontState.glyphScratchTtl;
		}
		g_frontState.mouseClickLatch.leftClick = 0;
		g_frontState.mouseClickLatch.rightClick = 0;
		g_frontState.mouseClickLatch.leftDblClick = 0;
		g_frontState.mouseClickLatch.rightDblClick = 0;
		if (g_frontState.cdAudioCurrentTrack && GetTickCount() > g_frontState.cdAudioTrackEndTick) {
			if (g_frontState.cdAudioLoopCurrentTrack) {
				CDAudio_PlayTrackFromTime(g_frontState.cdAudioCurrentTrack, 0, 0);
			} else {
				g_frontState.cdAudioPlaybackComplete = 1;
			}
		}
	}

	return 0;
}
#endif

// FUNCTION: XWA 0x53F810
int FrontendDisplay_GetFrameCounter(void) { return g_frontState.frameCounter; }

// FUNCTION: XWA 0x53FA50
int FrontendDisplay_GetPixelFormat555(void) { return g_frontState.pixelFormat555; }

// FUNCTION: XWA 0x50DC50
int Display_IsPixelFormat555(void) {
	if (g_flightRenderToFrontend) {
		if (g_loadingModel && g_useHardware3D) {
			return ModelTexture_IsHardwareFormat555();
		}

		return FrontendDisplay_GetPixelFormat555();
	}

	if (g_loadingModel && g_useHardware3D) {
		return ModelTexture_IsHardwareFormat555();
	}

	return g_pixelFormatCode == 555;
}

// FUNCTION: XWA 0x53FA60
int FrontendDisplay_GetDrawSurfacePitch(void) { return g_frontState.drawSurfacePitch; }

// FUNCTION: XWA 0x53FCE0
int FrontendDisplay_GetFrontendOrFlightDrawPitch(void) {
	if (g_frontState.frontSurface && Config_GetSinglePlayerHardware3D() == 1) {
		return g_frontState.frontSurfacePitch;
	}
	return g_frontState.drawSurfacePitch;
}

// FUNCTION: XWA 0x55D270
int FrontendDisplay_PackRGB(unsigned char r, unsigned char g, unsigned char b) {
	int index;
	unsigned int bestDistance;
	int bestIndex;
	FrontendPaletteEntry* entry;

	if (g_frontState.displayBpp != 8) {
		if (g_frontState.displayBpp == 16) {
			int color;

			if (g_frontState.pixelFormat555) {
				color = 32 * (r >> 3) + (g >> 3);
				return (b >> 3) + 32 * color;
			}

			color = 64 * (r >> 3) + (g >> 2);
			return (b >> 3) + 32 * color;
		}

		return g_frontState.displayBpp;
	}

	bestDistance = 0x7fffffffu;
	bestIndex = 1;
	entry = &g_frontState.displayPalette[1];
	for (index = 1; index < 256; ++entry, ++index) {
		int redDelta;
		int greenDelta;
		int blueDelta;
		unsigned int distance;

		redDelta = (int)entry->peRed - r;
		if (redDelta < 0) {
			redDelta = -redDelta;
		}

		greenDelta = (int)entry->peGreen - g;
		if (greenDelta < 0) {
			greenDelta = -greenDelta;
		}

		blueDelta = (int)entry->peBlue - b;
		if (blueDelta < 0) {
			blueDelta = -blueDelta;
		}

		distance = g_colorDistLUT[blueDelta] + g_colorDistLUT[greenDelta] + g_colorDistLUT[redDelta];
		if (distance == 0) {
			return index;
		}

		if (distance < bestDistance) {
			bestDistance = distance;
			bestIndex = index;
		}
	}

	return bestIndex;
}

// FUNCTION: XWA 0x55CCD0
DisplayDriverEntry* FrontendDisplay_GetDriverTable(unsigned int* outDriverCount) {
	*outDriverCount = g_frontState.displayDriverCount;
	return g_frontState.displayDriverTable;
}

// FUNCTION: XWA 0x55D070
int FrontendDisplay_DriverSupportsResolutionBpp(unsigned int driverIndex, int resolutionMode, int bpp) {
	if (bpp == 8) {
		if (driverIndex >= g_frontState.displayDriverCount) {
			return 0;
		}

		return g_frontState.displayDriverTable[driverIndex].supports8bpp[resolutionMode];
	}
	if (bpp == 16) {
		if (driverIndex >= g_frontState.displayDriverCount) {
			return 0;
		}

		return g_frontState.displayDriverTable[driverIndex].supports16bpp[resolutionMode];
	}

	return 0;
}
