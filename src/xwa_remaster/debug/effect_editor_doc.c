#include "xwa_remaster/debug/effect_editor_doc.h"

#include "aeron/aeron.h"
#include "aeron/config_file.h"
#include "aeron/log.h"
#include "aeron/vfs.h"
#include "xwa_remaster/effect_layers.h"
#include "xwa_runtime/models/effects.h"
#include "xwa_runtime/models/names.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

#define DOC_LOG "xwa.effects"
#define DOC_MAX_PROBLEMS 1000

typedef struct DocStep {
	AeronConfigFile* tree;
	uint32_t serial;
	unsigned char ui[XWA_EFFECT_DOC_UI_STATE_MAX];
} DocStep;

typedef struct DocProblem {
	const AeronConfigNode* node;
	char* message;
} DocProblem;

static struct {
	/* the steps to undo, oldest first, and to redo, the next one last */
	DocStep* undo;
	int undo_count;
	DocStep* redo;
	int redo_count;
	/* the tree before the gesture in progress, NULL when there's none */
	DocStep pending;
	/* each state of the mod tree has its own serial; the saved one is the file's */
	uint32_t serial, next_serial, saved_serial;
	/* the mod tree the history belongs to: another one means the files were read again elsewhere */
	AeronConfigFile* tree;
	DocProblem problems[DOC_MAX_PROBLEMS];
	int problem_count;
	int open;
	int has_mod, imported;
	char mod_name[128];
	void (*capture)(void*);
	void (*restore)(const void*);
	size_t ui_size;
} s_doc;

const char* XwaEffectDoc_SectionKey(XwaEffectDocSection section) {
	static const char* const keys[XWA_EFFECT_DOC_SECTION_COUNT] = { "effects", "emitters", "lights",
																	"rules" };
	return section >= 0 && section < XWA_EFFECT_DOC_SECTION_COUNT ? keys[section] : "";
}

/* ---- problems ---- */

static void Doc_ClearProblems(void) {
	for (int i = 0; i < s_doc.problem_count; ++i)
		free(s_doc.problems[i].message);
	s_doc.problem_count = 0;
}

static void Doc_ProblemSink(void* user, const AeronConfigNode* node, const char* message) {
	(void)user;
	if (!message) {
		Doc_ClearProblems();
		return;
	}
	if (s_doc.problem_count >= DOC_MAX_PROBLEMS)
		return;
	const size_t length = strlen(message);
	char* copy = malloc(length + 1);
	if (!copy)
		return;
	memcpy(copy, message, length + 1);
	s_doc.problems[s_doc.problem_count].node = node;
	s_doc.problems[s_doc.problem_count].message = copy;
	++s_doc.problem_count;
}

int XwaEffectDoc_ProblemCount(void) { return s_doc.problem_count; }

const char* XwaEffectDoc_Problem(int index, const AeronConfigNode** node) {
	if (index < 0 || index >= s_doc.problem_count) {
		if (node)
			*node = NULL;
		return "";
	}
	if (node)
		*node = s_doc.problems[index].node;
	return s_doc.problems[index].message;
}

int XwaEffectDoc_NodeIsIn(const AeronConfigNode* node, const AeronConfigNode* root) {
	if (!node || !root)
		return 0;
	if (node == root)
		return 1;
	const AeronConfigNodeType type = AeronConfigNode_Type(root);
	if (type == AERON_CONFIG_MAP) {
		for (size_t i = 0; i < AeronConfigNode_MapCount(root); ++i)
			if (XwaEffectDoc_NodeIsIn(node, AeronConfigNode_MapValueAt(root, i)))
				return 1;
	} else if (type == AERON_CONFIG_SEQUENCE) {
		for (size_t i = 0; i < AeronConfigNode_SequenceCount(root); ++i)
			if (XwaEffectDoc_NodeIsIn(node, AeronConfigNode_SequenceGet(root, i)))
				return 1;
	}
	return 0;
}

