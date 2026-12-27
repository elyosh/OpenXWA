#include "xwa_runtime/net/mod_checksum.h"

#include "aeron/aeron.h"
#include "aeron/collision/hash.h"
#include "aeron/config_file.h"
#include "aeron/log.h"
#include "aeron/vfs.h"
#include "xwa_runtime/models/mission_file.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/names.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	PATH_SIZE = 512,
	PLANS_SIZE_MAXIMUM = 1 << 20,
	MAP_ENTRIES_ON_STACK = 64,
	OBJECT_TYPES = 557,
};

/* What a file sets, as in the documentation of mods. A path in `skipped` only
 * changes the display or the sound, or something that multiplayer games don't
 * have. All other keys count, also the ones that this version doesn't know:
 * the check is then too strict, and not too weak. */
typedef struct FileKind {
	const char* what;
	const char* folder;
	const char* pattern;
	const char* const* skipped;
	/* When set, only these keys count. */
	const char* const* only;
	/* The files belong to the mod's models. */
	int withModels;
	/* The name of the file matters. For the others, a key inside says what the file is for. */
	int named;
} FileKind;

static const char* const s_flightSkipped[] = { "backdrops",      "camera",         "camera_shake",
											   "cockpit_lights", "hangar_crafts",  "headlights",
											   "original_films", "suns",           "speed_effect",
											   "vr_hands",       "weapons.impact", NULL };
static const char* const s_objectTypeSkipped[] = { "name", "names", "sounds_like", NULL };
static const char* const s_craftTypeSkipped[] = { "ship_list.icon", "ship_list.known", "ship_list.name",
												  "tech_room", NULL };
static const char* const s_modelSkipped[] = { "cockpit_view", "engine_glows",   "hud", "sound",
											  "surfaces",     "weapons.colors", NULL };
static const char* const s_missionSkipped[] = { "backdrops", "concourse", "craft_names", "headlights",
												"resdata",   "skins",     "sounds",      NULL };
/* The importer calculates the other values from the images, and they can differ between systems. */
static const char* const s_flipbookOnly[] = { "duration_s", NULL };
static const char* const s_volumeOnly[] = { "frames", "frame_seconds", NULL };

enum { KIND_OBJECT_TYPES = 1 };
static const FileKind s_kinds[] = {
	{ "flight.yaml", "flight", "flight.yaml", s_flightSkipped, NULL, 0, 0 },
	{ "object types", "flight/object_types", "*.yaml", s_objectTypeSkipped, NULL, 1, 0 },
	{ "craft types", "flight/craft_types", "*.yaml", s_craftTypeSkipped, NULL, 1, 0 },
	{ "models", "flight/models", "*.yaml", s_modelSkipped, NULL, 1, 1 },
	/* How long the effects last decides how long an explosion exists. */
	{ "effects", "flight/effects", "effects.yaml", NULL, NULL, 0, 0 },
	{ "flipbooks", "flight/effects/flipbooks", "*.yaml", NULL, s_flipbookOnly, 0, 1 },
	{ "volumes", "flight/effects/volumes", "*.yaml", NULL, s_volumeOnly, 0, 1 },
};
enum { KIND_COUNT = sizeof s_kinds / sizeof s_kinds[0] };

/* The settings file of one mission. It is compared after loading. */
static const FileKind s_missionKind = {
	"mission", "flight/missions", "*.yaml", s_missionSkipped, NULL, 0, 0
};

typedef struct FileList {
	char (*names)[PATH_SIZE];
	size_t count, capacity;
} FileList;

typedef struct TypeName {
	const char* name;
	int type;
} TypeName;

typedef struct Context {
	const FileKind* kind;
	/* The names of the object types in this mod, sorted. */
	TypeName names[OBJECT_TYPES];
	size_t nameCount;
	int failed;
} Context;

static int ModChecksum_AddFile(void* userdata, const AeronVfsEntry* entry) {
	FileList* list = userdata;

	if (list->count == list->capacity) {
		const size_t capacity = list->capacity ? list->capacity * 2 : 256;
		void* names = realloc(list->names, capacity * sizeof(list->names[0]));

		if (names == NULL) {
			return 0;
		}
		list->names = names;
		list->capacity = capacity;
	}
	snprintf(list->names[list->count++], PATH_SIZE, "%s", entry->name);
	return 1;
}

static int ModChecksum_FindName(const void* lhs, const void* rhs) {
	return strcmp(((const TypeName*)lhs)->name, ((const TypeName*)rhs)->name);
}

static int ModChecksum_CompareNames(const void* lhs, const void* rhs) {
	const int order = ModChecksum_FindName(lhs, rhs);
	return order != 0 ? order : ((const TypeName*)lhs)->type - ((const TypeName*)rhs)->type;
}

