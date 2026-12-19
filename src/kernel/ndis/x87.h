/* SPDX-License-Identifier: GPL-2.0-only
 * Private x87 store transaction. Intel SDM Vol. 1 ch. 8; Vol. 2 FST,
 * FIST, FBSTP, FNSTENV/FNSAVE, FNSTCW/FNSTSW. */
#ifndef CIUKI_NDIS_X87_H
#define CIUKI_NDIS_X87_H
#include <stdbool.h>
#include <stdint.h>
static inline unsigned ndis_x87_store_bytes(unsigned op,unsigned modrm,bool small)
{
    if(modrm>=0xc0) return 0;
    unsigned e=(modrm>>3)&7;
    switch(op) {
    case 0xd9:return e==2 || e==3?4:e==6?(small?14:28):e==7?2:0;
    case 0xdb:return e>=1 && e<=3?4:e==7?10:0;
    case 0xdd:return e>=1 && e<=3?8:e==6?(small?94:108):e==7?2:0;
    case 0xdf:return e>=1 && e<=3?2:e==6?10:e==7?8:0;
    default:return 0;
    }
}
/* Execute on a private 108-byte FNSAVE image, leaving the caller's FPU
 * intact. data initially contains the destination (unmasked exceptions can
 * suppress its write). 1 success, 2 prior pending #MF, 0 invalid form/CPU.
 * No caller state is changed for 0/2. CPU FPU access must already be enabled. */
int ndis_x87_store(unsigned opcode,unsigned modrm,bool operand16,bool fisttp,
                    uint32_t ip,uint16_t cs,uint32_t address,uint16_t ds,
                    uint8_t state[108],uint8_t data[108]);
#endif
