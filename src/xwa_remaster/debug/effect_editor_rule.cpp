/*
 * A rule's page in the effect editor's inspector. The rules say which effect each explosion gets, by its
 * cause. For a cause, the game tries the mod's rule first, and when it gives an explosion no effect, the
 * stock rule. So the page shows the mod's rule, which the author changes, then the stock rule, read-only,
 * with a line that says when it applies. A mod's rule only needs the entries it changes, so the page never
 * copies a whole stock rule unless asked.
 *
 * A rule, and its `shielded` part, has the rows of the key table's rule keys, in the order the game tries
 * them: On shields, By weapon, By object type, By genus, Otherwise, and Draw dropped. A "By" row
 * lists its entries: a genus, an object type or a weapon, and its effect. The stock file names object types
 * and weapons with their stock names; the page shows them, and copies them, with the names that the mod uses.
 * Each change writes the mod's rule in its shortest form.
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "xwa_runtime/models/names.h"

#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

/* ---- the rule keys ---- */

const XwaEffectKeyInfo* Rule_Keys(int* count) { return XwaEffectKeys_Table(XWA_EFFECT_KEYS_RULE, count); }

/* Whether a rule key holds entries by name: By genus, By object type or By weapon. */
bool Key_IsEntries(const XwaEffectKeyInfo* key) {
	return key->type == XWA_EFFECT_VALUE_MAP && key->names != XWA_EFFECT_NAMES_NONE;
}

/* Returns the rule key whose value type is `type`. With `sub_rule`, it's the key that holds a part of its
   own, `shielded`. */
const XwaEffectKeyInfo* Key_Of(int type, bool sub_rule) {
	int count = 0;
	const XwaEffectKeyInfo* keys = Rule_Keys(&count);
	for (int i = 0; i < count; ++i)
		if (keys[i].type == type && (keys[i].sub_table == XWA_EFFECT_KEYS_RULE) == sub_rule)
			return &keys[i];
	return nullptr;
}

const XwaEffectKeyInfo* Key_Otherwise(void) { return Key_Of(XWA_EFFECT_VALUE_NAME, false); }
const XwaEffectKeyInfo* Key_Shielded(void) { return Key_Of(XWA_EFFECT_VALUE_MAP, true); }

/* ---- reading a rule ---- */

/* Returns the value of `key` in a part of a rule, which is the rule itself or its `shielded` part. A part
   that is an effect's name has only its Otherwise. */
const AeronConfigNode* Part_Get(const AeronConfigNode* part, const XwaEffectKeyInfo* key) {
	if (AeronConfigNode_Type(part) == AERON_CONFIG_STRING)
		return key->type == XWA_EFFECT_VALUE_NAME ? part : nullptr;
	return AeronConfigNode_MapGet(part, key->name);
}

/* Returns whether the page can show a part: it can when the part is missing, an effect's name, or a map. */
bool Part_Readable(const AeronConfigNode* part) {
	const AeronConfigNodeType type = AeronConfigNode_Type(part);
	return !part || type == AERON_CONFIG_STRING || type == AERON_CONFIG_MAP;
}

/* Returns the effect that a part's Otherwise names, or NULL. */
const char* Part_Otherwise(const AeronConfigNode* part) {
	const AeronConfigNode* value = Part_Get(part, Key_Otherwise());
	return AeronConfigNode_Type(value) == AERON_CONFIG_STRING ? AeronConfigNode_String(value, nullptr)
															  : nullptr;
}

/* ---- names ---- */

/* Returns the table of the names that a "By" row's entries use. */
const XwaNameTable* Names_Table(int kind) {
	switch (kind) {
		case XWA_EFFECT_NAMES_GENUS:
			return &g_xwaGenusNames;
		case XWA_EFFECT_NAMES_OBJECT_TYPE:
			return &g_xwaObjectTypeNames;
		case XWA_EFFECT_NAMES_WEAPON:
			return &g_xwaWeaponTypeNames;
		default:
			return nullptr;
	}
}

/* Returns the value that an entry's name stands for, or -1. The stock file uses the stock names. */
int Names_Value(int kind, const char* name, bool stock) {
	const XwaNameTable* table = Names_Table(kind);
	if (!table || !name)
		return -1;
	return stock ? XwaNames_FindStock(table, name) : XwaNames_Find(table, name);
}

/* Returns the name that the mod uses for an entry's name. It differs from the stock name when the mod
   renamed the object type or the weapon. */
