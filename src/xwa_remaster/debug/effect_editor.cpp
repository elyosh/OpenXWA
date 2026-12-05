/*
 * Draws the effect editor's window, with the layout of its panels and the top bar, and handles the keys and
 * the selection. The mode, which pauses the game and hides the HUD, is src/xwa_remaster/effect_editor_mode.c.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/debug/effect_editor_assets.h"
#include "xwa_remaster/debug/widgets.h"
#include "xwa_remaster/effect_editor_mode.h"
#include "xwa_remaster/effect_layers.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "aeron/vfs.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

EdState g_ed = [] {
	EdState state = {};
	state.library_w = 290.0f;
	state.inspector_w = 400.0f;
	state.timeline_h = 200.0f;
	state.source_m = 20.0f;
	state.distance_m = 150.0f;
	state.speed = 1.0f;
	state.playing = true;
	state.craft_slot = -1;
	state.move_speed = 100.0f;
	return state;
}();

static ImFont* s_font;

static float Ed_Clamp(float value, float low, float high) {
	return value < low ? low : value > high ? high : value;
}
static float Ed_Max(float a, float b) { return a > b ? a : b; }
static std::function<void()> s_edit;
/* asks before writing over a file changed on disk, and before reverting */
static bool s_ask_overwrite, s_ask_revert;
static char s_ask_message[256];

/* ---- paths ---- */

void EdPath_Clear(EdPath* path) { memset(path, 0, sizeof *path); }

bool EdPath_PushKey(EdPath* path, const char* key) {
	if (path->count >= ED_PATH_MAX)
		return false;
	EdSeg* seg = &path->seg[path->count++];
	seg->index = -1;
	snprintf(seg->key, sizeof seg->key, "%s", key);
	return true;
}

bool EdPath_PushIndex(EdPath* path, int index) {
	if (path->count >= ED_PATH_MAX)
		return false;
	EdSeg* seg = &path->seg[path->count++];
	seg->index = index;
	seg->key[0] = '\0';
	return true;
}

void EdPath_Entry(EdPath* path, XwaEffectDocSection section, const char* name, bool stock) {
	EdPath_Clear(path);
	path->stock = stock;
	EdPath_PushKey(path, XwaEffectDoc_SectionKey(section));
	EdPath_PushKey(path, name);
}

static bool EdSeg_Equal(const EdSeg& a, const EdSeg& b) {
	return a.index == b.index && (a.index >= 0 || strcmp(a.key, b.key) == 0);
}

bool EdPath_StartsWith(const EdPath* path, const EdPath* prefix) {
	if (path->stock != prefix->stock || path->count < prefix->count)
		return false;
	for (int i = 0; i < prefix->count; ++i)
		if (!EdSeg_Equal(path->seg[i], prefix->seg[i]))
			return false;
	return true;
}

bool EdPath_Equal(const EdPath* a, const EdPath* b) {
	return a->count == b->count && EdPath_StartsWith(a, b);
}

const AeronConfigNode* EdPath_Resolve(const EdPath* path) {
	const AeronConfigNode* node = path->stock ? XwaEffectDoc_StockRoot() : XwaEffectDoc_ModRoot();
	for (int i = 0; node && i < path->count; ++i)
		node = path->seg[i].index >= 0 ? AeronConfigNode_SequenceGet(node, (size_t)path->seg[i].index)
									   : AeronConfigNode_MapGet(node, path->seg[i].key);
	return node;
}

static bool EdPath_KeyIs(const EdPath* path, int i, const char* key) {
	return i >= 0 && i < path->count && path->seg[i].index < 0 && strcmp(path->seg[i].key, key) == 0;
}

bool EdPath_IsEffectVariant(const EdPath* path) {
	return path->count == 4 && EdPath_KeyIs(path, 0, "effects") && EdPath_KeyIs(path, 2, "variants") &&
		   path->seg[3].index >= 0;
}

EdSelKind EdPath_Kind(const EdPath* path) {
	const int n = path->count;
	if (n < 2 || path->seg[1].index >= 0)
		return ED_SEL_NONE;
	if (EdPath_KeyIs(path, 0, "emitters"))
		return n == 2 ? ED_SEL_EMITTER : ED_SEL_NONE;
	if (EdPath_KeyIs(path, 0, "lights"))
		return n == 2 ? ED_SEL_LIGHT : ED_SEL_NONE;
	if (EdPath_KeyIs(path, 0, "rules"))
		return n == 2 && XwaEffects_FindRule(path->seg[1].key) ? ED_SEL_RULE : ED_SEL_NONE;
	if (!EdPath_KeyIs(path, 0, "effects"))
		return ED_SEL_NONE;
	if (n == 2)
		return ED_SEL_EFFECT;
	/* an effect's own variant shows with its effect */
	if (EdPath_IsEffectVariant(path))
		return ED_SEL_NONE;
	if (EdPath_KeyIs(path, n - 1, "fallback"))
		return ED_SEL_LAYER;
	if (path->seg[n - 1].index < 0)
		return ED_SEL_NONE;
	if (EdPath_KeyIs(path, n - 2, "layers"))
		return ED_SEL_LAYER;
	if (EdPath_KeyIs(path, n - 2, "variants"))
		return ED_SEL_VARIANT;
	if (n == 4 && EdPath_KeyIs(path, 2, "while_dying"))
		return ED_SEL_DYING_ENTRY;
	return ED_SEL_NONE;
}