/* ---- the history ---- */

static void Doc_FreeSteps(DocStep* steps, int* count) {
	for (int i = 0; i < *count; ++i)
		AeronConfigFile_Destroy(steps[i].tree);
	*count = 0;
}

static void Doc_ForgetHistory(void) {
	Doc_FreeSteps(s_doc.undo, &s_doc.undo_count);
	Doc_FreeSteps(s_doc.redo, &s_doc.redo_count);
	AeronConfigFile_Destroy(s_doc.pending.tree);
	s_doc.pending.tree = NULL;
}

/* A copy of the mod tree as it is now, with the editor's state. */
static int Doc_TakeStep(DocStep* step) {
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	step->tree = NULL;
	if (!AeronConfigFile_Clone(XwaEffects_ModTree(), &step->tree, &error)) {
		Aeron_LogWarn(DOC_LOG, "effect editor: can't copy the tree, so this change has no undo step: %s",
					  error.message);
		step->tree = NULL;
		return 0;
	}
	step->serial = s_doc.serial;
	if (s_doc.capture)
		s_doc.capture(step->ui);
	return 1;
}

static void Doc_Push(DocStep* steps, int* count, const DocStep* step) {
	if (*count == XWA_EFFECT_DOC_UNDO_MAX) {
		AeronConfigFile_Destroy(steps[0].tree);
		memmove(steps, steps + 1, sizeof *steps * (size_t)(XWA_EFFECT_DOC_UNDO_MAX - 1));
		--*count;
	}
	steps[(*count)++] = *step;
}

void XwaEffectDoc_SetUiState(void (*capture)(void*), void (*restore)(const void*), size_t size) {
	s_doc.capture = capture;
	s_doc.restore = restore;
	s_doc.ui_size = size <= XWA_EFFECT_DOC_UI_STATE_MAX ? size : 0;
	if (!s_doc.ui_size)
		s_doc.capture = NULL, s_doc.restore = NULL;
}

AeronConfigNode* XwaEffectDoc_ModRoot(void) { return AeronConfigFile_MutableRoot(XwaEffects_ModTree()); }

const AeronConfigNode* XwaEffectDoc_StockRoot(void) { return AeronConfigFile_Root(XwaEffects_StockTree()); }

void XwaEffectDoc_WillEdit(void) {
	if (s_doc.pending.tree)
		return;
	Doc_TakeStep(&s_doc.pending);
	s_doc.serial = ++s_doc.next_serial;
}

/* The renderer drops what it made from the old effects on its next frame. */
static void Doc_Rebuild(void) {
	if (XwaEffects_Rebuild(1) >= 0)
		XwaEffectLayers_RequestRebuild();
	s_doc.tree = XwaEffects_ModTree();
}

void XwaEffectDoc_Edited(void) { Doc_Rebuild(); }

void XwaEffectDoc_EndGesture(void) {
	if (!s_doc.pending.tree)
		return;
	Doc_Push(s_doc.undo, &s_doc.undo_count, &s_doc.pending);
	s_doc.pending.tree = NULL;
	Doc_FreeSteps(s_doc.redo, &s_doc.redo_count);
}

int XwaEffectDoc_CanUndo(void) { return s_doc.undo_count > 0 || s_doc.pending.tree != NULL; }

int XwaEffectDoc_CanRedo(void) { return s_doc.redo_count > 0 && !s_doc.pending.tree; }

/* Moves the last step of `from` in place of the mod tree, and the mod tree to `to`. */
static int Doc_Swap(DocStep* from, int* from_count, DocStep* to, int* to_count) {
	if (*from_count == 0)
		return 0;
	DocStep now;
	if (!Doc_TakeStep(&now))
		return 0;
	DocStep step = from[--*from_count];
	if (XwaEffects_ReplaceModTree(step.tree, 1) < 0) {
		AeronConfigFile_Destroy(step.tree);
		AeronConfigFile_Destroy(now.tree);
		return 0;
	}
	XwaEffectLayers_RequestRebuild();
	s_doc.tree = XwaEffects_ModTree();
	Doc_Push(to, to_count, &now);
	s_doc.serial = step.serial;
	if (s_doc.restore)
		s_doc.restore(step.ui);
	return 1;
}