std::string Names_ForMod(int kind, const char* name, bool stock) {
	if (!stock)
		return name;
	const int value = Names_Value(kind, name, true);
	const char* renamed = value >= 0 ? XwaNames_Name(Names_Table(kind), value) : nullptr;
	return renamed ? renamed : name;
}

/* Returns whether the mod's map of entries has one for `value`. */
bool Entries_Has(const AeronConfigNode* map, int kind, int value) {
	for (size_t i = 0; value >= 0 && i < AeronConfigNode_MapCount(map); ++i)
		if (Names_Value(kind, AeronConfigNode_MapKeyAt(map, i), false) == value)
			return true;
	return false;
}

/* Returns whether the mod's part `mod` always matches before the stock entry for `value` of a "By" row of
   `kind`, so that the stock entry is never used. The mod's Otherwise matches every explosion, and its entry
   for a genus matches every object type of that genus. */
bool Mod_MatchesFirst(const AeronConfigNode* mod, int kind, int value) {
	if (!mod)
		return false;
	if (Part_Otherwise(mod))
		return true;
	int count = 0;
	const XwaEffectKeyInfo* keys = Rule_Keys(&count);
	for (int i = 0; i < count; ++i) {
		const XwaEffectKeyInfo* key = &keys[i];
		if (!Key_IsEntries(key))
			continue;
		const AeronConfigNode* map = Part_Get(mod, key);
		if (key->names == kind && Entries_Has(map, kind, value))
			return true;
		if (kind == XWA_EFFECT_NAMES_OBJECT_TYPE && key->names == XWA_EFFECT_NAMES_GENUS && value > 0 &&
			value < OBJ_Count && Entries_Has(map, XWA_EFFECT_NAMES_GENUS, g_objectTypes[value].genusId))
			return true;
	}
	return false;
}

/* Counts the entries of the stock part that the mod's part doesn't have: its Otherwise and its "By" entries.
 */
int Missing_Entries(const AeronConfigNode* stock, const AeronConfigNode* mod, uint32_t where) {
	int missing = 0, count = 0;
	const XwaEffectKeyInfo* keys = Rule_Keys(&count);
	for (int i = 0; i < count; ++i) {
		const XwaEffectKeyInfo* key = &keys[i];
		if (!(key->where & where))
			continue;
		if (key->type == XWA_EFFECT_VALUE_NAME)
			missing += Part_Otherwise(stock) && !Part_Get(mod, key);
		else if (Key_IsEntries(key)) {
			const AeronConfigNode* map = Part_Get(stock, key);
			for (size_t e = 0;
				 AeronConfigNode_Type(map) == AERON_CONFIG_MAP && e < AeronConfigNode_MapCount(map); ++e)
				missing += !Entries_Has(Part_Get(mod, key), key->names,
										Names_Value(key->names, AeronConfigNode_MapKeyAt(map, e), true));
		}
	}
	return missing;
}

/* ---- writing the mod's rule ---- */

/* Returns the map at `key` of `map`, and makes it when it's missing. A part that is an effect's name becomes
   {default: NAME}. */
AeronConfigNode* Map_At(AeronConfigNode* map, const char* key) {
	if (AeronConfigNode_Type(map) != AERON_CONFIG_MAP)
		return nullptr;
	const size_t at = AeronConfigNode_MapFindIndex(map, key);
	const AeronConfigNode* value = at != SIZE_MAX ? AeronConfigNode_MapValueAt(map, at) : nullptr;
	if (AeronConfigNode_Type(value) == AERON_CONFIG_MAP)
		return AeronConfigNode_MapValueAtMutable(map, at);
	AeronConfigNode* made = XwaEffectDoc_NewMap();
	if (made && AeronConfigNode_Type(value) == AERON_CONFIG_STRING) {
		AeronConfigNode* name = XwaEffectDoc_NewString(AeronConfigNode_String(value, ""));
		if (!name || !AeronConfigNode_MapSet(made, Key_Otherwise()->name, name))
			AeronConfigNode_Free(name);
	}
	if (!made || !AeronConfigNode_MapSet(map, key, made)) {
		AeronConfigNode_Free(made);
		return nullptr;
	}
	return AeronConfigNode_MapValueAtMutable(map, AeronConfigNode_MapFindIndex(map, key));
}

/* Returns a part of the mod's rule `rule` as a map: the rule itself, or its `shielded` part. It makes them
   when they're missing. */
AeronConfigNode* Mod_Part(const std::string& rule, bool shielded) {
	AeronConfigNode* map = Map_At(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_RULES, 1), rule.c_str());
	return shielded ? Map_At(map, Key_Shielded()->name) : map;
}

