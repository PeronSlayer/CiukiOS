/* Task-local VGA permissions, Intel SDM I/O bitmap (0 permits, 1 denies).
 * The caller initializes the whole map and sentinel to FFh once.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_VGA_IO_H
#define CIUKI_VGA_IO_H
#include <stdint.h>
#include <stdbool.h>
#include <ciuki/vga_ports.h>
/* fx-t30-dosvga: the full-screen DOS VM owns the VGA the Windows 98 way.
 *
 * T23 img30 (18cc885e): Duke Nukem 3D in a VGA full screen through the
 * video BIOS still exited on every VGA port cycle: per 5 s window
 * `vm_perf_cost cause=vga_io exits=125096 us=971009`, of which 3C4h alone
 * 117176 exits / 909 ms (OUT DX,AX map-mask writes of its planar renderer)
 * and 3CEh 7128. Each exit already took the entry route (vm_perf_phase
 * 15296/307/44 sampled) at about 8 us: the Pentium III #GP round trip is
 * the floor, and only no exit removes it. Windows 3.x/9x's VDD does "not
 * trap the I/O ports when the VM that owns the display is running" and
 * turns trapping on again "when the VM that owns the display loses
 * control" (Microsoft Q75008); the VMM's Disable_Local_Trapping /
 * Enable_Local_Trapping clear and set a port's bit in that VM's I/O
 * permission map (Windows 95 DDK, Install_IO_Handler). The Intel SDM
 * checks every byte of an access against the TSS bitmap in V86 mode
 * whatever IOPL says (Vol. 1 19.5.2, Vol. 3A 20.2.7), so a word write to
 * an index port passes only when the index AND the data bit are clear.
 *
 * Two profiles, both table-driven below (dosvm_fullscreen.c chooses one
 * per lease and records it as fullscreen_ports policy=...):
 *
 * - direct: the hot VGA registers (3BAh, 3C0h-3C2h, 3C4h-3CAh, 3CCh,
 *   3CEh/3CFh, 3DAh) are the owner's while it holds the display; the
 *   planar aperture A0000h-BFFFFh is mapped to the adapter (map_aperture).
 *   Nothing is modeled: at the switch away the registers, the DAC and the
 *   written planes are read back from the adapter into the VM's model
 *   (vga_hardware_capture_pages, non-shadow). The CRTC pair 3B4h/3B5h,
 *   3D4h/3D5h stays trapped through the shadow in this profile too (img30
 *   per-port totals: 3C4h 214499, 3CEh 7128, 3DAh 103, 3C9h 48, the CRTC
 *   never ranked): S3's CR38h/CR39h unlocks and the whole CR extension
 *   space (CR31h, CR3Ah, CR40h, CR58h, CR66h-CR6Bh) stay out of reach.
 *   The sequencer space is direct because 3C4h is the hot port, so an S3
 *   guest could unlock SR08h and reach SR10h-SR15h (clocks) and SR54h-
 *   SR5Bh (panel): dosvm_fullscreen.c snapshots those registers at the
 *   grant and restores them at the revocation (fullscreen_sr_restore),
 *   because the firmware provider's return is not a full reprogramming:
 *   it is VBE 4F04h DL=02h (the state saved before entry), 4F02h for the
 *   desktop mode, then the 2D driver's re-initialisation, which adopts
 *   CR38h/CR39h/SR08h/CR40h as it reads them back (savage2d.c). Used for
 *   that provider.
 * - filtered: the policy before this change, kept for the native display
 *   provider whose restore list covers a specific register set: the
 *   sequencer and graphics controller DATA ports are direct while the
 *   monitor's shadow index selects a standard register, the INDEX ports
 *   and everything else exit to the shadow (dosvm_fullscreen_port), so an
 *   S3 extension index (SR08h unlock, SR09h-SR1Fh clocks and panel
 *   controls, RE046-B pp. 5-6; CR38h/CR39h) never reaches the adapter.
 *
 * - linear (fx-dosvesa): the owner of a VBE linear full screen behind the
 *   firmware provider (VGA-compatible mode, ModeAttributes D5 clear) holds
 *   Input Status 1 (3BAh/3DAh) and, in an 8-bpp mode whose DAC width the
 *   adapter shares, the DAC ports 3C6h-3C9h. Everything else exits: in a
 *   linear mode the other VGA registers are the VM's model, never the
 *   adapter's. Duke Nukem 3D's VGA-compatible VESA path polls 3DAh before
 *   every flip (qlimitrate) and loads its palette through 3C8h/3C9h with a
 *   horizontal-retrace wait per two entries (BUILD VES2.H VBE_setPalette);
 *   T23 trial log: `perf_port port=03da exits=302 us=216393`, `port=03c9
 *   exits=137 us=102103` per 5 s at 800x600. dosvm_fullscreen.c reads the
 *   DAC back before any service that uses the model's copy (Q75008).
 *
 * In either profile 3BAh/3DAh exit when the adapter's retrace bit is not a
 * scanout (fx-war2ret, QEMU's std VGA): status_virtual. 3BCh-3BFh is a
 * parallel port and is never granted; ports no VGA register decodes stay
 * denied (the model answers FFh/ignores, as before). A VM that is not the
 * owner, is windowed, parked, returning, revoked or stopping gets no port:
 * arch_vga_grant with owner=false denies the whole table. */
