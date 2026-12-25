#ifndef XWA_ASSETS_SPRITE_RESOURCE_H
#define XWA_ASSETS_SPRITE_RESOURCE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	SPRITE_RESOURCE_MAX_GROUPS = 200,
	SPRITE_RESOURCE_MAX_CATALOG = 1000,
	SPRITE_RESOURCE_GROUP_NOT_FOUND = -2,
	SPRITE_RESOURCE_NO_FREE_GROUP = -3,
	SPRITE_RESOURCE_REALLOC_FAILED = -14,
	SPRITE_RESOURCE_GROUP_STILL_LOCKED = -16,
};

/* The sprites of the resource files. */
#pragma pack(push, 1)
typedef struct Sprite {
	uint16_t type;
	uint16_t width;
	uint16_t height;
	uint16_t colorKey;
	uint16_t field8;
	uint16_t groupId;
	uint16_t spriteId;
	uint32_t pixelDataSize;
	uint8_t pixels[1]; /* pixelDataSize bytes */
} Sprite;

typedef struct SpritePayload {
	uint32_t payloadSize;
	uint32_t colorTable24Offset;
	uint32_t rowDataOffset;
	uint32_t palette16Offset;
	uint32_t field22;
	uint32_t field26;
	uint32_t anchorX;
	uint32_t anchorY;
	uint32_t field32;
	uint32_t field36;
	uint32_t colorCount;
} SpritePayload;

typedef struct SpriteResourceIndexEntry {
	uint16_t spriteId;
	uint32_t dataOffset;
	uint16_t unused;
} SpriteResourceIndexEntry;
#pragma pack(pop)

typedef char sprite_size[(sizeof(Sprite) == 19) ? 1 : -1];
typedef char sprite_payload_size[(sizeof(SpritePayload) == 44) ? 1 : -1];
typedef char sprite_resource_index_entry_size[(sizeof(SpriteResourceIndexEntry) == 8) ? 1 : -1];

typedef struct SpriteCatalogEntry {
	uint16_t groupId;
	uint16_t spriteCount;
	uint32_t dataBytes;
} SpriteCatalogEntry;

typedef struct SpriteGroup {
	int16_t groupId;
	int16_t spriteCount;
	int32_t indexSize;
	int32_t dataSize;
	unsigned char* hGlobal;
	int16_t lockState;
	unsigned char* indexBase;
	unsigned char* dataBase;
} SpriteGroup;

extern char g_resdataPath[256];
extern uint16_t g_resourceFileCount;
extern uint16_t g_unusedFlightSwRotSpriteInitWord;
extern SpriteCatalogEntry g_spriteCatalog[SPRITE_RESOURCE_MAX_CATALOG];
extern SpriteGroup g_spriteGroups[SPRITE_RESOURCE_MAX_GROUPS];

int16_t SpriteResource_LoadCatalog(char* listFile);
void SpriteResource_FreeGroups(void);
int16_t SpriteResource_LoadGroup(int16_t groupId);
int16_t SpriteResource_UnloadGroup(int16_t groupId);
Sprite* SpriteResource_ResolveSprite(int16_t groupId, uint16_t spriteId);
void* SpriteResource_GetRowData(Sprite* sprite);
uint16_t SpriteResource_GetGroupSpriteCount(int16_t groupId);

#ifdef __cplusplus
}
#endif

#endif