/* Writes the part at `name` of `owner` in its shortest form. "By" rows without entries go, and so does a
   yes-or-no setting with its default value. A part with only its Otherwise becomes that effect's name. An
   empty part goes: a rule without entries gives no effect, so the game uses the stock rule, as it does
   without the rule. */
void Part_Tidy(AeronConfigNode* owner, const char* name) {
	const size_t at = AeronConfigNode_MapFindIndex(owner, name);
	AeronConfigNode* part = at != SIZE_MAX ? AeronConfigNode_MapValueAtMutable(owner, at) : nullptr;
	if (AeronConfigNode_Type(part) != AERON_CONFIG_MAP)
		return;
	int count = 0;
	const XwaEffectKeyInfo* keys = Rule_Keys(&count);
	for (int i = 0; i < count; ++i) {
		const XwaEffectKeyInfo* key = &keys[i];
		const size_t found = AeronConfigNode_MapFindIndex(part, key->name);
		const AeronConfigNode* value = found != SIZE_MAX ? AeronConfigNode_MapValueAt(part, found) : nullptr;
		if (!value)
			continue;
		if (key->sub_table == XWA_EFFECT_KEYS_RULE)
			Part_Tidy(part, key->name);
		else if (Key_IsEntries(key) && AeronConfigNode_Type(value) == AERON_CONFIG_MAP &&
				 AeronConfigNode_MapCount(value) == 0)
			AeronConfigNode_MapRemoveAt(part, found);
		else if (key->type == XWA_EFFECT_VALUE_BOOL && key->default_yaml &&
				 AeronConfigNode_Type(value) == AERON_CONFIG_BOOL &&
				 (AeronConfigNode_Bool(value, 0) != 0) == (strcmp(key->default_yaml, "true") == 0))
			AeronConfigNode_MapRemoveAt(part, found);
	}
	const char* otherwise = Part_Otherwise(part);
	if (AeronConfigNode_MapCount(part) == 0) {
		AeronConfigNode_MapRemoveAt(owner, at);
	} else if (AeronConfigNode_MapCount(part) == 1 && otherwise) {
		AeronConfigNode* effect = XwaEffectDoc_NewString(otherwise);
		if (!effect || !AeronConfigNode_MapSet(owner, name, effect))
			AeronConfigNode_Free(effect);
	}
}

/* Queues an edit of the mod's rule `rule`, which then gets its shortest form. */
void Edit_Rule(const std::string& rule, std::function<void(void)> edit) {
	Ed_QueueTreeEdit([rule, edit] {
		edit();
		Part_Tidy(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_RULES, 0), rule.c_str());
	});
}

/* Sets `key` of a part of the mod's rule to what `make` returns. */
void Edit_Set(const std::string& rule, bool shielded, const char* key,
			  std::function<AeronConfigNode*(void)> make) {
	const std::string name = key;
	Edit_Rule(rule, [rule, shielded, name, make] {
		AeronConfigNode* part = Mod_Part(rule, shielded);
		AeronConfigNode* value = part ? make() : nullptr;
		if (value && !AeronConfigNode_MapSet(part, name.c_str(), value))
			AeronConfigNode_Free(value);
	});
}

/* Removes `key` from a part of the mod's rule. */
void Edit_Remove(const std::string& rule, bool shielded, const char* key) {
	const std::string name = key;
	Edit_Rule(rule, [rule, shielded, name] {
		AeronConfigNode* part = Mod_Part(rule, shielded);
		const size_t at = AeronConfigNode_MapFindIndex(part, name.c_str());
		if (at != SIZE_MAX)
			AeronConfigNode_MapRemoveAt(part, at);
	});
}

/* Sets the effect of entry `entry` in the "By" row `key` of a part of the mod's rule. An empty `effect`
   removes the entry. */
void Edit_Entry(const std::string& rule, bool shielded, const char* key, const std::string& entry,
				const std::string& effect) {
	const std::string by = key;
	Edit_Rule(rule, [rule, shielded, by, entry, effect] {
		AeronConfigNode* map = Map_At(Mod_Part(rule, shielded), by.c_str());
		if (!map)
			return;
		if (effect.empty()) {
			const size_t at = AeronConfigNode_MapFindIndex(map, entry.c_str());
			if (at != SIZE_MAX)
				AeronConfigNode_MapRemoveAt(map, at);
			return;
		}
		AeronConfigNode* value = XwaEffectDoc_NewString(effect.c_str());
		if (!value || !AeronConfigNode_MapSet(map, entry.c_str(), value))
			AeronConfigNode_Free(value);
	});
}

