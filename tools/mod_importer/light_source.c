/*
 * This file gets the light pack of a bake from its key (light_pack.h), so
 * that the import adds the pack's light to the model and doesn't bake it.
 *
 * The packs are in XwaModImportOptions.light_url, a folder that holds them
 * as <key as 32 hex digits>.aelp. `--export-light` makes such a folder.
 */

#include <stdlib.h>

#include "import_internal.h"
#include "light_pack.h"

uint8_t* ImportLightSource_Get(ImportContext* ctx, const uint64_t key[2], size_t* size) {
	const XwaModImportOptions* options = ctx->options;
	char path[IMPORT_PATH_CAP];
	*size = 0;
	if (!options->download_light || !options->light_url || !options->light_url[0] ||
		!PathFormat(path, sizeof path, "%s/%016llx%016llx" LIGHT_PACK_EXTENSION, options->light_url,
					(unsigned long long)key[1], (unsigned long long)key[0]) ||
		!IsFile(path))
		return NULL;
	return (uint8_t*)ReadWholeFile(path, size);
}
