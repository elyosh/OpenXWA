// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_cursor.h"

#include "aeron/aeron.h"

#include "xwa/assets/sprite_resource.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa_runtime/compat/win32_api.h"
#include <string.h>
#ifdef XWA_MODERN
#include "xwa_runtime/frontend/family_missions.h"
#include "xwa_runtime/snapshot/snapshot.h"
#endif

enum {
	FRONTEND_CURSOR_HOTSPOT_OFFSET = 5,
	FRONTEND_CURSOR_GROUP_ID = 15220,
};


// GLOBAL: XWA 0x603820
const FrontendCursorBitmap g_defaultCursorBitmap = { {
	0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x01, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	0x01, 0x00, 0x00, 0x01, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, 0x00, 0x00, 0x00, 0x01, 0xff, 0xff, 0xff,
	0xff, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0xff, 0xff, 0xff, 0xff, 0xff, 0x01, 0x00, 0x00, 0x00, 0x01,
	0xff, 0xff, 0x01, 0xff, 0xff, 0xff, 0x01, 0x00, 0x00, 0x01, 0xff, 0x01, 0x00, 0x01, 0xff, 0xff, 0xff,
	0x01, 0x00, 0x01, 0x01, 0x00, 0x00, 0x00, 0x01, 0xff, 0xff, 0xff, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00,
	0x00, 0x01, 0xff, 0xff, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00,
} };

static int FrontendCursor_HidePlatformCursor(void) { return Aeron_SetHostCursorVisible(0); }

// FUNCTION: XWA 0x55BB80
void FrontendCursor_Show(void) { g_frontState.cursorVisible = 1; }

// FUNCTION: XWA 0x55BB90
void FrontendCursor_Hide(void) { g_frontState.cursorVisible = 0; }

// FUNCTION: XWA 0x55BBA0
int FrontendCursor_IsVisible(void) { return g_frontState.cursorVisible; }

// FUNCTION: XWA 0x55BBF0
int FrontendCursor_SetLabel(const void* text) {
#ifdef XWA_MODERN
	size_t length;

	/* The original always copies 255 bytes, which reads past the end of a short
	   string. Copy only the string. */
	length = strnlen((const char*)text, sizeof(g_frontState.cursorLabelText) - 1);
	memcpy(g_frontState.cursorLabelText, text, length);
	g_frontState.cursorLabelText[length] = 0;
#else
	memcpy(g_frontState.cursorLabelText, text, 255);
	g_frontState.cursorLabelText[255] = 0;
#endif
	return 1;
}

// FUNCTION: XWA 0x55BA50
int* FrontendCursor_GetPos(int* outX, int* outY) {
	*outX = g_frontState.mouseX + FRONTEND_CURSOR_HOTSPOT_OFFSET;
	*outY = g_frontState.mouseY + FRONTEND_CURSOR_HOTSPOT_OFFSET;
	return outY;
}

// FUNCTION: XWA 0x55BA70
int FrontendCursor_SetPos(int x, int y) {
	x -= FRONTEND_CURSOR_HOTSPOT_OFFSET;
	y -= FRONTEND_CURSOR_HOTSPOT_OFFSET;
	if (x > 640) {
		x = 640;
	} else if (x < 0) {
		x = 0;
	}

	if (y > 480) {
		y = 480;
	} else if (y < 0) {
		y = 0;
	}

	g_frontState.mouseX = x;
	g_frontState.mouseY = y;
	return SetCursorPos(x, y);
}

// FUNCTION: XWA 0x55BBB0
int FrontendCursor_HideOsCursor(void) { return FrontendCursor_HidePlatformCursor(); }

// FUNCTION: XWA 0x55BBD0
int FrontendCursor_ShowOsCursor(void) {
	/* Intentional SDL-port deviation: legacy callers must not expose the system cursor. */
	return FrontendCursor_HidePlatformCursor();
}

