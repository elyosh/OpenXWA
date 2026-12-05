#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_DOC_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_DOC_H

/* The effect editor's document: the mod's effects file, which is the mod tree that effects.c keeps
 * (XwaEffects_ModTree). Every edit changes that tree in place and rebuilds the effects at once, without
 * reading any file; the renderer drops what it made from the old effects on its next frame. No ImGui here.
 *
 * Undo keeps a copy of the whole mod tree from before each step, up to XWA_EFFECT_DOC_UNDO_MAX steps. A step
 * is a gesture: the edits from XwaEffectDoc_WillEdit to XwaEffectDoc_EndGesture, such as all the frames of a
 * drag. The stock tree is never changed: "Edit in mod" copies a stock entry into the mod's tree. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct AeronConfigNode;

#define XWA_EFFECT_DOC_UNDO_MAX 200
/* the bytes of the editor's own state that each undo step keeps (XwaEffectDoc_SetUiState) */
#define XWA_EFFECT_DOC_UI_STATE_MAX 2048

/* The sections of the file whose entries the library lists. The rules are fixed: the library has no new,
   duplicate, rename or Edit in mod for them, and deleting the mod's rule uses the stock rule again. */
typedef enum XwaEffectDocSection {
	XWA_EFFECT_DOC_EFFECTS = 0,
	XWA_EFFECT_DOC_EMITTERS,
	XWA_EFFECT_DOC_LIGHTS,
	XWA_EFFECT_DOC_RULES,
	XWA_EFFECT_DOC_SECTION_COUNT
} XwaEffectDocSection;

/* "effects", "emitters", "lights" or "rules". */
const char* XwaEffectDoc_SectionKey(XwaEffectDocSection section);

/* The editor opens and closes: the problems of the rebuilds go to the document while it's open. */
void XwaEffectDoc_Open(void);
void XwaEffectDoc_Close(void);

/* The editor's state that an undo step puts back, such as its selection: `capture` writes it, `restore` reads
   it, `size` bytes at most XWA_EFFECT_DOC_UI_STATE_MAX. */
void XwaEffectDoc_SetUiState(void (*capture)(void* out), void (*restore)(const void* in), size_t size);

/* ---- edits ---- */

/* The mod tree's root map, which edits change. */
struct AeronConfigNode* XwaEffectDoc_ModRoot(void);
const struct AeronConfigNode* XwaEffectDoc_StockRoot(void);
/* Call before changing the mod tree: the first edit of a gesture keeps a copy of the tree for undo. */
void XwaEffectDoc_WillEdit(void);
/* Call after changing the mod tree: rebuilds the effects, quietly. */
void XwaEffectDoc_Edited(void);
/* Ends the gesture: its edits become one undo step. */
void XwaEffectDoc_EndGesture(void);
int XwaEffectDoc_CanUndo(void);
int XwaEffectDoc_CanRedo(void);
/* Replace the mod tree with the one before or after: every node pointer into the mod tree changes. */
int XwaEffectDoc_Undo(void);
int XwaEffectDoc_Redo(void);
/* Whether the mod tree differs from the file as it was last read or saved. */
int XwaEffectDoc_Dirty(void);
/* Changes on each edit, undo, redo, save and revert. */
uint32_t XwaEffectDoc_Serial(void);

/* ---- the problems of the last rebuild ---- */

int XwaEffectDoc_ProblemCount(void);
/* Problem `index`: its message, and the node it's about, NULL when it's about no node. */
const char* XwaEffectDoc_Problem(int index, const struct AeronConfigNode** node);
/* Whether `node` is `root` or inside it. */
int XwaEffectDoc_NodeIsIn(const struct AeronConfigNode* node, const struct AeronConfigNode* root);

/* ---- entries of the effects, emitters and lights sections ---- */

