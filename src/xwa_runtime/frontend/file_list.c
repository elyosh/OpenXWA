#include "xwa/frontend/frontend_file_list.h"

#include "xwa/util/memory.h"

#include "xwa_runtime/compat/file_vfs.h"

#include <string.h>

typedef struct FileListBuildState {
	FrontFilenameList* list;
	int allocFailed;
} FileListBuildState;

static int AddFile(void* userdata, const AeronVfsEntry* entry) {
	FileListBuildState* state;
	FrontFilenameListNode* node;
	char* storedName;

	state = (FileListBuildState*)userdata;
	if (state->allocFailed || entry->is_directory) {
		return !state->allocFailed;
	}

	node = (FrontFilenameListNode*)Mem_Alloc(sizeof(*node));
	if (node == NULL) {
		state->allocFailed = 1;
		return 0;
	}

	storedName = (char*)Mem_Alloc(strlen(entry->name) + 2);
	node->fileName = storedName;
	if (storedName == NULL) {
		Mem_Free(node);
		state->allocFailed = 1;
		return 0;
	}

	strcpy(storedName, entry->name);
	node->next = NULL;

	if (state->list->head == NULL) {
		state->list->head = node;
		state->list->count = 1;
	} else {
		FrontendFileList_InsertNodeSorted(state->list, node);
	}

	return 1;
}

FrontFilenameList* FrontendFileList_BuildSorted(AeronVfsRoot root, const char* wildcard) {
	FrontFilenameList* list;
	FileListBuildState state;

	list = (FrontFilenameList*)Mem_Alloc(sizeof(*list));
	if (list == NULL) {
		return NULL;
	}

	list->head = NULL;
	list->count = 0;

	state.list = list;
	state.allocFailed = 0;

	File_Glob(root, wildcard, AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE, AddFile, &state);

	if (state.allocFailed && list->count == 0) {
		FrontendFileList_Free(list);
		return NULL;
	}

	return list;
}