static int ModChecksum_CompareHashes(const void* lhs, const void* rhs) {
	const uint64_t a = *(const uint64_t*)lhs, b = *(const uint64_t*)rhs;
	return (a > b) - (a < b);
}

static uint64_t ModChecksum_HashText(char tag, const char* text) {
	return Aeron_Xxh64(text, strlen(text), (uint64_t)tag);
}

/* The hash doesn't depend on the order of `hashes`. */
static uint64_t ModChecksum_HashSet(char tag, uint64_t* hashes, size_t count) {
	qsort(hashes, count, sizeof(hashes[0]), ModChecksum_CompareHashes);
	return Aeron_Xxh64(hashes, count * sizeof(hashes[0]), (uint64_t)tag);
}

static uint64_t ModChecksum_HashNumber(double value) {
	/* 0 and -0 are the same number. */
	value += 0.0;
	return Aeron_Xxh64(&value, sizeof(value), 'n');
}

/* The name of an object type counts as its number. */
static uint64_t ModChecksum_HashString(const Context* context, const char* text) {
	const TypeName key = { text, 0 };
	const TypeName* found =
		bsearch(&key, context->names, context->nameCount, sizeof(context->names[0]), ModChecksum_FindName);
	const int32_t type = found != NULL ? found->type : -1;

	return found != NULL ? Aeron_Xxh64(&type, sizeof(type), 't') : ModChecksum_HashText('s', text);
}

static int ModChecksum_IsListed(const char* const* list, const char* parent, const char* key) {
	const size_t length = parent != NULL ? strlen(parent) : 0;

	for (; *list != NULL; ++list) {
		if (parent == NULL ? !strcmp(*list, key)
						   : !strncmp(*list, parent, length) && (*list)[length] == '.' &&
								 !strcmp(*list + length + 1, key)) {
			return 1;
		}
	}
	return 0;
}

/* `parent` is the key of `node` when `node` is in the root of the file. `depth` is 0 for the root. */
static uint64_t ModChecksum_HashNode(Context* context, const AeronConfigNode* node, const char* parent,
									 int depth) {
	const FileKind* kind = context->kind;

	switch (AeronConfigNode_Type(node)) {
		case AERON_CONFIG_BOOL:
			return Aeron_Xxh64(AeronConfigNode_Bool(node, 0) ? "1" : "0", 1, 'b');
		case AERON_CONFIG_INT:
			return ModChecksum_HashNumber((double)AeronConfigNode_Int(node, 0));
		case AERON_CONFIG_FLOAT:
			return ModChecksum_HashNumber(AeronConfigNode_Float(node, 0.0));
		case AERON_CONFIG_STRING:
			return ModChecksum_HashString(context, AeronConfigNode_String(node, ""));
		case AERON_CONFIG_SEQUENCE: {
			uint64_t hash = 'l';

			for (size_t i = 0; i < AeronConfigNode_SequenceCount(node); ++i) {
				const uint64_t item =
					ModChecksum_HashNode(context, AeronConfigNode_SequenceGet(node, i), NULL, depth + 1);
				hash = Aeron_Xxh64(&item, sizeof(item), hash);
			}
			return hash;
		}
		case AERON_CONFIG_MAP: {
			uint64_t stack[MAP_ENTRIES_ON_STACK];
			const size_t count = AeronConfigNode_MapCount(node);
			uint64_t* entries = count > MAP_ENTRIES_ON_STACK ? malloc(count * sizeof(*entries)) : stack;
			uint64_t hash;
			size_t used = 0;

			if (entries == NULL) {
				context->failed = 1;
				return 0;
			}
			for (size_t i = 0; i < count; ++i) {
				const char* key = AeronConfigNode_MapKeyAt(node, i);
				uint64_t entry[2];

				if (depth == 0 && kind->only != NULL && !ModChecksum_IsListed(kind->only, NULL, key)) {
					continue;
				}
				if ((depth == 0 || (depth == 1 && parent != NULL)) && kind->skipped != NULL &&
					ModChecksum_IsListed(kind->skipped, parent, key)) {
					continue;
				}
				entry[0] = ModChecksum_HashString(context, key);
				entry[1] = ModChecksum_HashNode(context, AeronConfigNode_MapValueAt(node, i),
												depth == 0 ? key : NULL, depth + 1);
				entries[used++] = Aeron_Xxh64(entry, sizeof(entry), 'e');
			}
			hash = ModChecksum_HashSet('m', entries, used);
			if (entries != stack) {
				free(entries);
			}
			return hash;
		}
		default:
			return 0;
	}
}