// FUNCTION: XWA 0x55B5E0
void FrontendCursor_Init(void) {
	g_frontState.cursorWidth = 10;
	g_frontState.cursorHeight = 10;
	g_frontState.cursorMaskPixels = g_frontState.cursorDefaultMask.pixels;
	g_frontState.cursorSaveBuf = g_frontState.cursorDefaultSaveBuf;
	memcpy(g_frontState.cursorMaskPixels, &g_defaultCursorBitmap,
		   g_frontState.cursorWidth * g_frontState.cursorHeight);
	memset(g_frontState.cursorSpriteName, 0, sizeof(g_frontState.cursorSpriteName));
}

// FUNCTION: XWA 0x55DE20
int FrontendCursor_LoadResources(void) {
	SpriteResource_LoadGroup(FRONTEND_CURSOR_GROUP_ID);
	FrontImage_RegisterAtlasSprite("cursor", FRONTEND_CURSOR_GROUP_ID, 0x0fa2, 1);
	FrontImage_RegisterAtlasSprite("cursor1", FRONTEND_CURSOR_GROUP_ID, 0x0fa0, 1);
	FrontImage_RegisterAtlasSprite("cursor2", FRONTEND_CURSOR_GROUP_ID, 0x0fa1, 1);
	FrontImage_RegisterAtlasSprite("cursor3", FRONTEND_CURSOR_GROUP_ID, 0x0fa4, 1);
	FrontImage_RegisterAtlasSprite("famcursor", FRONTEND_CURSOR_GROUP_ID, 0x138a, 1);
	FrontImage_RegisterAtlasSprite("famcursor1", FRONTEND_CURSOR_GROUP_ID, 0x1388, 1);
	FrontImage_RegisterAtlasSprite("famcursor2", FRONTEND_CURSOR_GROUP_ID, 0x1389, 1);
	FrontImage_RegisterAtlasSprite("famcursor3", FRONTEND_CURSOR_GROUP_ID, 0x138b, 1);
	FrontImage_RegisterAtlasSprite("tsettingleftu", FRONTEND_CURSOR_GROUP_ID, 0x0f6e, 5);
	FrontImage_RegisterAtlasSprite("tsettingleftd", FRONTEND_CURSOR_GROUP_ID, 0x0f78, 1);
	FrontImage_RegisterAtlasSprite("tsettingrightu", FRONTEND_CURSOR_GROUP_ID, 0x0f82, 5);
	FrontImage_RegisterAtlasSprite("tsettingrightd", FRONTEND_CURSOR_GROUP_ID, 0x0f8c, 1);
	return 1;
}

// FUNCTION: XWA 0x55DF60
int FrontendCursor_FreeResources(void) {
	FrontImage_FreeResourceByName("cursor");
	FrontImage_FreeResourceByName("cursor1");
	FrontImage_FreeResourceByName("cursor2");
	FrontImage_FreeResourceByName("cursor3");
	FrontImage_FreeResourceByName("famcursor");
	FrontImage_FreeResourceByName("famcursor1");
	FrontImage_FreeResourceByName("famcursor2");
	FrontImage_FreeResourceByName("famcursor3");
	FrontImage_FreeResourceByName("tsettingleftu");
	FrontImage_FreeResourceByName("tsettingleftd");
	FrontImage_FreeResourceByName("tsettingrightu");
	FrontImage_FreeResourceByName("tsettingrightd");
	SpriteResource_UnloadGroup(FRONTEND_CURSOR_GROUP_ID);
	return 1;
}

// FUNCTION: XWA 0x55BAD0
int FrontendCursor_SetImageFromResourceName(char* resourceName, void* saveBuf) {
	int resourceIndex;
	ImageResource* image;
	FrontendRect out;

	resourceIndex = FrontImage_FindResourceByName(resourceName);
	if (resourceIndex == -1) {
		return 0;
	}

	image = g_frontState.resourceTable[resourceIndex].desc->image;
	FrontImage_GetResourceRect(resourceName, &out);
	if (image == 0) {
		g_frontState.cursorMaskPixels = 0;
	} else {
		g_frontState.cursorMaskPixels = image->pixels;
	}

	g_frontState.cursorSaveBuf = (unsigned char*)saveBuf;
	g_frontState.cursorWidth = out.right - out.left + 1;
	g_frontState.cursorHeight = out.bottom - out.top + 1;
	strcpy(g_frontState.cursorSpriteName, resourceName);
	return 1;
}