void EdPath_Fix(EdPath* path) {
	/* a rule shows even when neither file has it, as its mod's rule can be made from its page */
	if (path->count >= 2 && EdPath_KeyIs(path, 0, "rules") && path->seg[1].index < 0 &&
		XwaEffects_FindRule(path->seg[1].key)) {
		path->count = 2;
		path->stock =
			!AeronConfigNode_MapGet(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_RULES, 0), path->seg[1].key);
		return;
	}
	const EdPath before = *path;
	while (path->count > 0 && (EdPath_Kind(path) == ED_SEL_NONE || !EdPath_Resolve(path)))
		--path->count;
	/* the mod's entry is gone, as after deleting a replacement: the stock one shows again */
	if (path->count == 0 && before.count >= 2 && !before.stock) {
		EdPath stock = before;
		stock.stock = true;
		stock.count = 2;
		if (EdPath_Resolve(&stock))
			*path = stock;
	}
}

bool EdPath_EntryOf(const EdPath* path, XwaEffectDocSection* section, const char** name) {
	if (path->count < 2 || path->seg[0].index >= 0 || path->seg[1].index >= 0)
		return false;
	for (int s = 0; s < XWA_EFFECT_DOC_SECTION_COUNT; ++s)
		if (strcmp(path->seg[0].key, XwaEffectDoc_SectionKey((XwaEffectDocSection)s)) == 0) {
			*section = (XwaEffectDocSection)s;
			*name = path->seg[1].key;
			return true;
		}
	return false;
}

static bool EdPath_FindIn(const AeronConfigNode* at, const AeronConfigNode* node, EdPath* path) {
	if (at == node)
		return true;
	const AeronConfigNodeType type = AeronConfigNode_Type(at);
	if (type == AERON_CONFIG_MAP) {
		for (size_t i = 0; i < AeronConfigNode_MapCount(at); ++i) {
			if (!EdPath_PushKey(path, AeronConfigNode_MapKeyAt(at, i)))
				return false;
			if (EdPath_FindIn(AeronConfigNode_MapValueAt(at, i), node, path))
				return true;
			--path->count;
		}
	} else if (type == AERON_CONFIG_SEQUENCE) {
		for (size_t i = 0; i < AeronConfigNode_SequenceCount(at); ++i) {
			if (!EdPath_PushIndex(path, (int)i))
				return false;
			if (EdPath_FindIn(AeronConfigNode_SequenceGet(at, i), node, path))
				return true;
			--path->count;
		}
	}
	return false;
}

bool EdPath_Find(const AeronConfigNode* node, EdPath* out) {
	for (int stock = 0; stock < 2 && node; ++stock) {
		EdPath_Clear(out);
		out->stock = stock != 0;
		if (EdPath_FindIn(stock ? XwaEffectDoc_StockRoot() : XwaEffectDoc_ModRoot(), node, out))
			return true;
	}
	return false;
}

/* ---- layers ---- */

/* The YAML key of each kind of layer, in the order of XwaEffectLayerKind. Both kinds of flipbook layers have
   the key `flipbook`: the flipbook's file says which kind it is. */
static const char* const KIND_KEYS[XWA_EFFECT_LAYER_VARIANTS + 1] = {
	"flipbook", "volume", "flipbook", "flash", "shockwave", "particles", "ribbon", "variants",
};

EdFlipbook Ed_Flipbook(const AeronConfigNode* layer) {
	const AeronConfigNode* value =
		AeronConfigNode_Type(layer) == AERON_CONFIG_MAP ? AeronConfigNode_MapGet(layer, "flipbook") : nullptr;
	switch (AeronConfigNode_Type(value)) {
		case AERON_CONFIG_INT:
		case AERON_CONFIG_FLOAT:
			return ED_FLIPBOOK_GROUP;
		case AERON_CONFIG_STRING:
			switch (XwaEffects_FlipbookKind(AeronConfigNode_String(value, ""))) {
				case XWA_EFFECT_FLIPBOOK_SIXWAY:
					return ED_FLIPBOOK_SIXWAY;
				case XWA_EFFECT_FLIPBOOK_FLAT:
					return ED_FLIPBOOK_FLAT;
				default:
					return ED_FLIPBOOK_MISSING;
			}
		default:
			return value ? ED_FLIPBOOK_MISSING : ED_FLIPBOOK_NONE;
	}
}

