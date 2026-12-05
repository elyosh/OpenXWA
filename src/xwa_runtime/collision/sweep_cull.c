#include "xwa_runtime/collision/sweep_cull.h"

#include "xwa/assets/object_type_info.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/object/collision.h"
#include "xwa_runtime/models/opt_synth.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The rotation data of the meshes that laser sweeps test, by object type and
   mesh, with the matrix of the last rotation seen.
   collide_TestSweepAgainstModelMeshes needs both for every rotated mesh of
   every craft that every laser passes near. ModelMesh_GetRotScaleData
   searches the model's node tree, and the matrix needs a sine and a cosine.

   An entry is valid while no memory handle has been allocated or freed
   (g_handleGeneration), because the rotation data is in the model's handle
   memory, which never moves. The matrix is valid for the rotation it was
   built for: Math3D_BuildAxisAngleMatrix gets the same axis and angle, so it
   gives the same matrix. */
#define SWEEP_CULL_ROT_SCALE_CACHE_SIZE 4096u

static XwaSweepCullRotScale s_rotScaleCache[SWEEP_CULL_ROT_SCALE_CACHE_SIZE];

/* Returns the entry of `objectType` and `meshIndex`, which holds the
   ModelMesh_GetRotScaleData result. Returns NULL when the model isn't loaded,
   like that function. */
XwaSweepCullRotScale* XwaSweepCull_RotScaleEntry(int objectType, int meshIndex) {
	XwaSweepCullRotScale* entry;
	MemoryHandle modelHandle;

	if (!(g_objectTypes[objectType].assetFlags & 1)) {
		return NULL;
	}
	modelHandle = g_loadedModels.byObjectType[objectType];
	entry = &s_rotScaleCache[((unsigned int)objectType * 61u + (unsigned int)meshIndex) &
							 (SWEEP_CULL_ROT_SCALE_CACHE_SIZE - 1u)];
	if (entry->generation != g_handleGeneration + 1u || entry->objectType != (uint16_t)objectType ||
		entry->meshIndex != (uint16_t)meshIndex || entry->modelHandle != modelHandle) {
		entry->generation = g_handleGeneration + 1u;
		entry->objectType = (uint16_t)objectType;
		entry->meshIndex = (uint16_t)meshIndex;
		entry->modelHandle = modelHandle;
		entry->hasMatrix = 0;
		entry->rotScale = ModelMesh_GetRotScaleData(objectType, meshIndex);
	}
	return entry;
}

/* The rotation matrix of the entry's mesh at `meshRotation`, built as
   collide_TestSweepAgainstModelMeshes builds it. */
const Matrix3x3* XwaSweepCull_RotScaleMatrix(XwaSweepCullRotScale* entry, unsigned int meshRotation) {
	if (!entry->hasMatrix || entry->matrixRotation != (uint8_t)meshRotation) {
		float axisAngle[4];

		axisAngle[0] = entry->rotScale->rotationAxis.x * g_collideQ15ToUnitScale;
		axisAngle[1] = entry->rotScale->rotationAxis.y * g_collideQ15ToUnitScale;
		axisAngle[2] = entry->rotScale->rotationAxis.z * g_collideQ15ToUnitScale;
		axisAngle[3] = meshRotation * 0.024543673f;
		Math3D_BuildAxisAngleMatrix(&entry->matrix, axisAngle);
		entry->hasMatrix = 1;
		entry->matrixRotation = (uint8_t)meshRotation;
	}
	return &entry->matrix;
}