// FUNCTION: XWA 0x53B420
int FrontendCursor_SetImageResourceForCurrentTheme(char* name, void* outBuffer) {
	char themedName[32];

	strcpy(themedName, "fam");
	memset(themedName + 4, 0, 28);
#ifdef XWA_MODERN
	if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
	if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
		strcat(themedName, name);
		FrontendCursor_SetImageFromResourceName(themedName, outBuffer);
		return 1;
	}

	FrontendCursor_SetImageFromResourceName(name, outBuffer);
	return 1;
}

// FUNCTION: XWA 0x55B630
void FrontendCursor_Draw(void) {
	int cursorH;
	int cursorW;
	int clippedW;
	int clippedH;
	int clippedHSave;
	int rowStride;
	unsigned char* backBuf;
	unsigned char* saveDst;
	unsigned char* maskSrc;
	FrontendRect cursorRect;
	FrontendRect rect;

	if (g_frontState.mouseX < 0 || g_frontState.mouseX >= 640 || g_frontState.mouseY < 0 ||
		g_frontState.mouseY >= 480) {
		return;
	}

#ifdef XWA_MODERN
	XwaSnapshot_BeginCursor();
#endif
	cursorW = g_frontState.cursorWidth;
	cursorH = g_frontState.cursorHeight;
	rowStride = g_frontState.cursorWidth;
	cursorRect.left = 0;
	cursorRect.top = 0;
	cursorRect.right = g_frontState.cursorWidth - 1;
	cursorRect.bottom = g_frontState.cursorHeight - 1;
	FrontendDraw_RectOffsetXY(&cursorRect, g_frontState.mouseX, g_frontState.mouseY);
	FrontendDraw_RectCopy(&rect, &cursorRect);
	FrontendDraw_RectClipToBounds(&cursorRect);
	if ((unsigned int)g_frontState.dirtyRectCount > 0) {
		FrontendDraw_AddDirtyRect(&cursorRect);
	}

	clippedW = cursorRect.right - rect.right;
	clippedW += cursorW;
	clippedH = cursorRect.bottom - rect.bottom;
	clippedH += cursorH;
	clippedHSave = clippedH;
	backBuf = FrontendDisplay_LockBackBuffer();
	saveDst = g_frontState.cursorSaveBuf;
	g_drawSurfacePtr = backBuf;
	maskSrc = g_frontState.cursorMaskPixels;

	if (g_frontState.cursorSpriteName[0] != 0) {
		if (g_frontState.displayBpp != 8) {
			if (g_frontState.displayBpp == 16) {
				unsigned char* src =
					backBuf + 2 * g_frontState.mouseX + g_frontState.drawSurfacePitch * g_frontState.mouseY;

				if (clippedHSave > 0) {
					int rows = clippedHSave;

					do {
						if (clippedW > 0) {
							int i;

							for (i = 0; i < clippedW; ++i) {
								memcpy(saveDst + 2 * i, src + 2 * i, sizeof(unsigned short));
							}

							cursorW = rowStride;
						}

						saveDst += 2 * cursorW;
						src += 2 * (g_frontState.drawSurfacePitch >> 1);
						--rows;
					} while (rows);
					clippedH = clippedHSave;
				}
			}
		} else {
			unsigned char* src =
				backBuf + g_frontState.mouseX + g_frontState.drawSurfacePitch * g_frontState.mouseY;

			if (clippedH > 0) {
				int rows = clippedH;

				do {
					memcpy(saveDst, src, (size_t)clippedW);

					saveDst += rowStride;
					src += g_frontState.drawSurfacePitch;
					--rows;
				} while (rows);
				clippedH = clippedHSave;
			}
		}

		FrontImage_DrawSprite(g_frontState.cursorSpriteName, g_frontState.mouseX, g_frontState.mouseY);
	} else if (g_frontState.displayBpp != 8) {
		if (g_frontState.displayBpp == 16) {
			unsigned char* dst =
				backBuf + 2 * g_frontState.mouseX + g_frontState.drawSurfacePitch * g_frontState.mouseY;

			if (clippedH > 0) {
				int rows = clippedH;

				do {
					if (clippedW > 0) {
						int i;

						for (i = 0; i < clippedW; ++i) {
							int mask;
							unsigned short pixel;

							memcpy(saveDst + 2 * i, dst + 2 * i, sizeof(unsigned short));
							mask = maskSrc[i];
							switch (mask) {
								case 1:
									pixel = 0x001f;
									memcpy(dst + 2 * i, &pixel, sizeof(pixel));
									break;
								case 255:
									pixel = 0xffff;
									memcpy(dst + 2 * i, &pixel, sizeof(pixel));
									break;
							}
						}

						cursorW = rowStride;
						clippedH = clippedHSave;
					}

					maskSrc += cursorW;
					dst += 2 * (g_frontState.drawSurfacePitch >> 1);
					saveDst += 2 * cursorW;
					--rows;
				} while (rows);
			}
		}
	} else {
		unsigned char* dst =
			backBuf + g_frontState.mouseX + g_frontState.drawSurfacePitch * g_frontState.mouseY;

		if (clippedH > 0) {
			int rows = clippedH;

			do {
				memcpy(saveDst, dst, (size_t)clippedW);
				if (clippedW > 0) {
					int i;

					for (i = 0; i < clippedW; ++i) {
						if (maskSrc[i]) {
							dst[i] = maskSrc[i];
						}
					}
				}

				saveDst += rowStride;
				dst += g_frontState.drawSurfacePitch;
				maskSrc += rowStride;
				--rows;
			} while (rows);
			clippedH = clippedHSave;
		}
	}

	if (g_frontState.cursorLabelText[0]) {
		int labelWidth;
		int labelX;
		int labelY;
		int borderColor;
		int savedGradientBg;

		labelWidth = FrontendText_MeasureWidth(g_frontState.cursorLabelText, 12);
		labelX = g_frontState.mouseX + g_frontState.cursorWidth;
		labelY = g_frontState.mouseY + g_frontState.cursorHeight;
		if (labelX + labelWidth + 5 >= 640) {
			labelX = 634 - labelWidth;
		}

		if (labelY + 17 >= 480) {
			labelY = 462;
		}

		FrontendDraw_RectAssign(&rect, labelX, labelY, labelX + labelWidth + 5, labelY + 15);
#ifdef XWA_MODERN
		XwaSnapshot_BeginCursorLabel(rect.left, rect.top, rect.right, rect.bottom);
#endif
		borderColor = FrontendDisplay_PackRGB(0x60, 0x60, 0x60);
		FrontendDraw_Rect(&rect, 0, 0, 16, 1);
		FrontendDraw_RectOutline(&rect, 0, 0, borderColor);
		if ((unsigned int)g_frontState.dirtyRectCount > 0) {
			FrontendDraw_AddDirtyRect(&rect);
		}

		savedGradientBg = g_frontState.glyphGradientBg;
		FrontendText_SetGlyphGradientBg(0);
		++rect.top;
		FrontendText_DrawCentered(12, g_frontState.cursorLabelText, &rect, g_frontState.textColorCodes[3]);
		FrontendText_SetGlyphGradientBg(savedGradientBg);
	}

#ifdef XWA_MODERN
	XwaSnapshot_EndCursor();
#endif
	FrontendDisplay_UnlockBackBuffer();
	g_frontState.cursorPrevDrawWidth = clippedW;
	g_frontState.cursorPrevDrawX = g_frontState.mouseX;
	g_frontState.cursorPrevDrawY = g_frontState.mouseY;
	g_frontState.cursorPrevDrawHeight = clippedH;
}