static AeronConfigFile* ModChecksum_Load(AeronVfs* vfs, const FileKind* kind, const char* name) {
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	char path[PATH_SIZE + 64];

	memset(&error, 0, sizeof(error));
	snprintf(path, sizeof(path), "%s/%s", kind->folder, name);
	if (!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_MOD, path, &file, &error)) {
		Aeron_LogWarn("xwa.network", "mod checksum: %s:%d: %s", path, error.line, error.message);
	}
	return file;
}

static void ModChecksum_SetTypeNames(Context* context, const char* const* names) {
	size_t used = 0;

	context->nameCount = 0;
	for (int type = 0; type < OBJECT_TYPES; ++type) {
		if (names[type] != NULL) {
			context->names[context->nameCount].name = names[type];
			context->names[context->nameCount++].type = type;
		}
	}
	qsort(context->names, context->nameCount, sizeof(context->names[0]), ModChecksum_CompareNames);
	/* The game doesn't accept two types with the same name. Keep the first one here, so that all systems find
	   the same type. */
	for (size_t i = 1; i < context->nameCount; ++i) {
		if (strcmp(context->names[used].name, context->names[i].name) != 0) {
			context->names[++used] = context->names[i];
		}
	}
	context->nameCount = used + 1;
}

/* Collects the names that the mod uses for the object types: the `name` of the type's file, or the stock
   name. The texts belong to `files`. */
static void ModChecksum_ReadTypeNames(Context* context, AeronConfigFile* const* files, size_t count) {
	const char* names[OBJECT_TYPES];

	for (int type = 0; type < OBJECT_TYPES; ++type) {
		names[type] = XwaNames_StockName(&g_xwaObjectTypeNames, type);
	}
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* root = AeronConfigFile_Root(files[i]);
		const char* name = AeronConfigNode_String(AeronConfigNode_MapGet(root, "name"), NULL);
		const int type = XwaNames_FindStock(
			&g_xwaObjectTypeNames, AeronConfigNode_String(AeronConfigNode_MapGet(root, "object_type"), NULL));

		if (name != NULL && type >= 0 && type < OBJECT_TYPES) {
			names[type] = name;
		}
	}
	ModChecksum_SetTypeNames(context, names);
}

/* The checksum of all files of a kind, in any order. An object type file says which type it is for with the
   stock name, which another type can have as its new name. */
static uint64_t ModChecksum_HashFiles(Context* context, AeronConfigFile* const* files, const FileList* list) {
	uint64_t* hashes;
	uint64_t hash;

	if (list->count == 0) {
		return 0;
	}
	hashes = malloc(list->count * sizeof(*hashes));
	if (hashes == NULL) {
		context->failed = 1;
		return 0;
	}
	for (size_t i = 0; i < list->count; ++i) {
		const AeronConfigNode* root = AeronConfigFile_Root(files[i]);
		/* The game ignores a file that it can't read. */
		uint64_t entry[2] = { 0, root != NULL ? ModChecksum_HashNode(context, root, NULL, 0) : 0 };

		if (context->kind == &s_kinds[KIND_OBJECT_TYPES]) {
			entry[0] = ModChecksum_HashText(
				'o', AeronConfigNode_String(AeronConfigNode_MapGet(root, "object_type"), ""));
		} else if (context->kind->named) {
			char name[PATH_SIZE];
			size_t length = 0;

			for (; list->names[i][length] != '\0'; ++length) {
				name[length] = (char)tolower((unsigned char)list->names[i][length]);
			}
			name[length] = '\0';
			entry[0] = ModChecksum_HashText('f', name);
		}
		hashes[i] = Aeron_Xxh64(entry, sizeof(entry), 'i');
	}
	hash = ModChecksum_HashSet('k', hashes, list->count);
	free(hashes);
	return hash;
}

/* The plans of the AI are in the game folder. A mod can't replace them. */
static uint64_t ModChecksum_HashPlans(void) {
	static const char* const names[] = { "paiplan.plo", "paiplan.pln" };
	uint64_t hash = 0;

	for (int i = 0; i < 2 && hash == 0; ++i) {
		uint8_t* data = NULL;
		size_t size = 0;

		if (AeronVfs_ReadAll(Aeron_GetVfs(), AERON_VFS_ROOT_ASSET, names[i], PLANS_SIZE_MAXIMUM, &data,
							 &size)) {
			hash = Aeron_Xxh64(data, size, 'p');
			free(data);
		}
	}
	return hash;
}

