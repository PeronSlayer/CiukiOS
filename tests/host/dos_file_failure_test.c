/* Guest dispatcher failure evidence: native unit, no disk or guest binary.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "../../src/kernel/vm/dos_file.h"
struct dosvm { struct { struct { unsigned id,generation; } key; } info; };
static uint8_t memory[1<<20];
static uint64_t clock_us;
static unsigned records;
static char last[512];
static uint32_t vm_ptr(uint16_t seg,uint32_t off) { return ((uint32_t)seg<<4)+off; }
static int dosvm_read(struct dosvm *v,uint32_t at,void *out,unsigned n) {
    (void)v; if (at>sizeof(memory) || n>sizeof(memory)-at) return -1;
    memcpy(out,memory+at,n); return 0;
}
static uint64_t file_wall(void *v) { (void)v; return clock_us; }
static void klog(const char *fmt,...) {
    va_list ap; va_start(ap,fmt); vsnprintf(last,sizeof(last),fmt,ap); va_end(ap); records++;
}
#include "../../src/kernel/vm/dos_file_failure.inc"
int main(void) {
    struct dosvm v={.info.key={3,17}};
    struct dos_failure_state s={0};
    struct dos_file_frame in={.ax=0x716c,.ds=0x1000,.si=0x400,.dx=1,.bx=0x40,
        .cs=0xf000,.ip=0x120,.ss=0x2000,.sp=0xff00};
    memcpy(memory+0x10400,"./id1/pak0.pak",14);
    dos_failure_enter(&v,&s,0,0x3000,&in,DOS_FILE_DPMI_0300);
    struct dos_file_frame out=in; out.ax=0x7100; out.flags=1;
    for (unsigned i=0;i<2;i++) {
        in.ax=i ? 0x7147 : 0x7160;
        dos_failure_enter(&v,&s,0,0x3000,&in,0); out=in; out.ax=0x7100; out.flags=1;
        dos_failure_return(&v,&s,0,&out); assert(!records && s.count==1);
    }
    /* fx-dosarea: FreeCOM LOADHIGH's designed relocation EXEC of ";=/"
     * (shell/loadhigh.c) is not a failure; another failing EXEC still is. */
    memcpy(memory+0x10400,";=/",4);
    in.ax=0x4b00; in.dx=0x400; in.bx=0x70f;
    dos_failure_enter(&v,&s,0,0x10d2,&in,0); out=in; out.ax=2; out.flags=1;
    dos_failure_return(&v,&s,0,&out); assert(!records && s.count==1);
    memcpy(memory+0x10400,"WAR2.EXE",9);
    dos_failure_enter(&v,&s,0,0x10d2,&in,0); out=in; out.ax=2; out.flags=1;
    dos_failure_return(&v,&s,0,&out);
    assert(records==1 && s.count==1 && strstr(last,"fn=4b00 name=WAR2.EXE dos=2"));
    records=0; s.logged=0;
    memcpy(memory+0x10400,"./id1/pak0.pak",15);
    in.dx=1; in.bx=0x40; in.ax=0x716c;
    out=in; out.ax=0x7100; out.flags=1;
    dos_failure_return(&v,&s,0,&out);
    assert(records==1 && !s.count && strstr(last,"fn=716c name=./id1/pak0.pak dos=28928") &&
           strstr(last,"bx=0040 origin=1 psp=3000 vm=3 generation=17"));
    /* An IFS failure gets exactly its existing ifs-fail, no duplicate here. */
    in.ax=0x3d00; in.dx=in.si;
    dos_failure_enter(&v,&s,0,0x3000,&in,0); out=in; out.ax=2; out.flags=1;
    dos_failure_return(&v,&s,1,&out); assert(records==1);
    /* A successful call with caller carry set does not inherit that carry. */
    dos_failure_enter(&v,&s,1,0x3000,&in,0); out.flags=0;
    dos_failure_return(&v,&s,1,&out); assert(records==1);
    /* Nested calls match complete continuations, including stack identity. */
    dos_failure_enter(&v,&s,1,0x3000,&in,0);
    struct dos_file_frame nested=in; nested.sp-=64;
    dos_failure_enter(&v,&s,1,0x3000,&nested,0);
    out=nested; out.ax=12; out.flags=1;
    dos_failure_return(&v,&s,1,&out); assert(records==2 && s.count==1);
    out=in; out.ax=5; out.flags=1;
    dos_failure_return(&v,&s,1,&out); assert(records==3 && !s.count);
    /* Paths are captured on entry, sanitized and never wrap the segment. */
    memcpy(memory+0x10400,"bad\nname",9);
    dos_failure_enter(&v,&s,1,0x3000,&in,0); memory[0x10400]='X';
    dos_failure_return(&v,&s,1,&out); assert(strstr(last,"name=bad?name"));
    in.dx=0xffff; memory[0x1ffff]='x';
    dos_failure_enter(&v,&s,1,0x3000,&in,0);
    dos_failure_return(&v,&s,1,&out); assert(strstr(last,"name=<invalid>"));
    for (unsigned i=0;i<100;i++) {
        dos_failure_enter(&v,&s,1,0x3000,&in,0); dos_failure_return(&v,&s,1,&out);
    }
    assert(records==8); clock_us=1000000;
    dos_failure_enter(&v,&s,1,0x3000,&in,0); dos_failure_return(&v,&s,1,&out); assert(records==9);
    for (unsigned i=0;i<100;i++) dos_failure_enter(&v,&s,1,0x3000,&in,0);
    assert(s.count==DOS_FAILURE_OBSERVERS);
    out=in; out.ss++; dos_failure_return(&v,&s,1,&out); assert(s.count==DOS_FAILURE_OBSERVERS);
    out.ss--; out.flags=0; dos_failure_return(&v,&s,1,&out); assert(s.count==DOS_FAILURE_OBSERVERS-1);
    /* AH=36h uses AX=FFFFh; FCB errors use AL=FFh, independently of CF. */
    clock_us+=1000000; in.ax=0x3600;
    dos_failure_enter(&v,&s,1,0x3000,&in,0); out=in; out.ax=0xffff;
    dos_failure_return(&v,&s,1,&out); assert(records==10 && strstr(last,"dos=65535"));
    clock_us+=1000000; in.ax=0x0f00; in.dx=0x400;
    memcpy(memory+0x10400,"\3PAK0    PAK",12);
    dos_failure_enter(&v,&s,1,0x3000,&in,0); out=in; out.ax=0xff; out.flags=0;
    dos_failure_return(&v,&s,1,&out); assert(records==11 && strstr(last,"name=C:PAK0.PAK dos=255"));
    assert(dos_failure_path_kind(0x6000)==2 && dos_failure_path_kind(0x71a0)==1 &&
           dos_failure_path_kind(0x7160)==2 && dos_failure_path_kind(0x5900)<0);
    puts("DOS dispatcher failure diagnostics: PASS (DPMI/path/nesting/IFS/rate/bounds/FCB)");
    fflush(stdout);
}