/* Copies the entries of the stock part `from` that the mod's part `to` doesn't have: its Otherwise and its
   "By" entries. The names become the ones that the mod uses. */
void Copy_Part(const AeronConfigNode* from, AeronConfigNode* to, uint32_t where) {
	int count = 0;
	const XwaEffectKeyInfo* keys = Rule_Keys(&count);
	for (int i = 0; to && i < count; ++i) {
		const XwaEffectKeyInfo* key = &keys[i];
		if (!(key->where & where))
			continue;
		if (key->type == XWA_EFFECT_VALUE_NAME) {
			const char* effect = Part_Otherwise(from);
			AeronConfigNode* value =
				effect && !AeronConfigNode_MapGet(to, key->name) ? XwaEffectDoc_NewString(effect) : nullptr;
			if (value && !AeronConfigNode_MapSet(to, key->name, value))
				AeronConfigNode_Free(value);
			continue;
		}
		const AeronConfigNode* entries = Part_Get(from, key);
		if (!Key_IsEntries(key) || AeronConfigNode_Type(entries) != AERON_CONFIG_MAP ||
			AeronConfigNode_MapCount(entries) == 0)
			continue;
		AeronConfigNode* map = Map_At(to, key->name);
		for (size_t e = 0; map && e < AeronConfigNode_MapCount(entries); ++e) {
			const char* name = AeronConfigNode_MapKeyAt(entries, e);
			if (Entries_Has(map, key->names, Names_Value(key->names, name, true)))
				continue;
			AeronConfigNode* value = AeronConfigNode_Copy(AeronConfigNode_MapValueAt(entries, e));
			if (!value || !AeronConfigNode_MapSet(map, Names_ForMod(key->names, name, true).c_str(), value))
				AeronConfigNode_Free(value);
		}
	}
}

/* Copies into the mod's rule the stock rule's entries that it doesn't have. It also copies the stock's
   yes-or-no settings that the mod's rule doesn't set, such as Draw dropped. The explosions that now get
   their effect from the mod's rule keep what the stock rule gave them. */
void Edit_CopyStock(const std::string& rule, uint32_t where) {
	Edit_Rule(rule, [rule, where] {
		const AeronConfigNode* stock =
			AeronConfigNode_MapGet(XwaEffectDoc_StockSection(XWA_EFFECT_DOC_RULES), rule.c_str());
		AeronConfigNode* mod = Mod_Part(rule, false);
		if (!stock || !mod)
			return;
		Copy_Part(stock, mod, where);
		const XwaEffectKeyInfo* shielded = Key_Shielded();
		const AeronConfigNode* stock_shielded = Part_Get(stock, shielded);
		if (stock_shielded && (shielded->where & where))
			Copy_Part(stock_shielded, Mod_Part(rule, true), XWA_EFFECT_WHERE_SHIELDED_RULE);
		int count = 0;
		const XwaEffectKeyInfo* keys = Rule_Keys(&count);
		for (int i = 0; i < count; ++i) {
			const AeronConfigNode* value =
				keys[i].type == XWA_EFFECT_VALUE_BOOL ? Part_Get(stock, &keys[i]) : nullptr;
			AeronConfigNode* copy =
				value && !AeronConfigNode_MapGet(mod, keys[i].name) ? AeronConfigNode_Copy(value) : nullptr;
			if (copy && !AeronConfigNode_MapSet(mod, keys[i].name, copy))
				AeronConfigNode_Free(copy);
		}
	});
}

/* ---- drawing ---- */

/* One of the page's two blocks: the mod's rule, or the stock rule, which is read-only. */
struct Block {
	std::string rule;
	const XwaEffectRuleInfo* info;
	bool stock;
	/* Both rules. The stock block dims the entries that the mod's rule matches first, and a new entry
	   starts with the effect that Otherwise gives now. */
	const AeronConfigNode* mod_rule;
	const AeronConfigNode* stock_rule;
};

/* Returns the map that the row frame needs: only the indent, and whether the block is read-only. */
EdMap Row_Map(const Block& b, int indent) {
	EdMap m = {};
	m.place.table = XWA_EFFECT_KEYS_RULE;
	m.place.layer_kind = -1;
	m.target.read_only = b.stock;
	m.target.inherit_from = -1;
	m.indent = indent;
	return m;
}

