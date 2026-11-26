/* fx-vbefull: VBE discovery from a window is the firmware's own answer,
 * captured at boot, and the same bytes as the answer in full screen; the
 * acc-dos-extenders batch (GWPROOF then PMWPROOF, src/probes/vm/
 * dpmi_dosproof.c video()) through INT 31h 0300h on the production DPMI
 * dispatch and VBE model. No title payload.
 * SPDX-License-Identifier: GPL-2.0-only */

/* A VBE 3.0 firmware whose modes differ in everything the loader's 12-byte
 * table entry never carried: ModeAttributes D5 and D8-D12, the image pages
 * and MaxPixelClock. The builder has set D7 from the table already. */
static void vbefull_firmware(const struct dos_video_mode *m,uint8_t *p)
{
    unsigned flags=(vm_u16(p)&0x80u)|0x001Bu;
    uint8_t pages=p[29];
    switch (m->number) {
    case 0x101: flags|=0x0100|0x0400;break;          /* double scan, triple buffering */
    case 0x103: flags|=0x0200|0x1800;pages=0;break;  /* interlace; stereo and dual start promised on one page */
    case 0x105: flags|=0x0020|0x0400;pages=1;break;  /* an 8-bpp mode that is not VGA compatible; two pages */
    case 0x111: break;                               /* a 16-bpp mode the firmware calls VGA compatible */
    default: flags|=0x0020;break;
    }
    vm_w16(p,flags);p[29]=p[52]=p[53]=pages;
    /* A banked-only mode: LinNumberOfImagePages has no buffer to count. */
    if (!(flags&0x80)) p[53]=0;
    vm_w32(p+62,25175000u+1000u*m->number);
}
struct vbefull_expect { uint16_t id,attributes;uint8_t pages;uint32_t base; };
/* Written out, not derived: 4 MiB of VM video memory, the firmware above. */
static const struct vbefull_expect vbefull_expected[]={
    {0x101,0x059B,11,DOS_VBE_PHYS}, /* D8 and D10 kept: twelve pages */
    {0x103,0x029B,0,DOS_VBE_PHYS},  /* D9 kept; D11/D12 need a second page */
    {0x105,0x00BB,1,DOS_VBE_PHYS},  /* D5 from the firmware; D10 needs a third page */
    {0x111,0x009B,5,DOS_VBE_PHYS},  /* D5 clear, as the firmware says */
    {0x112,0x00BB,2,DOS_VBE_PHYS},
    {0x130,0x003B,11,0},            /* banked only: no D7, no PhysBasePtr; pages from BnkNumberOfImagePages */
};
static void vbefull_boot(void)
{
    static const struct ciuki_boot_display_mode modes[]={
        {0x101,640,480,8,640,1,0},{0x103,800,600,8,800,1,0},{0x105,1024,768,8,1024,1,0},
        {0x111,640,480,16,1280,1,6},{0x112,640,480,32,2560,1,8},{0x130,640,480,8,640,0,0}};
    memset(&g_boot.display,0,sizeof(g_boot.display));memset(g_boot.vbe_ctrl,0,sizeof(g_boot.vbe_ctrl));
    g_boot.flags|=CBI_F_VBE_CTRL_VALID;
    g_boot.display.tag=CBI_DISPLAY_TAG;g_boot.display.vbe_version=0x300;g_boot.display.vram_bytes=DOS_VBE_BYTES;
    g_boot.panel_width=1024;g_boot.panel_height=768;g_boot.vbe_mode=0x105;
    memcpy(g_boot.display.modes,modes,sizeof(modes));g_boot.display.mode_count=ARRAY_SIZE(modes);
    memcpy(g_boot.vbe_ctrl,"VESA",4);vm_w16(g_boot.vbe_ctrl+4,0x0300);
    vm_w32(g_boot.vbe_ctrl+10,0x0000000Bu); /* switchable DAC, not VGA compatible, stereo */
    vm_w16(g_boot.vbe_ctrl+18,256);vm_w16(g_boot.vbe_ctrl+20,0x0312);
    strcpy(g_boot.display.oem,"S3 Incorporated. Savage/IX");
    strcpy(g_boot.display.vendor,"S3 Incorporated.");
    strcpy(g_boot.display.product,"VBE 3.0");
    fs_capture=true;fs_capture_revision="Rev 1.1";fs_bios_info_hook=vbefull_firmware;
    edid_inventory=true;fs_vbe_available=true;fs_vbe_passthrough=true;
    fs_direct_available=true;fs_direct_phys=0xE8000000;fs_direct_cache=0;
}
static unsigned vbefull_firmware_calls(void)
{ unsigned n=0;for (unsigned k=0;k<ARRAY_SIZE(fs_bios_calls);k++) n+=fs_bios_calls[k];return n; }
static void vbefull_string(struct dosvm *v,const uint8_t *info,unsigned at,const char *want)
{
    char text[64]={0};
    CHECK((vm_u32(info+at)>>16)==0xF000 && !dosvm_read(v,vm_far(vm_u32(info+at)),text,63) && !strcmp(text,want));
}
/* CIUKI_VM_VBEFULL=modes: the model without the firmware identity checks,
 * so that a run against an earlier kernel source reaches the ModeInfoBlock
 * answers (the first failing check ends a run). */