/* An early exit for collide_TestSweepAgainstModelMeshes. Most of its calls
   come from lasers that pass near a large craft without touching any mesh
   box. For those, the loop over the meshes does nothing but test boxes, so
   the early exit tests the sweep against all the meshes at once, and skips
   the loop when it misses them all.

   The loop tests the sweep's box against each mesh's box. A mesh without
   rotation data is tested against the sweep as it is, so a sweep that misses
   a box around all those meshes misses each of them.

   For a mesh with rotation data, the loop first rotates the sweep about the
   mesh's pivot, by an angle that changes as the mesh turns. The sweep's box
   is inside the ball around the sweep's middle that has the sweep as its
   diameter, and the mesh's box is inside a ball around the pivot. A rotation
   about the pivot doesn't change the sweep's length or its middle's distance
   to the pivot, so when the two balls are apart, the boxes are apart at any
   angle. The test allows for the matrix and the float math the loop uses:
   the matrix scales lengths a little when the axis isn't exactly a unit
   vector, and each rounding moves the rotated sweep a little.

   When the box around the meshes or a pivot ball touches the sweep, a second
   test goes through the meshes one by one, as the loop does. It skips the
   same meshes (destroyed parts, and turned meshes for a player's laser),
   turns the sweep with the same float steps, and tests each mesh's own box.
   A pivot ball that the sweep doesn't reach still rules its mesh out without
   the rotation. The loop is skipped only when no box test passes.

   The data of each object type is valid while no memory handle has been
   allocated or freed, like the rotation cache above. */
#define SWEEP_CULL_MARGIN 1.0e-4 /* the rounding allowance, much larger than needed */

enum {
	SWEEP_CULL_LAST_NONE,       /* no root node */
	SWEEP_CULL_LAST_TEXTURE,    /* the last root node is a texture */
	SWEEP_CULL_LAST_UNTESTED,   /* the last mesh has no descriptor */
	SWEEP_CULL_LAST_DESCRIPTOR, /* the last mesh has a descriptor */
};

static XwaSweepCullEntry s_entries[OBJ_Count];

/* Doubles the room of `items`, an array of `*capacity` items of `size`
   bytes, and updates `*capacity`. Returns NULL when out of memory, and then
   leaves `items` and `*capacity` as they were. */
static void* SweepCull_Grow(void* items, uint16_t* capacity, size_t size) {
	const uint16_t grownCapacity = *capacity != 0 ? (uint16_t)(*capacity * 2u) : 16u;
	void* grown = realloc(items, grownCapacity * size);

	if (grown != NULL) {
		*capacity = grownCapacity;
	}
	return grown;
}

/* How much Math3D_BuildAxisAngleMatrix's matrix can scale a length, at any
   angle, for an axis of length `axisLength`. The matrix is
   cos I + sin [a]x + (1 - cos) a a^T. It scales the part of a vector along
   the axis by 1 + (1 - cos)(L^2 - 1), and the part across it by
   sqrt(cos^2 + sin^2 L^2). */
static void SweepCull_AxisAngleScaleRange(double axisLength, double* minScale, double* maxScale) {
	const double k = axisLength * axisLength - 1.0;
	const double alongLow = k < 0.0 ? 1.0 + 2.0 * k : 1.0;
	const double alongHigh = k < 0.0 ? 1.0 : 1.0 + 2.0 * k;
	const double acrossLow = k < 0.0 ? sqrt(1.0 + k) : 1.0;
	const double acrossHigh = k < 0.0 ? 1.0 : sqrt(1.0 + k);
	double alongMin;
	double alongMax;

	if (alongLow <= 0.0 && alongHigh >= 0.0) {
		alongMin = 0.0;
	} else {
		alongMin = fabs(alongLow) < fabs(alongHigh) ? fabs(alongLow) : fabs(alongHigh);
	}
	alongMax = fabs(alongLow) > fabs(alongHigh) ? fabs(alongLow) : fabs(alongHigh);
	*minScale = alongMin < acrossLow ? alongMin : acrossLow;
	*maxScale = alongMax > acrossHigh ? alongMax : acrossHigh;
}

