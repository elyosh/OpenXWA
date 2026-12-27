#include "xwa_runtime/timing/hangar_motion.h"

#include "xwa/flight/flight.h"
#include "xwa/flight/hangar.h"
#include "xwa/flight/object/object.h"
#include "xwa/render/renderer.h"
#include "xwa/util/random.h"
#include "xwa_runtime/models/articulation.h"
#include "xwa_runtime/models/model_roles.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <stdlib.h>
#include <string.h>

typedef struct XwaHangarPackedRotation {
	int decreasing;
	int scaledStateActive;
} XwaHangarPackedRotation;

static int s_cadenceTicks;
static int s_cadenceDue;
static int s_craneRotationActive;
static int s_craneScaledStateActive;
static XwaHangarPackedRotation s_hangarDroidRotation;
static XwaHangarPackedRotation s_familyDroidRotations[10][2];
/* For hangar_droid_parts_from_model: the nod state of the parts of the two
   hangar droids, by slot and component. */
static XwaHangarPackedRotation s_droidPartRotations[2][XWA_CRAFT_MESH_SLOT_COUNT];

static int XwaHangarMotion_HasCraft(int objectIdx) {
	return objectIdx >= 0 && (uint32_t)objectIdx < g_regionObjectSlotEnd &&
		   g_objectTable[objectIdx].objectType != OBJ_None && g_objectTable[objectIdx].mobj != NULL &&
		   g_objectTable[objectIdx].mobj->pCraft != NULL;
}

/* A hangar laid out by the mod's hangar settings can have no crane arm.
   g_hangarCraneObjIdx is then -1, and the crane code is skipped. */
int XwaHangarMotion_HasCraneArm(void) { return g_hangarCraneObjIdx >= 0; }

void XwaHangarMotion_Reset(void) {
	CraftData* craft;
	int sceneIdx;

	s_cadenceTicks = 0;
	s_cadenceDue = 0;
	s_craneRotationActive = 0;
	if (XwaHangarMotion_HasCraneArm()) {
		craft = g_objectTable[g_hangarCraneObjIdx].mobj->pCraft;
		s_craneRotationActive = (craft->meshRotation[HANGARCRANE_ARM] & 1u) != 0;
	}
	s_craneScaledStateActive = 0;

	s_hangarDroidRotation.decreasing = 0;
	s_hangarDroidRotation.scaledStateActive = 0;
	memset(s_familyDroidRotations, 0, sizeof(s_familyDroidRotations));
	/* The droid parts take their direction from the low bit of meshRotation
	   on their first high-rate step. */
	memset(s_droidPartRotations, 0, sizeof(s_droidPartRotations));
	for (sceneIdx = 0; sceneIdx < g_hangarSceneObjectCount && sceneIdx < 10; ++sceneIdx) {
		const int objectIdx = g_hangarSceneObjects[sceneIdx].objectIdx;
		const uint16_t objectType = (uint16_t)g_objectTable[objectIdx].objectType;

		/* Each flag is read only for its own droid type, so read each role
		 * only on the type that carries it. */
		craft = g_objectTable[objectIdx].mobj->pCraft;
		if (sceneIdx == 0 && objectType == OBJ_HangarDroid) {
			s_hangarDroidRotation.decreasing = (craft->meshRotation[HANGARDROID_NOD(objectIdx)] & 1u) != 0;
		}
		if (objectType == OBJ_WorkDroid1) {
			s_familyDroidRotations[sceneIdx][0].decreasing =
				(craft->meshRotation[WORKDROID1_NOD_1(objectIdx)] & 1u) != 0;
			s_familyDroidRotations[sceneIdx][1].decreasing =
				(craft->meshRotation[WORKDROID1_NOD_2(objectIdx)] & 1u) != 0;
		}
	}
}

