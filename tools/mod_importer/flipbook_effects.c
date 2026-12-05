/* The stock effects and the importer's flipbooks (flipbooks.h): the image
 * groups that the stock effects animate, and the mod's effects.yaml, which
 * plays the flipbooks in their place. */
#include "flipbooks.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "tool_log.h"
#include "yaml_json.h"

/* The most names that a particle look can list (XWA_EFFECT_LOOK_CHOICES in
 * the game). */
#define LOOK_CHOICES 8
/* The longest line that the writer makes by putting a value on its key's
 * line. */
#define LINE_MAX 100

/* ---- What plays over time ---- */

/* Returns the number in `value`, or NAN. */
static double number_of(const cJSON* value) { return cJSON_IsNumber(value) ? value->valuedouble : NAN; }

/* Returns whether flipbook layer `layer` plays its image group over time:
 * with frames_per_s above 0, or with duration_ms. A range counts. */
static int layer_plays(const cJSON* layer) {
	const cJSON* rate = cJSON_GetObjectItem(layer, "frames_per_s");
	return cJSON_IsArray(rate) || number_of(rate) > 0 || cJSON_GetObjectItem(layer, "duration_ms") != NULL;
}

/* Returns whether emitter `emitter` plays its look over time, which it does
 * unless its play is {frames_per_s: 0}. */
static int look_plays(const cJSON* emitter) {
	const cJSON* play = cJSON_GetObjectItem(emitter, "play");
	const cJSON* rate = cJSON_IsObject(play) ? cJSON_GetObjectItem(play, "frames_per_s") : NULL;
	return !cJSON_IsNumber(rate) || rate->valuedouble > 0;
}

/* Returns whether object member `key` is named `name`. Case doesn't matter,
 * as in the game. */
static int is_key(const cJSON* key, const char* name) {
	return key->string && strcasecmp(key->string, name) == 0;
}

/* ---- The groups that the stock effects animate ---- */

typedef struct GroupList {
	int* groups;
	int count;
	int failed; /* out of memory */
} GroupList;

static void add_group(GroupList* list, int group) {
	for (int i = 0; i < list->count; ++i)
		if (list->groups[i] == group)
			return;
	int* grown = (int*)realloc(list->groups, (size_t)(list->count + 1) * sizeof *grown);
	if (!grown) {
		list->failed = 1;
		return;
	}
	list->groups = grown;
	list->groups[list->count++] = group;
}

/* Adds the image groups that `flipbook` names: a number, or a list of
 * numbers. A name is a flipbook file, not an image group. */
static void add_groups(GroupList* list, const cJSON* flipbook) {
	if (cJSON_IsNumber(flipbook))
		add_group(list, flipbook->valueint);
	for (const cJSON* item = cJSON_IsArray(flipbook) ? flipbook->child : NULL; item; item = item->next)
		if (cJSON_IsNumber(item))
			add_group(list, item->valueint);
}

/* Adds the groups that `node` and the objects inside it play over time. An
 * object with a `look` is an emitter, and another object with a `flipbook`
 * is a layer. */
static void add_animated(GroupList* list, const cJSON* node) {
	if (cJSON_IsObject(node)) {
		const cJSON* look = cJSON_GetObjectItem(node, "look");
		if (cJSON_IsObject(look)) {
			if (look_plays(node))
				add_groups(list, cJSON_GetObjectItem(look, "flipbook"));
		} else if (layer_plays(node)) {
			add_groups(list, cJSON_GetObjectItem(node, "flipbook"));
		}
	}
	for (const cJSON* child = node->child; child; child = child->next)
		if (!is_key(child, "look"))
			add_animated(list, child);
}

static int compare_ints(const void* lhs, const void* rhs) {
	const int a = *(const int*)lhs, b = *(const int*)rhs;
	return (a > b) - (a < b);
}

int ImportFlipbooks_AnimatedGroups(const char* path, int** groups, int* count) {
	char error[512];
	cJSON* root = YamlJson_Load(path, error, sizeof error);
	if (!root) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: %s", path, error);
		return 0;
	}
	GroupList list = { 0 };
	add_animated(&list, root);
	cJSON_Delete(root);
	if (list.failed) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: out of memory", path);
		free(list.groups);
		return 0;
	}
	if (list.count > 1)
		qsort(list.groups, (size_t)list.count, sizeof *list.groups, compare_ints);
	*groups = list.groups;
	*count = list.count;
	return 1;
}

/* ---- Playing the flipbooks ---- */

typedef struct Rewrite {
	const ImportFlipbookGroup* groups;
	int count;
	int changed; /* the entry being rewritten plays a flipbook */
} Rewrite;

