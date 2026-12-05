#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_INTERNAL_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_INTERNAL_H

/*
 * Shared by the effect editor's files (effect_editor*.cpp). C++ only.
 *
 * The editor draws one full-screen window: the top bar, the library on the left, the inspector on the right,
 * the timeline at the bottom, and the game's view in the free area between them.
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
	ED_SEL_RULE, /* rules / NAME: the mod's rule and the stock rule show together */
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
/* What the path selects, from its shape. An effect's own variant isn't selected on its own: the effect is,
   showing that variant (g_ed.variant), and its inspector shows the variant's keys too. The variants of a
   layer of variants are selected on their own. */
EdSelKind EdPath_Kind(const EdPath* path);
/* Whether the path is an effect's own variant: effects / NAME / variants / N. */
bool EdPath_IsEffectVariant(const EdPath* path);
/* Drops its last segments until it resolves to something that can be selected. A rule's path stays, in the
   mod tree when the mod has the rule, else in the stock tree. */
void EdPath_Fix(EdPath* path);
/* The section and the name of the entry the path is in, or false. */
bool EdPath_EntryOf(const EdPath* path, XwaEffectDocSection* section, const char** name);
/* The path of `node` in the mod tree or the stock tree. */
bool EdPath_Find(const AeronConfigNode* node, EdPath* out);

/* ---- the editor's state ---- */

/* Where the preview plays. */
enum EdStage {
	ED_STAGE_FRONT = 0, /* in front of the camera, at the camera's target */
	ED_STAGE_CRAFT,     /* on a craft: at its centre, or at a point of its hull */
	ED_STAGE_MOVING,    /* on something that moves on a straight line */
};

