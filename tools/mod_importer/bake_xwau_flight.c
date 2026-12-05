/*
 * The mod importer's flight art: converts XWAU's flight art for the mod folder.
 *
 * Each image group of the DAT files that XWAU's RESDATA.TXT lists becomes an
 * atlas with game geometry, so the whole game uses XWAU's frame counts, sizes
 * and anchors (frontend_geometry.h). Each image is packed at the resolution
 * XWAU ships it; nothing is upscaled. Each image's classic size is the size
 * XWAU draws it:
 *   - most images: their own size;
 *   - backdrop images: their size times their scale / 256, as XWAU's
 *     backdrop hook draws them. The scale comes from
 *     Resdata/BackdropScales.txt. A group that the file doesn't list gets the
 *     game's default backdrop scale, read from XWINGALLIANCE.EXE: 256 in the
 *     stock game, 128 in XWAU's executable;
 *   - map icons (14800): their size times MapIconScale / 256, as XWAU's hull
 *     icon hook draws them;
 *   - hull icons (26000): their size times HullIconScale / 256, divided by
 *     the HUD scale of a 1080p screen. XWAU's hook draws them without the
 *     HUD scale.
 *
 * The DATs that missions add in their [Resdata] sections are sorted:
 *   - a DAT whose groups are in no other file goes into the shared atlases,
 *     which every mission uses: missions that don't add it never use its
 *     groups (XU's Planet2.dat and PlanetCustom.dat);
 *   - any other DAT gets a folder of its own, its mission art, which only the
 *     missions that add it use (XU's BACKDROP_SPECIAL.DAT). Each of its
 *     groups is built from the DAT, then the other files, with the first
 *     image winning, as in XWAU (mission_art.h in the game).
 *
 * A group that the stock effects animate also becomes flat flipbooks,
 * which the effects play instead of the group, if it has more than one image
 * and no mission's art replaces it. It gets a flipbook of its own images,
 * and the explosion groups 2000 to 2006 also get one for each alternative
 * set of Materials/dat-<g>.mat. If only the effects show the group, it gets
 * no atlas, and the rest of the game uses the original game's images and
 * frame counts for it.
 *
 * Output:
 *   <out>/resdata/atlas/group_<g>.yaml        with group_<g>.ktx2, group_<g>_p<N>.ktx2
 *   <out>/resdata/mission_art/<name>/group_<g>.yaml  the groups of a DAT's
 *                                             mission art, with their pages
 *   <out>/flight/effects/flipbooks/group_<g>.yaml  a group's flipbook,
 *                                             with its pages
 *   <out>/flight/effects/flipbooks/group_<g>_<set>.yaml  the flipbook of an
 *                                             alternative set: alt1 to alt4,
 *                                             and ds2
 *   <out>/flight/fonts/font_tier_<n>.{ktx2,fnt}  XWAU's flight font
 *   <out>/flight/fonts/fonts.yaml             the TrueType font that XWAU's ddraw
 *                                             draws flight text with
 *
 * Left out: the frontend groups (15000-15999) and the craft pictures
 * (20001-20232), which the frontend art converts; the font group 16000, which
 * the game copies glyphs out of, so it gets font atlases instead; and the
 * groups below 1000 (the blast mark animations of BLASTMARKS.DAT), which the
 * effect libraries import.
 *
 * The XWAU install is read with host file I/O, and file names are matched in
 * any case.
 */

#include "bake_xwau_flight.h"

#include "bake_flight_fonts.h"
#include "flipbooks.h"
#include "tool_log.h"
#include "util.h"
#include "xwa_2d.h"
#include "xwau_config.h"
#include "xwau_dat.h"

#include "aeron/image.h"
#include "envmap.h"

#include <ctype.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define FLIGHT_FONT_GROUP 16000
#define FLIGHT_HULL_ICON_GROUP 26000
#define FLIGHT_MAP_ICON_GROUP 14800
/* XWAU's hull icon hook draws the icon in the shield display at HullIconScale
 * in screen pixels, without the HUD scale, so the icon gets smaller next to
 * the rest of the HUD as the resolution goes up. Its size is set to look as
 * it does in XWAU at 1080p, where the HUD scale is 1080 / 600. */
#define FLIGHT_HULL_ICON_HUD_SCALE (1080.0 / 600.0)
/* The largest image that fits in an atlas page of its own with its
 * gutters. */
#define FLIGHT_MAX_IMAGE (BAKE_MAX_OVERSIZE_DIM - 2 * BAKE_HD_PAD)
/* XWAU's ddraw wrapper picks alternative explosions only for these groups
 * (Direct3DDevice.cpp: DATGroupId - 2000, MAX_XWA_EXPLOSIONS). */
#define FLIGHT_FIRST_EXPLOSION_GROUP 2000
#define FLIGHT_LAST_EXPLOSION_GROUP 2006
/* A flipbook takes about 8 times as long to bake as an atlas with the same
 * number of pixels. */
#define FLIGHT_FLIPBOOK_COST 8
/* alt_frames_1 to alt_frames_4, then ds2_frames. In the Death Star mission,
 * XWAU's wrapper always picks ds2_frames; the flipbooks don't do that yet. */
#define FLIGHT_SET_COUNT 5
/* Addresses in XWINGALLIANCE.EXE. Mission_Init multiplies a backdrop's
 * mission scale by the float at FLIGHT_EXE_BACKDROP_SCALE. The backdrop table
 * has FLIGHT_BACKDROP_COUNT entries of 3 bytes: a model type (16 bits) and
 * flags (8 bits). The model type table has 24-byte entries, with the texture
 * group at byte 20. */
#define FLIGHT_EXE_IMAGE_BASE 0x400000u
#define FLIGHT_EXE_BACKDROP_SCALE 0x5A93ACu
#define FLIGHT_EXE_BACKDROP_TABLE 0x5B1140u
#define FLIGHT_EXE_MODEL_TYPES 0x5FB240u
#define FLIGHT_EXE_MODEL_TYPE_SIZE 24u
#define FLIGHT_EXE_MODEL_TYPE_GROUP 20u
#define FLIGHT_BACKDROP_COUNT 104
/* Backdrop flag 1: the backdrop picks its frame in the mission. */
#define FLIGHT_BACKDROP_PICKS_FRAME 1
/* The Death Star backdrop never picks a frame. Its beam copies its scale. */
#define FLIGHT_DEATH_STAR_GROUP 6250
#define FLIGHT_DEATH_STAR_BEAM_GROUP 6251
/* XWAU's backdrop hook adds backdrops 104 to 255, with groups 6304 to 6455
 * that pick their frame. */
#define FLIGHT_EXTRA_BACKDROP_GROUP 6304
#define FLIGHT_EXTRA_BACKDROP_COUNT 152

typedef struct FlightDat {
	char name[256];
	XwauDat* dat;
} FlightDat;

/* A DAT that missions add in their [Resdata] section and that replaces
 * images that other files also have: it gets a folder of its own, its
 * mission art. */
typedef struct FlightMissionArt {
	FlightDat file;
	char name[64]; /* its folder in resdata/mission_art */
} FlightMissionArt;

/* One BackdropScales.txt entry. `image` is the image's position in its
 * group, or -1 for the whole group. */
typedef struct FlightScale {
	int group;
	int image;
	int scale;
} FlightScale;

/* A group that missions use as a backdrop. */
typedef struct FlightBackdrop {
	int group;
	int picks_frame;
} FlightBackdrop;

/* The keys of a DAT material that this bake uses, from its [Default]
 * section. */
typedef struct FlightMaterial {
	int has_light;
	float light[3];
	int blend_mode; /* ExplosionBlendMode; 0 when not set */
	int has_set[FLIGHT_SET_COUNT];
	char set_dat[FLIGHT_SET_COUNT][512]; /* the DAT path as written, such as ResData\ExplosionsAlt3.dat */
	int set_group[FLIGHT_SET_COUNT];
} FlightMaterial;

/* A DAT material file: Materials/dat-<group>.mat or dat-<group>-<id>.mat. */
typedef struct FlightMaterialFile {
	int group;
	int image; /* the image id, or -1 for the whole group */
	char path[1100];
	int readable; /* 0 if the file can't be read */
	FlightMaterial material;
} FlightMaterialFile;

