#ifndef XWA_REMASTER_ASSETS_H
#define XWA_REMASTER_ASSETS_H

/*
 * XWA remaster 2D/flight texture resolver.
 *
 * Resolves a 2D record identity to either an authored KTX2 asset or an
 * uncompressed runtime atlas independently decoded from the original file.
 * Neither path depends on classic renderer buffers or processed resources.
 *
 * Identities are the ones the snapshot records carry:
 *   - named sprites: the SOURCE FILE key ("<dir>/<base>", stamped into
 *     records from the name->file bindings) + animation frame;
 *   - DAT atlas sprites: group id + sprite id.
 *
 * Layout consumed (exactly what tools/xwa_asset_bake emits in the mod
 * folder; hand-authored art substitutes by replacing the KTX2 at
 * the same path, any resolution — draw geometry comes from the
 * record's classic dims, never from asset dims):
 *   frontend/frontres/<dir>/sprites/<base>.ktx2         single frame
 *   frontend/frontres/<dir>/atlas/<base>.{ktx2,yaml}    packed animation
 *   frontend/frontres/<dir>/atlas/<base>/frame_NN.ktx2  oversized frames
 *   frontend/fonts/font<size>.{png,fnt}                 HD font atlas
 *   flight/fonts/font_tier_<n>.{ktx2,fnt}               HD flight font atlas
 *   resdata/atlas/group_<g>.{ktx2,yaml}                 DAT sprite group
 *
 * Substrate reused from aeron_scene: AeronImageCache,
 * AeronSpriteAtlas (layout YAML), AeronFontAtlas. Frontend and flight images
 * have separate owners, each reconciled to its corresponding classic snapshot
 * lifetime. Render paths use resident lookup and never initiate I/O or upload.
 * Classification is probed once and cached, including negative
 * results — assets dropped on disk mid-session need a restart to appear.
 */

#include <stdint.h>

#include "aeron/render.h"
#include "aeron/scene/font_atlas.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaRemasterAssets XwaRemasterAssets;
struct XwaSnapshot;

/* A loaded texture and the UV rect of a frame in it (0 to 1). w and h are
 * the frame's size in pixels, for information only. Draws take their size
 * from the record's classic size or, for frames bound to a type, from
 * classic_w and classic_h: the frame's `size` in game units, else its size
 * in pixels. */
typedef struct XwaAssetRef {
	AeronTexture* texture;
	float u0, v0, u1, v1;
	int w, h;
	int classic_w, classic_h;
	/* The frame's `light` colour in its atlas, such as a sun's, from 0 to 1
	 * per channel (sRGB). has_light is 0 when the frame has none. */
	float light[3];
	int has_light;
} XwaAssetRef;

/* `root` is the mod folder. `prefer_original_2d` changes
 * source order; the alternate source is selected only when the first is absent. */
XwaRemasterAssets* XwaRemasterAssets_Create(const char* root, int prefer_original_2d);
void XwaRemasterAssets_Destroy(XwaRemasterAssets* a);

/* Frontend residency mirrors the classic named-resource and DAT-group sets.
 * Sync performs all I/O/upload before reconstruction; sprite and font entry
 * points are lookup-only. */
int XwaRemasterAssets_FrontendAssetsNeedSync(const XwaRemasterAssets* a, const struct XwaSnapshot* snapshot);
int XwaRemasterAssets_SyncFrontendAssets(XwaRemasterAssets* a, AeronCommandBuffer* cmd,
										 const struct XwaSnapshot* snapshot);
int XwaRemasterAssets_FrontendSprite(XwaRemasterAssets* a, const char* file_key, int frame, XwaAssetRef* out);
int XwaRemasterAssets_FrontendAtlasSprite(XwaRemasterAssets* a, int group, int index, XwaAssetRef* out);

/* Mission-flight texture residency mirrors the classic texture-backed model
 * set. Sync performs all I/O/upload before rendering; the two lookup entry
 * points below never load and return only currently resident pages. */
int XwaRemasterAssets_FlightTexturesNeedSync(const XwaRemasterAssets* a, const struct XwaSnapshot* snapshot);
int XwaRemasterAssets_SyncFlightTextures(XwaRemasterAssets* a, AeronCommandBuffer* cmd,
										 const struct XwaSnapshot* snapshot);
/* Publish synchronization generations only after SDL accepts the upload
 * command buffer. Renderer failures terminate the process and are never
 * committed. */