/* The section's map in the mod tree, made when `create` is set and it's missing; NULL otherwise. */
struct AeronConfigNode* XwaEffectDoc_ModSection(XwaEffectDocSection section, int create);
const struct AeronConfigNode* XwaEffectDoc_StockSection(XwaEffectDocSection section);
/* Whether `name` can name an entry: lower-case letters, digits and '_', shorter than XWA_EFFECT_NAME_MAX. */
int XwaEffectDoc_ValidName(const char* name);
/* Whether either file has an entry named `name` in the section. */
int XwaEffectDoc_NameTaken(XwaEffectDocSection section, const char* name);
/* `base`, or `base_2`, `base_3`... the first that neither file has. */
void XwaEffectDoc_FreeName(XwaEffectDocSection section, const char* base, char* out, size_t size);

/* Each one is a whole edit, with its rebuild, and returns 0 when it changes nothing. */
/* Adds `value` as entry `name` of the mod's section; the section takes `value`, or the caller keeps it on 0.
 */
int XwaEffectDoc_AddEntry(XwaEffectDocSection section, const char* name, struct AeronConfigNode* value);
/* Copies the entry `name` of the mod's file, or of the stock file with `stock`, as `new_name` in the mod's.
 */
int XwaEffectDoc_Duplicate(XwaEffectDocSection section, int stock, const char* name, const char* new_name);
/* Renames the mod's entry, and the references to it in the mod's file: the rules and while_dying entries for
   an effect, the particles layers and trails for an emitter, the effects' and emitters' lights for a light.
 */
int XwaEffectDoc_Rename(XwaEffectDocSection section, const char* name, const char* new_name);
int XwaEffectDoc_Delete(XwaEffectDocSection section, const char* name);
/* Copies the stock entry into the mod's file, with the same name, which then replaces the stock one. */
int XwaEffectDoc_EditInMod(XwaEffectDocSection section, const char* name);

/* ---- the mod, saving and reverting ---- */

/* Whether a mod is loaded: saving needs one. */
int XwaEffectDoc_HasMod(void);
/* The mod's name, from its mod.yaml, or "". */
const char* XwaEffectDoc_ModName(void);
/* Whether the importer made the mod: importing it again replaces its effects file. */
int XwaEffectDoc_ModImported(void);

typedef enum XwaEffectDocSaveResult {
	XWA_EFFECT_DOC_SAVED = 0,
	/* the file on disk isn't the one that was read or last saved: nothing was written */
	XWA_EFFECT_DOC_CHANGED_ON_DISK,
	XWA_EFFECT_DOC_SAVE_FAILED,
} XwaEffectDocSaveResult;

/* Writes the mod tree to the mod's flight/effects/effects.yaml. Unless `overwrite`, it first checks that the
   file wasn't changed on disk. On failure, `message` says why, and the edits stay. */
XwaEffectDocSaveResult XwaEffectDoc_Save(int overwrite, char* message, size_t message_size);
/* Reads the files again, dropping the edits and the undo steps. */
int XwaEffectDoc_Revert(char* message, size_t message_size);

/* ---- making nodes, detached until a map or a list takes them ---- */

struct AeronConfigNode* XwaEffectDoc_NewNumber(double value, int integer);
struct AeronConfigNode* XwaEffectDoc_NewPair(double low, double high, int integer);
struct AeronConfigNode* XwaEffectDoc_NewVector(const float value[3]);
struct AeronConfigNode* XwaEffectDoc_NewString(const char* text);
struct AeronConfigNode* XwaEffectDoc_NewBool(int value);
struct AeronConfigNode* XwaEffectDoc_NewNull(void);
struct AeronConfigNode* XwaEffectDoc_NewMap(void);
struct AeronConfigNode* XwaEffectDoc_NewList(void);
/* A word of a key: true and false are booleans, the others strings. */
struct AeronConfigNode* XwaEffectDoc_NewWord(const char* word);
/* Parses YAML text, such as a key's default_yaml. NULL when it doesn't parse. */
struct AeronConfigNode* XwaEffectDoc_Parse(const char* yaml);

#ifdef __cplusplus
}
#endif

#endif