/* Returns whether the mod's rule always matches before an entry of the stock rule, so that the entry is
   never used. The entry is the one for `value` of a "By" row of `kind`, or Otherwise when `kind` is NONE. */
bool Stock_Hidden(const Block& b, bool shielded, int kind, int value) {
	if (!b.stock)
		return false;
	if (Part_Otherwise(b.mod_rule))
		return true;
	const AeronConfigNode* mod_shielded = Part_Get(b.mod_rule, Key_Shielded());
	if (kind == XWA_EFFECT_NAMES_NONE)
		return shielded && Part_Otherwise(mod_shielded);
	return Mod_MatchesFirst(b.mod_rule, kind, value) ||
		   (shielded && Mod_MatchesFirst(mod_shielded, kind, value));
}

/* Draws the effect of an entry or of Otherwise: a list with none and the effects of both files, and a button
   that opens the effect. `unset` shows when there's no effect. Returns true with the picked one. */
bool Effect_Value(const Block& b, const char* current, const XwaEffectSetting* unset, std::string* picked) {
	const XwaEffectKeyInfo* key = Key_Otherwise();
	const bool can_open = current && strcmp(current, "none") != 0 && XwaEffects_Find(current) >= 0;
	if (can_open)
		ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
	const bool changed = EdValue_NameCombo("##effect", key, current, EdValue_Names(XWA_EFFECT_NAMES_EFFECT),
										   key->words, unset, picked);
	if (!can_open)
		return changed;
	/* the button opens the effect, from the stock rule too */
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::EndDisabled();
	if (EdW::IconButton("##open", EdW::ICON_OPEN, "Opens the effect")) {
		const EdPath back = g_ed.selection;
		const std::string name = current;
		Ed_Queue([back, name] {
			Ed_OpenEntry(XWA_EFFECT_DOC_EFFECTS, name.c_str());
			g_ed.back = back;
			g_ed.has_back = true;
		});
	}
	ImGui::BeginDisabled(b.stock);
	return changed;
}

/* Draws the list that a "By" row's add button opens: the names that the row doesn't have yet, with a search.
   Returns true with the picked name. */
bool Add_Popup(int kind, const AeronConfigNode* map, std::string* out) {
	static char search[64];
	if (!ImGui::BeginPopup("add"))
		return false;
	if (ImGui::IsWindowAppearing()) {
		search[0] = '\0';
		ImGui::SetKeyboardFocusHere();
	}
	const float s = XwaDebug_Scale();
	ImGui::SetNextItemWidth(260.0f * s);
	ImGui::InputTextWithHint("##search", "Search", search, sizeof search);
	for (char* c = search; *c; ++c)
		*c = (char)tolower((unsigned char)*c);
	bool picked = false;
	const XwaNameTable* table = Names_Table(kind);
	if (table && ImGui::BeginChild("names", ImVec2(260.0f * s, 320.0f * s))) {
		for (int value = table->first; value < table->first + table->count; ++value) {
			const char* name = XwaNames_Name(table, value);
			/* object type 0 is none */
			if (!name || (kind == XWA_EFFECT_NAMES_OBJECT_TYPE && value == 0) ||
				(search[0] && !strstr(name, search)) || Entries_Has(map, kind, value))
				continue;
			if (ImGui::Selectable(name)) {
				*out = name;
				picked = true;
				ImGui::CloseCurrentPopup();
			}
		}
	}
	if (table)
		ImGui::EndChild();
	ImGui::EndPopup();
	return picked;
}

void Part_Rows(const Block& b, const AeronConfigNode* part, bool shielded, int indent);

/* Returns the style of a row's label: as a changed setting when the part has the key, else greyed out. The
   stock rule's rows are all greyed out when the mod's rule always gives an effect. */
EdW::LabelStyle Label_Style(const Block& b, bool set) {
	return set && !(b.stock && Part_Otherwise(b.mod_rule)) ? EdW::LABEL_SET : EdW::LABEL_DEFAULT;
}

/* Draws the On shields row, then the rows of the entries that a hit on shields tries first, one indent
   further. */
void Row_Shielded(const Block& b, const XwaEffectKeyInfo* key, const AeronConfigNode* value, int indent) {
	const EdMap m = Row_Map(b, indent);
	EdRow_Begin(m, key->label, key->help, Label_Style(b, value != nullptr));
	if (!Part_Readable(value)) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
						   "can't be shown as it's written");
	}
	if (EdRow_End(m, {}, value && !b.stock ? "Removes the entries for hits on shields" : nullptr) ==
		ED_ROW_RESET)
		Edit_Remove(b.rule, false, key->name);
	EdRow_Problems(value, !Part_Readable(value), indent);
	if (Part_Readable(value)) {
		ImGui::PushID("shielded");
		Part_Rows(b, value, true, indent + 1);
		ImGui::PopID();
	}
}

