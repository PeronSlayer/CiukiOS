/* SPDX-License-Identifier: GPL-2.0-only
 * fx-ndis round 33: a model Windows 9x network VxD in the LE format, built
 * byte by byte (le.h, vxd.h). Four objects, 512-byte pages:
 *   1 code (32-bit): Control_Proc, the init path (VxDCall NdisGetVersion
 *     inline, then the driver's entry in object 4), the exit path, and a run
 *     of three VxDJmp thunks: NdisFreeMemory (0028:000B, shared with the
 *     NDIS.SYS export), NdisRegisterMac (0028:0033, unreferenced unless
 *     VXD_MODEL_MAC) and NdisAllocateSpinLock (0028:0001, a bare "ret").
 *   2 data (32-bit, R/W): the DDB (export ordinal 1, "MODEL_DDB") and globals.
 *   3 a 16-bit real-mode initialisation object (never loaded) with a
 *     selector fixup.
 *   4 code (32-bit): the entry, stdcall (pointer, value): calls
 *     NdisFreeMemory(pointer, 10h, value) and NdisAllocateSpinLock(pointer)
 *     (cdecl), returns 0 (or 1 with VXD_MODEL_FAIL).
 * Fixups: 32-bit absolute with 16- and 32-bit target offsets, additive, a
 * source list, a target through entry ordinal 1, self-relative calls across
 * objects. Globals (object 2): 100h written 11223344h then passed as the
 * pointer; 180h the absent VM context (EBX0) of Sys_Dynamic_Device_Init; 184h counts
 * Sys_Dynamic_Device_Exit; 188h the DDB address. */
#ifndef CIUKI_TEST_VXD_MODEL_H
#define CIUKI_TEST_VXD_MODEL_H
#include <stdint.h>
#include <string.h>

#define VXD_MODEL_MAC 1u   /* the entry calls NdisRegisterMac instead of the spin lock */
#define VXD_MODEL_FAIL 2u  /* the entry returns 1: Sys_Dynamic_Device_Init fails */
#define VXD_MODEL_DUPLICATE 4u /* two LE sources name the same absolute operand */
#define VXD_MODEL_PAGE 512u
#define VXD_MODEL_T0 0x50u /* thunk offsets in object 1 */
#define VXD_MODEL_T1 0x56u
#define VXD_MODEL_T2 0x5cu

static void vm_w16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void vm_w32(uint8_t *p, uint32_t v) { vm_w16(p, v); vm_w16(p + 2, v >> 16); }