typedef struct FlightContext {
	const BakeXwauFlightOptions* opt;
	BakeXwauFlightStats* stats;
	char atlas_dir[1100];
	char flipbook_dir[1100];
	FlightDat* dats;
	int dat_count;
	FlightScale* scales;
	int scale_count;
	float backdrop_scale;      /* the default backdrop scale, 256 = 1.0 */
	FlightBackdrop* backdrops; /* empty when the executable couldn't be read */
	int backdrop_count;
	int hull_icon_scale;
	int map_icon_scale;
	FlightMaterialFile* materials;
	int material_count;
	FlightMissionArt* mission_art;
	int mission_art_count;
	const char* art_name; /* the mission art whose groups are being converted, or NULL */
} FlightContext;

typedef struct FlightImage {
	int id;
	int dat; /* index in FlightContext.dats */
} FlightImage;

static const char* const g_flightSetKeys[FLIGHT_SET_COUNT] = {
	"alt_frames_1", "alt_frames_2", "alt_frames_3", "alt_frames_4", "ds2_frames",
};
static const char* const g_flightSetNames[FLIGHT_SET_COUNT] = { "alt1", "alt2", "alt3", "alt4", "ds2" };

/* ---- XWAU files --------------------------------------------------------- */

/* Opens a DAT once: a file listed twice keeps its first place. A file that
 * doesn't exist is skipped, because XWAU can't load it either. */
static void flight_open_dat(FlightContext* ctx, const char* rel) {
	char path[1100], error[256];
	if (!Xwau_FindFile(ctx->opt->xwau_root, rel, path, sizeof path))
		return;
	const char* name = strrchr(path, '/');
	name = name ? name + 1 : path;
	for (int i = 0; i < ctx->dat_count; ++i) {
		if (strcasecmp(ctx->dats[i].name, name) == 0)
			return;
	}
	XwauDat* dat = XwauDat_Open(path, error, sizeof error);
	if (!dat) {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: %s", error);
		ctx->stats->failures++;
		return;
	}
	FlightDat* grown = (FlightDat*)realloc(ctx->dats, (size_t)(ctx->dat_count + 1) * sizeof *grown);
	if (!grown) {
		XwauDat_Close(dat);
		ctx->stats->failures++;
		return;
	}
	ctx->dats = grown;
	FlightDat* file = &ctx->dats[ctx->dat_count++];
	snprintf(file->name, sizeof file->name, "%s", name);
	file->dat = dat;
}

/* The mission art name of DAT `name`: its name without the extension, in
 * lower case, with any character other than a letter, a digit, '_' or '-'
 * made '_'. */
static void flight_art_name(const char* name, char* out, size_t size) {
	size_t n = 0;
	const char* dot = strrchr(name, '.');
	for (const char* c = name; *c && c != dot && n + 1 < size; ++c) {
		const char lower = (char)tolower((unsigned char)*c);
		out[n++] = isalnum((unsigned char)lower) || lower == '-' ? lower : '_';
	}
	out[n] = '\0';
}

/* Adds a DAT that a mission adds, once. A file that RESDATA.TXT also lists
 * is converted with that list. XWAU skips files that don't exist. */
static void flight_add_mission_dat(FlightContext* ctx, FlightDat** dats, int* count, const char* rel) {
	char path[1100], error[256];
	if (!Xwau_FindFile(ctx->opt->xwau_root, rel, path, sizeof path))
		return;
	const char* name = strrchr(path, '/');
	name = name ? name + 1 : path;
	for (int i = 0; i < ctx->dat_count; ++i) {
		if (strcasecmp(ctx->dats[i].name, name) == 0)
			return;
	}
	for (int i = 0; i < *count; ++i) {
		if (strcasecmp((*dats)[i].name, name) == 0)
			return;
	}
	XwauDat* dat = XwauDat_Open(path, error, sizeof error);
	FlightDat* grown = dat ? (FlightDat*)realloc(*dats, (size_t)(*count + 1) * sizeof *grown) : NULL;
	if (!grown) {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: %s", dat ? "out of memory" : error);
		XwauDat_Close(dat);
		ctx->stats->failures++;
		return;
	}
	*dats = grown;
	snprintf(grown[*count].name, sizeof grown[*count].name, "%s", name);
	grown[*count].dat = dat;
	++*count;
}

/* Adds the DATs that mission `base` (such as "Missions/1b0m1fw") adds: the
 * lines of <base>_Resdata.txt, else of the [Resdata] section of <base>.ini,
 * as XWAU's backdrop hook reads them. */
static void flight_read_mission_resdata(FlightContext* ctx, FlightDat** dats, int* count, const char* base) {
	char rel[1200], path[1100];
	XwauLines lines = { 0 };
	snprintf(rel, sizeof rel, "%s_Resdata.txt", base);
	XwauLines_Read(Xwau_FindFile(ctx->opt->xwau_root, rel, path, sizeof path) ? path : NULL, "",
				   XWAU_RULES_CPP, &lines);
	if (!lines.count) {
		XwauLines_Free(&lines);
		snprintf(rel, sizeof rel, "%s.ini", base);
		XwauLines_Read(Xwau_FindFile(ctx->opt->xwau_root, rel, path, sizeof path) ? path : NULL, "Resdata",
					   XWAU_RULES_CPP, &lines);
	}
	for (size_t i = 0; i < lines.count; ++i) {
		char line[512];
		snprintf(line, sizeof line, "%s", lines.items[i]);
		const char* dat = Xwau_Trim(line, XWAU_RULES_CPP);
		if (dat[0])
			flight_add_mission_dat(ctx, dats, count, dat);
	}
	XwauLines_Free(&lines);
}

/* Counts the backdrop scales that mission `base` sets in
 * <base>_BackdropScales.txt or in the [BackdropScales] section of <base>.ini
 * as a feature that the import doesn't convert. This bake only writes the
 * shared atlases, so it can't convert them. */
static void flight_check_mission_scales(FlightContext* ctx, const char* base) {
	char rel[1200], path[1100];
	XwauLines lines = { 0 };
	snprintf(rel, sizeof rel, "%s_BackdropScales.txt", base);
	XwauLines_Read(Xwau_FindFile(ctx->opt->xwau_root, rel, path, sizeof path) ? path : NULL, "",
				   XWAU_RULES_CPP, &lines);
	if (!lines.count) {
		XwauLines_Free(&lines);
		snprintf(rel, sizeof rel, "%s.ini", base);
		XwauLines_Read(Xwau_FindFile(ctx->opt->xwau_root, rel, path, sizeof path) ? path : NULL,
					   "BackdropScales", XWAU_RULES_CPP, &lines);
	}
	if (lines.count)
		ReportUnsupported("mission backdrop scales ([BackdropScales])");
	XwauLines_Free(&lines);
}

/* Whether a DAT of `dats` other than `self` has group `group`. */
static int flight_others_have_group(const FlightDat* dats, int count, const XwauDat* self, int group) {
	const int* images;
	for (int i = 0; i < count; ++i) {
		if (dats[i].dat != self && XwauDat_ListGroup(dats[i].dat, group, &images) > 0)
			return 1;
	}
	return 0;
}

/* Opens the DATs that the missions add (Missions/, Melee/ and Combat/), and
 * sorts them. A DAT whose groups are in no other file goes into the shared
 * atlases, in front of the normal list: missions that don't add it never use
 * its groups. Any other DAT gets its own mission art. */