static bool vbefull_identity=true;
/* The VbeInfoBlock of the physical inventory, in whatever state it is asked. */
static void vbefull_controller(struct dosvm *v,bool full)
{
    uint8_t info[512];memset(info,0xA5,sizeof(info));memcpy(info,"VBE2",4);
    CHECK(!dosvm_write(v,0x20000,info,512));
    (void)dosvideo_call(v,0x4F00,0,0,0);CHECK(!dosvm_read(v,0x20000,info,512));
    CHECK(!memcmp(info,"VESA",4) && vm_u16(info+4)==0x0300 && vm_u32(info+10)==0x0B);
    if (vbefull_identity) {
        CHECK(vm_u16(info+18)==v->vbe_bytes/65536 && vm_u16(info+20)==0x0312);
        vbefull_string(v,info,6,"S3 Incorporated. Savage/IX");vbefull_string(v,info,22,"S3 Incorporated.");
        vbefull_string(v,info,26,"VBE 3.0");vbefull_string(v,info,30,"Rev 1.1");
    }
    uint32_t list=vm_far(vm_u32(info+14));
    for (unsigned n=0;;n++) {
        uint16_t id;CHECK(!dosvm_read(v,list+2*n,&id,2));
        if (full) CHECK(id==(n<ARRAY_SIZE(vbefull_expected) ? vbefull_expected[n].id : 0xFFFF));
        else CHECK(n<10 ? id<=0x13 : id==0xFFFF);
        if (id==0xFFFF) break;
    }
    /* A VBE 1.x caller's 256-byte block: nothing beyond it is written. */
    memset(info,0xA5,sizeof(info));CHECK(!dosvm_write(v,0x20000,info,512));
    (void)dosvideo_call(v,0x4F00,0,0,0);CHECK(!dosvm_read(v,0x20000,info,512));
    CHECK(!memcmp(info,"VESA",4) && info[256]==0xA5 && info[511]==0xA5);
}
static void test_vbefull_model(void)
{
    struct ciuki_boot_info saved=g_boot;
    window_fixtures();vbefull_boot();
    fs_direct_mmio=calloc(1,DOS_VBE_BYTES);CHECK(fs_direct_mmio);
    struct dosvm *v;CHECK(!dosvm_create(0,&v));struct dosvm_key key=dosvm_key(v);
    CHECK(v->vbe_bytes==4u*1024*1024);
    v->owner_pid=10;fs_expected_owner=v;
    /* Not focused: virtual VGA only, with the firmware's identity. */
    CHECK(dosvm_input_focus(key,false));vbefull_controller(v,false);
    CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    unsigned begins=fs_begins,firmware=vbefull_firmware_calls();
    vbefull_controller(v,true);
    /* Every listed mode, from the window: the firmware's fields, no display
     * transfer and no firmware call. */
    static uint8_t ahead[ARRAY_SIZE(vbefull_expected)][256];
    uint8_t info[256];
    for (unsigned n=0;n<ARRAY_SIZE(vbefull_expected);n++) {
        const struct vbefull_expect *x=&vbefull_expected[n];
        (void)dosvideo_call(v,0x4F01,0,x->id,0);
        CHECK(!v->fullscreen && !dosvm_read(v,0x20000,ahead[n],256));
        const uint8_t *a=ahead[n];
        CHECK(vm_u16(a)==x->attributes && a[29]==x->pages && a[52]==x->pages && a[53]==x->pages);
        CHECK(vm_u32(a+40)==x->base && vm_u32(a+62)==25175000u+1000u*x->id);
        /* This VM's adapter, as in full screen: its own window function and
         * 64-KiB window at A000h, never a firmware pointer. */
        CHECK(vm_u32(a+12)==(0xF0000000u|DOSVM_VBE_WINDOW_FUNCTION) && vm_u16(a+4)==64 && vm_u16(a+8)==0xA000);
    }
    struct v86_frame f=dosvideo_call(v,0x4F0A,0,0,0);
    CHECK(f.es==0xF000 && (uint16_t)f.tf.edi==DOSVM_VBE_PM_TABLE && (uint16_t)f.tf.ecx==sizeof(vbe_pm_table));
    CHECK(!v->fullscreen && !fullscreen_owner && fs_begins==begins && vbefull_firmware_calls()==firmware);
    /* The DOS Box's own full screen in text mode (usage "Full-screen"): the
     * firmware answers now, with the same bytes as the answer given ahead. */
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->vbe_mode);
    vbefull_controller(v,true);
    for (unsigned n=0;n<ARRAY_SIZE(vbefull_expected);n++) {
        (void)dosvideo_call(v,0x4F01,0,vbefull_expected[n].id,0);
        CHECK(!dosvm_read(v,0x20000,info,256) && !memcmp(info,ahead[n],256));
    }
    CHECK(vbefull_firmware_calls()>firmware);
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen);
    /* A VESA mode set from the window enters; every answer in the mode is
     * still the one given ahead. */
    (void)dosvideo_call(v,0x4F02,0x4101,0,0);
    CHECK(v->fullscreen && v->vbe_mode==0x101 && v->vbe_hardware && !v->vbe_set_refused);
    for (unsigned n=0;n<ARRAY_SIZE(vbefull_expected);n++) {
        (void)dosvideo_call(v,0x4F01,0,vbefull_expected[n].id,0);
        CHECK(!dosvm_read(v,0x20000,info,256) && !memcmp(info,ahead[n],256));
    }
    f=dosvideo_call(v,0x4F0A,0,0,0);
    CHECK(f.es==0xF000 && (uint16_t)f.tf.edi==DOSVM_VBE_PM_TABLE && (uint16_t)f.tf.ecx==sizeof(vbe_pm_table));
    f=vf(0x03,0,0,0);CHECK(!dosvm_vga_bios(v,&f) && !v->vbe_mode);
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen);
    /* An earlier refusal of another kind (the standard VGA readback on QEMU
     * refuses a BIOS-mode entry, f3-29) does not withdraw the inventory:
     * the entry itself never consulted it. */
    uint32_t refusals=v->fullscreen_refusals;
    fs_refuse=true;CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED);fs_refuse=false;
    CHECK(v->fullscreen_refusals==refusals+1 && !v->fullscreen && !v->vbe_set_refused);
    CHECK(dosvm_fullscreen_admissible(key));
    vbefull_controller(v,true);
    (void)dosvideo_call(v,0x4F01,0,0x101,0);
    CHECK(!dosvm_read(v,0x20000,info,256) && !memcmp(info,ahead[0],256));
    /* A refused VESA mode set does: it fails, and the same program's next
     * discovery is VGA only, as when the entry was tried at discovery. */
    fs_refuse=true;
    f=vf(0x4F02,0x0101,0,0);f.es=0x2000;
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F && !v->vbe_mode && !v->fullscreen && v->vbe_set_refused);
    fs_refuse=false;
    vbefull_controller(v,false);
    f=vf(0x4F01,0,0x101,0);f.es=0x2000;CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
    f=vf(0x4F0A,0,0,0);CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x014F);
    /* An entry that succeeds restores it. */
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->vbe_set_refused);
    CHECK(!dosvm_fullscreen_leave(key,false));
    vbefull_controller(v,true);
    (void)dosvideo_call(v,0x4F01,0,0x101,0);
    CHECK(!dosvm_read(v,0x20000,info,256) && !memcmp(info,ahead[0],256));
    /* A loader without the capture: the table entry alone (fx-accfail). */
    fs_capture=false;
    (void)dosvideo_call(v,0x4F01,0,0x101,0);
    CHECK(!dosvm_read(v,0x20000,info,256) && vm_u16(info)==0x009B && vm_u32(info+62)==UINT32_MAX && info[29]==11);
    fs_capture=true;
    destroy(v,true);empty();
    free(fs_direct_mmio);fs_direct_mmio=NULL;fs_direct_available=fs_vbe_passthrough=false;
    fs_bios_info_hook=NULL;fs_capture=false;fs_capture_revision="";
    fs_expected_owner=NULL;edid_inventory=false;g_boot=saved;
    puts("PASS fx-vbefull model: firmware identity in every state; six modes answered from the window with the firmware's D5, D7, D8-D12, image pages and pixel clock, byte-identical to the full-screen answers in text mode and in a VESA mode, with no display transfer and no firmware call; a refused BIOS-mode entry keeps the inventory, a refused VESA set withdraws it until an entry succeeds");
}
/* dpmi_dosproof.c video_call: INT 31h 0300h for INT 10h with a zeroed
 * register image carrying EAX, EBX, ECX and ES (DI 0). Returns the proof's
 * own verdict: nonzero counts as one failure. */
