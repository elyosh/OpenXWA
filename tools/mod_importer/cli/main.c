/*
 * xwa_mod_import imports an XWA Upgrade installation, such as XWAU or a TFTC
 * release, into an OpenXWA mod folder. It runs the same import as the Mods
 * tab of OpenXWA's options window. The tools package ships it. It reads
 * OpenXWA's resources from the resources folder beside it.
 *
 * Usage:
 *   xwa_mod_import --source DIR --mod DIR [--game DIR] [--name TEXT]
 *                  [--authoring DIR] [--replace] [--previous DIR]
 *                  [--details] [--skip-cockpit-light] [--skip-interior-light]
 *                  [--skip-ship-light] [--skip-texture-restore] [--jobs N]
 *                  [--zstd-level N]
 *                  [--light-url URL] [--no-light-download]
 *                  [--textures-url URL] [--no-textures-download]
 *                  [--only KEY]...
 *   xwa_mod_import --export-light DIR --mod DIR [--details] [--only KEY]...
 *   xwa_mod_import --export-textures DIR --mod DIR [--details]
 *
 * The second form runs no import. It writes the light packs of the mod in
 * --mod, which an import made, into DIR, to publish them: one file per
 * light bake, and a list of them (light_export.c). It keeps the
 * packs that DIR already has. With --only, it writes the packs of these
 * models and no list. The exit code is 1 when a pack couldn't be written.
 *
 * The third form runs no import either. It adds the corrections for the 8-bit
 * textures of the mod in --mod to the set in DIR, to publish them
 * (restored_export.c). The log says which files to upload.
 *
 *   --source DIR     the installation
 *   --mod DIR        the mod folder. If it isn't empty, it must hold a mod
 *                    made by the importer, and --replace must be given
 *   --game DIR       the original game's data folder (default: paths.game_data
 *                    in OpenXWA's config.yaml)
 *   --name TEXT      the mod's name (default: the installation's own name)
 *   --authoring DIR  keep the glTF models and the effect library sources in
 *                    DIR, and cook the mod from them. Entries edited there
 *                    since the last import are kept
 *   --replace        replace the mod in the mod folder. The slow steps
 *                    reuse its files when their inputs haven't changed
 *   --previous DIR   an earlier import of the mod in another folder. The
 *                    slow steps reuse its files when their inputs haven't
 *                    changed. The Mods tab does this when it imports a mod
 *                    that is in use into a staging folder
 *   --details        also log the details of the work, such as a line for
 *                    each converted model
 *   --skip-cockpit-light
 *                    don't bake the light from the screens and lamps in
 *                    cockpits and gunner seats. This is the slowest part of
 *                    the import
 *   --skip-interior-light
 *                    don't bake the light that the lit surfaces of the
 *                    hangars and the tunnels cast inside them
 *   --skip-ship-light
 *                    don't bake the light that the lit surfaces of the
 *                    ships cast on their hulls, nor their sky occlusion
 *   --skip-texture-restore
 *                    keep the original colors of the models' 8-bit
 *                    textures, with their banding and dithering
 *   --light-url URL  where the light packs are: a server address that starts
 *                    with https://, or a folder that --export-light made. A
 *                    model that has its pack there gets the pack's light
 *                    and isn't baked (default: mod_import.baked_light_url
 *                    in the shipped config.yaml)
 *   --no-light-download
 *                    bake every light on this computer, and use no pack
 *   --textures-url URL
 *                    download the corrections for the 8-bit textures from
 *                    here: an https:// server, or a folder that
 *                    --export-textures made. The GPU restores the textures
 *                    that have no corrections there (default:
 *                    mod_import.restored_textures_url in the shipped
 *                    config.yaml)
 *   --no-textures-download
 *                    restore every 8-bit texture on this computer
 *   --jobs N         models converted at once (default: half the CPU cores)
 *   --zstd-level N   zstd level of the models' textures, 1 to 22 (default 9)
 *   --only KEY       only import this model, named by its OPT name in lower
 *                    case (repeatable)
 *
 * The log goes to stderr, and to <mod>/import.log. Ctrl+C cancels the
 * import. The import stops at the first failure. The exit code is 0 when the
 * import finished, 1 when it stopped or was cancelled, and 2 for a usage
 * error.
 */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>

#include "aeron/log.h"
#include "aeron/sync.h"
#include "import.h"
#include "tool_log.h"
#include "util.h"
#include "yaml_json.h"

