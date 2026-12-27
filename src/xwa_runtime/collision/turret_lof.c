#include "xwa_runtime/collision/turret_lof.h"

#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/opt_model.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/collision_opt.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/render/renderer.h"
#include "xwa/util/memory.h"
#include "xwa_runtime/collision/sweep_cull.h"
#include "xwa_runtime/models/opt_synth.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"

#include <float.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Turret lines of fire against the craft's own hull.

   The AI checks the line of fire from a turret to each target it considers
   with a sweep against the craft's own model: collide_CheckSweptModelCollision
   with the craft as source and target. In large battles, these sweeps take
   most of the AI's time. The line starts at a weapon hardpoint, which is a
   fixed point of the model. So in the model's frame, the result depends only
   on the direction and the distance of the target, and on the state of the
   craft's parts.

   XwaTurretLof_Check answers most checks from a map of the
   directions around the hardpoint. There is one map for each object type,
   hardpoint, face group choice and skipped mesh: the Super Star Destroyer's
   sweep against its own model skips the mesh that its last warhead launch
   noted. A map is a cube around the hardpoint, with TURRET_LOF_CELLS x
   TURRET_LOF_CELLS cells on each face. A cell is filled the first time a
   check needs it: the sweep runs along the cell's four corner lines and its
   center line, against the model with every part intact and none turned.
   The cell is clear when no line hits the hull, blocked when every line
   hits the same mesh, and mixed otherwise.

   A cell is also mixed when a line hits the hull closer than
   TURRET_LOF_START_MARGIN to the hardpoint. The real sweep starts a few
   units away from the hardpoint, because of the rounding of the rotations,
   and the sweep counts a face as hit at the start when the start is closer
   than 10 units to the face's plane. So for a hardpoint next to a face, the
   map's lines hit at the start in every direction, but the real sweep often
   doesn't.

   A check runs the real sweep instead of using the map when:
   - the cell is mixed: the edge of the hull or of a mesh, seen from the
	 hardpoint, crosses it, or the hull is next to the hardpoint;
   - the cell is blocked, and the target is about as far as the hits;
   - the mesh that blocks the cell is destroyed or turned on this craft;
   - the answer is clear, and the line passes near a mesh that is turned on
	 this craft.
   So the answer differs from the real sweep only when a part of the hull or
   a gap smaller than a cell lies between the cell's lines, or when the
   rounding brings the start of a clear line within 10 units of a face's
   plane. This can change the simulation, but a map depends only on the
   model, so the simulation stays deterministic. A map stays valid until a
   model is freed. The caches of sweep_cull.c are rebuilt whenever a memory
   handle is allocated or freed, but refilling every map would slow down
   the next AI steps. */
#define TURRET_LOF_CELLS 16
#define TURRET_LOF_CORNERS (TURRET_LOF_CELLS + 1)
#define TURRET_LOF_MAP_COUNT 1024u
#define TURRET_LOF_MAP_PROBES 16u
/* The real sweep starts at most 16 units from the hardpoint on each axis,
   so up to about 28 units away, and a face counts as hit at the start when
   the start is closer than 10 units to the face's plane. */
#define TURRET_LOF_START_MARGIN 64.0f

/* The number of models that OptModel_FreeHandle has freed. */
static uint32_t s_modelFreeCount;

enum {
	TURRET_LOF_UNKNOWN,
	TURRET_LOF_CLEAR,
	TURRET_LOF_BLOCKED,
	TURRET_LOF_MIXED,
};

/* A line of a map, with the first hit of the sweep along it. */
typedef struct TurretLofSample {
	float distance;       /* from the hardpoint to the hit */
	uint16_t meshOrdinal; /* the hit mesh's ordinal, 0 when the line is clear */
	uint8_t state;        /* TURRET_LOF_UNKNOWN, CLEAR or BLOCKED */
} TurretLofSample;

/* A cell of a map, with what a check needs from its five lines. */
typedef struct TurretLofCell {
	uint8_t state;        /* TURRET_LOF_* */
	uint16_t meshOrdinal; /* the mesh that blocks a blocked cell */
	float nearest;        /* the nearest and farthest hits of a blocked cell */
	float farthest;
} TurretLofCell;