static void flight_open_mission_dats(FlightContext* ctx) {
	static const char* const dirs[] = { "Missions", "Melee", "Combat" };
	FlightDat* added = NULL;
	int added_count = 0;
	for (size_t d = 0; d < sizeof dirs / sizeof dirs[0]; ++d) {
		char dir[1100];
		if (!Xwau_FindDir(ctx->opt->xwau_root, dirs[d], dir, sizeof dir))
			continue;
		size_t count = 0;
		char** entries = ListDir(dir, true, &count);
		for (size_t i = 0; i < count; ++i) {
			const size_t len = strlen(entries[i]);
			char base[1100];
			if (len <= 4 || strcasecmp(entries[i] + len - 4, ".tie") != 0)
				continue;
			snprintf(base, sizeof base, "%s/%.*s", dirs[d], (int)(len - 4), entries[i]);
			flight_read_mission_resdata(ctx, &added, &added_count, base);
			flight_check_mission_scales(ctx, base);
		}
		FreeList(entries, count);
	}
	FlightDat* shared = (FlightDat*)calloc((size_t)(added_count + ctx->dat_count) + 1, sizeof *shared);
	int shared_count = 0;
	for (int m = 0; shared && m < added_count; ++m) {
		const int* list;
		const size_t n = XwauDat_ListGroups(added[m].dat, &list);
		int* groups = (int*)malloc((n ? n : 1) * sizeof *groups);
		int overlaps = 0;
		if (groups)
			memcpy(groups, list, n * sizeof *groups);
		for (size_t g = 0; groups && g < n && !overlaps; ++g) {
			overlaps = flight_others_have_group(ctx->dats, ctx->dat_count, added[m].dat, groups[g]) ||
					   flight_others_have_group(added, added_count, added[m].dat, groups[g]);
		}
		free(groups);
		FlightMissionArt* art =
			overlaps ? (FlightMissionArt*)realloc(ctx->mission_art, (size_t)(ctx->mission_art_count + 1) *
																		sizeof *ctx->mission_art)
					 : NULL;
		if (art) {
			ctx->mission_art = art;
			art = &ctx->mission_art[ctx->mission_art_count++];
			art->file = added[m];
			flight_art_name(added[m].name, art->name, sizeof art->name);
			ToolLog_Write(TOOL_LOG_DETAIL,
						  "xwau: %s replaces images of other files, so it gets its own mission art, "
						  "resdata/mission_art/%s",
						  added[m].name, art->name);
		} else if (overlaps) {
			XwauDat_Close(added[m].dat);
			ctx->stats->failures++;
		} else {
			shared[shared_count++] = added[m];
			ToolLog_Write(TOOL_LOG_DETAIL,
						  "xwau: %s has groups of its own, so it goes into the shared atlases",
						  added[m].name);
		}
	}
	if (shared) {
		memcpy(shared + shared_count, ctx->dats, (size_t)ctx->dat_count * sizeof *shared);
		free(ctx->dats);
		ctx->dats = shared;
		ctx->dat_count += shared_count;
	}
	free(added);
}

/* Opens the files of RESDATA.TXT in order, and the files that the missions
 * add (flight_open_mission_dats). */
static int flight_open_dats(FlightContext* ctx) {
	char list_path[1100];
	if (!Xwau_FindFile(ctx->opt->xwau_root, "RESDATA.TXT", list_path, sizeof list_path)) {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: no RESDATA.TXT in %s", ctx->opt->xwau_root);
		return 0;
	}
	FILE* fp = fopen(list_path, "r");
	if (!fp)
		return 0;
	char line[512];
	while (fgets(line, sizeof line, fp)) {
		char* end = line + strlen(line);
		while (end > line && isspace((unsigned char)end[-1]))
			*--end = '\0';
		if (line[0])
			flight_open_dat(ctx, line);
	}
	fclose(fp);
	flight_open_mission_dats(ctx);
	return ctx->dat_count > 0;
}

/* Reads one of the hook_hull_icon settings: hook_hull_icon.cfg wins over the
 * [hook_hull_icon] section of Hooks.ini, as in the hook. */
static int flight_hull_icon_setting(const FlightContext* ctx, const char* key, int fallback) {
	char path[1100], value[64];
	XwauLines lines = { 0 };
	if (Xwau_FindFile(ctx->opt->xwau_root, "hook_hull_icon.cfg", path, sizeof path))
		XwauLines_Read(path, "", XWAU_RULES_CPP, &lines);
	else if (Xwau_FindFile(ctx->opt->xwau_root, "Hooks.ini", path, sizeof path))
		XwauLines_Read(path, "hook_hull_icon", XWAU_RULES_CPP, &lines);
	XwauLines_Value(&lines, key, XWAU_RULES_CPP, value, sizeof value);
	XwauLines_Free(&lines);
	long long number;
	if (!value[0])
		return fallback;
	/* XWAU fails on a value that isn't a number. */
	if (!Xwau_StoiAuto(value, &number))
		return fallback;
	if (number <= 0) {
		ReportFatal(path, "%s = %s isn't above 0, and the import can't convert that scale", key, value);
		return fallback;
	}
	return (int)number;
}

/* Reads Resdata/BackdropScales.txt as XWAU's backdrop hook does: each line is
 * `group, scale` or `group, image, scale`, and the first entry for a key
 * wins. Missions can add their own scales; no XWAU mission does, and this
 * bake only writes the shared atlases. */
static void flight_read_backdrop_scales(FlightContext* ctx) {
	char path[1100];
	if (!Xwau_FindFile(ctx->opt->xwau_root, "Resdata/BackdropScales.txt", path, sizeof path))
		return;
	XwauLines lines = { 0 };
	XwauLines_Read(path, "", XWAU_RULES_CPP, &lines);
	for (size_t i = 0; i < lines.count; ++i) {
		XwauLines tokens = { 0 };
		long long values[3] = { 0, -1, 0 };
		int ok = Xwau_Tokenize(lines.items[i], XWAU_RULES_CPP, &tokens) && tokens.count >= 2;
		if (ok && tokens.count == 2) {
			ok = Xwau_Stoi(tokens.items[0], &values[0]) && Xwau_Stoi(tokens.items[1], &values[2]);
		} else if (ok) {
			ok = Xwau_Stoi(tokens.items[0], &values[0]) && Xwau_Stoi(tokens.items[1], &values[1]) &&
				 Xwau_Stoi(tokens.items[2], &values[2]);
		}
		XwauLines_Free(&tokens);
		/* XWAU skips or fails on a line that isn't 'group, scale' or
		   'group, image, scale'. */
		if (!ok)
			continue;
		int known = 0;
		for (int k = 0; k < ctx->scale_count && !known; ++k)
			known = ctx->scales[k].group == (int)values[0] && ctx->scales[k].image == (int)values[1];
		if (known)
			continue;
		FlightScale* grown =
			(FlightScale*)realloc(ctx->scales, (size_t)(ctx->scale_count + 1) * sizeof *grown);
		if (!grown)
			break;
		ctx->scales = grown;
		ctx->scales[ctx->scale_count++] = (FlightScale) { (int)values[0], (int)values[1], (int)values[2] };
	}
	XwauLines_Free(&lines);
}

/* Returns the `size` bytes of the executable at address `va`, or NULL when
 * no section holds them. */
static const uint8_t* flight_exe_at(const uint8_t* exe, size_t exe_size, uint32_t va, uint32_t size) {
	if (exe_size < 0x40 || exe[0] != 'M' || exe[1] != 'Z')
		return NULL;
	const uint32_t pe = (uint32_t)exe[0x3C] | (uint32_t)exe[0x3D] << 8 | (uint32_t)exe[0x3E] << 16 |
						(uint32_t)exe[0x3F] << 24;
	if ((size_t)pe + 24 > exe_size || memcmp(exe + pe, "PE\0\0", 4) != 0)
		return NULL;
	const uint16_t section_count = (uint16_t)(exe[pe + 6] | exe[pe + 7] << 8);
	const uint16_t optional_size = (uint16_t)(exe[pe + 20] | exe[pe + 21] << 8);
	const uint8_t* section = exe + pe + 24 + optional_size;
	if (va < FLIGHT_EXE_IMAGE_BASE)
		return NULL;
	const uint32_t rva = va - FLIGHT_EXE_IMAGE_BASE;
	for (uint16_t i = 0; i < section_count; ++i, section += 40) {
		if ((size_t)(section + 40 - exe) > exe_size)
			return NULL;
		uint32_t fields[4]; /* virtual size, virtual address, raw size, raw offset */
		for (int f = 0; f < 4; ++f) {
			const uint8_t* p = section + 8 + 4 * f;
			fields[f] = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
		}
		if (rva >= fields[1] && rva - fields[1] + size <= fields[2]) {
			const size_t offset = (size_t)fields[3] + (rva - fields[1]);
			return offset + size <= exe_size ? exe + offset : NULL;
		}
	}
	return NULL;
}

static void flight_add_backdrop(FlightContext* ctx, int group, int picks_frame) {
	for (int i = 0; i < ctx->backdrop_count; ++i) {
		if (ctx->backdrops[i].group == group) {
			ctx->backdrops[i].picks_frame |= picks_frame;
			return;
		}
	}
	FlightBackdrop* grown =
		(FlightBackdrop*)realloc(ctx->backdrops, (size_t)(ctx->backdrop_count + 1) * sizeof *grown);
	if (!grown)
		return;
	ctx->backdrops = grown;
	ctx->backdrops[ctx->backdrop_count++] = (FlightBackdrop) { group, picks_frame };
}

