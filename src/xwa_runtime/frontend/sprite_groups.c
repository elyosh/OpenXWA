#include "xwa_runtime/frontend/sprite_groups.h"

#include "aeron/byte_order.h"
#include "aeron/log.h"
#include "xwa/assets/file_io.h"
#include "xwa/assets/sprite_resource.h"
#include "xwa_runtime/frontend/frontend_geometry.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SPRITE_RESOURCE_LIST_READ_LIMIT 10000
#define SPRITE_RESOURCE_INVALID_GROUP 0xffffu
#define SPRITE_RESOURCE_INDEX_ENTRY_SIZE 8

enum {
	SPRITE_RESOURCE_PAYLOAD_COLOR_TABLE_24_OFFSET_OFFSET = 4,
	SPRITE_RESOURCE_PAYLOAD_COLOR_COUNT_OFFSET = 40,
};

typedef struct SpriteResourceFileEntry {
	uint16_t groupId;
	uint16_t spriteCount;
	uint32_t dataBytes;
	uint32_t colorCount;
	uint32_t field0C;
	uint32_t field10;
	uint32_t dataOffset;
} SpriteResourceFileEntry;

static void XwaSpriteGroups_UppercasePath(char* path) {
	for (; *path != '\0'; ++path) {
		*path = (char)toupper((unsigned char)*path);
	}
}

static XwaFile* XwaSpriteGroups_OpenRead(char* path) {
	char uppercasePath[512];
	XwaFile* stream = File_Open(AERON_VFS_ROOT_ASSET, path, "rb");

	if (stream != NULL) {
		return stream;
	}

	snprintf(uppercasePath, sizeof(uppercasePath), "%s", path);
	XwaSpriteGroups_UppercasePath(uppercasePath);
	return File_Open(AERON_VFS_ROOT_ASSET, uppercasePath, "rb");
}

static int XwaSpriteGroups_ReadListLine(const unsigned char* buffer, int size, int* offset, char* path) {
	int length = 0;

	if (*offset >= size) {
		return 0;
	}

	while (*offset < size && buffer[*offset] != '\n') {
		if (length < 255) {
			path[length++] = (char)buffer[*offset];
		}
		++*offset;
	}

	if (*offset < size && buffer[*offset] == '\n') {
		++*offset;
	}

	while (length > 0 && (path[length - 1] == '\r' || path[length - 1] == '\n')) {
		--length;
	}

	path[length] = '\0';
	return length > 0 || *offset <= size;
}

static int XwaSpriteGroups_ReadDatDirectory(XwaFile* stream, SpriteResourceFileEntry* entries, int maxEntries,
											int* entryCount, int* recordFormat) {
	unsigned char header[10];
	unsigned char record[24];
	int i;
	int recordSize;

	if (!File_ReadCount(stream, header, sizeof(header))) {
		return 0;
	}

	*recordFormat = Aeron_ReadU16Le(header + 8);
	recordSize = *recordFormat == 0 ? 12 : 24;

	if (!File_ReadCount(stream, record, (size_t)recordSize)) {
		return 0;
	}

	*entryCount = Aeron_ReadU16Le(record);
	if (*entryCount > maxEntries) {
		return 0;
	}

	for (i = 0; i < *entryCount; ++i) {
		if (!File_ReadCount(stream, record, (size_t)recordSize)) {
			return 0;
		}

		entries[i].groupId = Aeron_ReadU16Le(record);
		entries[i].spriteCount = Aeron_ReadU16Le(record + 2);
		entries[i].dataBytes = Aeron_ReadU32Le(record + 4);
		entries[i].colorCount = *recordFormat == 0 ? 0 : Aeron_ReadU32Le(record + 8);
		entries[i].field0C = *recordFormat == 0 ? 0 : Aeron_ReadU32Le(record + 12);
		entries[i].field10 = *recordFormat == 0 ? 0 : Aeron_ReadU32Le(record + 16);
		entries[i].dataOffset = Aeron_ReadU32Le(record + (recordSize - 4));
		if (*recordFormat != 0) {
			entries[i].dataBytes += 4 * entries[i].colorCount;
		}
	}

	return 1;
}

static int XwaSpriteGroups_FindLoadedGroup(int16_t groupId) {
	int i;

	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		if (g_spriteGroups[i].groupId == groupId) {
			return i;
		}
	}

	return -1;
}