int Ed_LayerKind(const AeronConfigNode* layer) {
	if (AeronConfigNode_Type(layer) != AERON_CONFIG_MAP)
		return -1;
	if (AeronConfigNode_MapGet(layer, "variants"))
		return XWA_EFFECT_LAYER_VARIANTS;
	switch (Ed_Flipbook(layer)) {
		case ED_FLIPBOOK_SIXWAY:
			return XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK;
		case ED_FLIPBOOK_FLAT:
		case ED_FLIPBOOK_GROUP:
		/* the game skips a layer whose flipbook is missing, so like a flat flipbook layer, it gives no
		   light */
		case ED_FLIPBOOK_MISSING:
			return XWA_EFFECT_LAYER_FLAT_FLIPBOOK;
		default:
			break;
	}
	for (int k = 0; k < XWA_EFFECT_LAYER_VARIANTS; ++k)
		if (k != XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK && k != XWA_EFFECT_LAYER_FLAT_FLIPBOOK &&
			AeronConfigNode_MapGet(layer, KIND_KEYS[k]))
			return k;
	return -1;
}

const char* Ed_KindKey(int kind) {
	return kind >= 0 && kind <= XWA_EFFECT_LAYER_VARIANTS ? KIND_KEYS[kind] : "";
}

const char* Ed_KindLabel(int kind) {
	static const char* const labels[] = { "flipbook",  "volume",    "flipbook", "flash",
										  "shockwave", "particles", "ribbon",   "variants" };
	return kind >= 0 && kind <= XWA_EFFECT_LAYER_VARIANTS ? labels[kind] : "unknown";
}

const char* Ed_LayerLabel(const AeronConfigNode* layer, char* out, size_t size) {
	const char* flipbook = nullptr;
	switch (Ed_Flipbook(layer)) {
		case ED_FLIPBOOK_SIXWAY:
			flipbook = "six-way";
			break;
		case ED_FLIPBOOK_FLAT:
			flipbook = "flat";
			break;
		case ED_FLIPBOOK_GROUP:
			flipbook = "image group";
			break;
		case ED_FLIPBOOK_MISSING:
			flipbook = "not found";
			break;
		default:
			break;
	}
	const int kind = Ed_LayerKind(layer);
	if (flipbook && kind != XWA_EFFECT_LAYER_VARIANTS)
		snprintf(out, size, "%s \xC2\xB7 %s", Ed_KindLabel(kind), flipbook);
	else
		snprintf(out, size, "%s", Ed_KindLabel(kind));
	return out;
}

ImU32 Ed_KindColor(int kind) {
	static const ImU32 colors[] = {
		IM_COL32(236, 142, 66, 255),  /* six-way flipbook: fire */
		IM_COL32(204, 96, 96, 255),   /* volume */
		IM_COL32(232, 205, 90, 255),  /* flat flipbook or image group */
		IM_COL32(250, 250, 210, 255), /* flash */
		IM_COL32(110, 190, 230, 255), /* shockwave */
		IM_COL32(140, 210, 120, 255), /* particles */
		IM_COL32(186, 140, 230, 255), /* ribbon */
		IM_COL32(170, 170, 180, 255), /* variants */
	};
	return kind >= 0 && kind <= XWA_EFFECT_LAYER_VARIANTS ? colors[kind] : IM_COL32(150, 150, 150, 255);
}

/* Counts the layers whose `particles` names the emitter, and the emitters whose `trail` does, in `node`. */
static int Ed_CountEmitterUses(const AeronConfigNode* node, const char* name, const char* key) {
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	if (type == AERON_CONFIG_STRING)
		return key && (strcmp(key, "particles") == 0 || strcmp(key, "trail") == 0) &&
			   strcmp(AeronConfigNode_String(node, ""), name) == 0;
	int count = 0;
	if (type == AERON_CONFIG_MAP)
		for (size_t i = 0; i < AeronConfigNode_MapCount(node); ++i)
			count += Ed_CountEmitterUses(AeronConfigNode_MapValueAt(node, i), name,
										 AeronConfigNode_MapKeyAt(node, i));
	else if (type == AERON_CONFIG_SEQUENCE)
		for (size_t i = 0; i < AeronConfigNode_SequenceCount(node); ++i)
			count += Ed_CountEmitterUses(AeronConfigNode_SequenceGet(node, i), name, key);
	return count;
}