void XwaHangarMotion_RestartCadence(void) {
	int sceneIdx;

	/* Without the scene (it is cleared or not built yet), the state is read
	   again when the scene is set up. */
	if (XwaHangarMotion_HasCraneArm() && !XwaHangarMotion_HasCraft(g_hangarCraneObjIdx)) {
		return;
	}
	for (sceneIdx = 0; sceneIdx < g_hangarSceneObjectCount && sceneIdx < 10; ++sceneIdx) {
		if (!XwaHangarMotion_HasCraft(g_hangarSceneObjects[sceneIdx].objectIdx)) {
			return;
		}
	}
	XwaHangarMotion_Reset();
}

void XwaHangarMotion_BeginCadence(int dtTicks) {
	if (!XwaModernFlightTiming_IsHighRate()) {
		s_cadenceTicks = 0;
		s_cadenceDue = 1;
		return;
	}

	s_cadenceTicks += dtTicks;
	if (s_cadenceTicks >= 2) {
		s_cadenceTicks -= 2;
		s_cadenceDue = 1;
	} else {
		s_cadenceDue = 0;
	}
}

void XwaHangarMotion_UpdateCrane(int dtTicks, uint16_t stopThreshold) {
	CraftData* craft;
	uint8_t rotation;

	craft = g_objectTable[g_hangarCraneObjIdx].mobj->pCraft;
	g_curCraft = craft;
	rotation = craft->meshRotation[HANGARCRANE_ARM];
	if (s_craneRotationActive) {
		if ((g_hangarSceneObjects[0].routeNodeIdx & 1) != 0) {
			rotation = (uint8_t)(rotation - dtTicks);
		} else {
			rotation = (uint8_t)(rotation + dtTicks);
		}
	}

	if (s_cadenceDue) {
		if (s_craneRotationActive) {
			if ((uint16_t)GameRand() < stopThreshold) {
				rotation ^= 1u;
				s_craneRotationActive = 0;
			}
		} else if ((uint16_t)GameRand() < 0x200u) {
			rotation ^= 1u;
			s_craneRotationActive = 1;
		}
	}
	craft->meshRotation[HANGARCRANE_ARM] = rotation;
	s_craneScaledStateActive = 1;
}

void XwaHangarMotion_PrepareOriginalCrane(void) {
	CraftData* craft;
	uint8_t rotation;

	if (!s_craneScaledStateActive) {
		return;
	}
	craft = g_objectTable[g_hangarCraneObjIdx].mobj->pCraft;
	rotation = craft->meshRotation[HANGARCRANE_ARM];
	if (((rotation & 1u) != 0) != s_craneRotationActive) {
		craft->meshRotation[HANGARCRANE_ARM] = rotation ^ 1u;
	}
	s_craneScaledStateActive = 0;
}

static void XwaHangarMotion_UpdatePackedRotation(CraftData* craft, int meshIdx, int dtTicks, int threshold,
												 XwaHangarPackedRotation* state) {
	uint8_t rotation;

	rotation = craft->meshRotation[meshIdx];
	if (state->decreasing) {
		rotation = (uint8_t)(rotation - dtTicks);
		if (s_cadenceDue && rotation == 0xf7u && (GameRand() & 0xffff) > threshold) {
			rotation = (uint8_t)(rotation + 2u);
		}
		if (rotation == 0xe1u) {
			rotation = (uint8_t)-32;
			state->decreasing = 0;
		}
	} else {
		rotation = (uint8_t)(rotation + dtTicks);
		if (s_cadenceDue && rotation == 4u && (GameRand() & 0xffff) > threshold) {
			rotation = (uint8_t)(rotation - 2u);
		}
		if (rotation == 32u) {
			rotation = 33u;
			state->decreasing = 1;
		}
	}
	craft->meshRotation[meshIdx] = rotation;
	state->scaledStateActive = 1;
}

static void XwaHangarMotion_PrepareOriginalPackedRotation(CraftData* craft, int meshIdx,
														  XwaHangarPackedRotation* state) {
	uint8_t rotation;

	if (!state->scaledStateActive) {
		return;
	}
	rotation = craft->meshRotation[meshIdx];
	if (((rotation & 1u) != 0) != state->decreasing) {
		craft->meshRotation[meshIdx] = rotation ^ 1u;
	}
	state->scaledStateActive = 0;
}