typedef struct TurretLofFace {
	TurretLofCell cells[TURRET_LOF_CELLS][TURRET_LOF_CELLS];
	TurretLofSample corners[TURRET_LOF_CORNERS][TURRET_LOF_CORNERS];
	TurretLofSample centers[TURRET_LOF_CELLS][TURRET_LOF_CELLS];
} TurretLofFace;

typedef struct TurretLofMap {
	uint32_t generation; /* s_modelFreeCount + 1, 0 for an empty entry */
	const OptimizedPolyObject* model;
	MemoryHandle modelHandle;
	uint16_t objectType;
	uint8_t selector;
	int skippedMesh;         /* the mesh that the sweep skips, or -1 */
	int hardpoint[3];        /* in the model's frame */
	double reach;            /* the length of the lines, past every mesh box */
	TurretLofFace* faces[6]; /* +x, -x, +y, -y, +z, -z */
} TurretLofMap;

static TurretLofMap s_maps[TURRET_LOF_MAP_COUNT];

/* The globals that a sweep through collide_TestSweepAgainstOptNode writes. */
typedef struct TurretLofSweepGlobals {
	Vec3f walkerStart;
	Vec3f walkerEnd;
	Vec3f localStart;
	Vec3f localEnd;
	Vec3f glowMarkNormal;
	Vec3f glowMarkUAxisRef;
	GlowMarkPlaneScratch glowMarkPlane;
	OptRotationScale* rotScaleData;
	OptNode* meshVertsNode;
	float rotationAngle;
	float hitFraction;
	float edgeCross;
	float planeEpsilonPos;
	float planeEpsilonNeg;
	int faceGroupSelector;
	int currentMeshOrdinal;
	int hitMeshOrdinal;
	int rejectNearStartHits;
	uint16_t glowMarkWorldSegmentMode;
} TurretLofSweepGlobals;

static void TurretLof_SaveSweepGlobals(TurretLofSweepGlobals* saved) {
	saved->walkerStart = g_collideSweepWalkerStart;
	saved->walkerEnd = g_collideSweepWalkerEnd;
	saved->localStart = g_collideSweepLocalStart;
	saved->localEnd = g_collideSweepLocalEnd;
	if (g_glowMarkScratchNormalVec != NULL) {
		saved->glowMarkNormal = *g_glowMarkScratchNormalVec;
	}
	if (g_glowMarkScratchUAxisRefVec != NULL) {
		saved->glowMarkUAxisRef = *g_glowMarkScratchUAxisRefVec;
	}
	saved->glowMarkPlane = g_glowMarkPlaneScratch;
	saved->rotScaleData = g_collideCurrentRotScaleData;
	saved->meshVertsNode = g_collideCurrentMeshVertsNode;
	saved->rotationAngle = g_collideCurrentMeshRotationAngle;
	saved->hitFraction = g_collideSweepHitFraction;
	saved->edgeCross = g_collidePolygonEdgeCrossScratch;
	saved->planeEpsilonPos = g_collidePlaneEpsilonPos;
	saved->planeEpsilonNeg = g_collidePlaneEpsilonNeg;
	saved->faceGroupSelector = g_collideFaceGroupChildSelector;
	saved->currentMeshOrdinal = g_collideSweepCurrentMeshOrdinal;
	saved->hitMeshOrdinal = g_collideSweepHitMeshOrdinal;
	saved->rejectNearStartHits = g_collideSweepRejectNearStartHits;
	saved->glowMarkWorldSegmentMode = g_glowMarkWorldSegmentMode;
}