static unsigned vbefull_proof_call(struct dosvm *v,uint16_t data,unsigned ax,unsigned bx,unsigned cx,unsigned es)
{
    uint8_t image[0x32]={0};
    vm_w32(image+0x1C,ax);vm_w32(image+0x10,bx);vm_w32(image+0x18,cx);vm_w16(image+0x22,(uint16_t)es);
    CHECK(!dosvm_write(v,rmcs(),image,sizeof(image)));
    cur.tf.ebx=0x10;cur.tf.ecx=0;cur.tf.es=data;cur.tf.edi=0x200;
    struct v86_frame before=cur;
    int31(v,0x0300);
    CHECK(!in_pm() && cur.tf.cs==0xF000 && cur.tf.eip==0x100 && v->dpmi.depth==1); /* the VM's INT 10h ROM entry */
    step(v,13,0);                                                                   /* INT FEh: the monitor's video BIOS */
    CHECK(!in_pm() && cur.tf.cs==0xF000 && cur.tf.eip==0x102);
    step(v,13,0);                                                                   /* IRET to the host's return */
    CHECK(!in_pm() && cur.tf.cs==0xF000 && cur.tf.eip==DPMI_RM_RETURN);
    step(v,13,0);
    CHECK(in_pm() && !v->dpmi.depth && cur.tf.cs==before.tf.cs && cur.tf.eip==before.tf.eip+2);
    if (cf()) return 1;
    return ax>=0x4f00 && rmcs16(v,0x1C)!=0x004f;
}
/* video() of the proof, once per program of the batch: what the proof
 * itself checks (every call answers 004Fh) and what the acceptance case
 * waits for. `block` is the answer in the window, `held` the one in full
 * screen; the caller compares them once both programs have run. */