void XwaRemasterAssets_CommitFrontendAssets(XwaRemasterAssets* a, uint64_t generation);
void XwaRemasterAssets_CommitFlightTextures(XwaRemasterAssets* a, uint64_t generation);
int XwaRemasterAssets_FlightAtlasFrame(XwaRemasterAssets* a, int group, int frame_index0, XwaAssetRef* out);
/* The image group number used for the flat flipbook of volume `volume_index` (XwaEffects_VolumeAt),
 * flight/effects/volumes/<name>_flipbook.yaml. It's loaded with the mission's groups. The number is negative,
 * so it can't clash with the game's image groups. */
int XwaRemasterAssets_EffectVolumeGroup(int volume_index);
/* Call after the effect files are reloaded: reloads the volumes' flat flipbooks, and loads any new image groups
 * on the next frame. */
void XwaRemasterAssets_ReloadEffectImages(XwaRemasterAssets* a);
/* For the effects' flat flipbooks, which draw image groups as the flight view does: the mission's own art that
 * group `group` comes from now, or "" for the shared atlases; whether the player prefers the original game's 2D
 * art (assets.prefer_original_2d); and the original game's pictures of a group, decoded. The last returns 0 when
 * the game has no such group. */
const char* XwaRemasterAssets_GroupArt(const XwaRemasterAssets* a, int group);
int XwaRemasterAssets_PreferOriginal2d(const XwaRemasterAssets* a);
struct Xwa2dFrameSet;
int XwaRemasterAssets_LoadOriginalGroup(XwaRemasterAssets* a, int group, struct Xwa2dFrameSet* out);
/* For a group whose mod atlas has `frame_sets`, this returns the image of
 * the set that the group draws now (XwaRemasterAssets_UpdateFrameSets). */
int XwaRemasterAssets_FlightModelFrame(XwaRemasterAssets* a, int object_type, int classic_frame_1based,
									   XwaAssetRef* out);
/* Updates the frame set choices. Call it once before each flight frame is
 * drawn. Groups with the same `shuffle` name check together, every
 * `reroll_seconds`. If none of them was drawn in the last frame, each group
 * picks again among its own images and its sets. `snapshot` gives the
 * mission index for the sets' `missions`. */
void XwaRemasterAssets_UpdateFrameSets(XwaRemasterAssets* a, const struct XwaSnapshot* snapshot);
/* Gets the DAT group and image id that a flight object type draws for a
 * frame. A single-image type gives its own image. A type drawn by frame
 * gives the id of the group's frame-th image, or the frame index when the
 * atlas has no ids. Returns 0 when the type has no texture group. */
int XwaRemasterAssets_FlightModelImageId(XwaRemasterAssets* a, int object_type, int classic_frame_1based,
										 int* out_group, int* out_image);

/* Flight HUD font tiers are process-resident. Prepare performs all three
 * loads once; FlightFont is lookup-only afterward. Atlas metrics use the
 * returned pixel scale relative to classic coordinates. */
int XwaRemasterAssets_PrepareFlightFonts(XwaRemasterAssets* a, AeronCommandBuffer* cmd);
const AeronFontAtlas* XwaRemasterAssets_FlightFont(XwaRemasterAssets* a, int tier, float* out_atlas_scale);

uint32_t XwaRemasterAssets_Generation(const XwaRemasterAssets* a);

/* Font atlas for a classic point size, or NULL when neither source loaded.
 * Both authored and runtime-original atlases use a 4x pixel scale.
 * Borrowed; owned by the resolver. */
const AeronFontAtlas* XwaRemasterAssets_FrontendFont(XwaRemasterAssets* a, int font_size,
													 float* out_atlas_scale);

/* Builds the atlas of the font that frontend/fonts/fonts.yaml sets for
 * `font_size`, with an em size of `em_pixels`, unless the original 2D art
 * is preferred. The last 16 atlases are kept. Call it outside any pass. */
void XwaRemasterAssets_PrepareFaceFont(XwaRemasterAssets* a, AeronCommandBuffer* cmd, int font_size,
									   float em_pixels);
/* The atlas that XwaRemasterAssets_PrepareFaceFont built for this size and
 * em size, or NULL. */
const AeronFontAtlas* XwaRemasterAssets_FaceFont(XwaRemasterAssets* a, int font_size, float em_pixels);
/* Work like the two functions above, for the fonts of flight/fonts/fonts.yaml. */
void XwaRemasterAssets_PrepareFlightFaceFont(XwaRemasterAssets* a, AeronCommandBuffer* cmd, int font_size,
											 float em_pixels);
const AeronFontAtlas* XwaRemasterAssets_FlightFaceFont(XwaRemasterAssets* a, int font_size, float em_pixels);

#ifdef __cplusplus
}
#endif

#endif /* XWA_REMASTER_ASSETS_H */