int XwaEffectDoc_Undo(void) {
	XwaEffectDoc_EndGesture();
	return Doc_Swap(s_doc.undo, &s_doc.undo_count, s_doc.redo, &s_doc.redo_count);
}

int XwaEffectDoc_Redo(void) {
	if (s_doc.pending.tree)
		return 0;
	return Doc_Swap(s_doc.redo, &s_doc.redo_count, s_doc.undo, &s_doc.undo_count);
}

int XwaEffectDoc_Dirty(void) { return s_doc.serial != s_doc.saved_serial; }

uint32_t XwaEffectDoc_Serial(void) { return s_doc.serial; }

/* ---- the mod ---- */

static void Doc_ReadMod(void) {
	AeronVfs* vfs = Aeron_GetVfs();
	s_doc.has_mod = AeronVfs_Exists(vfs, AERON_VFS_ROOT_MOD, "mod.yaml");
	s_doc.imported = 0;
	s_doc.mod_name[0] = '\0';
	if (!s_doc.has_mod)
		return;
	AeronConfigFile* manifest = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_MOD, "mod.yaml", &manifest, &error))
		return;
	const char* name = AeronConfigFile_GetString(manifest, "name", NULL);
	snprintf(s_doc.mod_name, sizeof s_doc.mod_name, "%s", name ? name : "");
	s_doc.imported = AeronConfigFile_Has(manifest, "imported");
	AeronConfigFile_Destroy(manifest);
}

int XwaEffectDoc_HasMod(void) { return s_doc.has_mod; }

const char* XwaEffectDoc_ModName(void) { return s_doc.mod_name; }

int XwaEffectDoc_ModImported(void) { return s_doc.imported; }

void XwaEffectDoc_Open(void) {
	if (!s_doc.undo)
		s_doc.undo = calloc(XWA_EFFECT_DOC_UNDO_MAX, sizeof *s_doc.undo);
	if (!s_doc.redo)
		s_doc.redo = calloc(XWA_EFFECT_DOC_UNDO_MAX, sizeof *s_doc.redo);
	/* the files were read again since the editor last closed: its history is for other trees */
	if (s_doc.tree != XwaEffects_ModTree()) {
		Doc_ForgetHistory();
		s_doc.serial = s_doc.saved_serial = ++s_doc.next_serial;
	}
	Doc_ReadMod();
	s_doc.open = 1;
	XwaEffects_SetProblemSink(Doc_ProblemSink, NULL);
	/* gets the problems as they are now */
	Doc_Rebuild();
}

void XwaEffectDoc_Close(void) {
	XwaEffectDoc_EndGesture();
	XwaEffects_SetProblemSink(NULL, NULL);
	Doc_ClearProblems();
	s_doc.open = 0;
}

/* ---- making nodes ---- */

AeronConfigNode* XwaEffectDoc_NewNumber(double value, int integer) {
	AeronConfigValue v;
	memset(&v, 0, sizeof v);
	if (integer) {
		v.type = AERON_CONFIG_INT;
		v.value.int_value = (int64_t)(value < 0.0 ? value - 0.5 : value + 0.5);
	} else {
		v.type = AERON_CONFIG_FLOAT;
		v.value.float_value = value;
	}
	return AeronConfigNode_Create(&v);
}

