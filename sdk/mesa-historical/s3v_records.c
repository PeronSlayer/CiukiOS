/* SPDX-License-Identifier: MIT */
#include "s3v_records.h"
#include <string.h>

/* Assign every original common field, leaving all structure padding zero.
 * dirty/vertex_prim are explicit UNTRUSTED CLIENT inputs (Round 9), not
 * kernel-authoritative state. Conversion grants no execution permission;
 * the verifier must validate the copied command stream and resource state. */
#define COPY_COMMON(dst, src) do { \
    (dst).nbox = (src)->nbox; \
    for (unsigned i = 0; i < S3V_NR_SAREA_CLIPRECTS; ++i) { \
        (dst).boxes[i].x1 = (src)->boxes[i].x1; \
        (dst).boxes[i].y1 = (src)->boxes[i].y1; \
        (dst).boxes[i].x2 = (src)->boxes[i].x2; \
        (dst).boxes[i].y2 = (src)->boxes[i].y2; \
    } \
    for (unsigned i = 0; i <= S3V_NR_TEX_REGIONS; ++i) { \
        (dst).texList[i].next = (src)->texList[i].next; \
        (dst).texList[i].prev = (src)->texList[i].prev; \
        (dst).texList[i].in_use = (src)->texList[i].in_use; \
        (dst).texList[i].age = (src)->texList[i].age; \
    } \
    (dst).texAge = (src)->texAge; \
    (dst).last_enqueue = (src)->last_enqueue; \
    (dst).last_dispatch = (src)->last_dispatch; \
    (dst).last_quiescent = (src)->last_quiescent; \
    (dst).ctxOwner = (src)->ctxOwner; \
} while (0)

void gpuhist_s3v_client_to_module(const S3VSAREARec *client, drm_s3v_sarea_t *module,
                                  unsigned dirty, int vertex_prim)
{
    drm_s3v_sarea_t copy;
    memset(&copy, 0, sizeof(copy));
    COPY_COMMON(copy, client);
    copy.dirty = dirty;
    copy.vertex_prim = vertex_prim;
    memcpy(module, &copy, sizeof(copy));
}

void gpuhist_s3v_module_to_client(const drm_s3v_sarea_t *module, S3VSAREARec *client)
{
    S3VSAREARec copy;
    memset(&copy, 0, sizeof(copy));
    COPY_COMMON(copy, module);
    memcpy(client, &copy, sizeof(copy));
}