/* Draws one entry of a "By" row: its name and its effect. */
void Row_Entry(const Block& b, bool shielded, const XwaEffectKeyInfo* key, const char* name,
			   const AeronConfigNode* effect, int indent) {
	const EdMap m = Row_Map(b, indent);
	const bool hidden = Stock_Hidden(b, shielded, key->names, Names_Value(key->names, name, b.stock));
	const std::string shown = Names_ForMod(key->names, name, b.stock);
	ImGui::PushID(name);
	EdRow_Begin(m, shown.c_str(), hidden ? "Not used: the mod's rule matches it first." : nullptr,
				Label_Style(b, !hidden));
	const char* current = AeronConfigNode_Type(effect) == AERON_CONFIG_STRING
							  ? AeronConfigNode_String(effect, nullptr)
							  : nullptr;
	std::string picked;
	if (Effect_Value(b, current, nullptr, &picked))
		Edit_Entry(b.rule, shielded, key->name, name, picked);
	EdRow_End(m, {}, nullptr);
	if (!b.stock) {
		EdW::PropButtons();
		ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		ImGui::SameLine();
		if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes it"))
			Edit_Entry(b.rule, shielded, key->name, name, "");
	}
	EdRow_Problems(effect, true, indent);
	ImGui::PopID();
}

/* Draws the button that adds an entry to a "By" row, and the list of the names that the row doesn't have
   yet. The new entry starts with the effect that Otherwise gives now. */
void Add_Button(const Block& b, const AeronConfigNode* part, bool shielded, const XwaEffectKeyInfo* key,
				const AeronConfigNode* value) {
	const char* label = key->names == XWA_EFFECT_NAMES_GENUS         ? "+ genus"
						: key->names == XWA_EFFECT_NAMES_OBJECT_TYPE ? "+ object type"
																	 : "+ weapon";
	if (ImGui::SmallButton(label))
		ImGui::OpenPopup("add");
	std::string name;
	if (!Add_Popup(key->names, value, &name))
		return;
	const char* effect = shielded ? Part_Otherwise(part) : nullptr;
	if (!effect)
		effect = Part_Otherwise(b.mod_rule);
	if (!effect)
		effect = Part_Otherwise(b.stock_rule);
	Edit_Entry(b.rule, shielded, key->name, name, effect ? effect : "none");
}

/* Draws a "By" row, its entries one per row, and the button that adds an entry. While the row has no
   entries, the button is in the row itself. */
void Row_Entries(const Block& b, const AeronConfigNode* part, bool shielded, const XwaEffectKeyInfo* key,
				 const AeronConfigNode* value, int indent) {
	const EdMap m = Row_Map(b, indent);
	const bool readable = !value || AeronConfigNode_Type(value) == AERON_CONFIG_MAP;
	const size_t count = readable ? AeronConfigNode_MapCount(value) : 0;
	EdRow_Begin(m, key->label, key->help, Label_Style(b, count > 0 || !readable));
	ImGui::AlignTextToFramePadding();
	if (!readable)
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
						   "can't be shown as it's written");
	else if (count == 0 && b.stock)
		ImGui::TextDisabled("none");
	else if (count == 0)
		Add_Button(b, part, shielded, key, value);
	if (EdRow_End(m, {}, !readable && !b.stock ? "Removes it" : nullptr) == ED_ROW_RESET)
		Edit_Remove(b.rule, shielded, key->name);
	EdRow_Problems(value, !readable, indent);
	for (size_t i = 0; i < count; ++i)
		Row_Entry(b, shielded, key, AeronConfigNode_MapKeyAt(value, i), AeronConfigNode_MapValueAt(value, i),
				  indent + 1);
	if (b.stock || count == 0)
		return;
	EdW::PropRow("", nullptr, EdW::LABEL_SET, indent + 1);
	Add_Button(b, part, shielded, key, value);
}