struct EdState {
	/* the sizes of the panels, in points at 100% display scaling; kept for the run */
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
	/* the preview: its variant, the length of what blew up, the camera's distance from its target, its speed,
	   whether it plays */
	int variant;
	float source_m, distance_m, speed;
	bool playing, new_seed;
	/* the stage (EdStage). In front: where the preview is. On a craft: the craft's slot and signature, and
	   whether the preview is on its hull, at the point that hull_seed picks. Moving: the way, from start to
	   end, its up, and the speed in m/s. */
	int stage;
	double front_world[3];
	int craft_slot;
	uint16_t craft_signature;
	bool on_hull;
	uint32_t hull_seed;
	double path_start[3], path_end[3];
	float path_up[3];
	float move_speed;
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
/* Selects `path`, and opens its entry: for an effect, in the timeline and the preview. A path in one of the
   effect's own variants shows that variant. */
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
/* The free area between the panels, in points, where the game's view shows: the orbit camera's controls, the
   framing, the outlines of the selected layer's copies, and the preview. */
void EdView_Draw(ImVec2 min, ImVec2 max);
/* The editor opened: the camera is the game camera again, and the stage is in front. */
void EdView_Reset(void);
/* Shows the open effect in the preview, on its stage. */
void EdView_SpawnPreview(void);
/* Changes the stage. In front puts the preview at the camera's target; on a craft moves the target to the
   craft; moving makes a way through the target across the free area. */
void EdView_StageFront(void);
void EdView_StageCraft(int slot);
void EdView_StageMoving(void);
/* Makes a test craft of `object_type` at the camera's target, side on to the camera, with the preview on it.
 */
void EdView_MakeTestCraft(int object_type);
/* Moves the camera so that the preview fills the free area. */
void EdView_Frame(void);
/* Spawns the preview again, and moves the camera's target to it once it shows, as after picking another point
   on a craft's hull. */
void EdView_FollowPreview(void);

/* ---- the preview: its controls, seeking and the hidden layers (effect_editor_preview.cpp) ---- */

/* Draws the controls on the timeline's top line: the stage, the seed, play and pause, the time and the
   speed. */
void EdPreview_Controls(void);
/* Plays the preview from where it is, or pauses it. */
void EdPreview_TogglePlay(void);
/* Pauses the preview and shows it at `t` seconds. */
void EdPreview_SeekTo(float t);
/* Pauses the preview and moves it forward or back by `frames` steps of 1/30 s. */
void EdPreview_Step(int frames);

/* The layers hidden in the preview are kept as a list of nodes for the open effect, and aren't saved. Opening
   another effect clears the list. So do undo, redo and revert, because they replace the tree's nodes. */
bool EdMute_Has(const AeronConfigNode* layer);
void EdMute_Toggle(const AeronConfigNode* layer);
/* Hides every layer of `effect` except `layer`, the layers that contain it and the layers inside it. */
void EdMute_ShowOnly(const AeronConfigNode* effect, const AeronConfigNode* layer);
void EdMute_Clear(void);
bool EdMute_Any(void);
/* Drops the layers that `effect` no longer has, such as a removed layer, and passes the list to the preview.
   Call it once per frame. */
void EdMute_Update(const AeronConfigNode* effect);
/* Makes the preview play the variants that hold the selection: when the selection is in a variant of a
   layer of variants, or is that variant, the preview plays it for that layer. The other layers of variants
   pick theirs from the seed. Call it once per frame. */
void EdPreview_UpdateVariants(void);

/* ---- the time axis (effect_editor_bars.cpp) ---- */

/* Reads the preview's copies, and works out each layer's bar and the length of the time axis, which goes from
   x0 to x1 on screen. Call it once per frame, before the ruler and the rows. */
void EdBars_Update(float x0, float x1);
/* Draws the ruler between `min` and `max`, with the playhead. Clicking or dragging on it moves the preview to
   that time. */
void EdBars_Ruler(ImVec2 min, ImVec2 max);
/* Draws the bar of `layer` between y0 and y1, in `color`. A layer with no copies in the preview has no
   bar. */
void EdBars_Row(const AeronConfigNode* layer, float y0, float y1, ImU32 color);
/* Draws the playhead and the line where the explosion ends, across the rows from y0 to y1. */
void EdBars_Lines(float y0, float y1);

/* A craft of the camera's region, for the stage's list. */
struct EdCraft {
	int slot;
	int object_type;
	float distance_m; /* from the camera */
	bool player, test;
};
/* The crafts of the camera's region, nearest first. Returns how many, at most `max`. */
int EdView_Crafts(EdCraft* out, int max);
/* The length of the craft in `slot`, in metres, or 0: the length of what blows up, for an effect on it. */
float EdView_CraftLength(int slot);
/* An object type's name, as the mod's files name it, or "type N". */
const char* Ed_TypeName(int object_type, char* buffer, size_t size);

/* ---- what layers are, for the timeline and the inspector ---- */

/* What the `flipbook` of a layer map names. */
enum EdFlipbook {
	ED_FLIPBOOK_NONE = 0, /* the layer has no `flipbook` */
	ED_FLIPBOOK_SIXWAY,   /* a six-way flipbook, lit by the scene */
	ED_FLIPBOOK_FLAT,     /* a flat flipbook, unlit */
	ED_FLIPBOOK_GROUP,    /* an image group's number */
	ED_FLIPBOOK_MISSING, /* a flipbook whose file is missing or can't be read, or a value that isn't a name */
};
/* Returns what the `flipbook` of the layer map `layer` names. It reads the flipbook's file through
   XwaEffects_FlipbookKind, which reads each file once. */
EdFlipbook Ed_Flipbook(const AeronConfigNode* layer);
/* Returns the kind of the layer map `layer` (XwaEffectLayerKind), or -1. A flipbook layer is a six-way
   flipbook layer or a flat flipbook layer, as its file says. An image group is a flat flipbook. A layer
   whose flipbook is missing counts as a flat flipbook layer: Ed_Flipbook tells it apart. */
int Ed_LayerKind(const AeronConfigNode* layer);
/* Returns the YAML key that says a layer's kind, such as "flipbook" or "volume", or "" for no kind. */
const char* Ed_KindKey(int kind);
/* Returns the name of a kind of layer for the editor, such as "volume". Both kinds of flipbook layers are
   "flipbook". */
const char* Ed_KindLabel(int kind);
/* Writes the name of the layer's kind for the inspector's title and the timeline, and returns `out`. A
   flipbook layer's name says what it shows: "flipbook · six-way", "flipbook · flat", "flipbook · image
   group", or "flipbook · not found" when its file is missing. */
const char* Ed_LayerLabel(const AeronConfigNode* layer, char* out, size_t size);
/* Returns the colour of a kind of layer. A six-way flipbook layer has one, and a flat flipbook layer another,
   which image groups share. */
ImU32 Ed_KindColor(int kind);
/* The effects, layers and emitter overrides that use emitter `name`, in both files. */
int Ed_EmitterUses(const char* name);

#endif
