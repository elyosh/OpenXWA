/*
 * The effect editor's inspector, on the right: the selected effect, variant, layer, while_dying entry,
 * emitter or light, built from the key table (effect_keys.h). Its sections follow the order authors work in.
 * Only the keys that the selection takes show: the main ones always, with their default greyed out when they
 * aren't set, the others once they're set or added with "+ Add". The problems of the last rebuild show under
 * the row of their node. Stock entries show the same rows, read-only, with "Edit in mod". Built only with the
 * debug UI.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/debug/effect_editor_assets.h"
#include "xwa_remaster/debug/widgets.h"

#include "aeron/asset/flight_names.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

/* What the rows of a map are drawn from. */
struct Ctx {
	bool ro;
	/* the map whose keys show, NULL while it doesn't exist; a flash's, shockwave's or ribbon's own map, whose
	   keys are the layer's too */
	const AeronConfigNode* map;
	const AeronConfigNode* kind_map;
	/* where `map` goes when a key is set while it doesn't exist: `parent_key` of `parent` */
	const AeronConfigNode* parent;
	const char* parent_key;
	XwaEffectKeyTableId table;
	uint32_t where;
	int indent;
	/* a particles layer's `emitter` map: its keys override this emitter's */
	const AeronConfigNode* base;
	int layer_kind; /* XwaEffectLayerKind of the layer whose keys show, or -1 */
	/* makes `map` when a key is set while it doesn't exist; an empty map without it */
	std::function<AeronConfigNode*()> new_map;
	/* runs after each change of a key of `map` or of a map under it, in the same edit */
	std::function<void()> tidy;
};

void Row_Key(const Ctx& c, const XwaEffectKeyInfo* key);

/* the order of the sections */
const XwaEffectKeySection SECTION_ORDER[] = {
	XWA_EFFECT_SECTION_GENERAL,    XWA_EFFECT_SECTION_LOOK,      XWA_EFFECT_SECTION_SIZE,
	XWA_EFFECT_SECTION_TIMING,     XWA_EFFECT_SECTION_PLACEMENT, XWA_EFFECT_SECTION_OPACITY,
	XWA_EFFECT_SECTION_VISIBILITY, XWA_EFFECT_SECTION_LIGHT,     XWA_EFFECT_SECTION_EMISSION,
	XWA_EFFECT_SECTION_PARTICLES,
};

const char* Section_Label(int section) {
	static const char* const labels[XWA_EFFECT_SECTION_COUNT] = {
		"General", "Look",       "Size",  "Timing",   "Placement and motion",
		"Opacity", "Visibility", "Light", "Emission", "Each particle",
	};
	return section >= 0 && section < XWA_EFFECT_SECTION_COUNT ? labels[section] : "";
}

/* ---- labels ---- */

std::string Key_Label(const char* name) {
	static const struct {
		const char* key;
		const char* label;
	} special[] = {
		{ "sixway", "Six-way flipbook" },
		{ "particles", "Emitter" },
		{ "rate_per_s", "Rate per second" },
		{ "rate_per_m", "Rate per metre" },
		{ "frames_per_s", "Frames per second" },
		{ "power_w", "Power" },
		{ "power_w_per_m", "Power per metre" },
		{ "drag_per_s", "Drag" },
		{ "min_screen_px", "Smallest on screen" },
		{ "offset", "Offset along an axis" },
		{ "offset_m", "Offset by x, y, z" },
		{ "birth_age_ms", "Age at birth" },
		{ "birth_distance_m", "Distance at birth" },
		{ "max_alive", "Most alive" },
		{ "emit_ms", "Emits for" },
		{ "size_m", "Size" },
		{ "speed_m_per_s", "Speed" },
		{ "acceleration_m_per_s2", "Acceleration" },
		{ "max_distance_m", "Farthest flare" },
		{ "min_distance", "Closest size" },
		{ "reference_m", "Reference size" },
		{ "min_m", "Shortest" },
		{ "max_m", "Longest" },
		{ "start_ms", "Start at" },
		{ "per_mesh", "Per mesh of type" },
		{ "per_pixel", "Per pixel" },
		{ "hull_mark", "Hull mark" },
	};
	for (const auto& s : special)
		if (strcmp(s.key, name) == 0)
			return s.label;
	std::string label = name;
	static const char* const suffixes[] = { "_degrees", "_ms", "_m" };
	for (const char* suffix : suffixes) {
		const size_t n = strlen(suffix);
		if (label.size() > n && label.compare(label.size() - n, n, suffix) == 0) {
			label.resize(label.size() - n);
			break;
		}
	}
	for (char& ch : label)
		if (ch == '_')
			ch = ' ';
	if (!label.empty())
		label[0] = (char)toupper((unsigned char)label[0]);
	return label;
}

std::string Key_Help(const XwaEffectKeyInfo* key) {
	std::string help = key->name;
	help += ": ";
	help += key->help ? key->help : "";
	return help;
}

/* ---- reading values ---- */

bool Node_Number(const AeronConfigNode* node, float* out) {
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	if (type != AERON_CONFIG_INT && type != AERON_CONFIG_FLOAT)
		return false;
	*out = (float)AeronConfigNode_Float(node, 0.0);
	return true;
}

bool Node_Pair(const AeronConfigNode* node, float* low, float* high) {
	return AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 2 &&
		   Node_Number(AeronConfigNode_SequenceGet(node, 0), low) &&
		   Node_Number(AeronConfigNode_SequenceGet(node, 1), high);
}

bool Node_Vector(const AeronConfigNode* node, float out[3]) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || AeronConfigNode_SequenceCount(node) != 3)
		return false;
	for (int i = 0; i < 3; ++i)
		if (!Node_Number(AeronConfigNode_SequenceGet(node, (size_t)i), &out[i]))
			return false;
	return true;
}

/* The word a node holds: a string, or true or false. */
const char* Node_Word(const AeronConfigNode* node) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING)
		return AeronConfigNode_String(node, "");
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL)
		return AeronConfigNode_Bool(node, 0) ? "true" : "false";
	return nullptr;
}

/* A key's default, parsed once. */
const AeronConfigNode* Key_Default(const XwaEffectKeyInfo* key) {
	static std::unordered_map<const XwaEffectKeyInfo*, AeronConfigNode*> parsed;
	if (!key || !key->default_yaml)
		return nullptr;
	auto found = parsed.find(key);
	if (found != parsed.end())
		return found->second;
	AeronConfigNode* node = XwaEffectDoc_Parse(key->default_yaml);
	parsed[key] = node;
	return node;
}

/* A number to start from when a key is set: its default, else 0 or its minimum. */
float Key_StartNumber(const XwaEffectKeyInfo* key) {
	float value = 0.0f;
	if (!Node_Number(Key_Default(key), &value))
		value = key->min > 0.0f && key->min < FLT_MAX ? key->min : 0.0f;
	if (key->min > -FLT_MAX && value < key->min)
		value = key->min;
	return value;
}

/* The start, end and power of a value over a particle's life, and the start and end of a colour over it, take
   their units and limits from the key they're in. Kept for the run, as queued edits point to them. */
const XwaEffectKeyInfo* Sub_Key(const XwaEffectKeyInfo* parent, XwaEffectKeyTableId table, const char* name) {
	const XwaEffectKeyInfo* key = XwaEffectKeys_Find(table, name);
	if (!key || table != XWA_EFFECT_KEYS_START_END || strcmp(name, "power") == 0)
		return key;
	static std::map<std::pair<const XwaEffectKeyInfo*, std::string>, XwaEffectKeyInfo> made;
	auto found = made.find({ parent, name });
	if (found != made.end())
		return &found->second;
	XwaEffectKeyInfo info = *key;
	info.type = parent->type == XWA_EFFECT_VALUE_COLOR ? XWA_EFFECT_VALUE_COLOR : XWA_EFFECT_VALUE_RANGE;
	info.unit = parent->unit;
	info.min = parent->min;
	info.max = parent->max;
	info.speed = parent->speed;
	info.logarithmic = parent->logarithmic;
	info.integer = parent->integer;
	info.default_yaml = parent->default_yaml;
	info.sub_table = XWA_EFFECT_KEYS_NONE;
	return &(made[{ parent, name }] = info);
}

/* ---- writing values: queued, so they run once the window is drawn ---- */

/* The map that holds `key`: the layer's or its kind's own. */
const AeronConfigNode* Ctx_Holder(const Ctx& c, const char* key) {
	if (AeronConfigNode_MapGet(c.map, key))
		return c.map;
	if (AeronConfigNode_MapGet(c.kind_map, key))
		return c.kind_map;
	return c.map;
}

/* The map of `c` to change, made in its parent when it doesn't exist. Runs in a queued edit. */
AeronConfigNode* Ctx_MapForEdit(const Ctx& c) {
	if (c.map)
		return Ed_Mutable(c.map, false);
	AeronConfigNode* parent = Ed_Mutable(c.parent, false);
	if (!parent || !c.parent_key)
		return nullptr;
	AeronConfigNode* made = c.new_map ? c.new_map() : XwaEffectDoc_NewMap();
	if (!made || !AeronConfigNode_MapSet(parent, c.parent_key, made)) {
		AeronConfigNode_Free(made);
		return nullptr;
	}
	return AeronConfigNode_MapValueAtMutable(parent, AeronConfigNode_MapFindIndex(parent, c.parent_key));
}

/* Sets `key` to what `make` returns. */
void Set(const Ctx& c, const char* key, std::function<AeronConfigNode*()> make) {
	if (c.ro)
		return;
	const Ctx ctx = c;
	const std::string name = key;
	const AeronConfigNode* holder = Ctx_Holder(c, key);
	Ed_QueueTreeEdit([ctx, name, holder, make] {
		AeronConfigNode* map = holder ? Ed_Mutable(holder, false) : Ctx_MapForEdit(ctx);
		AeronConfigNode* value = map ? make() : nullptr;
		if (value && !AeronConfigNode_MapSet(map, name.c_str(), value))
			AeronConfigNode_Free(value);
		if (ctx.tidy)
			ctx.tidy();
	});
}

/* Removes `key`, which puts back its default. */
void Remove(const Ctx& c, const char* key) {
	if (c.ro)
		return;
	AeronConfigNode* holder = Ed_Mutable(Ctx_Holder(c, key), false);
	const std::string name = key;
	const std::function<void()> tidy = c.tidy;
	Ed_QueueTreeEdit([holder, name, tidy] {
		AeronConfigNode_MapRemoveAt(holder, AeronConfigNode_MapFindIndex(holder, name.c_str()));
		if (tidy)
			tidy();
	});
}

/* Sets item `index` of a list to what `make` returns. */
void Set_Item(const AeronConfigNode* list, int index, std::function<AeronConfigNode*()> make) {
	AeronConfigNode* items = Ed_Mutable(list, false);
	Ed_QueueTreeEdit([items, index, make] {
		AeronConfigNode* made = make();
		if (made && !AeronConfigNode_SequenceSetAt(items, (size_t)index, made))
			AeronConfigNode_Free(made);
	});
}

AeronConfigNode* Make_Range(float low, float high, bool integer) {
	if (low == high)
		return XwaEffectDoc_NewNumber(low, integer);
	return XwaEffectDoc_NewPair(low < high ? low : high, low < high ? high : low, integer);
}