static int SweepCull_AddPivot(XwaSweepCullEntry* entry, const MeshDescriptor* descriptor,
							  const OptRotationScale* rotScale) {
	XwaSweepCullPivot* pivot;
	float axis[3];
	double axisLength;
	double minScale;
	double maxScale;
	double margin;
	double boxRadiusSquared;
	double pivotLength;
	int corner;

	if (entry->pivotCount == entry->pivotCapacity) {
		XwaSweepCullPivot* pivots =
			SweepCull_Grow(entry->pivots, &entry->pivotCapacity, sizeof *entry->pivots);

		if (pivots == NULL) {
			return 0;
		}
		entry->pivots = pivots;
	}
	pivot = &entry->pivots[entry->pivotCount++];
	pivot->pivot[0] = rotScale->pivot.x;
	pivot->pivot[1] = rotScale->pivot.y;
	pivot->pivot[2] = rotScale->pivot.z;

	/* The axis as the loop gives it to Math3D_BuildAxisAngleMatrix. */
	axis[0] = rotScale->rotationAxis.x * g_collideQ15ToUnitScale;
	axis[1] = rotScale->rotationAxis.y * g_collideQ15ToUnitScale;
	axis[2] = rotScale->rotationAxis.z * g_collideQ15ToUnitScale;
	axisLength = sqrt((double)axis[0] * axis[0] + (double)axis[1] * axis[1] + (double)axis[2] * axis[2]);
	SweepCull_AxisAngleScaleRange(axisLength, &minScale, &maxScale);
	/* Without a rotation, the loop tests the sweep as it is. */
	if (minScale > 1.0) {
		minScale = 1.0;
	}
	if (maxScale < 1.0) {
		maxScale = 1.0;
	}

	boxRadiusSquared = 0.0;
	for (corner = 0; corner < 8; ++corner) {
		const double x = ((corner & 1) ? descriptor->boxMax.x : descriptor->boxMin.x) - pivot->pivot[0];
		const double y = ((corner & 2) ? descriptor->boxMax.y : descriptor->boxMin.y) - pivot->pivot[1];
		const double z = ((corner & 4) ? descriptor->boxMax.z : descriptor->boxMin.z) - pivot->pivot[2];
		const double distanceSquared = x * x + y * y + z * z;

		if (distanceSquared > boxRadiusSquared) {
			boxRadiusSquared = distanceSquared;
		}
	}
	pivotLength = sqrt(pivot->pivot[0] * pivot->pivot[0] + pivot->pivot[1] * pivot->pivot[1] +
					   pivot->pivot[2] * pivot->pivot[2]);

	/* The rounding moves each rotated end of the sweep by at most
	   margin * ((maxScale + 1) * |end - pivot| + |pivot|), and
	   |end - pivot| <= |middle - pivot| + halfLength. */
	margin = SWEEP_CULL_MARGIN * (1.0 + axisLength * axisLength);
	minScale -= 2.0 * margin * (maxScale + 1.0);
	pivot->sweepScaleSquared = minScale > 0.0 ? minScale * minScale : 0.0;
	pivot->lengthScale = maxScale + 2.0 * margin * (maxScale + 1.0);
	pivot->reach = sqrt(boxRadiusSquared) + 2.0 * margin * pivotLength + 1.0e-3;
	return 1;
}

/* The early-exit data of `objectType`, whose model is `model`, or NULL when
   the early exit can't be used for it. Call it only when
   ModelMesh_GetObjectTypeMeshDescriptor gives the type's own descriptors. */