enum arch_vga_port_class {
    ARCH_VGA_PORT_NONE,      /* no VGA register decodes here: denied in every profile */
    ARCH_VGA_PORT_LPT,       /* 3BCh-3BFh: a parallel port, never the display owner's */
    ARCH_VGA_PORT_MODEL,     /* 3C3h video subsystem enable: trapped in every profile, the
                              * shadow forwards it (no game register; a 0 kills the display) */
    ARCH_VGA_PORT_READONLY,  /* 3CAh/3CCh feature/misc read aliases: direct in both profiles */
    ARCH_VGA_PORT_OWNED,     /* AC 3C0h/3C1h, misc 3C2h, DAC 3C6h-3C9h: direct profile only */
    ARCH_VGA_PORT_INDEX,     /* 3C4h/3CEh: direct; filtered keeps them trapped */
    ARCH_VGA_PORT_DATA,      /* 3C5h/3CFh: direct; filtered while the shadow index is standard */
    ARCH_VGA_PORT_CRTC_INDEX,/* 3B4h/3D4h: trapped in both profiles (the shadow keeps the
                              * index; S3 CR38h/CR39h unlocks never reach the adapter) */
    ARCH_VGA_PORT_CRTC_DATA, /* 3B5h/3D5h: trapped in both profiles (standard CR00h-CR18h
                              * forwarded by the shadow, extensions dropped) */
    ARCH_VGA_PORT_STATUS,    /* 3BAh/3DAh: direct unless status_virtual */
};
struct arch_vga_port_row { uint16_t port; uint8_t class; const char *note; };
/* The audited table, one row per port of 3B0h-3DFh (IBM VGA Technical
 * Reference register addresses; S3 RE046-B 2.2-2.6 for the extensions). */
