#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_INSPECTOR_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_INSPECTOR_H

/*
 * Shared by the inspector's files. The inspector reads the settings of a map through the settings module
 * (effect_settings.h), and writes them through a target, which says where the map is in the mod's tree.
 *
 * - effect_editor_write.cpp: targets and queued edits;
 * - effect_editor_values.cpp: the value widgets, one for each kind of value;
 * - effect_editor_lists.cpp: the rows of a list's items, such as a curve's points;
 * - effect_editor_rows.cpp: a row and the rows under it;
 * - effect_editor_light.cpp: an effect's or a variant's light;
 * - effect_editor_inspector.cpp: the page.
 *
 * C++ only.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"
#include "xwa_remaster/debug/widgets.h"
#include "xwa_runtime/models/effect_settings.h"

#include <functional>
#include <string>
#include <vector>

/* ---- writing (effect_editor_write.cpp) ---- */

#define ED_TARGET_KEYS 6
#define ED_KEY_MAX 32

/* A key on the way from the selected node down to a map of settings. */
struct EdKey {
	char name[ED_KEY_MAX];
	/* an empty map means the same as no map, so the map goes away when a change leaves it empty */
	bool drop_when_empty;
	/* makes the map from the key's value when that value isn't a map, such as a named light into
	   {from: NAME}; NULL makes an empty map */
	AeronConfigNode* (*to_map)(const AeronConfigNode* old);
};

/* Where a map of settings is in the mod's tree, so that a queued edit can find the map, and make it when it's
   missing. It's plain data: copying one is cheap, and a debugger shows it whole. */
struct EdTarget {
	bool read_only; /* a stock entry, which nothing changes */
	EdPath node;    /* the selected node: an effect, a variant, a layer, an emitter... */
	/* the keys from the node down to the map; none for the node's own map */
	int count;
	EdKey keys[ED_TARGET_KEYS];
	/* for a flash, a shockwave or a ribbon: the key of the kind's own map, whose settings are the layer's
	   too. A setting that is in that map changes there. Empty elsewhere. */
	char kind_key[ED_KEY_MAX];
	/* for a particles layer's changes to its emitter: the index in `keys` of the first key under the layer's
	   `emitter` map, and the emitter; -1 elsewhere. While the layer doesn't have that key, a change starts
	   from a copy of the emitter's value, because the game reads the layer's value instead of the
	   emitter's. */
	int inherit_from;
	EdPath emitter;
	/* runs after each change, on the selected node, such as writing an effect's light in its shortest form */
	void (*tidy)(AeronConfigNode* node);
};

/* A change of a list in place. */
struct EdChange {
	enum Kind { SET, INSERT, REMOVE };
	Kind kind;
	int index; /* the item that changes, or where the new item goes */
	/* for SET in a list of lists, such as a curve's points: the part of the item that changes; -1 for the
	   whole item */
	int part;
};

/* The target of the selected node's own map. */
EdTarget Ed_Target(const EdPath& node);
/* The target of the map that setting `key` of `t`'s map holds. `in_kind_map` says that the setting is in the
   kind's own map. `drop_when_empty` and `to_map` are as in EdKey. */
EdTarget Ed_Child(const EdTarget& t, const char* key, bool in_kind_map, bool drop_when_empty,
				  AeronConfigNode* (*to_map)(const AeronConfigNode* old));

/* Each operation queues one edit. The edit makes the maps that are missing on the way, makes its change,
   removes the maps that it left empty if an empty map means the same as none, and runs the target's tidy.
   Nothing changes in a read-only target. */

/* Sets setting `key` of the map to what `make` returns, and removes the settings `removed`, which its value
   replaces (XwaEffectSettings_Replaced). A setting of a map in the map is written "size.per_pixel". */
void Ed_Set(const EdTarget& t, const char* key, std::function<AeronConfigNode*()> make,
			const std::vector<std::string>& removed = {});
/* Removes settings of the map, so the game does what it does without them. */
void Ed_Remove(const EdTarget& t, const std::vector<std::string>& keys);
/* Changes the list of setting `key` in place, with the item that `make` returns for SET and INSERT. */
void Ed_Change(const EdTarget& t, const char* key, const EdChange& change,
			   std::function<AeronConfigNode*()> make = nullptr);
/* Removes the settings `removed`, then sets each setting of the map that `make` returns, in one change. A
   length whose keys are directly in the map, as in an offset, changes this way. */
void Ed_SetKeys(const EdTarget& t, const std::vector<std::string>& removed,
				std::function<AeronConfigNode*()> make);

/* ---- a map of settings in the inspector (effect_editor_rows.cpp) ---- */

/* A map of settings as the inspector shows it: where the settings module reads its values, where its changes
   are written, and how far its rows are indented. */
struct EdMap {
	XwaEffectPlace place;
	EdTarget target;
	int indent;
};

/* Whether the settings of `m` are a particles layer's changes to its emitter. */
inline bool EdMap_LayerChanges(const EdMap& m) { return m.target.inherit_from >= 0; }
/* The target of the map that setting `key` of `m` holds, made with `to_map` from a value that isn't a map. */
EdTarget EdMap_ChildTarget(const EdMap& m, const XwaEffectKeyInfo* key,
						   AeronConfigNode* (*to_map)(const AeronConfigNode* old) = nullptr);