/* ---- names offered by NAME and ASSET values ---- */

std::vector<std::string> Names_Of(int kind) {
	std::vector<std::string> names;
	auto section = [&](XwaEffectDocSection s) {
		const AeronConfigNode* maps[2] = { XwaEffectDoc_ModSection(s, 0), XwaEffectDoc_StockSection(s) };
		for (int m = 0; m < 2; ++m)
			for (size_t i = 0; i < AeronConfigNode_MapCount(maps[m]); ++i) {
				const char* name = AeronConfigNode_MapKeyAt(maps[m], i);
				if (m == 0 || !AeronConfigNode_MapGet(maps[0], name))
					names.push_back(name);
			}
		std::sort(names.begin(), names.end());
	};
	auto assets = [&](XwaEffectAssetKind k) {
		for (int i = 0; i < XwaEffectAssets_Count(k); ++i)
			names.push_back(XwaEffectAssets_Name(k, i));
	};
	switch (kind) {
		case XWA_EFFECT_NAMES_EMITTER:
			section(XWA_EFFECT_DOC_EMITTERS);
			break;
		case XWA_EFFECT_NAMES_LIGHT:
			section(XWA_EFFECT_DOC_LIGHTS);
			break;
		case XWA_EFFECT_NAMES_EFFECT:
			section(XWA_EFFECT_DOC_EFFECTS);
			break;
		case XWA_EFFECT_NAMES_SIXWAY:
			assets(XWA_EFFECT_ASSET_SIXWAY);
			break;
		case XWA_EFFECT_NAMES_VOLUME:
			assets(XWA_EFFECT_ASSET_VOLUME);
			break;
		case XWA_EFFECT_NAMES_FLAT_OR_GROUP:
			assets(XWA_EFFECT_ASSET_FLAT);
			break;
		case XWA_EFFECT_NAMES_MESH_TYPE:
			for (uint32_t i = 0; i < Aeron_FlightNameCount(AERON_FLIGHT_MESH_TYPES); ++i)
				if (const char* name = Aeron_FlightName(AERON_FLIGHT_MESH_TYPES, i))
					if (name[0])
						names.push_back(name);
			break;
		default:
			break;
	}
	return names;
}

/* A list of names to pick from, with `words` first; `current` shows even when it isn't in the list. Returns
   true with the picked name in `out`. */
bool Name_Combo(const char* id, const char* current, const std::vector<std::string>& names,
				const char* const* words, std::string* out) {
	bool picked = false;
	const bool is_word = [&] {
		for (int i = 0; words && words[i]; ++i)
			if (current && strcmp(current, words[i]) == 0)
				return true;
		return false;
	}();
	const bool known = is_word || (current && std::find(names.begin(), names.end(), current) != names.end());
	char preview[96];
	snprintf(preview, sizeof preview, "%s%s", current ? current : "",
			 current && current[0] && !known ? "  (not found)" : "");
	if (ImGui::BeginCombo(id, preview, ImGuiComboFlags_HeightLarge)) {
		for (int i = 0; words && words[i]; ++i)
			if (ImGui::Selectable(words[i], current && strcmp(current, words[i]) == 0)) {
				*out = words[i];
				picked = true;
			}
		if (words && words[0] && !names.empty())
			ImGui::Separator();
		for (const std::string& name : names)
			if (ImGui::Selectable(name.c_str(), current && name == current)) {
				*out = name;
				picked = true;
			}
		if (names.empty() && !(words && words[0]))
			ImGui::TextDisabled("None found.");
		ImGui::EndCombo();
	}
	return picked && !(current && *out == current);
}

/* A value for a key that is added: its default, or what its type starts with. */
AeronConfigNode* Key_NewValue(const XwaEffectKeyInfo* key) {
	if (const AeronConfigNode* def = Key_Default(key))
		return AeronConfigNode_Copy(def);
	char yaml[192];
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
		case XWA_EFFECT_VALUE_START_END:
			return XwaEffectDoc_NewNumber(Key_StartNumber(key), key->integer);
		case XWA_EFFECT_VALUE_LENGTH:
		case XWA_EFFECT_VALUE_SIZE:
			return XwaEffectDoc_Parse("{of: source, scale: 1.0}");
		case XWA_EFFECT_VALUE_VECTOR: {
			const float zero[3] = { 0.0f, 0.0f, 0.0f };
			return XwaEffectDoc_NewVector(zero);
		}
		case XWA_EFFECT_VALUE_COLOR:
			return XwaEffectDoc_Parse("[1.0, 1.0, 1.0]");
		case XWA_EFFECT_VALUE_CHOICE:
			return XwaEffectDoc_NewWord(key->words && key->words[0] ? key->words[0] : "");
		case XWA_EFFECT_VALUE_BOOL:
			return XwaEffectDoc_NewBool(1);
		case XWA_EFFECT_VALUE_CURVE:
			return XwaEffectDoc_Parse(
				strcmp(key->name, "lens_flare") == 0
					? "[[0.0, 1.0], [100.0, 0.0]]"
					: "[[0.0, [1.0, 0.8, 0.5], 2000.0], [500.0, [1.0, 0.5, 0.2], 0.0]]");
		case XWA_EFFECT_VALUE_RAMP:
			return XwaEffectDoc_Parse("[[0.0, [1.0, 0.3, 0.1]], [1.0, [1.0, 0.9, 0.6]]]");
		case XWA_EFFECT_VALUE_ASSET: {
			if (key->names == XWA_EFFECT_NAMES_GROUP)
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			const std::vector<std::string> names = Names_Of(key->names);
			if (names.empty() && key->names == XWA_EFFECT_NAMES_FLAT_OR_GROUP)
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			return XwaEffectDoc_NewString(names.empty() ? "name" : names[0].c_str());
		}
		case XWA_EFFECT_VALUE_NAME: {
			const std::vector<std::string> names = Names_Of(key->names);
			return XwaEffectDoc_NewString(names.empty() ? "none" : names[0].c_str());
		}
		case XWA_EFFECT_VALUE_LIGHT: {
			const std::vector<std::string> names = Names_Of(XWA_EFFECT_NAMES_LIGHT);
			if (!names.empty())
				return XwaEffectDoc_NewString(names[0].c_str());
			return XwaEffectDoc_Parse("{color: [1.0, 0.8, 0.5], power_w: 500.0}");
		}
		case XWA_EFFECT_VALUE_MAP:
			switch (key->sub_table) {
				case XWA_EFFECT_KEYS_OFFSET:
					return XwaEffectDoc_Parse("{along: camera, of: source, scale: 0.5}");
				case XWA_EFFECT_KEYS_SPREAD:
					return XwaEffectDoc_Parse("{shape: sphere, of: source, scale: 0.5}");
				case XWA_EFFECT_KEYS_WHEN:
					return XwaEffectDoc_Parse("{object: true}");
				case XWA_EFFECT_KEYS_LOOK:
					if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY)) {
						snprintf(yaml, sizeof yaml, "{sixway: %s}",
								 XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0));
						return XwaEffectDoc_Parse(yaml);
					}
					return XwaEffectDoc_Parse("none");
				default:
					return XwaEffectDoc_NewMap();
			}
		default:
			return XwaEffectDoc_NewNull();
	}
}

/* ---- forms: a key that can be a value, a word, a vector or a map ---- */

struct Forms {
	enum Kind { VALUE, WORD, MAP, VECTOR };
	std::vector<std::string> labels;
	std::vector<Kind> kinds;
	int current = -1;
	void add(const char* label, Kind kind) {
		labels.push_back(label);
		kinds.push_back(kind);
	}
};

/* The label of the map form of a key that can also be a value or a word. */
const char* Map_FormLabel(const XwaEffectKeyInfo* key) {
	switch (key->sub_table) {
		case XWA_EFFECT_KEYS_MOTION:
			return "thrown";
		case XWA_EFFECT_KEYS_ROTATION:
			return "along an axis";
		case XWA_EFFECT_KEYS_PLAY:
			return "custom";
		case XWA_EFFECT_KEYS_LOOP:
			return "a stretch";
		case XWA_EFFECT_KEYS_SPEED:
			return "follows the size";
		case XWA_EFFECT_KEYS_COUNT:
			return "per mesh";
		case XWA_EFFECT_KEYS_LIGHT:
			return "its own light";
		default:
			return "start to end";
	}
}

Forms Key_Forms(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	Forms f;
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
			f.add(key->integer ? "a count" : "a value", Forms::VALUE);
			break;
		case XWA_EFFECT_VALUE_START_END:
			f.add("one value", Forms::VALUE);
			break;
		case XWA_EFFECT_VALUE_COLOR:
			f.add("one colour", Forms::VALUE);
			break;
		case XWA_EFFECT_VALUE_BOOL:
			f.add("on or off", Forms::VALUE);
			break;
		case XWA_EFFECT_VALUE_CURVE:
			f.add("a curve", Forms::VALUE);
			break;
		case XWA_EFFECT_VALUE_CHOICE:
			f.add("a choice", Forms::VALUE);
			break;
		case XWA_EFFECT_VALUE_NAME:
		case XWA_EFFECT_VALUE_LIGHT:
			f.add(key->names == XWA_EFFECT_NAMES_LIGHT ? "a named light" : "a name", Forms::VALUE);
			break;
		default:
			return f;
	}
	/* the words that stand for something else than the value; a choice's and a name's words are in its list
	 */
	if (key->type != XWA_EFFECT_VALUE_CHOICE && key->type != XWA_EFFECT_VALUE_NAME)
		for (int i = 0; key->words && key->words[i]; ++i)
			f.add(key->words[i], Forms::WORD);
	if (strcmp(key->name, "direction") == 0)
		f.add("a vector", Forms::VECTOR);
	/* a sprite layer's loop is only on or off */
	const bool loop_stretch = key->sub_table != XWA_EFFECT_KEYS_LOOP ||
							  c.layer_kind == XWA_EFFECT_LAYER_SIXWAY ||
							  (c.table == XWA_EFFECT_KEYS_LOOK && (c.where & XWA_EFFECT_WHERE_SIXWAY_LOOK));
	if (key->sub_table != XWA_EFFECT_KEYS_NONE && loop_stretch)
		f.add(Map_FormLabel(key), Forms::MAP);
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	const char* word = Node_Word(value);
	for (size_t i = 0; i < f.kinds.size() && f.current < 0; ++i)
		if ((f.kinds[i] == Forms::WORD && word && f.labels[i] == word) ||
			(f.kinds[i] == Forms::MAP && type == AERON_CONFIG_MAP) ||
			(f.kinds[i] == Forms::VECTOR && type == AERON_CONFIG_SEQUENCE))
			f.current = (int)i;
	if (f.current < 0)
		f.current = 0;
	return f;
}

