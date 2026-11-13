/* fx-edid: the actual VM VBE ROM, BIOS entry and pixel presenter.
 * SPDX-License-Identifier: MIT */
static void test_edid_vbe(void)
{
    struct ciuki_boot_info saved_boot=g_boot;
    memset(&g_boot.display,0,sizeof(g_boot.display));
    g_boot.display.tag=CBI_DISPLAY_TAG;g_boot.display.size=sizeof(g_boot.display);
    g_boot.display.mode_count=6;
    const struct ciuki_boot_display_mode modes[]={
        {0x105,1024,768,8,1024,1,0},{0x116,1024,768,15,2048,1,0},
        {0x117,1024,768,16,2048,1,0},{0x118,1024,768,32,4096,1,0},
        {0x11a,1280,1024,16,2560,1,0},{0x160,1366,768,32,5464,1,0}
    };
    memcpy(g_boot.display.modes,modes,sizeof(modes));
    g_boot.panel_width=1024;g_boot.panel_height=768;g_boot.vbe_mode=0x118;
    edid_inventory=true;
    struct dosvm *v;CHECK(!dosvm_create(0,&v));
    CHECK(v->vbe_bytes==3u*1024*1024 && !v->vbe_buffer.used);
    uint8_t info[512];
    struct v86_frame f=vf(0x4f00,0,0,0);f.es=0x2000;
    CHECK(!dosvm_write(v,0x20000,"VBE2",4));
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004f);
    CHECK(!dosvm_read(v,0x20000,info,sizeof(info)) && vm_u16(info+18)==48);
    uint32_t list=vm_far(vm_u32(info+14));unsigned found=0;
    for (unsigned i=0;i<256;i++) {
        uint16_t id;CHECK(!dosvm_read(v,list+2*i,&id,2));
        if (id==0xffff) break;
        if (id>=0x140 && id<=0x143) found|=1u<<(id-0x140);
        CHECK(id!=0x144 && id!=0x145); /* larger than the active panel */
    }
    CHECK(found==15); /* includes every format at the current desktop size */
    uint32_t backing=0;
    for (unsigned i=0;i<4;i++) {
        unsigned id=0x140+i,bpp=modes[i].bpp;
        f=vf(0x4f01,0,id,0);f.es=0x2000;
        CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004f);
        CHECK(!dosvm_read(v,0x20000,info,256));
        CHECK(vm_u16(info+18)==1024 && vm_u16(info+20)==768 && info[25]==bpp);
        CHECK(vm_u16(info+16)==modes[i].pitch && vm_u32(info+40)==DOS_VBE_PHYS);
        if (bpp==15) CHECK(info[31]==5 && info[32]==10 && info[33]==5 && info[37]==1);
        if (bpp==32) CHECK(info[31]==8 && info[32]==16 && info[33]==8 && info[37]==8);
        f=vf(0x4f02,0x4000|id,0,0);
        CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004f && v->vbe_mode==id);
        CHECK(v->vbe_buffer.bytes==3u*1024*1024);
        if (backing) CHECK(backing==v->vbe_buffer.base);else backing=v->vbe_buffer.base;
        uint32_t red=bpp==8 ? 1 : bpp==15 ? 0x7c00 : bpp==16 ? 0xf800 : 0x00ff0000;
        v->vga.dac[1][0]=63;v->vga.dac[1][1]=v->vga.dac[1][2]=0;
        vbe_test_store(v,0,&red,(bpp+7)/8);
        struct ciuki_rect damage;
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,100+i*40,&damage)==1);
        CHECK(vm_u32(frame_buffer)==0xff0000);
        f=vf(0x4f02,id,0,0);CHECK(!dosvm_vbe_bios(v,&f) && !v->vbe_linear);
        f=vf(0x4f05,0,0,47);CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004f);
        uint32_t offset;CHECK(dosvm_vbe_window(v,0xa0000,&offset) && offset==backing+47*65536);
        f=vf(0x4f05,0,0,48);CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014f);
    }
    /* An unlisted id cannot be queried or selected. */
    f=vf(0x4f01,0,0x144,0);f.es=0x2000;
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014f);
    CHECK(!dosvm_destroy(dosvm_key(v),false));
    /* Quake still needs indexed native-size VBE when the physical BIOS
     * exposes that size only in direct colour. Its VM buffer emulates it. */
    g_boot.display.modes[0].bpp=32;g_boot.display.modes[0].pitch=4096;
    CHECK(!dosvm_create(0,&v));
    CHECK(dos_video_mode(0x140) && dos_video_mode(0x140)->bpp==8 && !dos_video_mode(0x140)->firmware_mode);
    f=vf(0x4f02,0x4140,0,0);CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004f);
    CHECK(!dosvm_destroy(dosvm_key(v),false));
    /* Native widths need not be one of the old hard-coded VGA sizes. */
    g_boot.panel_width=1366;g_boot.vbe_mode=0x160;
    CHECK(!dosvm_create(0,&v));f=vf(0x4f01,0,0x143,0);f.es=0x2000;
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004f);
    CHECK(!dosvm_read(v,0x20000,info,256) && vm_u16(info+18)==1366 && info[25]==32);
    CHECK(!dosvm_destroy(dosvm_key(v),false));
    edid_inventory=false;g_boot=saved_boot;
    puts("PASS fx-edid DOS: actual 4F00/01/02 ROM and BIOS, current desktop at 8/15/16/32 bpp, panel filter, lazy sized backing, banks, RGB presentation, 1366-wide native mode");
}