/* Draws Otherwise: the effect when no entry above matches. */
void Row_Otherwise(const Block& b, bool shielded, const XwaEffectKeyInfo* key, const AeronConfigNode* value,
				   int indent) {
	const EdMap m = Row_Map(b, indent);
	const bool hidden = value && Stock_Hidden(b, shielded, XWA_EFFECT_NAMES_NONE, -1);
	/* what happens without it: a hit on shields goes on to the rule's other entries, and the mod's rule to
	   the stock rule */
	XwaEffectSetting unset = {};
	unset.key = key;
	unset.unset = XWA_EFFECT_SETTING_AUTO;
	const char* reset = nullptr;
	if (shielded) {
		snprintf(unset.text, sizeof unset.text, "from the other entries");
		reset = "Removes it, so the other entries decide";
	} else if (!b.stock && b.stock_rule) {
		snprintf(unset.text, sizeof unset.text, "from the stock rule");
		reset = "Removes it, so the stock rule decides";
	} else {
		unset.unset = XWA_EFFECT_SETTING_OFF;
		snprintf(unset.text, sizeof unset.text, "nothing drawn");
		reset = "Removes it, so nothing is drawn";
	}
	EdRow_Begin(m, key->label, hidden ? "Not used: the mod's rule matches it first." : key->help,
				Label_Style(b, value && !hidden));
	const char* current =
		AeronConfigNode_Type(value) == AERON_CONFIG_STRING ? AeronConfigNode_String(value, nullptr) : nullptr;
	std::string picked;
	if (Effect_Value(b, current, &unset, &picked)) {
		const std::string effect = picked;
		Edit_Set(b.rule, shielded, key->name, [effect] { return XwaEffectDoc_NewString(effect.c_str()); });
	}
	if (EdRow_End(m, {}, value && !b.stock ? reset : nullptr) == ED_ROW_RESET)
		Edit_Remove(b.rule, shielded, key->name);
	EdRow_Problems(value, true, indent);
}

/* Draws a yes-or-no setting, such as Draw dropped. Picking its default removes it. */
void Row_Flag(const Block& b, bool shielded, const XwaEffectKeyInfo* key, const AeronConfigNode* value,
			  int indent) {
	const EdMap m = Row_Map(b, indent);
	const bool has = AeronConfigNode_Type(value) == AERON_CONFIG_BOOL;
	const bool by_default = key->default_yaml && strcmp(key->default_yaml, "true") == 0;
	const bool on = has ? AeronConfigNode_Bool(value, 0) != 0 : by_default;
	EdRow_Begin(m, key->label, key->help, Label_Style(b, has));
	if (EdW::BeginCombo("##flag", on ? "yes" : "no",
						ImGui::GetColorU32(has ? ImGuiCol_Text : ImGuiCol_TextDisabled))) {
		for (int i = 0; i < 2; ++i) {
			const bool pick = i == 0;
			if (ImGui::Selectable(pick ? "yes" : "no", has && on == pick) && !(has && on == pick)) {
				if (pick == by_default)
					Edit_Remove(b.rule, shielded, key->name);
				else
					Edit_Set(b.rule, shielded, key->name, [pick] { return XwaEffectDoc_NewBool(pick); });
			}
		}
		ImGui::EndCombo();
	}
	if (EdRow_End(m, {},
				  has && !b.stock ? (by_default ? "Reset to the default: yes" : "Reset to the default: no")
								  : nullptr) == ED_ROW_RESET)
		Edit_Remove(b.rule, shielded, key->name);
	EdRow_Problems(value, true, indent);
}

/* Draws the rows of a part of a rule: the rule itself, or its `shielded` part. A row shows when the rule's
   cause can use its key, or when the part has the key. The stock rule leaves out its "By" rows without
   entries, and On shields when it doesn't have it. */
void Part_Rows(const Block& b, const AeronConfigNode* part, bool shielded, int indent) {
	const uint32_t where = shielded ? XWA_EFFECT_WHERE_SHIELDED_RULE : b.info->where;
	int count = 0;
	const XwaEffectKeyInfo* keys = Rule_Keys(&count);
	for (int i = 0; i < count; ++i) {
		const XwaEffectKeyInfo* key = &keys[i];
		const AeronConfigNode* value = Part_Get(part, key);
		if (!(key->where & where) || (key->cause_needs && !(b.info->facts & key->cause_needs) && !value) ||
			(b.stock && key->type == XWA_EFFECT_VALUE_MAP && !value))
			continue;
		ImGui::PushID(key->name);
		if (key->sub_table == XWA_EFFECT_KEYS_RULE)
			Row_Shielded(b, key, value, indent);
		else if (Key_IsEntries(key))
			Row_Entries(b, part, shielded, key, value, indent);
		else if (key->type == XWA_EFFECT_VALUE_NAME)
			Row_Otherwise(b, shielded, key, value, indent);
		else if (key->type == XWA_EFFECT_VALUE_BOOL)
			Row_Flag(b, shielded, key, value, indent);
		ImGui::PopID();
	}
}