/* A map for the map form of `key`, from its value `from`. */
AeronConfigNode* Map_Starter(const XwaEffectKeyInfo* key, const AeronConfigNode* from) {
	char yaml[256];
	float value = 0.0f;
	const bool number = Node_Number(from, &value) || Node_Number(Key_Default(key), &value);
	float low = 0.0f, high = 0.0f;
	if (Node_Pair(from, &low, &high))
		value = (low + high) * 0.5f;
	switch (key->sub_table) {
		case XWA_EFFECT_KEYS_START_END:
			if (key->type == XWA_EFFECT_VALUE_COLOR) {
				float rgb[3] = { 1.0f, 1.0f, 1.0f };
				if (!Node_Vector(from, rgb))
					Node_Vector(Key_Default(key), rgb);
				snprintf(yaml, sizeof yaml, "{start: [%.6g, %.6g, %.6g], end: [%.6g, %.6g, %.6g]}", rgb[0],
						 rgb[1], rgb[2], rgb[0], rgb[1], rgb[2]);
			} else {
				const float v = number ? value : 1.0f;
				snprintf(yaml, sizeof yaml, "{start: %.6g, end: %.6g}", v, v);
			}
			break;
		case XWA_EFFECT_KEYS_RATE:
			snprintf(yaml, sizeof yaml, "{start: %.6g, end: 0.0}", number ? value : 1.0f);
			break;
		case XWA_EFFECT_KEYS_SPEED:
			snprintf(yaml, sizeof yaml, "{reference_m: 10.0, follows_size: 0.5}");
			break;
		case XWA_EFFECT_KEYS_COUNT:
			snprintf(yaml, sizeof yaml, "{per_mesh: fuselage}");
			break;
		case XWA_EFFECT_KEYS_MOTION:
			snprintf(yaml, sizeof yaml, "{speed_m_per_s: 20.0}");
			break;
		case XWA_EFFECT_KEYS_ROTATION:
			snprintf(yaml, sizeof yaml, "{along: up}");
			break;
		case XWA_EFFECT_KEYS_PLAY:
			snprintf(yaml, sizeof yaml, "{life: 1.0}");
			break;
		case XWA_EFFECT_KEYS_LOOP:
			snprintf(yaml, sizeof yaml, "{from_ms: 0.0, to_ms: 1000.0}");
			break;
		case XWA_EFFECT_KEYS_LIGHT:
			snprintf(yaml, sizeof yaml, "{color: [1.0, 0.8, 0.5], power_w: 500.0}");
			break;
		default:
			snprintf(yaml, sizeof yaml, "{}");
			break;
	}
	return XwaEffectDoc_Parse(yaml);
}

/* The node a key gets when its form changes to `form`. */
AeronConfigNode* Form_Node(const XwaEffectKeyInfo* key, const Forms& forms, int form,
						   const AeronConfigNode* from) {
	switch (forms.kinds[(size_t)form]) {
		case Forms::WORD:
			return XwaEffectDoc_NewWord(forms.labels[(size_t)form].c_str());
		case Forms::VECTOR: {
			const float forward[3] = { 0.0f, 0.0f, 1.0f };
			return XwaEffectDoc_NewVector(forward);
		}
		case Forms::MAP:
			return Map_Starter(key, from);
		case Forms::VALUE:
		default:
			break;
	}
	/* back to a value: from a map's start when it has one */
	const AeronConfigNode* start = AeronConfigNode_MapGet(from, "start");
	if (start && key->type != XWA_EFFECT_VALUE_LIGHT)
		return AeronConfigNode_Copy(start);
	return Key_NewValue(key);
}

/* ---- the row's buttons: the dice in the first place, the reset button in the second ---- */

struct Dice {
	bool shown, on;
	const char* tooltip;
	std::function<void()> click;
};

Dice s_dice;

/* ---- problems ---- */

/* The problems about `node`, and with `inside`, about what's in it too. */
void Problems_Under(const AeronConfigNode* node, bool inside, int indent) {
	if (!node)
		return;
	for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
		const AeronConfigNode* at = nullptr;
		const char* message = XwaEffectDoc_Problem(i, &at);
		if (at && (at == node || (inside && XwaEffectDoc_NodeIsIn(at, node))))
			EdW::PropNote(message, EdW::COLOR_WARNING, indent);
	}
}

/* ---- values ---- */

/* A number or a range, with the dice that turns one into the other. */
void Value_Range(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value, bool dice) {
	const bool integer = key->integer != 0;
	const int decimals = EdW::Decimals(key->speed, integer);
	float low = 0.0f, high = 0.0f;
	const bool pair = Node_Pair(value, &low, &high);
	if (!pair && !Node_Number(value, &low))
		low = Key_StartNumber(key);
	/* an emitter's pair of cone angles isn't a range: up or down, then sideways */
	const bool cone_pair = c.table == XWA_EFFECT_KEYS_EMITTER && strcmp(key->name, "cone_degrees") == 0;
	const float speed = key->speed > 0.0f ? key->speed : 0.01f;
	if (pair) {
		if (EdW::Range("##range", &low, &high, speed, key->min, key->max, key->unit, decimals))
			Set(c, key->name, [low, high, integer, cone_pair] {
				return cone_pair ? XwaEffectDoc_NewPair(low, high, integer) : Make_Range(low, high, integer);
			});
		if (cone_pair)
			EdW::HelpTooltip("The first angle is up or down, the second sideways.");
	} else if (EdW::Number("##value", &low, speed, key->min, key->max, key->unit, decimals)) {
		Set(c, key->name, [low, integer] { return XwaEffectDoc_NewNumber(low, integer); });
	}
	if (!dice)
		return;
	const Ctx ctx = c;
	const XwaEffectKeyInfo* k = key;
	s_dice.shown = true;
	s_dice.on = pair;
	s_dice.tooltip =
		cone_pair ? (pair ? "Use one cone angle" : "Use two angles: up or down, then sideways")
				  : (pair ? "Use one value" : "Use a random range: each copy or particle gets its own value");
	s_dice.click = [ctx, k, pair, low, high, integer, cone_pair] {
		if (pair) {
			const float mean = integer ? floorf((low + high) * 0.5f + 0.5f) : (low + high) * 0.5f;
			Set(ctx, k->name, [mean, integer] { return XwaEffectDoc_NewNumber(mean, integer); });
			return;
		}
		float a = low * 0.8f, b = low * 1.2f;
		if (integer)
			a = floorf(a), b = ceilf(b);
		if (a == b)
			b = a + 1.0f;
		if (k->min > -FLT_MAX && a < k->min)
			a = k->min;
		if (k->max < FLT_MAX && b > k->max)
			b = k->max;
		if (cone_pair)
			a = b = low;
		Set(ctx, k->name, [a, b, integer] { return XwaEffectDoc_NewPair(a, b, integer); });
	};
}

/* A length: {of: source, scale, min_m, max_m, shared} or {metres}. Its mode and its value show on its row,
   its other keys as rows under it (Rows_Under). With `can_split`, a size can become {start, end}. */
void Value_Length(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value, bool can_split) {
	const bool metres = AeronConfigNode_MapGet(value, "metres") != nullptr;
	const AeronConfigNode* number = AeronConfigNode_MapGet(value, metres ? "metres" : "scale");
	{
		/* the button shows the length's mode, so its value needs no unit */
		static const char* const forms[] = { "\xC3\x97 source", "metres", "start to end" };
		const int form = EdW::FormMenu("##length_form", forms, can_split ? 3 : 2, metres ? 1 : 0, true);
		if (form == 2) {
			const AeronConfigNode* from = value;
			Set(c, key->name, [from] {
				AeronConfigNode* map = XwaEffectDoc_NewMap();
				AeronConfigNode* start =
					from ? AeronConfigNode_Copy(from) : XwaEffectDoc_Parse("{of: source, scale: 0.5}");
				AeronConfigNode* end =
					from ? AeronConfigNode_Copy(from) : XwaEffectDoc_Parse("{of: source, scale: 2.0}");
				if (map && start && AeronConfigNode_MapSet(map, "start", start)) {
					start = nullptr;
					if (end && AeronConfigNode_MapSet(map, "end", end))
						return map;
				}
				AeronConfigNode_Free(map);
				AeronConfigNode_Free(start);
				AeronConfigNode_Free(end);
				return (AeronConfigNode*)nullptr;
			});
		} else if (form >= 0) {
			/* keeps the length, and its range, for the preview's source: a share of it becomes metres, and
			 * back */
			float low = 1.0f, high = 1.0f;
			if (Node_Number(number, &low))
				high = low;
			else
				Node_Pair(number, &low, &high);
			const float factor =
				form == 1 ? g_ed.source_m : 1.0f / (g_ed.source_m > 0.0f ? g_ed.source_m : 1.0f);
			low *= factor, high *= factor;
			const bool per_pixel = AeronConfigNode_Bool(AeronConfigNode_MapGet(value, "per_pixel"), 0) != 0;
			Set(c, key->name, [form, low, high, per_pixel] {
				AeronConfigNode* length = XwaEffectDoc_Parse(form == 1 ? "{}" : "{of: source}");
				AeronConfigNode* v =
					low == high ? XwaEffectDoc_NewNumber(low, 0) : XwaEffectDoc_NewPair(low, high, 0);
				if (!length || !v || !AeronConfigNode_MapSet(length, form == 1 ? "metres" : "scale", v)) {
					AeronConfigNode_Free(length);
					AeronConfigNode_Free(v);
					return (AeronConfigNode*)nullptr;
				}
				AeronConfigNode* flag = per_pixel ? XwaEffectDoc_NewBool(1) : nullptr;
				if (flag && !AeronConfigNode_MapSet(length, "per_pixel", flag))
					AeronConfigNode_Free(flag);
				return length;
			});
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	if (!value) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("not set");
		return;
	}
	Ctx inner = c;
	inner.map = value;
	inner.kind_map = nullptr;
	inner.new_map = nullptr;
	inner.parent = Ctx_Holder(c, key->name);
	inner.parent_key = key->name;
	inner.base = nullptr;
	inner.table = XWA_EFFECT_KEYS_LENGTH;
	static XwaEffectKeyInfo scale = [] {
		XwaEffectKeyInfo key = *XwaEffectKeys_Find(XWA_EFFECT_KEYS_LENGTH, "scale");
		key.unit = nullptr;
		return key;
	}();
	const XwaEffectKeyInfo* value_key =
		metres ? XwaEffectKeys_Find(XWA_EFFECT_KEYS_LENGTH, "metres") : &scale;
	Value_Range(inner, value_key, number ? number : Key_Default(value_key), true);
}

/* A colour [r, g, b]. Channels that are ranges show as rows under it (Rows_Under). */
void Value_Color(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	float rgb[3] = { 1.0f, 1.0f, 1.0f };
	if (!Node_Vector(value, rgb)) {
		/* random channels: their rows show them */
		if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE)
			return;
		Node_Vector(Key_Default(key), rgb);
	}
	if (EdW::Color("##color", rgb)) {
		const float r = rgb[0], g = rgb[1], b = rgb[2];
		Set(c, key->name, [r, g, b] {
			const float v[3] = { r, g, b };
			return XwaEffectDoc_NewVector(v);
		});
	}
}