static int XwaSpriteGroups_FindFreeGroup(void) {
	int i;

	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		if (g_spriteGroups[i].groupId == -1) {
			return i;
		}
	}

	return -1;
}

static unsigned char* XwaSpriteGroups_GetIndexEntry(SpriteGroup* group, int index) {
	return group->indexBase + SPRITE_RESOURCE_INDEX_ENTRY_SIZE * index;
}

static uint16_t XwaSpriteGroups_GetIndexSpriteId(SpriteGroup* group, int index) {
	return Aeron_ReadU16Le(XwaSpriteGroups_GetIndexEntry(group, index));
}

static void XwaSpriteGroups_SetIndexEntry(SpriteGroup* group, int index, uint16_t spriteId,
										  uint32_t dataOffset) {
	unsigned char* entry = XwaSpriteGroups_GetIndexEntry(group, index);

	Aeron_WriteU16Le(entry, spriteId);
	Aeron_WriteU32Le(entry + 2, dataOffset);
}

static int XwaSpriteGroups_FindCatalogStartForFile(int fileIndex) {
	int catalogIndex = 0;
	int currentFile;

	for (currentFile = 0; currentFile < fileIndex; ++currentFile) {
		while (catalogIndex < SPRITE_RESOURCE_MAX_CATALOG &&
			   g_spriteCatalog[catalogIndex].groupId != SPRITE_RESOURCE_INVALID_GROUP) {
			++catalogIndex;
		}

		++catalogIndex;
	}

	return catalogIndex;
}

static int XwaSpriteGroups_FileContainsGroup(int catalogIndex, int16_t groupId) {
	while (catalogIndex < SPRITE_RESOURCE_MAX_CATALOG &&
		   g_spriteCatalog[catalogIndex].groupId != SPRITE_RESOURCE_INVALID_GROUP) {
		if (g_spriteCatalog[catalogIndex].groupId == (uint16_t)groupId) {
			return 1;
		}

		++catalogIndex;
	}

	return 0;
}

static int XwaSpriteGroups_FindDirectoryEntry(SpriteResourceFileEntry* entries, int count, int16_t groupId) {
	int i;

	for (i = 0; i < count; ++i) {
		if (entries[i].groupId == (uint16_t)groupId) {
			return i;
		}
	}

	return -1;
}

static int XwaSpriteGroups_FindInsertIndex(SpriteGroup* group, uint16_t spriteId, int* duplicate) {
	int i;

	*duplicate = 0;
	for (i = 0; i < group->spriteCount; ++i) {
		uint16_t indexedSpriteId = XwaSpriteGroups_GetIndexSpriteId(group, i);

		if (spriteId == indexedSpriteId) {
			*duplicate = 1;
			return i;
		}

		if (spriteId < indexedSpriteId) {
			return i;
		}
	}

	return group->spriteCount;
}

static void XwaSpriteGroups_InsertIndexEntry(SpriteGroup* group, int insertIndex, uint16_t spriteId,
											 uint32_t dataOffset) {
	int i;

	for (i = group->spriteCount; i > insertIndex; --i) {
		memcpy(XwaSpriteGroups_GetIndexEntry(group, i), XwaSpriteGroups_GetIndexEntry(group, i - 1),
			   SPRITE_RESOURCE_INDEX_ENTRY_SIZE);
	}

	XwaSpriteGroups_SetIndexEntry(group, insertIndex, spriteId, dataOffset);
	++group->spriteCount;
}

static int XwaSpriteGroups_IsPaletteSpriteType(uint16_t type) {
	switch (type) {
		case 7:
		case 9:
		case 11:
		case 13:
		case 15:
		case 17:
		case 19:
		case 21:
		case 23:
			return 1;
		default:
			return 0;
	}
}

