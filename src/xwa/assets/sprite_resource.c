// FLAGS: XWA /O2 /G6

#include "xwa/assets/sprite_resource.h"

#ifdef XWA_MODERN
#include "xwa_runtime/frontend/sprite_groups.h"
#else
#include "xwa/assets/file_io.h"
#include "xwa/frontend/frontend_display.h"
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SPRITE_RESOURCE_LIST_READ_LIMIT 10000
#define SPRITE_RESOURCE_INVALID_GROUP 0xffffu
#define SPRITE_RESOURCE_INDEX_ENTRY_SIZE 8

#ifndef XWA_MODERN
typedef struct SpriteResourceDatHeader {
	unsigned char unused[8];
	uint16_t format;
} SpriteResourceDatHeader;

typedef struct SpriteResourceDirectoryHeader12 {
	uint16_t entryCount;
	unsigned char unused[10];
} SpriteResourceDirectoryHeader12;

typedef struct SpriteResourceDirectoryHeader24 {
	uint16_t entryCount;
	unsigned char unused[22];
} SpriteResourceDirectoryHeader24;

typedef struct SpriteResourceDirectoryEntry12 {
	uint16_t groupId;
	uint16_t spriteCount;
	uint32_t dataBytes;
	int32_t dataOffset;
} SpriteResourceDirectoryEntry12;

typedef struct SpriteResourceDirectoryEntry24 {
	uint16_t groupId;
	uint16_t spriteCount;
	uint32_t dataBytes;
	uint32_t colorCount;
	uint32_t field0C;
	uint32_t field10;
	int32_t dataOffset;
} SpriteResourceDirectoryEntry24;

typedef struct SpriteResourceSpriteHeader {
	uint16_t type;
	uint16_t width;
	uint16_t height;
	uint16_t colorKey;
	uint16_t field8;
	uint16_t groupId;
	uint16_t spriteId;
	int32_t pixelDataSize;
} SpriteResourceSpriteHeader;
#endif

#if defined(_MSC_VER)
#pragma pack(push, 1)
#define XWA_SPRITE_RESOURCE_PACKED_STRUCT
#else
#define XWA_SPRITE_RESOURCE_PACKED_STRUCT __attribute__((packed))
#endif

typedef struct XWA_SPRITE_RESOURCE_PACKED_STRUCT SpriteResourceIndexEntry {
	uint16_t spriteId;
	uint32_t dataOffset;
	uint16_t unused;
} SpriteResourceIndexEntry;

#if defined(_MSC_VER)
#pragma pack(pop)
#endif
#undef XWA_SPRITE_RESOURCE_PACKED_STRUCT

// GLOBAL: XWA 0x968BC0
char g_resdataPath[256];
// GLOBAL: XWA 0x968CC0
uint16_t g_resourceFileCount = 0;
// GLOBAL: XWA 0x968BB4
uint16_t g_unusedFlightSwRotSpriteInitWord = 0;
// GLOBAL: XWA 0x96A140
SpriteCatalogEntry g_spriteCatalog[SPRITE_RESOURCE_MAX_CATALOG];
// GLOBAL: XWA 0x968CE0
SpriteGroup g_spriteGroups[SPRITE_RESOURCE_MAX_GROUPS];

#ifndef XWA_MODERN
__declspec(dllimport) unsigned char* __stdcall GlobalAlloc(unsigned int flags, uint32_t size);
__declspec(dllimport) unsigned char* __stdcall GlobalReAlloc(unsigned char* memory, uint32_t size,
															 unsigned int flags);
__declspec(dllimport) unsigned char* __stdcall GlobalLock(unsigned char* memory);
__declspec(dllimport) int __stdcall GlobalUnlock(unsigned char* memory);
__declspec(dllimport) unsigned char* __stdcall GlobalFree(unsigned char* memory);
__declspec(dllimport) int __stdcall _lopen(const char* path, int mode);
__declspec(dllimport) unsigned int __stdcall _lread(int file, void* buffer, unsigned int size);
__declspec(dllimport) long __stdcall _hread(int file, void* buffer, long size);
__declspec(dllimport) long __stdcall _llseek(int file, long offset, int origin);
__declspec(dllimport) int __stdcall _lclose(int file);
#endif