/* An asset: a flipbook's or a volume's name, or an image group. */
void Value_Asset(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	const bool group =
		key->names == XWA_EFFECT_NAMES_GROUP || (key->names == XWA_EFFECT_NAMES_FLAT_OR_GROUP &&
												 (type == AERON_CONFIG_INT || type == AERON_CONFIG_FLOAT));
	if (key->names == XWA_EFFECT_NAMES_FLAT_OR_GROUP && !c.ro && type != AERON_CONFIG_SEQUENCE) {
		static const char* const forms[] = { "a flat flipbook", "an image group" };
		const int form = EdW::FormMenu("##asset_form", forms, 2, group ? 1 : 0);
		if (form == 0)
			Set(c, key->name, [] {
				return XwaEffectDoc_NewString(XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT)
												  ? XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0)
												  : "name");
			});
		else if (form == 1)
			Set(c, key->name, [] {
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			});
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	/* a list: its rows show the choices */
	if (type == AERON_CONFIG_SEQUENCE)
		return;
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (group) {
		int number = (int)AeronConfigNode_Int(value, 1);
		if (ImGui::DragInt("##group", &number, 0.2f, 1, 65535, "group %d", ImGuiSliderFlags_AlwaysClamp))
			Set(c, key->name, [number] { return XwaEffectDoc_NewNumber(number, 1); });
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
			int images = -1;
			for (int i = 0; i < XwaEffectAssets_GroupCount() && images < 0; ++i) {
				int count = 0;
				if (XwaEffectAssets_Group(i, &count) == number)
					images = count;
			}
			if (images > 0)
				ImGui::SetTooltip("Image group %d: %d images", number, images);
			else
				ImGui::SetTooltip(images == 0 ? "Image group %d" : "Image group %d isn't found", number);
		}
		return;
	}
	std::string picked;
	const char* word = Node_Word(value);
	if (Name_Combo("##asset", word ? word : "", Names_Of(key->names), nullptr, &picked))
		Set(c, key->name, [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
}

/* An emitter's look: none, {sixway: NAME, ...} or {sprite: NAME or GROUP, ...}. */
void Value_Look(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	const int current = AeronConfigNode_MapGet(value, "sixway")   ? 1
						: AeronConfigNode_MapGet(value, "sprite") ? 2
																  : 0;
	static const char* const forms[] = { "none", "a six-way flipbook", "a sprite" };
	if (!c.ro) {
		const int form = EdW::FormMenu("##look_form", forms, 3, current);
		if (form >= 0)
			Set(c, key->name, [form] {
				char yaml[128];
				if (form == 1)
					snprintf(yaml, sizeof yaml, "{sixway: %s}",
							 XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY)
								 ? XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0)
								 : "name");
				else if (form == 2 && XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT))
					snprintf(yaml, sizeof yaml, "{sprite: %s}",
							 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0));
				else if (form == 2)
					snprintf(yaml, sizeof yaml, "{sprite: %d}",
							 XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1);
				else
					snprintf(yaml, sizeof yaml, "none");
				return XwaEffectDoc_Parse(yaml);
			});
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(forms[current]);
}

/* The value widget of `key`: `value` is its value, its emitter's for an override that isn't set, or NULL. */
void Value_Key(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	const AeronConfigNode* shown = value ? value : Key_Default(key);
	if (key->type == XWA_EFFECT_VALUE_LENGTH) {
		Value_Length(c, key, value, false);
		return;
	}
	if (key->type == XWA_EFFECT_VALUE_SIZE) {
		if (AeronConfigNode_MapGet(value, "start")) {
			/* its start and end rows show it */
			if (!c.ro && c.layer_kind == XWA_EFFECT_LAYER_RIBBON) {
				if (ImGui::SmallButton("one size")) {
					const AeronConfigNode* start = AeronConfigNode_MapGet(value, "start");
					Set(c, key->name, [start] { return AeronConfigNode_Copy(start); });
				}
			}
		} else {
			Value_Length(c, key, value,
						 c.layer_kind == XWA_EFFECT_LAYER_RIBBON ||
							 c.layer_kind == XWA_EFFECT_LAYER_SHOCKWAVE);
		}
		return;
	}
	if (key->sub_table == XWA_EFFECT_KEYS_LOOK) {
		Value_Look(c, key, value);
		return;
	}
	const Forms forms = Key_Forms(c, key, shown);
	const Forms::Kind kind = forms.kinds.empty() ? Forms::VALUE : forms.kinds[(size_t)forms.current];
	if (!c.ro && forms.labels.size() > 1) {
		std::vector<const char*> labels;
		for (const std::string& label : forms.labels)
			labels.push_back(label.c_str());
		/* a map has no value on its row, so the button shows its form */
		const int form =
			EdW::FormMenu("##form", labels.data(), (int)labels.size(), forms.current, kind == Forms::MAP);
		if (form >= 0) {
			const XwaEffectKeyInfo* k = key;
			Set(c, key->name, [k, forms, form, shown] { return Form_Node(k, forms, form, shown); });
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	ImGui::SetNextItemWidth(-FLT_MIN);
	const char* word = Node_Word(shown);
	if (kind == Forms::WORD) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(word ? word : "");
		return;
	}
	/* the map's rows show its keys */
	if (kind == Forms::MAP)
		return;
	if (kind == Forms::VECTOR) {
		float v[3] = { 0.0f, 0.0f, 1.0f };
		Node_Vector(shown, v);
		if (EdW::Vector("##vector", v, 0.01f, nullptr, 2)) {
			const float x = v[0], y = v[1], z = v[2];
			Set(c, key->name, [x, y, z] {
				const float n[3] = { x, y, z };
				return XwaEffectDoc_NewVector(n);
			});
		}
		return;
	}
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
		case XWA_EFFECT_VALUE_START_END:
			Value_Range(c, key, shown, key->type != XWA_EFFECT_VALUE_NUMBER);
			break;
		case XWA_EFFECT_VALUE_VECTOR: {
			float v[3] = { 0.0f, 0.0f, 0.0f };
			Node_Vector(shown, v);
			if (EdW::Vector("##vector", v, key->speed, key->unit, EdW::Decimals(key->speed, false))) {
				const float x = v[0], y = v[1], z = v[2];
				Set(c, key->name, [x, y, z] {
					const float n[3] = { x, y, z };
					return XwaEffectDoc_NewVector(n);
				});
			}
			break;
		}
		case XWA_EFFECT_VALUE_COLOR:
			Value_Color(c, key, shown);
			break;
		case XWA_EFFECT_VALUE_BOOL: {
			bool on = AeronConfigNode_Bool(shown, 0) != 0;
			if (ImGui::Checkbox("##bool", &on))
				Set(c, key->name, [on] { return XwaEffectDoc_NewBool(on); });
			break;
		}
		case XWA_EFFECT_VALUE_CHOICE: {
			std::vector<std::string> items;
			if (key->names == XWA_EFFECT_NAMES_LIGHT)
				items = Names_Of(XWA_EFFECT_NAMES_LIGHT);
			std::string picked;
			if (Name_Combo("##choice", word ? word : "", items, key->words, &picked))
				Set(c, key->name, [picked] { return XwaEffectDoc_NewWord(picked.c_str()); });
			break;
		}
		case XWA_EFFECT_VALUE_NAME:
		case XWA_EFFECT_VALUE_LIGHT: {
			const bool emitter = key->names == XWA_EFFECT_NAMES_EMITTER && word && strcmp(word, "none") != 0;
			if (emitter)
				ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
			std::string picked;
			if (Name_Combo("##name", word ? word : "", Names_Of(key->names),
						   key->type == XWA_EFFECT_VALUE_NAME ? key->words : nullptr, &picked))
				Set(c, key->name, [picked] { return XwaEffectDoc_NewWord(picked.c_str()); });
			if (emitter) {
				ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
				ImGui::EndDisabled();
				if (EdW::IconButton("##open", EdW::ICON_OPEN, "Opens the emitter")) {
					const EdPath back = g_ed.selection;
					const std::string name = word;
					Ed_Queue([back, name] {
						Ed_OpenEntry(XWA_EFFECT_DOC_EMITTERS, name.c_str());
						g_ed.back = back;
						g_ed.has_back = true;
					});
				}
				ImGui::BeginDisabled(c.ro);
			}
			break;
		}
		case XWA_EFFECT_VALUE_ASSET:
			Value_Asset(c, key, shown);
			break;
		case XWA_EFFECT_VALUE_CURVE:
			/* its rows show its points */
			if (AeronConfigNode_Type(shown) != AERON_CONFIG_SEQUENCE) {
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("the default");
			}
			break;
		case XWA_EFFECT_VALUE_RAMP:
			/* its rows show its stops */
			if (AeronConfigNode_Type(shown) != AERON_CONFIG_SEQUENCE) {
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("none");
			}
			break;
		case XWA_EFFECT_VALUE_MAP:
			if (!value) {
				ImGui::AlignTextToFramePadding();
				ImGui::TextDisabled("not set");
			}
			break;
		default:
			break;
	}
}

/* ---- the rows under a key ---- */

/* The rows of the keys of `table` in `map`: those that are set, or main; "+ more" adds the others. `skip`
   lists keys that the parent's row shows itself. */
void Rows_Map(const Ctx& c, const AeronConfigNode* map, const XwaEffectKeyInfo* parent_key,
			  XwaEffectKeyTableId table, uint32_t where, const char* const* skip) {
	int count = 0;
	const XwaEffectKeyInfo* keys = XwaEffectKeys_Table(table, &count);
	Ctx inner = c;
	inner.map = map;
	inner.kind_map = nullptr;
	inner.new_map = nullptr;
	inner.parent = Ctx_Holder(c, parent_key->name);
	inner.parent_key = parent_key->name;
	inner.base = nullptr;
	inner.table = table;
	inner.where = where;
	inner.indent = c.indent + 1;
	std::vector<const XwaEffectKeyInfo*> others;
	for (int i = 0; i < count; ++i) {
		const XwaEffectKeyInfo* key = Sub_Key(parent_key, table, keys[i].name);
		bool skipped = false;
		for (int s = 0; skip && skip[s]; ++s)
			skipped |= strcmp(skip[s], key->name) == 0;
		if (skipped || !XwaEffectKeys_Takes(key, where) || key->type == XWA_EFFECT_VALUE_LIST)
			continue;
		if (AeronConfigNode_MapGet(map, key->name) || key->main)
			Row_Key(inner, key);
		else
			others.push_back(key);
	}
	if (others.empty() || c.ro)
		return;
	EdW::PropRow("", nullptr, EdW::LABEL_SET, inner.indent);
	ImGui::PushID("more");
	if (ImGui::SmallButton("+ more"))
		ImGui::OpenPopup("more");
	ImGui::SetItemTooltip("Adds a key to %s", parent_key->name);
	if (ImGui::BeginPopup("more")) {
		for (const XwaEffectKeyInfo* key : others) {
			const std::string label = Key_Label(key->name);
			if (ImGui::MenuItem(label.c_str())) {
				const XwaEffectKeyInfo* k = key;
				Set(inner, key->name, [k] { return Key_NewValue(k); });
			}
			EdW::HelpTooltip(Key_Help(key).c_str());
		}
		ImGui::EndPopup();
	}
	ImGui::PopID();
}