/* Returns the flipbooks of image group `value`, or NULL when it isn't a
 * group that has them. */
static const ImportFlipbookGroup* find_group(const Rewrite* r, const cJSON* value) {
	if (!cJSON_IsNumber(value))
		return NULL;
	for (int i = 0; i < r->count; ++i)
		if (r->groups[i].group == value->valueint)
			return &r->groups[i];
	return NULL;
}

/* Returns `value`, a number or a [low, high] range, as a speed:
 * `scale` × value, or `scale` / value with `inverse`. A range stays in
 * increasing order. Returns NULL for anything else. */
static cJSON* speed_of(const cJSON* value, double scale, int inverse) {
	if (cJSON_IsNumber(value) && value->valuedouble > 0)
		return cJSON_CreateNumber(inverse ? scale / value->valuedouble : scale * value->valuedouble);
	const cJSON* low = cJSON_IsArray(value) ? value->child : NULL;
	const cJSON* high = low ? low->next : NULL;
	if (!cJSON_IsNumber(low) || !cJSON_IsNumber(high) || high->next || !(low->valuedouble > 0) ||
		!(high->valuedouble > 0))
		return NULL;
	const double a = inverse ? scale / high->valuedouble : scale * low->valuedouble;
	const double b = inverse ? scale / low->valuedouble : scale * high->valuedouble;
	const double both[2] = { a, b };
	return cJSON_CreateDoubleArray(both, 2);
}

/* Returns the speed at which a flipbook of `g` plays as layer `layer` played
 * its image group: frames_per_s F gives F / 15.625, and duration_ms D
 * gives images × 64 / D, as a flipbook lasts its images × 64 ms. Returns
 * NULL at speed 1, the default. */
static cJSON* layer_speed(const cJSON* layer, const ImportFlipbookGroup* g) {
	const cJSON* rate = cJSON_GetObjectItem(layer, "frames_per_s");
	const int has_rate = cJSON_IsArray(rate) || number_of(rate) > 0;
	cJSON* speed = has_rate ? speed_of(rate, 1.0 / IMPORT_FLIPBOOK_FPS, 0)
							: speed_of(cJSON_GetObjectItem(layer, "duration_ms"),
									   g->images * 1000.0 / IMPORT_FLIPBOOK_FPS, 1);
	if (cJSON_IsNumber(speed) && speed->valuedouble == 1.0) {
		cJSON_Delete(speed);
		return NULL;
	}
	return speed;
}

/* Returns a copy of layer `layer` that plays flipbook `name` of `g`,
 * with `speed` in place of frames_per_s and duration_ms, so that it plays as
 * fast as the image group did. Leaves out `when` for a variant's layer, as
 * its layer of variants keeps it. */
static cJSON* flipbook_layer(const cJSON* layer, const ImportFlipbookGroup* g, const char* name,
							 int variant) {
	cJSON* out = cJSON_CreateObject();
	int timed = 0;
	for (const cJSON* key = layer->child; key; key = key->next) {
		if (is_key(key, "flipbook")) {
			cJSON_AddStringToObject(out, "flipbook", name);
		} else if (is_key(key, "frames_per_s") || is_key(key, "duration_ms")) {
			cJSON* speed = timed ? NULL : layer_speed(layer, g);
			timed = 1;
			if (speed)
				cJSON_AddItemToObject(out, "speed", speed);
		} else if (!variant || !is_key(key, "when")) {
			cJSON_AddItemToObject(out, key->string, cJSON_Duplicate(key, 1));
		}
	}
	return out;
}

/* Returns the layer that plays `g`'s flipbooks in place of image group layer
 * `layer`. A group with alternative sets gets a layer of variants, one per
 * flipbook with the same weight, which keeps the layer's `when`.
 * `first_follows` says that the layer is the first of its list and has
 * `motion: source`. The effect's light follows the source only while that
 * layer isn't a layer of variants, so it then plays only the group's own
 * flipbook. */