// FUNCTION: XWA 0x4CD390
int16_t SpriteResource_LoadCatalog(char* listFile) {
#ifdef XWA_MODERN
	return (int16_t)XwaSpriteGroups_LoadCatalog(listFile);
#else
	char listBuffer[SPRITE_RESOURCE_LIST_READ_LIMIT];
	char path[256];
	char cdPath[259];
	SpriteResourceDatHeader datHeader;
	SpriteResourceDirectoryEntry24 entry24;
	SpriteResourceDirectoryEntry12 entry12;
	SpriteCatalogEntry catalogEntry;
	uint16_t listSize;
	uint16_t listOffset;
	uint16_t pathLength;
	uint16_t catalogIndex;
	uint16_t entryCount;
	uint16_t i;
	int file;

	cdPath[0] = File_GetCdDriveLetter();
	cdPath[1] = ':';
	cdPath[2] = '\\';
	g_unusedFlightSwRotSpriteInitWord = 0;
	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		g_spriteGroups[i].groupId = -1;
	}
	for (i = 0; i < SPRITE_RESOURCE_MAX_CATALOG; ++i) {
		g_spriteCatalog[i].groupId = SPRITE_RESOURCE_INVALID_GROUP;
	}

	strncpy(g_resdataPath, listFile, sizeof(g_resdataPath));
	file = _lopen(g_resdataPath, 0);
	if (file == -1) {
		return -1;
	}
	listSize = _lread(file, listBuffer, sizeof(listBuffer));
	_lclose(file);

	catalogIndex = 0;
	g_resourceFileCount = 0;
	listOffset = 0;
	while (listOffset < listSize) {
		pathLength = 0;
		while (listBuffer[listOffset] != '\n') {
			path[pathLength++] = listBuffer[listOffset++];
		}
		++listOffset;
		path[pathLength - 1] = '\0';

		file = _lopen(path, 0);
		if (file == -1) {
			strcpy(cdPath + 3, path);
			file = _lopen(cdPath, 0);
		}
		if (file != -1) {
			if (_lread(file, &datHeader, sizeof(datHeader)) == (unsigned int)-1) {
				return -1;
			}
			if (datHeader.format == 0) {
				if (_lread(file, &entry12, sizeof(entry12)) == (unsigned int)-1) {
					return -1;
				}
				entryCount = entry12.groupId;
				for (i = 0; i < entryCount; ++i) {
					if (_lread(file, &entry12, sizeof(entry12)) == (unsigned int)-1) {
						return -1;
					}
					catalogEntry.groupId = entry12.groupId;
					catalogEntry.spriteCount = entry12.spriteCount;
					catalogEntry.dataBytes = entry12.dataBytes;
					g_spriteCatalog[catalogIndex++] = catalogEntry;
				}
			} else {
				if (_lread(file, &entry24, sizeof(entry24)) == (unsigned int)-1) {
					return -1;
				}
				entryCount = entry24.groupId;
				for (i = 0; i < entryCount; ++i) {
					if (_lread(file, &entry24, sizeof(entry24)) == (unsigned int)-1) {
						return -1;
					}
					catalogEntry.groupId = entry24.groupId;
					catalogEntry.spriteCount = entry24.spriteCount;
					catalogEntry.dataBytes = entry24.dataBytes + 4 * entry24.colorCount;
					g_spriteCatalog[catalogIndex++] = catalogEntry;
				}
			}
			_lclose(file);
		}

		catalogEntry.groupId = SPRITE_RESOURCE_INVALID_GROUP;
		catalogEntry.spriteCount = 0;
		catalogEntry.dataBytes = 0;
		g_spriteCatalog[catalogIndex++] = catalogEntry;
		++g_resourceFileCount;
	}

	return 0;
#endif
}

// FUNCTION: XWA 0x4CD680
void SpriteResource_FreeGroups(void) {
#ifdef XWA_MODERN
	XwaSpriteGroups_FreeAll();
#else
	int i;
	SpriteGroup* group;

	group = g_spriteGroups;
	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i, ++group) {
		if ((uint16_t)group->groupId != SPRITE_RESOURCE_INVALID_GROUP) {
			if (group->lockState == 1) {
				GlobalUnlock(group->hGlobal);
			}
			GlobalFree(group->hGlobal);
		}
	}
#endif
}