/* A curve: lens_flare [[ms, strength]], or a light's [[ms, [r, g, b], power_w]]. */
void Rows_Curve(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const bool light = strcmp(key->name, "lens_flare") != 0;
	AeronConfigNode* items = Ed_Mutable(list, c.ro);
	const int count = (int)AeronConfigNode_SequenceCount(list);
	const int indent = c.indent + 1;
	for (int i = 0; i < count; ++i) {
		const AeronConfigNode* point = AeronConfigNode_SequenceGet(list, (size_t)i);
		ImGui::PushID(i);
		char label[32];
		snprintf(label, sizeof label, "Point %d", i + 1);
		EdW::PropRow(label, light ? "Time, colour and power in watts" : "Time and flare strength",
					 EdW::LABEL_SET, indent);
		float ms = 0.0f;
		Node_Number(AeronConfigNode_SequenceGet(point, 0), &ms);
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		const float width = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
		ImGui::BeginDisabled(c.ro);
		if (EdW::Number("##ms", &ms, 5.0f, 0.0f, FLT_MAX, "ms", 0, width))
			Set_Item(point, 0, [ms] { return XwaEffectDoc_NewNumber(ms, 0); });
		ImGui::SameLine(0.0f, spacing);
		if (light) {
			float rgb[3] = { 1.0f, 1.0f, 1.0f }, watts = 0.0f;
			Node_Vector(AeronConfigNode_SequenceGet(point, 1), rgb);
			Node_Number(AeronConfigNode_SequenceGet(point, 2), &watts);
			if (ImGui::ColorEdit3("##rgb", rgb,
								  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float |
									  ImGuiColorEditFlags_HDR)) {
				const float r = rgb[0], g = rgb[1], b = rgb[2];
				Set_Item(point, 1, [r, g, b] {
					const float v[3] = { r, g, b };
					return XwaEffectDoc_NewVector(v);
				});
			}
			ImGui::SameLine(0.0f, spacing);
			if (EdW::Number("##watts", &watts, 10.0f, 0.0f, FLT_MAX, "W", 0, -FLT_MIN))
				Set_Item(point, 2, [watts] { return XwaEffectDoc_NewNumber(watts, 0); });
		} else {
			float strength = 0.0f;
			Node_Number(AeronConfigNode_SequenceGet(point, 1), &strength);
			if (EdW::Number("##strength", &strength, 0.01f, 0.0f, FLT_MAX, nullptr, 2, -FLT_MIN))
				Set_Item(point, 1, [strength] { return XwaEffectDoc_NewNumber(strength, 0); });
		}
		ImGui::EndDisabled();
		if (!c.ro) {
			EdW::PropButtons();
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine();
			if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes the point"))
				Ed_QueueTreeEdit([items, i] { AeronConfigNode_SequenceRemoveAt(items, (size_t)i); });
		}
		Problems_Under(point, true, indent);
		ImGui::PopID();
	}
	if (!c.ro && count < XWA_EFFECT_CURVE_MAX) {
		EdW::PropRow("", nullptr, EdW::LABEL_SET, indent);
		if (ImGui::SmallButton("+ point")) {
			float last = 0.0f;
			Node_Number(AeronConfigNode_SequenceGet(AeronConfigNode_SequenceGet(list, (size_t)count - 1), 0),
						&last);
			const float ms = count ? last + 100.0f : 0.0f;
			Ed_QueueTreeEdit([items, count, ms, light] {
				char yaml[96];
				snprintf(yaml, sizeof yaml, light ? "[%.6g, [1.0, 0.8, 0.5], 0.0]" : "[%.6g, 0.0]", ms);
				AeronConfigNode* made = XwaEffectDoc_Parse(yaml);
				if (!AeronConfigNode_SequenceInsertAt(items, (size_t)count, made))
					AeronConfigNode_Free(made);
			});
		}
	}
}

/* A fire ramp: [[place, [r, g, b]], ...], places from 0 to 1. */
void Rows_Ramp(const Ctx& c, const AeronConfigNode* list) {
	AeronConfigNode* items = Ed_Mutable(list, c.ro);
	const int count = (int)AeronConfigNode_SequenceCount(list);
	const int indent = c.indent + 1;
	for (int i = 0; i < count; ++i) {
		const AeronConfigNode* stop = AeronConfigNode_SequenceGet(list, (size_t)i);
		ImGui::PushID(i);
		char label[32];
		snprintf(label, sizeof label, "Stop %d", i + 1);
		EdW::PropRow(label, "Position from 0, the darkest fire, to 1, the brightest, and the colour there",
					 EdW::LABEL_SET, indent);
		float place = 0.0f, rgb[3] = { 1.0f, 1.0f, 1.0f };
		Node_Number(AeronConfigNode_SequenceGet(stop, 0), &place);
		Node_Vector(AeronConfigNode_SequenceGet(stop, 1), rgb);
		ImGui::BeginDisabled(c.ro);
		if (EdW::Number("##place", &place, 0.01f, 0.0f, 1.0f, nullptr, 2,
						ImGui::GetContentRegionAvail().x * 0.35f))
			Set_Item(stop, 0, [place] { return XwaEffectDoc_NewNumber(place, 0); });
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		if (EdW::Color("##rgb", rgb)) {
			const float r = rgb[0], g = rgb[1], b = rgb[2];
			Set_Item(stop, 1, [r, g, b] {
				const float v[3] = { r, g, b };
				return XwaEffectDoc_NewVector(v);
			});
		}
		ImGui::EndDisabled();
		if (!c.ro) {
			EdW::PropButtons();
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine();
			if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes the stop"))
				Ed_QueueTreeEdit([items, i] { AeronConfigNode_SequenceRemoveAt(items, (size_t)i); });
		}
		Problems_Under(stop, true, indent);
		ImGui::PopID();
	}
	if (!c.ro && count < XWA_EFFECT_RAMP_MAX) {
		EdW::PropRow("", nullptr, EdW::LABEL_SET, indent);
		if (ImGui::SmallButton("+ stop"))
			Ed_QueueTreeEdit([items, count] {
				AeronConfigNode* made =
					XwaEffectDoc_Parse(count ? "[1.0, [1.0, 1.0, 1.0]]" : "[0.0, [1.0, 0.3, 0.1]]");
				if (!AeronConfigNode_SequenceInsertAt(items, (size_t)count, made))
					AeronConfigNode_Free(made);
			});
	}
}

/* A colour's channels, when one of them is a range. */
void Rows_Channels(const Ctx& c, const AeronConfigNode* list) {
	static const char* const channels[3] = { "Red", "Green", "Blue" };
	for (int i = 0; i < 3; ++i) {
		ImGui::PushID(i);
		EdW::PropRow(channels[i], "One value, or a random range", EdW::LABEL_SET, c.indent + 1);
		float low = 0.0f, high = 0.0f;
		const AeronConfigNode* channel = AeronConfigNode_SequenceGet(list, (size_t)i);
		const bool pair = Node_Pair(channel, &low, &high);
		if (!pair)
			Node_Number(channel, &low);
		ImGui::BeginDisabled(c.ro);
		if (pair ? EdW::Range("##channel", &low, &high, 0.01f, 0.0f, FLT_MAX, nullptr, 2)
				 : EdW::Number("##channel", &low, 0.01f, 0.0f, FLT_MAX, nullptr, 2))
			Set_Item(list, i, [low, high, pair] {
				return pair ? Make_Range(low, high, false) : XwaEffectDoc_NewNumber(low, 0);
			});
		ImGui::EndDisabled();
		ImGui::PopID();
	}
}

/* A look's list of flipbooks or groups, of which each copy shows one. */
void Rows_Choices(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	AeronConfigNode* items = Ed_Mutable(list, c.ro);
	const int count = (int)AeronConfigNode_SequenceCount(list);
	for (int i = 0; i < count; ++i) {
		ImGui::PushID(i);
		char label[24];
		snprintf(label, sizeof label, "Choice %d", i + 1);
		EdW::PropRow(label, "Each copy of the layer shows one of the choices.", EdW::LABEL_SET, c.indent + 1);
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(list, (size_t)i);
		ImGui::BeginDisabled(c.ro);
		if (AeronConfigNode_Type(item) == AERON_CONFIG_INT) {
			int group = (int)AeronConfigNode_Int(item, 1);
			if (ImGui::DragInt("##group", &group, 0.2f, 1, 65535, "group %d", ImGuiSliderFlags_AlwaysClamp))
				Set_Item(list, i, [group] { return XwaEffectDoc_NewNumber(group, 1); });
		} else {
			std::string picked;
			const char* word = Node_Word(item);
			if (Name_Combo("##asset", word ? word : "", Names_Of(key->names), nullptr, &picked))
				Set_Item(list, i, [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
		}
		ImGui::EndDisabled();
		if (!c.ro && count > 1) {
			EdW::PropButtons();
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine();
			if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes the choice"))
				Ed_QueueTreeEdit([items, i] { AeronConfigNode_SequenceRemoveAt(items, (size_t)i); });
		}
		ImGui::PopID();
	}
	if (!c.ro && count < XWA_EFFECT_LOOK_CHOICES) {
		EdW::PropRow("", nullptr, EdW::LABEL_SET, c.indent + 1);
		if (ImGui::SmallButton("+ choice")) {
			const AeronConfigNode* last = AeronConfigNode_SequenceGet(list, (size_t)count - 1);
			Ed_QueueTreeEdit([items, last, count] {
				AeronConfigNode* made = AeronConfigNode_Copy(last);
				if (!AeronConfigNode_SequenceInsertAt(items, (size_t)count, made))
					AeronConfigNode_Free(made);
			});
		}
	}
}

/* The rows under a key whose value is a map, a list of points or choices, or a colour with ranges. */
void Rows_Under(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	if (type == AERON_CONFIG_SEQUENCE) {
		float rgb[3];
		if (key->type == XWA_EFFECT_VALUE_CURVE)
			Rows_Curve(c, key, value);
		else if (key->type == XWA_EFFECT_VALUE_RAMP)
			Rows_Ramp(c, value);
		else if (key->type == XWA_EFFECT_VALUE_COLOR && !Node_Vector(value, rgb))
			Rows_Channels(c, value);
		else if (key->type == XWA_EFFECT_VALUE_ASSET)
			Rows_Choices(c, key, value);
		return;
	}
	if (key->type == XWA_EFFECT_VALUE_ASSET && c.table == XWA_EFFECT_KEYS_LOOK &&
		key->names != XWA_EFFECT_NAMES_SIXWAY && value && !c.ro) {
		/* a look can show one of up to 8 sprites */
		EdW::PropRow("", nullptr, EdW::LABEL_SET, c.indent + 1);
		if (ImGui::SmallButton("+ choice")) {
			const AeronConfigNode* from = value;
			Set(c, key->name, [from] {
				AeronConfigNode* list = XwaEffectDoc_NewList();
				for (size_t i = 0; list && i < 2; ++i) {
					AeronConfigNode* item = AeronConfigNode_Copy(from);
					if (!item || !AeronConfigNode_SequenceInsertAt(list, i, item)) {
						AeronConfigNode_Free(item);
						AeronConfigNode_Free(list);
						return (AeronConfigNode*)nullptr;
					}
				}
				return list;
			});
		}
		ImGui::SetItemTooltip("Gives each copy of the layer one of several sprites");
		return;
	}
	if (type != AERON_CONFIG_MAP)
		return;
	if (key->type == XWA_EFFECT_VALUE_LENGTH ||
		(key->type == XWA_EFFECT_VALUE_SIZE && !AeronConfigNode_MapGet(value, "start"))) {
		const bool metres = AeronConfigNode_MapGet(value, "metres") != nullptr;
		static const char* const skip[] = { "of", "scale", "metres", nullptr };
		static const char* const skip_metres[] = { "of",    "scale",  "metres", "min_m",
												   "max_m", "shared", nullptr };
		const uint32_t where = c.layer_kind == XWA_EFFECT_LAYER_SPRITE && strcmp(key->name, "size") == 0
								   ? XWA_EFFECT_WHERE_SPRITE_SIZE
								   : XWA_EFFECT_WHERE_OTHER_LENGTH;
		Rows_Map(c, value, key, XWA_EFFECT_KEYS_LENGTH, where, metres ? skip_metres : skip);
		return;
	}
	if (key->type == XWA_EFFECT_VALUE_SIZE) {
		Rows_Map(c, value, key, XWA_EFFECT_KEYS_SIZE_START_END, XWA_EFFECT_WHERE_ANY, nullptr);
		return;
	}
	if (key->sub_table == XWA_EFFECT_KEYS_LOOK) {
		const bool sixway = AeronConfigNode_MapGet(value, "sixway") != nullptr;
		Rows_Map(c, value, key, XWA_EFFECT_KEYS_LOOK,
				 sixway ? XWA_EFFECT_WHERE_SIXWAY_LOOK : XWA_EFFECT_WHERE_SPRITE_LOOK, nullptr);
		return;
	}
	if (key->sub_table == XWA_EFFECT_KEYS_NONE)
		return;
	const uint32_t where = key->sub_table == XWA_EFFECT_KEYS_START_END && strcmp(key->name, "size_m") == 0
							   ? XWA_EFFECT_WHERE_SIZE_OVER_LIFE
						   : key->sub_table == XWA_EFFECT_KEYS_START_END ? XWA_EFFECT_WHERE_OTHER_OVER_LIFE
																		 : XWA_EFFECT_WHERE_ANY;
	Rows_Map(c, value, key, (XwaEffectKeyTableId)key->sub_table, where, nullptr);
}

/* ---- an effect's or a variant's light ---- */

/* Where an effect's light comes from: what its `from` says, a light of the `lights` section, or, without
   either, the default. */
enum LightFrom { LIGHT_DEFAULT = 0, LIGHT_SIXWAY, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE, LIGHT_NAMED };

const char* Light_Label(LightFrom from) {
	switch (from) {
		case LIGHT_SIXWAY:
			return "first six-way layer";
		case LIGHT_VOLUME:
			return "first volume layer";
		case LIGHT_CURVE:
			return "its own curve";
		case LIGHT_NONE:
			return "none";
		default:
			return "";
	}
}

/* The light that a list of layers gives by default, as the loader finds it: a six-way layer's, else a
   volume layer's, else none. */
LightFrom Light_OfLayers(const AeronConfigNode* layers) {
	LightFrom from = LIGHT_NONE;
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(layers); ++i) {
		const int kind = Ed_LayerKind(AeronConfigNode_SequenceGet(layers, i));
		if (kind == XWA_EFFECT_LAYER_SIXWAY)
			return LIGHT_SIXWAY;
		if (kind == XWA_EFFECT_LAYER_VOLUME)
			from = LIGHT_VOLUME;
	}
	return from;
}

/* An effect's default light: a six-way layer's in any of its variants, else a volume layer's, else none. */
LightFrom Light_EffectDefault(const AeronConfigNode* effect) {
	const AeronConfigNode* variants = AeronConfigNode_MapGet(effect, "variants");
	if (!variants)
		return Light_OfLayers(AeronConfigNode_MapGet(effect, "layers"));
	LightFrom from = LIGHT_NONE;
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(variants); ++i) {
		const LightFrom layers =
			Light_OfLayers(AeronConfigNode_MapGet(AeronConfigNode_SequenceGet(variants, i), "layers"));
		if (layers == LIGHT_SIXWAY)
			return layers;
		if (layers == LIGHT_VOLUME)
			from = layers;
	}
	return from;
}

