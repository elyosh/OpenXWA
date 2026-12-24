/*
 * This file downloads data that the import would otherwise compute: the light
 * packs (light_source.c) and the texture corrections (restored_set.c).
 *
 * An address with "://" is a server, and only https works (aeron/http.h). Any
 * other address is a folder, such as one that an export made.
 *
 * A failed download never stops the import, which then computes the data. The
 * import stops asking the server for the same kind of file in two cases:
 * - It can't reach the server. Without this, an import without a network would
 *   wait for a timeout for every file.
 * - Three downloads in a row fail. A 404 doesn't count, because the server only
 *   has the files of some mods and versions.
 */

#include <stdlib.h>
#include <string.h>

#include "aeron/http.h"
#include "aeron/sync.h"
#include "import_internal.h"
#include "tool_log.h"

#define MAX_FAILURES_IN_A_ROW 3

static bool keep_downloading(void* user, uint64_t received, uint64_t total) {
	(void)received;
	(void)total;
	return !Import_ShouldStop(user);
}

/* Stops this kind of download for the rest of the import. Logs the reason
 * once. */
static void stop_downloads(ImportDownloads* downloads, const char* base, const char* reason) {
	if (Aeron_AtomicAdd(&downloads->stopped, 1) == 0)
		ToolLog_Write(TOOL_LOG_WARNING, "%s can't be downloaded from %s: %s. %s", downloads->what, base,
					  reason, downloads->without);
}

static uint8_t* download(ImportContext* ctx, ImportDownloads* downloads, const char* base, const char* url,
						 size_t max_size, const char* name, size_t* size) {
	if (Aeron_AtomicLoad(&downloads->stopped))
		return NULL;
	uint8_t* bytes = NULL;
	char error[512];
	switch (Aeron_HttpGet(url, max_size, keep_downloading, ctx, &bytes, size, error, sizeof error)) {
		case AERON_HTTP_OK:
			Aeron_AtomicStore(&downloads->failures, 0);
			return bytes;
		case AERON_HTTP_NOT_FOUND:
			Aeron_AtomicStore(&downloads->failures, 0);
			ToolLog_Write(TOOL_LOG_DETAIL, "The server doesn't have %s", name);
			break;
		case AERON_HTTP_NO_CONNECTION:
			stop_downloads(downloads, base, error);
			break;
		case AERON_HTTP_FAILED:
			ToolLog_Write(TOOL_LOG_DETAIL, "Can't download %s: %s", name, error);
			if (Aeron_AtomicAdd(&downloads->failures, 1) + 1 >= MAX_FAILURES_IN_A_ROW)
				stop_downloads(downloads, base, error);
			break;
		case AERON_HTTP_CANCELLED:
			break;
	}
	return NULL;
}

uint8_t* ImportDownload_Get(ImportContext* ctx, ImportDownloads* downloads, const char* base,
							const char* file, size_t max_size, const char* name, size_t* size) {
	char path[IMPORT_PATH_CAP];
	*size = 0;
	const char* slash = base[strlen(base) - 1] == '/' ? "" : "/";
	if (!PathFormat(path, sizeof path, "%s%s%s", base, slash, file))
		return NULL;
	if (strstr(base, "://"))
		return download(ctx, downloads, base, path, max_size, name, size);
	return IsFile(path) ? (uint8_t*)ReadWholeFile(path, size) : NULL;
}