static cJSON* flipbook_layers(const cJSON* layer, const ImportFlipbookGroup* g, int first_follows) {
	if (g->count == 1 || first_follows) {
		if (g->count > 1)
			ToolLog_Write(
				TOOL_LOG_WARNING,
				"effects: a first layer with motion: source plays image group %d, so it plays only its "
				"own flipbook, without the alternative sets",
				g->group);
		return flipbook_layer(layer, g, g->names[0], 0);
	}
	cJSON* out = cJSON_CreateObject();
	const cJSON* when = cJSON_GetObjectItem(layer, "when");
	if (when)
		cJSON_AddItemToObject(out, "when", cJSON_Duplicate(when, 1));
	cJSON* variants = cJSON_AddArrayToObject(out, "variants");
	for (int i = 0; i < g->count; ++i) {
		cJSON* variant = cJSON_CreateObject();
		cJSON_AddNumberToObject(variant, "weight", 1);
		cJSON_AddItemToArray(cJSON_AddArrayToObject(variant, "layers"),
							 flipbook_layer(layer, g, g->names[i], 1));
		cJSON_AddItemToArray(variants, variant);
	}
	return out;
}

/* Returns `value` × `factor`, rounded to 6 significant digits, as in the
 * stock effects file. */
static double scaled(double value, double factor) {
	char text[32];
	snprintf(text, sizeof text, "%.6g", value * factor);
	return strtod(text, NULL);
}

/* Multiplies `value`, a number or a [low, high] range, by `factor`. */
static void scale_range(cJSON* value, double factor) {
	if (cJSON_IsNumber(value))
		cJSON_SetNumberValue(value, scaled(value->valuedouble, factor));
	for (cJSON* item = cJSON_IsArray(value) ? value->child : NULL; item; item = item->next)
		if (cJSON_IsNumber(item))
			cJSON_SetNumberValue(item, scaled(item->valuedouble, factor));
}

/* Multiplies the size_m of `emitter` by `factor`: a number or a range, or
 * the start and end of {start, end, power}. */
static void scale_size(cJSON* emitter, double factor) {
	cJSON* size = cJSON_GetObjectItem(emitter, "size_m");
	if (cJSON_IsObject(size)) {
		scale_range(cJSON_GetObjectItem(size, "start"), factor);
		scale_range(cJSON_GetObjectItem(size, "end"), factor);
	} else {
		scale_range(size, factor);
	}
}

/* Makes the look of `emitter` show the flipbooks of its groups that have
 * them, with all of a group's flipbooks in the list, or only its own when
 * the list would be too long. A play of {frames_per_s: F} becomes
 * {speed: F / 15.625}. size_m is multiplied by box_px / width of the first
 * group's own flipbook (ImportFlipbooks_WriteEffects). */
static void rewrite_look(Rewrite* r, cJSON* emitter) {
	cJSON* look = cJSON_GetObjectItem(emitter, "look");
	cJSON* choices = cJSON_GetObjectItem(look, "flipbook");
	if (!choices || !look_plays(emitter))
		return;
	const cJSON* first = cJSON_IsArray(choices) ? choices->child : choices;
	const ImportFlipbookGroup* sized = NULL;
	int names = 0;
	for (const cJSON* item = first; item; item = cJSON_IsArray(choices) ? item->next : NULL) {
		const ImportFlipbookGroup* g = find_group(r, item);
		names += g ? g->count : 1;
		sized = sized ? sized : g;
	}
	if (!sized)
		return;
	const int all = names <= LOOK_CHOICES;
	cJSON* list = cJSON_CreateArray();
	for (const cJSON* item = first; item; item = cJSON_IsArray(choices) ? item->next : NULL) {
		const ImportFlipbookGroup* g = find_group(r, item);
		for (int i = 0; g && i < (all ? g->count : 1); ++i)
			cJSON_AddItemToArray(list, cJSON_CreateString(g->names[i]));
		if (!g)
			cJSON_AddItemToArray(list, cJSON_Duplicate(item, 1));
	}
	if (cJSON_GetArraySize(list) == 1) {
		cJSON* only = cJSON_DetachItemFromArray(list, 0);
		cJSON_Delete(list);
		list = only;
	}
	cJSON_ReplaceItemInObjectCaseSensitive(look, choices->string, list);
	if (sized->width > 0 && sized->box_px > 0)
		scale_size(emitter, (double)sized->box_px / sized->width);
	cJSON* play = cJSON_GetObjectItem(emitter, "play");
	cJSON* rate = cJSON_IsObject(play) ? cJSON_GetObjectItem(play, "frames_per_s") : NULL;
	cJSON* speed = rate ? speed_of(rate, 1.0 / IMPORT_FLIPBOOK_FPS, 0) : NULL;
	if (speed) {
		cJSON* changed = cJSON_CreateObject();
		cJSON_AddItemToObject(changed, "speed", speed);
		cJSON_ReplaceItemInObjectCaseSensitive(emitter, play->string, changed);
	}
	r->changed = 1;
}

/* Makes `node` and the objects inside it play flipbooks in place of the
 * groups that have them: an object with a `look` is an emitter, and another
 * object with a `flipbook` is a layer. */
