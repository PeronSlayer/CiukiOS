/* fx-pif: the Windows 98 PIF settings the VMM enforces. CREATE limits (the
 * Memory page) reach the VM through the real client boundary: the
 * conventional total (INT 12h, 0040:0013), the EMS, XMS and DPMI caps on the
 * shared pool; POLICY guest_keys (the Misc page's cleared Windows shortcut
 * keys) reach the merged input path. Included by dosvm_test.c after the DPMI
 * and G17 tests. SPDX-License-Identifier: GPL-2.0-only */
static int pif_create(uint32_t conventional, uint32_t ems, uint32_t xms, uint32_t dpmi, struct ciuki_dosvm_command *out)
{
    struct ciuki_dosvm_command c=command_for(0,0);
    memcpy(c.name,"PIF limits",10);
    c.limits=(struct ciuki_dosvm_limits){conventional,ems,xms,dpmi};
    int e=dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c));
    if (out) *out=c;
    return e;
}
static void test_pif_limits(void)
{
    window_fixtures();
    /* Bounds: the conventional total 160..640 KB, 16-bit KB caps, no DPMI "None". */
    static const uint32_t bad[][4]={{159,0,0,0},{641,0,0,0},{40,0,0,0},{0,65536,0,0},{0,0,70000,0},
        {0,0,0,CIUKI_DOSVM_LIMIT_NONE},{0,0,0,65536},{0,0xFFFFFFFEu,0,0}};
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++) CHECK(pif_create(bad[i][0],bad[i][1],bad[i][2],bad[i][3],NULL)==-EINVAL);
    struct ciuki_dosvm_command w,c;
    c=command_for(0,0); strcpy(c.name,"COM profile"); c.port_routes=0x10000;
    CHECK(dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c))==-EINVAL);
    c.port_routes=15; CHECK(dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c))==-EINVAL);
    c.port_routes=CIUKI_DOSVM_COM_SYSTEM_BASE+7;
    CHECK(!dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c)));
    struct dosvm *serial=dosvm_lookup((struct dosvm_key){c.id,c.generation});
    CHECK(serial && serial->uart[0].native==7 && host_com_owner[7]==CIUKI_COM_OWNER_VM);
    c=command_for(c.id,c.generation); CHECK(!dosvm_call(CIUKI_DOSVM_CLOSE,&c,sizeof(c)) && !host_com_owner[7]);
    static const uint32_t environments[]={1,255,257,4097,0xffffffff};
    for(unsigned i=0;i<sizeof(environments)/sizeof(*environments);i++){
        c=command_for(0,0);strcpy(c.name,"Environment");c.boot.environment_bytes=environments[i];
        CHECK(dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c))==-EINVAL);
    }
    /* fx-l10n made 8 CIUKI_DOSVM_BOOT_ITALIAN: the first undefined flag bit is refused. */
    c=command_for(0,0);strcpy(c.name,"Environment");c.boot.flags=CIUKI_DOSVM_BOOT_FLAGS+1u;
    CHECK(dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c))==-EINVAL);
    c.boot.flags=CIUKI_DOSVM_BOOT_NO_HMA|CIUKI_DOSVM_BOOT_SLOW_VIDEO|CIUKI_DOSVM_BOOT_RETAIN_VIDEO;c.boot.environment_bytes=4096;
    CHECK(!dosvm_call(CIUKI_DOSVM_CREATE,&c,sizeof(c)));
    struct dosvm *boot=dosvm_lookup((struct dosvm_key){c.id,c.generation});
    CHECK(boot && boot->no_hma && boot->environment_bytes==4096 && boot->slow_video && boot->retain_video && boot->vbe_buffer.used);
    /* fx-edid: this fixture advertises the legacy 1 MiB inventory. Retain
     * video pins that backing, rather than the maximum detected-mode cap. */
    CHECK(boot->vbe_buffer.bytes==DOS_VBE_LEGACY_BYTES && boot->memory.pool.pinned*PAGE_SIZE>=boot->vbe_buffer.bytes);
    struct v86_frame fast=vf(0x0f00,0,0,0);
    fast.tf.cs=0x2000;fast.tf.eip=0x100;fast.tf.user_ss=0x4000;fast.tf.user_esp=0x100;
    fast.tf.eflags=V86_VM|V86_IF|2;
    struct v86_frame slow=fast;
    boot->slow_video=false;
    CHECK(!interrupt_dispatch(boot,&fast,0x10) && fast.tf.cs==0x2000 && fast.tf.eip==0x100 && (uint16_t)fast.tf.eax==0x5003);
    boot->slow_video=true;
    CHECK(interrupt_dispatch(boot,&slow,0x10)==-ENOSYS);
    CHECK(!v86_reflect(&boot->monitor,&slow,0x10) && slow.tf.cs==0xf000 && slow.tf.eip==0x100);
    slow.tf.eip=0x102;
    CHECK(!interrupt_dispatch(boot,&slow,0xfe) && (uint16_t)slow.tf.eax==(uint16_t)fast.tf.eax);
    uint32_t hook=0x21000123u,original=0;
    CHECK(!dosvm_read(boot,0x40,&original,4) && !dosvm_write(boot,0x40,&hook,4));
    boot->slow_video=false;fast.tf.eax=0x0f00;
    CHECK(interrupt_dispatch(boot,&fast,0x10)==-ENOSYS);
    CHECK(!v86_reflect(&boot->monitor,&fast,0x10) && fast.tf.cs==0x2100 && fast.tf.eip==0x123);
    CHECK(!dosvm_write(boot,0x40,&original,4));
    struct v86_frame query=xf(0,0);CHECK(XMS(boot,query) && DX(query)==0);
    query=xf(1,0xffff);CHECK(XMS(boot,query) && !AX(query) && (query.tf.ebx&255)==0x90 && !boot->memory.hma);
    query=xf(0,0);query.tf.eax=0xabc4c149;query.tf.ebx=0xdef04853;query.tf.ecx=0x12340001;
    CHECK(!interrupt_dispatch(boot,&query,0x2f) && query.tf.eax==0xabc40000 && query.tf.ecx==0x12341000 && query.tf.ebx==0xdef04853);
    c=command_for(c.id,c.generation);CHECK(!dosvm_call(CIUKI_DOSVM_CLOSE,&c,sizeof(c)));empty();
    CHECK(!pif_create(400,2048,CIUKI_DOSVM_LIMIT_NONE,4096,&w));
    struct dosvm_key key={w.id,w.generation}; struct dosvm *v=dosvm_lookup(key); CHECK(v);
    CHECK(!v->slow_video && !v->retain_video && !v->vbe_buffer.used);
    CHECK(v->conventional_kb==400 && v->memory.ems_kb==2048 && v->memory.xms_kb==CIUKI_DOSVM_LIMIT_NONE && v->memory.dpmi_kb==4096);
    /* The DOS kernel reads the total at boot (FreeDOS init_oem: INT 12h). */
    uint16_t bda=0; CHECK(!dosvm_read(v,0x413,&bda,2) && bda==400);
    struct v86_frame f=xf(0,0); CHECK(!dosvm_bios(v,&f,0x12) && AX(f)==400);
    /* EMS: 2048 KB is 128 LIM pages of the 24 MiB pool. */
    f=ef(0x4200,0,0); CHECK(EMS(v,f) && !EMSERR(f) && DX(f)==128 && BX(f)==128);
    f=ef(0x4300,0,129); CHECK(EMS(v,f) && EMSERR(f)==0x87);
    f=ef(0x4300,0,128); CHECK(EMS(v,f) && !EMSERR(f));
    f=ef(0x4200,0,0); CHECK(EMS(v,f) && BX(f)==0);
    /* XMS "None": no memory to report or take; HMA and UMBs stay. */
    f=xf(8,0); CHECK(XMS(v,f) && !AX(f) && !DX(f) && (f.tf.ebx&255)==0xA0);
    f=xf(9,1); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0xA0);
    f=xf(1,0xFFFF); CHECK(XMS(v,f) && AX(f)==1);
    CHECK(dosvm_limit_room(v->memory.dpmi_kb,0)==4096u*1024u && dosvm_limit_room(0,123)==UINT32_MAX);
    /* POLICY guest_keys: only the PIF key bits. */
    c=command_for(w.id,w.generation); c.policy.guest_keys=0x10; CHECK(dosvm_call(CIUKI_DOSVM_POLICY,&c,sizeof(c))==-EINVAL);
    c=command_for(w.id,w.generation); c.policy.guest_keys=0x1000; CHECK(dosvm_call(CIUKI_DOSVM_POLICY,&c,sizeof(c))==-EINVAL);
    c=command_for(w.id,w.generation); c.policy.reserved[4]=1; CHECK(dosvm_call(CIUKI_DOSVM_POLICY,&c,sizeof(c))==-EINVAL);
    c=command_for(w.id,w.generation); c.policy.idle_sensitivity=50;
    c.policy.guest_keys=CIUKI_DOSVM_KEY_ALT_ENTER|CIUKI_DOSVM_KEY_PRTSC|CIUKI_DOSVM_KEY_ALT_TAB;
    CHECK(!dosvm_call(CIUKI_DOSVM_POLICY,&c,sizeof(c)) && v->guest_keys==(CIUKI_DOSVM_KEY_ALT_ENTER|CIUKI_DOSVM_KEY_PRTSC|CIUKI_DOSVM_KEY_ALT_TAB));
    /* A windowed Alt+Enter given to the program goes on to its DOS window
     * (the desktop routes it); kept by Windows it requests full screen. */
    CHECK(dosvm_input_focus(key,true));
    struct dosvm_key none={0,0};
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x1C,1) && !fullscreen_request.id);
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    v->guest_keys=0;
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1) && fullscreen_request.id==key.id);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    fullscreen_request=none;
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,0));
    /* Full screen: PrtSc, Alt+Tab and Alt+Enter given to the program reach
     * its keyboard; kept, PrtSc copies the screen. */
    v->guest_keys=CIUKI_DOSVM_KEY_ALT_ENTER|CIUKI_DOSVM_KEY_PRTSC|CIUKI_DOSVM_KEY_ALT_TAB;
    fullscreen_owner=v; v->clipboard_screen=false; unsigned keys=v->kbd.count;
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x137,1) && !v->clipboard_screen && v->kbd.count>keys);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x137,0));
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,1));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x0F,1) && !fullscreen_return && !fullscreen_request.id);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x0F,0));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,1) && !fullscreen_return);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x1C,0));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x137,1) && v->clipboard_screen);    /* Alt+PrtSc is kept: the system copies */
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x137,0));
    v->clipboard_screen=false; v->guest_keys=0;
    CHECK(!dosvm_fullscreen_input(INPUT_KEY,0x38,0));
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x137,1) && v->clipboard_screen);
    CHECK(dosvm_fullscreen_input(INPUT_KEY,0x137,0));
    fullscreen_owner=NULL; v->clipboard_screen=false;
    (void)dosvm_fullscreen_input(INPUT_RESYNC,0,0);
    c=command_for(w.id,w.generation); v->info.state=DOSVM_STOPPING;
    CHECK(!dosvm_call(CIUKI_DOSVM_CLOSE,&c,sizeof(c))); empty();
    /* No limits: the defaults of every VM (640 KB, shared pool). */
    CHECK(!pif_create(0,0,0,0,&w)); v=dosvm_lookup((struct dosvm_key){w.id,w.generation});
    CHECK(v && v->conventional_kb==640 && !v->memory.ems_kb && !v->memory.xms_kb && !v->memory.dpmi_kb);
    f=xf(0,0); CHECK(!dosvm_bios(v,&f,0x12) && AX(f)==640);
    f=ef(0x4200,0,0); CHECK(EMS(v,f) && DX(f)==VM_EMS_CAP/VM_EMS_PAGE);
    c=command_for(w.id,w.generation); v->info.state=DOSVM_STOPPING;
    CHECK(!dosvm_call(CIUKI_DOSVM_CLOSE,&c,sizeof(c))); empty();
    /* XMS cap: handles, resizes, frees and both queries keep to it. */
    struct dosvm_config config={.commitment=DOSVM_LOW_CAP+4u*1024*1024,.xms_kb=96,.ems_kb=CIUKI_DOSVM_LIMIT_NONE,.conventional_kb=160};
    CHECK(!dosvm_create(&config,&v) && v && v->conventional_kb==160);
    f=xf(8,0); CHECK(XMS(v,f) && AX(f)==96 && DX(f)==96);
    f=xf(0x88,0); CHECK(XMS(v,f) && f.tf.eax==96 && f.tf.edx==96);
    f=xf(9,64); CHECK(XMS(v,f) && AX(f)==1 && DX(f)==1 && v->memory.xms_bytes==65536);
    f=xf(9,64); CHECK(XMS(v,f) && !AX(f) && (f.tf.ebx&255)==0xA0);
    f=xf(8,0); CHECK(XMS(v,f) && AX(f)==32 && DX(f)==32);
    f=xf(0xF,1); f.tf.ebx=97; CHECK(XMS(v,f) && (f.tf.ebx&255)==0xA0 && v->memory.xms[0].bytes==65536);
    f=xf(0xF,1); f.tf.ebx=96; CHECK(XMS(v,f) && AX(f)==1 && v->memory.xms_bytes==96u*1024);
    f=xf(0xF,1); f.tf.ebx=16; CHECK(XMS(v,f) && AX(f)==1 && v->memory.xms_bytes==16u*1024);
    f=xf(9,80); CHECK(XMS(v,f) && AX(f)==1 && v->memory.xms_bytes==96u*1024);
    f=xf(0xA,1); CHECK(XMS(v,f) && AX(f)==1 && v->memory.xms_bytes==80u*1024);
    f=ef(0x4200,0,0); CHECK(EMS(v,f) && !DX(f) && !BX(f));        /* EMS "None" */
    f=ef(0x4300,0,1); CHECK(EMS(v,f) && EMSERR(f)==0x87);
    f=xf(0,0); CHECK(!dosvm_bios(v,&f,0x12) && AX(f)==160);
    destroy(v,true); empty();
    CHECK(dosvm_create(&(struct dosvm_config){.conventional_kb=100},&v)==-EINVAL && !v);
    CHECK(dosvm_create(&(struct dosvm_config){.dpmi_kb=CIUKI_DOSVM_LIMIT_NONE},&v)==-EINVAL && !v);
    /* DPMI cap: 0500h reports it; 0501h/0503h keep to it; 0502h returns room. */
    v=dpmi_vm(true); v->memory.dpmi_kb=12;
    v86_start(); enter(v,false);
    uint16_t data=r16(cur.tf.ds); uint32_t info[12], info_lin=(DATA_SEG<<4)+0x300;
    cur.tf.es=data; cur.tf.edi=0x300; int31(v,0x0500); CHECK(!cf());
    CHECK(!dosvm_read(v,info_lin,info,sizeof(info)) && info[0]==12288 && info[1]==3 && info[3]==3 && info[5]==3 && info[6]==3);
    cur.tf.ebx=0; cur.tf.ecx=0x2000; int31(v,0x0501); CHECK(!cf() && v->memory.dpmi_bytes==0x2000);
    uint32_t handle=((uint32_t)r16(cur.tf.esi)<<16)|r16(cur.tf.edi);
    cur.tf.ebx=0; cur.tf.ecx=0x1001; int31(v,0x0501); CHECK(cf() && v->memory.dpmi_bytes==0x2000);
    cur.tf.es=data; cur.tf.edi=0x300; int31(v,0x0500); CHECK(!cf() && !dosvm_read(v,info_lin,info,sizeof(info)) && info[0]==4096 && info[5]==1);
    cur.tf.ebx=0; cur.tf.ecx=0x3001; cur.tf.esi=handle>>16; cur.tf.edi=(uint16_t)handle; int31(v,0x0503); CHECK(cf() && v->memory.dpmi_bytes==0x2000);
    cur.tf.ebx=0; cur.tf.ecx=0x3000; cur.tf.esi=handle>>16; cur.tf.edi=(uint16_t)handle; int31(v,0x0503); CHECK(!cf() && v->memory.dpmi_bytes==0x3000);
    handle=((uint32_t)r16(cur.tf.esi)<<16)|r16(cur.tf.edi);
    cur.tf.esi=handle>>16; cur.tf.edi=(uint16_t)handle; int31(v,0x0502); CHECK(!cf() && !v->memory.dpmi_bytes);
    cur.tf.ebx=0; cur.tf.ecx=0x3000; int31(v,0x0501); CHECK(!cf() && v->memory.dpmi_bytes==0x3000);
    destroy(v,true); empty();
    puts("PASS fx-pif VMM limits: CREATE bounds, conventional total in INT 12h/0040:0013, EMS pages, XMS None and cap (alloc/resize/free/08h/88h), DPMI cap (0500h-0503h), defaults unchanged");
    puts("PASS fx-pif guest keys: POLICY bounds; windowed Alt+Enter on to the window; full-screen PrtSc, Alt+Tab, Alt+Enter to the program; kept keys keep their system action");
}