void XwaHangarMotion_UpdateHangarDroid(int sceneIdx, int objectIdx, int dtTicks) {
	if (sceneIdx == 1) {
		int meshDir;

		g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
		if (s_cadenceDue && (GameRand() & 0xffff) % 100 < 4) {
			meshDir = abs(abs(GameRand() & 0xffff) & 1) - 1;
			g_hangarSceneObjects[1].meshRotationDir = meshDir;
		} else {
			meshDir = g_hangarSceneObjects[1].meshRotationDir;
		}
		g_curCraft->meshRotation[HANGARDROID2_SWING(objectIdx)] =
			(uint8_t)(g_curCraft->meshRotation[HANGARDROID2_SWING(objectIdx)] + 2 * dtTicks * meshDir);
		if (g_hangarSceneObjects[1].moveState == 0) {
			if (s_cadenceDue) {
				++g_curCraft->meshRotation[HANGARDROID2_SPIN(objectIdx)];
			}
		} else {
			g_curCraft->meshRotation[HANGARDROID2_SPIN(objectIdx)] =
				(uint8_t)(g_curCraft->meshRotation[HANGARDROID2_SPIN(objectIdx)] + 2 * dtTicks);
		}
	} else if (sceneIdx == 0) {
		g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
		XwaHangarMotion_UpdatePackedRotation(g_curCraft, HANGARDROID_NOD(objectIdx), dtTicks, 0x200,
											 &s_hangarDroidRotation);
	}
}

void XwaHangarMotion_UpdateFamilyDroid(int sceneIdx, int objectIdx, int dtTicks) {
	int threshold;

	g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
	if (s_cadenceDue && (GameRand() & 0xffff) % 100 < 4) {
		g_hangarSceneObjects[sceneIdx].meshRotationDir = abs(abs(GameRand() & 0xffff) & 1) - 1;
	}
	g_curCraft->meshRotation[WORKDROID1_TURN(objectIdx)] =
		(uint8_t)(g_curCraft->meshRotation[WORKDROID1_TURN(objectIdx)] +
				  2 * dtTicks * (int8_t)g_hangarSceneObjects[sceneIdx].meshRotationDir);
	if (g_hangarSceneObjects[sceneIdx].moveState == 0) {
		if (s_cadenceDue) {
			++g_curCraft->meshRotation[WORKDROID1_SPIN(objectIdx)];
		}
	} else {
		g_curCraft->meshRotation[WORKDROID1_SPIN(objectIdx)] =
			(uint8_t)(g_curCraft->meshRotation[WORKDROID1_SPIN(objectIdx)] + 2 * dtTicks);
	}

	threshold = g_hangarSceneObjects[sceneIdx].moveState != 0 ? 0x200 : 0xa000;
	XwaHangarMotion_UpdatePackedRotation(g_curCraft, WORKDROID1_NOD_1(objectIdx), dtTicks, threshold,
										 &s_familyDroidRotations[sceneIdx][0]);
	XwaHangarMotion_UpdatePackedRotation(g_curCraft, WORKDROID1_NOD_2(objectIdx), dtTicks, threshold,
										 &s_familyDroidRotations[sceneIdx][1]);
}

/* hangar_droid_parts_from_model: moves the hangar droid in slot `sceneIdx`
   (0 or 1) in place of the slot's own motion. The droid moves the parts that
   its model lists (XwaArticulation_HangarDroidParts), whatever its slot, and
   no others.

   The second droid first draws a new direction, as the stock code does. The
   swing and the spin of both droids use the second droid's direction and
   move state.

   The nod is the stock nod without its turn back: once the part reaches 33,
   it keeps turning down, all the way round. Mods made for this rule expect
   it.

   In the high-rate mode, the steps scale with dtTicks as in
   XwaHangarMotion_UpdateHangarDroid, and the random draws come on the
   legacy cadence. */
