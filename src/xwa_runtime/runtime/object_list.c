#include "xwa_runtime/runtime/object_list.h"

void XwaObjectSlotList_Fill(XwaObjectSlotList* list) {
	uint32_t count = 0;
	uint32_t slot;

	for (slot = 0; g_objectTable != NULL && slot < g_regionObjectSlotEnd; ++slot) {
		list->slots[count] = (uint16_t)slot;
		count += g_objectTable[slot].objectType != OBJ_None;
	}
	list->count = count;
}