/* A `light` value: where it comes from, its light's name, and its map's keys. */
struct LightValue {
	LightFrom from;
	std::string name;
	const AeronConfigNode* map;
};

/* The word of `from` that says where the light comes from. */
const char* Light_Word(LightFrom from) {
	switch (from) {
		case LIGHT_SIXWAY:
			return "sixway";
		case LIGHT_VOLUME:
			return "volume";
		case LIGHT_CURVE:
			return "curve";
		case LIGHT_NONE:
			return "none";
		default:
			return "";
	}
}

/* Reads a `light` as the loader does: none, a light's name, or a map whose `from` is sixway, volume, curve,
   none or a light's name. */
LightValue Light_Read(const AeronConfigNode* value) {
	LightValue light = { LIGHT_DEFAULT, std::string(), nullptr };
	if (AeronConfigNode_Type(value) == AERON_CONFIG_STRING) {
		light.name = AeronConfigNode_String(value, "");
		light.from = light.name == "none" ? LIGHT_NONE : LIGHT_NAMED;
		if (light.from == LIGHT_NONE)
			light.name.clear();
		return light;
	}
	if (AeronConfigNode_Type(value) != AERON_CONFIG_MAP)
		return light;
	light.map = value;
	const AeronConfigNode* from = AeronConfigNode_MapGet(value, "from");
	if (AeronConfigNode_Type(from) != AERON_CONFIG_STRING)
		return light;
	const std::string word = AeronConfigNode_String(from, "");
	for (LightFrom known : { LIGHT_SIXWAY, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE })
		if (word == Light_Word(known)) {
			light.from = known;
			return light;
		}
	light.from = LIGHT_NAMED;
	light.name = word;
	return light;
}

/* Writes the `light` of `holder` in its shortest form: without a strength of 1, as a light's name or none
   rather than a map with only `from`, and, for an effect, no key rather than an empty map. */
void Light_Tidy(AeronConfigNode* holder, bool variant) {
	if (!holder)
		return;
	const size_t at = AeronConfigNode_MapFindIndex(holder, "light");
	if (at == SIZE_MAX)
		return;
	AeronConfigNode* light = AeronConfigNode_MapValueAtMutable(holder, at);
	if (AeronConfigNode_Type(light) != AERON_CONFIG_MAP)
		return;
	float strength = 0.0f;
	if (Node_Number(AeronConfigNode_MapGet(light, "strength"), &strength) && strength == 1.0f)
		AeronConfigNode_MapRemoveAt(light, AeronConfigNode_MapFindIndex(light, "strength"));
	const AeronConfigNode* from = AeronConfigNode_MapGet(light, "from");
	if (!from) {
		/* a variant's light without `from` is its own layers' default, not the effect's light */
		if (!variant && AeronConfigNode_MapCount(light) == 0)
			AeronConfigNode_MapRemoveAt(holder, at);
		return;
	}
	/* a bare word other than none is a light's name */
	const std::string word = AeronConfigNode_String(from, "");
	if (AeronConfigNode_MapCount(light) == 1 && AeronConfigNode_Type(from) == AERON_CONFIG_STRING &&
		word != Light_Word(LIGHT_SIXWAY) && word != Light_Word(LIGHT_VOLUME) &&
		word != Light_Word(LIGHT_CURVE)) {
		AeronConfigNode* short_form = XwaEffectDoc_NewString(word.c_str());
		if (!AeronConfigNode_MapSet(holder, "light", short_form))
			AeronConfigNode_Free(short_form);
	}
}

/* The light from `from` (a light's `name` for LIGHT_NAMED), with the strength and the curve of `now`. */
AeronConfigNode* Light_Node(const LightValue& now, LightFrom from, const std::string& name) {
	if (from == LIGHT_NONE)
		return XwaEffectDoc_NewWord("none");
	AeronConfigNode* map = XwaEffectDoc_NewMap();
	if (!map)
		return nullptr;
	auto put = [map](const char* key, AeronConfigNode* value) {
		if (value && !AeronConfigNode_MapSet(map, key, value))
			AeronConfigNode_Free(value);
	};
	if (from != LIGHT_DEFAULT)
		put("from", XwaEffectDoc_NewString(from == LIGHT_NAMED ? name.c_str() : Light_Word(from)));
	if (const AeronConfigNode* strength = AeronConfigNode_MapGet(now.map, "strength"))
		put("strength", AeronConfigNode_Copy(strength));
	if (from == LIGHT_CURVE) {
		const AeronConfigNode* curve = AeronConfigNode_MapGet(now.map, "curve");
		put("curve",
			curve ? AeronConfigNode_Copy(curve)
				  : XwaEffectDoc_Parse("[[0, [1.0, 0.6, 0.3], 200000.0], [400, [1.0, 0.6, 0.3], 0.0]]"));
		for (const char* key : { "radius_m", "power_w_per_m" })
			if (const AeronConfigNode* value = AeronConfigNode_MapGet(now.map, key))
				put(key, AeronConfigNode_Copy(value));
	}
	return map;
}

/* An effect's or a variant's light: a row that says where it comes from, and the rows of its strength and,
   for its own curve, of the curve. The file keeps the shortest form (Light_Tidy). */
void Row_EffectLight(const Ctx& c, const XwaEffectKeyInfo* key) {
	const bool variant = c.table == XWA_EFFECT_KEYS_VARIANT;
	const AeronConfigNode* value = AeronConfigNode_MapGet(c.map, key->name);
	LightValue now = Light_Read(value);
	/* a variant's map without `from` is its own layers' default */
	if (variant && now.map && now.from == LIGHT_DEFAULT)
		now.from = Light_OfLayers(AeronConfigNode_MapGet(c.map, "layers"));
	const LightFrom fallback = variant ? LIGHT_DEFAULT : Light_EffectDefault(c.map);
	const std::vector<std::string> names = Names_Of(XWA_EFFECT_NAMES_LIGHT);
	std::string preview;
	/* the row's label is greyed out for the default */
	if (now.from == LIGHT_DEFAULT)
		preview = variant ? "the effect's light" : Light_Label(fallback);
	else if (now.from == LIGHT_NAMED)
		preview = now.name +
				  (std::find(names.begin(), names.end(), now.name) == names.end() ? "  (not found)" : "");
	else
		preview = Light_Label(now.from);

	ImGui::PushID(key->name);
	const std::string label = Key_Label(key->name);
	EdW::PropRow(label.c_str(), Key_Help(key).c_str(), value ? EdW::LABEL_SET : EdW::LABEL_DEFAULT, c.indent);
	AeronConfigNode* holder = Ed_Mutable(c.map, c.ro);
	const LightValue before = now;
	auto choose = [holder, variant, before](LightFrom from, const std::string& name) {
		Ed_QueueTreeEdit([holder, variant, before, from, name] {
			if (variant && from == LIGHT_DEFAULT) {
				AeronConfigNode_MapRemoveAt(holder, AeronConfigNode_MapFindIndex(holder, "light"));
				return;
			}
			AeronConfigNode* light = Light_Node(before, from, name);
			if (light && !AeronConfigNode_MapSet(holder, "light", light))
				AeronConfigNode_Free(light);
			Light_Tidy(holder, variant);
		});
	};
	ImGui::BeginDisabled(c.ro);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::BeginCombo("##from", preview.c_str(), ImGuiComboFlags_HeightLarge)) {
		const std::string first =
			variant ? "the effect's light  (default)" : std::string(Light_Label(fallback)) + "  (default)";
		/* an effect's `from` that names its default light gives the same light */
		const bool is_default = now.from == LIGHT_DEFAULT || (!variant && now.from == fallback);
		if (ImGui::Selectable(first.c_str(), is_default) && now.from != LIGHT_DEFAULT)
			choose(LIGHT_DEFAULT, std::string());
		for (LightFrom from : { LIGHT_SIXWAY, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE }) {
			if (!variant && from == fallback)
				continue;
			if (ImGui::Selectable(Light_Label(from), now.from == from) && now.from != from)
				choose(from, std::string());
		}
		if (!names.empty())
			ImGui::SeparatorText("Named lights");
		for (const std::string& name : names)
			if (ImGui::Selectable(name.c_str(), now.from == LIGHT_NAMED && now.name == name) &&
				!(now.from == LIGHT_NAMED && now.name == name))
				choose(LIGHT_NAMED, name);
		ImGui::EndCombo();
	}
	ImGui::EndDisabled();
	if (!c.ro && value) {
		EdW::PropButtons();
		ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		ImGui::SameLine();
		if (EdW::IconButton("##reset", EdW::ICON_RESET,
							variant ? "Resets to the effect's light by removing the key from the file"
									: "Resets to the default by removing the key from the file"))
			Remove(c, key->name);
	}
	Problems_Under(value, AeronConfigNode_Type(value) != AERON_CONFIG_MAP, c.indent);

	/* its strength, and its curve, when there is a light of its own */
	const LightFrom shown = now.from == LIGHT_DEFAULT ? fallback : now.from;
	if (shown != LIGHT_NONE && !(variant && now.from == LIGHT_DEFAULT)) {
		Ctx light = c;
		light.map = now.map;
		light.kind_map = nullptr;
		light.base = nullptr;
		light.parent = c.map;
		light.parent_key = key->name;
		light.table = XWA_EFFECT_KEYS_EFFECT_LIGHT;
		light.where = XWA_EFFECT_WHERE_ANY;
		light.indent = c.indent + 1;
		light.new_map = [before] {
			return before.from == LIGHT_NAMED ? Light_Node(before, LIGHT_NAMED, before.name)
											  : XwaEffectDoc_NewMap();
		};
		light.tidy = [holder, variant] { Light_Tidy(holder, variant); };
		Row_Key(light, XwaEffectKeys_Find(XWA_EFFECT_KEYS_EFFECT_LIGHT, "strength"));
		if (now.from == LIGHT_CURVE)
			for (const char* name : { "curve", "radius_m", "power_w_per_m" })
				Row_Key(light, XwaEffectKeys_Find(XWA_EFFECT_KEYS_EFFECT_LIGHT, name));
	}
	ImGui::PopID();
}