AeronConfigNode* XwaEffectDoc_NewPair(double low, double high, int integer) {
	AeronConfigNode* list = XwaEffectDoc_NewList();
	AeronConfigNode* a = XwaEffectDoc_NewNumber(low, integer);
	AeronConfigNode* b = XwaEffectDoc_NewNumber(high, integer);
	if (!list || !a || !b || !AeronConfigNode_SequenceInsertAt(list, 0, a)) {
		AeronConfigNode_Free(list);
		AeronConfigNode_Free(a);
		AeronConfigNode_Free(b);
		return NULL;
	}
	if (!AeronConfigNode_SequenceInsertAt(list, 1, b)) {
		AeronConfigNode_Free(list);
		AeronConfigNode_Free(b);
		return NULL;
	}
	return list;
}

AeronConfigNode* XwaEffectDoc_NewVector(const float value[3]) {
	AeronConfigNode* list = XwaEffectDoc_NewList();
	for (int i = 0; list && i < 3; ++i) {
		AeronConfigNode* item = XwaEffectDoc_NewNumber(value[i], 0);
		if (!item || !AeronConfigNode_SequenceInsertAt(list, (size_t)i, item)) {
			AeronConfigNode_Free(item);
			AeronConfigNode_Free(list);
			return NULL;
		}
	}
	return list;
}

AeronConfigNode* XwaEffectDoc_NewString(const char* text) {
	AeronConfigValue v;
	memset(&v, 0, sizeof v);
	v.type = AERON_CONFIG_STRING;
	v.value.string_value = text ? text : "";
	return AeronConfigNode_Create(&v);
}

AeronConfigNode* XwaEffectDoc_NewBool(int value) {
	AeronConfigValue v;
	memset(&v, 0, sizeof v);
	v.type = AERON_CONFIG_BOOL;
	v.value.bool_value = value != 0;
	return AeronConfigNode_Create(&v);
}

AeronConfigNode* XwaEffectDoc_NewNull(void) {
	AeronConfigValue v;
	memset(&v, 0, sizeof v);
	v.type = AERON_CONFIG_NULL;
	return AeronConfigNode_Create(&v);
}

AeronConfigNode* XwaEffectDoc_NewMap(void) {
	AeronConfigValue v;
	memset(&v, 0, sizeof v);
	v.type = AERON_CONFIG_MAP;
	return AeronConfigNode_Create(&v);
}

AeronConfigNode* XwaEffectDoc_NewList(void) {
	AeronConfigValue v;
	memset(&v, 0, sizeof v);
	v.type = AERON_CONFIG_SEQUENCE;
	return AeronConfigNode_Create(&v);
}

AeronConfigNode* XwaEffectDoc_NewWord(const char* word) {
	if (strcmp(word, "true") == 0 || strcmp(word, "false") == 0)
		return XwaEffectDoc_NewBool(word[0] == 't');
	return XwaEffectDoc_NewString(word);
}

AeronConfigNode* XwaEffectDoc_Parse(const char* yaml) {
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!yaml || !AeronConfigFile_LoadYamlMemory(AERON_VFS_ROOT_MOD, XWA_EFFECTS_MOD_PATH, yaml, strlen(yaml),
												 &file, &error))
		return NULL;
	AeronConfigNode* copy = AeronConfigNode_Copy(AeronConfigFile_Root(file));
	AeronConfigFile_Destroy(file);
	return copy;
}

/* ---- entries ---- */

AeronConfigNode* XwaEffectDoc_ModSection(XwaEffectDocSection section, int create) {
	AeronConfigNode* root = XwaEffectDoc_ModRoot();
	const char* key = XwaEffectDoc_SectionKey(section);
	const size_t index = AeronConfigNode_MapFindIndex(root, key);
	if (index != SIZE_MAX) {
		AeronConfigNode* map = AeronConfigNode_MapValueAtMutable(root, index);
		if (AeronConfigNode_Type(map) == AERON_CONFIG_MAP)
			return map;
		/* `effects:` with nothing after it */
		if (create && AeronConfigNode_Type(map) == AERON_CONFIG_NULL) {
			AeronConfigNode* empty = XwaEffectDoc_NewMap();
			if (empty && AeronConfigNode_MapSet(root, key, empty))
				return AeronConfigNode_MapValueAtMutable(root, index);
			AeronConfigNode_Free(empty);
		}
		return NULL;
	}
	if (!create)
		return NULL;
	AeronConfigNode* map = XwaEffectDoc_NewMap();
	if (!map || !AeronConfigNode_MapSet(root, key, map)) {
		AeronConfigNode_Free(map);
		return NULL;
	}
	return AeronConfigNode_MapValueAtMutable(root, AeronConfigNode_MapFindIndex(root, key));
}

