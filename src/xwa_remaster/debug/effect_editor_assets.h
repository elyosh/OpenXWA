#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_ASSETS_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_ASSETS_H

/* The assets that the effect editor offers for a layer or a look: the mod's flipbooks
 * (flight/effects/flipbooks/NAME.yaml), six-way or flat as each file's `kind` says, and volumes
 * (flight/effects/volumes/NAME.volume), found on disk, and the image groups: the original game's, and the
 * mod's atlases (resdata/atlas/group_N.yaml). A mission's own art isn't listed. */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaEffectAssetKind {
	XWA_EFFECT_ASSET_SIXWAY_FLIPBOOK = 0, /* the six-way flipbooks, lit by the scene */
	XWA_EFFECT_ASSET_FLAT_FLIPBOOK,       /* the flat flipbooks, unlit */
	XWA_EFFECT_ASSET_VOLUME,
	XWA_EFFECT_ASSET_FLIPBOOK, /* every flipbook, six-way or flat, for the lists that offer both */
	XWA_EFFECT_ASSET_KIND_COUNT
} XwaEffectAssetKind;

/* Lists the assets again from the disk. It reads each flipbook's kind again too
 * (XwaEffects_ForgetFlipbooks). A flipbook file whose kind can't be read isn't listed. */
void XwaEffectAssets_Refresh(void);
/* The names of a kind, sorted. */
int XwaEffectAssets_Count(XwaEffectAssetKind kind);
const char* XwaEffectAssets_Name(XwaEffectAssetKind kind, int index);
/* The image groups, sorted: each one's number, and its image count (0 when it isn't known). */
int XwaEffectAssets_GroupCount(void);
int XwaEffectAssets_Group(int index, int* images);

#ifdef __cplusplus
}
#endif

#endif