/* Reads the default backdrop scale and the backdrop groups from the XWAU
 * executable. Without them, every group keeps the stock default of 256 and
 * the scales of BackdropScales.txt apply to any group. */
static void flight_read_exe(FlightContext* ctx) {
	ctx->backdrop_scale = 256.0f;
	char path[1100];
	if (!Xwau_FindFile(ctx->opt->xwau_root, "XWINGALLIANCE.EXE", path, sizeof path)) {
		ToolLog_Write(TOOL_LOG_WARNING,
					  "xwau: no XWINGALLIANCE.EXE in %s. Backdrops get the stock scale of 256",
					  ctx->opt->xwau_root);
		return;
	}
	FILE* fp = fopen(path, "rb");
	uint8_t* exe = NULL;
	long size = -1;
	if (fp && fseek(fp, 0, SEEK_END) == 0 && (size = ftell(fp)) > 0 && fseek(fp, 0, SEEK_SET) == 0 &&
		(exe = (uint8_t*)malloc((size_t)size)) != NULL && fread(exe, 1, (size_t)size, fp) != (size_t)size) {
		free(exe);
		exe = NULL;
	}
	if (fp)
		fclose(fp);
	const uint8_t* scale = exe ? flight_exe_at(exe, (size_t)size, FLIGHT_EXE_BACKDROP_SCALE, 4) : NULL;
	const uint8_t* table =
		exe ? flight_exe_at(exe, (size_t)size, FLIGHT_EXE_BACKDROP_TABLE, 3 * FLIGHT_BACKDROP_COUNT) : NULL;
	float value = 0.0f;
	if (scale)
		memcpy(&value, scale, sizeof value);
	if (!scale || !table || !(value > 0.0f && value <= 65536.0f)) {
		ReportFatal(path, "isn't the expected game executable, so the import can't read its backdrop scale "
						  "and groups");
		free(exe);
		return;
	}
	ctx->backdrop_scale = value;
	for (int i = 0; i < FLIGHT_BACKDROP_COUNT; ++i) {
		const uint16_t type = (uint16_t)(table[3 * i] | table[3 * i + 1] << 8);
		const uint8_t flags = table[3 * i + 2];
		const uint8_t* entry =
			type != 0
				? flight_exe_at(exe, (size_t)size, FLIGHT_EXE_MODEL_TYPES + FLIGHT_EXE_MODEL_TYPE_SIZE * type,
								FLIGHT_EXE_MODEL_TYPE_SIZE)
				: NULL;
		if (!entry)
			continue;
		const int group =
			(int16_t)(entry[FLIGHT_EXE_MODEL_TYPE_GROUP] | entry[FLIGHT_EXE_MODEL_TYPE_GROUP + 1] << 8);
		if (group > 0)
			flight_add_backdrop(
				ctx, group, (flags & FLIGHT_BACKDROP_PICKS_FRAME) != 0 && group != FLIGHT_DEATH_STAR_GROUP);
	}
	for (int i = 0; i < FLIGHT_EXTRA_BACKDROP_COUNT; ++i)
		flight_add_backdrop(ctx, FLIGHT_EXTRA_BACKDROP_GROUP + i, 1);
	free(exe);
}

static const FlightBackdrop* flight_find_backdrop(const FlightContext* ctx, int group) {
	for (int i = 0; i < ctx->backdrop_count; ++i) {
		if (ctx->backdrops[i].group == group)
			return &ctx->backdrops[i];
	}
	return NULL;
}

/* Lists the DAT material files of Materials: dat-<group>.mat and
 * dat-<group>-<id>.mat. */
static void flight_list_materials(FlightContext* ctx) {
	char dir_path[1100];
	if (!Xwau_FindDir(ctx->opt->xwau_root, "Materials", dir_path, sizeof dir_path))
		return;
	DIR* dir = opendir(dir_path);
	if (!dir)
		return;
	struct dirent* entry;
	while ((entry = readdir(dir)) != NULL) {
		const char* name = entry->d_name;
		const size_t length = strlen(name);
		if (length < 9 || strncasecmp(name, "dat-", 4) != 0 || strcasecmp(name + length - 4, ".mat") != 0)
			continue;
		char* end;
		const long group = strtol(name + 4, &end, 10);
		long image = -1;
		if (end == name + 4)
			continue;
		if (*end == '-') {
			char* image_end;
			image = strtol(end + 1, &image_end, 10);
			if (image_end == end + 1)
				continue;
			end = image_end;
		}
		if (strcasecmp(end, ".mat") != 0)
			continue;
		FlightMaterialFile* grown =
			(FlightMaterialFile*)realloc(ctx->materials, (size_t)(ctx->material_count + 1) * sizeof *grown);
		if (!grown)
			break;
		ctx->materials = grown;
		FlightMaterialFile* file = &ctx->materials[ctx->material_count++];
		file->group = (int)group;
		file->image = (int)image;
		snprintf(file->path, sizeof file->path, "%s/%s", dir_path, name);
	}
	closedir(dir);
}

/* Whether a section header line such as "[Default]" names the Default
 * section. Its names are split on ',' without trimming, as in XWAU. */
static int flight_is_default_section(const char* line) {
	char names[512];
	snprintf(names, sizeof names, "%s", line + 1);
	char* close = strchr(names, ']');
	if (close)
		*close = '\0';
	for (char* name = strtok(names, ","); name; name = strtok(NULL, ",")) {
		if (strcasecmp(name, "Default") == 0)
			return 1;
	}
	return 0;
}

/* Reads a DAT material with the rules of XWAU's ddraw wrapper
 * (ReadMaterialLine, LoadSimpleFrames and LoadLightColor in Materials.cpp):
 * a comment starts with ';' or '#' in column 0, a section starts with '[' in
 * column 0, and a key line is "key = value". Only the [Default] section is
 * read: a DAT image has no section of its own. */
static int flight_read_material(const char* path, FlightMaterial* out) {
	memset(out, 0, sizeof *out);
	FILE* fp = fopen(path, "r");
	if (!fp)
		return 0;
	char line[1024];
	int in_default = 0;
	while (fgets(line, sizeof line, fp)) {
		if (line[0] == ';' || line[0] == '#')
			continue;
		if (line[0] == '[') {
			in_default = flight_is_default_section(line);
			continue;
		}
		char param[128], svalue[512];
		const char* equals = strchr(line, '=');
		if (!in_default || !equals || sscanf(line, "%127s = %511s", param, svalue) < 2)
			continue;
		if (strcasecmp(param, "ExplosionBlendMode") == 0) {
			out->blend_mode = (int)atof(svalue);
		} else if (strcasecmp(param, "Light") == 0) {
			/* XWAU ignores a Light without three numbers. */
			float rgb[3];
			if (sscanf(equals + 1, "%f, %f, %f", &rgb[0], &rgb[1], &rgb[2]) == 3) {
				out->has_light = 1;
				memcpy(out->light, rgb, sizeof rgb);
			}
		} else {
			for (int set = 0; set < FLIGHT_SET_COUNT; ++set) {
				if (strcasecmp(param, g_flightSetKeys[set]) != 0)
					continue;
				/* The value is "<path>.dat-<group>", up to the first comma; the
				   rest of the line isn't used. */
				char value[512], written[512];
				snprintf(value, sizeof value, "%s", equals + 1);
				char* comma = strchr(value, ',');
				if (comma)
					*comma = '\0';
				char* split = NULL;
				if (sscanf(value, "%511s", written) == 1) {
					for (char* c = written; *c && !split; ++c) {
						if (strncasecmp(c, ".dat-", 5) == 0)
							split = c;
					}
				}
				/* XWAU can't use a value that isn't <file>.dat-<group>. */
				char* group_end = NULL;
				const long group = split ? strtol(split + 5, &group_end, 10) : 0;
				if (!split || group_end == split + 5)
					break;
				split[4] = '\0';
				out->has_set[set] = 1;
				snprintf(out->set_dat[set], sizeof out->set_dat[set], "%s", written);
				out->set_group[set] = (int)group;
				break;
			}
		}
	}
	fclose(fp);
	return 1;
}

/* Reads each material file once. Many images share the same file. */
static void flight_read_materials(FlightContext* ctx) {
	for (int i = 0; i < ctx->material_count; ++i)
		ctx->materials[i].readable =
			flight_read_material(ctx->materials[i].path, &ctx->materials[i].material);
}