static void rewrite(Rewrite* r, cJSON* node) {
	if (cJSON_IsObject(node) && cJSON_IsObject(cJSON_GetObjectItem(node, "look")))
		rewrite_look(r, node);
	for (cJSON* child = node->child; child;) {
		cJSON* next = child->next;
		const ImportFlipbookGroup* g = cJSON_IsObject(child) && !is_key(child, "look") && layer_plays(child)
										   ? find_group(r, cJSON_GetObjectItem(child, "flipbook"))
										   : NULL;
		if (g) {
			const cJSON* motion = cJSON_GetObjectItem(child, "motion");
			const int first_follows = cJSON_IsArray(node) && node->child == child && cJSON_IsString(motion) &&
									  strcasecmp(motion->valuestring, "source") == 0;
			cJSON* layer = flipbook_layers(child, g, first_follows);
			if (child->string)
				cJSON_ReplaceItemInObjectCaseSensitive(node, child->string, layer);
			else
				cJSON_ReplaceItemViaPointer(node, child, layer);
			r->changed = 1;
		} else if (!is_key(child, "look")) {
			rewrite(r, child);
		}
		child = next;
	}
}

/* ---- The YAML writer ---- */

/* A line being built, which is dropped when it grows past LINE_MAX. */
typedef struct Line {
	char text[LINE_MAX + 1];
	int length; /* -1 once it's too long */
} Line;

static void line_add(Line* line, const char* text) {
	const int length = (int)strlen(text);
	if (line->length < 0 || line->length + length > LINE_MAX) {
		line->length = -1;
		return;
	}
	memcpy(line->text + line->length, text, (size_t)length + 1);
	line->length += length;
}

/* Returns whether string `text` must be quoted to read back as the same
 * string: it would read as a number, a boolean or null, or it has
 * characters that YAML reads as something else. */
static int needs_quotes(const char* text) {
	static const char* const words[] = { "true", "false", "null", "yes", "no", "on", "off", "~" };
	const size_t length = strlen(text);
	if (!length || isspace((unsigned char)text[0]) || isspace((unsigned char)text[length - 1]) ||
		strchr("-?:!&*|>'\"%@`#", text[0]) || strpbrk(text, ",[]{}\"\\\n\t") || strstr(text, ": ") ||
		strstr(text, " #") || text[length - 1] == ':')
		return 1;
	for (size_t i = 0; i < sizeof words / sizeof words[0]; ++i)
		if (strcasecmp(text, words[i]) == 0)
			return 1;
	char* end;
	strtod(text, &end);
	return end != text && *end == '\0';
}

/* Writes scalar `value` into `text` as YAML. */
static void scalar_text(const cJSON* value, char* text, size_t size) {
	if (cJSON_IsNumber(value)) {
		const double v = value->valuedouble;
		if (v == floor(v) && fabs(v) < 1e15)
			snprintf(text, size, "%.0f", v);
		else
			snprintf(text, size, "%.9g", v);
	} else if (cJSON_IsBool(value)) {
		snprintf(text, size, "%s", cJSON_IsTrue(value) ? "true" : "false");
	} else if (cJSON_IsString(value) && !needs_quotes(value->valuestring)) {
		snprintf(text, size, "%s", value->valuestring);
	} else if (cJSON_IsString(value)) {
		size_t n = 0;
		text[n++] = '"';
		for (const char* c = value->valuestring; *c && n + 3 < size; ++c) {
			if (*c == '"' || *c == '\\')
				text[n++] = '\\';
			text[n++] = *c == '\n' ? ' ' : *c;
		}
		text[n++] = '"';
		text[n] = '\0';
	} else {
		snprintf(text, size, "null");
	}
}

/* Adds scalar `value` to the line. */
static void add_scalar(Line* line, const cJSON* value) {
	char text[512];
	scalar_text(value, text, sizeof text);
	line_add(line, text);
}

/* Returns whether `value` can be written on one line: a list of such
 * values, or a map of scalars and lists of scalars. Maps of maps, and maps
 * of lists of maps, are written over several lines, as layers are. */
static int is_flat(const cJSON* value) {
	if (cJSON_IsArray(value)) {
		for (const cJSON* item = value->child; item; item = item->next)
			if (!is_flat(item))
				return 0;
	} else if (cJSON_IsObject(value)) {
		for (const cJSON* item = value->child; item; item = item->next)
			if (cJSON_IsObject(item) ||
				(cJSON_IsArray(item) && (!is_flat(item) || (item->child && cJSON_IsObject(item->child)))))
				return 0;
	}
	return 1;
}