static uint32_t XwaSpriteGroups_AppendPalette16(unsigned char* destination, const unsigned char* spriteData) {
	uint32_t colorTableOffset =
		Aeron_ReadU32Le(spriteData + SPRITE_RESOURCE_PAYLOAD_COLOR_TABLE_24_OFFSET_OFFSET);
	uint32_t colorCount = Aeron_ReadU32Le(spriteData + SPRITE_RESOURCE_PAYLOAD_COLOR_COUNT_OFFSET);
	const unsigned char* rgb = spriteData + colorTableOffset;
	uint32_t i;

	for (i = 0; i < colorCount; ++i) {
		uint16_t color = (uint16_t)(((rgb[0] & 0xf8u) << 8) | ((rgb[1] & 0xfcu) << 3) | (rgb[2] >> 3));

		Aeron_WriteU16Le(destination + 2 * i, color);
		rgb += 3;
	}

	return 2 * colorCount;
}

static void XwaSpriteGroups_ResetGroup(SpriteGroup* group) {
	free(group->hGlobal);
	group->groupId = -1;
	group->spriteCount = 0;
	group->indexSize = 0;
	group->dataSize = 0;
	group->hGlobal = NULL;
	group->lockState = 0;
	group->indexBase = NULL;
	group->dataBase = NULL;
}

int XwaSpriteGroups_LoadCatalog(const char* listFile) {
	XwaFile* listStream;
	unsigned char listBuffer[SPRITE_RESOURCE_LIST_READ_LIMIT];
	int listSize;
	int offset = 0;
	int catalogIndex = 0;
	char path[256];
	int i;

	XwaSnapshot_NoteSpriteGroupsReset();
	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		g_spriteGroups[i].groupId = -1;
	}
	for (i = 0; i < SPRITE_RESOURCE_MAX_CATALOG; ++i) {
		g_spriteCatalog[i].groupId = SPRITE_RESOURCE_INVALID_GROUP;
	}
	strncpy(g_resdataPath, listFile, sizeof(g_resdataPath));

	listStream = XwaSpriteGroups_OpenRead(g_resdataPath);
	if (listStream == NULL) {
		Aeron_LogError("xwa.assets", "Failed to open sprite resource catalog '%s'", g_resdataPath);
		return -1;
	}

	listSize = File_GetSize(listStream);
	if (listSize > (int)sizeof(listBuffer)) {
		listSize = (int)sizeof(listBuffer);
	}
	if (listSize > 0 && !File_ReadCount(listStream, listBuffer, (size_t)listSize)) {
		File_Close(listStream);
		Aeron_LogError("xwa.assets", "Failed to read sprite resource catalog '%s'", g_resdataPath);
		return -1;
	}
	File_Close(listStream);
	g_resourceFileCount = 0;
	if (listSize <= 0) {
		return 0;
	}

	while (offset < listSize) {
		XwaFile* datStream;
		SpriteResourceFileEntry entries[512];
		int entryCount;
		int recordFormat;

		if (!XwaSpriteGroups_ReadListLine(listBuffer, listSize, &offset, path) || path[0] == '\0') {
			break;
		}

		datStream = XwaSpriteGroups_OpenRead(path);
		if (datStream != NULL) {
			if (!XwaSpriteGroups_ReadDatDirectory(datStream, entries, 512, &entryCount, &recordFormat)) {
				File_Close(datStream);
				Aeron_LogError("xwa.assets", "Failed to read sprite DAT directory '%s'", path);
				return -1;
			}

			for (i = 0; i < entryCount; ++i) {
				(void)recordFormat;
				g_spriteCatalog[catalogIndex].groupId = entries[i].groupId;
				g_spriteCatalog[catalogIndex].spriteCount = entries[i].spriteCount;
				g_spriteCatalog[catalogIndex].dataBytes = entries[i].dataBytes;
				++catalogIndex;
			}

			File_Close(datStream);
		}

		g_spriteCatalog[catalogIndex].groupId = SPRITE_RESOURCE_INVALID_GROUP;
		g_spriteCatalog[catalogIndex].spriteCount = 0;
		g_spriteCatalog[catalogIndex].dataBytes = 0;
		++catalogIndex;
		++g_resourceFileCount;
	}

	return 0;
}

void XwaSpriteGroups_FreeAll(void) {
	int i;

	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		if (g_spriteGroups[i].groupId != -1) {
			free(g_spriteGroups[i].hGlobal);
		}
	}
	XwaSnapshot_NoteSpriteGroupsReset();
}

