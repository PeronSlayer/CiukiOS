/* Reuse the independent HiQV ports/register/VRAM executor and the real
 * adapter. The test linker localizes its kernel stand-ins before linking
 * it to the common presenter, which has its own privileged boundary.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main hiqv_family_fixture_main
#include "chipshiqv_test.c"
#undef main

const struct accel_ops *hlaccel_hiqv_adapter(uint8_t **pixels)
{
    memcpy(&module_copy,&ckm_module,sizeof(module_copy));
    module_copy.providers=ckm_module.providers;
    kfam_load(&module_copy,metas,ARRAY_SIZE(metas),NULL,0);
    setup(16);
    CHECK(!(xr_regs[0x09]&1u));
    const struct accel_ops *a=activate();
    *pixels=video;
    return a;
}
void hlaccel_hiqv_pixels(uint16_t expected)
{
    CHECK(!(xr_regs[0x09]&1u) && !cr_regs[0x0c] && !cr_regs[0x0d]);
    for (unsigned y=0;y<fb.height;y++) for (unsigned x=0;x<fb.width;x++) {
        uint16_t got;memcpy(&got,video+y*fb.pitch+x*2,2);CHECK(got==expected);
    }
    CHECK(gos>=2); /* allocation clear, fill and display blit use the engine */
}
