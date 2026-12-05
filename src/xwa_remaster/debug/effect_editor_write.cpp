/*
 * How the inspector writes to the mod's tree, through targets (effect_editor_inspector.h). Each write is one
 * queued edit, which runs after the window is drawn. It finds the target's map from the selected node and
 * makes the maps that are missing on the way. Then it makes its change, removes the maps that the change left
 * empty if an empty map means the same as none, and runs the target's tidy.
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "aeron/log.h"

#include <cstdio>
#include <cstring>

namespace {

/* Removes `key` from `map`, when the map has it. */
void Map_Remove(AeronConfigNode* map, const char* key) {
	AeronConfigNode_MapRemoveAt(map, AeronConfigNode_MapFindIndex(map, key));
}

/* Removes `path` from `map`: a key, or "key.inner" for a key of the map that `key` holds, such as
   "size.per_pixel". */
void Map_RemovePath(AeronConfigNode* map, const std::string& path) {
	const size_t dot = path.find('.');
	if (dot == std::string::npos) {
		Map_Remove(map, path.c_str());
		return;
	}
	const size_t at = AeronConfigNode_MapFindIndex(map, path.substr(0, dot).c_str());
	AeronConfigNode* inner = at != SIZE_MAX ? AeronConfigNode_MapValueAtMutable(map, at) : nullptr;
	if (AeronConfigNode_Type(inner) == AERON_CONFIG_MAP)
		Map_RemovePath(inner, path.substr(dot + 1));
}

/* Returns the selected node in the mod's tree, or NULL when it's gone or stock. */
AeronConfigNode* Target_Node(const EdTarget& t) { return Ed_Mutable(EdPath_Resolve(&t.node), t.node.stock); }

/* Returns the emitter's value of `key`, or NULL. A particles layer's change to the setting starts from a copy
   of it. */
const AeronConfigNode* Target_Inherited(const EdTarget& t, const char* key) {
	return t.inherit_from >= 0 ? AeronConfigNode_MapGet(EdPath_Resolve(&t.emitter), key) : nullptr;
}

/* Returns the target's map, found from the selected node. With `make`, makes the maps that are missing on the
   way: the one at `inherit_from` from a copy of the emitter's, the others with their key's to_map, or empty.
   Without `make`, returns NULL when a map is missing. */
AeronConfigNode* Target_Map(const EdTarget& t, bool make) {
	AeronConfigNode* map = Target_Node(t);
	if (AeronConfigNode_Type(map) != AERON_CONFIG_MAP)
		return nullptr;
	for (int i = 0; i < t.count; ++i) {
		const EdKey& key = t.keys[i];
		size_t at = AeronConfigNode_MapFindIndex(map, key.name);
		const AeronConfigNode* old = at != SIZE_MAX ? AeronConfigNode_MapValueAt(map, at) : nullptr;
		if (AeronConfigNode_Type(old) != AERON_CONFIG_MAP) {
			if (!make)
				return nullptr;
			/* the layer has no value there yet: it starts from the emitter's */
			const AeronConfigNode* inherited =
				i == t.inherit_from && !old ? Target_Inherited(t, key.name) : nullptr;
			AeronConfigNode* made = AeronConfigNode_Type(inherited) == AERON_CONFIG_MAP
										? AeronConfigNode_Copy(inherited)
									: key.to_map ? key.to_map(old)
												 : XwaEffectDoc_NewMap();
			if (!made || !AeronConfigNode_MapSet(map, key.name, made)) {
				AeronConfigNode_Free(made);
				return nullptr;
			}
			at = AeronConfigNode_MapFindIndex(map, key.name);
		}
		map = AeronConfigNode_MapValueAtMutable(map, at);
	}
	return map;
}

/* Returns the map that holds setting `key`: the kind's own map when the setting is there, else the target's
   map, made with `make` when it's missing. */
AeronConfigNode* Target_Holder(const EdTarget& t, const char* key, bool make) {
	if (t.kind_key[0]) {
		AeronConfigNode* kind = Ed_Mutable(AeronConfigNode_MapGet(Target_Node(t), t.kind_key), t.node.stock);
		if (AeronConfigNode_Type(kind) == AERON_CONFIG_MAP && AeronConfigNode_MapGet(kind, key))
			return kind;
	}
	return Target_Map(t, make);
}

/* Runs after each change. Removes the empty maps on the way whose key has drop_when_empty, the deepest first,
   since removing one can leave the one above it empty. Then runs the target's tidy. */
void Target_Tidy(const EdTarget& t) {
	AeronConfigNode* maps[ED_TARGET_KEYS + 1];
	maps[0] = Target_Node(t);
	int depth = 0;
	while (maps[depth] && depth < t.count) {
		const AeronConfigNode* next = AeronConfigNode_MapGet(maps[depth], t.keys[depth].name);
		if (AeronConfigNode_Type(next) != AERON_CONFIG_MAP)
			break;
		maps[++depth] = Ed_Mutable(next, t.node.stock);
	}
	for (int i = depth; i > 0; --i)
		if (t.keys[i - 1].drop_when_empty && AeronConfigNode_MapCount(maps[i]) == 0)
			Map_Remove(maps[i - 1], t.keys[i - 1].name);
	if (t.tidy && maps[0])
		t.tidy(maps[0]);
}