static void TurretLof_RestoreSweepGlobals(const TurretLofSweepGlobals* saved) {
	g_collideSweepWalkerStart = saved->walkerStart;
	g_collideSweepWalkerEnd = saved->walkerEnd;
	g_collideSweepLocalStart = saved->localStart;
	g_collideSweepLocalEnd = saved->localEnd;
	if (g_glowMarkScratchNormalVec != NULL) {
		*g_glowMarkScratchNormalVec = saved->glowMarkNormal;
	}
	if (g_glowMarkScratchUAxisRefVec != NULL) {
		*g_glowMarkScratchUAxisRefVec = saved->glowMarkUAxisRef;
	}
	g_glowMarkPlaneScratch = saved->glowMarkPlane;
	g_collideCurrentRotScaleData = saved->rotScaleData;
	g_collideCurrentMeshVertsNode = saved->meshVertsNode;
	g_collideCurrentMeshRotationAngle = saved->rotationAngle;
	g_collideSweepHitFraction = saved->hitFraction;
	g_collidePolygonEdgeCrossScratch = saved->edgeCross;
	g_collidePlaneEpsilonPos = saved->planeEpsilonPos;
	g_collidePlaneEpsilonNeg = saved->planeEpsilonNeg;
	g_collideFaceGroupChildSelector = saved->faceGroupSelector;
	g_collideSweepCurrentMeshOrdinal = saved->currentMeshOrdinal;
	g_collideSweepHitMeshOrdinal = saved->hitMeshOrdinal;
	g_collideSweepRejectNearStartHits = saved->rejectNearStartHits;
	g_glowMarkWorldSegmentMode = saved->glowMarkWorldSegmentMode;
}

/* Fills `sample` with the first hit of the sweep from `start` to `end`, in
   the model's frame, against the model with every part intact and none
   turned. The sweep is the one collide_TestSweepAgainstModelMeshes runs for
   a craft against its own model. Leaves the globals as they were. */
static void TurretLof_Sweep(const TurretLofMap* map, OptimizedPolyObject* model, const Vec3f* start,
							const Vec3f* end, TurretLofSample* sample) {
	TurretLofSweepGlobals saved;
	int i;

	TurretLof_SaveSweepGlobals(&saved);
	g_collidePlaneEpsilonPos = 10.0f;
	g_collidePlaneEpsilonNeg = -10.0f;
	g_collideSweepRejectNearStartHits = 0;
	g_collideSweepWalkerStart = *start;
	g_collideSweepLocalStart = *start;
	g_collideSweepWalkerEnd = *end;
	g_collideSweepLocalEnd = *end;
	g_collideSweepHitMeshOrdinal = 0;
	g_collideSweepHitFraction = 2.0f;
	g_collideSweepCurrentMeshOrdinal = 0;
	g_collideCurrentMeshVertsNode = NULL;
	g_collideFaceGroupChildSelector = map->selector;
	for (i = 0; i < model->rootNodeCount; i++) {
		OptNode* node = model->rootNodes[i];
		const MeshDescriptor* descriptor;
		MeshType meshType;
		int meshIndex;

		g_collideCurrentMeshRotationAngle = 0.0f;
		if (node->nodeType == OPT_TEXTURE || node->nodeType == OPT_TEXTURE_REF) {
			continue;
		}
		meshIndex = g_collideSweepCurrentMeshOrdinal++;
		meshType = ModelMesh_GetObjectTypeMeshType(map->objectType, meshIndex);
		if (meshType == MESH_GunTurret || meshType == MESH_SmallGun || meshType == MESH_RotaryGunTurret) {
			continue;
		}
		descriptor = OptSynth_MeshCollides(model, meshIndex)
						 ? ModelMesh_GetObjectTypeMeshDescriptor(map->objectType, meshIndex)
						 : NULL;
		if (descriptor == NULL || meshIndex == map->skippedMesh) {
			continue;
		}
		if (XwaSweepCull_SweepTouchesBox(&g_collideSweepWalkerStart, &g_collideSweepWalkerEnd,
										 &descriptor->boxMin, &descriptor->boxMax)) {
			collide_TestSweepAgainstOptNode(model, node);
		}
		g_collideSweepWalkerStart = g_collideSweepLocalStart;
		g_collideSweepWalkerEnd = g_collideSweepLocalEnd;
	}
	if (g_collideSweepHitMeshOrdinal != 0) {
		const double dx = (double)end->x - start->x;
		const double dy = (double)end->y - start->y;
		const double dz = (double)end->z - start->z;

		sample->state = TURRET_LOF_BLOCKED;
		sample->meshOrdinal = (uint16_t)g_collideSweepHitMeshOrdinal;
		sample->distance = (float)(g_collideSweepHitFraction * sqrt(dx * dx + dy * dy + dz * dz));
	} else {
		sample->state = TURRET_LOF_CLEAR;
		sample->meshOrdinal = 0;
		sample->distance = 0.0f;
	}
	TurretLof_RestoreSweepGlobals(&saved);
}

