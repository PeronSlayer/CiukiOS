/* Execute production dosboot_enter, including its actual relocation.
 * Disk/file calls and BIOS are the only substituted services.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <x86emu.h>
#include <ciuki/boot_info.h>
static unsigned char memory[0x100000],kernel[70001];
static uint16_t symbols[9];
static unsigned finds,reads,entered,refused;
static unsigned memio(x86emu_t *e,u32 at,u32 *value,unsigned type)
{
    unsigned size=(type&255)==X86EMU_MEMIO_16 ? 2 : (type&255)==X86EMU_MEMIO_32 ? 4 : 1;
    unsigned kind=type&~255u;
    if(kind==X86EMU_MEMIO_O){
        assert(at==0xe9 && (*value&255)==0x44 && e->x86.R_CS==0x60 && e->x86.R_BX==0xc780);
        assert(e->x86.R_SS==0x6000 && e->x86.R_SP==0x1000);
        assert(reads==sizeof(kernel) && finds==2 && !memcmp(memory+0x600,kernel,sizeof(kernel)));
        assert(!(e->x86.R_CR0&1) && (e->x86.R_EFLG&0x200));
        for(unsigned i=0x30000;i<0x3e000;i++)assert(memory[i]==0xa7);
        assert(!memcmp(memory+0x5e2,"CDOSREAL",8));entered++;x86emu_stop(e);return 0;
    }
    assert(kind!=X86EMU_MEMIO_I && at<=sizeof(memory) && size<=sizeof(memory)-at);
    if(kind==X86EMU_MEMIO_W)memcpy(memory+at,value,size);else{*value=0;memcpy(value,memory+at,size);}return 0;
}
static void put32(unsigned at,uint32_t value){memcpy(memory+at,&value,4);}
static int interrupt(x86emu_t *e,u8 vector,unsigned type)
{
    (void)type;
    if(vector==0x16){assert(e->x86.R_AH==1);e->x86.R_EFLG|=0x40;return 1;}
    if(vector==0x10){
        if(e->x86.R_AX==3)e->x86.R_AX=0xdead;
        else {assert(e->x86.R_AX==0x0e31 && e->x86.R_BX==0x00f0);assert(e->x86.R_SS_BASE+e->x86.R_SP>0x5fa00);}
        return 1;
    }
    assert(vector==0xfe && e->x86.R_CS==0x2000);
    unsigned at=e->x86.R_IP-2;
    if(at==symbols[8]){refused++;x86emu_stop(e);return 1;}
    if(at==symbols[1]){
        e->x86.R_EFLG&=~1u;e->x86.R_EAX=5;
        memory[0x20000+symbols[4]]=finds++ ? 0 : 16;
        put32(0x20000+symbols[5],sizeof(kernel));
    }else if(at==symbols[2])put32(0x20000+symbols[6],sizeof(kernel));
    else {assert(at==symbols[3] && reads<sizeof(kernel));e->x86.R_AL=kernel[reads++];e->x86.R_EFLG&=~1u;}
    return 1;
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);static unsigned char loader[24576];
    assert(fread(loader,1,sizeof(loader),f)==sizeof(loader));
    assert(fread(symbols,2,9,f)==9 && fgetc(f)==EOF);assert(!fclose(f));
    for(unsigned i=0;i<sizeof(kernel);i++)kernel[i]=(unsigned char)(i*29u+7u);
    /* K2043's realentry prefix uses the incoming stack before its CLI/SS.
     * Execute those actual pushes/BIOS call before the synthetic sink. */
    static const unsigned char prefix[]={0x50,0x53,0x9c,0xb8,0x31,0x0e,0xbb,0xf0,0,
        0xcd,0x10,0x9d,0x5b,0x58,0xba,0xe9,0,0xb0,0x44,0xee};
    memcpy(kernel,prefix,sizeof(prefix));
    for(unsigned test=0;test<5;test++){
        memset(memory,0,sizeof(memory));memcpy(memory+0x20000,loader,sizeof(loader));
        memset(memory+0x30000,0xa7,0xe000);memcpy(memory+0x5e2,"CONFIG",6);
        for(unsigned i=1;i<=3;i++)memcpy(memory+0x20000+symbols[i],"\xcd\xfe\xc3",3);
        memcpy(memory+0x20000+symbols[8],"\xcd\xfe",2);
        struct ciuki_boot_info *boot=(void *)(memory+0x20000+symbols[7]);
        boot->boot_drive=0x80;boot->e820_count=1;
        boot->e820[0]=(struct ciuki_e820){.base=test==3 ? 0x40000 : 0,
            .length=test==2 ? 0x30000 : test==4 ? 0x60000 : 0x9f000,.type=test==1 ? 2 : 1,.ext=1};
        x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,0);assert(e);
        for(unsigned i=0;i<6;i++){unsigned s=i==R_CS_INDEX || i==R_DS_INDEX || i==R_ES_INDEX ? 0x2000 : 0;
            e->x86.seg[i].sel=(u16)s;e->x86.seg[i].base=s*16;e->x86.seg[i].limit=0xffff;e->x86.seg[i].acc=i==R_CS_INDEX ? 0x9b : 0x93;}
        e->x86.R_EIP=symbols[0];e->x86.R_SP=0x7c00;e->x86.R_EFLG=0x202;e->max_instr=3000000;
        finds=reads=entered=refused=0;
        x86emu_set_memio_handler(e,memio);x86emu_set_intr_handler(e,interrupt);x86emu_run(e,X86EMU_RUN_MAX_INSTR);
        if(test)assert(refused==1 && !entered && !reads);else assert(entered==1 && !refused);
        x86emu_done(e);
    }
    puts("PASS physical DOS loader: 70001-byte kernel crosses segment boundary, exact relocation to 0060:0, real-mode entry, BIOS disk BL and startup BH, BIOS AX clobber, E820 reservations, loader scratch and stale CONFIG guard");return 0;
}