const AeronConfigNode* XwaEffectDoc_StockSection(XwaEffectDocSection section) {
	const AeronConfigNode* map =
		AeronConfigNode_MapGet(XwaEffectDoc_StockRoot(), XwaEffectDoc_SectionKey(section));
	return AeronConfigNode_Type(map) == AERON_CONFIG_MAP ? map : NULL;
}

int XwaEffectDoc_ValidName(const char* name) {
	return name && name[0] && strlen(name) < XWA_EFFECT_NAME_MAX && XwaNames_ValidName(name);
}

int XwaEffectDoc_NameTaken(XwaEffectDocSection section, const char* name) {
	return AeronConfigNode_MapGet(XwaEffectDoc_ModSection(section, 0), name) != NULL ||
		   AeronConfigNode_MapGet(XwaEffectDoc_StockSection(section), name) != NULL;
}

void XwaEffectDoc_FreeName(XwaEffectDocSection section, const char* base, char* out, size_t size) {
	char stem[XWA_EFFECT_NAME_MAX];
	snprintf(stem, sizeof stem, "%s", base && base[0] ? base : "new");
	/* duplicating name_2 gives name_3, not name_2_2 */
	char* tail = strrchr(stem, '_');
	if (tail && tail[1]) {
		char* end = NULL;
		const long number = strtol(tail + 1, &end, 10);
		if (end && *end == '\0' && number > 1)
			*tail = '\0';
	}
	snprintf(out, size, "%s", stem);
	for (int n = 2; XwaEffectDoc_NameTaken(section, out) && n < 10000; ++n) {
		char suffix[16];
		snprintf(suffix, sizeof suffix, "_%d", n);
		const size_t keep =
			strlen(suffix) < XWA_EFFECT_NAME_MAX - 1 ? XWA_EFFECT_NAME_MAX - 1 - strlen(suffix) : 0;
		snprintf(out, size, "%.*s%s", (int)keep, stem, suffix);
	}
}

int XwaEffectDoc_AddEntry(XwaEffectDocSection section, const char* name, AeronConfigNode* value) {
	if (!value || !XwaEffectDoc_ValidName(name) ||
		AeronConfigNode_MapGet(XwaEffectDoc_ModSection(section, 0), name))
		return 0;
	XwaEffectDoc_WillEdit();
	AeronConfigNode* map = XwaEffectDoc_ModSection(section, 1);
	if (!map || !AeronConfigNode_MapSet(map, name, value))
		return 0;
	XwaEffectDoc_Edited();
	return 1;
}

int XwaEffectDoc_Duplicate(XwaEffectDocSection section, int stock, const char* name, const char* new_name) {
	const AeronConfigNode* from = AeronConfigNode_MapGet(
		stock ? XwaEffectDoc_StockSection(section) : XwaEffectDoc_ModSection(section, 0), name);
	AeronConfigNode* copy = from ? AeronConfigNode_Copy(from) : NULL;
	if (!XwaEffectDoc_AddEntry(section, new_name, copy)) {
		AeronConfigNode_Free(copy);
		return 0;
	}
	return 1;
}

/* Whether the string at `key` of a map that is the value of `parent_key` names an entry of `section`. Under
   the rules, every string is an effect's name. */