/* Adds `value` to the line in flow style, such as [1, 2] or {a: 1}. */
static void add_flow(Line* line, const cJSON* value) {
	if (!cJSON_IsArray(value) && !cJSON_IsObject(value)) {
		add_scalar(line, value);
		return;
	}
	line_add(line, cJSON_IsArray(value) ? "[" : "{");
	for (const cJSON* item = value->child; item; item = item->next) {
		if (item != value->child)
			line_add(line, ", ");
		if (cJSON_IsObject(value)) {
			line_add(line, item->string);
			line_add(line, ": ");
		}
		add_flow(line, item);
	}
	line_add(line, cJSON_IsArray(value) ? "]" : "}");
}

static void write_block(FILE* file, const cJSON* value, int indent, int first_indented);

/* Writes `value` after "key:" or "-", on the same line if it's a scalar or
 * fits flat, else on the next lines, `indent` columns in. `used` is how
 * many columns the line already has. */
static void write_value(FILE* file, const cJSON* value, int indent, int used) {
	if (!cJSON_IsArray(value) && !cJSON_IsObject(value)) {
		char text[512];
		scalar_text(value, text, sizeof text);
		fprintf(file, " %s\n", text);
		return;
	}
	Line line = { "", 0 };
	if (is_flat(value))
		add_flow(&line, value);
	if (is_flat(value) && line.length >= 0 && used + 1 + line.length <= LINE_MAX) {
		fprintf(file, " %s\n", line.text);
		return;
	}
	fputc('\n', file);
	write_block(file, value, indent, 1);
}

/* Writes the entries of map or list `value`, one per line, `indent` columns
 * in. Without `first_indented`, the first entry goes on the current line,
 * after a list's "- ". */
static void write_block(FILE* file, const cJSON* value, int indent, int first_indented) {
	for (const cJSON* item = value->child; item; item = item->next) {
		if (item != value->child || first_indented)
			fprintf(file, "%*s", indent, "");
		if (cJSON_IsObject(value)) {
			fprintf(file, "%s:", item->string);
			write_value(file, item, indent + 2, indent + (int)strlen(item->string) + 1);
		} else if (cJSON_IsObject(item) && item->child && !(is_flat(item))) {
			fputs("- ", file);
			write_block(file, item, indent + 2, 0);
		} else {
			fputs("-", file);
			write_value(file, item, indent + 2, indent + 1);
		}
	}
}

/* ---- The mod's effects.yaml ---- */

int ImportFlipbooks_WriteEffects(const char* stock_path, const char* path, const ImportFlipbookGroup* groups,
								 int count) {
	char error[512];
	cJSON* stock = YamlJson_Load(stock_path, error, sizeof error);
	if (!stock) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: %s", stock_path, error);
		return 0;
	}
	/* The stock emitters and effects that play a group with flipbooks,
	   rewritten to play them. */
	static const char* const sections[] = { "emitters", "effects" };
	cJSON* out = cJSON_CreateObject();
	int written[2] = { 0, 0 };
	for (int s = 0; s < 2; ++s) {
		cJSON* changed = NULL;
		const cJSON* entries = cJSON_GetObjectItem(stock, sections[s]);
		for (const cJSON* entry = cJSON_IsObject(entries) ? entries->child : NULL; entry;
			 entry = entry->next) {
			Rewrite r = { groups, count, 0 };
			cJSON* copy = cJSON_Duplicate(entry, 1);
			rewrite(&r, copy);
			if (!r.changed) {
				cJSON_Delete(copy);
				continue;
			}
			if (!changed)
				changed = cJSON_AddObjectToObject(out, sections[s]);
			cJSON_AddItemToObject(changed, entry->string, copy);
			++written[s];
		}
	}
	cJSON_Delete(stock);

	FILE* file = fopen(path, "w");
	if (!file) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s can't be written", path);
		cJSON_Delete(out);
		return 0;
	}
	fputs("# Written by the OpenXWA mod importer: OpenXWA's stock emitters and effects that play\n"
		  "# image groups of this mod, changed to play the mod's flat flipbooks (flipbooks/).\n"
		  "# They replace the stock ones with the same names. Importing the mod again replaces this\n"
		  "# file.\n",
		  file);
	write_block(file, out, 0, 1);
	cJSON_Delete(out);
	if (fclose(file) != 0) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s can't be written", path);
		return 0;
	}
	ToolLog_Write(TOOL_LOG_INFO, "Effects: %d emitters and %d effects play the flipbooks", written[0],
				  written[1]);
	return 1;
}
