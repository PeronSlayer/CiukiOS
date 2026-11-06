/* Execute the assembled production session wrapper; DOS services are seams.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <x86emu.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned environment,executed,queries,stopped;
static unsigned char memory[0x20000];
static unsigned memio(x86emu_t *e,u32 at,u32 *value,unsigned type)
{
    unsigned size=(type&255)==X86EMU_MEMIO_16 ? 2 : (type&255)==X86EMU_MEMIO_32 ? 4 : 1;
    unsigned kind=type&~255u;
    if(kind==X86EMU_MEMIO_O){assert(at==0xea && !(*value&255));stopped++;x86emu_stop(e);return 0;}
    assert(kind!=X86EMU_MEMIO_I && at<=sizeof(memory) && size<=sizeof(memory)-at);
    if(kind==X86EMU_MEMIO_W)memcpy(memory+at,value,size);
    else {*value=0;memcpy(value,memory+at,size);}return 0;
}
static int interrupt(x86emu_t *e,u8 vector,unsigned type)
{
    (void)type;
    if(vector==0x2f){
        assert(e->x86.R_AX==0xc149 && e->x86.R_BX==0x4853 && e->x86.R_CX==1);queries++;
        if(environment){e->x86.R_AX=0;e->x86.R_CX=(u16)environment;}return 1;
    }
    assert(vector==0x21);
    if(e->x86.R_AH==0x4a){e->x86.R_EFLG&=~1u;return 1;}
    assert(e->x86.R_AX==0x4b00 && queries==1 && !executed);
    unsigned parameters=e->x86.R_ES_BASE+e->x86.R_BX;
    assert(parameters+14<=sizeof(memory));
    unsigned offset=memory[parameters+2]|(unsigned)memory[parameters+3]<<8;
    unsigned segment=memory[parameters+4]|(unsigned)memory[parameters+5]<<8;
    unsigned tail=segment*16+offset;
    unsigned selected=environment>=256 && environment<=4096 ? environment : 1024;
    char expected[80];snprintf(expected,sizeof(expected)," C:\\ /E:%05u /K C:\\FDAUTO.BAT",selected);
    assert(tail+strlen(expected)+2<sizeof(memory) && memory[tail]==strlen(expected));
    assert(!memcmp(memory+tail+1,expected,strlen(expected)) && memory[tail+1+strlen(expected)]==13);
    executed++;e->x86.R_EFLG&=~1u;return 1;
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);
    unsigned char program[512];size_t bytes=fread(program,1,sizeof(program),f);assert(bytes && bytes<512 && !fclose(f));
    static const unsigned cases[]={0,256,512,1024,4096,16384,32768,1,65535};
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++){
        memset(memory,0,sizeof(memory));memcpy(memory+0x10100,program,bytes);
        environment=cases[i];queries=executed=stopped=0;
        x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,X86EMU_PERM_RW);assert(e);
        for(unsigned s=0;s<6;s++){e->x86.seg[s].sel=0x1000;e->x86.seg[s].base=0x10000;e->x86.seg[s].limit=0xffff;e->x86.seg[s].acc=s==R_CS_INDEX ? 0x9b : 0x93;}
        e->x86.R_EIP=0x100;e->x86.R_SP=0xfffe;e->x86.R_EFLG=0x202;e->max_instr=10000;
        x86emu_set_memio_handler(e,memio);x86emu_set_intr_handler(e,interrupt);
        x86emu_run(e,X86EMU_RUN_MAX_INSTR);assert(queries==1 && executed==1 && stopped==1);x86emu_done(e);
    }
    puts("PASS fx-bc production CIUKISH environment: first EXEC, all sizes, absent/invalid query fallback, valid DOS tail and clean EXIT");return 0;
}
