/* SPDX-License-Identifier: GPL-2.0-only
 * CiukiOS (fx-tridentxp round 3): the private DRM numbers of the Trident 3D session, client side. The kernel keeps
 * the same numbers in src/kernel/drivers/video/trident/trident_3d_drm.h (one frontend for every Trident 3D chip:
 * Blade-engine register pairs, XP-engine command-DMA words); tests/host/test_trident_module.py compares them. No
 * abi.h include: the headers of the archive and the module see different vocabularies. */
#ifndef GPUHIST_TRIDENT_WIRE_H
#define GPUHIST_TRIDENT_WIRE_H
/* 21: 16 Riva 128, 17 SiS 315, 19 i740 and 20 ViRGE are taken (lead note 2026-11-28 20:42); also the opengl32
 * module family (sdk/win32/opengl32/module.h GL_MODULE_FAMILY_TRIDENT). */
#define GPUHIST_TRIDENT_DRIVER_ID 21u
/* CONTROL commands (ciuki_w32_render3d_args.resource) */
#define GPUHIST_TRIDENT_CMD_SUBMIT 1u
#define GPUHIST_TRIDENT_CMD_IDLE 2u
#define GPUHIST_TRIDENT_CMD_SWAP 3u
/* ciuki_w32_render3d_args.resource of an OPEN through a window drawable */
#define GPUHIST_TRIDENT_OPEN_WINDOWED 1u
/* UPLOAD/READ regions (ciuki_w32_render3d_args.format) */
#define GPUHIST_TRIDENT_REGION_TEXTURE 1u
#define GPUHIST_TRIDENT_REGION_FRONT 2u
#define GPUHIST_TRIDENT_REGION_BACK 3u
#define GPUHIST_TRIDENT_REGION_DEPTH 4u
#define GPUHIST_TRIDENT_REGION_STAGING 0x100u
/* Two staging buffers granted at OPEN (indices in the reply's aperture_pitch: index0 | index1 << 8). */
#define GPUHIST_TRIDENT_BUFFERS 2u
#define GPUHIST_TRIDENT_BUFFER_BYTES 65536u
#define GPUHIST_TRIDENT_TRANSFER_BYTES 65536u
/* fx-tridentxp round 9: aperture_pitch bit 16 of the QUERY/OPEN reply: the desktop is X1R5G5B5. The 3D planes stay
 * R5G6B5; the screen plane (front) holds 5:5:5 pixels, which the kernel converts on every swap and window present.
 * The client then draws and clears the front plane only on its CPU path, packing 5:5:5 (trident_span.c). */
#define GPUHIST_TRIDENT_INFO_FRONT_X1R5G5B5 0x10000u
/* The engines' surface range (the kernel plans every plane below it). */
#define GPUHIST_TRIDENT_RANGE 0x800000u
/* CONTROL SUBMIT record: the staging buffer the stream was uploaded to and its length (Blade: whole 12-byte
 * register pairs; XP: whole dwords, at most GPUHIST_TRIDENT_BUFFER_BYTES - 16 for the kernel's padding). */
struct gpuhist_trident_wire_submit {
    unsigned index;
    unsigned bytes;
};
_Static_assert(sizeof(struct gpuhist_trident_wire_submit) == 8u, "trident wire record");
/* The engines (PCI device IDs of the OPEN reply's chipset). */
static inline int gpuhist_trident_wire_blade(unsigned chipset)
{
    return chipset == 0x9880 || chipset == 0x8400 || chipset == 0x8420 || chipset == 0x8500 ||
           chipset == 0x8520 || chipset == 0x8600 || chipset == 0x8620;
}
static inline int gpuhist_trident_wire_xp(unsigned chipset) { return chipset == 0x9910 || chipset == 0x8820; }
#endif