/* Fills `sample` with the line of the map's face `face` at (u, v), from -1
   to 1 across the face. */
static void TurretLof_FillSample(const TurretLofMap* map, OptimizedPolyObject* model, int face, double u,
								 double v, TurretLofSample* sample) {
	const int axis = face >> 1;
	double direction[3];
	double scale;
	Vec3f start;
	Vec3f end;

	direction[axis] = (face & 1) ? -1.0 : 1.0;
	direction[axis == 0 ? 1 : 0] = u;
	direction[axis == 2 ? 1 : 2] = v;
	scale = map->reach /
			sqrt(direction[0] * direction[0] + direction[1] * direction[1] + direction[2] * direction[2]);
	start.x = (float)map->hardpoint[0];
	start.y = (float)map->hardpoint[1];
	start.z = (float)map->hardpoint[2];
	end.x = (float)(map->hardpoint[0] + direction[0] * scale);
	end.y = (float)(map->hardpoint[1] + direction[1] * scale);
	end.z = (float)(map->hardpoint[2] + direction[2] * scale);
	TurretLof_Sweep(map, model, &start, &end, sample);
}

/* The map of `hardpoint` on `objectType`'s model. */
static TurretLofMap* TurretLof_Map(unsigned int objectType, int selector, int skippedMesh,
								   const int hardpoint[3], const OptimizedPolyObject* model,
								   const XwaSweepCullEntry* entry) {
	const MemoryHandle modelHandle = g_loadedModels[objectType];
	TurretLofMap* map = NULL;
	uint32_t hash;
	unsigned int probe;
	double reachSquared;
	uint16_t m;
	int face;

	hash = (uint32_t)objectType * 2654435761u ^ (uint32_t)selector ^ (uint32_t)skippedMesh << 2;
	hash = (hash ^ (uint32_t)hardpoint[0]) * 2654435761u;
	hash = (hash ^ (uint32_t)hardpoint[1]) * 2654435761u;
	hash = (hash ^ (uint32_t)hardpoint[2]) * 2654435761u;
	hash ^= hash >> 16;
	for (probe = 0; probe < TURRET_LOF_MAP_PROBES; ++probe) {
		TurretLofMap* candidate = &s_maps[(hash + probe) & (TURRET_LOF_MAP_COUNT - 1u)];

		if (candidate->generation == 0 ||
			(candidate->objectType == objectType && candidate->selector == selector &&
			 candidate->skippedMesh == skippedMesh && candidate->hardpoint[0] == hardpoint[0] &&
			 candidate->hardpoint[1] == hardpoint[1] && candidate->hardpoint[2] == hardpoint[2])) {
			map = candidate;
			break;
		}
	}
	if (map == NULL) {
		/* The table is full around this key: reuse the first entry. */
		map = &s_maps[hash & (TURRET_LOF_MAP_COUNT - 1u)];
	} else if (map->generation == s_modelFreeCount + 1u && map->model == model &&
			   map->modelHandle == modelHandle) {
		return map;
	}

	map->generation = s_modelFreeCount + 1u;
	map->model = model;
	map->modelHandle = modelHandle;
	map->objectType = (uint16_t)objectType;
	map->selector = (uint8_t)selector;
	map->skippedMesh = skippedMesh;
	map->hardpoint[0] = hardpoint[0];
	map->hardpoint[1] = hardpoint[1];
	map->hardpoint[2] = hardpoint[2];
	for (face = 0; face < 6; ++face) {
		if (map->faces[face] != NULL) {
			memset(map->faces[face], 0, sizeof *map->faces[face]);
		}
	}
	reachSquared = 0.0;
	for (m = 0; m < entry->testedCount; ++m) {
		const XwaSweepCullMesh* mesh = &entry->tested[m];
		int corner;

		for (corner = 0; corner < 8; ++corner) {
			const double x = ((corner & 1) ? mesh->boxMax.x : mesh->boxMin.x) - (double)hardpoint[0];
			const double y = ((corner & 2) ? mesh->boxMax.y : mesh->boxMin.y) - (double)hardpoint[1];
			const double z = ((corner & 4) ? mesh->boxMax.z : mesh->boxMin.z) - (double)hardpoint[2];
			const double distanceSquared = x * x + y * y + z * z;

			if (distanceSquared > reachSquared) {
				reachSquared = distanceSquared;
			}
		}
	}
	map->reach = sqrt(reachSquared) + 64.0;
	return map;
}