static const FlightMaterialFile* flight_find_material(const FlightContext* ctx, int group, int image) {
	for (int i = 0; i < ctx->material_count; ++i) {
		if (ctx->materials[i].group == group && ctx->materials[i].image == image)
			return &ctx->materials[i];
	}
	return NULL;
}

/* ---- sizes -------------------------------------------------------------- */

static int flight_is_baked_group(int group) {
	if (group >= 15000 && group <= 15999)
		return 0; /* frontend */
	if (group >= 20001 && group <= 20232)
		return 0; /* craft pictures, frontend */
	if (group == FLIGHT_FONT_GROUP)
		return 0;         /* font atlases instead */
	return group >= 1000; /* below: BLASTMARKS.DAT's animations, which the effect libraries import */
}

static int flight_is_planet_group(int group) { return group >= 6000 && group <= 6999; }

/* Counts the [Default] keys of the DAT materials of the baked groups that
 * this bake doesn't convert. The lines are read as flight_read_material
 * reads them. The effect libraries read the animation keys (such as
 * frame_rand) of the image materials. */
static void flight_check_material_keys(const FlightContext* ctx) {
	for (int m = 0; m < ctx->material_count; ++m) {
		const FlightMaterialFile* file = &ctx->materials[m];
		if (!flight_is_baked_group(file->group))
			continue;
		const int explosion = file->image < 0 && file->group >= FLIGHT_FIRST_EXPLOSION_GROUP &&
							  file->group <= FLIGHT_LAST_EXPLOSION_GROUP;
		FILE* fp = fopen(file->path, "r");
		if (!fp)
			continue;
		char line[1024];
		int in_default = 0;
		while (fgets(line, sizeof line, fp)) {
			if (line[0] == ';' || line[0] == '#')
				continue;
			if (line[0] == '[') {
				in_default = flight_is_default_section(line);
				continue;
			}
			char param[128], svalue[512], lower[128];
			if (!in_default || !strchr(line, '=') || sscanf(line, "%127s = %511s", param, svalue) < 2)
				continue;
			snprintf(lower, sizeof lower, "%s", param);
			for (char* c = lower; *c; ++c)
				*c = (char)tolower((unsigned char)*c);
			int known = strcasecmp(param, "Light") == 0 ||
						(strcasecmp(param, "ExplosionBlendMode") == 0 && (explosion || atof(svalue) == 0.0));
			for (int set = 0; set < FLIGHT_SET_COUNT && !known; ++set)
				known = explosion && strcasecmp(param, g_flightSetKeys[set]) == 0;
			if (!known && file->image >= 0 && (strstr(lower, "_rand") || strstr(lower, "_seq")))
				known = 1;
			if (!known) {
				ReportUnsupported("the DAT .mat key %s", param);
				break;
			}
		}
		fclose(fp);
	}
}

/* The scale, where 256 means 1.0, at which XWAU draws the image at
 * `position` in `group`. */
static double flight_scale(const FlightContext* ctx, int group, int position) {
	if (group == FLIGHT_HULL_ICON_GROUP)
		return ctx->hull_icon_scale / FLIGHT_HULL_ICON_HUD_SCALE;
	if (group == FLIGHT_MAP_ICON_GROUP)
		return ctx->map_icon_scale;
	/* The beam copies the scale of the Death Star backdrop. */
	if (group == FLIGHT_DEATH_STAR_BEAM_GROUP)
		return flight_scale(ctx, FLIGHT_DEATH_STAR_GROUP, -1);
	if (ctx->backdrop_count > 0) {
		const FlightBackdrop* backdrop = flight_find_backdrop(ctx, group);
		if (!backdrop)
			return 256;
		/* The hook looks for the image `frame - 1`. A backdrop that doesn't
		   pick its frame has frame 0, so only the group's scale applies. */
		if (!backdrop->picks_frame)
			position = -1;
	}
	/* XWAU's backdrop hook looks for the image first, then the group. */
	for (int i = 0; i < ctx->scale_count; ++i) {
		if (ctx->scales[i].group == group && ctx->scales[i].image == position)
			return ctx->scales[i].scale;
	}
	for (int i = 0; i < ctx->scale_count; ++i) {
		if (ctx->scales[i].group == group && ctx->scales[i].image == -1)
			return ctx->scales[i].scale;
	}
	return ctx->backdrop_scale;
}

/* XWAU's tools store an offset that isn't whole as 8000 + 10 * value. */
static double flight_offset(int32_t value) { return value > 8000 ? (value - 8000) / 10.0 : (double)value; }

static int flight_round(double value) { return (int)floor(value + 0.5); }

/* ---- atlases ------------------------------------------------------------ */

static void flight_free_frames(BakeFrame* frames, int count) {
	for (int i = 0; i < count; ++i)
		free(frames[i].rgba);
	free(frames);
}

/* Packs `frames` and writes <atlas_dir>/<base>.yaml with its pages. */
static int flight_write_atlas(FlightContext* ctx, const char* base, const BakeFrame* frames, int count,
							  const BakeAtlasHeader* header) {
	const int ok =
		BakeSprites_PackAndWriteAtlas(ctx->opt->sprites, ctx->atlas_dir, base, header, frames, count);
	if (ok) {
		ctx->stats->atlases++;
		ctx->stats->images += count;
	}
	return ok;
}

/* The images of `group`: each id from the first file listed that has it,
 * sorted by id, as the game loads a group (SpriteResource_LoadGroup). */
static int flight_compare_images(const void* lhs, const void* rhs) {
	const int a = ((const FlightImage*)lhs)->id;
	const int b = ((const FlightImage*)rhs)->id;
	return (a > b) - (a < b);
}

static FlightImage* flight_group_images(const FlightContext* ctx, int group, int* out_count) {
	FlightImage* images = NULL;
	int count = 0;
	for (int f = 0; f < ctx->dat_count; ++f) {
		const int* ids;
		const size_t n = XwauDat_ListGroup(ctx->dats[f].dat, group, &ids);
		for (size_t i = 0; i < n; ++i) {
			int known = 0;
			for (int k = 0; k < count && !known; ++k)
				known = images[k].id == ids[i];
			if (known)
				continue;
			FlightImage* grown = (FlightImage*)realloc(images, (size_t)(count + 1) * sizeof *grown);
			if (!grown) {
				free(images);
				*out_count = 0;
				return NULL;
			}
			images = grown;
			images[count++] = (FlightImage) { ids[i], f };
		}
	}
	if (count > 1)
		qsort(images, (size_t)count, sizeof *images, flight_compare_images);
	*out_count = count;
	return images;
}

/* Scales `frame` down to at most `max_width` wide and `max_height` high,
 * keeping its proportions; 0 doesn't limit that side. Its classic size
 * doesn't change. */
static int flight_fit(BakeFrame* frame, int max_width, int max_height) {
	double scale = 1.0;
	if (max_width > 0 && frame->w > max_width)
		scale = (double)max_width / frame->w;
	if (max_height > 0 && frame->h * scale > max_height)
		scale = (double)max_height / frame->h;
	if (scale >= 1.0)
		return 1;
	int w = (int)floor(frame->w * scale), h = (int)floor(frame->h * scale);
	w = w < 1 ? 1 : w;
	h = h < 1 ? 1 : h;
	uint8_t* smaller = Aeron_ImageResizeSrgbRgba8(frame->rgba, frame->w, frame->h, w, h);
	if (!smaller)
		return 0;
	free(frame->rgba);
	frame->rgba = smaller;
	frame->w = w;
	frame->h = h;
	return 1;
}

static int flight_compare_ints(const void* lhs, const void* rhs) {
	const int a = *(const int*)lhs;
	const int b = *(const int*)rhs;
	return (a > b) - (a < b);
}

/* Returns whether the stock effects animate `group`. */
static int flight_is_animated(const FlightContext* ctx, int group) {
	const int count = ctx->opt->animated_group_count;
	return count > 0 && bsearch(&group, ctx->opt->animated_groups, (size_t)count, sizeof group,
								flight_compare_ints) != NULL;
}

/* Returns whether a mission's own art has `group`. Such a group gets no
 * flipbook: in that mission, the flipbook of the shared images would show
 * instead of the mission's images. */
static int flight_mission_art_has(const FlightContext* ctx, int group) {
	const int* images;
	for (int k = 0; k < ctx->mission_art_count; ++k) {
		if (XwauDat_ListGroup(ctx->mission_art[k].file.dat, group, &images) > 0)
			return 1;
	}
	return 0;
}