int Ed_EmitterUses(const char* name) {
	int count = 0;
	const AeronConfigNode* roots[2] = { XwaEffectDoc_ModRoot(), XwaEffectDoc_StockRoot() };
	for (int r = 0; r < 2; ++r) {
		const AeronConfigNode* effects = AeronConfigNode_MapGet(roots[r], "effects");
		const AeronConfigNode* emitters = AeronConfigNode_MapGet(roots[r], "emitters");
		for (size_t i = 0; i < AeronConfigNode_MapCount(effects); ++i) {
			/* a stock effect that the mod replaces isn't used */
			if (r == 1 && AeronConfigNode_MapGet(AeronConfigNode_MapGet(roots[0], "effects"),
												 AeronConfigNode_MapKeyAt(effects, i)))
				continue;
			count += Ed_CountEmitterUses(AeronConfigNode_MapValueAt(effects, i), name, nullptr);
		}
		for (size_t i = 0; i < AeronConfigNode_MapCount(emitters); ++i) {
			if (r == 1 && AeronConfigNode_MapGet(AeronConfigNode_MapGet(roots[0], "emitters"),
												 AeronConfigNode_MapKeyAt(emitters, i)))
				continue;
			count += Ed_CountEmitterUses(AeronConfigNode_MapValueAt(emitters, i), name, nullptr);
		}
	}
	return count;
}

/* ---- the selection and the edits ---- */

void Ed_Queue(std::function<void()> edit) {
	if (!s_edit)
		s_edit = std::move(edit);
}

void Ed_QueueTreeEdit(std::function<void()> edit) {
	Ed_Queue([edit] {
		XwaEffectDoc_WillEdit();
		edit();
		XwaEffectDoc_Edited();
	});
}

void Ed_SetStatus(bool error, const char* format, ...) {
	va_list args;
	va_start(args, format);
	vsnprintf(g_ed.status, sizeof g_ed.status, format, args);
	va_end(args);
	g_ed.status_error = error;
	g_ed.status_until = ImGui::GetTime() + (error ? 8.0 : 4.0);
}

void Ed_Select(const EdPath& path) {
	/* a variant of the effect, or something in one, shows that variant: the effect stays selected, or what's
	   in the variant */
	const int variant =
		path.count >= 4 && EdPath_KeyIs(&path, 0, "effects") && EdPath_KeyIs(&path, 2, "variants")
			? path.seg[3].index
			: -1;
	EdPath fixed = path;
	EdPath_Fix(&fixed);
	g_ed.selection = fixed;
	XwaEffectDocSection section;
	const char* name;
	if (!EdPath_EntryOf(&fixed, &section, &name))
		return;
	g_ed.library_tab = section;
	if (section != XWA_EFFECT_DOC_EFFECTS)
		return;
	if (strcmp(g_ed.effect, name) != 0) {
		snprintf(g_ed.effect, sizeof g_ed.effect, "%s", name);
		g_ed.variant = 0;
		g_ed.respawn = true;
		EdMute_Clear();
	}
	if (variant >= 0 && variant != g_ed.variant) {
		g_ed.variant = variant;
		g_ed.respawn = true;
	}
}

void Ed_OpenEntry(XwaEffectDocSection section, const char* name) {
	EdPath path;
	const bool in_mod = AeronConfigNode_MapGet(XwaEffectDoc_ModSection(section, 0), name) != nullptr;
	EdPath_Entry(&path, section, name, !in_mod);
	g_ed.has_back = false;
	Ed_Select(path);
}

static void Ed_CaptureUi(void* out) {
	EdUiState* state = (EdUiState*)out;
	memset(state, 0, sizeof *state);
	state->selection = g_ed.selection;
	memcpy(state->effect, g_ed.effect, sizeof state->effect);
	state->variant = g_ed.variant;
	state->library_tab = g_ed.library_tab;
}

static void Ed_RestoreUi(const void* in) {
	const EdUiState* state = (const EdUiState*)in;
	if (strcmp(state->effect, g_ed.effect) != 0 || state->variant != g_ed.variant)
		g_ed.respawn = true;
	memcpy(g_ed.effect, state->effect, sizeof g_ed.effect);
	g_ed.variant = state->variant;
	g_ed.library_tab = state->library_tab;
	g_ed.selection = state->selection;
	EdPath_Fix(&g_ed.selection);
}

/* The list that holds the selected layer, variant or while_dying entry, and its index there. */
static bool Ed_SelectionInList(EdPath* list, int* index) {
	const EdSelKind kind = EdPath_Kind(&g_ed.selection);
	if ((kind != ED_SEL_LAYER && kind != ED_SEL_VARIANT && kind != ED_SEL_DYING_ENTRY) ||
		g_ed.selection.seg[g_ed.selection.count - 1].index < 0)
		return false;
	*list = g_ed.selection;
	*index = list->seg[--list->count].index;
	return true;
}

