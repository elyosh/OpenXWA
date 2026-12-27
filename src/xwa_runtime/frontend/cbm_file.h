#ifndef XWA_RUNTIME_FRONTEND_CBM_FILE_H
#define XWA_RUNTIME_FRONTEND_CBM_FILE_H

/* Reads and writes the headers of .cbm files. The exe reads them straight into
 * ResourceDescriptor and ImageResource. The port can't, because the pointer in
 * each header takes 4 bytes in the file and 8 bytes in the port. */

#include "xwa/assets/file_io.h"
#include "xwa/frontend/frontend_image.h"

#ifdef __cplusplus
extern "C" {
#endif

/* These return 0 when the file can't be read or written. The read functions
 * set the pointer to NULL. */
int XwaCbmFile_ReadDescriptor(XwaFile* stream, ResourceDescriptor* desc);
int XwaCbmFile_ReadImage(XwaFile* stream, ImageResource* image);
int XwaCbmFile_WriteDescriptor(XwaFile* stream, const ResourceDescriptor* desc);
int XwaCbmFile_WriteImage(XwaFile* stream, const ImageResource* image);

#ifdef __cplusplus
}
#endif

#endif
