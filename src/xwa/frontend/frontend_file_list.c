// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_file_list.h"

#include "xwa/util/memory.h"
#ifndef XWA_MODERN
#include "xwa_runtime/compat/win32_api.h"

#include <direct.h>

/* frontend_file_list.h defines a macro that drops the root folder of the port. */
#undef FrontendFileList_BuildSorted
#endif

#include <string.h>

#ifndef XWA_MODERN
// GLOBAL: XWA 0x783C20
static WIN32_FIND_DATAA g_fileListFindData;

/* The port's version is in xwa_runtime/frontend/file_list.c. */
// FUNCTION: XWA 0x56D6C0
FrontFilenameList* FrontendFileList_BuildSorted(const char* wildcard) {
	FrontFilenameList* list;
	FrontFilenameListNode* node;
	void* findHandle;
	char path[256];

	_getcwd(path, 256);
	list = (FrontFilenameList*)Mem_Alloc(sizeof(*list));
	if (list == NULL) {
		_chdir(path);
		return NULL;
	}

	findHandle = FindFirstFileA(wildcard, &g_fileListFindData);
	if (findHandle == INVALID_HANDLE_VALUE) {
		_chdir(path);
		list->head = NULL;
		list->count = 0;
		return list;
	}

	node = (FrontFilenameListNode*)Mem_Alloc(sizeof(*node));
	if (node == NULL) {
		_chdir(path);
		Mem_Free(list);
		FindClose(findHandle);
		return NULL;
	}
	node->fileName = (char*)Mem_Alloc(strlen(g_fileListFindData.cFileName) + 2);
	if (node->fileName == NULL) {
		_chdir(path);
		Mem_Free(node);
		Mem_Free(list);
		FindClose(findHandle);
		return NULL;
	}
	strcpy(node->fileName, g_fileListFindData.cFileName);
	node->next = NULL;
	list->head = node;
	list->count = 1;

	while (FindNextFileA(findHandle, &g_fileListFindData)) {
		node = (FrontFilenameListNode*)Mem_Alloc(sizeof(*node));
		if (node == NULL) {
			break;
		}
		node->fileName = (char*)Mem_Alloc(strlen(g_fileListFindData.cFileName) + 2);
		if (node->fileName == NULL) {
			Mem_Free(node);
			break;
		}
		strcpy(node->fileName, g_fileListFindData.cFileName);
		node->next = NULL;
		FrontendFileList_InsertNodeSorted(list, node);
	}

	_chdir(path);
	FindClose(findHandle);
	return list;
}
#endif

// FUNCTION: XWA 0x56D8B0
void FrontendFileList_Free(FrontFilenameList* list) {
	FrontFilenameListNode* node;

	if (list == 0) {
		return;
	}

	node = list->head;
	while (node != 0) {
		FrontFilenameListNode* next = node->next;

		Mem_Free(node->fileName);
		Mem_Free(node);
		node = next;
	}

	Mem_Free(list);
	return;
}

// FUNCTION: XWA 0x56D8F0
FrontFilenameList* FrontendFileList_InsertNodeSorted(FrontFilenameList* list, FrontFilenameListNode* node) {
	FrontFilenameListNode* current;
	FrontFilenameListNode* next;
	char* fileName;

	fileName = node->fileName;
	current = list->head;
	if (strcmp(fileName, current->fileName) < 0) {
		node->next = current;
		list->head = node;
		++list->count;
		return list;
	}

	next = current->next;
	while (next != 0) {
		if (strcmp(fileName, next->fileName) < 0) {
			node->next = current->next;
			current->next = node;
			++list->count;
			return list;
		}

		current = next;
		next = next->next;
	}

	current->next = node;
	++list->count;
	return list;
}
