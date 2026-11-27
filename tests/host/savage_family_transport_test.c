/* SPDX-License-Identifier: MIT
 * fx-savagefam: the per-class rules of savage_family.h against independent
 * goldens worked out from the upstream formulas (docs/design/savage-family-3d.md
 * section 1), and the production 2D/PIO owner's Mesa transport on a Savage3D
 * (status MM48C00, event MM48C04, 8-dword vertex framing), a Savage4 and a
 * Savage2000 (no DRI) over the owner fixture's bus model. */
#include "savage2d_fixture.inc"
#include "../../src/kernel/drivers/video/s3savage/savage_family.h"

static void family_rules(void)
{
    static const struct { uint16_t id; enum savage_chip chip; uint32_t chipset; bool dri,s3d; uint32_t tile32,tile16; } ids[]={
        {0x8a20,SAVAGE_3D,1,1,1,3,2},{0x8a21,SAVAGE_3D,1,1,1,3,2},
        {0x8c10,SAVAGE_MX,2,1,1,3,2},{0x8c11,SAVAGE_MX,2,1,1,3,2},{0x8c12,SAVAGE_MX,2,1,1,3,2},{0x8c13,SAVAGE_MX,2,1,1,3,2},
        {0x8a22,SAVAGE_4,3,1,0,3,2},{0x8a25,SAVAGE_PRO,4,1,0,1,1},{0x8a26,SAVAGE_PRO,4,1,0,1,1},
        {0x8d01,SAVAGE_TWISTER,5,1,0,1,1},{0x8d02,SAVAGE_TWISTER,5,1,0,1,1},
        {0x8d03,SAVAGE_DDR,6,1,0,1,1},{0x8d04,SAVAGE_DDR,6,1,0,1,1},
        {0x8c22,SAVAGE_SUPER,7,1,0,1,1},{0x8c24,SAVAGE_SUPER,7,1,0,1,1},{0x8c26,SAVAGE_SUPER,7,1,0,1,1},
        {0x8c2a,SAVAGE_SUPER,7,1,0,1,1},{0x8c2b,SAVAGE_SUPER,7,1,0,1,1},{0x8c2c,SAVAGE_SUPER,7,1,0,1,1},
        {0x8c2d,SAVAGE_SUPER,7,1,0,1,1},{0x8c2e,SAVAGE_SUPER,7,1,0,1,1},{0x8c2f,SAVAGE_SUPER,7,1,0,1,1},
        {0x9102,SAVAGE_2000,8,0,0,1,1}};
    for (unsigned i=0;i<ARRAY_SIZE(ids);i++) {
        enum savage_chip chip=savage2d_chip(ids[i].id);
        CHECK(chip==ids[i].chip && savage_family_chipset(chip)==ids[i].chipset);
        CHECK(savage_family_dri(chip)==ids[i].dri && savage_family_s3d(chip)==ids[i].s3d);
        if (ids[i].dri) CHECK(savage_family_bd_tile(chip,32)==ids[i].tile32 && savage_family_bd_tile(chip,16)==ids[i].tile16);
        CHECK(savage_family_event_reg(chip)==(ids[i].s3d ? 0x48c04u : 0x48c64u));
        CHECK(savage_family_power_write(chip)==(chip==SAVAGE_SUPER));
        CHECK(savage_family_command_dma(chip)==(ids[i].chipset>=3 && ids[i].chipset<=6));
    }
    CHECK(!savage_family_dri(SAVAGE_UNKNOWN) && !savage_family_chipset(SAVAGE_UNKNOWN));
    /* SAVAGEDRISetupTiledSurfaceRegs, worked by hand for a 640-pixel plane:
     * 3D/MX: bpp<<30 | (lDelta/4 >> 5)<<24 | offset (2560/4>>5 = 20, 1280/4>>5 = 10);
     * others: bpp<<30 | tiles<<20 | offset>>5 (SuperSavage >>6). */
    CHECK(savage_family_tiled_surface(SAVAGE_3D,4,640,2560,0x100000)==0xd4100000u);
    CHECK(savage_family_tiled_surface(SAVAGE_MX,2,640,1280,0x200000)==0x8a200000u);
    CHECK(savage_family_tiled_surface(SAVAGE_4,4,640,2560,0x100000)==0xc1408000u);
    CHECK(savage_family_tiled_surface(SAVAGE_TWISTER,2,640,1280,0x200000)==0x80a10000u);
    CHECK(savage_family_tiled_surface(SAVAGE_SUPER,4,640,2560,0x100000)==0xc1404000u);
    /* the value savage3d.c wrote before for the SuperSavage */
    CHECK(savage_family_tiled_surface(SAVAGE_SUPER,2,512,1024,0x300000)==(0x80000000u|(8u<<20)|(0x300000u>>6)));
    /* GetTileAperturePitch / the Savage3D series' 0x2000 */
    CHECK(savage_family_aperture_pitch(SAVAGE_3D,2)==0x2000 && savage_family_aperture_pitch(SAVAGE_MX,4)==0x2000);
    CHECK(savage_family_aperture_pitch(SAVAGE_4,2)==0x1000 && savage_family_aperture_pitch(SAVAGE_SUPER,4)==0x2000);
    /* the tiled aperture: framebuffer BAR + 32 MiB, BAR2 on SuperSavage/Savage2000 */
    const uint32_t bars[3]={0xd8000000u,0xe0000008u,0xe4000008u};
    CHECK(savage_family_aperture(SAVAGE_3D,bars)==0xda000000u && savage_family_aperture(SAVAGE_MX,bars)==0xda000000u);
    CHECK(savage_family_aperture(SAVAGE_4,bars)==0xe2000000u && savage_family_aperture(SAVAGE_DDR,bars)==0xe2000000u);
    CHECK(savage_family_aperture(SAVAGE_SUPER,bars)==0xe4000000u && savage_family_aperture(SAVAGE_2000,bars)==0xe4000000u);
    const uint32_t high[3]={0xff000000u,0xff000000u,0};
    CHECK(!savage_family_aperture(SAVAGE_3D,high) && !savage_family_aperture(SAVAGE_SUPER,high));
    puts("Savage family rules: 23 IDs -> Linux chipset, DRI list, register set, BD tile, event register, MM48C24, DMA mode; tiled surface, aperture pitch and BAR per class PASS");
}