static int Doc_Refers(XwaEffectDocSection section, const char* key, const char* parent_key, int in_rules) {
	switch (section) {
		case XWA_EFFECT_DOC_EFFECTS:
			return in_rules || (key && strcmp(key, "effect") == 0);
		case XWA_EFFECT_DOC_EMITTERS:
			return key && (strcmp(key, "particles") == 0 || strcmp(key, "trail") == 0);
		case XWA_EFFECT_DOC_LIGHTS:
			return key && (strcmp(key, "light") == 0 ||
						   (strcmp(key, "from") == 0 && parent_key && strcmp(parent_key, "light") == 0));
		default:
			return 0;
	}
}

/* Renames the references to `name` in `node`, which is the value of `key` in a map that is the value of
   `parent_key`. Returns how many it renamed. */
static int Doc_RenameIn(AeronConfigNode* node, const char* key, const char* parent_key, int in_rules,
						XwaEffectDocSection section, const char* name, const char* new_name) {
	int renamed = 0;
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	if (type == AERON_CONFIG_STRING) {
		if (strcmp(AeronConfigNode_String(node, ""), name) == 0 &&
			Doc_Refers(section, key, parent_key, in_rules)) {
			AeronConfigValue v;
			memset(&v, 0, sizeof v);
			v.type = AERON_CONFIG_STRING;
			v.value.string_value = new_name;
			renamed += AeronConfigNode_SetValue(node, &v);
		}
	} else if (type == AERON_CONFIG_MAP) {
		for (size_t i = 0; i < AeronConfigNode_MapCount(node); ++i)
			renamed +=
				Doc_RenameIn(AeronConfigNode_MapValueAtMutable(node, i), AeronConfigNode_MapKeyAt(node, i),
							 key, in_rules, section, name, new_name);
	} else if (type == AERON_CONFIG_SEQUENCE) {
		for (size_t i = 0; i < AeronConfigNode_SequenceCount(node); ++i)
			renamed += Doc_RenameIn(AeronConfigNode_SequenceGetMutable(node, i), key, parent_key, in_rules,
									section, name, new_name);
	}
	return renamed;
}

int XwaEffectDoc_Rename(XwaEffectDocSection section, const char* name, const char* new_name) {
	AeronConfigNode* map = XwaEffectDoc_ModSection(section, 0);
	const size_t index = AeronConfigNode_MapFindIndex(map, name);
	if (index == SIZE_MAX || !XwaEffectDoc_ValidName(new_name) || strcmp(name, new_name) == 0 ||
		AeronConfigNode_MapGet(map, new_name))
		return 0;
	XwaEffectDoc_WillEdit();
	if (!AeronConfigNode_MapRenameAt(map, index, new_name))
		return 0;
	AeronConfigNode* root = XwaEffectDoc_ModRoot();
	int references = 0;
	for (size_t i = 0; i < AeronConfigNode_MapCount(root); ++i) {
		const char* key = AeronConfigNode_MapKeyAt(root, i);
		const int in_rules = strcmp(key, "rules") == 0;
		if (in_rules || strcmp(key, "effects") == 0 || strcmp(key, "emitters") == 0)
			references += Doc_RenameIn(AeronConfigNode_MapValueAtMutable(root, i), key, NULL, in_rules,
									   section, name, new_name);
	}
	Aeron_LogInfo(DOC_LOG, "effect editor: %s %s renamed %s, with %d references",
				  XwaEffectDoc_SectionKey(section), name, new_name, references);
	XwaEffectDoc_Edited();
	return 1;
}

int XwaEffectDoc_Delete(XwaEffectDocSection section, const char* name) {
	AeronConfigNode* map = XwaEffectDoc_ModSection(section, 0);
	const size_t index = AeronConfigNode_MapFindIndex(map, name);
	if (index == SIZE_MAX)
		return 0;
	XwaEffectDoc_WillEdit();
	if (!AeronConfigNode_MapRemoveAt(map, index))
		return 0;
	XwaEffectDoc_Edited();
	return 1;
}

