/* SPDX-License-Identifier: MIT
 * The same oracle is compiled with original client and DDX headers. Compare
 * all fields, not only sizeof: drmHandle's spelling changed between them.
 * These historical records are private upstream interfaces, never SDK ABI. */
#include <stddef.h>
#include <stdio.h>
#include <sys/types.h>
#include "xf86drm.h"
/* Original XFree86 clip record: four unsigned 16-bit coordinates. The old
 * xf86drm.h is used for DDX, including its unsigned-long drmHandle; using
 * a modern drm_handle_t alias here would conceal the native LP64 mismatch. */
typedef struct { unsigned short x1, y1, x2, y2; } XF86DRIClipRectRec;
typedef int Bool;

#ifdef GPUHIST_TRIDENT
#include "trident_dri.h"
#define RECORD TRIDENTDRIRec
#define FIELDS(X) \
    X(regs) X(regsSize) X(regsMap) X(deviceID) X(width) X(height) X(mem) \
    X(frontOffset) X(frontPitch) X(backOffset) X(backPitch) \
    X(depthOffset) X(depthPitch) X(cpp) X(sarea_priv_offset)
#else
#include "s3v_dri.h"
#define RECORD S3VDRIRec
#define FIELDS(X) \
    X(deviceID) X(width) X(height) X(mem) X(cpp) X(bitsPerPixel) \
    X(fbOffset) X(fbStride) X(logTextureGranularity) X(textureOffset) \
    X(regs) X(regsSize) X(sarea_priv_offset) X(registerSize) X(registerHandle) \
    X(pciSize) X(pciMemHandle) X(frontSize) X(frontOffset) X(frontPitch) \
    X(bufferSize) X(backSize) X(backOffset) X(backPitch) X(depthSize) \
    X(depthOffset) X(depthPitch) X(texSize) X(texOffset) X(texPitch) \
    X(dmaBufSize) X(dmaBufHandle) X(dmaBufOffset) X(dmaBufPitch) X(dmaBuf) \
    X(bufNumBufs) X(buffers)
#endif

/* The assembly oracle works without executing an i386 process. */
#define OFFSET(name) const unsigned layout_##name = offsetof(RECORD, name);
FIELDS(OFFSET)
const unsigned layout_size = sizeof(RECORD);

int main(void)
{
#define PRINT(name) printf(#name " %zu\n", offsetof(RECORD, name));
    FIELDS(PRINT)
    printf("size %zu\n", sizeof(RECORD));
#ifndef GPUHIST_TRIDENT
    printf("sarea.nbox %zu\n", offsetof(S3VSAREARec, nbox));
    printf("sarea.boxes %zu\n", offsetof(S3VSAREARec, boxes));
    printf("sarea.texList %zu\n", offsetof(S3VSAREARec, texList));
    printf("sarea.texAge %zu\n", offsetof(S3VSAREARec, texAge));
    printf("sarea.last_enqueue %zu\n", offsetof(S3VSAREARec, last_enqueue));
    printf("sarea.last_dispatch %zu\n", offsetof(S3VSAREARec, last_dispatch));
    printf("sarea.last_quiescent %zu\n", offsetof(S3VSAREARec, last_quiescent));
    printf("sarea.ctxOwner %zu\n", offsetof(S3VSAREARec, ctxOwner));
    printf("sarea.size %zu\n", sizeof(S3VSAREARec));
#endif
    return 0;
}