/* Bakes a flipbook of each alternative set of an explosion group's material.
 * A set's images keep their order in the DAT file, because XWAU finds a
 * frame's image by its position. XWAU draws a set's image i in place of the
 * group's image i, so it gets that image's size (`own[i]`). XWAU never shows
 * a set's images past the group's count, so the set is cut to it. */
static void flight_bake_set_flipbooks(FlightContext* ctx, ImportFlipbookGroup* baked, const BakeFrame* own,
									  int own_count) {
	const int group = baked->group;
	const FlightMaterialFile* file = flight_find_material(ctx, group, -1);
	if (!file || !file->readable)
		return;
	const FlightMaterial material = file->material;
	int any = 0;
	for (int set = 0; set < FLIGHT_SET_COUNT; ++set)
		any |= material.has_set[set];
	if (!any)
		return;
	/* A blend mode other than 0 uses XWAU's procedural explosions, which
	   OpenXWA doesn't have. */
	if (material.blend_mode != 0) {
		ReportUnsupported("XWAU's procedural explosions (ExplosionBlendMode)");
		return;
	}
	for (int set = 0; set < FLIGHT_SET_COUNT && ctx->stats->failures == 0; ++set) {
		if (!material.has_set[set])
			continue;
		char path[1100], error[256];
		XwauDat* dat = NULL;
		if (!Xwau_FindFile(ctx->opt->xwau_root, material.set_dat[set], path, sizeof path) ||
			!(dat = XwauDat_Open(path, error, sizeof error))) {
			ToolLog_Write(TOOL_LOG_ERROR, "xwau: %s: %s: %s can't be read", file->path, g_flightSetKeys[set],
						  material.set_dat[set]);
			ctx->stats->failures++;
			continue;
		}
		const int* listed;
		const int listed_count = (int)XwauDat_ListGroup(dat, material.set_group[set], &listed);
		const int count = listed_count < own_count ? listed_count : own_count;
		XwauDatImage* images = (XwauDatImage*)calloc(count > 0 ? (size_t)count : 1, sizeof *images);
		ImportFlipbookPicture* pictures =
			(ImportFlipbookPicture*)calloc(count > 0 ? (size_t)count : 1, sizeof *pictures);
		int ok = count > 0 && images && pictures;
		for (int i = 0; ok && i < count; ++i) {
			ok = XwauDat_LoadImageFrom(dat, material.set_group[set], listed[i], &images[i], error,
									   sizeof error);
			if (!ok) {
				ToolLog_Write(TOOL_LOG_ERROR, "xwau: %s: %s", path, error);
				break;
			}
			pictures[i] = (ImportFlipbookPicture) { images[i].rgba, (int)images[i].width,
													(int)images[i].height, own[i].w, own[i].h };
		}
		char name[64], comment[256];
		snprintf(name, sizeof name, "group_%d_%s", group, g_flightSetNames[set]);
		snprintf(comment, sizeof comment,
				 "%s: the %s set of image group %d (%s), as a flat flipbook written by the OpenXWA mod "
				 "importer",
				 name, g_flightSetNames[set], group, g_flightSetKeys[set]);
		if (ok && ImportFlipbooks_Bake(ctx->flipbook_dir, name, comment, pictures, count, ctx->opt->threads,
									   NULL, NULL)) {
			ctx->stats->flipbooks++;
			snprintf(baked->names[baked->count++], sizeof baked->names[0], "%s", name);
		} else {
			ToolLog_Write(TOOL_LOG_ERROR, "xwau: group %d: the %s set failed", group, g_flightSetNames[set]);
			ctx->stats->failures++;
		}
		for (int i = 0; images && i < count; ++i)
			XwauDat_FreeImage(&images[i]);
		free(images);
		free(pictures);
		XwauDat_Close(dat);
	}
}

/* Returns how many flipbooks `group` gets, each about the size of the group:
 * one if the stock effects animate it, plus one per alternative set for an
 * explosion group. The progress bar gives the group a larger share for
 * them. */
static int flight_flipbook_count(const FlightContext* ctx, int group) {
	if (!flight_is_animated(ctx, group) || flight_mission_art_has(ctx, group))
		return 0;
	int count = 1;
	const FlightMaterialFile* file = flight_find_material(ctx, group, -1);
	if (group >= FLIGHT_FIRST_EXPLOSION_GROUP && group <= FLIGHT_LAST_EXPLOSION_GROUP && file &&
		file->readable && file->material.blend_mode == 0) {
		for (int set = 0; set < FLIGHT_SET_COUNT; ++set)
			count += file->material.has_set[set];
	}
	return count;
}

/* Bakes the flipbooks of a group that the stock effects animate: one from
 * its `frames`, and for an explosion group, one from each alternative set.
 * Returns 0 after a failure. */
static int flight_bake_flipbooks(FlightContext* ctx, int group, const BakeFrame* frames, int count) {
	ImportFlipbookPicture* pictures = (ImportFlipbookPicture*)calloc((size_t)count, sizeof *pictures);
	if (!pictures)
		return 0;
	for (int i = 0; i < count; ++i)
		pictures[i] =
			(ImportFlipbookPicture) { frames[i].rgba, frames[i].w, frames[i].h, frames[i].w, frames[i].h };
	char name[64], comment[160];
	int width = 0, box_px = 0;
	snprintf(name, sizeof name, "group_%d", group);
	snprintf(comment, sizeof comment,
			 "%s: image group %d, as a flat flipbook written by the OpenXWA mod importer", name, group);
	const int ok = ImportFlipbooks_Bake(ctx->flipbook_dir, name, comment, pictures, count, ctx->opt->threads,
										&width, &box_px);
	free(pictures);
	BakeXwauFlightStats* stats = ctx->stats;
	ImportFlipbookGroup* grown =
		ok ? (ImportFlipbookGroup*)realloc(stats->flipbook_groups,
										   (size_t)(stats->flipbook_group_count + 1) * sizeof *grown)
		   : NULL;
	if (!grown)
		return 0;
	stats->flipbook_groups = grown;
	ImportFlipbookGroup* baked = &grown[stats->flipbook_group_count++];
	memset(baked, 0, sizeof *baked);
	baked->group = group;
	baked->images = count;
	baked->width = width;
	baked->box_px = box_px;
	snprintf(baked->names[baked->count++], sizeof baked->names[0], "%s", name);
	stats->flipbooks++;
	if (group >= FLIGHT_FIRST_EXPLOSION_GROUP && group <= FLIGHT_LAST_EXPLOSION_GROUP)
		flight_bake_set_flipbooks(ctx, baked, frames, count);
	return stats->failures == 0;
}

/* The `light` colour of an image: its own material, else its group's. */
static void flight_image_light(const FlightContext* ctx, int group, int id, BakeFrame* frame) {
	const FlightMaterialFile* file = flight_find_material(ctx, group, id);
	if (!file)
		file = flight_find_material(ctx, group, -1);
	if (file && file->readable && file->material.has_light) {
		frame->has_light = 1;
		memcpy(frame->light, file->material.light, sizeof frame->light);
	}
}

/* An image of a group, decoded by one of the decode threads. */
typedef struct FlightDecoded {
	XwauDatImageInfo info;
	XwauDatImage image;
	int ok; /* 0: `error` says why */
	char error[256];
} FlightDecoded;

typedef struct FlightDecode {
	const FlightContext* ctx;
	int group;
	const FlightImage* images;
	FlightDecoded* decoded;
} FlightDecode;

/* The DAT files are in memory and are only read, so their images can be
   decoded on several threads. */
static void flight_decode_task(void* context, int index) {
	const FlightDecode* decode = (const FlightDecode*)context;
	const XwauDat* dat = decode->ctx->dats[decode->images[index].dat].dat;
	FlightDecoded* out = &decode->decoded[index];
	out->ok = XwauDat_GetImageInfo(dat, decode->group, decode->images[index].id, &out->info) &&
			  XwauDat_LoadImageFrom(dat, decode->group, decode->images[index].id, &out->image, out->error,
									sizeof out->error);
}