// FUNCTION: XWA 0x4CD6C0
int16_t SpriteResource_LoadGroup(int16_t groupId) {
#ifdef XWA_MODERN
	return XwaSpriteGroups_Load(groupId);
#else
	unsigned char listBuffer[SPRITE_RESOURCE_LIST_READ_LIMIT];
	SpriteResourceDirectoryEntry12 entries12[64];
	SpriteResourceDirectoryEntry24 entries24[64];
	char path[256];
	char cdPath[259];
	SpriteResourceDatHeader datHeader;
	SpriteResourceDirectoryHeader12 directoryHeader12;
	SpriteResourceDirectoryHeader24 directoryHeader24;
	SpriteResourceSpriteHeader spriteHeader;
	unsigned char* dataCursor;
	int discardedBytes;
	uint16_t groupIndex;
	int indexSize;
	int dataSize;
	uint16_t discardable;
	uint16_t listOffset;
	uint16_t catalogOffset;
	uint16_t fileIndex;
	uint16_t i;
	int listFile;
	int dataUsed;
	int paletteBytes;

	cdPath[0] = File_GetCdDriveLetter();
	cdPath[1] = ':';
	cdPath[2] = '\\';
	indexSize = 0;
	for (groupIndex = 0; groupIndex < SPRITE_RESOURCE_MAX_GROUPS; ++groupIndex) {
		if (g_spriteGroups[groupIndex].groupId == groupId) {
			return (int16_t)groupIndex;
		}
	}

	for (groupIndex = 0; groupIndex < SPRITE_RESOURCE_MAX_GROUPS; ++groupIndex) {
		if (g_spriteGroups[groupIndex].groupId == -1) {
			break;
		}
	}
	if (groupIndex < SPRITE_RESOURCE_MAX_GROUPS) {

		g_spriteGroups[groupIndex].groupId = groupId;
		g_spriteGroups[groupIndex].spriteCount = 0;
		g_spriteGroups[groupIndex].lockState = 3;
		dataSize = 0;
		for (i = 0; i < SPRITE_RESOURCE_MAX_CATALOG; ++i) {
			if (g_spriteCatalog[i].groupId == (uint16_t)groupId) {
				dataSize += g_spriteCatalog[i].dataBytes;
				indexSize += SPRITE_RESOURCE_INDEX_ENTRY_SIZE * g_spriteCatalog[i].spriteCount;
			}
		}

		g_spriteGroups[groupIndex].indexSize = indexSize;
		dataSize += indexSize;
		g_spriteGroups[groupIndex].dataSize = dataSize;
		if (dataSize == 0) {
			g_spriteGroups[groupIndex].groupId = -1;
			return SPRITE_RESOURCE_GROUP_NOT_FOUND;
		}

		discardable = groupId & 0x8000;
		g_spriteGroups[groupIndex].hGlobal = GlobalAlloc((uint16_t)(discardable != 0 ? 0x102 : 2), dataSize);
		g_spriteGroups[groupIndex].indexBase = GlobalLock(g_spriteGroups[groupIndex].hGlobal);
		g_spriteGroups[groupIndex].dataBase = g_spriteGroups[groupIndex].indexBase + indexSize;
		dataCursor = g_spriteGroups[groupIndex].dataBase;
		g_spriteGroups[groupIndex].lockState = 1;
		discardedBytes = 0;

		listFile = _lopen(g_resdataPath, 0);
		if (listFile == -1) {
			return -1;
		}
		_lread(listFile, listBuffer, sizeof(listBuffer));
		_lclose(listFile);

		listOffset = 0;
		catalogOffset = 0;
		dataUsed = 0;
		for (fileIndex = 0; fileIndex < g_resourceFileCount; ++fileIndex) {
			uint16_t pathLength = 0;
			uint16_t containsGroup = 0;

			while (listBuffer[listOffset] != '\n') {
				path[pathLength++] = listBuffer[listOffset++];
			}
			++listOffset;
			path[pathLength - 1] = '\0';

			while (g_spriteCatalog[catalogOffset].groupId != SPRITE_RESOURCE_INVALID_GROUP) {
				if (g_spriteCatalog[catalogOffset].groupId == (uint16_t)groupId) {
					containsGroup = 1;
				}
				++catalogOffset;
			}
			++catalogOffset;

			if (containsGroup == 1) {
				int datFile = _lopen(path, 0);
				uint16_t entryCount;
				uint16_t entryIndex;
				uint16_t spriteCount;
				uint16_t spriteIndex;

				if (datFile == -1) {
					strcpy(cdPath + 3, path);
					datFile = _lopen(cdPath, 0);
					if (datFile == -1) {
						return -1;
					}
				}

				if (_lread(datFile, &datHeader, sizeof(datHeader)) == (unsigned int)-1) {
					return -1;
				}
				if (datHeader.format == 0) {
					if (_lread(datFile, &directoryHeader12, sizeof(directoryHeader12)) == (unsigned int)-1) {
						return -1;
					}
					entryCount = directoryHeader12.entryCount;
					if (_lread(datFile, entries12, sizeof(entries12[0]) * entryCount) == (unsigned int)-1) {
						return -1;
					}
					for (entryIndex = 0; entryIndex < entryCount; ++entryIndex) {
						if (entries12[entryIndex].groupId == (uint16_t)groupId) {
							break;
						}
					}
				} else {
					if (_lread(datFile, &directoryHeader24, sizeof(directoryHeader24)) == (unsigned int)-1) {
						return -1;
					}
					entryCount = directoryHeader24.entryCount;
					if (_lread(datFile, entries24, sizeof(entries24[0]) * entryCount) == (unsigned int)-1) {
						return -1;
					}
					for (entryIndex = 0; entryIndex < entryCount; ++entryIndex) {
						if (entries24[entryIndex].groupId == (uint16_t)groupId) {
							break;
						}
					}
				}

				if (entryIndex >= entryCount) {
					_lclose(datFile);
					return SPRITE_RESOURCE_GROUP_NOT_FOUND;
				}

				if (datHeader.format == 0) {
					if (entries12[entryIndex].dataOffset != 0) {
						_llseek(datFile, entries12[entryIndex].dataOffset, SEEK_CUR);
					}
					spriteCount = entries12[entryIndex].spriteCount;
				} else {
					if (entries24[entryIndex].dataOffset != 0) {
						_llseek(datFile, entries24[entryIndex].dataOffset, SEEK_CUR);
					}
					spriteCount = entries24[entryIndex].spriteCount;
				}

				for (spriteIndex = 0; spriteIndex < spriteCount; ++spriteIndex) {
					unsigned char* spriteStart;
					unsigned char* payloadStart;
					unsigned char* headerByte;
					uint16_t insertIndex;
					uint16_t currentCount;
					int byteIndex;

					_lread(datFile, &spriteHeader, sizeof(spriteHeader));
					spriteStart = dataCursor;
					if (spriteHeader.groupId == (uint16_t)groupId) {

						headerByte = (unsigned char*)&spriteHeader;
						for (byteIndex = sizeof(spriteHeader); byteIndex != 0; --byteIndex) {
							*dataCursor++ = *headerByte++;
						}
						payloadStart = dataCursor;
						_hread(datFile, payloadStart, spriteHeader.pixelDataSize);
						dataCursor = payloadStart + spriteHeader.pixelDataSize;
						switch (spriteHeader.type) {
							case 7:
							case 9:
							case 11:
							case 13:
							case 15:
							case 17:
							case 19:
							case 21:
							case 23: {
								SpritePayload* payload = (SpritePayload*)payloadStart;
								unsigned char* rgb = payloadStart + payload->colorTable24Offset;
								uint16_t* palette = (uint16_t*)dataCursor;
								unsigned int colorCount = payload->colorCount;
								unsigned int colorIndex;
								int red;
								int green;
								int blue;
								int color;

								if (Display_IsPixelFormat555()) {
									for (colorIndex = 0; colorIndex < colorCount; ++colorIndex) {
										red = rgb[0] >> 3;
										green = rgb[1] >> 3;
										blue = rgb[2] >> 3;
										color = (red << 10) | (green << 5) | blue;
										*palette++ = (uint16_t)color;
										rgb += 3;
									}
								} else {
									for (colorIndex = 0; colorIndex < colorCount; ++colorIndex) {
										red = rgb[0] >> 3;
										green = rgb[1] >> 2;
										blue = rgb[2] >> 3;
										color = (red << 11) | (green << 5) | blue;
										*palette++ = (uint16_t)color;
										rgb += 3;
									}
								}
								paletteBytes = 2 * colorCount;
								dataCursor += paletteBytes;
								break;
							}
							case 24:
							case 25:
							default:
								paletteBytes = 0;
								break;
						}

						currentCount = g_spriteGroups[groupIndex].spriteCount;
						insertIndex = 0;
						if (currentCount != 0) {
							for (; insertIndex < currentCount; ++insertIndex) {
								if (spriteHeader.spriteId <
									((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex]
										 .indexBase)[insertIndex]
										.spriteId) {
									break;
								}
							}
							if (insertIndex != currentCount &&
								spriteHeader.spriteId !=
									((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex]
										 .indexBase)[insertIndex - 1]
										.spriteId) {
								i = currentCount + 1;
								while (i-- > insertIndex) {
									((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex].indexBase)[i] =
										((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex]
											 .indexBase)[i - 1];
								}
							}
						}

						if (currentCount != 0 &&
							((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex].indexBase)[insertIndex - 1]
									.spriteId == spriteHeader.spriteId) {
							discardedBytes += dataCursor - spriteStart;
							dataCursor = spriteStart;
						} else {
							((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex].indexBase)[insertIndex]
								.spriteId = spriteHeader.spriteId;
							((SpriteResourceIndexEntry*)g_spriteGroups[groupIndex].indexBase)[insertIndex]
								.dataOffset = dataUsed;
							++g_spriteGroups[groupIndex].spriteCount;
							dataUsed += spriteHeader.pixelDataSize + paletteBytes + sizeof(spriteHeader);
						}
					} else {
						_llseek(datFile, spriteHeader.pixelDataSize, SEEK_CUR);
					}
				}

				_lclose(datFile);
			}
		}

		GlobalUnlock(g_spriteGroups[groupIndex].hGlobal);
		g_spriteGroups[groupIndex].lockState = 2;
		if (discardedBytes != 0) {
			unsigned char* resized;

			g_spriteGroups[groupIndex].dataSize -= discardedBytes;
			resized = GlobalReAlloc(g_spriteGroups[groupIndex].hGlobal, g_spriteGroups[groupIndex].dataSize,
									(uint16_t)(discardable != 0 ? 0x102 : 2));
			if (resized == NULL) {
				return SPRITE_RESOURCE_REALLOC_FAILED;
			}
			g_spriteGroups[groupIndex].hGlobal = resized;
		}

		return (int16_t)groupIndex;
	}
	return SPRITE_RESOURCE_NO_FREE_GROUP;
#endif
}

