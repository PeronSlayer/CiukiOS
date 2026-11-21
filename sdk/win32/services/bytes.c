/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/base.h>
/* fx-q3cpu: the built-in DLLs' memcpy/memset (user32's runtime.c maps both
 * here) copied one byte per iteration; in the T23 Quake III timedemo the
 * page holding them was 5.5 % of the game thread's samples. Same result as
 * the byte loops for every input, overlapping ones included: words move in
 * the same forward order, only when source and destination share their
 * alignment, and every load may alias every earlier store. */
typedef uint32_t __attribute__((may_alias)) w32_word;
void *w32_copy(void *d,const void *s,uint32_t n){
    uint8_t *p=d;const uint8_t *q=s;
    if(n>=16&&!(((uintptr_t)p^(uintptr_t)q)&3)){
        while((uintptr_t)p&3){*p++=*q++;n--;}
        w32_word *wp=(w32_word *)p;const w32_word *wq=(const w32_word *)q;
        for(;n>=16;n-=16,wp+=4,wq+=4){wp[0]=wq[0];wp[1]=wq[1];wp[2]=wq[2];wp[3]=wq[3];}
        for(;n>=4;n-=4)*wp++=*wq++;
        p=(uint8_t *)wp;q=(const uint8_t *)wq;
    }
    while(n--)*p++=*q++;
    return d;
}
void *w32_fill(void *d,uint8_t c,uint32_t n){
    uint8_t *p=d;
    if(n>=16){
        while((uintptr_t)p&3){*p++=c;n--;}
        w32_word v=c*0x01010101u,*wp=(w32_word *)p;
        for(;n>=16;n-=16,wp+=4){wp[0]=v;wp[1]=v;wp[2]=v;wp[3]=v;}
        for(;n>=4;n-=4)*wp++=v;
        p=(uint8_t *)wp;
    }
    while(n--)*p++=c;
    return d;
}
uint32_t w32_strlen(const char *s){uint32_t n=0;if(s)while(s[n])n++;return n;}
uint16_t w32_u16(const void *s){const uint8_t *p=s;return (uint16_t)(p[0]|(uint16_t)p[1]<<8);}
uint32_t w32_u32(const void *s){const uint8_t *p=s;return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
void w32_put16(void *s,uint16_t n){uint8_t *p=s;p[0]=(uint8_t)n;p[1]=(uint8_t)(n>>8);}
void w32_put32(void *s,uint32_t n){uint8_t *p=s;for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(n>>(i*8));}
