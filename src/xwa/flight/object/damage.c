#include "xwa/flight/object/damage.h"

#include "xwa/assets/model_mesh.h"
#include "xwa/assets/string_table.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/input/dinput.h"
#include "xwa/math/trig2.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/random.h"
#include "xwa_runtime/compat/win32_api.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/effect_records.h"
#endif

#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
	DAMAGE_MFD_KEY_PREVIOUS_SYSTEM = 0x00a6,
	DAMAGE_MFD_KEY_NEXT_SYSTEM = 0x00a7,
	DAMAGE_MFD_KEY_MOVE_TO_TOP = 0x00c1,
};

// GLOBAL: XWA 0x631864
int16_t g_damageMfdLastSelectedSystemId;
// GLOBAL: XWA 0x631868
int16_t g_damageMfdDamagedSystemCountCached;
// GLOBAL: XWA 0x63186C
int16_t g_damageMfdSelectedRowY;
// GLOBAL: XWA 0x631870
int16_t g_damageMfdRightPaneRedrawPending;
// GLOBAL: XWA 0x631874
int16_t g_damageMfdForceAllSystemsDamaged;
// GLOBAL: XWA 0x8D9404
int16_t g_damageMfdSelectedSystemId;

// GLOBAL: XWA 0x5AE200
const uint16_t g_subsystemRepairDuration[10] = {
	15u, 15u, 20u, 25u, 20u, 15u, 20u, 20u, 20u, 50u,
};

// GLOBAL: XWA 0x5AE218
// HUD-feature mask bit selected for a random failure slot (16 random buckets).
const uint16_t g_subsystemFailureHudMaskByRandomSlot[16] = {
	512u, 16u, 32u, 2u, 1024u, 384u, 16u, 8u, 2048u, 384u, 32u, 2u, 4096u, 1u, 32u, 8u,
};

// FUNCTION: XWA 0x4235D0
int16_t Damage_FindAdjacentDamagedSystem(int16_t currentSystemIdx, uint16_t directionStep) {
	CraftData* craft;
	uint8_t systemByDisplaySlot[10];
	int fillSystemIdx;
	uint16_t previousDamagedSystem;
	int displaySlot;

	craft = NULL;
	if (g_players[g_localPlayer].objectIndex != 0xffffu) {
		MobileObject* mobj;

		mobj = g_objectTable[g_players[g_localPlayer].objectIndex].mobj;
		if (mobj != NULL) {
			craft = mobj->pCraft;
		}
	}

	if (craft == NULL) {
		OutputDebugStringA("NULL Craft data pointer in nextsystem() in Damage.c\n");
		return 0;
	}

	for (fillSystemIdx = 0; fillSystemIdx < 10; ++fillSystemIdx) {
		systemByDisplaySlot[craft->systemDisplaySlotBySystem[fillSystemIdx]] = (uint8_t)fillSystemIdx;
	}

	previousDamagedSystem = 0xffffu;
	displaySlot = 0;
	while (1) {
		if (craft->systemHealth[systemByDisplaySlot[displaySlot]] == 0) {
			if (systemByDisplaySlot[displaySlot] == currentSystemIdx) {
				break;
			}
			previousDamagedSystem = systemByDisplaySlot[displaySlot];
		}

		++displaySlot;
		if (displaySlot >= 10) {
			return 0;
		}
	}

	if (directionStep == 0xffffu) {
		if (previousDamagedSystem != 0xffffu) {
			return previousDamagedSystem;
		}

		for (displaySlot = 9; displaySlot >= 0; --displaySlot) {
			if (craft->systemHealth[systemByDisplaySlot[displaySlot]] != 0) {
				return (int16_t)systemByDisplaySlot[displaySlot];
			}
		}
		return (int16_t)systemByDisplaySlot[9];
	}

	for (++displaySlot; displaySlot < 10; ++displaySlot) {
		if (craft->systemHealth[systemByDisplaySlot[displaySlot]] == 0) {
			return (int16_t)systemByDisplaySlot[displaySlot];
		}
	}

	for (displaySlot = 0; displaySlot < 10; ++displaySlot) {
		if (craft->systemHealth[systemByDisplaySlot[displaySlot]] != 0) {
			return (int16_t)systemByDisplaySlot[displaySlot];
		}
	}

	for (displaySlot = 0; displaySlot < 10; ++displaySlot) {
		if (craft->systemHealth[systemByDisplaySlot[displaySlot]] == 0) {
			return (int16_t)systemByDisplaySlot[displaySlot];
		}
	}

	return currentSystemIdx;
}