/* Removes what's selected from the mod's file. */
static void Ed_DeleteSelection(void) {
	if (g_ed.selection.stock)
		return;
	const EdSelKind kind = EdPath_Kind(&g_ed.selection);
	EdPath list;
	int index;
	XwaEffectDocSection section;
	const char* name;
	if (Ed_SelectionInList(&list, &index)) {
		AeronConfigNode* items = Ed_Mutable(EdPath_Resolve(&list), false);
		Ed_QueueTreeEdit([items, index] { AeronConfigNode_SequenceRemoveAt(items, (size_t)index); });
	} else if (kind == ED_SEL_LAYER) {
		/* a volume's fallback */
		EdPath parent = g_ed.selection;
		--parent.count;
		AeronConfigNode* map = Ed_Mutable(EdPath_Resolve(&parent), false);
		Ed_QueueTreeEdit(
			[map] { AeronConfigNode_MapRemoveAt(map, AeronConfigNode_MapFindIndex(map, "fallback")); });
	} else if (g_ed.selection.count == 2 && EdPath_EntryOf(&g_ed.selection, &section, &name)) {
		char entry[XWA_EFFECT_NAME_MAX];
		snprintf(entry, sizeof entry, "%s", name);
		Ed_Queue([section, entry] {
			if (XwaEffectDoc_Delete(section, entry))
				Ed_OpenEntry(section, entry);
		});
	}
}

/* Copies what's selected next to it, and selects the copy. */
static void Ed_DuplicateSelection(void) {
	EdPath list;
	int index;
	XwaEffectDocSection section;
	const char* name;
	if (!g_ed.selection.stock && Ed_SelectionInList(&list, &index)) {
		AeronConfigNode* items = Ed_Mutable(EdPath_Resolve(&list), false);
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(items, (size_t)index);
		EdPath copy = list;
		EdPath_PushIndex(&copy, index + 1);
		Ed_QueueTreeEdit([items, item, index, copy] {
			AeronConfigNode* made = AeronConfigNode_Copy(item);
			if (made && AeronConfigNode_SequenceInsertAt(items, (size_t)index + 1, made))
				Ed_Select(copy);
			else
				AeronConfigNode_Free(made);
		});
	} else if (g_ed.selection.count == 2 && EdPath_EntryOf(&g_ed.selection, &section, &name) &&
			   section != XWA_EFFECT_DOC_RULES) {
		char entry[XWA_EFFECT_NAME_MAX], copy[XWA_EFFECT_NAME_MAX];
		snprintf(entry, sizeof entry, "%s", name);
		XwaEffectDoc_FreeName(section, entry, copy, sizeof copy);
		const bool stock = g_ed.selection.stock;
		Ed_Queue([section, entry, copy, stock] {
			if (XwaEffectDoc_Duplicate(section, stock, entry, copy))
				Ed_OpenEntry(section, copy);
		});
	}
}

static void Ed_Undo(bool redo) {
	Ed_Queue([redo] {
		if (redo ? XwaEffectDoc_Redo() : XwaEffectDoc_Undo()) {
			Ed_SetStatus(false, "%s", redo ? "Redone." : "Undone.");
			EdMute_Clear();
		}
	});
}

static void Ed_Save(bool overwrite) {
	Ed_Queue([overwrite] {
		char message[256];
		const XwaEffectDocSaveResult result = XwaEffectDoc_Save(overwrite, message, sizeof message);
		if (result == XWA_EFFECT_DOC_CHANGED_ON_DISK) {
			snprintf(s_ask_message, sizeof s_ask_message, "%s", message);
			s_ask_overwrite = true;
		} else {
			Ed_SetStatus(result != XWA_EFFECT_DOC_SAVED, "%s", message);
		}
	});
}

static void Ed_Revert(void) {
	Ed_Queue([] {
		char message[256];
		const int done = XwaEffectDoc_Revert(message, sizeof message);
		Ed_SetStatus(!done, "%s", message);
		EdMute_Clear();
		EdPath_Fix(&g_ed.selection);
		g_ed.respawn = true;
	});
}

/* ---- the window ---- */

static void Ed_LoadFont(void) {
	if (s_font)
		return;
	uint8_t* data = nullptr;
	size_t size = 0;
	if (!AeronVfs_ReadAll(Aeron_GetVfs(), AERON_VFS_ROOT_RESOURCE, "assets/fonts/DejaVuSans.ttf", 0, &data,
						  &size)) {
		Aeron_LogWarn(
			"xwa",
			"effect editor: can't read resources/assets/fonts/DejaVuSans.ttf, so it uses ImGui's own font");
		return;
	}
	/* the atlas frees the font's data with ImGui's allocator */
	void* copy = IM_ALLOC(size);
	memcpy(copy, data, size);
	free(data);
	ImFontConfig config;
	config.FontDataOwnedByAtlas = true;
	snprintf(config.Name, sizeof config.Name, "DejaVu Sans");
	s_font = ImGui::GetIO().Fonts->AddFontFromMemoryTTF(copy, (int)size, 15.0f, &config);
}

