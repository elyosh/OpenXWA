#ifndef XWA_FLIGHT_OBJECT_STATIC_H
#define XWA_FLIGHT_OBJECT_STATIC_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void RenderNonCraftSceneObject(uint16_t objectIndex);
uint16_t static_laserstaticcollide(unsigned int sourceObjIdx, unsigned int staticObjIdx);
void static_laserhitstatic(unsigned int sourceObjIdx, unsigned int staticObjIdx, unsigned int hitComponentId);
void laser_UpdateMineWeaponFire(int mineObjIdx);

#ifdef __cplusplus
}
#endif

#endif