// FUNCTION: XWA 0x4CDE40
int16_t SpriteResource_UnloadGroup(int16_t groupId) {
#ifdef XWA_MODERN
	return XwaSpriteGroups_Unload(groupId);
#else
	uint16_t index;

	for (index = 0; index < SPRITE_RESOURCE_MAX_GROUPS; ++index) {
		if (g_spriteGroups[index].groupId == groupId) {
			break;
		}
	}

	if (index < SPRITE_RESOURCE_MAX_GROUPS) {
		if (g_spriteGroups[index].lockState == 1) {
			if (!GlobalUnlock(g_spriteGroups[index].hGlobal)) {
				g_spriteGroups[index].lockState = 2;
			} else {
				return SPRITE_RESOURCE_GROUP_STILL_LOCKED;
			}
		}

		GlobalFree(g_spriteGroups[index].hGlobal);
		g_spriteGroups[index].groupId = -1;
		return 0;
	}

	return SPRITE_RESOURCE_GROUP_NOT_FOUND;
#endif
}

// FUNCTION: XWA 0x4CDED0
Sprite* SpriteResource_ResolveSprite(int16_t groupId, uint16_t spriteId) {
	uint16_t i;
	uint16_t groupIndex;
	uint16_t targetSpriteId;
	SpriteResourceIndexEntry* indexBase;
	uint16_t spriteCount;
	uint16_t index;
	int attempts;
	int found;

	found = 0;

	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		if (g_spriteGroups[i].groupId == groupId) {
			break;
		}
	}

	if (i < SPRITE_RESOURCE_MAX_GROUPS) {
		groupIndex = i;
	} else {
		groupIndex = (uint16_t)SpriteResource_LoadGroup(groupId);
	}

	if (groupIndex >= SPRITE_RESOURCE_MAX_GROUPS) {
		return NULL;
	}

	if (g_spriteGroups[groupIndex].lockState - 1 != 0) {
		unsigned char* lockedMemory;

#ifndef XWA_MODERN
		if (g_spriteGroups[groupIndex].hGlobal != NULL) {
			lockedMemory = GlobalLock(g_spriteGroups[groupIndex].hGlobal);
		} else {
			lockedMemory = NULL;
		}
#else
		lockedMemory = g_spriteGroups[groupIndex].hGlobal;
#endif
		if (lockedMemory == NULL) {
			g_spriteGroups[groupIndex].groupId = -1;
			groupIndex = (uint16_t)SpriteResource_LoadGroup(groupId);
			if (groupIndex >= 0xfff0u) {
				return NULL;
			}

#ifndef XWA_MODERN
			lockedMemory = GlobalLock(g_spriteGroups[groupIndex].hGlobal);
#else
			lockedMemory = g_spriteGroups[groupIndex].hGlobal;
#endif
			if (lockedMemory == NULL) {
				return NULL;
			}
		}

		g_spriteGroups[groupIndex].indexBase = lockedMemory;
		g_spriteGroups[groupIndex].dataBase = lockedMemory + g_spriteGroups[groupIndex].indexSize;
		g_spriteGroups[groupIndex].lockState = 1;
	}

	spriteCount = g_spriteGroups[groupIndex].spriteCount;
	targetSpriteId = spriteId;
	indexBase = (SpriteResourceIndexEntry*)g_spriteGroups[groupIndex].indexBase;
	index = spriteCount >> 1;
	groupId = index;
	attempts = 16;

	for (;;) {
		uint16_t indexedSpriteId = indexBase[index].spriteId;

		if (indexedSpriteId == targetSpriteId) {
			found = 1;
			break;
		}

		if (indexedSpriteId > targetSpriteId) {
			groupId = (uint16_t)groupId >> 1;
			if ((uint16_t)groupId == 0) {
				groupId = 1;
			}
			index -= (uint16_t)groupId;
			if (index >= 0x8000u) {
				index = 0;
			}
		} else {
			groupId = (uint16_t)groupId >> 1;
			if ((uint16_t)groupId == 0) {
				groupId = 1;
			}
			index += (uint16_t)groupId;
			if (index >= spriteCount) {
				index = spriteCount - 1;
			}
		}

		if (attempts-- == 0) {
			break;
		}
	}

	if (found == 1) {
		return (Sprite*)(g_spriteGroups[groupIndex].dataBase + indexBase[index].dataOffset);
	}

	for (index = 0; index < spriteCount; ++index) {
		if (indexBase[index].spriteId == targetSpriteId) {
			break;
		}
	}

	if (index < spriteCount) {
		return (Sprite*)(g_spriteGroups[groupIndex].dataBase + indexBase[index].dataOffset);
	}

	return NULL;
}

