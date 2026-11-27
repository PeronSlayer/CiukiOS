/* SPDX-License-Identifier: MIT
 * Independent original client, original DDX and private-kernel layout
 * oracle. Compile each vocabulary separately, including i386 assembly
 * without executing an H1 process. Padding itself is never transported. */
#include <stddef.h>
#include <stdio.h>
#ifdef GPUHIST_KERNEL_SAREA
#include "../../src/kernel/drivers/video/historical/s3v_dma.h"
#define RECORD struct gpuhist_s3v_client_sarea
#define REGION struct gpuhist_s3v_client_tex_region
#else
#include <sys/types.h>
#include "xf86drm.h"
typedef struct { unsigned short x1, y1, x2, y2; } XF86DRIClipRectRec;
typedef int Bool;
#include "s3v_dri.h"
#define RECORD S3VSAREARec
#define REGION S3VTexRegionRec
#endif
#define FIELDS(X) \
    X(nbox) X(boxes) X(texList) X(texAge) X(last_enqueue) \
    X(last_dispatch) X(last_quiescent) X(ctxOwner)
#define REGION_FIELDS(X) X(next) X(prev) X(in_use) X(age)
#define OFFSET(field) const unsigned layout_##field = offsetof(RECORD, field);
FIELDS(OFFSET)
#define REGION_OFFSET(field) const unsigned layout_region_##field = offsetof(REGION, field);
REGION_FIELDS(REGION_OFFSET)
const unsigned layout_size = sizeof(RECORD);
const unsigned layout_region_size = sizeof(REGION);
const unsigned layout_boxes_size = sizeof(((RECORD *)0)->boxes);
const unsigned layout_textures_size = sizeof(((RECORD *)0)->texList);
int main(void)
{
#define PRINT(field) printf(#field " %zu\n", offsetof(RECORD, field));
    FIELDS(PRINT)
#define REGION_PRINT(field) printf("region." #field " %zu\n", offsetof(REGION, field));
    REGION_FIELDS(REGION_PRINT)
    printf("size %zu\nregion.size %zu\nboxes.size %zu\ntextures.size %zu\n",
           sizeof(RECORD), sizeof(REGION), sizeof(((RECORD *)0)->boxes),
           sizeof(((RECORD *)0)->texList));
    return 0;
}
