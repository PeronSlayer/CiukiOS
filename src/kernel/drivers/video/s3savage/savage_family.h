/* SPDX-License-Identifier: MIT
 * fx-savagefam: what the upstream stack decides per Savage chip class
 * (docs/design/savage-family-3d.md sections 1-2). Every rule cites the pinned
 * original it is transcribed from; nothing here is a register recipe of
 * CiukiOS's own. Classes: S3D = Savage3D and Savage/MX/IX, S4 = Savage4,
 * ProSavage, Twister, ProSavage DDR, SS = SuperSavage. */
#ifndef CIUKI_SAVAGE_FAMILY_H
#define CIUKI_SAVAGE_FAMILY_H
#include <stdint.h>
#include <stdbool.h>
#include "savage2d.h"

/* Linux v6.1.100 savage_drv.h enum savage_family, the values the X.Org DDX
 * hands Mesa as SAVAGEDRIRec.chipset (savage_dri.c 1098). */
enum { SAVAGE_FAMILY_S3_SAVAGE3D=1, SAVAGE_FAMILY_S3_SAVAGE_MX, SAVAGE_FAMILY_S3_SAVAGE4,
       SAVAGE_FAMILY_S3_PROSAVAGE, SAVAGE_FAMILY_S3_TWISTER, SAVAGE_FAMILY_S3_PROSAVAGEDDR,
       SAVAGE_FAMILY_S3_SUPERSAVAGE, SAVAGE_FAMILY_S3_SAVAGE2000 };

/* The class of a PCI device ID (the 23 IDs of savage_ids.h, the same table
 * owner.c savage2d_chip reads), header-only for the 3D owner's fixtures. */
static inline enum savage_chip savage_family_pci_chip(uint16_t device)
{
    switch (device) {
#define SAVAGE_DEVICE(id, chip) case id: return chip;
#include "savage_ids.h"
#undef SAVAGE_DEVICE
    default: return SAVAGE_UNKNOWN;
    }
}
static inline uint32_t savage_family_chipset(enum savage_chip chip)
{
    switch (chip) {
    case SAVAGE_3D: return SAVAGE_FAMILY_S3_SAVAGE3D;
    case SAVAGE_MX: return SAVAGE_FAMILY_S3_SAVAGE_MX;
    case SAVAGE_4: return SAVAGE_FAMILY_S3_SAVAGE4;
    case SAVAGE_PRO: return SAVAGE_FAMILY_S3_PROSAVAGE;
    case SAVAGE_TWISTER: return SAVAGE_FAMILY_S3_TWISTER;
    case SAVAGE_DDR: return SAVAGE_FAMILY_S3_PROSAVAGEDDR;
    case SAVAGE_SUPER: return SAVAGE_FAMILY_S3_SUPERSAVAGE;
    case SAVAGE_2000: return SAVAGE_FAMILY_S3_SAVAGE2000;
    default: return 0;
    }
}
/* xf86-video-savage 2.3.9 savage_driver.c 3286-3292 (SavageScreenInit): DRI
 * on Twister, ProSavage, Savage4, Savage/MX, Savage3D, SuperSavage and
 * ProSavage DDR; Savage2000 is not in the list. */
static inline bool savage_family_dri(enum savage_chip chip)
{ return chip>=SAVAGE_3D && chip<=SAVAGE_SUPER; }
/* Linux savage_drv.h S3_SAVAGE3D_SERIES: the S3D register set and vertex. */
static inline bool savage_family_s3d(enum savage_chip chip)
{ return chip==SAVAGE_3D || chip==SAVAGE_MX; }
static inline const char *savage_family_class(enum savage_chip chip)
{ return savage_family_s3d(chip) ? "s3d" : chip==SAVAGE_SUPER ? "ss" : savage_family_dri(chip) ? "s4" : "none"; }
/* Linux savage_bci.c 826-833 (savage_do_init_bci): bitmap-descriptor tile
 * format of the 3D buffers, TILE_16BPP (2) / TILE_32BPP (3) for chipset <=
 * S3_SAVAGE4, TILE_DEST (1) after. */
