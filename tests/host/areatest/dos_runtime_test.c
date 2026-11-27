/* Execute the actual COM fixtures, with independent service doubles and
 * adverse return values. This is instruction-flow evidence, not a VM boot.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <x86emu.h>
#include "../../../src/kernel/vm/dosvm_area.h"
static x86emu_memio_handler_t memory;
static unsigned mode, fault, calls, fail_at, exited, exit_code, count, opened, closed, mouse_calls, replies, polls, ticks;
static char records[256], clipboard[32];
static void segment(x86emu_t *e,unsigned index,unsigned value)
{ x86emu_set_seg_register(e,e->x86.seg+index,value); }
static unsigned io(x86emu_t *e,u32 address,u32 *value,unsigned type)
{
    if((type & ~0xffu)==X86EMU_MEMIO_O) {
        assert(address==0xe9 && count+1<sizeof(records));
        records[count++]=(char)*value;records[count]=0;return 0;
    }
    return memory(e,address,value,type);
}
static void string_at(x86emu_t *e,unsigned address,char *out,unsigned cap)
{
    unsigned i=0;
    do { assert(i<cap);out[i]=(char)x86emu_read_byte(e,address+i); } while(out[i++]);
}
static int interrupt(x86emu_t *e,u8 number,unsigned type)
{
    assert(!(type & INTR_TYPE_FAULT));
    unsigned ax=e->x86.R_AX;
    if(number==0x21 && e->x86.R_AH==0x4c) {
        exited=1;exit_code=e->x86.R_AL;x86emu_stop(e);return 1;
    }
    if(mode==1 && number==0x16) {
        assert(!e->x86.R_AH);e->x86.R_AL='g';return 1;
    }
    unsigned fail=++calls==fail_at;
    e->x86.R_FLG &= ~1u;
    if(mode==0) {
        if(number==0x33) {
            if(!ax) {e->x86.R_AX=fail ? 0:0xffff;e->x86.R_BX=fault==1 ? 1:3;}
            else {assert(ax==5 && !e->x86.R_BX);mouse_calls++;e->x86.R_BX=fault==2 ? 0:mouse_calls>2;}
        } else if(number==0x16) {assert(!e->x86.R_AH && replies==2);e->x86.R_AL=27;}
        else {
            assert(number==0x2f && ax>=0x1700 && ax<=0x1708);
            if(ax==0x1700)e->x86.R_AX=fail ? 0x1700:0x0104;
            else if(ax==0x1701) {assert(!opened);e->x86.R_AX=!fail;if(!fail)opened=1;}
            else if(ax==0x1708) {assert(opened);e->x86.R_AX=!fail;if(!fail){opened=0;closed++;}}
            else {
                assert(opened);
                e->x86.R_AX=!fail;
                if(ax==0x1704) {assert(e->x86.R_DX==7);e->x86.R_AX=fail ? 0:fault==3 ? 12:11;e->x86.R_DX=0;}
                if(ax==0x1705 && !fail) {
                    assert(e->x86.R_DX==7);
                    for(unsigned i=0;i<11;i++)x86emu_write_byte(e,e->x86.R_ES_BASE+e->x86.R_BX+i,(fault==4 && !i) ? 'X':clipboard[i]);
                }
                if(ax==0x1702 && !fail)clipboard[0]=0;
                if(ax==0x1703 && !fail) {
                    assert(e->x86.R_DX==7 && !e->x86.R_SI && e->x86.R_CX==11);
                    string_at(e,e->x86.R_ES_BASE+e->x86.R_BX,clipboard,sizeof(clipboard));
                    assert(!strcmp(clipboard,replies ? "DosReply42":"DosReady42"));replies++;
                }
            }
        }
    } else if(mode==1) {
        if(number==0x21) {
            if(ax==0x716c) {
                char name[80];string_at(e,e->x86.R_DS_BASE+e->x86.R_SI,name,sizeof(name));
                assert(!strcmp(name,"D:\\System\\AreaTest\\Long name witness.txt") && e->x86.R_BX==0x40 && !e->x86.R_CX && e->x86.R_DX==1 && !e->x86.R_DI);
                e->x86.R_AX=7;if(!fail)opened=1;
            } else if(e->x86.R_AH==0x3f) {
                assert(opened && e->x86.R_BX==7 && e->x86.R_CX==32);
                const char *text=fault==1 ? "WrongLFN!\n":"AreaLFN42\n";
                for(unsigned i=0;i<10;i++)x86emu_write_byte(e,e->x86.R_DS_BASE+e->x86.R_DX+i,text[i]);
                e->x86.R_AX=fault==2 ? 9:10;
            } else {assert(e->x86.R_AH==0x3e && opened && e->x86.R_BX==7);if(!fail){opened=0;closed++;}}
            if(fail)e->x86.R_FLG|=1;
        } else {
            assert(number==0x2f);
            if(ax==0x1500) {e->x86.R_BX=fail ? 0:1;e->x86.R_CX=17;}
            else if(ax==0x150c)e->x86.R_BX=fail ? 0:0x217;
            else {
                assert(ax==0x1510 && e->x86.R_CX==17);
                unsigned p=e->x86.R_ES_BASE+e->x86.R_BX;
                assert(x86emu_read_byte(e,p)==26 && x86emu_read_byte(e,p+2)==3 && x86emu_read_word(e,p+18)==5);
                unsigned data=x86emu_read_word(e,p+16)*16+x86emu_read_word(e,p+14);
                assert(x86emu_read_byte(e,data)==8);
                x86emu_write_word(e,p+3,fault==3 ? 0x8102:fault==4 ? 0:0x100);
                x86emu_write_dword(e,data+1,fault==5 ? 0:12345);
                if(fail)e->x86.R_FLG|=1;
            }
        }
    } else {
        assert(!fail);
        if(number==0x1a) {assert(!e->x86.R_AH);e->x86.R_DX=ticks++*18;}
        else {
            assert(number==0x16);
            if(!e->x86.R_AH)e->x86.R_AL=ticks ? 'i':'g';
            else {
                if(strstr(records,"AREAIDLE POLL")) {polls++;if(fault==1)e->x86.R_FLG&=~0x40u;else e->x86.R_FLG|=0x40;}
                else if(ticks>=5)e->x86.R_FLG&=~0x40u;
                else e->x86.R_FLG|=0x40;
            }
        }
    }
    return 1;
}
static unsigned execute(const unsigned char *com,unsigned size,unsigned fail,unsigned adverse)
{
    calls=exited=exit_code=count=opened=closed=mouse_calls=replies=polls=ticks=0;fail_at=fail;fault=adverse;
    records[0]=0;strcpy(clipboard,"DosPaste42");
    x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,X86EMU_PERM_RW);assert(e);
    memory=x86emu_set_memio_handler(e,io);x86emu_set_intr_handler(e,interrupt);
    for(unsigned i=0;i<size;i++)x86emu_write_byte(e,0x10100+i,com[i]);
    segment(e,R_CS_INDEX,0x1000);segment(e,R_DS_INDEX,0x1000);segment(e,R_ES_INDEX,0x1000);segment(e,R_SS_INDEX,0x1000);
    e->x86.R_IP=0x100;e->x86.R_SP=0xfffe;e->x86.R_FLG=0x202;e->max_instr=100000;
    x86emu_run(e,X86EMU_RUN_MAX_INSTR);
    if(mode==0 && fault==2) {assert(!exited && !strstr(records,"PASS"));}
    else {
        assert(exited && !opened);
        const char *name=mode==0 ? "AREAIN":mode==1 ? "AREALFN":"AREAIDLE";
        char expected[40];snprintf(expected,sizeof(expected),"%s %s\n",name,(fail || fault) ? "FAIL":"PASS");
        if(exit_code!=!!(fail || fault) || !strstr(records,expected))
            fprintf(stderr,"mode=%u fail_at=%u fault=%u calls=%u exit=%u records=%s\n",mode,fail,fault,calls,exit_code,records);
        assert(exit_code==!!(fail || fault) && strstr(records,expected));
        if(!fail && !fault && !mode)assert(replies==2 && closed==3 && mouse_calls==3);
        if(!fail && !fault && mode==1)assert(closed==1);
        if(!fault && mode==2)assert(polls==256 && strstr(records,"AREAIDLE BEGIN\nAREAIDLE TICK\nAREAIDLE TICK\nAREAIDLE TICK\n"));
    }
    unsigned total=calls;x86emu_done(e);return total;
}
static void observer(void)
{
    struct dosvm_area a={0};
    assert(!dosvm_area_finish(&a,100)); /* old shell waits never suffice */
    dosvm_area_begin(&a,1000);
    dosvm_area_tick(&a,2000,true,false);dosvm_area_tick(&a,3000,false,true);
    assert(!a.background_ticks);
    dosvm_area_tick(&a,3000,false,false);dosvm_area_tick(&a,3001,false,false);
    assert(a.background_ticks==1);
    dosvm_area_tick(&a,3500,false,false);dosvm_area_poll(&a,400);
    assert(!dosvm_area_finish(&a,400)); /* no new idle block */
    dosvm_area_begin(&a,4000);dosvm_area_poll(&a,400);
    assert(!dosvm_area_finish(&a,401)); /* no background progress */
    dosvm_area_begin(&a,5000);dosvm_area_tick(&a,5500,false,false);dosvm_area_tick(&a,6000,false,false);
    dosvm_area_poll(&a,0xffffffffu);dosvm_area_poll(&a,0); /* repeated marker cannot reset baseline */
    assert(dosvm_area_finish(&a,0) && a.idle_delta==1);
    assert(!dosvm_area_finish(&a,1)); /* replay cannot pass */
}
int main(int argc,char **argv)
{
    assert(argc==4);observer();
    for(mode=0;mode<3;mode++) {
        unsigned char com[4096];FILE *f=fopen(argv[mode+1],"rb");assert(f);
        unsigned size=(unsigned)fread(com,1,sizeof(com),f);assert(!ferror(f) && feof(f));fclose(f);
        unsigned total=execute(com,size,0,0);
        /* Mouse/key polls have no failure return. The other services do. */
        if(mode==0)for(unsigned i=1;i<=total;i++)if(i<=10 || (i>=14 && i<=17))execute(com,size,i,0);
        if(mode==1)for(unsigned i=1;i<=total;i++)execute(com,size,i,0);
        for(unsigned i=1;i<=(mode==0 ? 4:mode==1 ? 5:1);i++)execute(com,size,0,i);
    }
    puts("PASS DOS runtime fixtures: instruction flow, service failures, missing input and idle attestation");
    return 0;
}