static void flight_bake_group(FlightContext* ctx, int group) {
	int count = 0;
	FlightImage* images = flight_group_images(ctx, group, &count);
	if (count == 0) {
		free(images);
		return;
	}
	/* A group that the stock effects animate gets flipbooks in the shared
	   art, not in a mission's art. It gets no atlas if only the effects show
	   it. */
	const int flipbooks =
		!ctx->art_name && count > 1 && flight_is_animated(ctx, group) && !flight_mission_art_has(ctx, group);
	const int atlas = !flipbooks || !ImportFlipbooks_OnlyEffectsShow(group);
	const BakeAtlasHeader header = { .game_geometry = 1, .game_units = 1 };

	BakeFrame* frames = (BakeFrame*)calloc((size_t)count, sizeof *frames);
	const int threads = ctx->opt->threads > 1 ? ctx->opt->threads : 1;
	FlightDecode decode = { ctx, group, images,
							(FlightDecoded*)calloc((size_t)count, sizeof *decode.decoded) };
	int ok = frames != NULL && decode.decoded != NULL;
	int resized = 0;
	int fitted = 0;
	if (ok)
		envmap_parallel_for(count, threads, flight_decode_task, &decode);
	for (int i = 0; ok && i < count; ++i) {
		FlightDecoded* decoded = &decode.decoded[i];
		ok = decoded->ok;
		if (!ok) {
			ToolLog_Write(TOOL_LOG_ERROR, "xwau: %s: group %d image %d can't be decoded: %s",
						  ctx->dats[images[i].dat].name, group, images[i].id, decoded->error);
			break;
		}
		const XwauDatImageInfo info = decoded->info;
		const XwauDatImage image = decoded->image;
		decoded->image.rgba = NULL;
		BakeFrame* frame = &frames[i];
		const double scale = flight_scale(ctx, group, i) / 256.0;
		frame->rgba = image.rgba;
		frame->w = (int)image.width;
		frame->h = (int)image.height;
		const int width = flight_round(image.width * scale);
		const int height = flight_round(image.height * scale);
		frame->size[0] = width < 1 ? 1 : width;
		frame->size[1] = height < 1 ? 1 : height;
		frame->offset[0] = flight_round(flight_offset(info.offset_x) * scale);
		frame->offset[1] = flight_round(flight_offset(info.offset_y) * scale);
		frame->has_id = 1;
		frame->id = images[i].id;
		flight_image_light(ctx, group, images[i].id, frame);
		if (flight_is_planet_group(group) && ctx->opt->planet_max > 0 && frame->w > ctx->opt->planet_max) {
			ok = flight_fit(frame, ctx->opt->planet_max, 0);
			resized++;
		}
		/* An image too large even for a page of its own is scaled down to fit.
		   TFTC's 8912-pixel galaxy and nebula backdrops fit, so they each get a
		   page of their own. */
		if (ok && (frame->w > FLIGHT_MAX_IMAGE || frame->h > FLIGHT_MAX_IMAGE)) {
			ok = flight_fit(frame, FLIGHT_MAX_IMAGE, FLIGHT_MAX_IMAGE);
			fitted++;
		}
	}
	char base[64];
	snprintf(base, sizeof base, "group_%d", group);
	if (ok && flipbooks)
		ok = flight_bake_flipbooks(ctx, group, frames, count);
	if (ok && atlas)
		ok = flight_write_atlas(ctx, base, frames, count, &header);
	if (ok) {
		ToolLog_Write(TOOL_LOG_DETAIL, "resdata %s%sgroup %d: %d images%s%s%s",
					  ctx->art_name ? ctx->art_name : "", ctx->art_name ? " " : "", group, count,
					  atlas ? "" : ", in flipbooks only", resized ? ", planets shrunk" : "",
					  fitted ? ", scaled down to fit an atlas page" : "");
	} else {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: group %d failed", group);
		ctx->stats->failures++;
	}
	flight_free_frames(frames, frames ? count : 0);
	for (int i = 0; decode.decoded && i < count; ++i)
		XwauDat_FreeImage(&decode.decoded[i].image);
	free(decode.decoded);
	free(images);
}

/* Converts each group of a DAT's mission art into resdata/mission_art/<name>/.
 * A group is built from the DAT, then the other files, with the first image
 * winning, as in XWAU, so it also holds the images that the DAT doesn't
 * replace. */
static void flight_bake_mission_art(FlightContext* ctx, const FlightMissionArt* art) {
	const int* list;
	const size_t n = XwauDat_ListGroups(art->file.dat, &list);
	int* groups = (int*)malloc((n ? n : 1) * sizeof *groups);
	FlightDat* dats = (FlightDat*)calloc((size_t)ctx->dat_count + 1, sizeof *dats);
	if (!groups || !dats) {
		free(groups);
		free(dats);
		ctx->stats->failures++;
		return;
	}
	memcpy(groups, list, n * sizeof *groups);
	dats[0] = art->file;
	memcpy(dats + 1, ctx->dats, (size_t)ctx->dat_count * sizeof *dats);
	FlightDat* const normal = ctx->dats;
	const int normal_count = ctx->dat_count;
	char normal_dir[sizeof ctx->atlas_dir];
	memcpy(normal_dir, ctx->atlas_dir, sizeof normal_dir);
	ctx->dats = dats;
	ctx->dat_count = normal_count + 1;
	ctx->art_name = art->name;
	snprintf(ctx->atlas_dir, sizeof ctx->atlas_dir, "%s/resdata/mission_art/%s", ctx->opt->sprites->out_root,
			 art->name);
	int baked = 0;
	for (size_t g = 0; g < n && ctx->stats->failures == 0; ++g) {
		if (!flight_is_baked_group(groups[g]) ||
			(ctx->opt->sprites->group_filter >= 0 && groups[g] != ctx->opt->sprites->group_filter))
			continue;
		flight_bake_group(ctx, groups[g]);
		baked++;
	}
	ctx->dats = normal;
	ctx->dat_count = normal_count;
	ctx->art_name = NULL;
	memcpy(ctx->atlas_dir, normal_dir, sizeof normal_dir);
	if (baked)
		ctx->stats->mission_art++;
	free(dats);
	free(groups);
}

/* XWAU's flight font: the font tiers that flight/fonts holds, built from
 * group 16000 as the stock flight-fonts bake does. */
static void flight_bake_fonts(FlightContext* ctx) {
	int count = 0;
	FlightImage* images = flight_group_images(ctx, FLIGHT_FONT_GROUP, &count);
	if (count == 0) {
		free(images);
		return;
	}
	Xwa2dFrameSet set = { 0 };
	set.frames = (Xwa2dFrame*)calloc((size_t)count, sizeof *set.frames);
	int ok = set.frames != NULL;
	char error[256];
	for (int i = 0; ok && i < count; ++i) {
		const XwauDat* dat = ctx->dats[images[i].dat].dat;
		XwauDatImageInfo info;
		XwauDatImage image;
		ok = XwauDat_GetImageInfo(dat, FLIGHT_FONT_GROUP, images[i].id, &info) &&
			 XwauDat_LoadImageFrom(dat, FLIGHT_FONT_GROUP, images[i].id, &image, error, sizeof error);
		if (!ok)
			break;
		Xwa2dFrame* frame = &set.frames[set.count++];
		frame->rgba = image.rgba;
		frame->width = (int)image.width;
		frame->height = (int)image.height;
		frame->frame_index = i;
		frame->sprite_id = images[i].id;
		frame->anchor_x = info.offset_x;
		frame->anchor_y = info.offset_y;
	}
	if (ok) {
		const BakeSpriteOptions* sprites = ctx->opt->sprites;
		/* The stock flight-fonts bake's 4x scale, which the HD HUD's font
		   atlases expect. */
		const BakeFlightFontsOptions font_options = {
			.out_root = sprites->out_root,
			.scale = 4,
			.zstd = sprites->zstd,
			.bc7_quality = sprites->bc7_quality,
		};
		ctx->stats->font_tiers = BakeFlightFonts_WriteTiers(&font_options, &set);
	}
	if (!ok || ctx->stats->font_tiers != 3) {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: the flight font failed%s%s", ok ? "" : ": ", ok ? "" : error);
		ctx->stats->failures++;
	}
	Xwa2dFrameSet_Free(&set);
	free(images);
}

/* The TrueType font files of the font families that XWAU's ddraw can name
 * in TextFontFamily. The ddraw asks Windows for the family at the normal
 * weight. Verdana can't be redistributed, so it becomes DejaVu Sans, an open
 * font that OpenXWA ships and whose widths are close to Verdana's. */