static inline uint32_t savage_family_bd_tile(enum savage_chip chip,unsigned bpp)
{ return savage_family_chipset(chip)<=SAVAGE_FAMILY_S3_SAVAGE4 ? (bpp==16 ? 2u : 3u) : 1u; }
/* xf86-video-savage 2.3.9 savage_dri.c 1024-1066
 * (SAVAGEDRISetupTiledSurfaceRegs): the tiled CPU aperture surface register
 * MM48C40 for a plane of `width` pixels, `pitch` bytes (the DDX's lDelta),
 * `cpp` bytes per pixel at `offset`. 3D/MX/IX: stride field (lDelta/4 >> 5)
 * << 24, unshifted offset; others: width in tiles << 20, offset >> 5
 * (SuperSavage >> 6). Bits 31:30: 2 at 2 bytes, 3 at 4 bytes per pixel. */
static inline uint32_t savage_family_tiled_surface(enum savage_chip chip,unsigned cpp,unsigned width,
    unsigned pitch,uint32_t offset)
{
    uint32_t value=(cpp==2 ? 2u : 3u)<<30;
    if (savage_family_s3d(chip)) return value|(((uint32_t)(pitch/4u)>>5)<<24)|offset;
    value|=(cpp==2 ? ((width+0x3fu)&0xffc0u)>>6 : ((width+0x1fu)&0xffe0u)>>5)<<20;
    return value|(offset>>(chip==SAVAGE_SUPER ? 6 : 5));
}
/* xf86-video-savage 2.3.9 savage_accel.c 248-262: the tiled aperture pitch
 * (GetTileAperturePitch; 0x2000 on the Savage3D series). */
static inline uint32_t savage_family_aperture_pitch(enum savage_chip chip,unsigned cpp)
{ return savage_family_s3d(chip) || cpp!=2 ? 0x2000u : 0x1000u; }
/* xf86-video-savage 2.3.9 savage_driver.c 2957-2975 and Linux savage_bci.c
 * 593-635 (savage_driver_firstopen): the tiled aperture is PCI BAR2 on
 * SuperSavage and Savage2000, else the framebuffer BAR + 0x02000000
 * (SAVAGE_APERTURE_OFFSET): BAR0 on the Savage3D series (whose BAR0 also
 * holds the MMIO at + 0x01000000), BAR1 on the Savage4 family. 0 = none. */
static inline uint32_t savage_family_aperture(enum savage_chip chip,const uint32_t bar[3])
{
    if (chip==SAVAGE_SUPER || chip==SAVAGE_2000) return bar[2]&~15u;
    uint32_t fb=(savage_family_s3d(chip) ? bar[0] : bar[1])&~15u;
    return fb && fb<=UINT32_MAX-0x02000000u ? fb+0x02000000u : 0;
}
/* The framebuffer BAR (owner.c savage2d_framebuffer_bar): BAR0 on the
 * Savage3D series, BAR1 after (Linux savage_driver_firstopen). */
static inline unsigned savage_family_fb_bar(enum savage_chip chip)
{ return savage_family_s3d(chip) ? 0u : 1u; }
/* The event tag register. Linux savage_bci.c 152-169
 * (savage_bci_wait_event_reg) reads SAVAGE_STATUS_WORD1 0x48C04 on every
 * chip. RE046-B p. 231 documents MM48C64 as the same information on the
 * Savage4 family, where the T23 evidence was taken (BOOT.LOG 290-291), so
 * S4/SS keep MM48C64; RE046 does not cover the Savage3D series, which uses
 * Linux's register. */
static inline uint32_t savage_family_event_reg(enum savage_chip chip)
{ return savage_family_s3d(chip) ? 0x48c04u : 0x48c64u; }
/* xf86-video-savage 2.3.9 savage_driver.c 1577-1603: DmaMode "Any" default.
 * Command DMA on the Savage4 family ("Savage3D/MX/IX does not support
 * command DMA", "DMA is not supported on SuperSavages"); vertex DMA on the
 * Savage3D series. CiukiOS runs DmaMode "None" (faked DMA) on every class
 * (docs/design/savage-family-3d.md section 5). */
static inline bool savage_family_command_dma(enum savage_chip chip)
{ return chip==SAVAGE_4 || chip==SAVAGE_PRO || chip==SAVAGE_TWISTER || chip==SAVAGE_DDR; }
static inline bool savage_family_vertex_dma(enum savage_chip chip)
{ return savage_family_s3d(chip); }
/* MM48C24 (BCI power): no upstream driver writes it; CiukiOS writes S3's
 * vendor value on the SuperSavage only (fx-savage3d, T23 evidence). */
static inline bool savage_family_power_write(enum savage_chip chip)
{ return chip==SAVAGE_SUPER; }
#endif
