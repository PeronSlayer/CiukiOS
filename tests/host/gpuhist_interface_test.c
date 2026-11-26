/* SPDX-License-Identifier: MIT
 * Compare original records, without declaring the two revisions compatible.
 * The SAREA mismatch is a source-recovery finding and blocks runtime pairing.
 * Neither header is a CiukiOS public ABI. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "s3v_records.h"

#define FIELD(name) _Static_assert(offsetof(drmS3VInit, name) == \
                                  offsetof(drm_s3v_init_t, name), #name)
FIELD(func);
FIELD(pcimode);
FIELD(mmio_offset);
FIELD(buffers_offset);
FIELD(sarea_priv_offset);
FIELD(front_offset);
FIELD(front_width);
FIELD(front_height);
FIELD(front_pitch);
FIELD(back_offset);
FIELD(back_width);
FIELD(back_height);
FIELD(back_pitch);
FIELD(depth_offset);
FIELD(depth_width);
FIELD(depth_height);
FIELD(depth_pitch);
FIELD(texture_offset);
_Static_assert(sizeof(drmS3VInit) == sizeof(drm_s3v_init_t), "init size");
_Static_assert(sizeof(S3VTexRegionRec) == sizeof(drm_s3v_tex_region_t), "texture region size");

int main(void)
{
    assert(offsetof(S3VSAREARec, nbox) == 0);
    assert(offsetof(drm_s3v_sarea_t, nbox) == 4);
    assert(offsetof(S3VSAREARec, texList) + 4 == offsetof(drm_s3v_sarea_t, texList));
    assert(sizeof(S3VSAREARec) + 8 == sizeof(drm_s3v_sarea_t));
    printf("ViRGE original INIT records: %zu bytes, every field matches\n", sizeof(drmS3VInit));
    printf("ViRGE original SAREA INCOMPATIBLE: client nbox=%zu texList=%zu size=%zu; module nbox=%zu texList=%zu size=%zu (runtime pairing OPEN)\n",
           offsetof(S3VSAREARec, nbox), offsetof(S3VSAREARec, texList), sizeof(S3VSAREARec),
           offsetof(drm_s3v_sarea_t, nbox), offsetof(drm_s3v_sarea_t, texList), sizeof(drm_s3v_sarea_t));
    S3VSAREARec client, roundtrip, clean;
    drm_s3v_sarea_t module, second;
    memset(&client, 0xa5, sizeof(client));
    memset(&clean, 0, sizeof(clean));
    client.nbox = clean.nbox = 8;
    for (unsigned i = 0; i < S3V_NR_SAREA_CLIPRECTS; ++i) {
        client.boxes[i].x1 = clean.boxes[i].x1 = i;
        client.boxes[i].y1 = clean.boxes[i].y1 = 2 * i;
        client.boxes[i].x2 = clean.boxes[i].x2 = 100 + i;
        client.boxes[i].y2 = clean.boxes[i].y2 = 200 + i;
    }
    for (unsigned i = 0; i <= S3V_NR_TEX_REGIONS; ++i) {
        client.texList[i].next = clean.texList[i].next = (i + 1) % 65;
        client.texList[i].prev = clean.texList[i].prev = (i + 64) % 65;
        client.texList[i].in_use = clean.texList[i].in_use = i & 1;
        client.texList[i].age = clean.texList[i].age = -(int)i;
    }
    client.texAge = clean.texAge = -123;
    client.last_enqueue = clean.last_enqueue = 0x12345678;
    client.last_dispatch = clean.last_dispatch = -32768;
    client.last_quiescent = clean.last_quiescent = 0x456789ab;
    client.ctxOwner = clean.ctxOwner = -1;
    memset(&module, 0x5a, sizeof(module));
    gpuhist_s3v_client_to_module(&client, &module, 0xf1234567u, -7);
    assert(module.dirty == 0xf1234567u && module.vertex_prim == -7);
    assert(module.nbox == 8 && module.texList[64].age == -64);
    memset(&roundtrip, 0x5a, sizeof(roundtrip));
    gpuhist_s3v_module_to_client(&module, &roundtrip);
    assert(!memcmp(&roundtrip, &clean, sizeof(clean)));
    gpuhist_s3v_client_to_module(&roundtrip, &second, module.dirty, module.vertex_prim);
    assert(!memcmp(&module, &second, sizeof(module)));
    puts("Original SAREA revision conversion: every field, sentinel, signed values and zero padding roundtrip PASS; owner policy/admission OPEN");
    return 0;
}