static const struct arch_vga_port_row arch_vga_port_table[]={
    {0x3B0,ARCH_VGA_PORT_NONE,"no register"},{0x3B1,ARCH_VGA_PORT_NONE,"no register"},
    {0x3B2,ARCH_VGA_PORT_NONE,"no register"},{0x3B3,ARCH_VGA_PORT_NONE,"no register"},
    {0x3B4,ARCH_VGA_PORT_CRTC_INDEX,"CRTC index, monochrome address"},
    {0x3B5,ARCH_VGA_PORT_CRTC_DATA,"CRTC data, monochrome address"},
    {0x3B6,ARCH_VGA_PORT_NONE,"no register"},{0x3B7,ARCH_VGA_PORT_NONE,"no register"},
    {0x3B8,ARCH_VGA_PORT_NONE,"no register"},{0x3B9,ARCH_VGA_PORT_NONE,"no register"},
    {0x3BA,ARCH_VGA_PORT_STATUS,"input status 1 read / feature control write, monochrome"},
    {0x3BB,ARCH_VGA_PORT_NONE,"no register"},
    {0x3BC,ARCH_VGA_PORT_LPT,"parallel port"},{0x3BD,ARCH_VGA_PORT_LPT,"parallel port"},
    {0x3BE,ARCH_VGA_PORT_LPT,"parallel port"},{0x3BF,ARCH_VGA_PORT_LPT,"parallel port"},
    {0x3C0,ARCH_VGA_PORT_OWNED,"attribute controller index/data (hidden flip-flop)"},
    {0x3C1,ARCH_VGA_PORT_OWNED,"attribute controller data read"},
    {0x3C2,ARCH_VGA_PORT_OWNED,"miscellaneous output write / input status 0 read"},
    {0x3C3,ARCH_VGA_PORT_MODEL,"video subsystem enable"},
    {0x3C4,ARCH_VGA_PORT_INDEX,"sequencer index"},
    {0x3C5,ARCH_VGA_PORT_DATA,"sequencer data"},
    {0x3C6,ARCH_VGA_PORT_OWNED,"DAC pel mask"},
    {0x3C7,ARCH_VGA_PORT_OWNED,"DAC read index write / DAC state read"},
    {0x3C8,ARCH_VGA_PORT_OWNED,"DAC write index"},
    {0x3C9,ARCH_VGA_PORT_OWNED,"DAC data (RGB latch commits on blue)"},
    {0x3CA,ARCH_VGA_PORT_READONLY,"feature control read"},
    {0x3CB,ARCH_VGA_PORT_NONE,"no register"},
    {0x3CC,ARCH_VGA_PORT_READONLY,"miscellaneous output read"},
    {0x3CD,ARCH_VGA_PORT_NONE,"no register"},
    {0x3CE,ARCH_VGA_PORT_INDEX,"graphics controller index"},
    {0x3CF,ARCH_VGA_PORT_DATA,"graphics controller data"},
    {0x3D0,ARCH_VGA_PORT_NONE,"no register"},{0x3D1,ARCH_VGA_PORT_NONE,"no register"},
    {0x3D2,ARCH_VGA_PORT_NONE,"no register"},{0x3D3,ARCH_VGA_PORT_NONE,"no register"},
    {0x3D4,ARCH_VGA_PORT_CRTC_INDEX,"CRTC index, colour address"},
    {0x3D5,ARCH_VGA_PORT_CRTC_DATA,"CRTC data, colour address"},
    {0x3D6,ARCH_VGA_PORT_NONE,"no register"},{0x3D7,ARCH_VGA_PORT_NONE,"no register"},
    {0x3D8,ARCH_VGA_PORT_NONE,"no register"},{0x3D9,ARCH_VGA_PORT_NONE,"no register"},
    {0x3DA,ARCH_VGA_PORT_STATUS,"input status 1 read / feature control write, colour"},
    {0x3DB,ARCH_VGA_PORT_NONE,"no register"},{0x3DC,ARCH_VGA_PORT_NONE,"no register"},
    {0x3DD,ARCH_VGA_PORT_NONE,"no register"},{0x3DE,ARCH_VGA_PORT_NONE,"no register"},
    {0x3DF,ARCH_VGA_PORT_NONE,"no register"},
};
#define ARCH_VGA_PORT_ROWS (sizeof(arch_vga_port_table)/sizeof(arch_vga_port_table[0]))
struct arch_vga_grant {
    bool owner;          /* false: every port of the table denied */
    bool direct;         /* true: the direct profile; false: filtered */
    bool seq_extension;  /* filtered: the shadow sequencer index is an S3 extension */
    bool gc_extension;   /* filtered: the shadow graphics controller index is one */
    bool status_virtual; /* fx-war2ret: 3BAh/3DAh exit, the VM's retrace clock answers */
    bool linear;         /* fx-dosvesa: the linear profile (status only, plus the DAC below) */
    bool linear_dac;     /* linear: 3C6h-3C9h are the owner's too */
};
static inline enum arch_vga_port_class arch_vga_port_class_of(unsigned port)
{
    return port>=0x3B0 && port<0x3E0 ? (enum arch_vga_port_class)arch_vga_port_table[port-0x3B0].class : ARCH_VGA_PORT_NONE;
}
/* The policy: true when the port's bitmap bit is set (the access exits). */
static inline bool arch_vga_port_denied(unsigned port, const struct arch_vga_grant *g)
{
    if (!g->owner) return true;
    if (g->linear) {
        if (port==0x3BA || port==0x3DA) return false;
        if (port>=0x3C6 && port<=0x3C9) return !g->linear_dac;
        return true;
    }
    switch (arch_vga_port_class_of(port)) {
    case ARCH_VGA_PORT_READONLY: return false;
    case ARCH_VGA_PORT_OWNED: case ARCH_VGA_PORT_INDEX: return !g->direct;
    case ARCH_VGA_PORT_DATA:
        if (g->direct) return false;
        return port==0x3C5 ? g->seq_extension : g->gc_extension;
    case ARCH_VGA_PORT_STATUS: return !g->direct || g->status_virtual;
    default: return true; /* NONE, LPT, MODEL, CRTC_INDEX, CRTC_DATA */
    }
}
/* Applies the policy to the table's ports only; every other bit and the
 * sentinel keep the caller's value. */
static inline void arch_vga_bitmap_grant(uint8_t *bitmap, const struct arch_vga_grant *g)
{
    for (unsigned i=0;i<ARCH_VGA_PORT_ROWS;i++) {
        unsigned port=arch_vga_port_table[i].port;
        if (arch_vga_port_denied(port,g)) bitmap[port/8]|=(uint8_t)(1u<<(port%8));
        else bitmap[port/8]&=(uint8_t)~(1u<<(port%8));
    }
}
/* The direct profile (or a full revocation): what the live owner gets. */
static inline void arch_vga_bitmap(uint8_t *bitmap, bool enabled)
{
    struct arch_vga_grant g={.owner=enabled,.direct=true};
    arch_vga_bitmap_grant(bitmap,&g);
}
/* The filtered profile's own data ports: direct while the shadow index is
 * standard (dosvm_fullscreen_port keeps the shadow). */
static inline bool arch_vga_direct_port(unsigned port)
{
    return port==0x3C5 || port==0x3CA || port==0x3CC || port==0x3CF;
}
#endif