/* A row for `key` of the map of `c`, and the rows under it. */
void Row_Key(const Ctx& c, const XwaEffectKeyInfo* key) {
	if (!key)
		return;
	if (key->type == XWA_EFFECT_VALUE_LIGHT && key->sub_table == XWA_EFFECT_KEYS_EFFECT_LIGHT) {
		Row_EffectLight(c, key);
		return;
	}
	const AeronConfigNode* value = AeronConfigNode_MapGet(c.map, key->name);
	if (!value && c.kind_map)
		value = AeronConfigNode_MapGet(c.kind_map, key->name);
	const bool set = value != nullptr;
	EdW::LabelStyle style = set ? (c.base ? EdW::LABEL_OVERRIDE : EdW::LABEL_SET) : EdW::LABEL_DEFAULT;
	ImGui::PushID(key->name);
	const std::string label = Key_Label(key->name);
	EdW::PropRow(label.c_str(), Key_Help(key).c_str(), style, c.indent);
	s_dice = Dice();
	ImGui::BeginDisabled(c.ro);
	Value_Key(c, key, value);
	ImGui::EndDisabled();
	if (!c.ro && (s_dice.shown || set)) {
		EdW::PropButtons();
		if (s_dice.shown) {
			if (EdW::IconButton("##dice", EdW::ICON_DICE, s_dice.tooltip, s_dice.on))
				s_dice.click();
		} else {
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		}
		/* a layer's kind can't be removed */
		static const char* const kinds[] = { "sixway",    "volume",    "sprite", "flash",
											 "shockwave", "particles", "ribbon" };
		bool kind_key = false;
		for (const char* kind : kinds)
			kind_key |= c.table == XWA_EFFECT_KEYS_LAYER && !c.base && strcmp(kind, key->name) == 0;
		if (set && !kind_key) {
			ImGui::SameLine();
			if (EdW::IconButton("##reset", EdW::ICON_RESET,
								c.base ? "Removes the override, so the emitter's value is used"
								: key->default_yaml
									? "Resets to the default by removing the key from the file"
									: "Removes the key from the file"))
				Remove(c, key->name);
		}
	}
	s_dice = Dice();
	/* the problems of a map show under the rows of its keys */
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	Problems_Under(value,
				   type != AERON_CONFIG_MAP && key->type != XWA_EFFECT_VALUE_CURVE &&
					   key->type != XWA_EFFECT_VALUE_RAMP,
				   c.indent);
	if (value) {
		Ctx under = c;
		under.base = nullptr;
		Rows_Under(under, key, value);
	}
	ImGui::PopID();
}

/* ---- the inspector ---- */

/* The sections of the keys of `c`'s table that the map takes, with "+ Add" for the others. */
void Inspector_Sections(const Ctx& c, const char* const* skip, const char* add_label = "+ Add") {
	int count = 0;
	const XwaEffectKeyInfo* keys = XwaEffectKeys_Table(c.table, &count);
	std::vector<const XwaEffectKeyInfo*> others;
	for (XwaEffectKeySection section : SECTION_ORDER) {
		std::vector<const XwaEffectKeyInfo*> rows;
		for (int i = 0; i < count; ++i) {
			const XwaEffectKeyInfo* key = &keys[i];
			bool skipped = false;
			for (int s = 0; skip && skip[s]; ++s)
				skipped |= strcmp(skip[s], key->name) == 0;
			if (key->section != section || !XwaEffectKeys_Takes(key, c.where) ||
				key->type == XWA_EFFECT_VALUE_LIST || skipped)
				continue;
			/* a flash's, shockwave's or ribbon's own key only says its kind */
			if (c.table == XWA_EFFECT_KEYS_LAYER && key->type == XWA_EFFECT_VALUE_MAP &&
				key->sub_table == XWA_EFFECT_KEYS_NONE)
				continue;
			const bool set =
				AeronConfigNode_MapGet(c.map, key->name) || AeronConfigNode_MapGet(c.kind_map, key->name);
			if (set || key->main)
				rows.push_back(key);
			else
				others.push_back(key);
		}
		if (rows.empty())
			continue;
		ImGui::PushID(section);
		if (ImGui::CollapsingHeader(Section_Label(section), ImGuiTreeNodeFlags_DefaultOpen) &&
			EdW::BeginProps("rows")) {
			for (const XwaEffectKeyInfo* key : rows)
				Row_Key(c, key);
			EdW::EndProps();
		}
		ImGui::PopID();
	}
	if (others.empty() || c.ro)
		return;
	ImGui::Spacing();
	if (ImGui::Button(add_label))
		ImGui::OpenPopup("add_key");
	ImGui::SetItemTooltip("Adds a key that isn't set");
	if (ImGui::BeginPopup("add_key")) {
		std::sort(others.begin(), others.end(), [](const XwaEffectKeyInfo* a, const XwaEffectKeyInfo* b) {
			int sa = 0, sb = 0;
			for (int i = 0; i < (int)(sizeof SECTION_ORDER / sizeof SECTION_ORDER[0]); ++i) {
				if (SECTION_ORDER[i] == a->section)
					sa = i;
				if (SECTION_ORDER[i] == b->section)
					sb = i;
			}
			return sa < sb;
		});
		int section = -1;
		for (const XwaEffectKeyInfo* key : others) {
			if (key->section != section) {
				section = key->section;
				ImGui::SeparatorText(Section_Label(section));
			}
			const std::string label = Key_Label(key->name);
			if (ImGui::MenuItem(label.c_str())) {
				const XwaEffectKeyInfo* k = key;
				Set(c, key->name, [k] { return Key_NewValue(k); });
			}
			EdW::HelpTooltip(Key_Help(key).c_str());
		}
		ImGui::EndPopup();
	}
}

/* For an effect with variants, the keys of the variant shown in the timeline and the preview, such as its
   weight and its light, under the effect's. */
void Inspector_ShownVariant(const Ctx& effect, const AeronConfigNode* node) {
	const AeronConfigNode* variants = AeronConfigNode_MapGet(node, "variants");
	const int count = (int)AeronConfigNode_SequenceCount(variants);
	if (count <= 0)
		return;
	const int index = g_ed.variant < count ? g_ed.variant : 0;
	const AeronConfigNode* variant = AeronConfigNode_SequenceGet(variants, (size_t)index);
	if (AeronConfigNode_Type(variant) != AERON_CONFIG_MAP)
		return;
	char title[32], add[48];
	snprintf(title, sizeof title, "Variant %d", index + 1);
	snprintf(add, sizeof add, "+ Add to variant %d", index + 1);
	ImGui::Spacing();
	ImGui::SeparatorText(title);
	Ctx c = effect;
	c.map = variant;
	c.parent = nullptr;
	c.parent_key = nullptr;
	c.table = XWA_EFFECT_KEYS_VARIANT;
	c.where = XWA_EFFECT_WHERE_EFFECT_VARIANT;
	ImGui::PushID("shown_variant");
	Inspector_Sections(c, nullptr, add);
	ImGui::PopID();
}

