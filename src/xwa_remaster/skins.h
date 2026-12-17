#ifndef XWA_REMASTER_SKINS_H
#define XWA_REMASTER_SKINS_H

/* Markings on the renderer side: the variant a model's mesh shows for each
 * markings value, from the snapshot's skin selections and uses
 * (xwa_runtime/models/skins.h). The mesh's variant index i is markings value
 * i (AeronSceneMeshInstance.variant = node_switch):
 *   - a used markings value shows the mission's selection for the model's
 *     GLB, else its markings list entry (Aeron_GltfMarkingsVariant); a
 *     selected name the GLB doesn't have falls back to the list, logged;
 *   - an unused one shows the own materials, and its variant's textures
 *     are not loaded;
 *   - a model no object is known to use uses markings 0, which objects
 *     start with.
 * Models without variants keep a single variant index.
 *
 * A model can also have several baked ship lights, each for other hidden
 * components or other variants (aeron/asset/flight_light_look.h). Its mesh
 * only loads those that fit what the objects hide and show. */

#include <stdint.h>

#include "aeron/asset/flight_model.h"
#include "aeron/scene/mesh.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

#define XWA_REMASTER_MAX_MARKINGS 256
/* A mesh loads at most this many ship lights besides its default one. */
#define XWA_REMASTER_MAX_LIGHT_LOOKS 64

typedef struct XwaRemasterSkinModel XwaRemasterSkinModel;

/* Copies what the functions below need from model `key`'s GLB, because the
   parsed model is freed once its mesh exists. Returns NULL when there is
   nothing to choose, as the model has no variants and at most one ship light,
   or when out of memory. */
XwaRemasterSkinModel* XwaRemasterSkins_Capture(const AeronFlightModel* model, const char* key);
void XwaRemasterSkins_Free(XwaRemasterSkinModel* skin);

/* Finds the variant that each markings value shows, from the selections and
   uses of `snapshot`. The list stops at the highest markings value used, or
   at 0 when none is. Returns the number of values, or 0 for a model without
   variants. */
uint32_t XwaRemasterSkins_MarkingsVariants(const XwaRemasterSkinModel* skin, const XwaSnapshot* snapshot,
										   uint32_t variants[XWA_REMASTER_MAX_MARKINGS]);
/* Finds the ship lights that the objects of `snapshot` need
   (Aeron_FlightNearestLook). `variants` has the variant that each markings
   value shows (XwaRemasterSkins_MarkingsVariants). `looks` gets their
   numbers in the model's light_looks, in increasing order. Returns how many
   there are. The default one, number 0, is always loaded, so it isn't
   listed. */
uint32_t XwaRemasterSkins_LightLooks(const XwaRemasterSkinModel* skin, const XwaSnapshot* snapshot,
									 const uint32_t* variants, uint32_t variant_count,
									 uint32_t looks[XWA_REMASTER_MAX_LIGHT_LOOKS]);
/* Returns a hash that changes when the markings variants or the ship lights
   of a mesh change. */
uint64_t XwaRemasterSkins_SelectionHash(const uint32_t* variants, uint32_t variant_count,
										const uint32_t* looks, uint32_t look_count);

/* Misses: an instance with markings that its mesh wasn't created for shows
   the variant of the highest markings value instead. The first miss of each
   mesh is logged, to find markings values that the uses missed. The check
   costs one comparison, and only a miss searches the table. */
void XwaRemasterSkins_NoteMesh(const AeronSceneMesh* mesh, const char* key, uint32_t markings_count);
void XwaRemasterSkins_ForgetMesh(const AeronSceneMesh* mesh);
void XwaRemasterSkins_CheckMarkings(const AeronSceneMesh* mesh, uint32_t markings);

#ifdef __cplusplus
}
#endif

#endif
