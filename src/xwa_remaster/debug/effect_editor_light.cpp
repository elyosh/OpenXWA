/*
 * An effect's or a variant's light in the inspector (effect_editor_inspector.h). It's special on purpose: its
 * row has one list, which mixes where the light comes from with the named lights: the default, first six-way
 * flipbook layer, first volume layer, its own curve, none, and the lights of the `lights` section. The
 * default is marked: for an effect, the light that the game picks from its layers; for a variant, the
 * effect's light. Under the row come the light's strength, unless there is no light, and its curve's settings
 * when it has a curve of its own.
 *
 * After each change, the light is written in its shortest form (Light_Tidy), through the target's tidy. A
 * named light becomes a map with `from` when its strength changes (Light_ToMap).
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include <algorithm>
#include <cfloat>
#include <string>
#include <vector>

namespace {

/* Where an effect's light comes from: what its `from` says, a light of the `lights` section, or, without
   either, the default. */
enum LightFrom { LIGHT_DEFAULT = 0, LIGHT_FLIPBOOK, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE, LIGHT_NAMED };

const char* Light_Label(LightFrom from) {
	switch (from) {
		case LIGHT_FLIPBOOK:
			return "first six-way flipbook layer";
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

/* Returns the light that a list of layers gives by default, as the loader finds it: a six-way flipbook
   layer's, else a volume layer's, else none. */
LightFrom Light_OfLayers(const AeronConfigNode* layers) {
	LightFrom from = LIGHT_NONE;
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(layers); ++i) {
		const int kind = Ed_LayerKind(AeronConfigNode_SequenceGet(layers, i));
		if (kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK)
			return LIGHT_FLIPBOOK;
		if (kind == XWA_EFFECT_LAYER_VOLUME)
			from = LIGHT_VOLUME;
	}
	return from;
}

/* Returns an effect's default light: a six-way flipbook layer's in any of its variants, else a volume
   layer's, else none. */
LightFrom Light_EffectDefault(const AeronConfigNode* effect) {
	const AeronConfigNode* variants = AeronConfigNode_MapGet(effect, "variants");
	if (!variants)
		return Light_OfLayers(AeronConfigNode_MapGet(effect, "layers"));
	LightFrom from = LIGHT_NONE;
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(variants); ++i) {
		const LightFrom layers =
			Light_OfLayers(AeronConfigNode_MapGet(AeronConfigNode_SequenceGet(variants, i), "layers"));
		if (layers == LIGHT_FLIPBOOK)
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
		case LIGHT_FLIPBOOK:
			return "flipbook";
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

/* Reads a `light` as the loader does: none, a light's name, or a map whose `from` is flipbook, volume, curve,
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
	for (LightFrom known : { LIGHT_FLIPBOOK, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE })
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
	if (EdNode_Number(AeronConfigNode_MapGet(light, "strength"), &strength) && strength == 1.0f)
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
		word != Light_Word(LIGHT_FLIPBOOK) && word != Light_Word(LIGHT_VOLUME) &&
		word != Light_Word(LIGHT_CURVE)) {
		AeronConfigNode* short_form = XwaEffectDoc_NewString(word.c_str());
		if (!AeronConfigNode_MapSet(holder, "light", short_form))
			AeronConfigNode_Free(short_form);
	}
}

/* The tidy functions of an effect's light and of a variant's light. */
void Light_TidyEffect(AeronConfigNode* effect) { Light_Tidy(effect, false); }
void Light_TidyVariant(AeronConfigNode* variant) { Light_Tidy(variant, true); }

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

/* Makes the map of a light whose value isn't a map, for its strength: a light's name becomes {from: NAME}. */
AeronConfigNode* Light_ToMap(const AeronConfigNode* old) {
	const LightValue light = Light_Read(old);
	return light.from == LIGHT_NAMED ? Light_Node(light, LIGHT_NAMED, light.name) : XwaEffectDoc_NewMap();
}

/* Writes the light picked in the list: where it comes from, `from`, with a light's `name` for LIGHT_NAMED,
   and the strength and the curve that `now` has. A variant's default is no light of its own. */
void Light_Choose(const EdTarget& target, const char* key, bool variant, const LightValue& now,
				  LightFrom from, const std::string& name) {
	if (variant && from == LIGHT_DEFAULT)
		Ed_Remove(target, { key });
	else
		Ed_Set(target, key, [now, from, name] { return Light_Node(now, from, name); });
}

} /* namespace */

/* An effect's or a variant's light: a row that says where it comes from, and the rows of its strength and,
   for its own curve, of the curve. The file keeps the shortest form (Light_Tidy). */
void EdLight_Row(const EdMap& m, const XwaEffectKeyInfo* key) {
	const bool variant = m.place.table == XWA_EFFECT_KEYS_VARIANT;
	const AeronConfigNode* value = AeronConfigNode_MapGet(m.place.map, key->name);
	LightValue now = Light_Read(value);
	/* a variant's map without `from` is its own layers' default */
	if (variant && now.map && now.from == LIGHT_DEFAULT)
		now.from = Light_OfLayers(AeronConfigNode_MapGet(m.place.map, "layers"));
	const LightFrom fallback = variant ? LIGHT_DEFAULT : Light_EffectDefault(m.place.map);
	const std::vector<std::string> names = EdValue_Names(XWA_EFFECT_NAMES_LIGHT);
	std::string preview;
	/* what the list shows: the light in use, or the default, greyed out */
	if (now.from == LIGHT_DEFAULT)
		preview = variant ? "the effect's light" : Light_Label(fallback);
	else if (now.from == LIGHT_NAMED)
		preview = now.name +
				  (std::find(names.begin(), names.end(), now.name) == names.end() ? "  (not found)" : "");
	else
		preview = Light_Label(now.from);

	/* the light's changes go through a target that writes it in its shortest form after each one */
	EdMap with_tidy = m;
	with_tidy.target.tidy = variant ? Light_TidyVariant : Light_TidyEffect;
	const EdTarget& target = with_tidy.target;

	ImGui::PushID(key->name);
	EdRow_Begin(m, key->label, key->help, value ? EdW::LABEL_SET : EdW::LABEL_DEFAULT);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (EdW::BeginCombo("##from", preview.c_str(),
						ImGui::GetColorU32(value ? ImGuiCol_Text : ImGuiCol_TextDisabled))) {
		const std::string first =
			variant ? "the effect's light  (default)" : std::string(Light_Label(fallback)) + "  (default)";
		/* an effect's `from` that names its default light gives the same light */
		const bool is_default = now.from == LIGHT_DEFAULT || (!variant && now.from == fallback);
		if (ImGui::Selectable(first.c_str(), is_default) && now.from != LIGHT_DEFAULT)
			Light_Choose(target, key->name, variant, now, LIGHT_DEFAULT, std::string());
		for (LightFrom from : { LIGHT_FLIPBOOK, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE }) {
			if (!variant && from == fallback)
				continue;
			if (ImGui::Selectable(Light_Label(from), now.from == from) && now.from != from)
				Light_Choose(target, key->name, variant, now, from, std::string());
		}
		if (!names.empty())
			ImGui::SeparatorText("Named lights");
		for (const std::string& name : names)
			if (ImGui::Selectable(name.c_str(), now.from == LIGHT_NAMED && now.name == name) &&
				!(now.from == LIGHT_NAMED && now.name == name))
				Light_Choose(target, key->name, variant, now, LIGHT_NAMED, name);
		ImGui::EndCombo();
	}
	/* reset goes back to the default: for a variant, the effect's light */
	const std::string tooltip = variant ? std::string("Use the effect's light")
										: std::string("Reset to the default: ") + Light_Label(fallback);
	if (EdRow_End(m, EdDice {}, value ? tooltip.c_str() : nullptr) == ED_ROW_RESET)
		Ed_Remove(m.target, { key->name });
	EdRow_Problems(value, AeronConfigNode_Type(value) != AERON_CONFIG_MAP, m.indent);

	/* its strength, and its curve, when there is a light of its own */
	const LightFrom shown = now.from == LIGHT_DEFAULT ? fallback : now.from;
	if (shown != LIGHT_NONE && !(variant && now.from == LIGHT_DEFAULT)) {
		EdMap light = with_tidy;
		light.place.table = XWA_EFFECT_KEYS_EFFECT_LIGHT;
		light.place.where = XWA_EFFECT_WHERE_ANY;
		light.place.map = AeronConfigNode_Type(value) == AERON_CONFIG_MAP ? value : nullptr;
		light.place.kind_map = nullptr;
		light.place.inherited = nullptr;
		light.place.parent = key;
		light.target = EdMap_ChildTarget(with_tidy, key, Light_ToMap);
		light.indent = m.indent + 1;
		auto draw = [&light](const char* name) {
			const XwaEffectRow row = { XWA_EFFECT_ROW_SETTING, 0,
									   XwaEffectKeys_Find(XWA_EFFECT_KEYS_EFFECT_LIGHT, name), nullptr };
			EdRow_Draw(light, row);
		};
		draw("strength");
		if (now.from == LIGHT_CURVE)
			for (const char* name : { "curve", "radius_m", "power_w_per_m" })
				draw(name);
	}
	ImGui::PopID();
}