static void Ed_PushStyle(void) {
	const float s = XwaDebug_Scale();
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
	ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 3.0f * s);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6.0f * s, 4.0f * s));
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * s, 5.0f * s));
	ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(4.0f * s, 3.0f * s));
	ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(24, 26, 30, 242));
	ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(30, 32, 38, 250));
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(44, 48, 56, 255));
	ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(52, 76, 110, 255));
	ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(60, 90, 130, 255));
}

static void Ed_PopStyle(void) {
	ImGui::PopStyleColor(5);
	ImGui::PopStyleVar(9);
}

/* A bar between two panels that drags `value`, a size in points at 100% display scaling. */
static void Ed_Splitter(const char* id, ImVec2 pos, ImVec2 size, bool across, float* value, float sign) {
	ImGui::SetCursorScreenPos(pos);
	ImGui::InvisibleButton(id, size);
	const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
	if (hovered || active)
		ImGui::SetMouseCursor(across ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
	if (active)
		*value +=
			sign * (across ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y) / XwaDebug_Scale();
	ImGui::GetWindowDrawList()->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y),
											  hovered || active ? IM_COL32(90, 130, 190, 255)
																: IM_COL32(14, 15, 18, 242));
}

static void Ed_TopBar(void) {
	const ImGuiStyle& style = ImGui::GetStyle();
	ImGui::SetCursorPos(ImVec2(style.FramePadding.x * 2.0f, style.FramePadding.y));
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted("Effect Editor");
	ImGui::SameLine();
	ImGui::TextDisabled("\xC2\xB7");
	ImGui::SameLine();
	if (XwaEffectDoc_HasMod()) {
		const char* mod = XwaEffectDoc_ModName();
		ImGui::TextUnformatted(mod[0] ? mod : "the mod");
		EdW::HelpTooltip("Save writes the changes into this mod.");
	} else {
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
						   "No mod: the edits can't be saved");
		EdW::HelpTooltip("Saving needs a mod. Without one, your changes last until the game quits.");
	}
	if (XwaEffectDoc_Dirty()) {
		ImGui::SameLine();
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_ACCENT), "\xE2\x97\x8F");
		EdW::HelpTooltip("Unsaved changes.");
	}
	if (XwaEffectDoc_ModImported()) {
		ImGui::SameLine();
		EdW::Badge("imported", EdW::COLOR_WARNING);
		EdW::HelpTooltip("The importer made this mod. Importing it again replaces its effects, and these "
						 "changes are lost.");
	}
	const int problems = XwaEffectDoc_ProblemCount();
	if (problems > 0) {
		ImGui::SameLine(0.0f, 18.0f * XwaDebug_Scale());
		if (EdW::IconButton("##problems", EdW::ICON_WARNING, "Problems in the effects"))
			ImGui::OpenPopup("problems");
		ImGui::SameLine(0.0f, 2.0f * XwaDebug_Scale());
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING), "%d %s", problems,
						   problems == 1 ? "problem" : "problems");
		if (ImGui::BeginPopup("problems")) {
			for (int i = 0; i < problems && i < 200; ++i) {
				const AeronConfigNode* node = nullptr;
				const char* message = XwaEffectDoc_Problem(i, &node);
				ImGui::PushID(i);
				if (ImGui::Selectable(message, false, node ? 0 : ImGuiSelectableFlags_Disabled)) {
					EdPath path;
					if (EdPath_Find(node, &path))
						Ed_Select(path);
				}
				ImGui::PopID();
			}
			ImGui::EndPopup();
		}
	}
	const char* message = "";
	if (XwaEffectLayers_ReloadProblems(&message) != 0 && message[0]) {
		ImGui::SameLine(0.0f, 18.0f * XwaDebug_Scale());
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING), "Assets: %s", message);
	}
	if (g_ed.status[0] && ImGui::GetTime() < g_ed.status_until) {
		ImGui::SameLine(0.0f, 18.0f * XwaDebug_Scale());
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(g_ed.status_error ? ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING)
											 : ImVec4(0.75f, 0.85f, 0.75f, 1.0f),
						   "%s", g_ed.status);
	}

	/* on the right: undo, redo, revert, save, exit */
	const float button = ImGui::GetFrameHeight();
	const float save_w = ImGui::CalcTextSize("Save").x + style.FramePadding.x * 2.0f;
	const float revert_w = ImGui::CalcTextSize("Revert").x + style.FramePadding.x * 2.0f;
	const float exit_w = ImGui::CalcTextSize("Exit").x + style.FramePadding.x * 2.0f;
	const float right = button * 2.0f + save_w + revert_w + exit_w + style.ItemSpacing.x * 6.0f;
	ImGui::SameLine(ImGui::GetWindowWidth() - right);
	if (EdW::IconButton("##undo", EdW::ICON_UNDO, "Undo (Ctrl+Z)", false, XwaEffectDoc_CanUndo()))
		Ed_Undo(false);
	ImGui::SameLine();
	if (EdW::IconButton("##redo", EdW::ICON_REDO, "Redo (Ctrl+Y)", false, XwaEffectDoc_CanRedo()))
		Ed_Undo(true);
	ImGui::SameLine(0.0f, style.ItemSpacing.x * 3.0f);
	ImGui::BeginDisabled(!XwaEffectDoc_Dirty());
	if (ImGui::Button("Revert"))
		s_ask_revert = true;
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Discards the unsaved changes.");
	ImGui::SameLine();
	ImGui::BeginDisabled(!XwaEffectDoc_HasMod());
	if (ImGui::Button("Save"))
		Ed_Save(false);
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip("%s", XwaEffectDoc_HasMod() ? "Saves the changes into the mod (Ctrl+S)."
													  : "Saving needs a mod.");
	ImGui::SameLine();
	if (ImGui::Button("Exit"))
		Ed_Queue([] { XwaEffectEditor_Close(); });
	ImGui::SetItemTooltip("Returns to the game. Unsaved changes stay in the game until it quits.");

	if (s_ask_overwrite) {
		ImGui::OpenPopup("Changed on disk");
		s_ask_overwrite = false;
	}
	if (ImGui::BeginPopupModal("Changed on disk", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted(s_ask_message);
		ImGui::TextUnformatted("Saving replaces it with the editor's version.");
		if (ImGui::Button("Overwrite")) {
			Ed_Save(true);
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Reload it")) {
			Ed_Revert();
			ImGui::CloseCurrentPopup();
		}
		ImGui::SetItemTooltip("Discards your changes and loads the file as it is now.");
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
			ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
	if (s_ask_revert) {
		ImGui::OpenPopup("Revert");
		s_ask_revert = false;
	}
	if (ImGui::BeginPopupModal("Revert", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
		ImGui::TextUnformatted("Discard the unsaved changes? This can't be undone.");
		if (ImGui::Button("Revert")) {
			Ed_Revert();
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
			ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
}

/* The editor's keys. None of them is a host shortcut (keyboard_mapping.h). The overlay turns ImGui's keyboard
   navigation off, so the arrows are free. */
static void Ed_Keys(void) {
	if (ImGui::GetIO().WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId))
		return;
	const ImGuiInputFlags global = ImGuiInputFlags_RouteGlobal;
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, global))
		Ed_Undo(false);
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, global) ||
		ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, global))
		Ed_Undo(true);
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, global) && XwaEffectDoc_HasMod())
		Ed_Save(false);
	if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_D, global))
		Ed_DuplicateSelection();
	if (ImGui::Shortcut(ImGuiKey_Delete, global))
		Ed_DeleteSelection();
	if (ImGui::Shortcut(ImGuiKey_Space, global))
		EdPreview_TogglePlay();
	if (ImGui::Shortcut(ImGuiKey_LeftArrow, global | ImGuiInputFlags_Repeat))
		EdPreview_Step(-1);
	if (ImGui::Shortcut(ImGuiKey_RightArrow, global | ImGuiInputFlags_Repeat))
		EdPreview_Step(1);
}

