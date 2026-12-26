#ifndef XWA_RUNTIME_OBJECT_LIST_H
#define XWA_RUNTIME_OBJECT_LIST_H

#include "xwa/flight/object/object.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The slots of the regions that hold an object, in order. The table has thousands of slots and most are
   empty, so code that goes through the objects several times makes this list once. */
typedef struct XwaObjectSlotList {
	uint32_t count;
	uint16_t slots[XWA_MAX_OBJECTS];
} XwaObjectSlotList;

void XwaObjectSlotList_Fill(XwaObjectSlotList* list);

#ifdef __cplusplus
}
#endif

#endif