/* Queues `change` as an edit of the mod's tree, followed by the tidying. Nothing is queued for a read-only
   target. */
void Target_Queue(const EdTarget& t, std::function<void()> change) {
	if (t.read_only)
		return;
	Ed_QueueTreeEdit([t, change] {
		change();
		Target_Tidy(t);
	});
}

} /* namespace */

EdTarget Ed_Target(const EdPath& node) {
	EdTarget t = {};
	t.read_only = node.stock;
	t.node = node;
	t.inherit_from = -1;
	EdPath_Clear(&t.emitter);
	return t;
}

EdTarget Ed_Child(const EdTarget& t, const char* key, bool in_kind_map, bool drop_when_empty,
				  AeronConfigNode* (*to_map)(const AeronConfigNode* old)) {
	EdTarget child = t;
	child.kind_key[0] = '\0';
	auto push = [&child](const char* name, bool drop, AeronConfigNode* (*make)(const AeronConfigNode*)) {
		if (child.count >= ED_TARGET_KEYS || strlen(name) >= ED_KEY_MAX) {
			/* a path deeper, or a key longer, than any in effects.yaml: the editor writes nothing rather than
			   write in the wrong place */
			static bool logged;
			if (!logged)
				Aeron_LogError("xwa.effects", "the effect editor can't write the settings of %s", name);
			logged = true;
			child.read_only = true;
			return;
		}
		EdKey& slot = child.keys[child.count++];
		snprintf(slot.name, sizeof slot.name, "%s", name);
		slot.drop_when_empty = drop;
		slot.to_map = make;
	};
	if (in_kind_map && t.kind_key[0])
		push(t.kind_key, false, nullptr);
	push(key, drop_when_empty, to_map);
	return child;
}

void Ed_Set(const EdTarget& t, const char* key, std::function<AeronConfigNode*()> make,
			const std::vector<std::string>& removed) {
	const std::string name = key;
	Target_Queue(t, [t, name, make, removed] {
		AeronConfigNode* map = Target_Holder(t, name.c_str(), true);
		if (!map)
			return;
		AeronConfigNode* value = make();
		if (value && !AeronConfigNode_MapSet(map, name.c_str(), value))
			AeronConfigNode_Free(value);
		for (const std::string& other : removed)
			Map_RemovePath(map, other);
	});
}

void Ed_Remove(const EdTarget& t, const std::vector<std::string>& keys) {
	Target_Queue(t, [t, keys] {
		for (const std::string& key : keys)
			if (AeronConfigNode* map = Target_Holder(t, key.c_str(), false))
				Map_Remove(map, key.c_str());
	});
}

void Ed_Change(const EdTarget& t, const char* key, const EdChange& change,
			   std::function<AeronConfigNode*()> make) {
	const std::string name = key;
	Target_Queue(t, [t, name, change, make] {
		AeronConfigNode* map = Target_Holder(t, name.c_str(), true);
		if (!map)
			return;
		size_t at = AeronConfigNode_MapFindIndex(map, name.c_str());
		if (at == SIZE_MAX) {
			/* a list that shows from the emitter: the layer's change starts from a copy of it */
			const AeronConfigNode* from =
				t.count == t.inherit_from ? Target_Inherited(t, name.c_str()) : nullptr;
			AeronConfigNode* copy = from ? AeronConfigNode_Copy(from) : nullptr;
			if (!copy || !AeronConfigNode_MapSet(map, name.c_str(), copy)) {
				AeronConfigNode_Free(copy);
				return;
			}
			at = AeronConfigNode_MapFindIndex(map, name.c_str());
		}
		AeronConfigNode* list = AeronConfigNode_MapValueAtMutable(map, at);
		AeronConfigNode* made = nullptr;
		switch (change.kind) {
			case EdChange::SET: {
				AeronConfigNode* items =
					change.part >= 0 ? AeronConfigNode_SequenceGetMutable(list, (size_t)change.index) : list;
				made = items && make ? make() : nullptr;
				if (made && !AeronConfigNode_SequenceSetAt(
								items, (size_t)(change.part >= 0 ? change.part : change.index), made))
					AeronConfigNode_Free(made);
				break;
			}
			case EdChange::INSERT:
				made = make ? make() : nullptr;
				if (made && !AeronConfigNode_SequenceInsertAt(list, (size_t)change.index, made))
					AeronConfigNode_Free(made);
				break;
			case EdChange::REMOVE:
				AeronConfigNode_SequenceRemoveAt(list, (size_t)change.index);
				break;
		}
	});
}

void Ed_SetKeys(const EdTarget& t, const std::vector<std::string>& removed,
				std::function<AeronConfigNode*()> make) {
	Target_Queue(t, [t, removed, make] {
		AeronConfigNode* map = Target_Map(t, true);
		AeronConfigNode* made = map ? make() : nullptr;
		if (!made)
			return;
		for (const std::string& key : removed)
			Map_Remove(map, key.c_str());
		for (size_t i = 0; i < AeronConfigNode_MapCount(made); ++i) {
			AeronConfigNode* part = AeronConfigNode_Copy(AeronConfigNode_MapValueAt(made, i));
			if (part && !AeronConfigNode_MapSet(map, AeronConfigNode_MapKeyAt(made, i), part))
				AeronConfigNode_Free(part);
		}
		AeronConfigNode_Free(made);
	});
}