static void Ed_Draw(void*) {
	if (s_font)
		ImGui::PushFont(s_font, 15.0f);
	Ed_PushStyle();
	const ImGuiViewport* viewport = ImGui::GetMainViewport();
	ImGui::SetNextWindowPos(viewport->WorkPos);
	ImGui::SetNextWindowSize(viewport->WorkSize);
	const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
								   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
								   ImGuiWindowFlags_NoBringToFrontOnFocus |
								   ImGuiWindowFlags_NoScrollWithMouse;
	ImGui::Begin("Effect Editor##window", nullptr, flags);
	/* the selection may have gone, after an edit, an undo or a revert */
	EdPath_Fix(&g_ed.selection);
	Ed_Keys();

	const ImVec2 origin = viewport->WorkPos, size = viewport->WorkSize;
	const float s = XwaDebug_Scale();
	const float gap = 5.0f * s;
	const float top_h = ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.y * 2.0f;
	const float folded_w = ImGui::GetFrameHeight() + 8.0f * s;
	g_ed.library_w = Ed_Clamp(g_ed.library_w, 180.0f, Ed_Max(180.0f, size.x / s * 0.4f));
	g_ed.inspector_w = Ed_Clamp(g_ed.inspector_w, 280.0f, Ed_Max(280.0f, size.x / s * 0.55f));
	g_ed.timeline_h = Ed_Clamp(g_ed.timeline_h, 110.0f, Ed_Max(110.0f, size.y / s * 0.6f));
	const float library_w = g_ed.library_folded ? folded_w : g_ed.library_w * s;
	const float inspector_w = g_ed.inspector_w * s, timeline_h = g_ed.timeline_h * s;
	const float middle_y = origin.y + top_h + gap;
	const float middle_h = Ed_Max(50.0f * s, size.y - top_h - timeline_h - 2.0f * gap);
	const float timeline_y = middle_y + middle_h + gap;

	ImGui::SetCursorScreenPos(origin);
	if (ImGui::BeginChild("top", ImVec2(size.x, top_h), 0, ImGuiWindowFlags_NoScrollbar))
		Ed_TopBar();
	ImGui::EndChild();

	ImGui::SetCursorScreenPos(ImVec2(origin.x, middle_y));
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f * s, 8.0f * s));
	if (ImGui::BeginChild("library", ImVec2(library_w, middle_h), ImGuiChildFlags_AlwaysUseWindowPadding))
		EdLibrary_Draw();
	ImGui::EndChild();
	ImGui::SetCursorScreenPos(ImVec2(origin.x + size.x - inspector_w, middle_y));
	if (ImGui::BeginChild("inspector", ImVec2(inspector_w, middle_h), ImGuiChildFlags_AlwaysUseWindowPadding))
		EdInspector_Draw();
	ImGui::EndChild();
	ImGui::SetCursorScreenPos(ImVec2(origin.x, timeline_y));
	if (ImGui::BeginChild("timeline", ImVec2(size.x, origin.y + size.y - timeline_y),
						  ImGuiChildFlags_AlwaysUseWindowPadding))
		EdTimeline_Draw();
	ImGui::EndChild();
	ImGui::PopStyleVar();

	/* when the panels change, the camera turns so that its target stays at the free area's centre */
	if (!g_ed.library_folded)
		Ed_Splitter("##split_library", ImVec2(origin.x + library_w, middle_y), ImVec2(gap, middle_h), true,
					&g_ed.library_w, 1.0f);
	Ed_Splitter("##split_inspector", ImVec2(origin.x + size.x - inspector_w - gap, middle_y),
				ImVec2(gap, middle_h), true, &g_ed.inspector_w, -1.0f);
	Ed_Splitter("##split_timeline", ImVec2(origin.x, middle_y + middle_h), ImVec2(size.x, gap), false,
				&g_ed.timeline_h, -1.0f);

	const ImVec2 free_min(origin.x + (g_ed.library_folded ? library_w : library_w + gap), middle_y);
	const ImVec2 free_max(origin.x + size.x - inspector_w - gap, middle_y + middle_h);
	EdView_Draw(free_min, free_max);

	ImGui::End();
	Ed_PopStyle();
	if (s_font)
		ImGui::PopFont();

	/* the frame's edit, once nothing is drawn from the tree any more */
	if (s_edit) {
		std::function<void()> edit = std::move(s_edit);
		s_edit = nullptr;
		edit();
	}
	/* a drag is one undo step */
	if (!ImGui::IsAnyItemActive())
		XwaEffectDoc_EndGesture();
}