/* Whether every point of the segment from `start` to `end` is too far from
   the pivot for the pivot ball's mesh to reach it at any angle. */
static int TurretLof_SegmentMissesPivotBall(const XwaSweepCullPivot* pivot, const double start[3],
											const double end[3]) {
	const double d[3] = { end[0] - start[0], end[1] - start[1], end[2] - start[2] };
	const double w[3] = { pivot->pivot[0] - start[0], pivot->pivot[1] - start[1],
						  pivot->pivot[2] - start[2] };
	const double lengthSquared = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
	double t = lengthSquared > 0.0 ? (w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / lengthSquared : 0.0;
	double distanceSquared;
	double reach;
	int k;

	t = t < 0.0 ? 0.0 : t > 1.0 ? 1.0 : t;
	distanceSquared = 0.0;
	for (k = 0; k < 3; ++k) {
		const double offset = w[k] - t * d[k];

		distanceSquared += offset * offset;
	}
	/* The rotation's rounding grows with the length of the line. */
	reach = pivot->reach + 16.0 + 1.0e-3 * sqrt(lengthSquared);
	return pivot->sweepScaleSquared * distanceSquared > reach * reach;
}

/* The answer of the map to a line of fire from the hardpoint to `target`, in
   the model's frame: 0 when it is clear, the ordinal of a mesh that blocks it,
   or -1 when the real sweep must run. The sweep skips the mesh `skippedMesh`,
   or none when it is -1. */
static int TurretLof_Answer(OptimizedPolyObject* model, unsigned int objectType, int selector,
							const CraftData* craft, const XwaSweepCullEntry* entry, const int hardpoint[3],
							const int target[3], int skippedMesh) {
	const int64_t d[3] = { (int64_t)target[0] - hardpoint[0], (int64_t)target[1] - hardpoint[1],
						   (int64_t)target[2] - hardpoint[2] };
	const int64_t absolute[3] = { d[0] < 0 ? -d[0] : d[0], d[1] < 0 ? -d[1] : d[1], d[2] < 0 ? -d[2] : d[2] };
	TurretLofMap* map;
	TurretLofFace* face;
	TurretLofCell* cell;
	int axis;
	int faceIndex;
	int64_t major;
	int64_t cellU;
	int64_t cellV;
	int i;
	int j;
	int k;

	axis = absolute[0] >= absolute[1] && absolute[0] >= absolute[2] ? 0 : absolute[1] >= absolute[2] ? 1 : 2;
	major = absolute[axis];
	if (major == 0) {
		return -1;
	}
	faceIndex = 2 * axis + (d[axis] < 0);
	cellU = (d[axis == 0 ? 1 : 0] + major) * TURRET_LOF_CELLS / (2 * major);
	cellV = (d[axis == 2 ? 1 : 2] + major) * TURRET_LOF_CELLS / (2 * major);
	i = cellU >= TURRET_LOF_CELLS ? TURRET_LOF_CELLS - 1 : (int)cellU;
	j = cellV >= TURRET_LOF_CELLS ? TURRET_LOF_CELLS - 1 : (int)cellV;

	map = TurretLof_Map(objectType, selector, skippedMesh, hardpoint, model, entry);
	if (map->faces[faceIndex] == NULL) {
		map->faces[faceIndex] = calloc(1, sizeof *map->faces[faceIndex]);
		if (map->faces[faceIndex] == NULL) {
			return -1;
		}
	}
	face = map->faces[faceIndex];
	cell = &face->cells[i][j];
	if (cell->state == TURRET_LOF_UNKNOWN) {
		TurretLofSample* samples[5];
		int sameMesh = 0;

		samples[0] = &face->corners[i][j];
		samples[1] = &face->corners[i + 1][j];
		samples[2] = &face->corners[i][j + 1];
		samples[3] = &face->corners[i + 1][j + 1];
		samples[4] = &face->centers[i][j];
		cell->nearest = FLT_MAX;
		cell->farthest = 0.0f;
		for (k = 0; k < 5; ++k) {
			if (samples[k]->state == TURRET_LOF_UNKNOWN) {
				const int cornerU = k == 4 ? 2 * i + 1 : 2 * (i + (k & 1));
				const int cornerV = k == 4 ? 2 * j + 1 : 2 * (j + (k >> 1));

				TurretLof_FillSample(map, model, faceIndex, -1.0 + (double)cornerU / TURRET_LOF_CELLS,
									 -1.0 + (double)cornerV / TURRET_LOF_CELLS, samples[k]);
			}
			sameMesh += samples[k]->meshOrdinal == samples[0]->meshOrdinal;
			cell->nearest = fminf(cell->nearest, samples[k]->distance);
			cell->farthest = fmaxf(cell->farthest, samples[k]->distance);
		}
		cell->meshOrdinal = samples[0]->meshOrdinal;
		cell->state = sameMesh != 5                             ? TURRET_LOF_MIXED
					  : cell->meshOrdinal == 0                  ? TURRET_LOF_CLEAR
					  : cell->nearest < TURRET_LOF_START_MARGIN ? TURRET_LOF_MIXED
																: TURRET_LOF_BLOCKED;
	}

	switch (cell->state) {
		case TURRET_LOF_CLEAR:
			break;

		case TURRET_LOF_BLOCKED: {
			const double distance =
				sqrt((double)d[0] * (double)d[0] + (double)d[1] * (double)d[1] + (double)d[2] * (double)d[2]);

			if (distance > 1.25 * cell->farthest + 64.0) {
				/* Past the hull. The real sweep runs when the blocking mesh is
				   gone or turned on this craft. */
				const unsigned int meshIndex = cell->meshOrdinal - 1u;

				if (craft->componentHp[meshIndex] == 0 || craft->meshRotation[meshIndex] != 0) {
					return -1;
				}
				return cell->meshOrdinal;
			}
			if (!(distance < 0.75 * cell->nearest - 64.0)) {
				return -1;
			}
			/* Before the hull. */
			break;
		}

		default:
			return -1;
	}

	/* Clear on the intact model. A turned mesh can block the line. */
	if (entry->ownTurningCount != 0) {
		const double start[3] = { hardpoint[0], hardpoint[1], hardpoint[2] };
		const double end[3] = { target[0], target[1], target[2] };
		uint16_t t;

		for (t = 0; t < entry->ownTurningCount; ++t) {
			const XwaSweepCullMesh* mesh = &entry->tested[entry->ownTurning[t]];

			if (craft->componentHp[mesh->meshIndex] != 0 && craft->meshRotation[mesh->meshIndex] != 0 &&
				!TurretLof_SegmentMissesPivotBall(&entry->pivots[mesh->pivot], start, end)) {
				return -1;
			}
		}
	}
	return 0;
}

/* A world point in the frame of `obj`'s model, as
   collide_TransformSweepToModelLocal computes it. */
static void TurretLof_ToModelFrame(const ObjectRecord* obj, int x, int y, int z, int out[3]) {
	const MobileObject* mobj = obj->mobj;
	const int dx = x - obj->world_x;
	const int dy = y - obj->world_y;
	const int dz = z - obj->world_z;

	out[0] = Math_Dot3Q15(dx, dy, dz, mobj->cachedSideX, mobj->cachedSideY, mobj->cachedSideZ);
	out[1] = -Math_Dot3Q15(dx, dy, dz, mobj->cachedFwdX, mobj->cachedFwdY, mobj->cachedFwdZ);
	out[2] = Math_Dot3Q15(dx, dy, dz, mobj->cachedUpX, mobj->cachedUpY, mobj->cachedUpZ);
}

int XwaTurretLof_Check(uint16_t objIdx, const int hardpoint[3]) {
	ObjectRecord* obj = &g_objectTable[objIdx];
	const unsigned int objectType = (uint16_t)obj->objectType;
	MobileObject* mobj = obj->mobj;
	const XwaSweepCullEntry* entry;
	MemoryHandle modelHandle;
	OptimizedPolyObject* model;
	int selector;
	int start[3];
	int target[3];
	int result;

	/* The cases where the real sweep isn't one sweep from the hardpoint
	   against the model's own descriptors, or where its face groups depend on
	   more than the craft's owner. */
	if (g_provingGroundsModeActive || objectType >= OBJ_Count || mobj == NULL || mobj->pCraft == NULL ||
		obj->genusId == GENUS_NpcProjectile) {
		return collide_CheckSweptModelCollision(objIdx, objIdx);
	}
	if (((g_cockpitViewActive && g_cockpitModel != 0) || (g_drawingOwnCraft && g_exteriorModel != 0)) &&
		g_objectTable[g_players[g_localPlayer].objectIndex].objectType == obj->objectType) {
		return collide_CheckSweptModelCollision(objIdx, objIdx);
	}
	if (!g_collisionStagedModelProbe && g_objectTypes[objectType].modelDefIndex != -1 &&
		((g_collideSweepAllowUnownedTargets & 1) != 0 || obj->playerOwnerIdx != -1) &&
		g_modelDefs[(uint16_t)g_objectTypes[objectType].modelDefIndex].auxHardpointCount != 0) {
		/* The sweep also runs from the auxiliary hardpoints. */
		return collide_CheckSweptModelCollision(objIdx, objIdx);
	}
	modelHandle = g_loadedModels[objectType];
	if (modelHandle == 0) {
		return collide_CheckSweptModelCollision(objIdx, objIdx);
	}

	selector = 1;
	if ((g_objectTypes[objectType].flags & OBJECT_TYPE_FLAG_COLLISION_FACEGROUPS) != 0 &&
		obj->playerOwnerIdx == -1 && obj->genusId != GENUS_PlayerProjectile) {
		selector = 2;
	}

	/* The sweep in the model's frame, as collide_TransformSweepToModelLocal
	   places it. Its start must be at the hardpoint, give or take the
	   rounding of the rotations. */
	if (mobj->orientMatrixDirty) {
		FVIEW_calcrotatemove(obj->pitch, obj->yaw, obj);
		FVIEW_calcrotateorient(obj->roll, obj->angleD, obj);
	}
	TurretLof_ToModelFrame(obj, g_collisionSegmentStartWorldX, g_collisionSegmentStartWorldY,
						   g_collisionSegmentStartWorldZ, start);
	if (abs(start[0] - hardpoint[0]) > 16 || abs(start[1] - hardpoint[1]) > 16 ||
		abs(start[2] - hardpoint[2]) > 16) {
		return collide_CheckSweptModelCollision(objIdx, objIdx);
	}
	TurretLof_ToModelFrame(obj, g_collisionProbeWorldX, g_collisionProbeWorldY, g_collisionProbeWorldZ,
						   target);

	g_curCraft = mobj->pCraft;
	model = (OptimizedPolyObject*)Memory_LockHandle(modelHandle);
	OptModel_AdjustOptimizedPolyObjectPointers(model);
	entry = XwaSweepCull_Entry(objectType, model);
	result =
		entry != NULL
			? TurretLof_Answer(model, objectType, selector, mobj->pCraft, entry, hardpoint, target,
							   objectType == OBJ_SuperStarDestroyer ? g_collideSweepSkipSsdMeshOrdinal : -1)
			: -1;
	Memory_UnlockHandle(modelHandle);
	if (result < 0) {
		return collide_CheckSweptModelCollision(objIdx, objIdx);
	}
	return result;
}

void XwaTurretLof_NoteModelFreed(void) { ++s_modelFreeCount; }