int XwaEffectDoc_EditInMod(XwaEffectDocSection section, const char* name) {
	const AeronConfigNode* stock = AeronConfigNode_MapGet(XwaEffectDoc_StockSection(section), name);
	if (!stock || AeronConfigNode_MapGet(XwaEffectDoc_ModSection(section, 0), name))
		return 0;
	return XwaEffectDoc_Duplicate(section, 1, name, name);
}

/* ---- saving and reverting ---- */

XwaEffectDocSaveResult XwaEffectDoc_Save(int overwrite, char* message, size_t message_size) {
	AeronVfs* vfs = Aeron_GetVfs();
	message[0] = '\0';
	if (!s_doc.has_mod) {
		snprintf(message, message_size, "No mod is loaded, so there's nowhere to save the changes.");
		return XWA_EFFECT_DOC_SAVE_FAILED;
	}
	XwaEffectDoc_EndGesture();
	if (!overwrite) {
		const uint8_t* kept = NULL;
		size_t kept_size = 0;
		const int existed = XwaEffects_ModFileBytes(&kept, &kept_size);
		uint8_t* disk = NULL;
		size_t disk_size = 0;
		int exists = AeronVfs_ReadAll(vfs, AERON_VFS_ROOT_MOD, XWA_EFFECTS_MOD_PATH, 0, &disk, &disk_size);
		if (!exists) {
			AeronFileInfo info;
			memset(&info, 0, sizeof info);
			exists = AeronVfs_Stat(vfs, AERON_VFS_ROOT_MOD, XWA_EFFECTS_MOD_PATH, &info) && info.exists;
		}
		const int changed =
			exists != existed ||
			(exists && (disk_size != kept_size || (disk_size && memcmp(disk, kept, disk_size) != 0)));
		free(disk);
		if (changed) {
			snprintf(message, message_size, "%s %s since it was loaded or saved.", XWA_EFFECTS_MOD_PATH,
					 exists ? (existed ? "changed on disk" : "was created on disk")
							: "was deleted from disk");
			return XWA_EFFECT_DOC_CHANGED_ON_DISK;
		}
	}
	char* text = NULL;
	size_t size = 0;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	/* the file's sections and their entries are always written in block style */
	if (!AeronConfigFile_SerializeYamlStyled(XwaEffects_ModTree(), 3, &text, &size, &error)) {
		snprintf(message, message_size, "Can't write the effects as YAML: %s", error.message);
		return XWA_EFFECT_DOC_SAVE_FAILED;
	}
	if (!AeronVfs_CreateDirectory(vfs, AERON_VFS_ROOT_MOD, "flight/effects") ||
		!AeronVfs_WriteAllAtomic(vfs, AERON_VFS_ROOT_MOD, XWA_EFFECTS_MOD_PATH, text, size)) {
		snprintf(message, message_size, "Can't write %s in the mod's folder. Your changes are kept.",
				 XWA_EFFECTS_MOD_PATH);
		AeronConfigFile_FreeSerialized(text);
		return XWA_EFFECT_DOC_SAVE_FAILED;
	}
	XwaEffects_SetModFileBytes(text, size);
	AeronConfigFile_FreeSerialized(text);
	s_doc.saved_serial = s_doc.serial;
	Aeron_LogInfo(DOC_LOG, "effect editor: saved %s (%zu bytes)", XWA_EFFECTS_MOD_PATH, size);
	snprintf(message, message_size, "Saved %s.", XWA_EFFECTS_MOD_PATH);
	return XWA_EFFECT_DOC_SAVED;
}

int XwaEffectDoc_Revert(char* message, size_t message_size) {
	message[0] = '\0';
	XwaEffectDoc_EndGesture();
	if (!XwaEffects_Reload(message, message_size))
		return 0;
	XwaEffectLayers_RequestRebuild();
	Doc_ForgetHistory();
	s_doc.tree = XwaEffects_ModTree();
	s_doc.serial = s_doc.saved_serial = ++s_doc.next_serial;
	snprintf(message, message_size, "Reloaded %s.", XWA_EFFECTS_MOD_PATH);
	return 1;
}
