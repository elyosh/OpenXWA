#ifndef XWA_NET_DIRECTPLAY_PRIVATE_H
#define XWA_NET_DIRECTPLAY_PRIVATE_H

#include "aeron/compat/win_types.h"
#include "xwa/net/net_types.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaDirectPlay4 XwaDirectPlay4;

typedef struct XwaDirectPlayName {
	uint32_t size;
	uint32_t flags;
	const char* shortName;
	const char* longName;
} XwaDirectPlayName;

typedef int(AERON_DXAPI* XwaDirectPlayEnumPlayersCallback)(int32_t playerId, uint32_t playerType,
														   const XwaDirectPlayName* name, uint32_t flags,
														   void* context);

typedef struct XwaDirectPlay4Vtbl {
	void* reserved0[2];
	uint32_t(AERON_DXAPI* Release)(XwaDirectPlay4* self);
	HRESULT(AERON_DXAPI* AddPlayerToGroup)(XwaDirectPlay4* self, int32_t groupId, int32_t playerId);
	HRESULT(AERON_DXAPI* Close)(XwaDirectPlay4* self);
	HRESULT(AERON_DXAPI* CreateGroup)(XwaDirectPlay4* self, int32_t* outGroupId, void* name, void* data,
									  uint32_t dataSize, uint32_t flags);
	void* reserved6;
	HRESULT(AERON_DXAPI* DeletePlayerFromGroup)(XwaDirectPlay4* self, int32_t groupId, int32_t playerId);
	void* reserved8;
	HRESULT(AERON_DXAPI* DestroyPlayer)(XwaDirectPlay4* self, int32_t playerId);
	void* reserved10[2];
	HRESULT(AERON_DXAPI* EnumPlayers)(XwaDirectPlay4* self, XwaGuid* sessionInstance,
									  XwaDirectPlayEnumPlayersCallback callback, void* context,
									  uint32_t flags);
	void* reserved13;
	HRESULT(AERON_DXAPI* GetCaps)(XwaDirectPlay4* self, void* caps, uint32_t flags);
	void* reserved15[10];
	HRESULT(AERON_DXAPI* Receive)(XwaDirectPlay4* self, int32_t* fromPlayerId, int32_t* toPlayerId,
								  uint32_t flags, void* data, uint32_t* dataSize);
	HRESULT(AERON_DXAPI* Send)(XwaDirectPlay4* self, int32_t fromPlayerId, int32_t toPlayerId, uint32_t flags,
							   void* data, uint32_t dataSize);
	void* reservedAfterSend[3];
	HRESULT(AERON_DXAPI* SetPlayerName)(XwaDirectPlay4* self, uint32_t playerId, XwaDirectPlayName* name,
										uint32_t flags);
} XwaDirectPlay4Vtbl;

struct XwaDirectPlay4 {
	const XwaDirectPlay4Vtbl* lpVtbl;
};

#ifdef __cplusplus
}
#endif

#endif
