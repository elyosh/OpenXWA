#ifndef XWA_RUNTIME_COLLISION_TURRET_LOF_H
#define XWA_RUNTIME_COLLISION_TURRET_LOF_H

/* The AI's check of a turret's line of fire against the craft's own hull,
 * answered from maps of the directions around each weapon hardpoint. The
 * maps can differ from the real sweep near small parts of the hull, so this
 * can change the simulation. A map depends only on the model, so the
 * simulation stays deterministic. turret_lof.c explains when the maps are
 * used. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* collide_CheckSweptModelCollision(objIdx, objIdx), with the sweep's start
   at the weapon hardpoint `hardpoint`, in the model's frame. Answers most
   checks from a map. Doesn't set the sweep's hit globals when it uses the
   map. Returns 0 for a clear line. */
int XwaTurretLof_Check(uint16_t objIdx, const int hardpoint[3]);

/* OptModel_FreeHandle calls it. The maps of a freed model are rebuilt,
   because another model can then have its address and handle. */
void XwaTurretLof_NoteModelFreed(void);

#ifdef __cplusplus
}
#endif

#endif
