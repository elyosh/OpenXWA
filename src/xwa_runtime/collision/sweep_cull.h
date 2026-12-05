#ifndef XWA_RUNTIME_COLLISION_SWEEP_CULL_H
#define XWA_RUNTIME_COLLISION_SWEEP_CULL_H

/* Caches and an early exit for collide_TestSweepAgainstModelMeshes, the loop
 * that tests a sweep against the meshes of a craft's model:
 * - the rotation data of the meshes that the loop tests, with the matrix of
 *   the last rotation seen (XwaSweepCull_RotScaleEntry);
 * - for each object type, the boxes of the meshes that the loop tests, and
 *   balls around the pivots of the meshes that turn (XwaSweepCull_Entry);
 * - a test of the sweep against all those boxes, which skips the loop when
 *   the sweep misses every box (XwaSweepCull_SweepMissesEveryMesh).
 *
 * They give the same results as the loop, so they don't change the
 * simulation. The turret line-of-fire maps (turret_lof.h) also use the mesh
 * boxes. */

#include "xwa/assets/model_mesh.h"
#include "xwa/assets/opt_model.h"
#include "xwa/flight/object/object.h"
#include "xwa/math/vec3f.h"
#include "xwa/render/renderer.h"
#include "xwa/util/memory.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The rotation data of a mesh, with the matrix of the last rotation seen. */
typedef struct XwaSweepCullRotScale {
	uint32_t generation; /* g_handleGeneration + 1, 0 for an empty entry */
	uint16_t objectType;
	uint16_t meshIndex;
	MemoryHandle modelHandle;
	uint8_t hasMatrix;
	uint8_t matrixRotation;
	OptRotationScale* rotScale;
	Matrix3x3 matrix;
} XwaSweepCullRotScale;

/* The pivot ball of a mesh with rotation data. The loop can only reach the
   mesh's box when
	 sweepScale * |middle - pivot| <= lengthScale * halfLength + reach. */
typedef struct XwaSweepCullPivot {
	double pivot[3];
	double sweepScaleSquared; /* 0 when the matrix can shrink lengths to 0 */
	double lengthScale;
	double reach;
} XwaSweepCullPivot;

/* A mesh with a descriptor, which the loop tests. */
typedef struct XwaSweepCullMesh {
	Vec3f boxMin;
	Vec3f boxMax;
	uint16_t meshIndex;
	int16_t pivot;         /* its pivot ball in `pivots`, or -1 for a mesh without rotation data */
	uint8_t ownSweepSkips; /* a gun, which a craft's sweep against its own model skips */
} XwaSweepCullMesh;

/* The mesh boxes and pivot balls of an object type. */
typedef struct XwaSweepCullEntry {
	uint32_t generation; /* g_handleGeneration + 1, 0 for an empty entry */
	const OptimizedPolyObject* model;
	MemoryHandle modelHandle;
	uint8_t modelLoaded;  /* g_objectTypes[].assetFlags & 1 */
	int descriptorCount;  /* g_objectTypeMeshCache[].meshCount */
	uint8_t usable;       /* the early exit can be used for this type */
	uint8_t lastNode;     /* SWEEP_CULL_LAST_* */
	uint8_t hasStaticBox; /* some meshes without rotation data have a descriptor */
	uint16_t meshCount;   /* the root nodes that aren't textures */
	Vec3f staticBoxMin;   /* the box around the meshes without rotation data */
	Vec3f staticBoxMax;
	uint16_t pivotCount;
	uint16_t pivotCapacity;
	XwaSweepCullPivot* pivots;
	uint16_t testedCount; /* the meshes with a descriptor, in the loop's order */
	uint16_t testedCapacity;
	XwaSweepCullMesh* tested;
	/* The tested meshes with rotation data that a craft's sweep against its
	   own model doesn't skip, as indices in `tested`. */
	uint16_t ownTurningCount;
	uint16_t ownTurningCapacity;
	uint16_t* ownTurning;
} XwaSweepCullEntry;

/* The ModelMesh_GetRotScaleData result of `objectType` and `meshIndex`, in
   `rotScale`. Returns NULL when the model isn't loaded, like that
   function. */
XwaSweepCullRotScale* XwaSweepCull_RotScaleEntry(int objectType, int meshIndex);

/* The rotation matrix of the entry's mesh at `meshRotation`, built as
   collide_TestSweepAgainstModelMeshes builds it. */
const Matrix3x3* XwaSweepCull_RotScaleMatrix(XwaSweepCullRotScale* entry, unsigned int meshRotation);

/* The mesh boxes of `objectType`, whose model is `model`, or NULL when the
   early exit can't be used for it. Call it only when
   ModelMesh_GetObjectTypeMeshDescriptor gives the type's own descriptors. */
const XwaSweepCullEntry* XwaSweepCull_Entry(unsigned int objectType, const OptimizedPolyObject* model);

/* Whether the current sweep misses every mesh box of the target, so the loop
   of collide_TestSweepAgainstModelMeshes would test no faces. When it does,
   leaves the globals as the loop would leave them, and returns 1. Returns 0
   when the loop must run. */
int XwaSweepCull_SweepMissesEveryMesh(unsigned int sourceObjIdx, unsigned int targetObjIdx,
									  const ObjectRecord* targetObj, const OptimizedPolyObject* model);

/* The loop's test of the sweep from `start` to `end` against a mesh box. It
   runs for each mesh of a sweep, so it is inline. */
static inline int XwaSweepCull_SweepTouchesBox(const Vec3f* start, const Vec3f* end, const Vec3f* boxMin,
											   const Vec3f* boxMax) {
	return (end->x >= boxMin->x || start->x >= boxMin->x) && (end->y >= boxMin->y || start->y >= boxMin->y) &&
		   (end->z >= boxMin->z || start->z >= boxMin->z) && (end->x <= boxMax->x || start->x <= boxMax->x) &&
		   (end->y <= boxMax->y || start->y <= boxMax->y) && (end->z <= boxMax->z || start->z <= boxMax->z);
}

#ifdef __cplusplus
}
#endif

#endif
