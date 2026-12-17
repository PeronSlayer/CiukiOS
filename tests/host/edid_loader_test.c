/* Execute the assembled real-mode routines with only INT 10h faked.
 * This is host instruction evidence, not a firmware boot.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <x86emu.h>
#include <ciuki/boot_info.h>
#include <ciuki/indexed_palette.h>
#include "vmvbe_fixture.h"
#include "../../src/kernel/core/vbe_firmware.c" /* fx-vbefull: the kernel's reader of the loader's capture */
/* fx-vbefull: the loader's VBE capture lies at 3E000h..4603Fh. */
static unsigned char memory[0x50000];
#define CAPTURE 0x3e000u
static uint8_t returned[256][256]; /* the fake firmware's last ModeInfoBlock per mode number */
static const char revision_text[]="Rev\x07 2.1";
static unsigned attempts[4][4],caps[4],selected,scenario;
static unsigned returned_cf;
static unsigned mode_queries[256],text_sets,linear_sets;
static unsigned active_mode;
static char serial_text[16385];
static unsigned serial_bytes;
static uint8_t base_edid[128],extension[128];
static unsigned memio(x86emu_t *e,u32 address,u32 *value,unsigned type)
{
    (void)e;
    unsigned bytes=(type&255)==X86EMU_MEMIO_32 ? 4 : (type&255)==X86EMU_MEMIO_16 ? 2 : 1;
    unsigned kind=type&~255u;
    if (kind==X86EMU_MEMIO_I) { assert(address==0x3fd); *value=0x20; return 0; }
    if (kind==X86EMU_MEMIO_O) {
        assert(address==0x3f8 && bytes==1 && serial_bytes<sizeof(serial_text)-1);
        serial_text[serial_bytes++]=(char)*value; serial_text[serial_bytes]=0; return 0;
    }
    assert(kind==X86EMU_MEMIO_R || kind==X86EMU_MEMIO_W || kind==X86EMU_MEMIO_X);
    assert(address<=sizeof(memory)-bytes);
    if (kind==X86EMU_MEMIO_W) memcpy(memory+address,value,bytes);
    else { *value=0;memcpy(value,memory+address,bytes); }
    return 0;
}
static void checksum(uint8_t *e)
{ unsigned sum=0;for (unsigned i=0;i<127;i++) sum+=e[i];e[127]=(uint8_t)-sum; }
static int intr(x86emu_t *e,u8 number,unsigned type)
{
    (void)type;assert(number==0x10);
    unsigned ax=e->x86.R_AX,bx=e->x86.R_BX,port=e->x86.R_CX,block=e->x86.R_DX;
    unsigned address=e->x86.R_ES_BASE+e->x86.R_DI;
    assert(address<sizeof(memory)-128);
    if (scenario>=22) {
        e->x86.R_AX=0x004f;
        if (ax==0x4f00) {
            uint8_t *p=memory+address;
            memset(p,0,512);memcpy(p,"VESA",4);
            p[5]=(scenario==23 || scenario==27) ? 3 : 2;
            p[16]=0;p[17]=0x30;p[18]=0;p[19]=2; /* 32 MiB */
            p[20]=scenario==26 ? 4 : 3;
            p[6]=0;p[7]=8;p[8]=0;p[9]=0x30;
            strcpy((char *)memory+0x30800,scenario==24 ? "Other VESA BIOS" :
                   scenario==25 ? "VirtualBox VESA BIOS!" : "VirtualBox VESA BIOS");
        } else if (ax==0x4f01) {
            assert(port>=0x100 && port<0x200);
            unsigned q=++mode_queries[port-0x100];
            vbox_mode_info(port,memory+address);
            if (scenario==30) e->x86.R_AX=0x014f;
            if (port==0x144 && scenario==32) memory[address+24]=0;
            if (port==0x144 && q>=3 && scenario==33) memory[address+18]^=1;
            if (port==0x144 && q>=3 && scenario==34) memory[address+32]=8; /* overlapping masks */
            memcpy(returned[port-0x100],memory+address,256);
        } else if (ax==0x4f02) {
            assert(bx&0x4000);linear_sets++;active_mode=bx&0x3fff;
            if (scenario==29 && active_mode==0x144) e->x86.R_AX=0x014f;
            const uint8_t *m=returned[active_mode-0x100];
            if ((scenario==36 && m[25]>16) || (scenario==37 && m[25]>8) ||
                (scenario==38 && (m[18]|(unsigned)m[19]<<8)==1024) ||
                (scenario==39 && (m[18]|(unsigned)m[19]<<8)>=800)) e->x86.R_AX=0x014f;
        } else if (ax==0x4f03) {
            e->x86.R_BX=active_mode | (scenario==23 ? 0x4000 : 0);
            if (scenario==28) e->x86.R_BX=0x4145;
            if (scenario==31) e->x86.R_AX=0x014f;
        } else if (ax==0x4f09) {
            assert(!bx && port==256 && !block);
            if (scenario==35) e->x86.R_AX=0x014f;
        } else if (ax==3) text_sets++;
        else if (ax==0x4f15 || ax==0x4f11) e->x86.R_AX=0x014f;
        else assert((ax&0xff00)==0x0e00);
        return 1;
    }
    if (scenario>=16) {
        e->x86.R_AX=0x004f;
        if (ax==0x4f00) {
            uint8_t *p=memory+address;
            memset(p,0,512);memcpy(p,"VESA",4);
            p[5]=scenario==21 ? 1 : 3;p[4]=scenario==21 ? 2 : 0;
            p[16]=0x00;p[17]=0x30; /* mode list at 3000:0000 */
            p[18]=64;
            p[30]=0x00;p[31]=0x09;p[32]=0x00;p[33]=0x30; /* OemProductRevPtr 3000:0900 */
            memcpy(memory+0x30900,revision_text,sizeof(revision_text));
        } else if (ax==0x4f01) {
            assert(port>=0x100 && port<0x200);mode_queries[port-0x100]++;
            uint8_t *p=memory+address;memset(p,0,256);
            p[0]=0x1b;p[2]=7;p[4]=16;p[6]=64;p[9]=0xa0;
            p[16]=0x20;p[17]=3;p[18]=0x20;p[19]=3;p[20]=0x58;p[21]=2;
            p[24]=1;p[25]=8;p[27]=4;
            if (scenario==18 || port==0x102) p[2]=3; /* reject in both passes */
            if (scenario==17 && port==0x103) {
                p[0]|=0x80;p[43]=0xe0;p[50]=0x20;p[51]=3;
            }
            if (scenario==20 && port==0x103) e->x86.R_AX=0x014f;
            /* fx-vbefull: fields the 12-byte table entry never carried, and
             * the reserved tail, differ per mode: the capture must be the
             * whole block of the right mode. */
            p[1]=(uint8_t)(0x04|((port&1) ? 0x10 : 0)); /* D10 triple buffering, D12 dual start */
            p[29]=p[52]=p[53]=(uint8_t)(port&7);
            uint32_t clock=100000000u+port;memcpy(p+62,&clock,4);
            for (unsigned i=66;i<256;i++) p[i]=(uint8_t)(port+i);
            memcpy(returned[port-0x100],p,256);
        } else if (ax==0x4f02) {
            assert(bx&0x4000);linear_sets++;e->x86.R_AX=0x014f;
        } else if (ax==3) text_sets++;
        else if (ax==0x4f15 || ax==0x4f11) e->x86.R_AX=0x014f;
        else assert((ax&0xff00)==0x0e00); /* rejection print */
        return 1;
    }
    if (ax==0x4f09) {
        assert(!bx && port==256 && !block);
        uint8_t expected[1024];ciuki_indexed_palette(expected);
        assert(!memcmp(memory+address,expected,1024));
        e->x86.R_AX=scenario==7 ? 0x014f : 0x004f;
    } else if (ax==0x4f11) {
        assert(bx==1 && !port && !block);
        uint16_t w=scenario==5 ? 1600 : 65535,h=1200;
        memcpy(memory+address,&w,2);memcpy(memory+address+2,&h,2);
        e->x86.R_AX=0x004f;
    } else {
        assert(ax==0x4f15 && port<4 && block<4);
        if (!(bx&255)) {
            assert(!address);caps[port]++;
            e->x86.R_AX=0x014f; /* capabilities fail, reads still work */
        } else {
            assert((bx&255)==1);
            unsigned n=++attempts[port][block];
            e->x86.R_AX=0x014f;
            if (port==selected && scenario!=0) {
                if (!block) {
                    memcpy(memory+address,base_edid,128);e->x86.R_AX=0x004f;
                    if (scenario==2 && n==1) { memory[address]=1;memory[address+127]--; }
                    if (scenario==2 && n==2) memory[address+127]^=1;
                } else if ((scenario==2 && block==1 && n>=2) || scenario==3) {
                    memcpy(memory+address,extension,128);e->x86.R_AX=0x004f;
                }
            }
        }
    }
    /* Firmware is allowed to clobber these; the loader must restore them. */
    x86emu_set_seg_register(e,e->x86.R_DS_SEL,0xbeef);
    x86emu_set_seg_register(e,e->x86.R_ES_SEL,0xcafe);
    x86emu_set_seg_register(e,e->x86.R_FS_SEL,0xaaaa);
    x86emu_set_seg_register(e,e->x86.R_GS_SEL,0xbbbb);
    e->x86.R_BP=0xdead;
    return 1;
}
static unsigned word(const uint8_t *p) { return p[0]|(unsigned)p[1]<<8; }
static void run(unsigned address);
static void execute(const uint8_t *loader,unsigned address)
{
    memcpy(memory+0x20000,loader,24576);
    run(address);
}
/* Run a routine on the image and data already in memory. */
static void run(unsigned address)
{
    memset(attempts,0,sizeof(attempts));memset(caps,0,sizeof(caps));
    memory[0x27000]=0xf4;memory[0x7bfe]=0;memory[0x7bff]=0x70;
    x86emu_t *e=x86emu_new(X86EMU_PERM_RWX,X86EMU_PERM_RW);assert(e);
    x86emu_set_memio_handler(e,memio);x86emu_set_intr_handler(e,intr);
    x86emu_set_seg_register(e,e->x86.R_CS_SEL,0x2000);
    x86emu_set_seg_register(e,e->x86.R_DS_SEL,0x2000);
    x86emu_set_seg_register(e,e->x86.R_ES_SEL,0x2000);
    e->x86.R_SP=0x7bfe;e->x86.R_IP=address;e->max_instr=2000000;
    (void)x86emu_run(e,X86EMU_RUN_MAX_INSTR);
    assert(e->x86.R_IP==0x7001 && e->x86.R_SP==0x7c00);
    assert(e->x86.R_DS==0x2000 && e->x86.R_ES==0x2000 && !e->x86.R_GS);
    assert(e->x86.R_FS==(scenario>=16 && scenario!=21 ? 0x3000 : 0)); /* video_select owns the list segment */
    returned_cf=e->x86.R_FLG&1;
    x86emu_done(e);
}
int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IOLBF,0);assert(argc==2);
    FILE *f=fopen(argv[1],"rb");assert(f);
    uint8_t loader[24640];size_t loader_bytes=fread(loader,1,sizeof(loader),f);
    assert(loader_bytes>=24602 && loader_bytes<sizeof(loader));fclose(f);
    unsigned read=word(loader+24576),panel=word(loader+24578),info=word(loader+24580);
    unsigned palette=word(loader+24582);
    unsigned validate=word(loader+24584),copy=word(loader+24586),buffer=word(loader+24588);
    unsigned windowed=word(loader+24590),candidate=word(loader+24592);
    unsigned select=word(loader+24594);
    unsigned preferred=word(loader+24596),crc=word(loader+24598),scratch=word(loader+24600);
    /* The DOS inventory accepts a banked tuple even when it cannot serve
     * the desktop. Exercise it independently of mode_validate. */
    memset(memory,0,sizeof(memory));memcpy(memory+0x20000,loader,24576);
    struct ciuki_boot_info *inventory=(void *)(memory+0x20000+info);
    inventory->vbe_ctrl[5]=3;inventory->vbe_ctrl[18]=64;
    uint8_t *mode=memory+0x20000+buffer;
    mode[0]=0x19;mode[24]=1;mode[25]=8;mode[27]=4;
    uint16_t w=640,h=480,pitch=672,id=0x160;
    memcpy(mode+18,&w,2);memcpy(mode+20,&h,2);memcpy(mode+16,&pitch,2);
    memcpy(memory+0x20000+candidate,&id,2);run(copy);
    assert(inventory->display.mode_count==1 && inventory->display.modes[0].id==0x160 &&
           inventory->display.modes[0].pitch==672 && !inventory->display.modes[0].linear);
    assert(!inventory->display.modes[0].green_size); /* indexed: no mask */
    /* fx-vbefull: the entry's complete ModeInfoBlock is kept beside it. */
    assert(!memcmp(memory+CAPTURE,mode,256));
    assert(vbe_capture_block_matches(&inventory->display.modes[0],0x300,memory+CAPTURE));
    puts("PASS fx-dosvideo assembled loader: banked-only indexed mode retained independently of desktop validation, exact BIOS ID and padded pitch");
    /* fx-hlplay round 5: a direct-colour entry records its green mask size:
     * LinGreenMaskSize (56) for an LFB mode of VBE 3.0, GreenMaskSize (33)
     * for VBE 2.0 or a banked mode. 1:5:5:5 and 5:6:5 16-bit modes. */
    static const struct { uint16_t vbe, attributes; uint8_t banked, linear, want; } greens[]={
        {0x300,0x99,6,5,5},{0x300,0x19,5,6,5},{0x200,0x99,5,6,5},{0x300,0x99,5,6,6},{0x200,0x19,6,0,6}};
    for (unsigned g=0;g<sizeof(greens)/sizeof(greens[0]);g++) {
        memset(memory,0,sizeof(memory));memcpy(memory+0x20000,loader,24576);
        inventory=(void *)(memory+0x20000+info);
        inventory->vbe_ctrl[4]=(uint8_t)greens[g].vbe;inventory->vbe_ctrl[5]=(uint8_t)(greens[g].vbe>>8);
        inventory->vbe_ctrl[18]=64;
        mode=memory+0x20000+buffer;
        memcpy(mode,&greens[g].attributes,2);mode[24]=1;mode[25]=16;mode[27]=6;
        uint16_t lw=640,lh=480,lp=1280,lid=(uint16_t)(0x110+g);uint32_t base=0xe0000000u;
        memcpy(mode+18,&lw,2);memcpy(mode+20,&lh,2);memcpy(mode+16,&lp,2);memcpy(mode+50,&lp,2);memcpy(mode+40,&base,4);
        mode[33]=greens[g].banked;mode[56]=greens[g].linear;
        memcpy(memory+0x20000+candidate,&lid,2);run(copy);
        assert(inventory->display.mode_count==1 && inventory->display.modes[0].id==lid &&
               inventory->display.modes[0].green_size==greens[g].want);
        /* fx-vbefull: the captured block is the entry's own, green mask
         * included; a block whose mask field differs is not. */
        assert(!memcmp(memory+CAPTURE,mode,256));
        assert(vbe_capture_block_matches(&inventory->display.modes[0],greens[g].vbe,memory+CAPTURE));
        unsigned field=greens[g].vbe>=0x300 && (greens[g].attributes&0x80) ? 56 : 33;
        memory[CAPTURE+field]^=3;
        assert(!vbe_capture_block_matches(&inventory->display.modes[0],greens[g].vbe,memory+CAPTURE));
    }
    puts("PASS fx-hlplay assembled loader: direct-colour inventory entries carry the green mask size (VBE 3.0 linear or banked/VBE 2.0 field)");
    memset(base_edid+1,255,6);base_edid[8]=0x4c;base_edid[9]=0x2d;
    base_edid[18]=1;base_edid[19]=4;
    extension[0]=2;extension[1]=3;checksum(extension);
    for (scenario=0;scenario<4;scenario++) {
        selected=scenario==2 ? 1 : scenario==3 ? 3 : 0;
        base_edid[126]=scenario==2 ? 2 : scenario==3 ? 255 : 0;checksum(base_edid);
        memset(memory,0,sizeof(memory));execute(loader,read);
        struct ciuki_boot_info *b=(void *)(memory+0x20000+info);
        if (!scenario) {
            assert(!(b->flags&CBI_F_EDID_VALID) && !b->edid_blocks);
            for (unsigned p=0;p<4;p++) assert(caps[p]==1 && attempts[p][0]==3);
            for (unsigned i=0;i<128;i++) assert(!b->edid[i]);
        } else {
            assert((b->flags&CBI_F_EDID_VALID) && b->edid_port==selected);
            assert(!memcmp(b->edid,base_edid,128));
            assert(b->edid_blocks==(scenario==2 ? 2u : scenario==3 ? 4u : 1u));
            if (scenario==2) assert(attempts[1][0]==3 && attempts[1][1]==2 && attempts[1][2]==3);
            if (scenario==3) assert(attempts[3][3]==1);
        }
    }
    for (scenario=4;scenario<=5;scenario++) {
        memset(memory,0,sizeof(memory));execute(loader,panel);
        struct ciuki_boot_info *b=(void *)(memory+0x20000+info);
        assert(b->panel_width==(scenario==5 ? 1600 : 0));
        assert(b->panel_source==(scenario==5 ? CBI_PANEL_VBE : 0));
    }
    for (scenario=6;scenario<=7;scenario++) {
        memset(memory,0,sizeof(memory));execute(loader,palette);
        assert(returned_cf==(scenario==7));
    }
    /* fx-vesaddx: mode validation and inventory export for an adapter
     * without a linear frame buffer. The linear rule is unchanged. */
    for (scenario=8;scenario<16;scenario++) {
        memset(memory,0,sizeof(memory));
        memcpy(memory+0x20000,loader,24576);
        struct ciuki_boot_info *b=(void *)(memory+0x20000+info);
        uint8_t *m=memory+0x20000+buffer;
        b->vbe_ctrl[4]=0;b->vbe_ctrl[5]=scenario==15 ? 3 : 2;b->vbe_ctrl[18]=16; /* 1 MiB */
        bool lfb=scenario==8;
        m[0]=(uint8_t)(0x1b|(lfb ? 0x80 : 0));m[2]=7;m[4]=64;m[6]=64;m[8]=0;m[9]=0xa0;
        m[16]=0x20;m[17]=3;m[18]=0x20;m[19]=3;m[20]=0x58;m[21]=2;m[24]=1;m[25]=8;m[27]=4; /* 800x600x8 */
        if (lfb) m[43]=0xe0;
        if (scenario==10) m[0]|=0x40;      /* no VGA-compatible window */
        if (scenario==11) m[9]=0xb0;       /* window A elsewhere */
        if (scenario==12) m[2]=3;          /* window A not writable */
        if (scenario==13) m[4]=0;          /* no granularity */
        if (scenario==14) { m[25]=16;m[27]=6;m[16]=0x40;m[17]=6;m[31]=5;m[32]=11;m[33]=6;m[34]=5;m[35]=5; b->vbe_ctrl[18]=32; }
        if (scenario==15) { m[50]=0;m[51]=0; } /* VBE 3.0: the windowed pitch at offset 16 counts */
        /* The linear rule first: only the LFB mode passes. */
        memory[0x20000+windowed]=0;run(validate);
        assert(returned_cf==(lfb ? 0u : 1u));
        memory[0x20000+windowed]=1;run(validate);
        bool good=scenario==9 || scenario==14 || scenario==15 || scenario==8;
        assert(returned_cf==(good ? 0u : 1u));
        if (!good || scenario==8) continue;
        /* The mapped ISA aperture is 64 KiB, even on a malformed BIOS. */
        m[6]=128;run(validate);assert(returned_cf);m[6]=64;
        memory[0x20000+candidate]=0x03;memory[0x20000+candidate+1]=0x01;
        run(copy);
        assert(b->display.mode_count==1 && b->display.modes[0].id==0x103 && b->display.modes[0].width==800 &&
            b->display.modes[0].height==600 && b->display.modes[0].bpp==(scenario==14 ? 16 : 8) &&
            b->display.modes[0].pitch==(scenario==14 ? 1600 : 800) && b->display.modes[0].linear==0);
    }
    /* Execute video_select as a whole, including both inventory loops,
     * mode-query failures, deduplication, capacity and the text return. */
    for (scenario=16;scenario<=21;scenario++) {
        memset(memory,0,sizeof(memory));memcpy(memory+0x20000,loader,24576);
        memset(mode_queries,0,sizeof(mode_queries));text_sets=linear_sets=0;
        unsigned count=scenario==19 ? 256 : 4;
        for (unsigned i=0;i<count;i++) {
            unsigned id=scenario==19 ? 0x100+i : i==3 ? 0x101 : 0x101+i;
            memory[0x30000+i*2]=(uint8_t)id;memory[0x30001+i*2]=(uint8_t)(id>>8);
        }
        memory[0x30000+count*2]=memory[0x30001+count*2]=0xff;
        run(select);
        struct ciuki_boot_info *b=(void *)(memory+0x20000+info);
        assert(text_sets==1 && (b->flags&CBI_F_TEXT_MODE) && !b->fb_phys && !b->fb_width);
        if (scenario==21) { assert(!b->display.mode_count && !mode_queries[1]);continue; }
        assert((b->flags&CBI_F_VBE_CTRL_VALID) && b->display.vbe_version==0x300);
        if (scenario==17) {
            assert(linear_sets==1 && b->display.mode_count==3 && b->display.modes[2].id==0x103 && b->display.modes[2].linear);
            assert(mode_queries[1]==2 && mode_queries[2]==1 && mode_queries[3]==2);
        } else {
            assert(!linear_sets);
            unsigned expected=scenario==19 ? CBI_DISPLAY_MAX : scenario==20 ? 2 : 3;
            assert(b->display.mode_count==expected);
            for (unsigned i=0;i<expected;i++) assert(!b->display.modes[i].linear && b->display.modes[i].pitch==800);
            assert(mode_queries[1]==(scenario==19 ? 2u : 4u) && mode_queries[2]==2 && mode_queries[3]==2);
            if (scenario==19) assert(b->display.modes[CBI_DISPLAY_MAX-1].id==0x17f); /* DOS keeps 102h even though the desktop rejects its window */
        }
        /* fx-vbefull: every table entry has the firmware's whole block at
         * its index, and the product revision string follows the blocks
         * (printable ASCII, the control character replaced, terminated). */
        for (unsigned i=0;i<b->display.mode_count;i++)
            assert(!memcmp(memory+CAPTURE+256*i,returned[b->display.modes[i].id-0x100],256));
        assert(!strcmp((const char *)memory+CAPTURE+CBI_DISPLAY_MAX*256,"Rev? 2.1"));
        /* The kernel's reader accepts exactly those blocks... */
        assert(vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES)==b->display.mode_count);
        for (unsigned i=0;i<b->display.mode_count;i++) {
            const uint8_t *block=dos_video_firmware_info(b->display.modes[i].id);
            assert(block && !memcmp(block,returned[b->display.modes[i].id-0x100],256));
        }
        assert(!dos_video_firmware_info(0x1ff) && !strcmp(dos_video_firmware_revision(),"Rev? 2.1"));
        /* ...and refuses what is not the entry's own block: another mode's
         * geometry, a pitch or a linear flag that differs, a short extent,
         * a boot without a VBE controller block. */
        if (scenario==16) {
            uint8_t *first=memory+CAPTURE,keep[256];memcpy(keep,first,256);
            first[18]^=1;
            assert(vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES)==b->display.mode_count-1);
            assert(!dos_video_firmware_info(b->display.modes[0].id) && dos_video_firmware_info(b->display.modes[1].id));
            memcpy(first,keep,256);first[16]^=4;
            assert(vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES)==b->display.mode_count-1);
            memcpy(first,keep,256);first[0]|=0x80;first[43]=0xe0;
            assert(vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES)==b->display.mode_count-1);
            memcpy(first,keep,256);
            assert(!vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES-1) && !dos_video_firmware_info(b->display.modes[1].id));
            assert(!dos_video_firmware_revision());
            uint32_t flags=b->flags;b->flags&=~CBI_F_VBE_CTRL_VALID;
            assert(!vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES));
            b->flags=flags;
            /* Scratch of a loader without the capture (never written). */
            static uint8_t stale[VBE_CAPTURE_BYTES];
            assert(!vbe_firmware_capture(b,stale,VBE_CAPTURE_BYTES) && !dos_video_firmware_revision());
            memory[CAPTURE+CBI_DISPLAY_MAX*256+3]=7; /* not the loader's sanitised string */
            assert(vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES)==b->display.mode_count &&
                   !strcmp(dos_video_firmware_revision(),""));
        }
    }
    puts("PASS fx-vbefull assembled loader: the firmware's complete ModeInfoBlock of every display-table entry (128 at capacity) and the product revision string captured; the kernel reader accepts them and refuses a foreign block (geometry, pitch, linear flag, green mask), a short extent and unwritten scratch");
    puts("PASS assembled loader: DDC/panel/palette, windowed validation/export; complete video_select linear/second-pass loops, duplicates, rejected/failed queries, table capacity, text return and VBE 1.2 refusal");
    assert(sizeof(vbox_modes)/sizeof(vbox_modes[0])==36);
    for (scenario=22;scenario<=39;scenario++) for (unsigned policy=0;policy<3;policy++) {
        memset(memory,0,sizeof(memory));memcpy(memory+0x20000,loader,24576);
        /* Profile parsing left arbitrary scratch; video must initialize it. */
        memset(memory+0x20000+scratch,0xa5,160);
        memset(mode_queries,0,sizeof(mode_queries));text_sets=linear_sets=serial_bytes=0;serial_text[0]=0;
        struct ciuki_boot_info *b=(void *)(memory+0x20000+info);
        b->uart_base=0x3f8;
        if (policy==1) vbox_put16(memory+0x20000+preferred,0x143);
        if (policy==2) b->flags|=CBI_F_SAFE_MODE;
        unsigned count=0;
        for (unsigned i=0;i<36;i++) {
            if (scenario==35 && vbox_modes[i].bpp!=8) continue;
            vbox_put16(memory+0x30000+2*count++,vbox_modes[i].id);
        }
        vbox_put16(memory+0x30000+2*count,0xffff);
        run(select);
        bool text=(scenario>=24 && scenario<=28) || scenario==30 || scenario==31 || scenario==35;
        assert(!!(b->flags&CBI_F_TEXT_MODE)==text && text_sets==(unsigned)text);
        if (!text) {
            unsigned expected=policy==1 ? 0x143 : policy==2 ? 0x142 :
                scenario==29 || scenario==32 || scenario==33 || scenario==34 ? 0x118 : 0x144;
            if (scenario==36) expected=policy==2 ? 0x111 : 0x117;
            if (scenario==37) expected=policy==2 ? 0x101 : 0x105;
            if (scenario==38) expected=policy==2 ? 0x142 : 0x143;
            if (scenario==39) expected=0x142;
            uint8_t expected_info[256];vbox_mode_info(expected,expected_info);
            assert(b->vbe_mode==expected && b->fb_phys==0xe0000000u && b->fb_bpp==expected_info[25]);
            assert(b->fb_width==word(expected_info+18) && b->fb_height==word(expected_info+20));
            assert(b->fb_pitch==word(expected_info+16));
            unsigned captured=vbe_firmware_capture(b,memory+CAPTURE,VBE_CAPTURE_BYTES);
            unsigned expected_count=scenario==32 ? 32 : 33;
            if (b->display.mode_count!=expected_count || captured!=expected_count)
                printf("VBox scenario=%u policy=%u modes=%u captured=%u\n",scenario,policy,b->display.mode_count,captured);
            assert(b->display.mode_count==expected_count && captured==expected_count);
        } else assert(!b->fb_phys && !b->fb_width);
        assert(strstr(serial_text,scenario==30 ? "field=00004f01 value=0000014f" :
                      scenario==35 ? "field=00004f09 value=0000014f" : "L:VBE_SKIP field="));
        if (scenario==24 && !policy) assert(strstr(serial_text,"field=00004f03 value=00000144"));
        if (scenario==32 && !policy) assert(strstr(serial_text,"field=00000018 value=00000000"));
        if (scenario==29 && !policy) assert(strstr(serial_text,"field=00004f02 value=0000014f"));
    }
    puts("PASS fx-vmvbe assembled loader: 36 source-derived VirtualBox BIOS modes / 33 packed inventory modes, 32 MiB VRAM, VBE 2/3, D14 exception bounded by OEM/version/revision, named/default/safe ranking, query/set/readback/palette failures, changed geometry/masks and actual serial field/value diagnostics");
    /* The space-saving CRC wrapper runs the production IEEE update. */
    scenario=0;memset(memory,0,sizeof(memory));memcpy(memory+0x20000,loader,loader_bytes);
    memcpy(memory+0x26400,"123456789",9);run(crc);
    uint32_t sum;memcpy(&sum,memory+0x26409,4);assert(sum==0xcbf43926u);
    puts("PASS loader shared CRC-32: 123456789 -> CBF43926");
    return 0;
}
