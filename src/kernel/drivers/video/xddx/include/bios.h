/* Dedicated kernel DDX firmware service. Never a guest endpoint.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_XDDX_BIOS_H
#define CIUKI_XDDX_BIOS_H
#include <ciuki/registry.h>
#include "../../../../include/ciuki/ckm_export.h"   /* fx-kmod K2: CKM_EXPORT, any include path */
#include <ciuki/biosvm.h>
#include "services.h"
#define XDDX_BIOS_LEASES 4u
struct xddx_bios_lease {
    int handles[XDDX_BIOS_LEASES];
    gen_t generations[XDDX_BIOS_LEASES];
    /* One transaction deadline, including queueing and all firmware calls. */
    uint64_t deadline_ms;
};
/* 4F00 returns 512 byte info with far pointers scrubbed, followed by up to
 * 256 mode IDs and FFFF sentinel in the caller's 1026-byte kernel buffer. */
#define XDDX_VBE_INFO_BYTES 1026u
/* Exactly the existing guest full-screen VBE service set. Private S3
 * services are intentionally excluded even when a DDX owns the display. */
static inline bool xddx_guest_vbe_request(const struct biosvm_regs *r,unsigned bytes)
{
    if(!r)return false;
    unsigned ax=(uint16_t)r->eax,bl=r->ebx&255;
    switch(ax){
    case 0x4f01:return bytes==256;
    case 0x4f06:return bl<=3 && !bytes;
    case 0x4f07:return !(r->ebx&0xff00) && (bl<=6 || bl==0x80 || bl==0x82 || bl==0x83) && !bytes;
    case 0x4f08:return bl<=1 && !bytes;
    case 0x4f09:return (bl<=3 || bl==0x80) && r->ecx<=256 && r->edx<=256-r->ecx && bytes==r->ecx*4;
    case 0x4f0b:return !bl && !bytes;
    default:return false;
    }
}
static inline bool xddx_bios_request(const struct biosvm_regs *r,unsigned bytes)
{
    if (!r || r->interrupt!=0x10) return false;
    unsigned ax=(uint16_t)r->eax,bx=(uint16_t)r->ebx;
    if(xddx_guest_vbe_request(r,bytes))return ax==0x4f01 ? (uint16_t)r->ecx<0x200 : ax==0x4f0b ? (uint16_t)r->edx<0x200 : true;
    switch (ax) {
    /* Upstream text restoration: INT 10h AH=00h sets mode 3. Bit 7 of AL
     * keeps video memory (IBM BIOS); xf86-video-savage 2.3.9 savage_vbe.c
     * SavageSetTextMode issues AX=0083h (fx-q3native). */
    case 3: case 0x83: return !bytes;
    case 0x4f00: return bytes==XDDX_VBE_INFO_BYTES;
    case 0x4f01: return bytes==256 && (uint16_t)r->ecx<0x200;
    case 0x4f02: return !bytes && (bx&0x3fff)<0x200;
    case 0x4f03: return !bytes;
    case 0x4f10: return !bytes && (bx&255)<=1 && (bx>>8)<=4;
    case 0x4f15: return bytes==128 && (bx&255)==1 && !r->edx;
    case 0x4f14:
        if (bytes) return false;
        switch (bx) {
        /* fx-q3native: DI is the refresh rate the caller sets for 0001h and
         * an output of 0101h/0201h (S3 BIOS: DI = refresh rate, DX = next
         * index). Upstream SavageGetBIOSModes issues 0201h without clearing
         * the registers its 4F01h call returned (DI = the mode-info buffer
         * offset), so only the set-refresh input is bounded. */
        case 0x0001:
            return (uint16_t)r->ecx<0x200 && r->edi<=255;
        case 0x0101: case 0x0201:
            return (uint16_t)r->ecx<0x200;
        case 0x0103: case 0x0004: return true;
        case 0x0003: return !(r->ecx&~0xafu);
        case 0x8003: return !(r->ecx&~0xafu) && (uint16_t)r->edx<0x200 && r->edi<=255;
        case 0x0007: return (r->ecx==4 || r->ecx==8) && r->edx==12;
        case 0x0107: return true;
        default: return false;
        }
    default: return false;
    }
}
CKM_EXPORT int biosvm_xddx_quarantine(const struct xddx_bios_lease *);
CKM_EXPORT void biosvm_xddx_services(const struct xddx_bios_lease *,struct xddx_services *);
#endif