static int usage(void) {
	fprintf(stderr, "usage: xwa_mod_import --source DIR --mod DIR [--game DIR] [--name TEXT]\n"
					"                      [--authoring DIR] [--replace] [--previous DIR]\n"
					"                      [--details] [--skip-cockpit-light] [--skip-interior-light]\n"
					"                      [--skip-ship-light] [--skip-texture-restore] [--jobs N]\n"
					"                      [--zstd-level N]\n"
					"                      [--light-url URL] [--no-light-download]\n"
					"                      [--textures-url URL] [--no-textures-download]\n"
					"                      [--only KEY]...\n"
					"       xwa_mod_import --export-light DIR --mod DIR [--details] [--only KEY]...\n"
					"       xwa_mod_import --export-textures DIR --mod DIR [--details]\n");
	return 2;
}

static void echo(void* user, ToolLogLevel level, const char* line) {
	(void)user;
	(void)level;
	fputs(line, stderr);
	fputc('\n', stderr);
}

static XwaModImportProgress g_progress;

static void interrupted(int signal_number) {
	(void)signal_number;
	Aeron_AtomicStore(&g_progress.cancel, 1);
	/* A second Ctrl+C ends the program. */
	signal(SIGINT, SIG_DFL);
}

/* Reads paths.game_data from OpenXWA's config.yaml into `out`. */
static bool configured_game(char* out, size_t cap) {
	char path[4096], err[512];
	char* user = SDL_GetPrefPath("TotallyOpen", "OpenXWA");
	if (!user || !PathFormat(path, sizeof path, "%sconfig.yaml", user)) {
		SDL_free(user);
		return false;
	}
	SDL_free(user);
	cJSON* config = IsFile(path) ? YamlJson_Load(path, err, sizeof err) : NULL;
	const cJSON* game =
		cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(config, "paths"), "game_data");
	const bool found =
		cJSON_IsString(game) && game->valuestring[0] && PathFormat(out, cap, "%s", game->valuestring);
	cJSON_Delete(config);
	return found;
}

/* Reads the download address mod_import.<key> from the shipped config.yaml in
 * the resource folder into `out`. Returns false when it has none. */
static bool configured_url(const char* resources, const char* key, char* out, size_t cap) {
	char path[4096], err[512];
	if (!PathFormat(path, sizeof path, "%s/remaster/config.yaml", resources))
		return false;
	cJSON* config = IsFile(path) ? YamlJson_Load(path, err, sizeof err) : NULL;
	const cJSON* url =
		cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(config, "mod_import"), key);
	const bool found =
		cJSON_IsString(url) && url->valuestring[0] && PathFormat(out, cap, "%s", url->valuestring);
	cJSON_Delete(config);
	return found;
}

/* OpenXWA's resource folder, which is beside the program. */
static bool resource_folder(char* out, size_t cap) {
	const char* base = SDL_GetBasePath();
	return base && PathFormat(out, cap, "%sresources", base);
}

static bool parse_int(const char* text, int low, int high, int* out) {
	char* end = NULL;
	const long value = text ? strtol(text, &end, 10) : 0;
	if (!text || end == text || *end || value < low || value > high)
		return false;
	*out = (int)value;
	return true;
}

