/*
 * This file gets the light pack of a bake from its key (light_pack.h), so
 * that the import adds the pack's light to the model and doesn't bake it.
 *
 * XwaModImportOptions.light_url says where the packs are. Each pack is
 * named <key as 32 hex digits>.aelp there.
 * - An address with "://" is a server. Only https works (aeron/http.h).
 * - Anything else is a folder, such as one that `--export-light` made.
 *
 * A download never makes the import fail. A model whose pack can't be had
 * is baked on this computer:
 * - The server answers 404: this is normal, as the server only has the
 *   packs of some mods.
 * - The server can't be reached: the import stops asking it, so that an
 *   import without a network doesn't wait for a timeout per model.
 * - Three downloads in a row fail in another way: the same.
 */

#include <stdlib.h>
#include <string.h>

#include "aeron/http.h"
#include "aeron/sync.h"
#include "import_internal.h"
#include "light_pack.h"
#include "tool_log.h"

/* The largest pack so far is 43 MB. */
#define MAX_PACK_SIZE ((size_t)256 << 20)
#define MAX_FAILURES_IN_A_ROW 3

static bool keep_downloading(void* user, uint64_t received, uint64_t total) {
	(void)received;
	(void)total;
	return !Import_ShouldStop(user);
}

/* Stops the downloads for the rest of the import, and says why once. */
static void stop_downloads(ImportContext* ctx, const char* reason) {
	if (Aeron_AtomicAdd(&ctx->light_downloads_stopped, 1) == 0)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "The baked light can't be downloaded from %s: %s. The light is baked on this computer "
					  "for the rest of the import.",
					  ctx->options->light_url, reason);
}

static uint8_t* download(ImportContext* ctx, const char* model, const char* url, size_t* size) {
	if (Aeron_AtomicLoad(&ctx->light_downloads_stopped))
		return NULL;
	uint8_t* bytes = NULL;
	char error[512];
	switch (Aeron_HttpGet(url, MAX_PACK_SIZE, keep_downloading, ctx, &bytes, size, error, sizeof error)) {
		case AERON_HTTP_OK:
			Aeron_AtomicStore(&ctx->light_download_failures, 0);
			return bytes;
		case AERON_HTTP_NOT_FOUND:
			Aeron_AtomicStore(&ctx->light_download_failures, 0);
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: the server has no light pack for it", model);
			break;
		case AERON_HTTP_NO_CONNECTION:
			stop_downloads(ctx, error);
			break;
		case AERON_HTTP_FAILED:
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: its light pack couldn't be downloaded: %s", model, error);
			if (Aeron_AtomicAdd(&ctx->light_download_failures, 1) + 1 >= MAX_FAILURES_IN_A_ROW)
				stop_downloads(ctx, error);
			break;
		case AERON_HTTP_CANCELLED:
			break;
	}
	return NULL;
}

bool ImportLightSource_Enabled(const ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	return options->download_light && options->light_url && options->light_url[0];
}

uint8_t* ImportLightSource_Get(ImportContext* ctx, const char* model, const uint64_t key[2], size_t* size) {
	const char* base = ctx->options->light_url;
	char path[IMPORT_PATH_CAP];
	*size = 0;
	if (!ImportLightSource_Enabled(ctx))
		return NULL;
	/* The pack's name follows the address, after a '/' when the address
	   doesn't end with one. */
	const char* slash = base[strlen(base) - 1] == '/' ? "" : "/";
	if (!PathFormat(path, sizeof path, "%s%s%016llx%016llx" LIGHT_PACK_EXTENSION, base, slash,
					(unsigned long long)key[1], (unsigned long long)key[0]))
		return NULL;
	if (strstr(base, "://"))
		return download(ctx, model, path, size);
	return IsFile(path) ? (uint8_t*)ReadWholeFile(path, size) : NULL;
}