int16_t XwaSpriteGroups_Load(int16_t groupId) {
	int loadedIndex = XwaSpriteGroups_FindLoadedGroup(groupId);
	int freeIndex;
	SpriteGroup* group;
	int catalogIndex;
	int i;
	int32_t indexSize = 0;
	int32_t dataSize = 0;
	uint32_t dataUsed = 0;
	unsigned char listBuffer[SPRITE_RESOURCE_LIST_READ_LIMIT];
	int listSize;
	int listOffset = 0;
	XwaFile* listStream;
	size_t allocatedSize;

	if (loadedIndex >= 0) {
		return loadedIndex;
	}

	freeIndex = XwaSpriteGroups_FindFreeGroup();
	if (freeIndex < 0) {
		return SPRITE_RESOURCE_NO_FREE_GROUP;
	}

	{
		/* If the mod folder has an atlas with game geometry for this group, the
		   group is built from the atlas and the DAT files are not read. This
		   also lets a mod add new groups. */
		const XwaGeometryAtlas* atlas = XwaFrontendGeometry_FindGroup(groupId);

		if (atlas != NULL) {
			if (!XwaFrontendGeometry_BuildSpriteGroup(groupId, &g_spriteGroups[freeIndex], atlas)) {
				return -1;
			}
			XwaSnapshot_NoteSpriteGroupLoad(groupId);
			return (int16_t)freeIndex;
		}
	}

	for (i = 0; i < SPRITE_RESOURCE_MAX_CATALOG; ++i) {
		if (g_spriteCatalog[i].groupId == (uint16_t)groupId) {
			indexSize += 8 * g_spriteCatalog[i].spriteCount;
			dataSize += (int32_t)g_spriteCatalog[i].dataBytes;
		}
	}

	if (indexSize + dataSize == 0) {
		Aeron_LogError("xwa.assets", "Sprite group %d not found in catalog '%s'", groupId, g_resdataPath);
		return SPRITE_RESOURCE_GROUP_NOT_FOUND;
	}

	group = &g_spriteGroups[freeIndex];
	group->groupId = groupId;
	group->spriteCount = 0;
	group->indexSize = indexSize;
	group->dataSize = indexSize + dataSize;
	group->lockState = 3;
	group->hGlobal = (unsigned char*)malloc((size_t)indexSize + (size_t)dataSize);
	if (group->hGlobal == NULL) {
		XwaSpriteGroups_ResetGroup(group);
		Aeron_LogError("xwa.assets", "Failed to allocate sprite group %d (%d bytes)", groupId,
					   indexSize + dataSize);
		return -1;
	}

	group->indexBase = group->hGlobal;
	group->dataBase = group->hGlobal + indexSize;
	group->lockState = 1;

	listStream = XwaSpriteGroups_OpenRead(g_resdataPath);
	if (listStream == NULL) {
		XwaSpriteGroups_ResetGroup(group);
		Aeron_LogError("xwa.assets", "Failed to reopen sprite resource catalog '%s'", g_resdataPath);
		return -1;
	}

	listSize = File_GetSize(listStream);
	if (listSize > (int)sizeof(listBuffer)) {
		listSize = (int)sizeof(listBuffer);
	}
	if (listSize > 0 && !File_ReadCount(listStream, listBuffer, (size_t)listSize)) {
		File_Close(listStream);
		XwaSpriteGroups_ResetGroup(group);
		Aeron_LogError("xwa.assets", "Failed to read sprite resource catalog '%s'", g_resdataPath);
		return -1;
	}
	File_Close(listStream);

	for (i = 0; i < g_resourceFileCount && listOffset < listSize; ++i) {
		char path[256];
		int fileCatalogIndex = XwaSpriteGroups_FindCatalogStartForFile(i);

		if (!XwaSpriteGroups_ReadListLine(listBuffer, listSize, &listOffset, path)) {
			break;
		}

		if (XwaSpriteGroups_FileContainsGroup(fileCatalogIndex, groupId)) {
			XwaFile* datStream;
			SpriteResourceFileEntry entries[512];
			int entryCount;
			int recordFormat;
			int entryIndex;

			datStream = XwaSpriteGroups_OpenRead(path);
			if (datStream == NULL) {
				XwaSpriteGroups_ResetGroup(group);
				Aeron_LogError("xwa.assets", "Failed to open sprite DAT '%s' for group %d", path, groupId);
				return -1;
			}

			if (!XwaSpriteGroups_ReadDatDirectory(datStream, entries, 512, &entryCount, &recordFormat)) {
				File_Close(datStream);
				XwaSpriteGroups_ResetGroup(group);
				Aeron_LogError("xwa.assets", "Failed to read sprite DAT directory '%s' for group %d", path,
							   groupId);
				return -1;
			}

			entryIndex = XwaSpriteGroups_FindDirectoryEntry(entries, entryCount, groupId);
			if (entryIndex < 0) {
				File_Close(datStream);
				XwaSpriteGroups_ResetGroup(group);
				Aeron_LogError("xwa.assets", "Sprite group %d missing from DAT '%s'", groupId, path);
				return SPRITE_RESOURCE_GROUP_NOT_FOUND;
			}

			if (entries[entryIndex].dataOffset != 0) {
				File_Seek(datStream, (int)entries[entryIndex].dataOffset, SEEK_CUR);
			}

			for (catalogIndex = 0; catalogIndex < entries[entryIndex].spriteCount; ++catalogIndex) {
				unsigned char header[18];
				uint16_t type;
				uint16_t spriteGroupId;
				uint16_t spriteId;
				uint32_t pixelDataSize;
				uint32_t spriteOffset;
				uint32_t memorySize;
				uint32_t paletteBytes = 0;
				int duplicate;
				int insertIndex;

				if (!File_ReadCount(datStream, header, sizeof(header))) {
					File_Close(datStream);
					XwaSpriteGroups_ResetGroup(group);
					return -1;
				}

				type = Aeron_ReadU16Le(header);
				spriteGroupId = Aeron_ReadU16Le(header + 10);
				spriteId = Aeron_ReadU16Le(header + 12);
				pixelDataSize = Aeron_ReadU32Le(header + 14);

				if (spriteGroupId != (uint16_t)groupId) {
					File_Seek(datStream, (int)pixelDataSize, SEEK_CUR);
					continue;
				}

				spriteOffset = dataUsed;
				memorySize = 18 + pixelDataSize;

				memcpy(group->dataBase + dataUsed, header, sizeof(header));
				if (!File_ReadCount(datStream, group->dataBase + dataUsed + 18, pixelDataSize)) {
					File_Close(datStream);
					XwaSpriteGroups_ResetGroup(group);
					return -1;
				}

				if (XwaSpriteGroups_IsPaletteSpriteType(type)) {
					paletteBytes = XwaSpriteGroups_AppendPalette16(group->dataBase + dataUsed + memorySize,
																   group->dataBase + dataUsed + 18);
					memorySize += paletteBytes;
				}

				insertIndex = XwaSpriteGroups_FindInsertIndex(group, spriteId, &duplicate);
				if (!duplicate) {
					XwaSpriteGroups_InsertIndexEntry(group, insertIndex, spriteId, spriteOffset);
					dataUsed += memorySize;
				}
			}

			(void)recordFormat;
			File_Close(datStream);
		}
	}

	group->lockState = 2;
	allocatedSize = (size_t)group->indexSize + (size_t)dataUsed;
	if (allocatedSize < (size_t)group->dataSize) {
		unsigned char* resized = (unsigned char*)realloc(group->hGlobal, allocatedSize);

		if (resized == NULL && allocatedSize != 0) {
			XwaSpriteGroups_ResetGroup(group);
			return SPRITE_RESOURCE_REALLOC_FAILED;
		}

		group->hGlobal = resized;
		group->dataSize = (int32_t)allocatedSize;
	}
	if (group->hGlobal == NULL && allocatedSize != 0) {
		XwaSpriteGroups_ResetGroup(group);
		return SPRITE_RESOURCE_REALLOC_FAILED;
	}

	group->indexBase = group->hGlobal;
	group->dataBase = group->hGlobal + group->indexSize;
	XwaSnapshot_NoteSpriteGroupLoad(groupId);
	return freeIndex;
}

int16_t XwaSpriteGroups_Unload(int16_t groupId) {
	int index = XwaSpriteGroups_FindLoadedGroup(groupId);

	if (index < 0) {
		return SPRITE_RESOURCE_GROUP_NOT_FOUND;
	}

	g_spriteGroups[index].lockState = 2;
	XwaSpriteGroups_ResetGroup(&g_spriteGroups[index]);
	XwaSnapshot_NoteSpriteGroupFree(groupId);
	return 0;
}
