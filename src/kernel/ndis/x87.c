/* Intel SDM Vol. 1 8.1.8, 8.5, 8.6; Vol. 2 x87 store entries.
 * The processor evaluates rounding, stack tags, BCD and exceptions using
 * the original control word. Stores are staged until PE protection passes.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "x87.h"
#include <ciuki/kernel.h>
void fpu_x87_store_eval(const uint8_t *,uint8_t *,uint8_t *,unsigned);
static uint16_t get16(const uint8_t *p) { return (uint16_t)(p[0]|(unsigned)p[1]<<8); }
static void put16(uint8_t *p,uint16_t x) { p[0]=(uint8_t)x;p[1]=(uint8_t)(x>>8); }
static void put32(uint8_t *p,uint32_t x) { put16(p,(uint16_t)x);put16(p+2,(uint16_t)(x>>16)); }
static int selector(unsigned op,unsigned ext,bool small)
{
    switch(op) {
    case 0xd9: return ext==2?0:ext==3?1:ext==7?11:ext==6?(small?15:13):-1;
    case 0xdb: return ext==1?18:ext==2?7:ext==3?8:ext==7?4:-1;
    case 0xdd: return ext==1?19:ext==2?2:ext==3?3:ext==6?(small?16:14):ext==7?12:-1;
    case 0xdf: return ext==1?17:ext==2?5:ext==3?6:ext==6?10:ext==7?9:-1;
    default:return -1;
    }
}
int ndis_x87_store(unsigned op,unsigned modrm,bool small,bool fisttp,uint32_t ip,uint16_t cs,
                    uint32_t address,uint16_t ds,uint8_t state[108],uint8_t data[108])
{
    if(!state || !data || !ndis_x87_store_bytes(op,modrm,small)) return 0;
    int s=selector(op,(modrm>>3)&7,small);
    if(s>=17 && !fisttp) return 0;        /* FISTTP requires SSE3, unlike FISTP */
    bool control=s>=11 && s<=16;
    if(!control && (get16(state+4)&~get16(state)&0x3f)) return 2;
    uint8_t after[108];
    fpu_x87_store_eval(state,after,data,(unsigned)s);
    if(control) {
        /* These instructions do not update FIP/FDP/FOP. Preserve virtual
         * pointers, including the 16-bit protected-mode environment form. */
        if(s==11 || s==12) memcpy(data,state+(s==11?0:4),2);
        else if(s==13 || s==14) memcpy(data+12,state+12,14);
        else {
            /* Leave reserved bits and the register payload as this CPU
             * actually saved them; only virtual pointer fields relocate. */
            for(unsigned i=3;i<7;i++) memcpy(data+i*2,state+i*4,2);
        }
        if(s==11 || s==12) memcpy(after,state,108);
        else if(s==13 || s==15) {
            uint16_t cw=get16(after),sw=get16(after+4);
            memcpy(after,state,108);put16(after,cw);put16(after+4,sw);
        }
    } else {
        put32(after+12,ip);put16(after+16,cs);
        put16(after+18,(uint16_t)(((op&7)<<8)|modrm));
        put32(after+20,address);put16(after+24,ds);
    }
    memcpy(state,after,108);return 1;
}
