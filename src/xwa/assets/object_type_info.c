#include "xwa/assets/object_type_info.h"

#include <stddef.h>

#define OBJECT_TYPE_ENTRY(recordFlags_, assetFlags_, familyId_, genusId_, maxBoundsExtent_, flags_,          \
						  modelDefIndex_, textureGroup_, frameCount_)                                        \
	{                                                                                                        \
		/* recordFlags */ (recordFlags_),                                                                    \
		/* assetFlags */ (assetFlags_),                                                                      \
		/* familyId */ (familyId_),                                                                          \
		/* genusId */ (genusId_),                                                                            \
		/* maxBoundsExtent */ (maxBoundsExtent_),                                                            \
		/* curTexLevel */ NULL,                                                                              \
		/* texLevels */ NULL,                                                                                \
		/* flags */ (flags_),                                                                                \
		/* modelDefIndex */ (modelDefIndex_),                                                                \
		/* textureGroup */ (textureGroup_),                                                                  \
		/* frameCount */ (frameCount_),                                                                      \
	}

// GLOBAL: XWA 0x5FB240
ObjectTypeInfo g_objectTypes[OBJ_Count] = {
	/* [OBJ_None] */ OBJECT_TYPE_ENTRY(0x00u, 0x00u, 0u, 0u, 0, 0x0000u, -1, 0xffffu, 0u),
	/* [OBJ_XWing] */ OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 0, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_YWing] */ OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 1, OBJECT_TYPE_LIST_SPACECRAFT, 1u),
	/* [OBJ_AWing] */ OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 2, OBJECT_TYPE_LIST_SPACECRAFT, 2u),
	/* [OBJ_BWing] */ OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 3, OBJECT_TYPE_LIST_SPACECRAFT, 3u),
	/* [OBJ_TIEFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 4, OBJECT_TYPE_LIST_SPACECRAFT, 4u),
	/* [OBJ_TIEInterceptor] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 5, OBJECT_TYPE_LIST_SPACECRAFT, 5u),
	/* [OBJ_TIEBomber] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 6, OBJECT_TYPE_LIST_SPACECRAFT, 6u),
	/* [OBJ_TIEAdvanced] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 7, OBJECT_TYPE_LIST_SPACECRAFT, 7u),
	/* [OBJ_TIEDefender] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 8, OBJECT_TYPE_LIST_SPACECRAFT, 8u),
	/* [OBJ_IrdFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 9, OBJECT_TYPE_LIST_SPACECRAFT, 9u),
	/* [OBJ_ToscanFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 10, OBJECT_TYPE_LIST_SPACECRAFT, 10u),
	/* [OBJ_MissileBoat] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 11, OBJECT_TYPE_LIST_SPACECRAFT, 11u),
	/* [OBJ_Twing] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 12, OBJECT_TYPE_LIST_SPACECRAFT, 12u),
	/* [OBJ_Z95] */ OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 13, OBJECT_TYPE_LIST_SPACECRAFT, 13u),
	/* [OBJ_R41] */ OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 0u, 0, 0x0043u, 14, OBJECT_TYPE_LIST_SPACECRAFT, 14u),
	/* [OBJ_AssaultGunboat] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 15, OBJECT_TYPE_LIST_SPACECRAFT, 15u),
	/* [OBJ_SkiprayBlastBoat] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 16, OBJECT_TYPE_LIST_SPACECRAFT, 16u),
	/* [OBJ_TIEBizarro] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 17, OBJECT_TYPE_LIST_SPACECRAFT, 17u),
	/* [OBJ_TIEBigGun] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 18, OBJECT_TYPE_LIST_SPACECRAFT, 18u),
	/* [OBJ_TIEWarheads] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 19, OBJECT_TYPE_LIST_SPACECRAFT, 19u),
	/* [OBJ_TIEBomb] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 20, OBJECT_TYPE_LIST_SPACECRAFT, 20u),
	/* [OBJ_TIEBooster] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 21, OBJECT_TYPE_LIST_SPACECRAFT, 21u),
	/* [OBJ_CloakshapeFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 22, OBJECT_TYPE_LIST_SPACECRAFT, 22u),
	/* [OBJ_RazorFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 23, OBJECT_TYPE_LIST_SPACECRAFT, 23u),
	/* [OBJ_PlanetaryFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 24, OBJECT_TYPE_LIST_SPACECRAFT, 24u),
	/* [OBJ_SupaFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 25, OBJECT_TYPE_LIST_SPACECRAFT, 25u),
	/* [OBJ_Piggyback] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 26, OBJECT_TYPE_LIST_SPACECRAFT, 26u),
	/* [OBJ_Booster] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 27, OBJECT_TYPE_LIST_SPACECRAFT, 27u),
	/* [OBJ_PreybirdFighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 28, OBJECT_TYPE_LIST_SPACECRAFT, 28u),
	/* [OBJ_XWing_030] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 29, OBJECT_TYPE_LIST_SPACECRAFT, 29u),
	/* [OBJ_SlaveOne] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 30, OBJECT_TYPE_LIST_SPACECRAFT, 30u),
	/* [OBJ_SlaveTwo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 0u, 0, 0x0043u, 31, OBJECT_TYPE_LIST_SPACECRAFT, 31u),
	/* [OBJ_NoAsset_033] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 32, 0xffffu, 0u),
	/* [OBJ_NoAsset_034] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 33, 0xffffu, 0u),
	/* [OBJ_NoAsset_035] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 34, 0xffffu, 0u),
	/* [OBJ_NoAsset_036] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 35, 0xffffu, 0u),
	/* [OBJ_NoAsset_037] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 36, 0xffffu, 0u),
	/* [OBJ_NoAsset_038] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 37, 0xffffu, 0u),
	/* [OBJ_NoAsset_039] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 38, 0xffffu, 0u),
	/* [OBJ_NoAsset_040] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 39, 0xffffu, 0u),
	/* [OBJ_NoAsset_041] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 40, 0xffffu, 0u),
	/* [OBJ_NoAsset_042] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 0u, 0, 0x0043u, 41, 0xffffu, 0u),
	/* [OBJ_Tug] */ OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 2u, 0, 0x0043u, 42, OBJECT_TYPE_LIST_SPACECRAFT, 32u),
	/* [OBJ_CombatUtilityVehicle] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 2u, 0, 0x0043u, 43, OBJECT_TYPE_LIST_SPACECRAFT, 33u),
	/* [OBJ_HeavyLifter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 2u, 0, 0x0043u, 44, OBJECT_TYPE_LIST_SPACECRAFT, 34u),
	/* [OBJ_MoleMiner] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 2u, 0, 0x0043u, 45, OBJECT_TYPE_LIST_SPACECRAFT, 35u),
	/* [OBJ_EscapePod] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 0u, 2u, 0, 0x0043u, 46, OBJECT_TYPE_LIST_SPACECRAFT, 36u),
	/* [OBJ_EscapePodA] */
	OBJECT_TYPE_ENTRY(0x02u, 0x09u, 0u, 2u, 0, 0x0043u, 47, OBJECT_TYPE_LIST_SPACECRAFT, 153u),
	/* [OBJ_NoAsset_049] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 2u, 0, 0x0043u, 48, 0xffffu, 0u),
	/* [OBJ_Shuttle] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 49, OBJECT_TYPE_LIST_SPACECRAFT, 37u),
	/* [OBJ_EscortShuttle] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 50, OBJECT_TYPE_LIST_SPACECRAFT, 38u),
	/* [OBJ_StormtrooperTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 51, OBJECT_TYPE_LIST_SPACECRAFT, 39u),
	/* [OBJ_AssaultTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 52, OBJECT_TYPE_LIST_SPACECRAFT, 40u),
	/* [OBJ_EscortTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 53, OBJECT_TYPE_LIST_SPACECRAFT, 41u),
	/* [OBJ_SystemPatrolCraft] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 54, OBJECT_TYPE_LIST_SPACECRAFT, 42u),
	/* [OBJ_ScoutCraft] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 55, OBJECT_TYPE_LIST_SPACECRAFT, 43u),
	/* [OBJ_MuurianTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 56, OBJECT_TYPE_LIST_SPACECRAFT, 44u),
	/* [OBJ_CorellianTransport2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 57, OBJECT_TYPE_LIST_SPACECRAFT, 45u),
	/* [OBJ_MilleniumFalcon2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 1u, 0, 0x0043u, 58, OBJECT_TYPE_LIST_SPACECRAFT, 46u),
	/* [OBJ_Outrider] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 59, OBJECT_TYPE_LIST_SPACECRAFT, 47u),
	/* [OBJ_ImperialLandingCraft] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 60, OBJECT_TYPE_LIST_SPACECRAFT, 48u),
	/* [OBJ_AssaultShuttle] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 61, OBJECT_TYPE_LIST_SPACECRAFT, 49u),
	/* [OBJ_LuxuryYacht] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 62, OBJECT_TYPE_LIST_SPACECRAFT, 50u),
	/* [OBJ_FerryboatLiner] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 63, OBJECT_TYPE_LIST_SPACECRAFT, 51u),
	/* [OBJ_FamilyTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 1u, 0, 0x0043u, 64, OBJECT_TYPE_LIST_SPACECRAFT, 52u),
	/* [OBJ_NoAsset_066] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 1u, 0, 0x0043u, 65, 0xffffu, 0u),
	/* [OBJ_NoAsset_067] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 1u, 0, 0x0043u, 66, 0xffffu, 0u),
	/* [OBJ_NoAsset_068] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 1u, 0, 0x0043u, 67, 0xffffu, 0u),
	/* [OBJ_NoAsset_069] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 1u, 0, 0x0043u, 68, 0xffffu, 0u),
	/* [OBJ_NoAsset_070] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 1u, 0, 0x0043u, 69, 0xffffu, 0u),
	/* [OBJ_ContainerBrick] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 70, OBJECT_TYPE_LIST_SPACECRAFT, 53u),
	/* [OBJ_ContainerHexBox] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 71, OBJECT_TYPE_LIST_SPACECRAFT, 54u),
	/* [OBJ_ContainerTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 72, OBJECT_TYPE_LIST_SPACECRAFT, 55u),
	/* [OBJ_ContainerPronged] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 73, OBJECT_TYPE_LIST_SPACECRAFT, 56u),
	/* [OBJ_ContainerHemisphere] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 74, OBJECT_TYPE_LIST_SPACECRAFT, 57u),
	/* [OBJ_ContainerSlotted] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 75, OBJECT_TYPE_LIST_SPACECRAFT, 58u),
	/* [OBJ_ContainerHourglass] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 76, OBJECT_TYPE_LIST_SPACECRAFT, 59u),
	/* [OBJ_ContainerGem] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 77, OBJECT_TYPE_LIST_SPACECRAFT, 60u),
	/* [OBJ_ContainerYshaped] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 78, OBJECT_TYPE_LIST_SPACECRAFT, 61u),
	/* [OBJ_CargoCanister] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 79, OBJECT_TYPE_LIST_SPACECRAFT, 62u),
	/* [OBJ_PropaneTank] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 80, OBJECT_TYPE_LIST_SPACECRAFT, 63u),
	/* [OBJ_ContainerGrande] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 81, OBJECT_TYPE_LIST_SPACECRAFT, 64u),
	/* [OBJ_ContainerBox] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 82, OBJECT_TYPE_LIST_SPACECRAFT, 65u),
	/* [OBJ_ContainerSphere] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 83, OBJECT_TYPE_LIST_SPACECRAFT, 66u),
	/* [OBJ_ContainerHanger] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 17u, 0, 0x0043u, 84, OBJECT_TYPE_LIST_SPACECRAFT, 67u),
	/* [OBJ_NoAsset_086] */ OBJECT_TYPE_ENTRY(0x02u, 0x01u, 0u, 17u, 0, 0x0043u, 85, 0xffffu, 0u),
	/* [OBJ_NoAsset_087] */ OBJECT_TYPE_ENTRY(0x02u, 0x01u, 0u, 17u, 0, 0x0043u, 86, 0xffffu, 0u),
	/* [OBJ_NoAsset_088] */ OBJECT_TYPE_ENTRY(0x02u, 0x01u, 0u, 17u, 0, 0x0043u, 87, 0xffffu, 0u),
	/* [OBJ_NoAsset_089] */ OBJECT_TYPE_ENTRY(0x02u, 0x01u, 0u, 17u, 0, 0x0043u, 88, 0xffffu, 0u),
	/* [OBJ_NoAsset_090] */ OBJECT_TYPE_ENTRY(0x02u, 0x01u, 0u, 17u, 0, 0x0043u, 89, 0xffffu, 0u),
	/* [OBJ_BulkFreighter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 90, OBJECT_TYPE_LIST_SPACECRAFT, 68u),
	/* [OBJ_CargoFerry] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 91, OBJECT_TYPE_LIST_SPACECRAFT, 69u),
	/* [OBJ_ModularConveyor] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 92, OBJECT_TYPE_LIST_SPACECRAFT, 70u),
	/* [OBJ_ContainerTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 93, OBJECT_TYPE_LIST_SPACECRAFT, 71u),
	/* [OBJ_TunaBoat2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 94, OBJECT_TYPE_LIST_SPACECRAFT, 72u),
	/* [OBJ_StarGalleon] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 95, OBJECT_TYPE_LIST_SPACECRAFT, 73u),
	/* [OBJ_ModActionTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 96, OBJECT_TYPE_LIST_SPACECRAFT, 74u),
	/* [OBJ_MobquetTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 97, OBJECT_TYPE_LIST_SPACECRAFT, 75u),
	/* [OBJ_XiytiarTransport] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 98, OBJECT_TYPE_LIST_SPACECRAFT, 76u),
	/* [OBJ_FreighterConB] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 99, OBJECT_TYPE_LIST_SPACECRAFT, 77u),
	/* [OBJ_FreighterConG] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 100, OBJECT_TYPE_LIST_SPACECRAFT, 78u),
	/* [OBJ_FreighterBox] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 101, OBJECT_TYPE_LIST_SPACECRAFT, 79u),
	/* [OBJ_XWing_103] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 102, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_XWing_104] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 103, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_CrewCabinFront] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 104, OBJECT_TYPE_LIST_SPACECRAFT, 136u),
	/* [OBJ_ConnectorRod] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0042u, 105, OBJECT_TYPE_LIST_SPACECRAFT, 137u),
	/* [OBJ_EngineBack] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 106, OBJECT_TYPE_LIST_SPACECRAFT, 138u),
	/* [OBJ_XWing_108] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 107, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_XWing_109] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 108, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_EngineFront] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 109, OBJECT_TYPE_LIST_SPACECRAFT, 139u),
	/* [OBJ_CrewCabinBack] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 110, OBJECT_TYPE_LIST_SPACECRAFT, 140u),
	/* [OBJ_XWing_112] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 111, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_XWing_113] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 112, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_XWing_114] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 113, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_Suprosa] */
	OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 114, OBJECT_TYPE_LIST_SPACECRAFT, 142u),
	/* [OBJ_NoAsset_116] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 115, 0xffffu, 0u),
	/* [OBJ_NoAsset_117] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 116, 0xffffu, 0u),
	/* [OBJ_NoAsset_118] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 117, 0xffffu, 0u),
	/* [OBJ_NoAsset_119] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 118, 0xffffu, 0u),
	/* [OBJ_NoAsset_120] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 119, 0xffffu, 0u),
	/* [OBJ_NoAsset_121] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 120, 0xffffu, 0u),
	/* [OBJ_NoAsset_122] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 121, 0xffffu, 0u),
	/* [OBJ_NoAsset_123] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 122, 0xffffu, 0u),
	/* [OBJ_NoAsset_124] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 123, 0xffffu, 0u),
	/* [OBJ_NoAsset_125] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 3u, 0, 0x0043u, 124, 0xffffu, 0u),
	/* [OBJ_Corvette2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 125, OBJECT_TYPE_LIST_SPACECRAFT, 80u),
	/* [OBJ_ModCorvette] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 126, OBJECT_TYPE_LIST_SPACECRAFT, 81u),
	/* [OBJ_Frigate2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 127, OBJECT_TYPE_LIST_SPACECRAFT, 82u),
	/* [OBJ_ModFrigate] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 128, OBJECT_TYPE_LIST_SPACECRAFT, 83u),
	/* [OBJ_PassengerLiner] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 129, OBJECT_TYPE_LIST_SPACECRAFT, 84u),
	/* [OBJ_CarrackCruiser] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 130, OBJECT_TYPE_LIST_SPACECRAFT, 85u),
	/* [OBJ_StrikeCruiser] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 131, OBJECT_TYPE_LIST_SPACECRAFT, 86u),
	/* [OBJ_EscortCarrier] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 132, OBJECT_TYPE_LIST_SPACECRAFT, 87u),
	/* [OBJ_Dreadnaught2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 133, OBJECT_TYPE_LIST_SPACECRAFT, 88u),
	/* [OBJ_CalamariCruiserNew] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 134, OBJECT_TYPE_LIST_SPACECRAFT, 89u),
	/* [OBJ_LightCalamariCruiser] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 135, OBJECT_TYPE_LIST_SPACECRAFT, 90u),
	/* [OBJ_Interdictor2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 136, OBJECT_TYPE_LIST_SPACECRAFT, 91u),
	/* [OBJ_VictoryStarDestroyer2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 137, OBJECT_TYPE_LIST_SPACECRAFT, 92u),
	/* [OBJ_ImperialStarDestroyer2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 138, OBJECT_TYPE_LIST_SPACECRAFT, 93u),
	/* [OBJ_SuperStarDestroyer] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 139, OBJECT_TYPE_LIST_SPACECRAFT, 94u),
	/* [OBJ_ModStrikeCruiser] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 163, OBJECT_TYPE_LIST_SPACECRAFT, 95u),
	/* [OBJ_LancerFrigate] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 141, OBJECT_TYPE_LIST_SPACECRAFT, 96u),
	/* [OBJ_BulkCruiser] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 142, OBJECT_TYPE_LIST_SPACECRAFT, 97u),
	/* [OBJ_AssaultFrigate] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 143, OBJECT_TYPE_LIST_SPACECRAFT, 98u),
	/* [OBJ_CorellianGunship] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0043u, 144, OBJECT_TYPE_LIST_SPACECRAFT, 99u),
	/* [OBJ_MarauderCorvette] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 145, OBJECT_TYPE_LIST_SPACECRAFT, 100u),
	/* [OBJ_ImperialResearchShip] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0043u, 146, OBJECT_TYPE_LIST_SPACECRAFT, 101u),
	/* [OBJ_CalamariWinged] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 147, OBJECT_TYPE_LIST_SPACECRAFT, 135u),
	/* [OBJ_VictoryStarDestroyer2_149] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 148, OBJECT_TYPE_LIST_SPACECRAFT, 92u),
	/* [OBJ_ImperialStarDestroyer2_150] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 4u, 0, 0x0843u, 149, OBJECT_TYPE_LIST_SPACECRAFT, 141u),
	/* [OBJ_NoAsset_151] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 4u, 0, 0x0043u, 150, 0xffffu, 0u),
	/* [OBJ_NoAsset_152] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 151, 0xffffu, 0u),
	/* [OBJ_Platform1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 152, OBJECT_TYPE_LIST_SPACECRAFT, 102u),
	/* [OBJ_Platform2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 153, OBJECT_TYPE_LIST_SPACECRAFT, 103u),
	/* [OBJ_Platform3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 154, OBJECT_TYPE_LIST_SPACECRAFT, 104u),
	/* [OBJ_Platform4] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 155, OBJECT_TYPE_LIST_SPACECRAFT, 105u),
	/* [OBJ_Platform5] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 156, OBJECT_TYPE_LIST_SPACECRAFT, 106u),
	/* [OBJ_Platform6] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 157, OBJECT_TYPE_LIST_SPACECRAFT, 107u),
	/* [OBJ_AsteroidBase] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 158, OBJECT_TYPE_LIST_SPACECRAFT, 108u),
	/* [OBJ_Factory] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 159, OBJECT_TYPE_LIST_SPACECRAFT, 109u),
	/* [OBJ_ShipYard] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 160, OBJECT_TYPE_LIST_SPACECRAFT, 110u),
	/* [OBJ_RepairYard] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 161, OBJECT_TYPE_LIST_SPACECRAFT, 111u),
	/* [OBJ_GolanOne] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 162, OBJECT_TYPE_LIST_SPACECRAFT, 112u),
	/* [OBJ_GolanTwo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 163, OBJECT_TYPE_LIST_SPACECRAFT, 113u),
	/* [OBJ_GolanThree] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 164, OBJECT_TYPE_LIST_SPACECRAFT, 114u),
	/* [OBJ_DerilynPlatform] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 165, OBJECT_TYPE_LIST_SPACECRAFT, 115u),
	/* [OBJ_SensorArray] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 166, OBJECT_TYPE_LIST_SPACECRAFT, 116u),
	/* [OBJ_CommRelay] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 167, OBJECT_TYPE_LIST_SPACECRAFT, 117u),
	/* [OBJ_SpaceColony1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 168, OBJECT_TYPE_LIST_SPACECRAFT, 118u),
	/* [OBJ_SpaceColony2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 169, OBJECT_TYPE_LIST_SPACECRAFT, 119u),
	/* [OBJ_SpaceColony3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 170, OBJECT_TYPE_LIST_SPACECRAFT, 120u),
	/* [OBJ_Casino] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 171, OBJECT_TYPE_LIST_SPACECRAFT, 121u),
	/* [OBJ_CargoFacility1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 172, OBJECT_TYPE_LIST_SPACECRAFT, 122u),
	/* [OBJ_CargoFacility2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 173, OBJECT_TYPE_LIST_SPACECRAFT, 123u),
	/* [OBJ_AsteroidMiningUnit] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 174, OBJECT_TYPE_LIST_SPACECRAFT, 124u),
	/* [OBJ_ProcessingPlant] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 175, OBJECT_TYPE_LIST_SPACECRAFT, 125u),
	/* [OBJ_RebelPlatform] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0843u, 176, OBJECT_TYPE_LIST_SPACECRAFT, 126u),
	/* [OBJ_ImperialResearchCenter] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 177, OBJECT_TYPE_LIST_SPACECRAFT, 127u),
	/* [OBJ_FamilyBase] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 178, OBJECT_TYPE_LIST_SPACECRAFT, 128u),
	/* [OBJ_FamilyRepairYard] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 179, OBJECT_TYPE_LIST_SPACECRAFT, 129u),
	/* [OBJ_PirateShipyard] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 180, OBJECT_TYPE_LIST_SPACECRAFT, 130u),
	/* [OBJ_IndustrialComplex] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 181, OBJECT_TYPE_LIST_SPACECRAFT, 131u),
	/* [OBJ_PirateJunkyardBase] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 5u, 0, 0x0043u, 182, OBJECT_TYPE_LIST_SPACECRAFT, 132u),
	/* [OBJ_NoAsset_184] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 183, 0xffffu, 0u),
	/* [OBJ_NoAsset_185] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 184, 0xffffu, 0u),
	/* [OBJ_NoAsset_186] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 185, 0xffffu, 0u),
	/* [OBJ_NoAsset_187] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 186, 0xffffu, 0u),
	/* [OBJ_NoAsset_188] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 187, 0xffffu, 0u),
	/* [OBJ_NoAsset_189] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 188, 0xffffu, 0u),
	/* [OBJ_NoAsset_190] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 189, 0xffffu, 0u),
	/* [OBJ_NoAsset_191] */ OBJECT_TYPE_ENTRY(0x02u, 0x81u, 0u, 5u, 0, 0x0043u, 190, 0xffffu, 0u),
	/* [OBJ_LaserBat] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x0043u, 191, OBJECT_TYPE_LIST_EQUIPMENT, 40u),
	/* [OBJ_IonBat] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x0043u, 192, OBJECT_TYPE_LIST_EQUIPMENT, 39u),
	/* [OBJ_AsteroidLaserBattery] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x0043u, 193, OBJECT_TYPE_LIST_SPACECRAFT, 133u),
	/* [OBJ_AsteroidWarheadLauncher] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x0043u, 194, OBJECT_TYPE_LIST_SPACECRAFT, 134u),
	/* [OBJ_GunPlatform] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 195, OBJECT_TYPE_LIST_EQUIPMENT, 6u),
	/* [OBJ_GunPad] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 196, OBJECT_TYPE_LIST_EQUIPMENT, 43u),
	/* [OBJ_GunWarheadPad] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 197, OBJECT_TYPE_LIST_EQUIPMENT, 44u),
	/* [OBJ_HomingMineA] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 198, OBJECT_TYPE_LIST_EQUIPMENT, 41u),
	/* [OBJ_HomingMineB] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 199, OBJECT_TYPE_LIST_EQUIPMENT, 42u),
	/* [OBJ_ProximityMineA] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 200, OBJECT_TYPE_LIST_EQUIPMENT, 45u),
	/* [OBJ_ProximityMineB] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 19u, 0, 0x1043u, 201, OBJECT_TYPE_LIST_EQUIPMENT, 46u),
	/* [OBJ_RebelPilot] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 0u, 18u, 0, 0x0043u, 202, OBJECT_TYPE_LIST_EQUIPMENT, 51u),
	/* [OBJ_ImperialPilot] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 0u, 18u, 0, 0x0043u, 203, OBJECT_TYPE_LIST_EQUIPMENT, 52u),
	/* [OBJ_CivilianPilot] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 0u, 18u, 0, 0x0043u, 204, OBJECT_TYPE_LIST_EQUIPMENT, 53u),
	/* [OBJ_ZeroGStormtrooper] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 18u, 0, 0x0043u, 205, OBJECT_TYPE_LIST_EQUIPMENT, 54u),
	/* [OBJ_ZeroGUtility] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 18u, 0, 0x0043u, 206, OBJECT_TYPE_LIST_EQUIPMENT, 55u),
	/* [OBJ_Marko] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 18u, 0, 0x0043u, 207, OBJECT_TYPE_LIST_EQUIPMENT, 56u),
	/* [OBJ_R2D2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 18u, 0, 0x0043u, 208, OBJECT_TYPE_LIST_EQUIPMENT, 57u),
	/* [OBJ_CommSat1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 9u, 0, 0x1043u, 209, OBJECT_TYPE_LIST_EQUIPMENT, 0u),
	/* [OBJ_CommSat2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 9u, 0, 0x1043u, 210, OBJECT_TYPE_LIST_EQUIPMENT, 1u),
	/* [OBJ_CommSat3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 2u, 9u, 0, 0x1043u, 211, OBJECT_TYPE_LIST_EQUIPMENT, 2u),
	/* [OBJ_Probe] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 2u, 9u, 0, 0x1043u, 212, OBJECT_TYPE_LIST_EQUIPMENT, 7u),
	/* [OBJ_ProbeCapsule] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 9u, 0, 0x0043u, 213, OBJECT_TYPE_LIST_EQUIPMENT, 50u),
	/* [OBJ_NavBuoy1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 9u, 0, 0x1047u, 214, OBJECT_TYPE_LIST_EQUIPMENT, 47u),
	/* [OBJ_NavBuoy2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 9u, 0, 0x1047u, 215, OBJECT_TYPE_LIST_EQUIPMENT, 48u),
	/* [OBJ_NavBuoy3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 9u, 0, 0x1047u, 216, OBJECT_TYPE_LIST_EQUIPMENT, 49u),
	/* [OBJ_HyperBuoy] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 0u, 9u, 0, 0x1047u, 217, OBJECT_TYPE_LIST_EQUIPMENT, 8u),
	/* [OBJ_Mine1] */ OBJECT_TYPE_ENTRY(0x03u, 0x81u, 1u, 8u, 0, 0x0083u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 3u),
	/* [OBJ_Mine2] */ OBJECT_TYPE_ENTRY(0x03u, 0x81u, 1u, 8u, 0, 0x0083u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 4u),
	/* [OBJ_Mine3] */ OBJECT_TYPE_ENTRY(0x03u, 0x81u, 1u, 8u, 0, 0x0083u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 5u),
	/* [OBJ_NoAsset_222] */ OBJECT_TYPE_ENTRY(0x00u, 0x00u, 3u, 11u, 0, 0x0040u, -1, 0xffffu, 0u),
	/* [OBJ_AsteroidHR1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 3u, 10u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 11u),
	/* [OBJ_AsteroidHR2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 3u, 10u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 12u),
	/* [OBJ_AsteroidHR3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 3u, 10u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 13u),
	/* [OBJ_AsteroidHR4] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 3u, 10u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 14u),
	/* [OBJ_AsteroidHR5] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 3u, 10u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 15u),
	/* [OBJ_AsteroidHR6] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 3u, 10u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 16u),
	/* [OBJ_NoAsset_229] */ OBJECT_TYPE_ENTRY(0x00u, 0x00u, 3u, 10u, 480, 0x0080u, -1, 0xffffu, 0u),
	/* [OBJ_NoAsset_230] */ OBJECT_TYPE_ENTRY(0x00u, 0x00u, 3u, 10u, 480, 0x0080u, -1, 0xffffu, 0u),
	/* [OBJ_NoAsset_231] */ OBJECT_TYPE_ENTRY(0x00u, 0x00u, 3u, 10u, 480, 0x0080u, -1, 0xffffu, 0u),
	/* [OBJ_NoAsset_232] */ OBJECT_TYPE_ENTRY(0x00u, 0x00u, 3u, 10u, 480, 0x0080u, -1, 0xffffu, 0u),
	/* [OBJ_DebrisTextureGroup4000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8380u, -1, 0x0FA0u, 0u),
	/* [OBJ_DebrisTextureGroup4001] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8380u, -1, 0x0FA1u, 0u),
	/* [OBJ_DebrisTextureGroup4002] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8380u, -1, 0x0FA2u, 0u),
	/* [OBJ_DebrisTextureGroup4003] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8380u, -1, 0x0FA3u, 0u),
	/* [OBJ_LightingEffectTextureGroup1000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x8128u, -1, 0x03E8u, 0u),
	/* [OBJ_AnimationTextureGroup3051] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x4320u, -1, 0x0BEBu, 0u),
	/* [OBJ_HudTextureGroup12000] */ OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x8128u, -1, 0x2EE0u, 0u),
	/* [OBJ_TextureGroup6000_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 100u),
	/* [OBJ_TextureGroup6000_Sprite200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 200u),
	/* [OBJ_TextureGroup6000_Sprite300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 300u),
	/* [OBJ_TextureGroup6000_Sprite400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 400u),
	/* [OBJ_TextureGroup6000_Sprite500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 500u),
	/* [OBJ_TextureGroup6000_Sprite600] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 600u),
	/* [OBJ_TextureGroup6000_Sprite700] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1770u, 700u),
	/* [OBJ_TextureGroup7000_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B58u, 100u),
	/* [OBJ_TextureGroup7000_Sprite200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B58u, 200u),
	/* [OBJ_TextureGroup7000_Sprite300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B58u, 300u),
	/* [OBJ_TextureGroup7000_Sprite400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B58u, 400u),
	/* [OBJ_TextureGroup8000_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F40u, 100u),
	/* [OBJ_TextureGroup8000_Sprite200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F40u, 200u),
	/* [OBJ_TextureGroup8000_Sprite300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F40u, 300u),
	/* [OBJ_TextureGroup8000_Sprite400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F40u, 400u),
	/* [OBJ_TextureGroup8000_Sprite500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F40u, 500u),
	/* [OBJ_TextureGroup8000_Sprite600] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F40u, 600u),
	/* [OBJ_WrapBackTextureGroup19000_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x4A38u, 100u),
	/* [OBJ_WrapBackTextureGroup18000_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x4650u, 100u),
	/* [OBJ_BackdropTextureGroup9001_Sprite1100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2329u, 1100u),
	/* [OBJ_BackdropTextureGroup9001_Sprite1100_260] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2329u, 1100u),
	/* [OBJ_BackdropTextureGroup9001_Sprite1100_261] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2329u, 1100u),
	/* [OBJ_BackdropTextureGroup9001_Sprite1100_262] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2329u, 1100u),
	/* [OBJ_BackdropTextureGroup9001_Sprite1100_263] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2329u, 1100u),
	/* [OBJ_ExplosionTextureGroup2000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D0u, 0u),
	/* [OBJ_ExplosionTextureGroup2001] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D1u, 0u),
	/* [OBJ_ExplosionTextureGroup2002] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D2u, 0u),
	/* [OBJ_ExplosionTextureGroup2003] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D3u, 0u),
	/* [OBJ_ExplosionTextureGroup2004] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D4u, 0u),
	/* [OBJ_ExplosionTextureGroup2005] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D5u, 0u),
	/* [OBJ_ExplosionTextureGroup2006] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 2560, 0x8140u, -1, 0x07D6u, 0u),
	/* [OBJ_SparkTextureGroup3000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8140u, -1, 0x0BB8u, 0u),
	/* [OBJ_SparkTextureGroup3001] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8140u, -1, 0x0BB9u, 0u),
	/* [OBJ_SparkTextureGroup3002] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1280, 0x8140u, -1, 0x0BBAu, 0u),
	/* [OBJ_SparkTextureGroup3003] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1280, 0x8140u, -1, 0x0BBBu, 0u),
	/* [OBJ_SparkTextureGroup3004] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8348u, -1, 0x0BBCu, 0u),
	/* [OBJ_AnimationTextureGroup3005] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8740u, -1, 0x0BBDu, 0u),
	/* [OBJ_AnimationTextureGroup3006_Sprite000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0BBEu, 0u),
	/* [OBJ_AnimationTextureGroup2007] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8540u, -1, 0x07D7u, 0u),
	/* [OBJ_AnimationTextureGroup2008] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8540u, -1, 0x07D8u, 0u),
	/* [OBJ_LaserRebel] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 17u),
	/* [OBJ_LaserRebelTurbo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 18u),
	/* [OBJ_LaserImperial] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 19u),
	/* [OBJ_LaserImperialTurbo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 20u),
	/* [OBJ_LaserIon] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 22u),
	/* [OBJ_LaserIonTurbo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 23u),
	/* [OBJ_WarheadTorpedo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 24u),
	/* [OBJ_WarheadMissile] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 25u),
	/* [OBJ_WarheadLaser1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 18u),
	/* [OBJ_WarheadLaser2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 20u),
	/* [OBJ_WarheadIon] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 23u),
	/* [OBJ_WarheadAdvancedTorpedo] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 24u),
	/* [OBJ_WarheadAdvancedMissile] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 25u),
	/* [OBJ_WarheadSpaceBomb] */
	OBJECT_TYPE_ENTRY(0x03u, 0x89u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 26u),
	/* [OBJ_WarheadRocket] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 27u),
	/* [OBJ_WarheadMagPulse] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 28u),
	/* [OBJ_WarheadIonPulse] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 28u),
	/* [OBJ_WarheadLaser3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 18u),
	/* [OBJ_WarheadFlare] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 597, 0x0043u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 29u),
	/* [OBJ_SparkTextureGroup3002_299] */
	OBJECT_TYPE_ENTRY(0x02u, 0x0Eu, 1u, 7u, 2048, 0x8140u, -1, 0x0BBAu, 0u),
	/* [OBJ_ChaffTextureGroup5000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1280, 0x8140u, -1, 0x1388u, 0u),
	/* [OBJ_LaserRebelTurbo_301] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 18u),
	/* [OBJ_LaserRebelTurbo_302] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 18u),
	/* [OBJ_LaserImperialTurbo_303] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 20u),
	/* [OBJ_LaserImperialTurbo_304] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 20u),
	/* [OBJ_LaserImperialTurbo_305] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 2048, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 20u),
	/* [OBJ_LaserImperialDS] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 1u, 7u, 0, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 21u),
	/* [OBJ_NoAsset_307] */ OBJECT_TYPE_ENTRY(0x01u, 0x00u, 1u, 7u, 2048, 0x0000u, -1, 0xffffu, 0u),
	/* [OBJ_Hangar] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 249, OBJECT_TYPE_LIST_EQUIPMENT, 30u),
	/* [OBJ_HangarCrane] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 250, OBJECT_TYPE_LIST_EQUIPMENT, 31u),
	/* [OBJ_HangarCrate] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 251, OBJECT_TYPE_LIST_EQUIPMENT, 32u),
	/* [OBJ_HangarDroid] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 252, OBJECT_TYPE_LIST_EQUIPMENT, 33u),
	/* [OBJ_HangarDroid2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 253, OBJECT_TYPE_LIST_EQUIPMENT, 34u),
	/* [OBJ_HangarGenerator] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 254, OBJECT_TYPE_LIST_EQUIPMENT, 35u),
	/* [OBJ_HangarMonitor] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 255, OBJECT_TYPE_LIST_EQUIPMENT, 36u),
	/* [OBJ_HangarWorkStand] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 256, OBJECT_TYPE_LIST_EQUIPMENT, 37u),
	/* [OBJ_HangarRoofCrane] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 257, OBJECT_TYPE_LIST_EQUIPMENT, 38u),
	/* [OBJ_CorellianTransportGunner] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0000u, 218, OBJECT_TYPE_LIST_EQUIPMENT, 58u),
	/* [OBJ_NoTextureAsset_318] */
	OBJECT_TYPE_ENTRY(0x00u, 0x00u, 6u, 14u, 0, 0x0043u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_NoTextureAsset_319] */
	OBJECT_TYPE_ENTRY(0x00u, 0x00u, 6u, 14u, 0, 0x0043u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 0u),
	/* [OBJ_DeathStarIITextureGroup17001] */
	OBJECT_TYPE_ENTRY(0x03u, 0x2Eu, 4u, 12u, 480, 0x4128u, -1, 0x4269u, 0u),
	/* [OBJ_DeathStarIITextureGroup17002] */
	OBJECT_TYPE_ENTRY(0x03u, 0x2Eu, 4u, 12u, 5000, 0x8300u, -1, 0x426Au, 0u),
	/* [OBJ_DSContainer] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 0u, 0u, 0, 0x0040u, 259, OBJECT_TYPE_LIST_EQUIPMENT, 59u),
	/* [OBJ_DSReactorCore] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 0u, 5u, 0, 0x0043u, 263, OBJECT_TYPE_LIST_EQUIPMENT, 60u),
	/* [OBJ_DSReactorCylinder] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 5u, 0, 0x0080u, 264, OBJECT_TYPE_LIST_EQUIPMENT, 61u),
	/* [OBJ_DSTripodGun] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 0u, 18u, 0, 0x0043u, 261, OBJECT_TYPE_LIST_EQUIPMENT, 62u),
	/* [OBJ_DSFocusLens] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 20u, 0, 0x0040u, 258, OBJECT_TYPE_LIST_EQUIPMENT, 63u),
	/* [OBJ_DSTankwlights] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 64u),
	/* [OBJ_DSTankwlights2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 65u),
	/* [OBJ_DSBentTubeGray] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 66u),
	/* [OBJ_DSTankwPipeRed01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 67u),
	/* [OBJ_DSBentTubeRed] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 68u),
	/* [OBJ_DSBentTubeRedLites01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 69u),
	/* [OBJ_DSBentTubeRedLites02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 70u),
	/* [OBJ_DSBentTubeRedLites03] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 71u),
	/* [OBJ_DSBentTubeRedLites04] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 72u),
	/* [OBJ_DSBentTubeRedLites05] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 73u),
	/* [OBJ_DSTankwPipeBlue01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 74u),
	/* [OBJ_DSBentTubeBlue01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 75u),
	/* [OBJ_DSBentTubeBlueLites01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 76u),
	/* [OBJ_DSBentTubeBlueLites02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 77u),
	/* [OBJ_DSBentTubeBlueLites03] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 78u),
	/* [OBJ_DSBentTubeBlueLites04] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 79u),
	/* [OBJ_DSTwoTank] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 80u),
	/* [OBJ_DSTwoTank2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 81u),
	/* [OBJ_DSGirder] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 82u),
	/* [OBJ_DSGirder02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 83u),
	/* [OBJ_DSGirder03] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 84u),
	/* [OBJ_DSReactorCoreRoom] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 0u, 5u, 0, 0x0080u, 262, OBJECT_TYPE_LIST_EQUIPMENT, 85u),
	/* [OBJ_DSAccelChamber] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 86u),
	/* [OBJ_DSFocusChamber] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 87u),
	/* [OBJ_DS3rdRoom] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 0u, 5u, 0, 0x0080u, 260, OBJECT_TYPE_LIST_EQUIPMENT, 88u),
	/* [OBJ_DSEntrance] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 89u),
	/* [OBJ_DSReactorRoomTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 90u),
	/* [OBJ_DSAccelTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 91u),
	/* [OBJ_DSYNotTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 92u),
	/* [OBJ_DSAngleTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 93u),
	/* [OBJ_DSDeadEnd] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 94u),
	/* [OBJ_DSTubeEntry] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 95u),
	/* [OBJ_DSTriRoomEntrance] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 96u),
	/* [OBJ_DSTriRoom] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 97u),
	/* [OBJ_DSTriRoomExit] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 98u),
	/* [OBJ_DSBigTubeEntrance] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 99u),
	/* [OBJ_DSBigTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 100u),
	/* [OBJ_DSBigTubeExit] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 101u),
	/* [OBJ_DSSquareTube01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 102u),
	/* [OBJ_DSBasement] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 103u),
	/* [OBJ_DSBasement01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 104u),
	/* [OBJ_DSBasement02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 105u),
	/* [OBJ_DSAlphaWalls] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 106u),
	/* [OBJ_DSAlphaWalls01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 107u),
	/* [OBJ_DSAlphaWalls02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 108u),
	/* [OBJ_DS3LayerTube] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 109u),
	/* [OBJ_DSBoxInBox1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 110u),
	/* [OBJ_DSBoxInBox2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 111u),
	/* [OBJ_DSBoxInBox3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 6u, 15u, 0, 0x0080u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 112u),
	/* [OBJ_ChuteMouth] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 219, OBJECT_TYPE_LIST_EQUIPMENT, 115u),
	/* [OBJ_ChuteTunnel] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 220, OBJECT_TYPE_LIST_EQUIPMENT, 116u),
	/* [OBJ_SalvageRoom] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 221, OBJECT_TYPE_LIST_EQUIPMENT, 117u),
	/* [OBJ_Compactor] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 14u, 0, 0x0040u, 222, OBJECT_TYPE_LIST_EQUIPMENT, 118u),
	/* [OBJ_AccelRing] */
	OBJECT_TYPE_ENTRY(0x03u, 0x49u, 6u, 21u, 0, 0x0043u, 223, OBJECT_TYPE_LIST_EQUIPMENT, 119u),
	/* [OBJ_AccelRing2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 14u, 0, 0x0043u, 224, OBJECT_TYPE_LIST_EQUIPMENT, 120u),
	/* [OBJ_SmeltingRoom] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 14u, 0, 0x0040u, 225, OBJECT_TYPE_LIST_EQUIPMENT, 121u),
	/* [OBJ_SRTubeNOBend] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 226, OBJECT_TYPE_LIST_EQUIPMENT, 122u),
	/* [OBJ_SRTubeUP] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 227, OBJECT_TYPE_LIST_EQUIPMENT, 123u),
	/* [OBJ_SRTubeDown] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 228, OBJECT_TYPE_LIST_EQUIPMENT, 124u),
	/* [OBJ_SRTubeLH] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 229, OBJECT_TYPE_LIST_EQUIPMENT, 125u),
	/* [OBJ_SRTubeRH] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 230, OBJECT_TYPE_LIST_EQUIPMENT, 126u),
	/* [OBJ_Centrifuge] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 14u, 0, 0x0040u, 231, OBJECT_TYPE_LIST_EQUIPMENT, 127u),
	/* [OBJ_AccelRing3] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 14u, 0, 0x0043u, 232, OBJECT_TYPE_LIST_EQUIPMENT, 128u),
	/* [OBJ_ContainerGrandePG] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0043u, 233, OBJECT_TYPE_LIST_EQUIPMENT, 129u),
	/* [OBJ_Asteroid01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 234, OBJECT_TYPE_LIST_EQUIPMENT, 130u),
	/* [OBJ_Asteroid02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 235, OBJECT_TYPE_LIST_EQUIPMENT, 131u),
	/* [OBJ_Asteroid03] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 14u, 0, 0x0040u, 236, OBJECT_TYPE_LIST_EQUIPMENT, 132u),
	/* [OBJ_Junk01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 237, OBJECT_TYPE_LIST_EQUIPMENT, 133u),
	/* [OBJ_Junk02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 238, OBJECT_TYPE_LIST_EQUIPMENT, 134u),
	/* [OBJ_Junk03] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 239, OBJECT_TYPE_LIST_EQUIPMENT, 135u),
	/* [OBJ_Junk04] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 240, OBJECT_TYPE_LIST_EQUIPMENT, 136u),
	/* [OBJ_Junk05] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 241, OBJECT_TYPE_LIST_EQUIPMENT, 137u),
	/* [OBJ_Junk06] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 242, OBJECT_TYPE_LIST_EQUIPMENT, 138u),
	/* [OBJ_Junk07] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 243, OBJECT_TYPE_LIST_EQUIPMENT, 139u),
	/* [OBJ_Junk08] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 244, OBJECT_TYPE_LIST_EQUIPMENT, 140u),
	/* [OBJ_Junk09] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 245, OBJECT_TYPE_LIST_EQUIPMENT, 141u),
	/* [OBJ_Junk10] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0040u, 246, OBJECT_TYPE_LIST_EQUIPMENT, 142u),
	/* [OBJ_JunkBlock] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0043u, 247, OBJECT_TYPE_LIST_EQUIPMENT, 143u),
	/* [OBJ_MoltenBlock] */
	OBJECT_TYPE_ENTRY(0x03u, 0x41u, 6u, 21u, 0, 0x0043u, 248, OBJECT_TYPE_LIST_EQUIPMENT, 144u),
	/* [OBJ_Rubble01] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 145u),
	/* [OBJ_Rubble02] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 146u),
	/* [OBJ_Rubble03] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 147u),
	/* [OBJ_Rubble04] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 148u),
	/* [OBJ_Rubble05] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 149u),
	/* [OBJ_Rubble06] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 150u),
	/* [OBJ_Rubble07] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 151u),
	/* [OBJ_Rubble08] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 152u),
	/* [OBJ_Rubble09] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 153u),
	/* [OBJ_Rubble10] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 154u),
	/* [OBJ_Rubble11] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 155u),
	/* [OBJ_Rubble12] */
	OBJECT_TYPE_ENTRY(0x03u, 0x09u, 3u, 20u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 156u),
	/* [OBJ_FontTextureGroup16000] */ OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x8128u, -1, 0x3E80u, 0u),
	/* [OBJ_BlastMarkTextureGroup3050] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0BEAu, 0u),
	/* [OBJ_HudTextureGroup13000_Sprite000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x8128u, -1, 0x32C8u, 0u),
	/* [OBJ_WrapBackTextureGroup18000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4128u, -1, 0x4650u, 0u),
	/* [OBJ_WrapBackTextureGroup19000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4128u, -1, 0x4A38u, 0u),
	/* [OBJ_WrapBackTextureGroup19100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4128u, -1, 0x4A9Cu, 0u),
	/* [OBJ_WrapBackTextureGroup19200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4128u, -1, 0x4B00u, 0u),
	/* [OBJ_WrapBackTextureGroup19300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4128u, -1, 0x4B64u, 0u),
	/* [OBJ_WrapBackTextureGroup19400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4128u, -1, 0x4BC8u, 0u),
	/* [OBJ_PlanetTextureGroup6010] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x177Au, 0u),
	/* [OBJ_PlanetTextureGroup6011] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x177Bu, 0u),
	/* [OBJ_PlanetTextureGroup6012] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x177Cu, 0u),
	/* [OBJ_PlanetTextureGroup6013] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x177Du, 0u),
	/* [OBJ_PlanetTextureGroup6014] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x177Eu, 0u),
	/* [OBJ_PlanetTextureGroup6020] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1784u, 0u),
	/* [OBJ_PlanetTextureGroup6021] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1785u, 0u),
	/* [OBJ_PlanetTextureGroup6022] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1786u, 0u),
	/* [OBJ_PlanetTextureGroup6023] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1787u, 0u),
	/* [OBJ_PlanetTextureGroup6024] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1788u, 0u),
	/* [OBJ_PlanetTextureGroup6025] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1789u, 0u),
	/* [OBJ_PlanetTextureGroup6026] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x178Au, 0u),
	/* [OBJ_PlanetTextureGroup6027] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x178Bu, 0u),
	/* [OBJ_PlanetTextureGroup6028] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x178Cu, 0u),
	/* [OBJ_PlanetTextureGroup6029] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x178Du, 0u),
	/* [OBJ_PlanetTextureGroup6030] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x178Eu, 0u),
	/* [OBJ_PlanetTextureGroup6031] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x178Fu, 0u),
	/* [OBJ_PlanetTextureGroup6032] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1790u, 0u),
	/* [OBJ_PlanetTextureGroup6033] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1791u, 0u),
	/* [OBJ_PlanetTextureGroup6034] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1792u, 0u),
	/* [OBJ_PlanetTextureGroup6040] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1798u, 0u),
	/* [OBJ_PlanetTextureGroup6041] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x1799u, 0u),
	/* [OBJ_PlanetTextureGroup6042_Sprite000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x179Au, 0u),
	/* [OBJ_PlanetTextureGroup6043] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x179Bu, 0u),
	/* [OBJ_TextureGroup6050_Sprite000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17A2u, 0u),
	/* [OBJ_PlanetTextureGroup6060] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17ACu, 0u),
	/* [OBJ_PlanetTextureGroup6061] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17ADu, 0u),
	/* [OBJ_PlanetTextureGroup6062] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17AEu, 0u),
	/* [OBJ_PlanetTextureGroup6063] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17AFu, 0u),
	/* [OBJ_PlanetTextureGroup6064] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17B0u, 0u),
	/* [OBJ_PlanetTextureGroup6070] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17B6u, 0u),
	/* [OBJ_PlanetTextureGroup6071] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17B7u, 0u),
	/* [OBJ_PlanetTextureGroup6072] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17B8u, 0u),
	/* [OBJ_PlanetTextureGroup6073] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17B9u, 0u),
	/* [OBJ_PlanetTextureGroup6074] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17BAu, 0u),
	/* [OBJ_PlanetTextureGroup6075] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17BBu, 0u),
	/* [OBJ_PlanetTextureGroup6076] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17BCu, 0u),
	/* [OBJ_PlanetTextureGroup6077] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17BDu, 0u),
	/* [OBJ_PlanetTextureGroup6078] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17BEu, 0u),
	/* [OBJ_PlanetTextureGroup6079] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17BFu, 0u),
	/* [OBJ_PlanetTextureGroup6080] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17C0u, 0u),
	/* [OBJ_PlanetTextureGroup6081] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17C1u, 0u),
	/* [OBJ_PlanetTextureGroup6082] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17C2u, 0u),
	/* [OBJ_PlanetTextureGroup6083] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17C3u, 0u),
	/* [OBJ_PlanetTextureGroup6084] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17C4u, 0u),
	/* [OBJ_PlanetTextureGroup6090] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17CAu, 0u),
	/* [OBJ_PlanetTextureGroup6091] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17CBu, 0u),
	/* [OBJ_PlanetTextureGroup6092] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17CCu, 0u),
	/* [OBJ_PlanetTextureGroup6093] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17CDu, 0u),
	/* [OBJ_PlanetTextureGroup6094] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17CEu, 0u),
	/* [OBJ_PlanetTextureGroup6100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17D4u, 0u),
	/* [OBJ_PlanetTextureGroup6101] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17D5u, 0u),
	/* [OBJ_PlanetTextureGroup6102] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17D6u, 0u),
	/* [OBJ_PlanetTextureGroup6103] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17D7u, 0u),
	/* [OBJ_PlanetTextureGroup6104] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17D8u, 0u),
	/* [OBJ_PlanetTextureGroup6110] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17DEu, 0u),
	/* [OBJ_PlanetTextureGroup6111] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17DFu, 0u),
	/* [OBJ_PlanetTextureGroup6112] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17E0u, 0u),
	/* [OBJ_PlanetTextureGroup6113] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17E1u, 0u),
	/* [OBJ_PlanetTextureGroup6114] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x17E2u, 0u),
	/* [OBJ_DeathStarFireTextureGroup6250_Sprite000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4120u, -1, 0x186Au, 0u),
	/* [OBJ_DeathStarFireTextureGroup6251] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 120, 0x8120u, -1, 0x186Bu, 0u),
	/* [OBJ_WorkDroid1] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 157u),
	/* [OBJ_WorkDroid2] */
	OBJECT_TYPE_ENTRY(0x03u, 0x01u, 6u, 2u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 158u),
	/* [OBJ_CorvetteExplode] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 144u),
	/* [OBJ_CorvetteExplode_492] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 145u),
	/* [OBJ_CorvetteExplode_493] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 146u),
	/* [OBJ_CorvetteExplode_494] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 147u),
	/* [OBJ_CorvetteExplode_495] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 148u),
	/* [OBJ_CorvetteExplode_496] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 149u),
	/* [OBJ_CorvetteExplode_497] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 150u),
	/* [OBJ_CorvetteExplode_498] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 151u),
	/* [OBJ_CorvetteExplode_499] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 152u),
	/* [OBJ_EscapePodA_500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x81u, 0u, 3u, 0, 0x0040u, -1, OBJECT_TYPE_LIST_SPACECRAFT, 153u),
	/* [OBJ_NebulaTextureGroup7001_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B59u, 100u),
	/* [OBJ_NebulaTextureGroup7002_Sprite200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B5Au, 200u),
	/* [OBJ_NebulaTextureGroup7003_Sprite300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B5Bu, 300u),
	/* [OBJ_NebulaTextureGroup7004_Sprite400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B5Cu, 400u),
	/* [OBJ_NebulaTextureGroup7005_Sprite500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B5Du, 500u),
	/* [OBJ_NebulaTextureGroup7006_Sprite600] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B5Eu, 600u),
	/* [OBJ_NebulaTextureGroup7007_Sprite700] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B5Fu, 700u),
	/* [OBJ_NebulaTextureGroup7008_Sprite800] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B60u, 800u),
	/* [OBJ_NebulaTextureGroup7009_Sprite900] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B61u, 900u),
	/* [OBJ_NebulaTextureGroup7010_Sprite1000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B62u, 1000u),
	/* [OBJ_GalaxyTextureGroup8001_Sprite100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F41u, 100u),
	/* [OBJ_GalaxyTextureGroup8002_Sprite200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F42u, 200u),
	/* [OBJ_GalaxyTextureGroup8003_Sprite300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F43u, 300u),
	/* [OBJ_GalaxyTextureGroup8004_Sprite400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F44u, 400u),
	/* [OBJ_GalaxyTextureGroup8005_Sprite500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F45u, 500u),
	/* [OBJ_GalaxyTextureGroup8006_Sprite600] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F46u, 600u),
	/* [OBJ_GalaxyTextureGroup8007_Sprite700] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F47u, 700u),
	/* [OBJ_GalaxyTextureGroup8008_Sprite800] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F48u, 800u),
	/* [OBJ_GalaxyTextureGroup8009_Sprite900] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F49u, 900u),
	/* [OBJ_GalaxyTextureGroup8010_Sprite1000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1F4Au, 1000u),
	/* [OBJ_BackdropTextureGroup9001_Sprite1100_521] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2329u, 1100u),
	/* [OBJ_BackdropTextureGroup9002_Sprite1200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x232Au, 1200u),
	/* [OBJ_BackdropTextureGroup9003_Sprite1300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x232Bu, 1300u),
	/* [OBJ_BackdropTextureGroup9004_Sprite1400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x232Cu, 1400u),
	/* [OBJ_BackdropTextureGroup9005_Sprite1500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x232Du, 1500u),
	/* [OBJ_BackdropTextureGroup9006_Sprite1600] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x232Eu, 1600u),
	/* [OBJ_BackdropTextureGroup9007_Sprite1700] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x232Fu, 1700u),
	/* [OBJ_BackdropTextureGroup9008_Sprite1800] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2330u, 1800u),
	/* [OBJ_BackdropTextureGroup9009_Sprite1900] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2331u, 1900u),
	/* [OBJ_BackdropTextureGroup9010_Sprite2000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x2332u, 2000u),
	/* [OBJ_BackdropTextureGroup9100_Sprite5100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x238Cu, 5100u),
	/* [OBJ_NebulaTextureGroup7011_Sprite1100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B63u, 1100u),
	/* [OBJ_NebulaTextureGroup7012_Sprite1200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B64u, 1200u),
	/* [OBJ_NebulaTextureGroup7013_Sprite1300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B65u, 1300u),
	/* [OBJ_NebulaTextureGroup7014_Sprite1400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B66u, 1400u),
	/* [OBJ_NebulaTextureGroup7015_Sprite1500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x06u, 4u, 12u, 480, 0x4020u, -1, 0x1B67u, 1500u),
	/* [OBJ_MapIconTextureGroup14800] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x8120u, -1, 0x39D0u, 0u),
	/* [OBJ_TrailTextureGroup21000_Sprite000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x5208u, 0u),
	/* [OBJ_TrailTextureGroup21005] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x520Du, 0u),
	/* [OBJ_TrailTextureGroup21010] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x5212u, 0u),
	/* [OBJ_TrailTextureGroup21015] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x5217u, 0u),
	/* [OBJ_TrailTextureGroup21020] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x521Cu, 0u),
	/* [OBJ_TrailTextureGroup21025] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x5221u, 0u),
	/* [OBJ_ParticleTextureGroup22000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x55F0u, 0u),
	/* [OBJ_ParticleTextureGroup22003] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x55F3u, 0u),
	/* [OBJ_ParticleTextureGroup22005] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x55F5u, 0u),
	/* [OBJ_ParticleTextureGroup22007] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 3u, 11u, 512, 0x8148u, -1, 0x55F7u, 0u),
	/* [OBJ_AnimationTextureGroup3055] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8348u, -1, 0x0BEFu, 0u),
	/* [OBJ_HullIconTextureGroup26000] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 4u, 12u, 512, 0x8120u, -1, 0x6590u, 0u),
	/* [OBJ_DSLaserInternal] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 1u, 7u, 0, 0x0000u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 113u),
	/* [OBJ_AnimationTextureGroup3200] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0C80u, 0u),
	/* [OBJ_AnimationTextureGroup3100] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0C1Cu, 0u),
	/* [OBJ_AnimationTextureGroup3300] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0CE4u, 0u),
	/* [OBJ_AnimationTextureGroup3400] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0D48u, 0u),
	/* [OBJ_AnimationTextureGroup3500] */
	OBJECT_TYPE_ENTRY(0x03u, 0x0Eu, 5u, 13u, 1664, 0x8548u, -1, 0x0DACu, 0u),
	/* [OBJ_DSLaserPowerSource] */
	OBJECT_TYPE_ENTRY(0x03u, 0x29u, 0u, 15u, 0, 0x0083u, -1, OBJECT_TYPE_LIST_EQUIPMENT, 114u),
};

#undef OBJECT_TYPE_ENTRY

// FUNCTION: XWA 0x4DCE30
ModelDefIndex GetModelDefIndexFromType(uint16_t objectType) {
	if ((uint16_t)objectType >= OBJ_Count) {
		return -1;
	}

	return g_objectTypes[(uint16_t)objectType].modelDefIndex;
}