static const struct {
	const char* family;
	const char* file;
} g_flightFontFiles[] = {
	{ "Verdana", "DejaVuSans.ttf" },
};

/* Reads the text settings of DDraw.cfg as XWAU's ddraw does (config.cpp):
 * lines starting with '#', ';' or "//" are comments, the name is the text
 * before the first '=' without its spaces, and the last line with a name
 * wins. Settings that the file doesn't set keep the ddraw's defaults. */
static void flight_read_ddraw_text(const FlightContext* ctx, int* enabled, char* family, size_t family_size,
								   int* width_delta) {
	char path[1100], line[512];
	*enabled = 1;
	snprintf(family, family_size, "Verdana");
	*width_delta = 0;
	FILE* f = Xwau_FindFile(ctx->opt->xwau_root, "DDraw.cfg", path, sizeof path) ? fopen(path, "r") : NULL;
	while (f && fgets(line, sizeof line, f)) {
		char name[128];
		size_t length = 0;
		const char* equals = strchr(line, '=');
		if (line[0] == '#' || line[0] == ';' || (line[0] == '/' && line[1] == '/') || !equals)
			continue;
		for (const char* c = line; c < equals && length + 1 < sizeof name; ++c) {
			if (!isspace((unsigned char)*c))
				name[length++] = *c;
		}
		name[length] = '\0';
		const char* value = equals + 1;
		while (isspace((unsigned char)*value))
			++value;
		size_t value_length = strlen(value);
		while (value_length > 0 && isspace((unsigned char)value[value_length - 1]))
			--value_length;
		if (!length || !value_length)
			continue;
		if (strcmp(name, "Text2DRendererEnabled") == 0)
			*enabled = atoi(value) != 0;
		else if (strcmp(name, "TextFontFamily") == 0)
			snprintf(family, family_size, "%.*s", (int)value_length, value);
		else if (strcmp(name, "TextWidthDelta") == 0)
			*width_delta = atoi(value);
	}
	if (f)
		fclose(f);
}

/* Writes flight/fonts/fonts.yaml for the TrueType font that XWAU's ddraw
 * draws flight text with. The game lays out the text with the font's
 * widths, as with XWAU's ddraw, so the file sets `metrics: font`. */
static void flight_write_fonts_yaml(FlightContext* ctx) {
	int enabled, width_delta;
	char family[128], dir[1100], path[1200];
	const char* file = NULL;
	flight_read_ddraw_text(ctx, &enabled, family, sizeof family, &width_delta);
	if (!enabled)
		return;
	for (size_t i = 0; i < sizeof g_flightFontFiles / sizeof g_flightFontFiles[0]; ++i) {
		if (strcasecmp(family, g_flightFontFiles[i].family) == 0)
			file = g_flightFontFiles[i].file;
	}
	if (!file) {
		ReportUnsupported("the DDraw.cfg key TextFontFamily with an unknown font");
		return;
	}
	/* The flight text uses the font's own widths. */
	if (width_delta != 0)
		ReportUnsupported("the DDraw.cfg key TextWidthDelta");
	snprintf(dir, sizeof dir, "%s/flight/fonts", ctx->opt->sprites->out_root);
	BakeSprites_MakeDirs(dir);
	snprintf(path, sizeof path, "%s/fonts.yaml", dir);
	FILE* f = fopen(path, "w");
	if (!f) {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: %s can't be written", path);
		ctx->stats->failures++;
		return;
	}
	fprintf(f,
			"# Made by the OpenXWA mod importer.\n"
			"default: {file: %s, metrics: font}\n",
			file);
	fclose(f);
}

int BakeXwau_RunFlight(const BakeXwauFlightOptions* opt, BakeXwauFlightStats* stats) {
	memset(stats, 0, sizeof *stats);
	FlightContext ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.opt = opt;
	ctx.stats = stats;
	snprintf(ctx.atlas_dir, sizeof ctx.atlas_dir, "%s/resdata/atlas", opt->sprites->out_root);
	snprintf(ctx.flipbook_dir, sizeof ctx.flipbook_dir, "%s/flight/effects/flipbooks",
			 opt->sprites->out_root);
	if (opt->animated_group_count > 0 && !BakeSprites_MakeDirs(ctx.flipbook_dir)) {
		ToolLog_Write(TOOL_LOG_ERROR, "xwau: the folder %s can't be created", ctx.flipbook_dir);
		stats->failures++;
		return 0;
	}
	if (!flight_open_dats(&ctx)) {
		stats->failures++;
		return 0;
	}
	ctx.hull_icon_scale = flight_hull_icon_setting(&ctx, "HullIconScale", 256);
	ctx.map_icon_scale = flight_hull_icon_setting(&ctx, "MapIconScale", 256);
	flight_read_backdrop_scales(&ctx);
	flight_read_exe(&ctx);
	flight_list_materials(&ctx);
	flight_read_materials(&ctx);
	flight_check_material_keys(&ctx);
	ToolLog_Write(
		TOOL_LOG_DETAIL,
		"xwau: %d DAT files, %d backdrop scales, default backdrop scale %g for %d backdrop groups, %d DAT "
		"materials, hull icon scale %d, map icon scale %d",
		ctx.dat_count, ctx.scale_count, (double)ctx.backdrop_scale, ctx.backdrop_count, ctx.material_count,
		ctx.hull_icon_scale, ctx.map_icon_scale);

	int* groups = NULL;
	int group_count = 0;
	for (int f = 0; f < ctx.dat_count; ++f) {
		const int* list;
		const size_t n = XwauDat_ListGroups(ctx.dats[f].dat, &list);
		for (size_t g = 0; g < n; ++g) {
			int known = 0;
			for (int k = 0; k < group_count && !known; ++k)
				known = groups[k] == list[g];
			if (known || !flight_is_baked_group(list[g]))
				continue;
			if (opt->sprites->group_filter >= 0 && list[g] != opt->sprites->group_filter)
				continue;
			int* grown = (int*)realloc(groups, (size_t)(group_count + 1) * sizeof *grown);
			if (!grown)
				break;
			groups = grown;
			groups[group_count++] = list[g];
		}
	}
	if (group_count > 1)
		qsort(groups, (size_t)group_count, sizeof *groups, flight_compare_ints);
	/* Each group's share of the progress is its pixel count, increased for
	   its flipbooks. A few groups, such as the planets, are much larger than the
	   others. */
	uint64_t* group_pixels = (uint64_t*)calloc((size_t)group_count + 1, sizeof *group_pixels);
	uint64_t total_pixels = 0, done_pixels = 0;
	for (int g = 0; group_pixels && g < group_count; ++g) {
		for (int f = 0; f < ctx.dat_count; ++f)
			group_pixels[g] += XwauDat_GroupPixels(ctx.dats[f].dat, groups[g]);
		group_pixels[g] *= 1 + FLIGHT_FLIPBOOK_COST * (uint64_t)flight_flipbook_count(&ctx, groups[g]);
		total_pixels += group_pixels[g];
	}
	/* The bake stops at the first failure, including an image that failed in
	   the encode queue. */
	for (int g = 0; g < group_count && stats->failures == 0 && BakeSprites_QueueFailures() == 0; ++g) {
		flight_bake_group(&ctx, groups[g]);
		if (opt->progress && group_pixels && total_pixels) {
			done_pixels += group_pixels[g];
			opt->progress(opt->progress_user, (int)(done_pixels * 1000 / total_pixels));
		}
	}
	free(group_pixels);
	for (int k = 0; k < ctx.mission_art_count && stats->failures == 0 && BakeSprites_QueueFailures() == 0;
		 ++k)
		flight_bake_mission_art(&ctx, &ctx.mission_art[k]);
	if (stats->failures == 0 && BakeSprites_QueueFailures() == 0 &&
		(opt->sprites->group_filter < 0 || opt->sprites->group_filter == FLIGHT_FONT_GROUP)) {
		flight_bake_fonts(&ctx);
		flight_write_fonts_yaml(&ctx);
	}

	free(groups);
	for (int f = 0; f < ctx.dat_count; ++f)
		XwauDat_Close(ctx.dats[f].dat);
	for (int k = 0; k < ctx.mission_art_count; ++k)
		XwauDat_Close(ctx.mission_art[k].file.dat);
	free(ctx.dats);
	free(ctx.mission_art);
	free(ctx.scales);
	free(ctx.backdrops);
	free(ctx.materials);
	return stats->failures == 0;
}