// FUNCTION: XWA 0x422B70
void Damage_DisplayMfdPage(int mfdSide, void* mfdTexPixels) {
	CraftData* craft;
	uint16_t systemByDisplaySlot[10];
	unsigned int systemIdx;
	int16_t systemNumber;
	int damagedSystemCount;
	int16_t allSystemsOk;
	uint16_t paneWidth;
	uint16_t paneHeight;
	int lineStep;
	int rowY;
	int rowBottom;
	int displaySlot;

	craft = NULL;
	if (g_players[g_localPlayer].mapCameraState != 0) {
		unsigned int altViewObjectIdx;

		altViewObjectIdx = (unsigned int)g_players[g_localPlayer].altViewObjectIdx;
		if (altViewObjectIdx >= g_activeRegionObjectSlotStart &&
			altViewObjectIdx < g_activeRegionCraftObjectSlotEnd &&
			g_objectTable[altViewObjectIdx].objectType != OBJ_None) {
			MobileObject* mobj;

			mobj = g_objectTable[altViewObjectIdx].mobj;
			if (mobj != NULL) {
				craft = mobj->pCraft;
			}
		}
	} else {
		MobileObject* mobj;

		mobj = g_objectTable[g_players[g_localPlayer].objectIndex].mobj;
		if (mobj != NULL) {
			craft = mobj->pCraft;
		}
	}
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DisplayDamage()\n");
		return;
	}

	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdPaneWidth - g_hudMfdTextInsetX),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdTexPixels, g_hudMfdPaneWidth, g_hudMfdPaneHeight,
								 g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
	}

	for (systemNumber = 0; systemNumber < 10; ++systemNumber) {
		systemByDisplaySlot[craft->systemDisplaySlotBySystem[systemNumber]] = (uint16_t)systemNumber;
	}

	if (g_damageMfdForceAllSystemsDamaged != 0) {
		for (displaySlot = 0; displaySlot < 10; ++displaySlot) {
			systemIdx = systemByDisplaySlot[displaySlot];
			craft->systemHealth[systemIdx] = 0;
			craft->systemTimer[systemIdx] = g_subsystemRepairDuration[systemIdx];
		}
		g_damageMfdForceAllSystemsDamaged = 0;
	}

	allSystemsOk = 1;
	damagedSystemCount = 0;
	for (displaySlot = 0; displaySlot < 10; ++displaySlot) {
		systemIdx = systemByDisplaySlot[displaySlot];
		if (craft->systemHealth[systemIdx] == 0 &&
			(g_subsystemIdToFlag[systemIdx] & craft->systemFlags) != 0) {
			allSystemsOk = 0;
			++damagedSystemCount;
		}
	}

	FlightText_SetClipRect(0, 0, g_hudMfdPaneWidth, g_hudMfdPaneHeight);
	FlightText_SetCursor(0, 0);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (allSystemsOk) {
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetColor(0x52u);
		{
			int cursorY;

			cursorY = (g_hudMfdPaneHeight >> 1) - g_flightFontLineHeight;
			FlightText_SetCursor(0, (int16_t)cursorY);
		}
		FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_ALL_SYSTEMS_GO]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
			return;
		}
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(mfdTexPixels, g_flightColorEscapeBypassChar, 0, 0, 5u,
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), g_hudMfdPaneWidth,
								  g_hudMfdPaneHeight,
								  (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
			return;
		}
		Blit16ToFlightSurface(mfdTexPixels, g_flightColorEscapeBypassChar, 0, 0,
							  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
							  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), g_hudMfdPaneWidth,
							  g_hudMfdPaneHeight, (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
		return;
	}

	lineStep = g_flightFontLineHeight - (int)(g_flightHudScaleFactor * -2.0f);
	paneWidth = g_hudMfdPaneWidth;
	paneHeight = g_hudMfdPaneHeight;
	if ((mfdSide == 1 && g_mfdLeftNeedsRedraw) || (mfdSide == 2 && g_mfdRightNeedsRedraw)) {
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetColor(0x46u);
		FlightText_SetCursor(0, 0);
		FlightText_DrawStringCentered(g_strDamageSystemNames[10]);
		if (mfdSide == 1) {
			g_mfdLeftNeedsRedraw = 0;
		} else if (mfdSide == 2) {
			g_mfdRightNeedsRedraw = 0;
		}
	}
	if (g_useHardware3D) {
		FlightText_SetColor(0x46u);
		FlightText_SetCursor(0, 0);
		FlightText_DrawStringCentered(g_strDamageSystemNames[10]);
	}

	rowY = 2 * lineStep;
	if (damagedSystemCount != g_damageMfdDamagedSystemCountCached) {
		FlightText_SetClipRect(0, rowY, paneWidth, paneHeight);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		if (mfdSide == 1 && g_players[g_localPlayer].mfd.page[2] == 3) {
			g_damageMfdRightPaneRedrawPending = 1;
		}
#ifdef XWA_MODERN
		if (g_damageMfdSelectedSystemId >= 0 && craft->systemHealth[g_damageMfdSelectedSystemId] != 0) {
#else
		if (craft->systemHealth[g_damageMfdSelectedSystemId] != 0) {
#endif
			g_damageMfdSelectedSystemId = -1;
		}
		g_damageMfdDamagedSystemCountCached = damagedSystemCount;
	}

	if (mfdSide == 2 && g_damageMfdRightPaneRedrawPending != 0) {
		FlightText_SetClipRect(0, rowY, paneWidth, paneHeight);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
	}

	if (mfdSide == g_players[g_localPlayer].mfd.activeIndex && g_flightPlayerCount == 1) {
		switch (g_currentActionKey) {
			case DAMAGE_MFD_KEY_PREVIOUS_SYSTEM: {
				int16_t candidateSystem;
				uint16_t candidateFlag;

				candidateSystem = g_damageMfdSelectedSystemId;
				do {
					candidateSystem = Damage_FindAdjacentDamagedSystem(candidateSystem, 0xffff);
					candidateFlag = g_subsystemIdToFlag[candidateSystem];
					if ((craft->systemFlags & candidateFlag) != 0 &&
						craft->systemHealth[candidateSystem] == 0) {
						g_damageMfdSelectedSystemId = candidateSystem;
					}
				} while ((craft->systemFlags & candidateFlag) == 0);
				break;
			}
			case DAMAGE_MFD_KEY_NEXT_SYSTEM: {
				int16_t candidateSystem;

				candidateSystem = g_damageMfdSelectedSystemId;
				do {
					candidateSystem = Damage_FindAdjacentDamagedSystem(candidateSystem, 1);
					if ((g_subsystemIdToFlag[candidateSystem] & craft->systemFlags) != 0 &&
						craft->systemHealth[candidateSystem] == 0) {
						g_damageMfdSelectedSystemId = candidateSystem;
					}
				} while ((g_subsystemIdToFlag[g_damageMfdSelectedSystemId] & craft->systemFlags) == 0);
				break;
			}
			case DAMAGE_MFD_KEY_MOVE_TO_TOP: {
				uint8_t selectedDisplaySlot;

#ifdef XWA_MODERN
				if (g_damageMfdSelectedSystemId < 0 || g_damageMfdSelectedSystemId >= 10) {
					break;
				}
#endif
				selectedDisplaySlot = craft->systemDisplaySlotBySystem[g_damageMfdSelectedSystemId];
				for (systemNumber = 0; systemNumber < 10; ++systemNumber) {
					if (craft->systemDisplaySlotBySystem[systemNumber] < selectedDisplaySlot) {
						++craft->systemDisplaySlotBySystem[systemNumber];
					}
				}
				craft->systemDisplaySlotBySystem[g_damageMfdSelectedSystemId] = 0;
			} break;
		}
	}

	for (systemNumber = 0; systemNumber < 10; ++systemNumber) {
		systemByDisplaySlot[craft->systemDisplaySlotBySystem[systemNumber]] = (uint16_t)systemNumber;
	}
	rowBottom = rowY + lineStep;

	for (displaySlot = 0; displaySlot < 10; ++displaySlot) {
		uint16_t systemId;
		uint16_t systemFlag;

		systemId = systemByDisplaySlot[displaySlot];
		if (craft->systemHealth[systemId] == 0) {
			systemFlag = g_subsystemIdToFlag[systemId];
			if ((systemFlag & craft->systemFlags) != 0) {
				FlightText_SetColor(0x4au);
				if (rowY + lineStep < (int)paneHeight) {
					CraftData* localCraft;
					int objectIndex;
					char str[6];

					FlightText_SetClipRect(0, rowY, paneWidth, rowBottom);
					FlightText_SetCursor(0, (int16_t)rowY);
					if (g_damageMfdSelectedSystemId == -1) {
						g_damageMfdLastSelectedSystemId = systemId;
						g_damageMfdSelectedSystemId = (int16_t)systemId;
					}
					if (g_damageMfdSelectedSystemId == systemId) {
						g_damageMfdSelectedRowY = rowY;
						FlightText_SetBackgroundColor(0x33u);
					} else {
						FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
					}

					localCraft = NULL;
					objectIndex = g_players[g_localPlayer].objectIndex;
					if (objectIndex != 0xffff) {
						MobileObject* localMobj;

						localMobj = g_objectTable[objectIndex].mobj;
						if (localMobj != NULL) {
							localCraft = localMobj->pCraft;
						}
					}
					if (localCraft == NULL) {
						OutputDebugStringA("NULL Craft data pointer in outputsystem() in Damage.c\n");
						continue;
					}

					if ((systemFlag & localCraft->systemFlags) == 0) {
						FlightText_SetColor(0x41u);
						if (g_useHardware3D && systemId == g_damageMfdSelectedSystemId) {
							FlightText_SetColor(0x46u);
						}
						str[0] = 'N';
						str[1] = '/';
						str[2] = 'A';
						str[3] = '\0';
					} else {
						if (localCraft->systemHealth[systemId] == 0) {
							uint8_t minutes;
							uint8_t seconds;

							FlightText_SetColor(0x4au);
							if (g_useHardware3D && systemId == g_damageMfdSelectedSystemId) {
								FlightText_SetColor(0x46u);
							}
							minutes = (uint8_t)(localCraft->systemTimer[systemId] / 60);
							seconds = (uint8_t)(localCraft->systemTimer[systemId] - 60 * minutes);
							str[0] = (char)('0' + minutes / 10);
							str[1] = (char)('0' + minutes - 10 * (minutes / 10));
							str[2] = ':';
							str[3] = (char)('0' + seconds / 10);
							str[4] = (char)('0' + seconds - 10 * (seconds / 10));
							str[5] = '\0';
						} else if (localCraft->systemHealth[systemId] == 100u) {
							FlightText_SetColor(0x52u);
							if (g_useHardware3D && systemId == g_damageMfdSelectedSystemId) {
								FlightText_SetColor(0x46u);
							}
							str[0] = '1';
							str[1] = '0';
							str[2] = '0';
							str[3] = '%';
							str[4] = '\0';
						} else {
							uint8_t tens;

							FlightText_SetColor(0x4eu);
							if (g_useHardware3D && systemId == g_damageMfdSelectedSystemId) {
								FlightText_SetColor(0x46u);
							}
							tens = (uint8_t)(localCraft->systemHealth[systemId] / 10);
							str[0] = (char)('0' + tens);
							str[1] = (char)('0' + localCraft->systemHealth[systemId] - 10 * tens);
							str[2] = '%';
							str[3] = '\0';
						}
					}

					if (!g_useHardware3D) {
						g_flightFillClipRectFn();
					}
					FlightText_DrawString(g_strDamageSystemNames[systemId]);
					g_flightDrawCharFn(10);
					FlightText_SetCursor(0, (int16_t)rowY);
					FlightText_DrawStringRightAligned(str);
					rowY += lineStep;
					rowBottom += lineStep;
				}
			}
		}
	}

	g_damageMfdLastSelectedSystemId = g_damageMfdSelectedSystemId;
	FlightText_SetShadowEnabled(0);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
		return;
	}

	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	if (mfdSide == 1) {
		Blit16ToFlightSurface(mfdTexPixels, g_flightColorEscapeBypassChar, 0, 0, 5u,
							  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), g_hudMfdPaneWidth,
							  g_hudMfdPaneHeight, (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
		return;
	}
	Blit16ToFlightSurface(mfdTexPixels, g_flightColorEscapeBypassChar, 0, 0,
						  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
						  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), g_hudMfdPaneWidth,
						  g_hudMfdPaneHeight, (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
}

// FUNCTION: XWA 0x41DB40
void Craft_DetachDamageableComponent(uint16_t sourceObjIdx, int detachAll, uint16_t componentIdx) {
	CraftData* sourceCraft;
	int meshCount;
	uint16_t meshIdx;

	fsfx_PlaySound(33, sourceObjIdx, (unsigned int)g_localPlayer);

	meshCount = ModelMesh_GetObjectTypeMeshCount(g_objectTable[sourceObjIdx].objectType);
	if ((uint16_t)meshCount <= 1u) {
		return;
	}

	sourceCraft = g_objectTable[sourceObjIdx].mobj->pCraft;
	for (meshIdx = 0; meshIdx < (uint16_t)meshCount; meshIdx++) {
		uint16_t detachedObjIdx;
		MobileObject* detachedMobj;
		uint16_t spinRate;
		uint16_t yawDelta;
		uint16_t pitchDelta;

		if (componentIdx != 0xffffu) {
			meshIdx = componentIdx;
		}

		if (sourceCraft != NULL && sourceCraft->componentState[meshIdx] == 0 &&
			ModelMesh_IsObjectTypeMeshDamageable(g_objectTable[sourceObjIdx].objectType, meshIdx)) {
			detachedObjIdx = Object_SpawnDetachedComponent(sourceObjIdx, (uint8_t)meshIdx);
			if (detachedObjIdx != 0xffffu) {
				if ((uint16_t)detachAll != 0u) {
					spinRate = GameRand();
					yawDelta = GameRand();
					pitchDelta = GameRand();
				} else {
					spinRate = (GameRand() & 0x3fff) + 0x4000;
					yawDelta = (GameRand() & 0x07ff) + 1024;
					pitchDelta = (GameRand() & 0x0fff) + 1024;
					if (GameRand() & 1) {
						spinRate = -spinRate;
						yawDelta = -yawDelta;
					}
					if (GameRand() & 1) {
						pitchDelta = -pitchDelta;
					}
				}

				detachedMobj = g_objectTable[detachedObjIdx].mobj;
				detachedMobj->speed += (GameRand() & 0x3f) + 18;
				g_objectTable[detachedObjIdx].mobj->rollImpulseRate = 0;
				g_objectTable[detachedObjIdx].mobj->spinRate = (int16_t)spinRate;
				g_objectTable[detachedObjIdx].mobj->spinRateFrac = 0;
				g_objectTable[detachedObjIdx].mobj->renderOffsetX =
					ModelMesh_GetComponentFocusX(g_objectTable[sourceObjIdx].objectType, meshIdx);
				g_objectTable[detachedObjIdx].mobj->renderOffsetY =
					ModelMesh_GetComponentFocusY(g_objectTable[sourceObjIdx].objectType, meshIdx);
				g_objectTable[detachedObjIdx].mobj->renderOffsetZ =
					ModelMesh_GetComponentFocusZ(g_objectTable[sourceObjIdx].objectType, meshIdx);
				MobileObject_SetRandomSpinAxis(detachedObjIdx);
				g_objectTable[detachedObjIdx].yaw += yawDelta;
				g_objectTable[detachedObjIdx].pitch += pitchDelta;
				if (g_objectTable[detachedObjIdx].pitch >= 0x8000u) {
					g_objectTable[detachedObjIdx].pitch = -g_objectTable[detachedObjIdx].pitch;
					g_objectTable[detachedObjIdx].yaw += 0x8000u;
				}
				g_objectTable[detachedObjIdx].mobj->orientMatrixDirty = 1;
				g_objectTable[detachedObjIdx].mobj->moveVectorDirty = 1;
				{
					uint16_t lifetimeRand = GameRand();

					if ((lifetimeRand & 0xe000u) == 0xe000u) {
						g_objectTable[detachedObjIdx].mobj->lifetimeTimer = lifetimeRand % 7080 + 20;
					} else {
						g_objectTable[detachedObjIdx].mobj->lifetimeTimer = lifetimeRand % 1416 + 1;
					}
				}

#ifdef XWA_MODERN
				/* The broken-off part's event, before the classic code tests whether the craft was drawn. Its
				   record has the part's mesh and its craft's model. */
				{
					XwaExplosionRecord detached;

					XwaEffectRecords_InitEvent(&detached, XWA_EFFECT_CAUSE_PART_DETACHED, detachedObjIdx);
					XwaEffectRecords_AddEvent(&detached);
				}
#endif
				if (g_useHardware3D && g_flightSideEffectsEnabled &&
					g_objRenderState[sourceObjIdx].drawnThisFrame) {
					Vec3f* outVertex;

					ModelMesh_PickRandomVertex(g_objectTable[sourceObjIdx].objectType, meshIdx, &outVertex);
					Particle_AttachEffectToObject(3, detachedObjIdx, outVertex, NULL);
				}

				sourceCraft->componentState[meshIdx] = 4;
				if (g_objectTable[detachedObjIdx].mobj != NULL &&
					g_objectTable[detachedObjIdx].mobj->pCraft != NULL) {
					g_objectTable[detachedObjIdx]
						.mobj->pCraft->componentState[ModelMesh_GetObjectTypeMeshCount(
							g_objectTable[sourceObjIdx].objectType)] = 4;
				}
				if ((uint16_t)detachAll == 0u) {
					return;
				}
			}
		}

		if (componentIdx != 0xffffu) {
			return;
		}
	}
}

// FUNCTION: XWA 0x42B980
void Damage_QueueCraftBillboards(uint16_t objectIndex) {
	uint16_t objectType;
	int objectTypeInt;
	uint16_t meshCount;
	uint16_t meshIdx;
	uint16_t billboardAngle;
	uint16_t haveBillboardAngle;

	haveBillboardAngle = 0;

	if (objectIndex < (uint32_t)g_activeRegionObjectSlotStart ||
		objectIndex >= (uint32_t)g_activeRegionCraftObjectSlotEnd) {
		return;
	}

	if (g_objectTable[objectIndex].mobj == NULL || g_objectTable[objectIndex].mobj->pCraft == NULL) {
		return;
	}

	objectType = g_objectTable[objectIndex].objectType;
	objectTypeInt = (uint16_t)objectType;
	meshCount = (uint16_t)ModelMesh_GetObjectTypeMeshCount(objectTypeInt);
	if (meshCount <= 0) {
		return;
	}

	for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
		CraftData* craft;
		int screenX;
		uint16_t frame;

		if ((uint16_t)ModelMesh_GetObjectTypeMeshType(objectTypeInt, meshIdx) == (uint16_t)MESH_Fuselage) {
			craft = g_objectTable[objectIndex].mobj->pCraft;
			if (craft->componentState[meshIdx] == 0) {
				frame = XWA_CRAFT_ANIM_FRAME(craft);
				if (frame != 0) {
					if (haveBillboardAngle == 0) {
						int angle;
						int matrixX;
						int matrixY;
						int matrixR0Z;
						int matrixR1Z;

						matrixR0Z = g_objViewMat_R0_Z;
						matrixR1Z = g_objViewMat_R1_Z;
#ifndef XWA_MODERN
						if (matrixR0Z < 0) {
							matrixR0Z = -matrixR0Z;
						}
						if (matrixR1Z < 0) {
							matrixR1Z = -matrixR1Z;
						}
#else
						matrixR0Z = abs(matrixR0Z);
						matrixR1Z = abs(matrixR1Z);
#endif
						if (matrixR0Z < matrixR1Z) {
							matrixX = g_objViewMat_R0_X;
							matrixY = g_objViewMat_R0_Y;
						} else {
							matrixX = g_objViewMat_R1_X;
							matrixY = g_objViewMat_R1_Y;
						}

						if (matrixX < 0) {
							angle = trig2_arctan(matrixY, -matrixX);
						} else {
							angle = -trig2_arctan(matrixY, matrixX);
						}
						billboardAngle = (uint16_t)angle;
						haveBillboardAngle = 1;
					}

					billboardAngle = (uint16_t)(billboardAngle + g_objectTable[objectIndex].roll);
					screenX = TRANSFM2_ProjectScreenX(viewX, viewZ);
					if ((int)(screenX & 0xffff0000) <= 0 && (int)(screenX & 0xffff0000) >= -0x10000) {
						int screenY;

						screenY = TRANSFM2_ProjectScreenY(viewY, viewZ);
						if ((int)(screenY & 0xffff0000) <= 0 && (int)(screenY & 0xffff0000) >= -0x10000) {
							uint16_t viewportHeight;
							int16_t queuedScreenX;
							int queuedScreenY;

							viewportHeight = (uint16_t)g_flightVpHeight;
							queuedScreenX = (int16_t)screenX;
							queuedScreenY = (int16_t)(2 * (viewportHeight >> 1) - screenY);
							g_objectTable[objectIndex].objectType = OBJ_AnimationTextureGroup2008;
							SceneBillboard_QueueProjectedTextured(objectIndex, frame, 256, queuedScreenX,
																  (int16_t)queuedScreenY, viewZ,
																  billboardAngle);
							g_objectTable[objectIndex].objectType = objectType;
						}
					}
				}
			}
		}
	}
}