static void Ed_Opened(void) {
	Ed_LoadFont();
	EdView_Reset();
	XwaEffectAssets_Refresh();
	XwaEffectDoc_SetUiState(Ed_CaptureUi, Ed_RestoreUi, sizeof(EdUiState));
	XwaEffectDoc_Open();
	EdPath_Fix(&g_ed.selection);
	/* the first time, the first effect of the mod, or else of the stock file */
	if (!g_ed.effect[0]) {
		const AeronConfigNode* effects = XwaEffectDoc_ModSection(XWA_EFFECT_DOC_EFFECTS, 0);
		if (!AeronConfigNode_MapCount(effects))
			effects = XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EFFECTS);
		if (AeronConfigNode_MapCount(effects))
			Ed_OpenEntry(XWA_EFFECT_DOC_EFFECTS, AeronConfigNode_MapKeyAt(effects, 0));
	}
	g_ed.respawn = true;
}

static void Ed_Closing(void) {
	s_edit = nullptr;
	EdMute_Clear();
	XwaEffectLayers_SetPreviewMuted(nullptr, 0);
	XwaEffectLayers_SetPreviewVariants(nullptr, nullptr, 0);
	XwaEffectLayers_StopPreview();
	XwaEffectDoc_Close();
}

static void Ed_MenuItems(void*) {
	ImGui::Separator();
	if (ImGui::MenuItem("Effect Editor", nullptr, false, XwaEffectEditor_CanOpen()))
		XwaEffectEditor_Open();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip(
			"Creates and edits the explosion effects. The game is paused while the editor is open.%s",
			XwaEffectEditor_CanOpen() ? ""
									  : "\nAvailable in flight, outside the map, and not in multiplayer.");
}

void XwaDebugEffectEditor_Register(void) {
	XwaEffectEditorHooks hooks = {};
	hooks.draw = Ed_Draw;
	hooks.opened = Ed_Opened;
	hooks.closing = Ed_Closing;
	XwaEffectEditor_SetHooks(&hooks);
	Aeron_DebugAddMenuItems(XWA_DEBUG_MENU_EFFECTS, Ed_MenuItems, nullptr);
}