const XwaSweepCullEntry* XwaSweepCull_Entry(unsigned int objectType, const OptimizedPolyObject* model) {
	XwaSweepCullEntry* entry;
	const MemoryHandle modelHandle = g_loadedModels.byObjectType[objectType];
	const uint8_t modelLoaded = (uint8_t)(g_objectTypes[objectType].assetFlags & 1);
	int i;

	entry = &s_entries[objectType];
	if (entry->generation == g_handleGeneration + 1u && entry->model == model &&
		entry->modelHandle == modelHandle && entry->modelLoaded == modelLoaded &&
		entry->descriptorCount == g_objectTypeMeshCache[objectType].meshCount) {
		return entry->usable ? entry : NULL;
	}

	entry->generation = g_handleGeneration + 1u;
	entry->model = model;
	entry->modelHandle = modelHandle;
	entry->modelLoaded = modelLoaded;
	entry->descriptorCount = g_objectTypeMeshCache[objectType].meshCount;
	entry->usable = 0;
	entry->lastNode = SWEEP_CULL_LAST_NONE;
	entry->hasStaticBox = 0;
	entry->meshCount = 0;
	entry->pivotCount = 0;
	entry->testedCount = 0;
	entry->ownTurningCount = 0;

	/* The meshes as the loop walks them. */
	for (i = 0; i < model->rootNodeCount; i++) {
		const OptNode* node = model->rootNodes[i];
		const MeshDescriptor* descriptor;
		const OptRotationScale* rotScale;
		XwaSweepCullMesh* mesh;
		int meshIndex;

		if (node->nodeType == OPT_TEXTURE || node->nodeType == OPT_TEXTURE_REF) {
			entry->lastNode = SWEEP_CULL_LAST_TEXTURE;
			continue;
		}
		meshIndex = entry->meshCount;
		if (meshIndex >= XWA_CRAFT_MESH_SLOT_COUNT) {
			/* The loop reads craft data past its arrays. */
			return NULL;
		}
		++entry->meshCount;
		descriptor = OptSynth_MeshCollides(model, meshIndex)
						 ? ModelMesh_GetObjectTypeMeshDescriptor((int)objectType, meshIndex)
						 : NULL;
		if (descriptor == NULL) {
			entry->lastNode = SWEEP_CULL_LAST_UNTESTED;
			continue;
		}
		entry->lastNode = SWEEP_CULL_LAST_DESCRIPTOR;

		if (entry->testedCount == entry->testedCapacity) {
			XwaSweepCullMesh* tested =
				SweepCull_Grow(entry->tested, &entry->testedCapacity, sizeof *entry->tested);

			if (tested == NULL) {
				return NULL;
			}
			entry->tested = tested;
		}
		mesh = &entry->tested[entry->testedCount++];
		mesh->boxMin = descriptor->boxMin;
		mesh->boxMax = descriptor->boxMax;
		mesh->meshIndex = (uint16_t)meshIndex;
		mesh->pivot = -1;
		{
			const MeshType meshType = ModelMesh_GetObjectTypeMeshType((int)objectType, meshIndex);

			mesh->ownSweepSkips =
				meshType == MESH_GunTurret || meshType == MESH_SmallGun || meshType == MESH_RotaryGunTurret;
		}

		rotScale = ModelMesh_GetRotScaleData((int)objectType, meshIndex);
		if (rotScale != NULL) {
			mesh->pivot = (int16_t)entry->pivotCount;
			if (!SweepCull_AddPivot(entry, descriptor, rotScale)) {
				return NULL;
			}
			if (!mesh->ownSweepSkips) {
				if (entry->ownTurningCount == entry->ownTurningCapacity) {
					uint16_t* ownTurning = SweepCull_Grow(entry->ownTurning, &entry->ownTurningCapacity,
														  sizeof *entry->ownTurning);

					if (ownTurning == NULL) {
						return NULL;
					}
					entry->ownTurning = ownTurning;
				}
				entry->ownTurning[entry->ownTurningCount++] = (uint16_t)(entry->testedCount - 1u);
			}
		} else if (!entry->hasStaticBox) {
			entry->hasStaticBox = 1;
			entry->staticBoxMin = descriptor->boxMin;
			entry->staticBoxMax = descriptor->boxMax;
		} else {
			entry->staticBoxMin.x = fminf(entry->staticBoxMin.x, descriptor->boxMin.x);
			entry->staticBoxMin.y = fminf(entry->staticBoxMin.y, descriptor->boxMin.y);
			entry->staticBoxMin.z = fminf(entry->staticBoxMin.z, descriptor->boxMin.z);
			entry->staticBoxMax.x = fmaxf(entry->staticBoxMax.x, descriptor->boxMax.x);
			entry->staticBoxMax.y = fmaxf(entry->staticBoxMax.y, descriptor->boxMax.y);
			entry->staticBoxMax.z = fmaxf(entry->staticBoxMax.z, descriptor->boxMax.z);
		}
	}
	entry->usable = 1;
	return entry;
}

