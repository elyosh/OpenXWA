#ifndef XWA_REMASTER_DEBUG_EFFECT_EDITOR_INSPECTOR_H
#define XWA_REMASTER_DEBUG_EFFECT_EDITOR_INSPECTOR_H

/*
 * Shared by the inspector's files. The inspector reads the settings of a map through the settings module
 * (effect_settings.h), and writes them through a target, which says where the map is in the mod's tree.
 * C++ only, built only with the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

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
	/* makes the map when the key has a value that isn't a map, from that value, such as a named light into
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
	   `emitter` map, and the emitter. While the layer doesn't have that key, a change starts from a copy of
	   the emitter's value, because the game reads the layer's value in place of the emitter's. -1 elsewhere.
	 */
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

/* Each operation queues one edit, which makes the maps that are missing on the way, makes its change, removes
   the maps that it left empty and that go away when empty, and runs the target's tidy. Nothing changes in a
   read-only target. */

/* Sets setting `key` of the map to what `make` returns, and removes the settings `removed`, which its value
   replaces (XwaEffectSettings_Replaced). */
void Ed_Set(const EdTarget& t, const char* key, std::function<AeronConfigNode*()> make,
			const std::vector<std::string>& removed = {});
/* Removes settings of the map, so the game does what it does without them. */
void Ed_Remove(const EdTarget& t, const std::vector<std::string>& keys);
/* Changes the list of setting `key` in place, with the item that `make` returns for SET and INSERT. */
void Ed_Change(const EdTarget& t, const char* key, const EdChange& change,
			   std::function<AeronConfigNode*()> make = nullptr);
/* Removes the settings `removed`, then sets each setting of the map that `make` returns, in one change: a
   length whose keys are the map's own, as in an offset, changes this way. */
void Ed_SetKeys(const EdTarget& t, const std::vector<std::string>& removed,
				std::function<AeronConfigNode*()> make);

#endif