static void vbefull_proof(struct dosvm *v,uint16_t data,const char *name,uint8_t block[256],uint8_t held[256])
{
    struct dosvm_key key=dosvm_key(v);
    const unsigned paragraph=0x3000; /* the proof's 64-paragraph DOS block */
    uint8_t zero[1024]={0};CHECK(!dosvm_write(v,paragraph<<4,zero,sizeof(zero)));
    unsigned begins=fs_begins,records=fs_mode_record_count,failures=0;
    failures+=vbefull_proof_call(v,data,0x4f00,0,0,paragraph);
    uint8_t info[256];CHECK(!dosvm_read(v,paragraph<<4,info,256));
    bool listed=false;
    if (!memcmp(info,"VESA",4)) for (unsigned n=0;n<128;n++) {
        uint16_t id;CHECK(!dosvm_read(v,vm_far(vm_u32(info+14))+2*n,&id,2));
        if (id==0xFFFF) break;
        if (id==0x101) listed=true;
    }
    CHECK(listed && !v->fullscreen && fs_begins==begins); /* asked from the window */
    failures+=vbefull_proof_call(v,data,0x4f01,0,0x101,paragraph);
    CHECK(!dosvm_read(v,paragraph<<4,block,256) && !v->fullscreen && fs_begins==begins);
    CHECK(vm_u16(block+18)==640 && vm_u16(block+20)==480 && block[25]==8 && (vm_u16(block)&0x0099)==0x0099);
    failures+=vbefull_proof_call(v,data,0x4f02,0x101,0,0);
    /* The records acc-dos-extenders waits for at gw-vesa and pmw-vesa. */
    char entered[96],mode[96];
    snprintf(entered,sizeof(entered),"[dosvm] fullscreen=1 vm=%u generation=%u mode=3",key.id,key.generation);
    snprintf(mode,sizeof(mode),"[dosvm] fullscreen_mode vm=%u generation=%u mode=257 result=0",key.id,key.generation);
    CHECK(v->fullscreen && fullscreen_owner==v && fs_begins==begins+1 && v->vbe_mode==0x101 && !v->vbe_linear);
    CHECK(fs_mode_record_count==records+2);
    CHECK(!strcmp(fs_mode_records[records%ARRAY_SIZE(fs_mode_records)],entered));
    CHECK(!strcmp(fs_mode_records[(records+1)%ARRAY_SIZE(fs_mode_records)],mode));
    failures+=vbefull_proof_call(v,data,0x4f05,0,0,0);
    CHECK(!v->vbe_bank);
    failures+=vbefull_proof_call(v,data,0x4f01,0,0x101,paragraph);
    CHECK(!dosvm_read(v,paragraph<<4,held,256));
    failures+=vbefull_proof_call(v,data,0x0003,0,0,0);
    uint8_t bios;CHECK(!dosvm_read(v,0x449,&bios,1) && bios==3 && !v->vbe_mode);
    CHECK(!failures);
    /* The DOS Box's "full screen for graphics" usage returns the text
     * screen to the window (run afc7abca: fullscreen=0 ... cause=request). */
    v->fullscreen_parked=true;CHECK(!dosvm_fullscreen_leave(key,false) && !v->fullscreen);v->fullscreen_parked=false;
    printf("PASS fx-vbefull %s: 4F00h and 4F01h(101h) from the window through INT 31h 0300h, full screen at 4F02h(101h) with the fullscreen_mode mode=257 record, 4F05h, mode 3\n",name);
}
static void test_vbefull_extenders(void)
{
    struct ciuki_boot_info saved=g_boot;
    window_fixtures();vbefull_boot();
    fs_direct_mmio=calloc(1,DOS_VBE_BYTES);CHECK(fs_direct_mmio);
    /* Room in the pool for the 4-MiB video memory beside the client's own. */
    struct dosvm *v=dpmi_vm_commitment(true,DOSVM_LOW_CAP+16u*1024*1024);struct dosvm_key key=dosvm_key(v);
    v->owner_pid=10;v->window_input=true;fs_expected_owner=v;
    CHECK(dosvm_input_focus(key,true));
    v86_start();enter(v,true);CHECK(in_pm());
    uint16_t data=(uint16_t)cur.tf.ds;
    static uint8_t first[256],second[256],held[2][256];
    vbefull_proof(v,data,"GWPROOF",first,held[0]);
    /* Between the two programs of the batch this VM is refused a BIOS-mode
     * full screen once (QEMU's standard VGA readback, f3-29). */
    v->fullscreen_parked=true;fs_refuse=true;
    CHECK(dosvm_fullscreen_enter(key)==DISPLAY_FULLSCREEN_WINDOWED && v->fullscreen_refusals==1);
    fs_refuse=false;v->fullscreen_parked=false;
    vbefull_proof(v,data,"PMWPROOF",second,held[1]);
    /* Both programs were told the same, with the firmware's VBE 3.0 bits
     * (double scan D8, triple buffering D10), and the firmware confirmed
     * those bytes in full screen. */
    CHECK(!memcmp(first,second,256) && (vm_u16(first)&0x0500)==0x0500);
    CHECK(!memcmp(first,held[0],256) && !memcmp(second,held[1],256));
    destroy(v,true);empty();
    /* A new program asks the adapter afresh: INT 21h 4B00h clears the memory
     * of a refused VESA set. */
    v=dpmi_vm(false);v86_start();v->vbe_set_refused=true;
    cur.tf.eax=0x4B00;v86_int(v,0x21);
    CHECK(v->exec_pending==1 && !v->vbe_set_refused);
    destroy(v,true);empty();
    free(fs_direct_mmio);fs_direct_mmio=NULL;fs_direct_available=fs_vbe_passthrough=false;
    fs_bios_info_hook=NULL;fs_capture=false;fs_capture_revision="";
    fs_expected_owner=NULL;edid_inventory=false;g_boot=saved;
    puts("PASS fx-vbefull extenders: the proof's video() twice in one VM with a refused BIOS-mode entry in between; both programs read the same ModeInfoBlock and reach full screen in mode 257");
}
static void test_vbefull(void)
{
    /* CIUKI_VM_VBEFULL=model|modes|extenders runs one part (for a run
     * against an earlier kernel source, where the first failing check ends
     * the run); `modes` is the model without the identity checks. */
    const char *only=getenv("CIUKI_VM_VBEFULL");
    if (only && !strcmp(only,"modes")) { vbefull_identity=false;test_vbefull_model();vbefull_identity=true; }
    if (!only || !strcmp(only,"model")) test_vbefull_model();
    if (!only || !strcmp(only,"extenders")) test_vbefull_extenders();
}