/* Whether the sweep, with middle `middle` and half length `halfLength`,
   doesn't reach the pivot ball, so it misses the mesh's box at any angle.
   Written so that a NaN gives 0. */
static int SweepCull_SweepMissesPivotBall(const XwaSweepCullPivot* pivot, const double middle[3],
										  double halfLength) {
	const double x = middle[0] - pivot->pivot[0];
	const double y = middle[1] - pivot->pivot[1];
	const double z = middle[2] - pivot->pivot[2];
	const double reach = pivot->lengthScale * halfLength + pivot->reach;

	return pivot->sweepScaleSquared * (x * x + y * y + z * z) > reach * reach;
}

/* Whether the loop would find the sweep inside the box of a mesh, and test
   the mesh's faces. Goes through the meshes as the loop does. */
static int SweepCull_SweepTouchesAMeshBox(const XwaSweepCullEntry* entry, unsigned int sourceObjIdx,
										  const ObjectRecord* targetObj, const double middle[3],
										  double halfLength) {
	const Vec3f start = g_collideSweepWalkerStart;
	const Vec3f end = g_collideSweepWalkerEnd;
	const CraftData* craft = targetObj->mobj != NULL ? targetObj->mobj->pCraft : NULL;
	const int playerLaser = g_objectTable[sourceObjIdx].playerOwnerIdx != -1;
	uint16_t m;

	for (m = 0; m < entry->testedCount; ++m) {
		const XwaSweepCullMesh* mesh = &entry->tested[m];
		unsigned int meshRotation = 0;
		XwaSweepCullRotScale* rotScaleEntry;
		const OptRotationScale* rotScale;
		Vec3f meshStart;
		Vec3f meshEnd;

		if (craft != NULL) {
			if (craft->componentHp[mesh->meshIndex] == 0) {
				continue;
			}
			meshRotation = craft->meshRotation[mesh->meshIndex];
			if (meshRotation != 0 && playerLaser) {
				continue;
			}
		}
		if (meshRotation == 0) {
			if (XwaSweepCull_SweepTouchesBox(&start, &end, &mesh->boxMin, &mesh->boxMax)) {
				return 1;
			}
			continue;
		}
		if (mesh->pivot >= 0 &&
			SweepCull_SweepMissesPivotBall(&entry->pivots[mesh->pivot], middle, halfLength)) {
			continue;
		}

		/* The loop's rotation of the sweep about the mesh's pivot. */
		meshStart = start;
		meshEnd = end;
		rotScaleEntry = XwaSweepCull_RotScaleEntry(targetObj->objectType, mesh->meshIndex);
		rotScale = rotScaleEntry != NULL ? rotScaleEntry->rotScale : NULL;
		if (rotScale != NULL) {
			Matrix3x3 matrix;

			meshStart.x -= rotScale->pivot.x;
			meshStart.y -= rotScale->pivot.y;
			meshStart.z -= rotScale->pivot.z;
			meshEnd.x -= rotScale->pivot.x;
			meshEnd.y -= rotScale->pivot.y;
			meshEnd.z -= rotScale->pivot.z;
			matrix = *XwaSweepCull_RotScaleMatrix(rotScaleEntry, meshRotation);
			Math3D_RotateVec3(&meshStart, &matrix);
			Math3D_RotateVec3(&meshEnd, &matrix);
			meshStart.x += rotScale->pivot.x;
			meshStart.y += rotScale->pivot.y;
			meshStart.z += rotScale->pivot.z;
			meshEnd.x += rotScale->pivot.x;
			meshEnd.y += rotScale->pivot.y;
			meshEnd.z += rotScale->pivot.z;
		}
		if (XwaSweepCull_SweepTouchesBox(&meshStart, &meshEnd, &mesh->boxMin, &mesh->boxMax)) {
			return 1;
		}
	}
	return 0;
}

/* Whether the sweep misses every mesh box of the target, so the loop of
   collide_TestSweepAgainstModelMeshes would test no faces. When it does,
   leaves the globals as the loop would leave them, and returns 1. Returns 0
   when the loop must run. */