static int ModChecksum_Calculate(AeronVfs* vfs, char* out) {
	const uint32_t flags = AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE;
	/* Without the models of the mod, the game skips its craft files too. */
	const int withModels = XwaModelSource_ReplacementsConfigured();
	static Context context;
	AeronConfigFile** files[KIND_COUNT] = { NULL };
	FileList lists[KIND_COUNT];
	uint64_t hashes[KIND_COUNT + 1];
	char parts[KIND_COUNT * 40];
	size_t used = 0;

	memset(&context, 0, sizeof(context));
	memset(lists, 0, sizeof(lists));
	memset(out, '0', XWA_MOD_CHECKSUM_SIZE - 1);
	out[XWA_MOD_CHECKSUM_SIZE - 1] = '\0';
	parts[0] = '\0';
	for (int k = 0; k < KIND_COUNT; ++k) {
		if (s_kinds[k].withModels && !withModels) {
			continue;
		}
		/* It fails when the mod has no such folder. */
		(void)AeronVfs_Glob(vfs, AERON_VFS_ROOT_MOD, s_kinds[k].folder, s_kinds[k].pattern, flags,
							ModChecksum_AddFile, &lists[k]);
		files[k] = calloc(lists[k].count + 1, sizeof(files[k][0]));
		if (files[k] == NULL) {
			context.failed = 1;
			lists[k].count = 0;
		}
		for (size_t i = 0; i < lists[k].count; ++i) {
			files[k][i] = ModChecksum_Load(vfs, &s_kinds[k], lists[k].names[i]);
		}
	}
	if (!context.failed) {
		ModChecksum_ReadTypeNames(&context, files[KIND_OBJECT_TYPES], lists[KIND_OBJECT_TYPES].count);
		for (int k = 0; k < KIND_COUNT; ++k) {
			context.kind = &s_kinds[k];
			hashes[k] = ModChecksum_HashFiles(&context, files[k], &lists[k]);
			used += (size_t)snprintf(parts + used, sizeof(parts) - used, " %s=%08x", s_kinds[k].what,
									 (unsigned)(hashes[k] >> 32));
		}
		hashes[KIND_COUNT] = ModChecksum_HashPlans();
	}
	for (int k = 0; k < KIND_COUNT; ++k) {
		for (size_t i = 0; files[k] != NULL && i < lists[k].count; ++i) {
			AeronConfigFile_Destroy(files[k][i]);
		}
		free(files[k]);
		free(lists[k].names);
	}
	if (context.failed) {
		return 0;
	}
	snprintf(out, XWA_MOD_CHECKSUM_SIZE, "%016llx",
			 (unsigned long long)Aeron_Xxh64(hashes, sizeof(hashes), 0));
	/* The logs of two players show which files are different. */
	Aeron_LogInfo("xwa.network", "mod checksum %s:%s, AI plans=%08x", out, parts,
				  (unsigned)(hashes[KIND_COUNT] >> 32));
	return 1;
}

const char* XwaModChecksum_Running(void) {
	static char checksum[XWA_MOD_CHECKSUM_SIZE];

	if (checksum[0] == '\0') {
		(void)ModChecksum_Calculate(Aeron_GetVfs(), checksum);
	}
	return checksum;
}

int XwaModChecksum_Folder(const char* path, char* out) {
	AeronVfsConfig config;
	AeronVfs* vfs;
	int calculated = 0;

	/* Only the mod root is read. */
	memset(&config, 0, sizeof(config));
	config.asset_root = config.resource_root = config.user_root = config.temp_root = ".";
	vfs = AeronVfs_Create(&config);
	if (vfs != NULL &&
		(path[0] == '\0' ||
		 (AeronVfs_SetRoot(vfs, AERON_VFS_ROOT_MOD, path) &&
		  AeronVfs_SetRootOptions(vfs, AERON_VFS_ROOT_MOD, AERON_VFS_ROOT_OPTION_CASE_INSENSITIVE_LOOKUP)))) {
		calculated = ModChecksum_Calculate(vfs, out);
	}
	AeronVfs_Destroy(vfs);
	return calculated;
}

uint64_t XwaModChecksum_MissionSettings(const char* missionPath) {
	const char* names[OBJECT_TYPES];
	AeronConfigFile* file = NULL;
	char path[PATH_SIZE];
	Context context;
	uint64_t hash;

	if (XwaMissionFile_Load(missionPath, &file, path, sizeof(path)) != 1) {
		return 0;
	}
	for (int type = 0; type < OBJECT_TYPES; ++type) {
		names[type] = XwaNames_Name(&g_xwaObjectTypeNames, type);
	}
	memset(&context, 0, sizeof(context));
	context.kind = &s_missionKind;
	ModChecksum_SetTypeNames(&context, names);
	hash = ModChecksum_HashNode(&context, AeronConfigFile_Root(file), NULL, 0);
	AeronConfigFile_Destroy(file);
	return hash;
}

void XwaModChecksum_Label(char* out, size_t capacity, const char* name, const char* checksum) {
	char code[5] = "";

	for (int i = 0; i < 4 && checksum[i] != '\0'; ++i) {
		code[i] = (char)toupper((unsigned char)checksum[i]);
		code[i + 1] = '\0';
	}
	snprintf(out, capacity, "%s (%s)", name, code);
}