/* Returns the file size (out must hold 8 KiB). */
static uint32_t vxd_model_build(uint8_t *out, unsigned options)
{
    memset(out, 0, 8192);
    static const uint8_t code1[0x62] = {
        0x83, 0xf8, 0x1b, 0x74, 0x07, 0x83, 0xf8, 0x1c, 0x74, 0x3c, 0xf8, 0xc3,
        /* 0c init */ 0xcd, 0x20, 0x00, 0x00, 0x28, 0x00, 0x72, 0x30,
        /* 14 */ 0x89, 0x1d, 0, 0, 0, 0,
        /* 1a */ 0xc7, 0x05, 0, 0, 0, 0, 0x44, 0x33, 0x22, 0x11,
        /* 24 */ 0xb9, 0, 0, 0, 0,
        /* 29 */ 0x89, 0x0d, 0, 0, 0, 0,
        /* 2f */ 0x68, 0x78, 0x56, 0x00, 0x00,
        /* 34 */ 0x68, 0, 0, 0, 0,
        /* 39 */ 0xe8, 0, 0, 0, 0,
        /* 3e */ 0x85, 0xc0, 0x75, 0x02, 0xf8, 0xc3,
        /* 44 fail */ 0xf9, 0xc3,
        /* 46 exit */ 0xff, 0x05, 0, 0, 0, 0, 0xf8, 0xc3, 0x90, 0x90,
        /* 50 */ 0xcd, 0x20, 0x0b, 0x80, 0x28, 0x00,
        /* 56 */ 0xcd, 0x20, 0x33, 0x80, 0x28, 0x00,
        /* 5c */ 0xcd, 0x20, 0x01, 0x80, 0x28, 0x00,
    };
    static const uint8_t code4[0x21] = {
        0x55, 0x8b, 0xec, 0xff, 0x75, 0x0c, 0x6a, 0x10, 0xff, 0x75, 0x08,
        /* 0b */ 0xe8, 0, 0, 0, 0,
        /* 10 */ 0xff, 0x75, 0x08,
        /* 13 */ 0xe8, 0, 0, 0, 0,
        /* 18 */ 0x83, 0xc4, 0x04,
        /* 1b */ 0x33, 0xc0, 0x5d, 0xc2, 0x08, 0x00,
    };
    const uint32_t le = 0x80u;
    uint8_t *h = out + le;
    out[0] = 'M'; out[1] = 'Z'; vm_w32(out + 0x3c, le);
    /* Tables after the 0xC4-byte header, offsets relative to it. */
    uint32_t at = 0xc4u;
    const uint32_t objtab = at; at += 4u * 24u;
    const uint32_t pagemap = at; at += 4u * 4u;
    const uint32_t restab = at;
    static const uint8_t res[] = { 5, 'M', 'O', 'D', 'E', 'L', 0, 0, 0 };
    memcpy(h + at, res, sizeof(res)); at += sizeof(res);
    const uint32_t enttab = at;
    static const uint8_t ent[] = { 1, 3, 2, 0, 3, 0, 0, 0, 0, 0 };
    memcpy(h + at, ent, sizeof(ent)); at += sizeof(ent);
    const uint32_t fpt = at; at += 5u * 4u;
    const uint32_t frt = at;
    uint8_t *r = h + frt;
    uint32_t page_end[4];
    /* Page 1 (object 1). */
    static const uint8_t p1[] = {
        0x07, 0x04, 0x16, 0x00, 0x02, 0x00, 0x00, 0x80, 0x01,           /* additive: obj2:0 + 180h */
        0x27, 0x00, 0x02, 0x02, 0x00, 0x01, 0x1c, 0x00, 0x35, 0x00,     /* list: obj2:100h at 1Ch, 35h */
        0x07, 0x03, 0x25, 0x00, 0x01,                                   /* entry ordinal 1 (the DDB) */
        0x07, 0x10, 0x2b, 0x00, 0x02, 0x88, 0x01, 0x00, 0x00,           /* obj2:188h, 32-bit offset */
        0x08, 0x00, 0x3a, 0x00, 0x04, 0x00, 0x00,                       /* call obj4:0 */
        0x07, 0x00, 0x48, 0x00, 0x02, 0x84, 0x01,                       /* obj2:184h */
    };
    memcpy(r, p1, sizeof(p1)); page_end[0] = sizeof(p1);
    /* Page 2 (object 2): DDB_Control_Proc. */
    static const uint8_t p2[] = { 0x07, 0x10, 0x18, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00 };
    static const uint8_t p2_duplicate[]={0x27,0x10,2,1,0,0,0,0,0x18,0,0x18,0};
    uint32_t p2_size=(options&VXD_MODEL_DUPLICATE)?sizeof(p2_duplicate):sizeof(p2);
    memcpy(r + page_end[0],(options&VXD_MODEL_DUPLICATE)?p2_duplicate:p2,p2_size);page_end[1]=page_end[0]+p2_size;
    /* Page 3 (object 3, 16-bit): a selector fixup, parsed, never applied. */
    static const uint8_t p3[] = { 0x02, 0x00, 0x02, 0x00, 0x03 };
    memcpy(r + page_end[1], p3, sizeof(p3)); page_end[2] = page_end[1] + sizeof(p3);
    /* Page 4 (object 4): the two thunk calls. */
    uint8_t p4[] = { 0x08, 0x00, 0x0c, 0x00, 0x01, VXD_MODEL_T0, 0x00,
                     0x08, 0x00, 0x14, 0x00, 0x01, VXD_MODEL_T2, 0x00 };
    if (options & VXD_MODEL_MAC) p4[12] = VXD_MODEL_T1;
    memcpy(r + page_end[2], p4, sizeof(p4)); page_end[3] = page_end[2] + sizeof(p4);
    vm_w32(h + fpt, 0);
    for (unsigned i = 0; i < 4; i++) vm_w32(h + fpt + 4u * (i + 1u), page_end[i]);
    at = frt + page_end[3];
    const uint32_t imptab = at;
    /* Non-resident names (file offsets). */
    const uint32_t nonres = le + at;
    static const uint8_t nres[] = { 5, 'M', 'o', 'd', 'e', 'l', 0, 0, 9, 'M', 'O', 'D', 'E', 'L', '_', 'D', 'D', 'B', 1, 0, 0 };
    memcpy(out + nonres, nres, sizeof(nres));
    const uint32_t data = (nonres + sizeof(nres) + VXD_MODEL_PAGE - 1u) & ~(VXD_MODEL_PAGE - 1u);
    /* Objects: virtual size, base, flags, first page, pages. */
    const uint32_t objects[4][5] = {
        { sizeof(code1), 0, 0x2045, 1, 1 },
        { 0x200, 0, 0x2023, 2, 1 },
        { 0x10, 0, 0x1005, 3, 1 },
        { sizeof(code4), 0, 0x2005, 4, 1 },
    };
    for (unsigned i = 0; i < 4; i++)
        for (unsigned k = 0; k < 5; k++) vm_w32(h + objtab + 24u * i + 4u * k, objects[i][k]);
    for (unsigned i = 0; i < 4; i++) { h[pagemap + 4u * i + 2] = (uint8_t)(i + 1); h[pagemap + 4u * i + 3] = 0; }
    /* Data pages. */
    memcpy(out + data, code1, sizeof(code1));
    uint8_t *ddb = out + data + VXD_MODEL_PAGE;
    vm_w16(ddb + 4, 0x0400); ddb[8] = 1; memcpy(ddb + 12, "MODEL   ", 8); vm_w32(ddb + 0x14, 0x54000000u);
    memcpy(ddb + 0x3c, "verP", 4); vm_w32(ddb + 0x40, 0x50); memcpy(ddb + 0x44, "1vsR2vsR3vsR", 12);
    uint8_t *rm = out + data + 2u * VXD_MODEL_PAGE;
    rm[0] = 0xf8; rm[1] = 0xcb;
    uint8_t *c4 = out + data + 3u * VXD_MODEL_PAGE;
    memcpy(c4, code4, sizeof(code4));
    if (options & VXD_MODEL_FAIL) { c4[0x1b] = 0xb0; c4[0x1c] = 0x01; }
    if (options & VXD_MODEL_MAC) { /* the second call is NdisRegisterMac (stdcall, 1 argument): no cdecl pop */
        c4[0x18] = 0x90; c4[0x19] = 0x90; c4[0x1a] = 0x90;
    }
    const uint32_t size = data + 3u * VXD_MODEL_PAGE + sizeof(code4);
    /* Header. */
    h[0] = 'L'; h[1] = 'E';
    vm_w16(h + 8, 2); vm_w16(h + 10, 4); vm_w32(h + 0x10, 0x38000u); vm_w32(h + 0x14, 4);
    vm_w32(h + 0x18, 3); vm_w32(h + 0x28, VXD_MODEL_PAGE); vm_w32(h + 0x2c, sizeof(code4));
    vm_w32(h + 0x30, page_end[3] + 20u); vm_w32(h + 0x38, frt - objtab);
    vm_w32(h + 0x40, objtab); vm_w32(h + 0x44, 4); vm_w32(h + 0x48, pagemap);
    vm_w32(h + 0x58, restab); vm_w32(h + 0x5c, enttab);
    vm_w32(h + 0x68, fpt); vm_w32(h + 0x6c, frt); vm_w32(h + 0x70, imptab); vm_w32(h + 0x78, imptab);
    vm_w32(h + 0x80, data); vm_w32(h + 0x88, nonres); vm_w32(h + 0x8c, sizeof(nres));
    vm_w16(h + 0xc2, 0x0400);
    return size;
}
#endif