/* Bus: the fixture model with the Savage3D series' status/event registers
 * mapped onto the model's (STATUS_WORD0 MM48C00 with the S3D idle
 * signature, STATUS_WORD1 MM48C04 = the tag). A Savage3D owner must never
 * read the Savage4 family's MM48C60/MM48C64. */
static bool s3d_bus;
static unsigned s3d_status_reads,s3d_event_reads,s4_event_reads,emitted,forbidden;
static uint32_t family_read(void *ctx,uint32_t offset)
{
    if (s3d_bus) {
        if (offset==SAVAGE_STATUS || offset==SAVAGE_EVENT_STATUS) { forbidden++; return UINT32_MAX; }
        if (offset==SAVAGE_EARLY_STATUS) {
            s3d_status_reads++;
            uint32_t v=model_read(ctx,SAVAGE_STATUS);
            return v==UINT32_MAX ? v : (v&0xffffu)|0x00080000u;
        }
        if (offset==0x48c04u) { s3d_event_reads++; return model_read(ctx,SAVAGE_EVENT_STATUS); }
    } else if (offset==SAVAGE_EVENT_STATUS) s4_event_reads++;
    return model_read(ctx,offset);
}
static void family_write(void *ctx,uint32_t offset,uint32_t value)
{
    struct model *p=ctx;
    if (offset<SAVAGE_BCI || offset>=SAVAGE_BCI+128) { model_write(ctx,offset,value); return; }
    emitted++;
    if ((value&0xffff0000u)==0x98000000u) p->reg[SAVAGE_EVENT_STATUS/4]=value&65535u;
}
static struct savage2d *family_engine(enum savage_chip chip)
{
    prepare(32);
    struct savage_io io=model_io(); io.read32=family_read; io.write32=family_write;
    s3d_bus=savage_family_s3d(chip);
    struct savage2d *s=&test_engine;
    memset(s,0,sizeof(*s));
    CHECK(!savage2d_start_chip(s,&io,&device,chip,m.cursor_page,0x100000,0));
    CHECK(s->status_reg==(s3d_bus ? SAVAGE_EARLY_STATUS : SAVAGE_STATUS));
    s->render3d_qualified=true;
    return s;
}
static void family_transport(void)
{
    /* Savage3D: SET_REGISTER 0x33-0x34 (Z, destination), the S3D scissor
     * pair, one DRAW_PRIM of three 8-dword vertices (Linux
     * savage_dispatch_vb_prim vtx_size 8 on S3_SAVAGE3D_SERIES). */
    struct savage2d *s=family_engine(SAVAGE_3D);
    uint32_t words[64]={0x96020033u,0x80000000u,0x80000000u,0x96020035u,0,(479u<<16)|639u,0x80030000u};
    unsigned n=7+3*8; unsigned done=0;
    for (unsigned v=0;v<3;v++) words[7+v*8+3]=0x3f800000u;
    CHECK(!savage2d_drm_validate_chip(s,words,n) && savage2d_drm_validate(words,n)==-EINVAL); /* S4 framing: 31 words */
    unsigned reads=s3d_event_reads;
    CHECK(!savage2d_drm_queue(s,words,n,&done,true) && done==n && s->drm_count==1);
    CHECK(!savage2d_drm_finish(s) && s->cpu_safe && !s->event_pending && s->drm_done==1);
    CHECK(s3d_event_reads>reads && s3d_status_reads && !forbidden);
    /* U1/V1 skip bits do not exist on the Savage3D (SAVAGE_SKIP_ALL_S3D). */
    words[6]=0x80030040u; unsigned before=emitted;
    CHECK(savage2d_drm_queue(s,words,n,&done,true)==-EINVAL && !done && emitted==before);
    /* The shared-state give-back of the Mesa claim (mesa_restore_state). */
    const uint32_t bitmap[4]={0,0x10000000u,0,0x10000000u};
    CHECK(!savage2d_drm_restore(s,UINT32_MAX,bitmap) && !forbidden);
    /* The native encoder stays the SuperSavage's. */
    const uint32_t native[]={0x96010035u,0};
    CHECK(savage2d_render3d_packet(s,native,2)==-EOPNOTSUPP);
    finish();
    /* Savage4: the S4 framing (10-dword vertices) and MM48C64. */
    s=family_engine(SAVAGE_4);
    uint32_t s4[64]={0x96020033u,0x80000000u,0x80000000u,0x80030000u};
    n=4+3*10;
    reads=s4_event_reads;
    CHECK(!savage2d_drm_queue(s,s4,n,&done,true) && done==n);
    CHECK(!savage2d_drm_finish(s) && s->cpu_safe && s4_event_reads>reads);
    CHECK(savage2d_drm_validate_chip(s,s4,n)==0);
    finish();
    /* Savage2000: outside the X.Org DRI list, no Mesa transport. (Its own
     * DDX bring-up is not modelled by this bus: the gate reads the chip.) */
    s=family_engine(SAVAGE_4); s->chip=SAVAGE_2000;
    before=emitted;
    CHECK(savage2d_drm_queue(s,s4,n,&done,true)==-EOPNOTSUPP && !done && emitted==before);
    CHECK(savage2d_drm_restore(s,UINT32_MAX,bitmap)==-EIO);
    finish();
    s3d_bus=false;
    puts("Savage family transport: Savage3D status MM48C00/event MM48C04, 8-dword framing and S3D skip refusal, give-back, native encoder refused; Savage4 S4 framing on MM48C64; Savage2000 refused PASS");
}
int main(void)
{
    family_rules();
    family_transport();
    return failures ? 1 : 0;
}