// FUNCTION: XWA 0x4CE080
void* SpriteResource_GetRowData(Sprite* sprite) {
	void* rowData = NULL;

	if (sprite != NULL) {
		switch (sprite->type) {
			case 7:
			case 9:
			case 11:
			case 13:
			case 15:
			case 17:
			case 19:
			case 21:
			case 23:
			case 24:
			case 25: {
				SpritePayload* payload = (SpritePayload*)sprite->pixels;

				return (unsigned char*)payload + payload->rowDataOffset;
			}
			default:
				rowData = sprite->pixels;
				break;
		}
	}

	return rowData;
}

// FUNCTION: XWA 0x4CF920
uint16_t SpriteResource_GetGroupSpriteCount(int16_t groupId) {
	uint16_t i;
	uint16_t groupIndex;
	uint16_t spriteCount;

	for (i = 0; i < SPRITE_RESOURCE_MAX_GROUPS; ++i) {
		if (g_spriteGroups[i].groupId == groupId) {
			break;
		}
	}

	if (i < SPRITE_RESOURCE_MAX_GROUPS) {
		groupIndex = i;
	} else {
		groupIndex = SpriteResource_LoadGroup(groupId);
	}

	if (groupIndex < SPRITE_RESOURCE_MAX_GROUPS) {
		spriteCount = (uint16_t)g_spriteGroups[groupIndex].spriteCount;
	} else {
		spriteCount = 0xffff;
	}

	return spriteCount;
}