int main(int argc, char** argv) {
	XwaModImportOptions options = { .bake_cockpit_light = true,
									.bake_interior_light = true,
									.bake_ship_light = true,
									.restore_textures = true,
									.download_light = true,
									.download_textures = true,
									.echo = echo };
	/* The import's SDL lines then go to its log (import.h). */
	Aeron_LogInstallOutput();
	char game[4096], resources[4096], light_url[4096], textures_url[4096], name[256];
	const char* export_light = NULL;
	const char* export_textures = NULL;
	char** only = calloc((size_t)argc, sizeof *only);
	size_t only_count = 0;
	if (!only)
		return 1;
	for (int i = 1; i < argc; ++i) {
		const char* arg = argv[i];
		const char* value = i + 1 < argc ? argv[i + 1] : NULL;
		if (strcmp(arg, "--replace") == 0) {
			options.replace = true;
			continue;
		}
		if (strcmp(arg, "--details") == 0) {
			ToolLog_SetDetails(1);
			continue;
		}
		if (strcmp(arg, "--skip-cockpit-light") == 0) {
			options.bake_cockpit_light = false;
			continue;
		}
		if (strcmp(arg, "--skip-interior-light") == 0) {
			options.bake_interior_light = false;
			continue;
		}
		if (strcmp(arg, "--skip-ship-light") == 0) {
			options.bake_ship_light = false;
			continue;
		}
		if (strcmp(arg, "--skip-texture-restore") == 0) {
			options.restore_textures = false;
			continue;
		}
		if (strcmp(arg, "--no-light-download") == 0) {
			options.download_light = false;
			continue;
		}
		if (strcmp(arg, "--no-textures-download") == 0) {
			options.download_textures = false;
			continue;
		}
		if (!value) {
			fprintf(stderr, "xwa_mod_import: %s needs a value\n", arg);
			return usage();
		}
		++i;
		if (strcmp(arg, "--source") == 0)
			options.source = value;
		else if (strcmp(arg, "--mod") == 0)
			options.mod = value;
		else if (strcmp(arg, "--game") == 0)
			options.game = value;
		else if (strcmp(arg, "--name") == 0)
			options.name = value;
		else if (strcmp(arg, "--authoring") == 0)
			options.authoring = value;
		else if (strcmp(arg, "--previous") == 0)
			options.previous = value;
		else if (strcmp(arg, "--export-light") == 0)
			export_light = value;
		else if (strcmp(arg, "--export-textures") == 0)
			export_textures = value;
		else if (strcmp(arg, "--light-url") == 0)
			options.light_url = value;
		else if (strcmp(arg, "--textures-url") == 0)
			options.textures_url = value;
		else if (strcmp(arg, "--jobs") == 0 && parse_int(value, 1, 256, &options.jobs))
			continue;
		else if (strcmp(arg, "--zstd-level") == 0 && parse_int(value, 1, 22, &options.zstd_level))
			continue;
		else if (strcmp(arg, "--only") == 0) {
			if (!(only[only_count] = StrDup(value)))
				return 1;
			LowerInPlace(only[only_count++]);
		} else {
			fprintf(stderr, "xwa_mod_import: bad option %s %s\n", arg, value);
			return usage();
		}
	}
	options.only = (const char* const*)only;
	options.only_count = only_count;
	if (export_light) {
		if (!options.mod)
			return usage();
		return XwaModImport_ExportLight(options.mod, export_light, options.only, only_count) ? 0 : 1;
	}
	if (!resource_folder(resources, sizeof resources))
		return 1;
	options.resources = resources;
	if (export_textures) {
		if (!options.mod)
			return usage();
		return XwaModImport_ExportTextures(options.mod, export_textures, resources) ? 0 : 1;
	}
	if (!options.source || !options.mod)
		return usage();
	if (!options.game) {
		if (!configured_game(game, sizeof game)) {
			fprintf(stderr, "xwa_mod_import: give --game, as OpenXWA's config.yaml has no paths.game_data\n");
			return 2;
		}
		options.game = game;
	}
	if (!options.light_url && configured_url(resources, "baked_light_url", light_url, sizeof light_url))
		options.light_url = light_url;
	if (!options.textures_url &&
		configured_url(resources, "restored_textures_url", textures_url, sizeof textures_url))
		options.textures_url = textures_url;

	XwaModImportInstall install;
	char error[512];
	if (!XwaModImport_Detect(options.source, &install, error, sizeof error)) {
		fprintf(stderr, "xwa_mod_import: %s: %s\n", options.source, error);
		return 2;
	}
	if (!options.name) {
		snprintf(name, sizeof name, "%s", install.name);
		options.name = name;
	}
	const XwaModImportCheck check = XwaModImport_Check(&options, error, sizeof error);
	if (check != XWA_MOD_IMPORT_CHECK_OK) {
		fprintf(stderr, "xwa_mod_import: %s%s\n", error,
				check == XWA_MOD_IMPORT_CHECK_REPLACE ? " Give --replace to replace it." : "");
		return 2;
	}

	if (!XwaModImport_ProgressInit(&g_progress))
		return 1;
	fprintf(stderr, "xwa_mod_import: %s, %zu models\n", install.name, install.models);
	signal(SIGINT, interrupted);
	const XwaModImportResult result = XwaModImport_Run(&options, &g_progress);
	signal(SIGINT, SIG_DFL);
	XwaModImport_ProgressFree(&g_progress);
	for (size_t i = 0; i < only_count; ++i)
		free(only[i]);
	free(only);
	return result == XWA_MOD_IMPORT_OK ? 0 : 1;
}
