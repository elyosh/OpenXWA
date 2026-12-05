#include "xwa_remaster/debug/effect_editor_assets.h"

#include "aeron/aeron.h"
#include "aeron/vfs.h"
#include "xwa/assets/sprite_resource.h"
#include "xwa_runtime/models/effects.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

typedef struct AssetNames {
	char (*names)[XWA_EFFECT_NAME_MAX];
	int count, capacity;
} AssetNames;

typedef struct AssetGroup {
	int group, images;
} AssetGroup;

static AssetNames s_names[XWA_EFFECT_ASSET_KIND_COUNT];
static AssetGroup* s_groups;
static int s_group_count, s_group_capacity;

static void Assets_AddName(AssetNames* list, const char* name, size_t length) {
	if (length == 0 || length >= XWA_EFFECT_NAME_MAX)
		return;
	if (list->count == list->capacity) {
		const int capacity = list->capacity ? list->capacity * 2 : 64;
		void* names = realloc(list->names, sizeof *list->names * (size_t)capacity);
		if (!names)
			return;
		list->names = names;
		list->capacity = capacity;
	}
	memcpy(list->names[list->count], name, length);
	list->names[list->count][length] = '\0';
	++list->count;
}

typedef struct GlobContext {
	AssetNames* list;
	const char* suffix;
} GlobContext;

/* Adds the name before the suffix of each file the glob finds. */
static int Assets_GlobName(void* user, const AeronVfsEntry* entry) {
	const GlobContext* context = user;
	const size_t length = strlen(entry->name), suffix = strlen(context->suffix);
	if (!entry->is_directory && length > suffix &&
		strcmp(entry->name + length - suffix, context->suffix) == 0)
		Assets_AddName(context->list, entry->name, length - suffix);
	return 1;
}

static void Assets_AddGroup(int group, int images) {
	if (group <= 0)
		return;
	for (int i = 0; i < s_group_count; ++i)
		if (s_groups[i].group == group) {
			if (images > s_groups[i].images)
				s_groups[i].images = images;
			return;
		}
	if (s_group_count == s_group_capacity) {
		const int capacity = s_group_capacity ? s_group_capacity * 2 : 256;
		void* groups = realloc(s_groups, sizeof *s_groups * (size_t)capacity);
		if (!groups)
			return;
		s_groups = groups;
		s_group_capacity = capacity;
	}
	s_groups[s_group_count++] = (AssetGroup) { group, images };
}

static int Assets_GlobGroup(void* user, const AeronVfsEntry* entry) {
	(void)user;
	int group = 0;
	char tail[8];
	if (!entry->is_directory && sscanf(entry->name, "group_%d%7s", &group, tail) == 2 &&
		strcmp(tail, ".yaml") == 0)
		Assets_AddGroup(group, 0);
	return 1;
}

static int Assets_CompareNames(const void* a, const void* b) {
	return strcmp((const char*)a, (const char*)b);
}

static int Assets_CompareGroups(const void* a, const void* b) {
	return ((const AssetGroup*)a)->group - ((const AssetGroup*)b)->group;
}

/* Lists in `list` the names of the mod's files in `directory` that match `pattern`, without their suffix,
   sorted. */
static void Assets_Glob(AeronVfs* vfs, AssetNames* list, const char* directory, const char* pattern,
						const char* suffix) {
	list->count = 0;
	GlobContext context = { list, suffix };
	if (AeronVfs_Exists(vfs, AERON_VFS_ROOT_MOD, directory))
		(void)AeronVfs_Glob(vfs, AERON_VFS_ROOT_MOD, directory, pattern,
							AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE, Assets_GlobName,
							&context);
	if (list->count > 1)
		qsort(list->names, (size_t)list->count, sizeof *list->names, Assets_CompareNames);
}

void XwaEffectAssets_Refresh(void) {
	AeronVfs* vfs = Aeron_GetVfs();
	/* a flipbook's kind is in its file, which may have changed since the game read it */
	XwaEffects_ForgetFlipbooks();
	AssetNames* all = &s_names[XWA_EFFECT_ASSET_FLIPBOOK];
	AssetNames* sixway = &s_names[XWA_EFFECT_ASSET_SIXWAY_FLIPBOOK];
	AssetNames* flat = &s_names[XWA_EFFECT_ASSET_FLAT_FLIPBOOK];
	Assets_Glob(vfs, all, XWA_EFFECTS_FLIPBOOK_DIR, "*.yaml", ".yaml");
	Assets_Glob(vfs, &s_names[XWA_EFFECT_ASSET_VOLUME], XWA_EFFECTS_VOLUME_DIR, "*.volume", ".volume");
	/* each flipbook goes in the list of its kind too, in the same order; a file whose kind can't be read
	   isn't listed */
	sixway->count = 0;
	flat->count = 0;
	int kept = 0;
	for (int i = 0; i < all->count; ++i) {
		const XwaEffectFlipbookKind kind = XwaEffects_FlipbookKind(all->names[i]);
		if (kind == XWA_EFFECT_FLIPBOOK_MISSING)
			continue;
		Assets_AddName(kind == XWA_EFFECT_FLIPBOOK_SIXWAY ? sixway : flat, all->names[i],
					   strlen(all->names[i]));
		if (kept != i)
			memcpy(all->names[kept], all->names[i], sizeof *all->names);
		++kept;
	}
	all->count = kept;
	s_group_count = 0;
	for (int i = 0; i < SPRITE_RESOURCE_MAX_CATALOG; ++i)
		if (g_spriteCatalog[i].spriteCount > 0)
			Assets_AddGroup(g_spriteCatalog[i].groupId, g_spriteCatalog[i].spriteCount);
	if (AeronVfs_Exists(vfs, AERON_VFS_ROOT_MOD, "resdata/atlas"))
		(void)AeronVfs_Glob(vfs, AERON_VFS_ROOT_MOD, "resdata/atlas", "group_*.yaml",
							AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE, Assets_GlobGroup, NULL);
	if (s_group_count > 1)
		qsort(s_groups, (size_t)s_group_count, sizeof *s_groups, Assets_CompareGroups);
}

int XwaEffectAssets_Count(XwaEffectAssetKind kind) {
	return kind >= 0 && kind < XWA_EFFECT_ASSET_KIND_COUNT ? s_names[kind].count : 0;
}

const char* XwaEffectAssets_Name(XwaEffectAssetKind kind, int index) {
	return index >= 0 && index < XwaEffectAssets_Count(kind) ? s_names[kind].names[index] : "";
}

int XwaEffectAssets_GroupCount(void) { return s_group_count; }

int XwaEffectAssets_Group(int index, int* images) {
	const int known = index >= 0 && index < s_group_count;
	if (images)
		*images = known ? s_groups[index].images : 0;
	return known ? s_groups[index].group : 0;
}
