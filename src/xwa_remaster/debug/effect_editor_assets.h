#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_ASSETS_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_ASSETS_H

/* The assets that the effect editor offers for a layer or a look: the mod's six-way flipbooks
 * (flight/effects/flipbooks/NAME_sixway.yaml), sprite flipbooks (NAME_sprite.yaml) and volumes
 * (flight/effects/volumes/NAME.volume), found on disk, and the image groups: the original game's, and the
 * mod's atlases (resdata/atlas/group_N.yaml). A mission's own art isn't listed. */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaEffectAssetKind {
	XWA_EFFECT_ASSET_SIXWAY = 0,
	XWA_EFFECT_ASSET_FLAT,
	XWA_EFFECT_ASSET_VOLUME,
	XWA_EFFECT_ASSET_KIND_COUNT
} XwaEffectAssetKind;

/* Lists the assets again from the disk. */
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
