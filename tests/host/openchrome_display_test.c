/* Exercise private, original IGA routines without a synthetic RandR server.
 * Only transport/VGA-server hooks are modeled. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "via_driver.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include CHROME_DISPLAY_SOURCE
static ScrnInfoRec scrn;
static DisplayModeRec current_mode={.HDisplay=640};
static VIARec via;
static vgaHWRec vga;
static DevUnion privates[2];
static unsigned char cr[256], sr[256];
static uint32_t mmio[0x10000/4];
static unsigned mmio_writes, reg_writes, protects, unprotects, saves, restores;
int vgaHWPrivateIndex;
int vgaHWGetIndex(void) { return vgaHWPrivateIndex; }
int xf86CrtcConfigPrivateIndex=1;
void xf86DrvMsg(int i, MessageType t, const char *f, ...) { (void)i;(void)t;(void)f; }
void xf86PrintModeline(int i,DisplayModePtr m) { (void)i;(void)m; }
void ErrorF(const char *f, ...) { (void)f; }
static CARD8 read_cr(vgaHWPtr p,CARD8 i) { assert(p==&vga);return cr[i]; }
static CARD8 read_sr(vgaHWPtr p,CARD8 i) { assert(p==&vga);return sr[i]; }
static void write_cr(vgaHWPtr p,CARD8 i,CARD8 v) { assert(p==&vga);cr[i]=v;reg_writes++; }
static void write_sr(vgaHWPtr p,CARD8 i,CARD8 v) { assert(p==&vga);sr[i]=v;reg_writes++; }
void vgaHWProtect(ScrnInfoPtr p,Bool protect) { assert(p==&scrn); if(protect)protects++;else unprotects++; }
void vgaHWSave(ScrnInfoPtr p,vgaRegPtr r,int flags)
{ assert(p==&scrn && r==&vga.SavedReg && flags==VGA_SR_ALL);saves++; }
void vgaHWRestore(ScrnInfoPtr p,vgaRegPtr r,int flags)
{ assert(p==&scrn && r==&vga.SavedReg && flags==VGA_SR_ALL);restores++; }
CARD32 xddx_mmio_read(const void *base,unsigned long offset,unsigned width)
{ assert(base==mmio && width==32 && offset<sizeof(mmio) && !(offset&3));return mmio[offset/4]; }
void xddx_mmio_write(void *base,unsigned long offset,unsigned width,CARD32 value)
{ assert(base==mmio && width==32 && offset<sizeof(mmio) && !(offset&3));mmio[offset/4]=value;mmio_writes++; }
static void initialize(int chip)
{
    memset(&via,0,sizeof(via));memset(&vga,0,sizeof(vga));memset(&scrn,0,sizeof(scrn));
    memset(cr,0,sizeof(cr));memset(sr,0,sizeof(sr));memset(mmio,0,sizeof(mmio));
    mmio_writes=reg_writes=protects=unprotects=saves=restores=0;
    scrn.privates=privates;privates[0].ptr=&vga;scrn.driverPrivate=&via;
    vga.readCrtc=read_cr;vga.writeCrtc=write_cr;vga.readSeq=read_sr;vga.writeSeq=write_sr;
    via.Chipset=chip;via.MapBase=(unsigned char *)mmio;
    scrn.bitsPerPixel=32;scrn.displayWidth=640;scrn.currentMode=&current_mode;
}
static void dpms_cursor(int chip)
{
    initialize(chip);xf86CrtcRec a={.scrn=&scrn},b={.scrn=&scrn};
    for(int mode=0;mode<4;mode++) {
        cr[0x36]=0xcf;cr[0x6b]=0xfb;
        iga1_crtc_dpms(&a,mode);iga2_crtc_dpms(&b,mode);
        assert(cr[0x36]==(0xcf | (mode<<4)));
        assert(cr[0x6b]==(mode?0xff:0xfb));
    }
    unsigned before=reg_writes;iga1_crtc_dpms(&a,99);iga2_crtc_dpms(&b,99);assert(reg_writes==before);
    /* Literal offsets distinguish the old shared cursor from newer IGA1. */
    unsigned control=chip==VIA_CLE266 ? 0x260 : 0x2f0;
    unsigned position=chip==VIA_CLE266 ? 0x208 : 0x2f8;
    unsigned center=chip==VIA_CLE266 ? 0x20c : 0x2fc;
    mmio[control/4]=0x12345678;
    iga1_crtc_show_cursor(&a);assert(mmio[control/4]==0x12345679);
    iga1_crtc_hide_cursor(&a);assert(mmio[control/4]==0x12345678);
    iga1_crtc_set_cursor_position(&a,123,45);assert(mmio[position/4]==0x007b002d && mmio[center/4]==0);
    iga1_crtc_set_cursor_position(&a,-7,-5);assert(mmio[position/4]==0 && mmio[center/4]==0x00060004);
    mmio[0x260/4]=0x87654320;
    iga2_crtc_show_cursor(&b);assert(mmio[0x260/4]==0x87654321);
    iga2_crtc_hide_cursor(&b);assert(mmio[0x260/4]==0x87654320);
    iga2_crtc_set_cursor_position(&b,9,11);assert(mmio[0x208/4]==0x0009000b && mmio[0x20c/4]==0);
    iga2_crtc_set_cursor_position(&b,-3,-9);assert(mmio[0x208/4]==0 && mmio[0x20c/4]==0x00020008);
}
static void timing(void)
{
    initialize(VIA_CLE266);
    DisplayModeRec mode={.CrtcHDisplay=640,.CrtcHSyncStart=656,.CrtcHSyncEnd=752,
        .CrtcHTotal=800,.CrtcHBlankStart=640,.CrtcHBlankEnd=800,
        .CrtcVDisplay=480,.CrtcVSyncStart=490,.CrtcVSyncEnd=492,
        .CrtcVTotal=525,.CrtcVBlankStart=480,.CrtcVBlankEnd=525};
    viaIGA1SetDisplayRegister(&scrn,&mode);
    assert(cr[0]==0x5f && cr[1]==0x4f && cr[2]==0x50 && cr[4]==0x52);
    assert(cr[0x12]==0xdf && cr[0x10]==0xea && (cr[0x11]&15)==11);
    assert(cr[0x13]==0x40 && sr[0x1c]==0xa0); /* pitch and fetch at 32 bpp */
    viaIGA2SetDisplayRegister(&scrn,&mode);
    assert(cr[0x50]==0x1f && cr[0x51]==0x7f); /* 799 and 639, low bytes */
}
static void save_restore(int chip)
{
    initialize(chip);
    for(unsigned i=0;i<256;i++){cr[i]=(unsigned char)(i*3+7);sr[i]=(unsigned char)(i*5+11);}
    viaIGA1Save(&scrn);assert(saves==1 && protects==1 && unprotects==1);
    assert(via.SavedReg.SR[0x15]==0x74 && via.SavedReg.CR[0x34]==0xa3);
    sr[0x15]=cr[0x34]=0;
    viaIGA1Restore(&scrn);assert(restores==1 && protects==2 && unprotects==2);
    assert(sr[0x15]==0x74 && cr[0x34]==0xa3);
    viaIGA2Save(&scrn);assert(saves==2);
    CARD8 old=cr[0x50];cr[0x50]=0;
    viaIGA2Restore(&scrn);assert(cr[0x50]==old && restores==2 && protects==4 && unprotects==4);
}
int main(void)
{
    dpms_cursor(VIA_CLE266);dpms_cursor(VIA_CX700);timing();
    save_restore(VIA_CLE266);save_restore(VIA_CX700);
    puts("OpenChrome upstream IGA1/IGA2: timing fields, DPMS, cursor, extended save/restore PASS");
    return 0;
}
