#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_INTERNAL_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_INTERNAL_H

/*
 * Shared by the effect editor's files (effect_editor*.cpp). C++ only, built only with the debug UI.
 *
 * The editor draws one full-screen window: the top bar, the library on the left, the inspector on the right,
 * the timeline at the bottom, and the game's view in the free area between them (docs/effect_editor_plan.md).
 *
 * Its parts never change the mod tree while they draw: they queue one edit (Ed_Queue), which runs once the
 * whole window is drawn, so no part draws a node that an edit freed. A user changes one thing per frame, so
 * one edit per frame is enough. Each edit rebuilds the effects; the renderer shows the result on the next
 * frame.
 */

#include "xwa_remaster/debug/debug_internal.h"
#include "xwa_remaster/debug/effect_editor_doc.h"
#include "xwa_runtime/models/effect_keys.h"
#include "xwa_runtime/models/effects.h"

#include "aeron/config_file.h"

#include <functional>

/* ---- paths: where a node is in a tree, kept across rebuilds, undo and redo ---- */

#define ED_PATH_MAX 16

struct EdSeg {
	int index; /* a list item's index, or -1 for a map key */
	char key[XWA_EFFECT_NAME_MAX];
};

struct EdPath {
	bool stock; /* in the stock tree, which is read-only */
	int count;
	EdSeg seg[ED_PATH_MAX];
};

/* What a path selects. */
enum EdSelKind {
	ED_SEL_NONE = 0,
	ED_SEL_EFFECT,
	ED_SEL_VARIANT,
	ED_SEL_LAYER,
	ED_SEL_DYING_ENTRY,
	ED_SEL_EMITTER,
	ED_SEL_LIGHT,
};

void EdPath_Clear(EdPath* path);
/* The path of entry `name` of a section, in the mod tree or the stock tree. */
void EdPath_Entry(EdPath* path, XwaEffectDocSection section, const char* name, bool stock);
bool EdPath_PushKey(EdPath* path, const char* key);
bool EdPath_PushIndex(EdPath* path, int index);
bool EdPath_Equal(const EdPath* a, const EdPath* b);
/* Whether `path` is `prefix` or inside it. */
bool EdPath_StartsWith(const EdPath* path, const EdPath* prefix);
/* The node at the path, or NULL. */
const AeronConfigNode* EdPath_Resolve(const EdPath* path);
/* What the path selects, from its shape. */
EdSelKind EdPath_Kind(const EdPath* path);
/* Drops its last segments until it resolves to something that can be selected. */
void EdPath_Fix(EdPath* path);
/* The section and the name of the entry the path is in, or false. */
bool EdPath_EntryOf(const EdPath* path, XwaEffectDocSection* section, const char** name);
/* The path of `node` in the mod tree or the stock tree. */
bool EdPath_Find(const AeronConfigNode* node, EdPath* out);

/* ---- the editor's state ---- */

struct EdState {
	/* the sizes of the panels, in points; kept for the run */
	float library_w, inspector_w, timeline_h;
	bool library_folded;
	int library_tab; /* XwaEffectDocSection */
	char search[64];
	/* the selection: an effect, a variant, a layer, a while_dying entry, an emitter or a light */
	EdPath selection;
	/* where "Back" goes from an emitter opened from its particles layer */
	EdPath back;
	bool has_back;
	/* the effect shown in the timeline and the preview */
	char effect[XWA_EFFECT_NAME_MAX];
	/* the preview: its variant, the length of what blew up, its distance, its speed, whether it plays */
	int variant;
	float source_m, distance_m, speed;
	bool playing, new_seed;
	/* set to spawn the preview again on the next frame */
	bool respawn;
	/* a message for the top bar, and how long it shows */
	char status[256];
	double status_until;
	bool status_error;
};

extern EdState g_ed;

/* The state that an undo step puts back. */
struct EdUiState {
	EdPath selection;
	char effect[XWA_EFFECT_NAME_MAX];
	int variant;
	int library_tab;
};

/* Queues the frame's edit: it runs once the window is drawn. Only the first edit of a frame runs. */
void Ed_Queue(std::function<void()> edit);
/* Queues an edit of the mod tree: WillEdit, `edit`, then Edited. */
void Ed_QueueTreeEdit(std::function<void()> edit);
/* Selects `path`, and opens its entry: for an effect, in the timeline and the preview. */
void Ed_Select(const EdPath& path);
/* Opens the entry `name` of a section: the mod's when it has one, else the stock one. */
void Ed_OpenEntry(XwaEffectDocSection section, const char* name);
void Ed_SetStatus(bool error, const char* format, ...) IM_FMTARGS(2);
/* The mod's node for a node read from the selection's tree: the same pointer. NULL for a stock node. */
inline AeronConfigNode* Ed_Mutable(const AeronConfigNode* node, bool stock) {
	return stock ? nullptr : const_cast<AeronConfigNode*>(node);
}

/* ---- the parts ---- */

void EdLibrary_Draw(void);
void EdInspector_Draw(void);
void EdTimeline_Draw(void);
/* The free area between the panels, in points: the preview goes on the ray through its centre. */
void EdView_Draw(ImVec2 min, ImVec2 max);
/* Shows the open effect in the preview, on the ray through the free area's centre. */
void EdView_SpawnPreview(void);

/* ---- what layers are, for the timeline and the inspector ---- */

/* The kind of the layer map `layer` (XwaEffectLayerKind), or -1. */
int Ed_LayerKind(const AeronConfigNode* layer);
const char* Ed_KindLabel(int kind);
ImU32 Ed_KindColor(int kind);
/* The effects, layers and emitter overrides that use emitter `name`, in both files. */
int Ed_EmitterUses(const char* name);

#endif