/* Draws a block's rows, or a warning when the rule can't be shown as it's written. */
void Block_Rows(const Block& b, const AeronConfigNode* rule) {
	if (!Part_Readable(rule)) {
		ImGui::PushTextWrapPos(0.0f);
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
						   "The editor can't show this as it's written. Fix it in the mod's effects.yaml.");
		ImGui::PopTextWrapPos();
		return;
	}
	if (EdW::BeginProps("rows")) {
		Part_Rows(b, rule, false, 0);
		EdW::EndProps();
	}
}

/* Returns the line under the stock block's heading, which says when the stock rule applies. */
const char* Stock_When(const Block& b) {
	if (!b.stock_rule)
		return "The stock file has no rule for this.";
	if (!b.mod_rule)
		return "The mod has no rule for this, so this one applies.";
	if (Part_Otherwise(b.mod_rule))
		return "Not used: the mod's rule always gives an effect.";
	return "Used when the mod's rule gives no effect.";
}

} /* namespace */

void EdRule_Draw(const char* name) {
	const XwaEffectRuleInfo* info = XwaEffects_FindRule(name);
	if (!info)
		return;
	Block mod = {};
	mod.rule = name;
	mod.info = info;
	mod.mod_rule = AeronConfigNode_MapGet(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_RULES, 0), name);
	mod.stock_rule = AeronConfigNode_MapGet(XwaEffectDoc_StockSection(XWA_EFFECT_DOC_RULES), name);
	Block stock = mod;
	stock.stock = true;

	/* the title, what the rule is for, and the problems of both rules */
	ImGui::AlignTextToFramePadding();
	ImGui::Text("Rule \xC2\xB7 %s", name);
	char about[256];
	snprintf(about, sizeof about,
			 "Its genus and object type entries match %s. A model's settings file can have its own rule for "
			 "this, which comes first and which the editor doesn't show.",
			 info->source);
	EdW::HelpTooltip(about);
	ImGui::PushTextWrapPos(0.0f);
	ImGui::TextDisabled("%s", info->help);
	ImGui::PopTextWrapPos();
	EdInspector_Problems(mod.mod_rule);
	EdInspector_Problems(mod.stock_rule);

	ImGui::PushID("mod");
	ImGui::SeparatorText("Mod");
	if (mod.mod_rule) {
		if (ImGui::SmallButton("Back to stock")) {
			const std::string rule = name;
			Ed_Queue([rule] {
				if (XwaEffectDoc_Delete(XWA_EFFECT_DOC_RULES, rule.c_str()))
					Ed_OpenEntry(XWA_EFFECT_DOC_RULES, rule.c_str());
			});
		}
		ImGui::SetItemTooltip("Removes the mod's rule, so the stock rule gives every effect again.");
	}
	Block_Rows(mod, mod.mod_rule);
	ImGui::PopID();

	ImGui::PushID("stock");
	ImGui::SeparatorText("Stock");
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float h = ImGui::GetFrameHeight();
	EdW::DrawIcon(ImGui::GetWindowDrawList(), ImVec2(pos.x + h * 0.5f, pos.y + h * 0.5f), h * 0.6f,
				  EdW::ICON_LOCK, EdW::COLOR_STOCK);
	ImGui::Dummy(ImVec2(h, h));
	ImGui::SameLine();
	ImGui::AlignTextToFramePadding();
	ImGui::TextDisabled("%s", Stock_When(stock));
	const int missing = !Part_Readable(mod.mod_rule)
							? 0
							: Missing_Entries(mod.stock_rule, mod.mod_rule, info->where) +
								  (info->where & Key_Shielded()->where
									   ? Missing_Entries(Part_Get(mod.stock_rule, Key_Shielded()),
														 Part_Get(mod.mod_rule, Key_Shielded()),
														 XWA_EFFECT_WHERE_SHIELDED_RULE)
									   : 0);
	if (missing > 0) {
		if (ImGui::SmallButton("Copy to the mod"))
			Edit_CopyStock(name, info->where);
		ImGui::SetItemTooltip("Copies into the mod's rule the entries that it doesn't have yet.");
	}
	if (mod.stock_rule)
		Block_Rows(stock, mod.stock_rule);
	ImGui::PopID();
}