void XwaHangarMotion_UpdateDroidParts(int sceneIdx, int objectIdx, int dtTicks) {
	XwaHangarDroidPart parts[XWA_CRAFT_MESH_SLOT_COUNT];
	const int highRate = XwaModernFlightTiming_IsHighRate();
	CraftData* craft;
	int count;
	int index;

	craft = g_objectTable[objectIdx].mobj->pCraft;
	g_curCraft = craft;
	if (sceneIdx == 1 && (!highRate || s_cadenceDue) && (GameRand() & 0xffff) % 100 < 4) {
		g_hangarSceneObjects[1].meshRotationDir = (GameRand() & 1) - 1;
	}
	count = XwaArticulation_HangarDroidParts((unsigned int)objectIdx, parts, XWA_CRAFT_MESH_SLOT_COUNT);
	for (index = 0; index < count; ++index) {
		const int component = parts[index].component;
		XwaHangarPackedRotation* state = &s_droidPartRotations[sceneIdx][component];
		uint8_t rotation = craft->meshRotation[component];

		switch (parts[index].motion) {
			case XWA_HANGAR_DROID_NOD:
				if (highRate) {
					if (!state->scaledStateActive) {
						state->decreasing = (rotation & 1u) != 0;
						state->scaledStateActive = 1;
					}
					if (state->decreasing) {
						rotation = (uint8_t)(rotation - dtTicks);
					} else {
						rotation = (uint8_t)(rotation + dtTicks);
						if (s_cadenceDue && rotation == 4u && (GameRand() & 0xffff) > 0x200) {
							rotation = (uint8_t)(rotation - 2u);
						}
						if (rotation == 32u) {
							rotation = 33u;
							state->decreasing = 1;
						}
					}
					break;
				}
				/* The low bit holds the direction again. */
				if (state->scaledStateActive) {
					if (((rotation & 1u) != 0) != state->decreasing) {
						rotation ^= 1u;
					}
					state->scaledStateActive = 0;
				}
				if ((rotation & 1u) != 0) {
					rotation = (uint8_t)(rotation - 2u);
				} else {
					rotation = (uint8_t)(rotation + 2u);
					if (rotation == 4u && (uint16_t)GameRand() > 0x200u) {
						rotation = (uint8_t)(rotation - 2u);
					}
					if (rotation == 32u) {
						rotation = 33u;
					}
				}
				break;
			case XWA_HANGAR_DROID_SWING:
				rotation = (uint8_t)(rotation + (highRate ? 2 * dtTicks : 4) *
													(int)g_hangarSceneObjects[1].meshRotationDir);
				break;
			case XWA_HANGAR_DROID_SPIN:
				if (g_hangarSceneObjects[1].moveState != 0) {
					rotation = (uint8_t)(rotation + (highRate ? 2 * dtTicks : 4));
				} else if (!highRate || s_cadenceDue) {
					++rotation;
				}
				break;
			default:
				break;
		}
		craft->meshRotation[component] = rotation;
	}
}

int XwaHangarMotion_IsCadenceDue(void) { return !XwaModernFlightTiming_IsHighRate() || s_cadenceDue; }

void XwaHangarMotion_PrepareOriginalHangarDroid(int objectIdx) {
	g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
	XwaHangarMotion_PrepareOriginalPackedRotation(g_curCraft, HANGARDROID_NOD(objectIdx),
												  &s_hangarDroidRotation);
}

void XwaHangarMotion_PrepareOriginalFamilyDroid(int sceneIdx, int objectIdx) {
	g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
	XwaHangarMotion_PrepareOriginalPackedRotation(g_curCraft, WORKDROID1_NOD_1(objectIdx),
												  &s_familyDroidRotations[sceneIdx][0]);
	XwaHangarMotion_PrepareOriginalPackedRotation(g_curCraft, WORKDROID1_NOD_2(objectIdx),
												  &s_familyDroidRotations[sceneIdx][1]);
}
