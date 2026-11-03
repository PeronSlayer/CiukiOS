/* Independent LE acceptance client, linked separately with the pinned DOS/4GW
 * and PMODE/W stubs. DPMI 0.9 frames, no private extender entry points.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <conio.h>
#include <i86.h>
#include <stdio.h>
#include <string.h>

#ifndef PROOF_NAME
#define PROOF_NAME "GWPROOF"
#endif
#pragma pack(push, 1)
struct rmregs {
    unsigned long edi, esi, ebp, reserved, ebx, edx, ecx, eax;
    unsigned short flags, es, ds, fs, gs, ip, cs, sp, ss;
};
#pragma pack(pop)
static struct rmregs callback_regs, real_regs;
static unsigned failures;
static void line(const char *s) { while (*s) outp(0xe9, *s++); outp(0xe9, '\n'); }
static unsigned call(unsigned ax, union REGS *r)
{ r->w.ax = ax; int386(0x31, r, r); return r->w.cflag; }
static unsigned callx(unsigned ax, union REGS *r, struct SREGS *s)
{ r->w.ax = ax; int386x(0x31, r, r, s); return r->w.cflag; }

static void __declspec(naked) exception_handler(void)
{
    __asm { add dword ptr [esp+12],2
            mov eax,12345678h
            retf }
}
static unsigned trigger_exception(void);
#pragma aux trigger_exception = "xor eax,eax" "db 0fh,0bh" value [eax] modify exact [eax];
static void __declspec(naked) callback_handler(void)
{
    __asm { mov ax,[esi]
            mov es:[edi+42],ax
            mov ax,[esi+2]
            mov es:[edi+44],ax
            add word ptr es:[edi+46],4
            mov dword ptr es:[edi+28],13572468h
            iretd }
}

static void exceptions(struct SREGS *s)
{
    union REGS r;
    unsigned short old_cs;
    unsigned long old_ip;
    memset(&r,0,sizeof(r)); r.w.bx=6;
    if (call(0x0202,&r)) { failures++; return; }
    old_cs=r.w.cx; old_ip=r.x.edx;
    memset(&r,0,sizeof(r)); r.w.bx=6; r.w.cx=s->cs; r.x.edx=(unsigned long)exception_handler;
    if (call(0x0203,&r)) { failures++; return; }
    if (trigger_exception()!=0x12345678UL) failures++;
    memset(&r,0,sizeof(r)); r.w.bx=6; r.w.cx=old_cs; r.x.edx=old_ip;
    failures+=call(0x0203,&r);
}
static void callback(struct SREGS *s)
{
    union REGS r;
    struct SREGS seg=*s;
    unsigned short cs, ip;
    memset(&r,0,sizeof(r)); memset(&callback_regs,0,sizeof(callback_regs));
    seg.ds=s->cs; seg.es=s->ds;
    r.x.esi=(unsigned long)callback_handler; r.x.edi=(unsigned long)&callback_regs;
    if (callx(0x0303,&r,&seg)) { failures++; return; }
    cs=r.w.cx; ip=r.w.dx;
    memset(&real_regs,0,sizeof(real_regs)); real_regs.cs=cs; real_regs.ip=ip;
    memset(&r,0,sizeof(r)); seg=*s; seg.es=s->ds; r.x.edi=(unsigned long)&real_regs;
    if (callx(0x0301,&r,&seg) || real_regs.eax!=0x13572468UL) failures++;
    memset(&r,0,sizeof(r)); r.w.cx=cs; r.w.dx=ip; failures+=call(0x0304,&r);
}
static void locking(void)
{
    union REGS r;
    unsigned short si,di;
    unsigned long address;
    unsigned i,fn;
    memset(&r,0,sizeof(r)); r.w.cx=0x4000;
    if (call(0x0501,&r)) { failures++; return; }
    si=r.w.si; di=r.w.di;
    address=(((unsigned long)r.w.bx<<16)|r.w.cx)+4095;
    /* Lock two untouched pages across an unaligned boundary, twice, then
     * balance both locks before freeing. All four range halves are explicit. */
    for (fn=0x0600;fn<=0x0601;fn++) for (i=0;i<2;i++) {
        memset(&r,0,sizeof(r)); r.w.bx=address>>16; r.w.cx=address; r.w.si=0; r.w.di=2;
        failures+=call(fn,&r);
    }
    memset(&r,0,sizeof(r)); r.w.si=si; r.w.di=di; failures+=call(0x0502,&r);
}
static unsigned video_call(struct SREGS *s,unsigned ax,unsigned bx,unsigned cx,unsigned es)
{
    union REGS r;
    struct SREGS seg=*s;
    memset(&real_regs,0,sizeof(real_regs));
    real_regs.eax=ax; real_regs.ebx=bx; real_regs.ecx=cx; real_regs.es=es;
    memset(&r,0,sizeof(r)); r.w.bx=0x10; r.x.edi=(unsigned long)&real_regs; seg.es=s->ds;
    if (callx(0x0300,&r,&seg)) return 1;
    return ax>=0x4f00 && (real_regs.eax&0xffff)!=0x004f;
}
static unsigned long centiseconds(void)
{
    union REGS r;
    memset(&r,0,sizeof(r)); r.w.ax=0x2c00; int386(0x21,&r,&r);
    return ((r.h.ch*60UL+r.h.cl)*60+r.h.dh)*100+r.h.dl;
}
static void video(struct SREGS *s, unsigned hold)
{
    union REGS r;
    unsigned paragraph,selector;
    unsigned long i,start,now,guard;
    volatile unsigned char __far *window=0;
    memset(&r,0,sizeof(r)); r.w.bx=64;
    if (call(0x0100,&r)) { failures++; return; }
    paragraph=r.w.ax; selector=r.w.dx;
    failures+=video_call(s,0x4f00,0,0,paragraph);
    failures+=video_call(s,0x4f01,0,0x101,paragraph);
    failures+=video_call(s,0x4f02,0x101,0,0);
    failures+=video_call(s,0x4f05,0,0,0);
    memset(&r,0,sizeof(r)); r.w.bx=0xa000;
    if (call(0x0002,&r)) failures++;
    else {
        unsigned alias=r.w.ax;
        window=(volatile unsigned char __far *)MK_FP(alias,0);
        for(i=0;i<64000;i++) window[i]=(unsigned char)(1+(i/640+i%640/40)%15);
        /* 0002h returns a host-owned shared selector; clients must not free it. */
    }
    /* Runtime-only dwell lets the ordinary DOS Box presenter request its
     * fullscreen VESA lease. Host replay takes the same byte path without
     * the dwell; no build variant or compile-time test switch is needed. */
    if (hold) {
        start=centiseconds(); guard=0;
        do {
            now=centiseconds(); guard++;
            /* Keep a visible moving pattern after the physical fullscreen
             * handoff too; its watchdog must observe fresh aperture writes. */
            if (window) window[(guard*97UL)%64000UL]=(unsigned char)(1+(guard/100)%15);
        }
        while ((now+8640000UL-start)%8640000UL<2000 && guard<1000000UL);
        if ((now+8640000UL-start)%8640000UL<2000) failures++;
    }
    failures+=video_call(s,0x0003,0,0,0);
    memset(&r,0,sizeof(r)); r.w.dx=selector; failures+=call(0x0101,&r);
}
int main(int argc,char **argv)
{
    struct SREGS s;
    FILE *f;
    char data[9]={0};
    line(PROOF_NAME " BEGIN");
    segread(&s);
    exceptions(&s); line(PROOF_NAME " STEP exception");
    locking(); line(PROOF_NAME " STEP lock-page-boundary");
    callback(&s); line(PROOF_NAME " STEP callback");
    video(&s,argc>1 && !strcmp(argv[1],"--hold")); line(PROOF_NAME " STEP vesa-101");
    f=fopen("PROOF.TMP","wb");
    if (!f) failures++;
    else { if(fwrite("DOSPROOF",1,8,f)!=8) failures++; if(fclose(f)) failures++; }
    f=fopen("PROOF.TMP","rb");
    if (!f) failures++;
    else { if(fread(data,1,8,f)!=8 || memcmp(data,"DOSPROOF",8)) failures++; if(fclose(f)) failures++; }
    if(remove("PROOF.TMP")) failures++;
    line(failures ? PROOF_NAME " FAIL" : PROOF_NAME " PASS");
    return failures ? 1 : 0;
}