/* Gets the map that setting `key` of `m` holds, one indent further, where `value` is the value that shows for
   the setting. Returns false when the setting holds no map whose settings show as rows
   (XwaEffectSettings_Child). */
bool EdMap_Child(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* value, EdMap* out);
/* Sets setting `key` of `m` to what `make` returns, and removes the settings that its value replaces, as a
   light's curve replaces its power, colour and fade, or an offset by x, y, z an offset along an axis. */
void EdMap_Set(const EdMap& m, const char* key, std::function<AeronConfigNode*()> make);

/* ---- rows (effect_editor_rows.cpp) ---- */

/* Draws a row that the settings module gives (XwaEffectSettings_Rows), and the rows under it. */
void EdRow_Draw(const EdMap& m, const XwaEffectRow& row);

/* The frame of a row. EdRow_Begin draws its label, coloured by the state of its setting, and greys out the
   value's widgets in a read-only map. The value's widgets follow. EdRow_End draws the buttons: the dice for a
   value that can be a random range, and the reset button when `reset_tooltip` isn't NULL. A read-only map
   has no buttons. */
enum EdRowClick { ED_ROW_NONE = 0, ED_ROW_DICE, ED_ROW_RESET };
struct EdDice;
void EdRow_Begin(const EdMap& m, const char* label, const char* help, EdW::LabelStyle style);
EdRowClick EdRow_End(const EdMap& m, const EdDice& dice, const char* reset_tooltip);
/* Shows the problems about `node` under the row, and with `inside`, about what's in it too. */
void EdRow_Problems(const AeronConfigNode* node, bool inside, int indent);

/* ---- values (effect_editor_values.cpp) ---- */

/* The dice button that a value asks its row for: shown for a value that can be one number or a random range,
   and pressed while it's a range. */
struct EdDice {
	bool shown;
	bool on;
	const char* tooltip;
};

/* Draws the value of a setting: its form menu, when it has two forms or more and `form_menu` is on, then the
   widget of the form in use. A setting that the map doesn't have shows what the game does without it. A
   group's row has a form menu of its own, and draws its key's value with `form_menu` off. */
EdDice EdValue_Draw(const EdMap& m, const XwaEffectSetting& setting, bool form_menu);
/* Draws the length whose keys are directly in the map, as in an offset (XwaEffectSettings_GetLength). */
EdDice EdValue_OwnLength(const EdMap& m, const XwaEffectSetting& length);
/* Turns the value of a setting into a random range, or a range back into one value, for the dice button. A
   setting without a key is the length whose keys are directly in the map. */
void EdValue_ToggleRange(const EdMap& m, const XwaEffectSetting& setting);
/* Returns the value that a setting gets when the author gives it one: its default, else the value that the
   key table starts it with, else a value from its type and the mod's assets. */
AeronConfigNode* EdValue_New(const XwaEffectKeyInfo* key);
/* Returns the names that a name or an asset can take: the entries of a section, from both files, or the
   assets found on disk. */
std::vector<std::string> EdValue_Names(int kind);
/* A list to pick from: `words` first, then `names`. `current` is the word or the name, or NULL when the
   setting has neither, and with `unset`, what the game does without the setting then shows in its place.
   Returns true with the picked word or name. */
bool EdValue_NameCombo(const char* id, const XwaEffectKeyInfo* key, const char* current,
					   const std::vector<std::string>& names, const XwaEffectWord* words,
					   const XwaEffectSetting* unset, std::string* out);

/* Read a number, a pair of numbers, a vector [x, y, z] or a word: a string, or true or false. They return
   false, or NULL, for a node of another type. */
bool EdNode_Number(const AeronConfigNode* node, float* out);
bool EdNode_Pair(const AeronConfigNode* node, float* low, float* high);
bool EdNode_Vector(const AeronConfigNode* node, float out[3]);
const char* EdNode_Word(const AeronConfigNode* node);
/* Returns one number, or a random range [low, high] in order. */
AeronConfigNode* EdNode_NewRange(float low, float high, bool integer);

/* ---- lists (effect_editor_lists.cpp) ---- */

/* Draws the rows under a setting whose value is a list: a curve's points, a ramp's stops, a colour's channels
   or a look's choices; or the button that turns one choice into a list. Returns false for other values. */
bool EdList_Rows(const EdMap& m, const XwaEffectSetting& setting);

/* ---- the page (effect_editor_inspector.cpp) ---- */

/* The problems of the last rebuild about `node` and what's in it, as a list that selects a problem's node. */
void EdInspector_Problems(const AeronConfigNode* node);

/* ---- a rule's page (effect_editor_rule.cpp) ---- */

/* The page of the rule `name` of the `rules` map: the mod's rule, which the author changes, and under it the
   stock rule, which the game uses when the mod's rule gives no effect. */
void EdRule_Draw(const char* name);

/* ---- an effect's or a variant's light (effect_editor_light.cpp) ---- */

/* The row of an effect's or a variant's light, and the rows of its strength and its curve. */
void EdLight_Row(const EdMap& m, const XwaEffectKeyInfo* key);

#endif
