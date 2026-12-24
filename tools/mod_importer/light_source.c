/*
 * This file gets the light pack of a bake (light_pack.h), so that the import
 * doesn't have to bake this light.
 *
 * XwaModImportOptions.light_url says where the packs are (download.c). A pack
 * is named <key as 32 hex digits>.aelp. When there is no pack for a key, the
 * import bakes the light.
 */

#include <stdio.h>

#include "import_internal.h"
#include "light_pack.h"

/* The largest pack so far is 43 MB. */
#define MAX_PACK_SIZE ((size_t)256 << 20)

bool ImportLightSource_Enabled(const ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	return options->download_light && options->light_url && options->light_url[0];
}

uint8_t* ImportLightSource_Get(ImportContext* ctx, const char* model, const uint64_t key[2], size_t* size) {
	*size = 0;
	if (!ImportLightSource_Enabled(ctx))
		return NULL;
	char file[64], name[IMPORT_KEY_CAP + 32];
	snprintf(file, sizeof file, "%016llx%016llx" LIGHT_PACK_EXTENSION, (unsigned long long)key[1],
			 (unsigned long long)key[0]);
	snprintf(name, sizeof name, "the light pack of %s", model);
	return ImportDownload_Get(ctx, &ctx->light_downloads, ctx->options->light_url, file, MAX_PACK_SIZE, name,
							  size);
}
