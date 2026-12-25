#include "xwa/assets/model_mesh.h"

/* Functions that are empty in the exe. The linker merged them with other empty
   functions, so several of them have the same address. They are in their own
   file so that the compiler can't remove the calls to them. */

/* Called with the same arguments when the code is done with the descriptor from
   ModelMesh_GetObjectTypeMeshDescriptor. The name is a guess from these calls. */
// FUNCTION: XWA 0x50A490 FOLDED
void ModelMesh_ReleaseObjectTypeMeshDescriptor(int objectType, int meshIndex) {
	(void)objectType;
	(void)meshIndex;
}
