/* Execute the fork's actual boot-mode discriminator. BH alone is not a
 * boot ABI; preserve ordinary/UPX boots. SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <x86emu.h>
static unsigned char memory[0x20000];
static unsigned expected,observed;
static unsigned memio(x86emu_t *e,u32 at,u32 *value,unsigned type)
{
    unsigned size=(type&255)==X86EMU_MEMIO_16 ? 2 : (type&255)==X86EMU_MEMIO_32 ? 4 : 1;
    unsigned kind=type&~255u;
    if(kind==X86EMU_MEMIO_O){assert(at==0xe9 && (*value&255)==expected);observed++;x86emu_stop(e);return 0;}
    assert(kind!=X86EMU_MEMIO_I && at<=sizeof(memory) && size<=sizeof(memory)-at);
    if(kind==X86EMU_MEMIO_W)memcpy(memory+at,value,size);else{*value=0;memcpy(value,memory+at,size);}return 0;
}
int main(int argc,char **argv)
{
    assert(argc==2);static unsigned char code[4096];FILE *f=fopen(argv[1],"rb");assert(f);
    size_t n=fread(code,1,sizeof(code),f);assert(n && n<sizeof(code) && !ferror(f));assert(!fclose(f));
    static const struct { unsigned bh;char cookie[9];unsigned mode; } cases[]={
        {0xc7,"CDOSREAL",0xc7},{0xc7,"",0},{0,"CDOSREAL",0},{0xc6,"CDOSREAL",0},
        {0xc7,"CONFIGxx",0},{0xc7,"CDOSREAX",0}};
    for(unsigned test=0;test<sizeof(cases)/sizeof(*cases);test++){
        memset(memory,0,sizeof(memory));memcpy(memory+0x10100,code,n);memcpy(memory+0x5e2,cases[test].cookie,8);
        x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,0);assert(e);
        for(unsigned i=0;i<6;i++){e->x86.seg[i].sel=0x1000;e->x86.seg[i].base=0x10000;
            e->x86.seg[i].limit=0xffff;e->x86.seg[i].acc=i==R_CS_INDEX ? 0x9b : 0x93;}
        e->x86.R_EIP=0x100;e->x86.R_SP=0xfffe;e->x86.R_EFLG=0x202;e->x86.R_BX=(u16)((cases[test].bh<<8)|0x80);e->max_instr=10000;
        expected=cases[test].mode;observed=0;x86emu_set_memio_handler(e,memio);x86emu_run(e,X86EMU_RUN_MAX_INSTR);
        assert(observed==1 && e->x86.R_BX==((cases[test].bh<<8)|0x80) && (e->x86.R_EFLG&0x200));
        if(expected)assert(!memcmp(memory+0x5e2,"\0\0\0\0\0\0\0\0",8));
        else assert(!memcmp(memory+0x5e2,cases[test].cookie,8));
        x86emu_done(e);
    }
    puts("PASS unified DOS physical boot discriminator: cookie plus BH, consumed once; ordinary BH=C7, missing/wrong cookie and UPX CONFIG remain normal");return 0;
}