int XwaSweepCull_SweepMissesEveryMesh(unsigned int sourceObjIdx, unsigned int targetObjIdx,
									  const ObjectRecord* targetObj, const OptimizedPolyObject* model) {
	const unsigned int objectType = (uint16_t)targetObj->objectType;
	const XwaSweepCullEntry* entry;
	const Vec3f start = g_collideSweepWalkerStart;
	const Vec3f end = g_collideSweepWalkerEnd;
	const MobileObject* targetMobj;
	double middle[3] = { 0.0, 0.0, 0.0 };
	double halfLength = 0.0;
	int missesAll;
	uint16_t p;

	/* The loop skips some meshes in the proving grounds and when a craft
	   tests its own model, and its mesh numbers start at the ordinal. */
	if (g_provingGroundsModeActive || sourceObjIdx == targetObjIdx || g_collideSweepCurrentMeshOrdinal != 0 ||
		objectType >= OBJ_Count) {
		return 0;
	}
	/* ModelMesh_GetObjectTypeMeshDescriptor gives the cockpit's or the
	   exterior model's descriptors for the local player's craft type. */
	if (((g_cockpitViewActive && g_cockpitModel != 0) || (g_drawingOwnCraft && g_exteriorModel != 0)) &&
		g_objectTable[g_players[g_localPlayer].objectIndex].objectType == targetObj->objectType) {
		return 0;
	}
	entry = XwaSweepCull_Entry(objectType, model);
	if (entry == NULL) {
		return 0;
	}

	if (entry->pivotCount != 0) {
		const double dx = (double)end.x - start.x;
		const double dy = (double)end.y - start.y;
		const double dz = (double)end.z - start.z;

		middle[0] = 0.5 * ((double)start.x + end.x);
		middle[1] = 0.5 * ((double)start.y + end.y);
		middle[2] = 0.5 * ((double)start.z + end.z);
		halfLength = 0.5 * sqrt(dx * dx + dy * dy + dz * dz);
	}

	/* collide_TransformSweepToModelLocal set the walker to the sweep, so
	   this is the loop's test for a mesh without rotation data. */
	missesAll = !entry->hasStaticBox ||
				!XwaSweepCull_SweepTouchesBox(&start, &end, &entry->staticBoxMin, &entry->staticBoxMax);
	for (p = 0; missesAll && p < entry->pivotCount; ++p) {
		missesAll = SweepCull_SweepMissesPivotBall(&entry->pivots[p], middle, halfLength);
	}
	if (!missesAll && SweepCull_SweepTouchesAMeshBox(entry, sourceObjIdx, targetObj, middle, halfLength)) {
		return 0;
	}

	/* Every mesh misses. The loop would end with the ordinal at the mesh
	   count and the walker back on the sweep, and with the rotation angle
	   that it set for the last root node. */
	g_collideSweepCurrentMeshOrdinal = entry->meshCount;
	switch (entry->lastNode) {
		case SWEEP_CULL_LAST_NONE:
			break;

		case SWEEP_CULL_LAST_TEXTURE:
		case SWEEP_CULL_LAST_UNTESTED:
			g_collideCurrentMeshRotationAngle = 0.0f;
			break;

		default:
			g_collideCurrentMeshRotationAngle = 0.0f;
			targetMobj = targetObj->mobj;
			if (targetMobj != NULL && targetMobj->pCraft != NULL) {
				const CraftData* craft = targetMobj->pCraft;
				const unsigned int lastMesh = entry->meshCount - 1u;
				unsigned int meshRotation;

				if (craft->componentHp[lastMesh] == 0) {
					break;
				}
				meshRotation = craft->meshRotation[lastMesh];
				if (meshRotation != 0 && g_objectTable[sourceObjIdx].playerOwnerIdx != -1) {
					break;
				}
				g_collideCurrentMeshRotationAngle = meshRotation * 0.024543673f;
			}
			break;
	}
	return 1;
}
