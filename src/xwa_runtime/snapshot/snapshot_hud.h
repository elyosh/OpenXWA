#ifndef XWA_RUNTIME_SNAPSHOT_HUD_H
#define XWA_RUNTIME_SNAPSHOT_HUD_H

#ifdef XWA_MODERN
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Original-renderer hooks. Note/emit calls are valid only between
 * BeginClassicFrame and EndClassicFrame. */
void XwaSnapshotHud_BeginClassicFrame(void);
void XwaSnapshotHud_EndClassicFrame(void);
/* Replaces a pane drawn outside a normal HUD frame, preserving the completed
 * HUD. Returns nonzero when the caller must finish with EndClassicFrame. */
int XwaSnapshotHud_BeginPaneUpdate(XwaHudPaneId pane);
void XwaSnapshotHud_Reset(void);
void XwaSnapshotHud_NoteReticleReady(int slot, int ready);
void XwaSnapshotHud_NoteReticleInRange(int in_range);
void XwaSnapshotHud_NoteThreat(int slot, int state);
void XwaSnapshotHud_BeginRadar(int classic_radius);
void XwaSnapshotHud_NoteRadarBlip(uint16_t slot, uint16_t signature, int radar, int targeted, int local_x,
								  int local_y, uint16_t color_index);
void XwaSnapshotHud_NoteRadarTargetMarker(int radar, int local_x, int local_y);
void XwaSnapshotHud_NoteTargetBox(uint16_t slot, uint16_t signature, uint16_t component, uint16_t color_index,
								  int selected, int extent);
XwaHudTargetBoxLayer XwaSnapshotHud_SetTargetBoxLayer(XwaHudTargetBoxLayer layer);
void XwaSnapshotHud_NoteCrt(const XwaHudCrt* crt);
/* The CMD draws the current target's text. `damage_shown` is
   showTargetDamage in Hud_UpdateCMDText. */
void XwaSnapshotHud_NoteCmdTarget(int damage_shown);
/* The CMD draws the component line of Hud_DrawCmdTargetComponentLine, from
   the same values. */
void XwaSnapshotHud_NoteTargetComponentLine(uint16_t mesh_type, int show_percent, uint8_t percent);
void XwaSnapshotHud_PushPane(XwaHudPaneId pane, int origin_x, int origin_y, int width, int height);
void XwaSnapshotHud_PushRelativePane(XwaHudPaneId pane, int origin_x, int origin_y, int width, int height);
void XwaSnapshotHud_PopPane(void);
void XwaSnapshotHud_EmitFlightGlyph(uint8_t ch, uint8_t font_tier, int x, int y, uint8_t scale,
									uint8_t classic_w, uint32_t argb);

/* Copies the last fully completed classic HUD presentation. A frame currently
 * being built is never exposed to the triple-buffered public snapshot. */
void XwaSnapshotHud_Capture(XwaHudState* out);

#ifdef __cplusplus
}
#endif
#else
/* The original has no HUD snapshot. */
#define XwaSnapshotHud_PushPane(pane, originX, originY, width, height) ((void)0)
#define XwaSnapshotHud_PushRelativePane(pane, originX, originY, width, height) ((void)0)
#define XwaSnapshotHud_PopPane() ((void)0)
#endif

#endif