/* The title and the place of the selection, its lock, and its problems. */
void Inspector_Header(const AeronConfigNode* node, EdSelKind kind) {
	XwaEffectDocSection section = XWA_EFFECT_DOC_EFFECTS;
	const char* name = "";
	EdPath_EntryOf(&g_ed.selection, &section, &name);
	char title[160];
	const int layer_kind = kind == ED_SEL_LAYER ? Ed_LayerKind(node) : -1;
	const EdSeg& last = g_ed.selection.seg[g_ed.selection.count - 1];
	switch (kind) {
		case ED_SEL_EFFECT:
			snprintf(title, sizeof title, "Effect \xC2\xB7 %s", name);
			break;
		case ED_SEL_VARIANT:
			snprintf(title, sizeof title, "Variant %d", last.index + 1);
			break;
		case ED_SEL_LAYER:
			if (last.index >= 0)
				snprintf(title, sizeof title, "Layer %d \xC2\xB7 %s", last.index + 1,
						 Ed_KindLabel(layer_kind));
			else
				snprintf(title, sizeof title, "Fallback \xC2\xB7 %s", Ed_KindLabel(layer_kind));
			break;
		case ED_SEL_DYING_ENTRY:
			snprintf(title, sizeof title, "While dying %d", last.index + 1);
			break;
		case ED_SEL_EMITTER:
			snprintf(title, sizeof title, "Emitter \xC2\xB7 %s", name);
			break;
		case ED_SEL_LIGHT:
			snprintf(title, sizeof title, "Light \xC2\xB7 %s", name);
			break;
		default:
			title[0] = '\0';
			break;
	}
	if (g_ed.has_back && kind == ED_SEL_EMITTER) {
		if (EdW::IconButton("##back", EdW::ICON_BACK, "Back to the layer")) {
			const EdPath back = g_ed.back;
			Ed_Queue([back] {
				g_ed.has_back = false;
				Ed_Select(back);
			});
		}
		ImGui::SameLine();
	}
	if (layer_kind >= 0) {
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		ImGui::GetWindowDrawList()->AddRectFilled(
			ImVec2(pos.x, pos.y + 3.0f), ImVec2(pos.x + 4.0f, pos.y + ImGui::GetFrameHeight() - 3.0f),
			Ed_KindColor(layer_kind), 1.0f);
		ImGui::Dummy(ImVec2(6.0f, ImGui::GetFrameHeight()));
		ImGui::SameLine();
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(title);
	/* where it is, as links to what it's in */
	if (g_ed.selection.count > 2) {
		EdPath path = g_ed.selection;
		path.count = 2;
		ImGui::TextDisabled("in");
		ImGui::SameLine();
		if (ImGui::TextLink(name))
			Ed_Select(path);
		for (int i = 2; i + 1 < g_ed.selection.count; ++i) {
			path.seg[path.count++] = g_ed.selection.seg[i];
			const EdSelKind link_kind = EdPath_Kind(&path);
			const bool variant = link_kind == ED_SEL_VARIANT || EdPath_IsEffectVariant(&path);
			if (!variant && link_kind != ED_SEL_LAYER)
				continue;
			char link[48];
			snprintf(link, sizeof link, "%s %d##%d", variant ? "variant" : "layer",
					 path.seg[path.count - 1].index + 1, i);
			ImGui::SameLine();
			ImGui::TextDisabled("\xE2\x80\xBA");
			ImGui::SameLine();
			if (ImGui::TextLink(link))
				Ed_Select(path);
		}
	}
	if (kind == ED_SEL_EMITTER) {
		const int uses = Ed_EmitterUses(name);
		if (uses == 1)
			ImGui::TextDisabled("Used once.");
		else
			ImGui::TextDisabled("Used %d times.", uses);
		EdW::HelpTooltip("Counts the particles layers and trails that use it, in both files. A change "
						 "affects all of them.");
	}
	if (g_ed.selection.stock) {
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const float h = ImGui::GetFrameHeight();
		EdW::DrawIcon(ImGui::GetWindowDrawList(), ImVec2(pos.x + h * 0.5f, pos.y + h * 0.5f), h * 0.6f,
					  EdW::ICON_LOCK, EdW::COLOR_STOCK);
		ImGui::Dummy(ImVec2(h, h));
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("Stock: read-only.");
		ImGui::SameLine();
		if (ImGui::Button("Edit in mod")) {
			const std::string entry = name;
			const EdPath selection = g_ed.selection;
			Ed_Queue([section, entry, selection] {
				if (XwaEffectDoc_EditInMod(section, entry.c_str())) {
					EdPath in_mod = selection;
					in_mod.stock = false;
					g_ed.has_back = false;
					Ed_Select(in_mod);
				}
			});
		}
		EdW::HelpTooltip("Copies it into the mod's file under the same name, so you can change it. The mod's "
						 "copy replaces "
						 "the stock one.");
	}
	/* the problems of the selection */
	int problems = 0;
	for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
		const AeronConfigNode* at = nullptr;
		XwaEffectDoc_Problem(i, &at);
		problems += at && XwaEffectDoc_NodeIsIn(at, node);
	}
	if (problems > 0) {
		ImGui::PushStyleColor(ImGuiCol_Text, EdW::COLOR_WARNING);
		const bool open = ImGui::TreeNodeEx("##problems", ImGuiTreeNodeFlags_DefaultOpen, "%d %s", problems,
											problems == 1 ? "problem" : "problems");
		ImGui::PopStyleColor();
		if (open) {
			for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
				const AeronConfigNode* at = nullptr;
				const char* message = XwaEffectDoc_Problem(i, &at);
				if (!at || !XwaEffectDoc_NodeIsIn(at, node))
					continue;
				ImGui::PushID(i);
				ImGui::PushTextWrapPos(0.0f);
				if (ImGui::Selectable(message)) {
					EdPath path;
					if (EdPath_Find(at, &path))
						Ed_Select(path);
				}
				ImGui::PopTextWrapPos();
				ImGui::PopID();
			}
			ImGui::TreePop();
		}
	}
	ImGui::Separator();
}

/* The emitter that a particles layer names, and the layer's own `emitter` keys over it. */
void Inspector_EmitterOverrides(const Ctx& layer, const AeronConfigNode* node) {
	if (!ImGui::CollapsingHeader("Emitter overrides", ImGuiTreeNodeFlags_DefaultOpen))
		return;
	const char* name = AeronConfigNode_String(AeronConfigNode_MapGet(node, "particles"), nullptr);
	const AeronConfigNode* emitter =
		name ? AeronConfigNode_MapGet(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_EMITTERS, 0), name) : nullptr;
	if (!emitter && name)
		emitter = AeronConfigNode_MapGet(XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EMITTERS), name);
	const AeronConfigNode* overrides = AeronConfigNode_MapGet(node, "emitter");
	ImGui::TextDisabled("Emitter keys that this layer changes for itself only.");
	static AeronConfigNode* empty = XwaEffectDoc_NewMap();
	Ctx ctx = layer;
	ctx.map = overrides;
	ctx.kind_map = nullptr;
	ctx.parent = node;
	ctx.parent_key = "emitter";
	ctx.table = XWA_EFFECT_KEYS_EMITTER;
	ctx.where = XWA_EFFECT_WHERE_ANY;
	ctx.base = emitter ? emitter : empty;
	ctx.indent = 0;
	int count = 0;
	const XwaEffectKeyInfo* keys = XwaEffectKeys_Table(XWA_EFFECT_KEYS_EMITTER, &count);
	if (AeronConfigNode_MapCount(overrides) && EdW::BeginProps("overrides")) {
		for (int i = 0; i < count; ++i)
			if (AeronConfigNode_MapGet(overrides, keys[i].name))
				Row_Key(ctx, &keys[i]);
		EdW::EndProps();
	}
	if (layer.ro)
		return;
	if (ImGui::Button("+ Override"))
		ImGui::OpenPopup("add_override");
	ImGui::SetItemTooltip("Changes a key of the emitter for this layer only");
	if (ImGui::BeginPopup("add_override")) {
		int section = -1;
		for (int i = 0; i < count; ++i) {
			const XwaEffectKeyInfo* key = &keys[i];
			if (AeronConfigNode_MapGet(overrides, key->name))
				continue;
			if (key->section != section) {
				section = key->section;
				ImGui::SeparatorText(Section_Label(section));
			}
			const std::string label = Key_Label(key->name);
			if (ImGui::MenuItem(label.c_str())) {
				const XwaEffectKeyInfo* k = key;
				const AeronConfigNode* from = AeronConfigNode_MapGet(emitter, key->name);
				Set(ctx, key->name,
					[k, from] { return from ? AeronConfigNode_Copy(from) : Key_NewValue(k); });
			}
			EdW::HelpTooltip(Key_Help(key).c_str());
		}
		ImGui::EndPopup();
	}
}

/* A volume's fallback: the layer drawn where the volume isn't. */
void Inspector_Fallback(const Ctx& layer, const AeronConfigNode* node) {
	if (!ImGui::CollapsingHeader("Fallback", ImGuiTreeNodeFlags_DefaultOpen))
		return;
	const AeronConfigNode* fallback = AeronConfigNode_MapGet(node, "fallback");
	if (fallback) {
		ImGui::AlignTextToFramePadding();
		ImGui::Text("A %s layer.", Ed_KindLabel(Ed_LayerKind(fallback)));
		ImGui::SameLine();
		if (ImGui::SmallButton("Select it")) {
			EdPath path = g_ed.selection;
			EdPath_PushKey(&path, "fallback");
			Ed_Select(path);
		}
		return;
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextDisabled("By default, the volume's own flat flipbook.");
	if (layer.ro)
		return;
	ImGui::SameLine();
	if (ImGui::SmallButton("Make a sprite layer"))
		Set(layer, "fallback", [] {
			char yaml[160];
			if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT))
				snprintf(yaml, sizeof yaml,
						 "{sprite: %s, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0));
			else
				snprintf(yaml, sizeof yaml,
						 "{sprite: %d, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1);
			return XwaEffectDoc_Parse(yaml);
		});
}

} /* namespace */

void EdInspector_Draw(void) {
	const EdSelKind kind = EdPath_Kind(&g_ed.selection);
	const AeronConfigNode* node = kind != ED_SEL_NONE ? EdPath_Resolve(&g_ed.selection) : nullptr;
	if (!node) {
		ImGui::TextDisabled("Select an effect, a layer, an emitter or a light.");
		return;
	}
	Inspector_Header(node, kind);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
						   "It isn't a map of keys, so it can't be edited here.");
		return;
	}
	Ctx c = {};
	c.ro = g_ed.selection.stock;
	c.map = node;
	c.where = XWA_EFFECT_WHERE_ANY;
	c.layer_kind = -1;
	static const char* const layer_skip[] = { "fallback", "emitter", nullptr };
	const char* const* skip = nullptr;
	switch (kind) {
		case ED_SEL_EFFECT:
			c.table = XWA_EFFECT_KEYS_EFFECT;
			break;
		case ED_SEL_VARIANT:
			/* a variant of a layer of variants: an effect's own variants show with their effect */
			c.table = XWA_EFFECT_KEYS_VARIANT;
			c.where = XWA_EFFECT_WHERE_LAYER_VARIANT;
			break;
		case ED_SEL_LAYER: {
			const int layer_kind = Ed_LayerKind(node);
			c.layer_kind = layer_kind;
			if (layer_kind == XWA_EFFECT_LAYER_VARIANTS) {
				c.table = XWA_EFFECT_KEYS_LAYER_VARIANTS;
				break;
			}
			if (layer_kind < 0) {
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(
					ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
					"The layer has no kind. It needs one of sixway, volume, sprite, flash, shockwave, "
					"particles or ribbon.");
				ImGui::PopTextWrapPos();
				return;
			}
			c.table = XWA_EFFECT_KEYS_LAYER;
			c.where = 1u << layer_kind;
			if (layer_kind == XWA_EFFECT_LAYER_FLASH || layer_kind == XWA_EFFECT_LAYER_SHOCKWAVE ||
				layer_kind == XWA_EFFECT_LAYER_RIBBON) {
				const AeronConfigNode* own = AeronConfigNode_MapGet(node, Ed_KindLabel(layer_kind));
				if (AeronConfigNode_Type(own) == AERON_CONFIG_MAP)
					c.kind_map = own;
			}
			/* a volume's fallback and a particles layer's overrides have their own sections */
			skip = layer_skip;
			break;
		}
		case ED_SEL_DYING_ENTRY:
			c.table = XWA_EFFECT_KEYS_DYING_ENTRY;
			break;
		case ED_SEL_EMITTER:
			c.table = XWA_EFFECT_KEYS_EMITTER;
			break;
		case ED_SEL_LIGHT:
			c.table = XWA_EFFECT_KEYS_LIGHT;
			break;
		default:
			return;
	}
	Inspector_Sections(c, skip);
	if (kind == ED_SEL_LAYER && c.layer_kind == XWA_EFFECT_LAYER_PARTICLES)
		Inspector_EmitterOverrides(c, node);
	if (kind == ED_SEL_LAYER && c.layer_kind == XWA_EFFECT_LAYER_VOLUME)
		Inspector_Fallback(c, node);
	if (kind == ED_SEL_EFFECT)
		Inspector_ShownVariant(c, node);
}
