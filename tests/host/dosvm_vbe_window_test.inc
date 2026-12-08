/* war2vbe (2026-10-25): VBE modes on a display without a native mode
 * provider (display_fullscreen_supported() false, as on QEMU std VGA,
 * VirtualBox and VMware). Before this change 4F00h/4F01h/4F02h failed there
 * (014Fh) and the Warcraft II demo stopped with "could not find a VESA video
 * driver". Checks the VBE BIOS answers (VESA BIOS Extension Core Functions
 * 2.0/3.0: 4F00h info block, 4F01h mode information with window A and
 * WinFuncPtr, 4F02h windowed and linear models, 4F03h, 4F05h window
 * control, 4F0Ah protected-mode table; the window function and the table's
 * palette code on the CPU model), the bank window aliasing the VM's VBE
 * buffer, its dirty pages
 * reaching the window presenter with the VM's DAC palette, kernel stores
 * through the window, the VGA BIOS mode return, teardown with the window
 * open, the native full-screen flush of a windowed mode, and (101-dosvid2
 * merge) the direct LFB lease taken by linear modes only, its copy-back
 * visible through the bank window after a windowed mode set. Included by
 * dosvm_test.c after dosvm_fullscreen_test.inc. SPDX-License-Identifier: GPL-2.0-only */
static void vbe_window_store(struct dosvm *v, unsigned offset, uint8_t byte)
{
    /* A native guest store through the open window: the CPU writes the
     * mapped frame and sets the window PTE's D bit (Intel SDM Vol. 3A 4.8). */
    uint32_t address = 0xA0000 + offset, pte = *window_pte(v, address);
    CHECK(v->video_direct == VIDEO_BANK && (pte & (PTE_U | PTE_W)) == (PTE_U | PTE_W));
    *(uint8_t *)P2V(as_lookup(&v->as, address, 0)) = byte;
    *window_pte(v, address) |= DOSVM_PTE_DIRTY;
}
static uint32_t vbe_window_pixel(unsigned x, unsigned y)
{ uint32_t p; memcpy(&p, frame_buffer + (y * DOSVM_VIDEO_WIDTH + x) * 4, 4); return p & 0xFFFFFFu; }
/* fx-dosfit amendment 1: native guest pixels must survive the normalization
 * before the window's Fit filter. This oracle intersects intervals in
 * fifths/fourths, independently of the production block/weight code. */
static unsigned vbe_test_overlap(unsigned dst, unsigned src)
{
    unsigned left=dst*5>src*4 ? dst*5 : src*4;
    unsigned right=(dst+1)*5<(src+1)*4 ? (dst+1)*5 : (src+1)*4;
    return right>left ? right-left : 0;
}
static void vbe_test_store(struct dosvm *v,unsigned offset,const void *data,unsigned bytes)
{
    CHECK(!dosvm_write(v,v->vbe_buffer.base+offset,data,bytes));
    for (unsigned p=offset/PAGE_SIZE;p<=(offset+bytes-1)/PAGE_SIZE;p++) *vbe_pte(v,p)|=PTE_D;
}
static void test_vbe_coverage(void)
{
    bool available=fs_vbe_available; fs_vbe_available=false;
    for (unsigned bpp=1;bpp<=2;bpp++) {
        struct dosvm *v; CHECK(!dosvm_create(0,&v));
        int10(v,0x4F02,bpp==1 ? 0x4103 : 0x4114,0,0);
        CHECK(v->vbe_buffer.used && v->vbe_mode==(bpp==1 ? 0x103 : 0x114));
        memset(v->vga.dac,0,sizeof(v->vga.dac));
        for (unsigned k=0;k<3;k++) v->vga.dac[1][k]=63;
        v->vga.display_changes++;
        struct ciuki_rect d; uint64_t tick=0;
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick,&d)==1);
        uint8_t line[1600],zero[1600]={0}; memset(line,bpp==1 ? 1 : 255,sizeof(line));
        /* Every horizontal source row, including y=4, at sparse PTE dirt.
         * Erase the previous line too, so stale filtered pixels fail. */
        for (unsigned sy=0;sy<=600;sy++) {
            if (sy) vbe_test_store(v,(sy-1)*800*bpp,zero,800*bpp);
            if (sy<600) vbe_test_store(v,sy*800*bpp,line,800*bpp);
            CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==1);
            unsigned ink=0;
            for (unsigned y=0;y<480;y++) {
                unsigned c=sy<600 ? (255*vbe_test_overlap(y,sy)+2)/5 : 0;
                uint32_t want=c*0x010101u;
                for (unsigned x=0;x<640;x+=319) CHECK(vbe_window_pixel(x,y)==want);
                ink+=c;
                if (c) CHECK((v->video_rows[y/32]&(1u<<(y%32))) && d.dst_y<=(int)y && d.dst_y+d.height>y);
            }
            CHECK(sy==600 || ink);
        }
        /* All 800 columns, including the formerly dropped x=4. Writes
         * touch just the old/new pixels in each row, across page edges. */
        for (unsigned sx=0;sx<=800;sx++) {
            for (unsigned y=0;y<600;y++) {
                if (sx) vbe_test_store(v,(y*800+sx-1)*bpp,zero,bpp);
                if (sx<800) vbe_test_store(v,(y*800+sx)*bpp,line,bpp);
            }
            CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==1);
            unsigned ink=0;
            for (unsigned x=0;x<640;x++) {
                unsigned c=sx<800 ? (255*vbe_test_overlap(x,sx)+2)/5 : 0;
                for (unsigned y=0;y<480;y+=239) CHECK(vbe_window_pixel(x,y)==c*0x010101u);
                ink+=c;
            }
            CHECK(sx==800 || ink);
        }
        /* A single pixel tests the product of both axis weights, and a
         * palette-only change must see an index at the dropped x/y=4. */
        vbe_test_store(v,(4*800+4)*bpp,line,bpp);
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==1);
        CHECK(vbe_window_pixel(3,3)==0xA3A3A3);
        if (bpp==1) {
            v->vga.dac[1][1]=v->vga.dac[1][2]=0; v->vga.display_changes++;
            CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==1);
            CHECK(vbe_window_pixel(3,3)==0xA30000);
            v->vga.dac_mask=0; v->vga.display_changes++;
            CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==1);
            CHECK(!vbe_window_pixel(3,3));
        }
        /* Independent channel sums: the (3,3) output contains red, green,
         * blue and white with weights 1,4,4,16 (one final rounding). */
        if (bpp==1) {
            memset(v->vga.dac,0,sizeof(v->vga.dac));
            for (unsigned k=0;k<3;k++) { v->vga.dac[1][k]=63; v->vga.dac[2+k][k]=63; }
            v->vga.dac_mask=255; v->vga.display_changes++;
        }
        const uint16_t colors[4]={0xF800,0x07E0,0x001F,0xFFFF};
        for (unsigned i=0;i<4;i++) {
            uint8_t color[2]={(uint8_t)colors[i],(uint8_t)(colors[i]>>8)};
            if (bpp==1) color[0]=(uint8_t)(i==3 ? 1 : 2+i);
            vbe_test_store(v,((3+i/2)*800+3+i%2)*bpp,color,bpp);
        }
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==1);
        CHECK(vbe_window_pixel(3,3)==0xADCCCC);
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==0);
        destroy(v,true); empty();
        printf("PASS fx-dosfit VBE800x600x%u: 600 horizontal/800 vertical lines, sparse erasure, two-axis coverage, palette/mask, idle\n",bpp*8);
    }
    fs_vbe_available=available;
}
/* fx-doswin: an 800x600x8 VBE game in a window (Duke Nukem 3D's mode 103h
 * on the E500, boot 152) writing full frames, partial frames (row bands,
 * column strips, scattered pixels), palette and DAC-mask changes. After each
 * present the whole 640x480 window must equal an oracle built from a shadow
 * copy of the guest frame with the reference (non-separable) filter,
 * vbe_coverage_row, and an independently expanded DAC; unchanged frames
 * present nothing. */
static uint32_t game_seed=0x2545F491u;
static uint32_t game_rand(void) { game_seed^=game_seed<<13; game_seed^=game_seed>>17; game_seed^=game_seed<<5; return game_seed; }
static void game_check(struct dosvm *v, const uint8_t *shadow)
{
    uint32_t lut[256], row[640];
    for (unsigned i=0;i<256;i++) {
        const uint8_t *p=v->vga.dac[i]; uint32_t c=0;
        for (unsigned k=0;k<3;k++) c|=(uint32_t)((p[k]<<2)|(p[k]>>4))<<(16-8*k);
        lut[i]=c;
    }
    for (unsigned y=0;y<480;y++) {
        unsigned sy=y*5/4;
        vbe_coverage_row(row,shadow+sy*800,shadow+(sy+1)*800,1,v->vga.dac_mask,lut,4-(y&3));
        for (unsigned x=0;x<640;x++) CHECK(vbe_window_pixel(x,y)==row[x]);
    }
}
static void test_vbe_game_frames(void)
{
    /* The separable filter's reciprocal and its sums, against the reference. */
    for (unsigned n=0;n+12<=6387;n++) CHECK(vbe_coverage_div25(n)==(n+12)/25);
    {
        static uint8_t rows[2][1600]; static uint32_t lut[256], want[640], got[640], rb[2][640]; static uint16_t g[2][640];
        for (unsigned i=0;i<256;i++) lut[i]=game_rand()&0xFFFFFFu;
        lut[0]=0xFFFFFF; lut[1]=0;
        for (unsigned trial=0;trial<64;trial++) for (unsigned bpp=1;bpp<=2;bpp++) {
            for (unsigned k=0;k<2;k++) for (unsigned x=0;x<1600;x++) rows[k][x]=(uint8_t)(trial<2 ? (trial ? 0 : 255) : game_rand());
            uint8_t mask=(uint8_t)(trial&1 ? 0xFF : game_rand());
            for (unsigned k=0;k<2;k++) vbe_coverage_h(rb[k],g[k],rows[k],bpp,mask,lut);
            for (unsigned wy=1;wy<=4;wy++) {
                vbe_coverage_row(want,rows[0],rows[1],bpp,mask,lut,wy);
                vbe_coverage_v(got,rb[0],g[0],rb[1],g[1],wy);
                CHECK(!memcmp(want,got,sizeof(want)));
            }
        }
    }
    bool available=fs_vbe_available; fs_vbe_available=false;
    struct dosvm *v; CHECK(!dosvm_create(0,&v));
    int10(v,0x4F02,0x4103,0,0);
    CHECK(v->vbe_buffer.used && v->vbe_mode==0x103);
    static uint8_t shadow[601*800];
    memset(shadow,0,sizeof(shadow));
    for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) v->vga.dac[i][k]=(uint8_t)(game_rand()&63);
    v->vga.display_changes++;
    struct ciuki_rect d; uint64_t tick=0;
    CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick,&d)==1);
    game_check(v,shadow);
    unsigned presented=0;
    for (unsigned frame=0;frame<24;frame++) {
        unsigned kind=frame%6;
        uint8_t line[800];
        if (kind==0) for (unsigned y=0;y<600;y++) {             /* a full 3D frame */
            for (unsigned x=0;x<800;x++) line[x]=(uint8_t)game_rand();
            memcpy(shadow+y*800,line,800); vbe_test_store(v,y*800,line,800);
        } else if (kind==1) {                                     /* a status bar band */
            unsigned top=520+game_rand()%40;
            for (unsigned y=top;y<600;y++) {
                for (unsigned x=0;x<800;x++) line[x]=(uint8_t)game_rand();
                memcpy(shadow+y*800,line,800); vbe_test_store(v,y*800,line,800);
            }
        } else if (kind==2) for (unsigned n=0;n<64;n++) {        /* scattered sprites' pixels */
            unsigned o=game_rand()%(800*600); uint8_t b=(uint8_t)game_rand();
            shadow[o]=b; vbe_test_store(v,o,&b,1);
        } else if (kind==3) {                                     /* a column strip */
            unsigned x0=game_rand()%790;
            for (unsigned y=0;y<600;y++) for (unsigned x=x0;x<x0+7;x++) {
                uint8_t b=(uint8_t)game_rand(); shadow[y*800+x]=b; vbe_test_store(v,y*800+x,&b,1);
            }
        } else if (kind==4) {                                     /* a palette fade step only */
            for (unsigned i=0;i<256;i+=3) v->vga.dac[i][i%3]=(uint8_t)((v->vga.dac[i][i%3]+7)&63);
            v->vga.display_changes++;
        } else {                                                  /* DAC mask, then restored */
            v->vga.dac_mask=frame%12==5 ? 0x7F : 0xFF; v->vga.display_changes++;
        }
        int e=dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d);
        CHECK(e==1 || (kind==5 && e==0));
        presented+=e==1;
        game_check(v,shadow);
        CHECK(dosvm_vga_present(v,capture_row,frame_buffer,tick+=40,&d)==0);  /* nothing changed */
    }
    CHECK(presented>=22);
    destroy(v,true); empty();
    fs_vbe_available=available;
    printf("PASS fx-doswin VBE800x600x8 game: full/band/scattered/column frames, palette fade, DAC mask, idle; %u presents equal the reference filter\n",presented);
}
static void vbe_window_maps(struct dosvm *v, unsigned bank)
{
    CHECK(v->video_direct == VIDEO_BANK && v->vbe_bank_mapped == bank);
    for (unsigned page = 0; page < 16; page++) {
        uint32_t pte = *window_pte(v, 0xA0000 + page * PAGE_SIZE);
        CHECK((pte & ~0xFFFu) == dosvm_vbe_frame(v, bank * 16 + page) && (pte & (PTE_U | PTE_W)) == (PTE_U | PTE_W));
    }
}
#ifdef CIUKI_DOSVM_GUEST_CPU
/* The 4F01h WinFuncPtr on the CPU model with the production V86 monitor: a
 * VBE 1.2-style caller loads only BH/BL/DX (AX is not 4F05h), far calls
 * F000:0104 (MOV AX,4F05h; PUSHF; CALL FAR F000:0100; RETF, whose INT FEh
 * reaches the VBE BIOS), then stores through A000h into the new bank. */
static void vbe_window_function_cpu(void)
{
    const struct gcpu_ops ops = {if_cpu_read, if_cpu_write, if_cpu_descriptor, if_cpu_unexpected, 0};
    gcpu_init(&ops);
    struct dosvm *v = dpmi_vm(false); v86_start(); if_cpu_vm = v;
    int10(v, 0x4F02, 0x0101, 0, 0);
    CHECK(v->vbe_mode == 0x101 && !v->vbe_linear && v->video_direct == VIDEO_BANK && !v->vbe_bank);
    const uint8_t code[] = {0xB8, 0x34, 0x12,                    /* mov ax,1234h */
                            0x31, 0xDB,                          /* xor bx,bx: set window A */
                            0xBA, 0x03, 0x00,                    /* mov dx,3 */
                            0x9A, 0x04, 0x01, 0x00, 0xF0,        /* call far F000:0104 */
                            0x89, 0xC6,                          /* mov si,ax */
                            0xB8, 0x00, 0xA0, 0x8E, 0xC0,        /* mov ax,A000h; mov es,ax */
                            0x26, 0xC6, 0x06, 0x05, 0x00, 0x77,  /* mov byte [es:5],77h */
                            0xF4};                               /* hlt */
    CHECK(!dosvm_write(v, cs_linear(v), code, sizeof(code)));
    unsigned traps = 0;
    for (;;) {
        struct gcpu_state st = {.eax=cur.tf.eax, .ebx=cur.tf.ebx, .ecx=cur.tf.ecx, .edx=cur.tf.edx,
            .esi=cur.tf.esi, .edi=cur.tf.edi, .ebp=cur.tf.ebp, .esp=cur.tf.user_esp, .eip=cur.tf.eip,
            .eflags=cur.tf.eflags, .cs=(uint16_t)cur.tf.cs, .ss=(uint16_t)cur.tf.user_ss,
            .ds=(uint16_t)cur.ds, .es=(uint16_t)cur.es, .fs=(uint16_t)cur.fs, .gs=(uint16_t)cur.gs, .pm=false};
        struct gcpu_event ev;
        int rc = gcpu_run(&st, 64, &ev);
        cur.tf.eax=st.eax; cur.tf.ebx=st.ebx; cur.tf.ecx=st.ecx; cur.tf.edx=st.edx;
        cur.tf.esi=st.esi; cur.tf.edi=st.edi; cur.tf.ebp=st.ebp; cur.tf.user_esp=st.esp;
        cur.tf.eip=st.eip; cur.tf.cs=st.cs; cur.tf.user_ss=st.ss; cur.tf.eflags=st.eflags|V86_VM;
        cur.ds=st.ds; cur.es=st.es; cur.fs=st.fs; cur.gs=st.gs;
        CHECK(rc == GCPU_TRAP && ev.vector == 13 && ++traps < 16);
        uint8_t op = 0; CHECK(!dosvm_read(v, cs_linear(v), &op, 1));
        if (op == 0xF4 && cur.tf.cs == CODE_SEG) break;
        step(v, ev.vector, ev.err);
    }
    uint8_t byte = 0;
    CHECK(cur.tf.eip == 0x100 + sizeof(code) - 1 && (uint16_t)cur.tf.esi == 0x004F && v->vbe_bank == 3);
    CHECK(!dosvm_read(v, v->vbe_buffer.base + 3 * 65536 + 5, &byte, 1) && byte == 0x77);
    vbe_window_maps(v, 3);
    destroy(v, true); empty();
    /* The 4F0Ah SetPrimaryPalette code run in place from the ROM table by a
     * 32-bit DPMI client: CX entries (ECX high half ignored) from DX, ES:EDI
     * blue/green/red/0, through the selector-checked monitor gateway. */
    v = dpmi_vm_commitment(true,DOSVM_LOW_CAP+8u*1024*1024); int10(v,0x4F02,0x4101,0,0); int10(v,0x4F06,0,644,0); v86_start(); enter(v, true); if_cpu_vm = v;
    CHECK(in_pm());
    client_desc(v, 900, 0, 0xFFFFF, 0xFA, 0xC0);                  /* flat 32-bit code, 4 GiB */
    client_desc(v, 901, 0, 0xFFFFF, 0xF2, 0xC0);                  /* flat data for ES:EDI */
    uint8_t table[8]; CHECK(!dosvm_read(v, 0xF0000 + DOSVM_VBE_PM_TABLE, table, sizeof(table)));
    uint8_t hlt = 0xF4, entries[8] = {1, 2, 3, 0, 4, 5, 6, 0};
    CHECK(!dosvm_write(v, 0x30300, &hlt, 1) && !dosvm_write(v, 0x30200, entries, sizeof(entries)));
    pm_push(v, 0x30300);                                         /* near return to the HLT */
    cur.tf.cs = DPMI_SEL(900); cur.tf.eip = 0xF0000 + DOSVM_VBE_PM_TABLE + vm_u16(table + 4);
    cur.tf.es = DPMI_SEL(901); cur.tf.edi = 0x30200; cur.tf.ecx = 0xABCD0002u; cur.tf.edx = 5; cur.tf.ebx = 0;
    cur.tf.eax = 0x11112222u; cur.tf.eflags = V86_IF | 2;
    for (traps = 0;;) {
        struct gcpu_event ev;
        int rc = if_cpu_run(v, &ev);
        if (rc != GCPU_TRAP || (ev.vector != 13 && ev.vector != 1)) printf("war2vbe palette: rc=%d vector=%u err=%x at %04x:%08x\n", rc,
                                                       ev.vector, ev.err, (unsigned)cur.tf.cs & 0xFFFF, cur.tf.eip);
        CHECK(rc == GCPU_TRAP && (ev.vector == 13 || ev.vector == 1) && ++traps < 32);
        if (cur.tf.eip == 0x30300 && ev.vector==13) break;
        if (ev.vector==1) debug_dr6=ev.dr6;
        step(v, ev.vector, ev.err);
    }
    CHECK(v->vga.dac[5][0] == 3 && v->vga.dac[5][1] == 2 && v->vga.dac[5][2] == 1);
    CHECK(v->vga.dac[6][0] == 6 && v->vga.dac[6][1] == 5 && v->vga.dac[6][2] == 4 && v->vga.dac[7][0] != 6);
    CHECK(cur.tf.eax == 0x11112222u && cur.tf.ecx == 0xABCD0002u && cur.tf.edx == 5 && cur.tf.edi == 0x30200);
    /* Both copied and in-place PM start entries must reach the monitor.
     * DX:CX is a dword address, with VBE 3.0 fine-pan bits in DX[15:14]. */
    uint8_t pm_code[128];CHECK(sizeof(vbe_pm_table)<=sizeof(pm_code));
    CHECK(!dosvm_read(v,0xF0000+DOSVM_VBE_PM_TABLE,pm_code,sizeof(vbe_pm_table)));
    CHECK(!dosvm_write(v,0x30400,pm_code,sizeof(vbe_pm_table)));
    for (unsigned relocated=0;relocated<2;relocated++) {
        pm_push(v,0x30300);
        cur.tf.cs=DPMI_SEL(900);cur.tf.eip=(relocated ? 0x30400 : 0xF0000+DOSVM_VBE_PM_TABLE)+vm_u16(table+2);
        cur.tf.eax=0x12345678;cur.tf.ebx=0;cur.tf.ecx=(644*480/4)&65535;cur.tf.edx=((644*480/4)>>16)|(relocated ? 0x4000 : 0);
        for (traps=0;;) {
            struct gcpu_event ev;CHECK(if_cpu_run(v,&ev)==GCPU_TRAP && (ev.vector==13 || ev.vector==1) && ++traps<32);
            if (cur.tf.eip==0x30300 && ev.vector==13) break;
            if (ev.vector==1) debug_dr6=ev.dr6;
            step(v,ev.vector,ev.err);
        }
        CHECK(v->vbe_start==644*480+relocated && cur.tf.eax==0x12345678);
    }
    /* fx-dosvesa2 (img55 trial, Duke Nukem 3D 800x600 under DOS/4GW:
     * flips=0, the PM INT 10h counted once on the client path and once more
     * in the real-mode BIOS as AX=C14Fh). The client owns its protected-mode
     * INT 10h vector: DOS/4GW hooks it and passes VESA functions to real mode
     * untranslated. Here the hook counts and IRETDs. BUILD's VES2.H
     * setvisualpage calls the in-place entry with EAX=4F07h, EBX=0,
     * ECX=start>>2 (all 32 bits), EDX=start>>18; vesasetactive the window
     * entry with EAX=4F05h, EBX=0, EDX=bank. Both must reach the monitor
     * without the client's vector (the old INT 10h entries left vbe_start
     * and the bank unchanged here). */
    static const uint8_t hook[] = {0xFF, 0x05, 0x00, 0x07, 0x03, 0x00,    /* inc dword [30700h] */
                                   0xCF};                                 /* iretd */
    uint32_t hooked = 0;
    CHECK(!dosvm_write(v, 0x30500, hook, sizeof(hook)) && !dosvm_write(v, 0x30700, &hooked, 4));
    struct dpmi_vec saved10 = v->dpmi.vec[0x10];
    v->dpmi.vec[0x10] = (struct dpmi_vec){0x30500, DPMI_SEL(900)};
    for (unsigned page = 0; page < 4; page++) {
        uint32_t start = 644u * 480u * (page & 1 ? 2u : 1u), starts = v->video_starts;
        unsigned entry = page < 2 ? 2 : 0;
        if (page == 2) int10(v, 0x4F02, 0x0101, 0, 0);       /* a banked mode for the window entry */
        pm_push(v, 0x30300);
        cur.tf.cs = DPMI_SEL(900); cur.tf.eip = 0xF0000 + DOSVM_VBE_PM_TABLE + vm_u16(table + entry);
        cur.tf.ds = DPMI_SEL(901); cur.tf.es = DPMI_SEL(901);
        cur.tf.eax = entry ? 0x4F07 : 0x4F05; cur.tf.ebx = 0;
        cur.tf.ecx = entry ? start >> 2 : 0; cur.tf.edx = entry ? start >> 18 : 2 + page;
        for (traps = 0;;) {
            struct gcpu_event ev; CHECK(if_cpu_run(v, &ev) == GCPU_TRAP && (ev.vector == 13 || ev.vector == 1) && ++traps < 32);
            if (cur.tf.eip == 0x30300 && ev.vector == 13) break;
            if (ev.vector == 1) debug_dr6 = ev.dr6;
            step(v, ev.vector, ev.err);
        }
        CHECK(!dosvm_read(v, 0x30700, &hooked, 4) && !hooked && cur.tf.eax == (entry ? 0x4F07u : 0x4F05u));
        if (entry) CHECK(v->vbe_start == start && v->video_starts == starts + 1);
        else CHECK(v->vbe_bank == 2 + page);
    }
    v->dpmi.vec[0x10] = saved10;
    destroy(v, true); empty(); gcpu_done(); if_cpu_vm = 0;
    puts("PASS war2vbe WinFuncPtr on the CPU model: BH/BL/DX far call moves window A, A000h stores reach bank 3; "
         "4F0Ah SetPrimaryPalette writes the DAC from a 32-bit client; 4F0Ah start/window entries bypass a client INT 10h hook (fx-dosvesa2)");
}
#endif
/* T23 c42f556e (docs/validation/t23-war2-fullscreen-2026-10-25.md): the
 * Warcraft II demo's full-screen sequence on the SuperSavage provider,
 * replayed on the production VM, full-screen state machine and monitor with
 * the fake adapter: Alt+Enter on the mode 13h logo, 4F02h 0101h while full
 * screen (retained lease, then explicit leave), banked title screen in the window, Alt+Enter
 * into the VBE (linear transport) full screen, a palette load per retrace
 * (DOOM-style OUT 3C9h loop, fx-27 replay), Alt+Enter back to the window.
 * Each check below failed on main 50a843517:
 * - a palette load in the VBE full screen took 769 ordinary exits (the fx-27
 *   lean exits and DAC burst were off for any full screen; T23: 21.8 us per
 *   3C9h exit against 4.6 us in the window);
 * - the first guest frame's durable checkpoint held the display worker, the
 *   only scanout transport, for the 2000 ms BOOT.LOG sync timeout (T23:
 *   "fullscreen_log error=-11 step=first-guest-frame");
 * - a screen that changes only its palette was returned to the window by
 *   the 5 s first-frame watchdog (T23: first pixel store at 4120 ms). */
static unsigned war2_palette(struct dosvm *v, uint8_t seed, bool scalar)
{
    const uint8_t code[] = {0xBA, 0xC8, 0x03, 0x30, 0xC0, 0xEE,  /* mov dx,3C8h; xor al,al; out dx,al */
        0x42, 0xBE, 0x00, 0x01, 0xB9, 0x00, 0x03,                  /* inc dx; mov si,100h; mov cx,300h */
        0xAC, 0xC0, 0xE8, 0x02, 0xEE, 0xE2, 0xF9,                  /* lodsb; shr al,2; out dx,al; loop */
        0x90};
    CHECK(!dosvm_write(v, 0x30000, code, sizeof(code)));
    uint8_t source[768];
    for (unsigned i = 0; i < 768; i++) source[i] = (uint8_t)(seed + i * 3);
    CHECK(!dosvm_write(v, 0x20100, source, sizeof(source)));
    cur.tf.cs = 0x3000; cur.tf.eip = 0; cur.ds = cur.es = 0x2000;
    cur.tf.eflags = V86_VM | V86_IF | 2;
    unsigned exits = fx27_run(v, sizeof(code) - 1, 100000, scalar);
    for (unsigned i = 0; i < 768; i++) CHECK(v->vga.dac[i / 3][i % 3] == (uint8_t)(source[i] >> 2));
    return exits;
}
static void war2_alt_enter(void)
{
    (void)dosvm_fullscreen_input(INPUT_KEY, 0x38, 1);
    CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x1C, 1));
    CHECK(dosvm_fullscreen_input(INPUT_KEY, 0x1C, 0));
    (void)dosvm_fullscreen_input(INPUT_KEY, 0x38, 0);
}
static void test_vbe_native_war2_t23(void)
{
    bool available = fs_vbe_available;
    window_fixtures(); fs_vbe_available = true; fs_direct_available = false;
    (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
    struct dosvm *v = fx27_vm(false);
    struct dosvm_key key = dosvm_key(v); v->owner_pid = 10; fs_expected_owner = v;
    CHECK(dosvm_input_focus(key, true)); v->fullscreen_parked = true;
    unsigned requests = fs_entry_requests;
    /* 1. Alt+Enter on the Blizzard logo (13h): VGA full screen, whose
     *    trapped ports retain hardware/shadow semantics on lean exits. */
    war2_alt_enter(); dosvm_fullscreen_poll();
    v->fullscreen_parked = false; /* resume the modeled guest after entry */
    CHECK(v->fullscreen && fs_display && !fullscreen_linear && dosvm_vga_ports_batchable(v));
    CHECK(fs_entry_requests == requests + 1);
    /* 2. 4F02h BX=0101h retains ownership; explicitly switch to the window
     * to exercise the rest of this window/palette replay. */
    struct v86_frame f = vf(0x4F02, 0x0101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && !v->fullscreen_hold);
    CHECK(v->vbe_mode == 0x101 && !v->vbe_linear && v->fullscreen && fs_display);
    CHECK(!fullscreen_return && dosvm_vga_ports_batchable(v));
    v->fullscreen_parked=true; CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(!v->fullscreen && !v->fullscreen_hold && !fs_display && !v->fullscreen_error);
    /* The title screen through the bank window: banks 0 and 2. */
    CHECK(v->video_direct==VIDEO_BANK || dosvm_vga_retry(v, 0xA0000, 0x30000, false)); vbe_window_maps(v, 0);
    vbe_window_store(v, 0x100, 0x21);
    f = vf(0x4F05, 0, 0, 2); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    vbe_window_maps(v, 2); vbe_window_store(v, 0x200, 0x22);
    /* 3. Alt+Enter on the 101h screen: VBE full screen, linear transport,
     *    RAM buffer kept (windowed mode), forced flush at entry. */
    war2_alt_enter(); dosvm_fullscreen_poll();
    CHECK(v->fullscreen && fs_display && fullscreen_linear && !v->vbe_direct.pages);
    CHECK(fs_entry_requests == requests + 2 && dosvm_vga_ports_batchable(v) && !fullscreen_frame_seen);
    CHECK(fs_linear[0x100] == 0x21 && fs_linear[2 * 65536 + 0x200] == 0x22);
    /* 4. The first guest frame while BOOT.LOG does not drain: the poll that
     *    sees it neither waits nor stops the transport. */
    CHECK(dosvm_vga_retry(v, 0xA0000, 0x30000, false)); vbe_window_maps(v, 2);
    vbe_window_store(v, 0x300, 0x23);
    fs_checkpoint_wait_ms = BOOTLOG_SYNC_TIMEOUT_MS;
    uint64_t before = g_ticks; unsigned records = fs_records;
    dosvm_fullscreen_poll();
    uint64_t waited = g_ticks - before;
    CHECK(fullscreen_frame_seen && fs_linear[2 * 65536 + 0x300] == 0x23);
    vbe_window_store(v, 0x301, 0x24); dosvm_fullscreen_poll();
    fs_checkpoint_wait_ms = 0;
    CHECK(fs_linear[2 * 65536 + 0x301] == 0x24 && v->fullscreen);
    printf("T23 c42f556e war2 first frame: display worker waited %llu ms (sync timeout %u ms), records=%u\n",
           (unsigned long long)waited, BOOTLOG_SYNC_TIMEOUT_MS, fs_records - records);
    CHECK(!waited && fs_records == records + 1);
    /* 5. One full palette load per retrace: the scalar control takes 769
     *    exits; the fx-27 lean exit and DAC burst apply as in the window. */
    unsigned scalar = war2_palette(v, 1, true);
    unsigned lean0 = v->perf.lean_exits, dac0 = v->perf.dac_batched;
    unsigned exits = war2_palette(v, 2, false);
    printf("T23 c42f556e war2 VBE full-screen palette load: %u exits (scalar control %u), lean=%u dac_batched=%u\n",
           exits, scalar, v->perf.lean_exits - lean0, v->perf.dac_batched - dac0);
    CHECK(scalar == 769 && exits <= 2 && v->perf.dac_batched - dac0 >= 760);
    /* The poll loads the new palette into the adapter's 8-bit CLUT (the
     *    fake card keeps six bits per entry). */
    dosvm_fullscreen_poll();
    for (unsigned i = 0; i < 256; i++) for (unsigned k = 0; k < 3; k++) {
        unsigned c = v->vga.dac[i][k];
        CHECK(fs_card.dac[i][k] == (uint8_t)(((c << 2) | (c >> 4)) & 63));
    }
    /* 6. Alt+Enter: hotkey return; the game continues in its window. */
    war2_alt_enter(); dosvm_fullscreen_poll();
    CHECK(!v->fullscreen && !fs_display && !v->fullscreen_hold && !v->fullscreen_suspended && !v->fullscreen_error);
    CHECK(v->fullscreen_cause == DOSVM_FS_HOTKEY && v->info.state < DOSVM_STOPPING);
    vbe_window_maps(v, 2);                    /* the bank window stayed open */
    uint8_t byte = 0; CHECK(!dosvm_read(v, 0xA0301, &byte, 1) && byte == 0x24);
    CHECK(war2_palette(v, 3, false) <= 2);
    /* 7. A screen that only changes its palette keeps full screen past the
     *    5 s first-frame watchdog (the DAC change is the guest's store). */
    war2_alt_enter(); dosvm_fullscreen_poll();
    CHECK(v->fullscreen && fullscreen_linear && !fullscreen_frame_seen);
    CHECK(war2_palette(v, 4, false) <= 2);
    g_ticks += 6000;
    dosvm_fullscreen_poll();
    CHECK(v->fullscreen && fs_display && fullscreen_frame_seen && !v->fullscreen_error);
    CHECK(!dosvm_fullscreen_leave(key, false) && !fs_display && !v->fullscreen);
    /* 8. Codex review of 1bb063bd0, P2: a loop that only rewrites a CRTC
     *    register (cursor location 0Eh; vga.display_changes counts it) while
     *    its sampled CS:IP keeps moving is no frame: it loads nothing into
     *    the adapter and the absolute first-frame watchdog returns it. */
    war2_alt_enter(); dosvm_fullscreen_poll();
    CHECK(v->fullscreen && fullscreen_linear && !fullscreen_frame_seen);
    unsigned busy_ms = 0, loads = fs_card.changes;
    for (; busy_ms <= FS_FIRST_FRAME_MAX_MS && v->fullscreen; busy_ms += 100) {
        uint32_t changes = v->vga.display_changes;
        port_out(v, 0x3D4, 1, 0x0E); port_out(v, 0x3D5, 1, v->vga.crtc[0x0E] ^ 1u);
        CHECK(v->vga.display_changes != changes);
        dosvm_fullscreen_progress(v, 0x3000, busy_ms);
        g_ticks += 100; dosvm_fullscreen_poll();
    }
    printf("T23 c42f556e war2 CRTC-only busy loop in VBE full screen: returned after %u ms, cause=%u error=%d, adapter writes=%u\n",
           busy_ms, v->fullscreen_cause, v->fullscreen_error, fs_card.changes - loads);
    CHECK(!v->fullscreen && !fs_display && busy_ms >= FS_FIRST_FRAME_MAX_MS &&
          busy_ms <= FS_FIRST_FRAME_MAX_MS+200 && fs_card.changes == loads);
    CHECK(v->fullscreen_cause == DOSVM_FS_FIRST_FRAME_TIMEOUT && v->fullscreen_error == -ETIMEDOUT);
    /* fx-fsframe: restoration/redraw and identical DAC stores cannot retry.
     * A genuinely new palette frame can, just as it can earn the original
     * VBE first-frame credit. CRTC writes above never supplied that credit. */
    struct ciuki_rect retry_damage;
    dosvm_vga_present(v,capture_row,frame_buffer,g_ticks,&retry_damage);
    CHECK(v->fullscreen_retry && v->fullscreen_error==-ETIMEDOUT);
    (void)war2_palette(v,4,false);
    CHECK(v->fullscreen_retry && v->fullscreen_error==-ETIMEDOUT);
    (void)war2_palette(v,5,false);
    CHECK(!v->fullscreen_retry && !v->fullscreen_error);
    fs_expected_owner = 0; fs_vbe_available = available;
    (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
    destroy(v, true); empty();
    puts("PASS T23 c42f556e war2: 13h full screen, 4F02h 0101h retained lease, explicit leave to banked window, VBE full screen with "
         "lean/burst palette loads, non-blocking first-frame record, palette-only first frame, hotkey return to the window, "
         "CRTC-only loop returned by the first-frame watchdog");
}
/* Codex review of 1bb063bd0, P1: in a linear VBE full screen with a direct
 * LFB lease the VM's PTEs name the provider's framebuffer (T23 BAR
 * E8000000h), which P2V does not map. The fast paths enabled for a VBE full
 * screen (lean exit fetch, DAC burst loads) must not dereference it: a
 * palette loop reading its table from the leased buffer and the same loop
 * executed from it. On 1bb063bd0 both read P2V(E80xxxxxh) (host: outside the
 * RAM model). */
static unsigned lease_quake_code(uint8_t code[64])
{
    unsigned n = 0;
    code[n++] = 0xBA; code[n++] = 0xC8; code[n++] = 3; code[n++] = 0; code[n++] = 0;   /* mov edx,3C8h */
    code[n++] = 0x31; code[n++] = 0xC0;                                               /* xor eax,eax */
    code[n++] = 0xEE;                                                                 /* out dx,al */
    code[n++] = 0x31; code[n++] = 0xFF;                                               /* xor edi,edi */
    unsigned loop = n;
    code[n++] = 0x0F; code[n++] = 0xB6; code[n++] = 0x04; code[n++] = 0x37;           /* movzx eax,[edi+esi] */
    code[n++] = 0x89; code[n++] = 0xD9;                                               /* mov ecx,ebx */
    code[n++] = 0xD3; code[n++] = 0xF8;                                               /* sar eax,cl */
    code[n++] = 0xBA; code[n++] = 0xC9; code[n++] = 3; code[n++] = 0; code[n++] = 0;   /* mov edx,3C9h */
    code[n++] = 0xEE;                                                                 /* out dx,al */
    code[n++] = 0x47;                                                                 /* inc edi */
    code[n++] = 0x81; code[n++] = 0xFF; code[n++] = 0xFF; code[n++] = 2; code[n++] = 0; code[n++] = 0;
    code[n++] = 0x7E; code[n] = (uint8_t)(loop - (n + 1)); n++;                       /* jng loop */
    code[n++] = 0x90;
    return n;
}
static void test_vbe_native_lease_fast_paths(void)
{
    static uint8_t mmio[DOS_VBE_BYTES];
    bool available = fs_vbe_available;
    window_fixtures(); fs_vbe_available = fs_direct_available = true;
    fs_direct_phys = 0xE8000000u; fs_direct_cache = 0; fs_direct_mmio = mmio; fs_direct_bad = 0;
    (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
    struct dosvm *v = fx27_vm(true);
    struct dosvm_key key = dosvm_key(v); v->owner_pid = 10; fs_expected_owner = v;
    CHECK(dosvm_input_focus(key, true)); v->fullscreen_parked = true;
    struct v86_frame f = vf(0x4F02, 0x4101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && v->vbe_linear);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_direct.pages && dosvm_vga_ports_batchable(v));
    uint32_t pte = 0;
    CHECK(as_lookup(&v->as, v->vbe_buffer.base, &pte) == fs_direct_phys && (pte & PTE_BORROWED) && (pte & PTE_U));
    uint8_t code[64], source[768];
    unsigned n = lease_quake_code(code);
    /* 1. Code in RAM, palette table in the leased framebuffer. */
    for (unsigned i = 0; i < 768; i++) source[i] = (uint8_t)(i * 7 + 1);
    uint32_t table = v->vbe_buffer.base + 0x10000;
    CHECK(!dosvm_write(v, table, source, sizeof(source)) && !memcmp(mmio + 0x10000, source, sizeof(source)));
    CHECK(!dosvm_write(v, 0x30000, code, n));
    cur.tf.eip = 0x30000; cur.tf.esi = table; cur.tf.ebx = 2;
    unsigned lean0 = v->perf.lean_exits;
    unsigned data_exits = fx27_run(v, 0x30000 + n - 1, 100000, false);
    for (unsigned i = 0; i < 768; i++) CHECK(v->vga.dac[i / 3][i % 3] == (uint8_t)(source[i] >> 2));
    unsigned data_lean = v->perf.lean_exits - lean0;
    /* 2. The same loop executed from the leased framebuffer, table in RAM. */
    for (unsigned i = 0; i < 768; i++) source[i] = (uint8_t)(255 - i * 3);
    uint32_t text = v->vbe_buffer.base + 0x20000;
    CHECK(!dosvm_write(v, text, code, n) && !memcmp(mmio + 0x20000, code, n));
    CHECK(!dosvm_write(v, 0x40000, source, sizeof(source)));
    cur.tf.eip = text; cur.tf.esi = 0x40000; cur.tf.ebx = 2;
    lean0 = v->perf.lean_exits;
    unsigned text_exits = fx27_run(v, text + n - 1, 100000, false);
    for (unsigned i = 0; i < 768; i++) CHECK(v->vga.dac[i / 3][i % 3] == (uint8_t)(source[i] >> 2));
    printf("Codex P1 leased LFB at %08x: table in the lease %u exits (lean %u), code in the lease %u exits (lean %u)\n",
           fs_direct_phys, data_exits, data_lean, text_exits, v->perf.lean_exits - lean0);
    CHECK(text_exits == 769 && v->perf.lean_exits == lean0);   /* the ordinary path fetches through the alias */
    CHECK(!dosvm_fullscreen_leave(key, false) && !fs_display && !v->vbe_direct.pages);
    uint8_t byte = 0; CHECK(!dosvm_read(v, table, &byte, 1) && byte == (uint8_t)(0 * 7 + 1)); /* copied back */
    fs_direct_mmio = 0; fs_direct_available = false; fs_expected_owner = 0; fs_vbe_available = available;
    (void)dosvm_fullscreen_input(INPUT_RESYNC, 0, 0);
    destroy(v, true); empty();
    puts("PASS Codex P1 direct LFB lease outside P2V: lean exits and DAC bursts never read borrowed pages");
}
static void test_vbe_window(void)
{
    bool available = fs_vbe_available; fs_vbe_available = false;
    struct dosvm *v; CHECK(!dosvm_create(0, &v)); /* default VM: room for the 4 MiB buffer */
    /* 4F00h: VBE 3.0, 4 MiB, the mode list with 101h. */
    struct v86_frame f = vf(0x4F00, 0, 0, 0); f.es = 0x2000;
    CHECK(!dosvm_write(v, 0x20000, "VBE2", 4));
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    uint8_t info[512];
    CHECK(!dosvm_read(v, 0x20000, info, sizeof(info)));
    CHECK(!memcmp(info, "VESA", 4) && vm_u16(info + 4) == 0x300 && vm_u16(info + 18) == 64);
    uint8_t list[8]; CHECK(!dosvm_read(v, vm_far(vm_u32(info + 14)), list, sizeof(list)));
    CHECK(vm_u16(list) == 0x101 && vm_u16(list + 2) == 0x103 && vm_u16(list + 4) == 0x111 && vm_u16(list + 6) == 0x114);
    char product[16]; CHECK(!dosvm_read(v, vm_far(vm_u32(info + 26)), product, sizeof(product)));
    CHECK(!strcmp(product, "CiukiOS VBE"));
    /* 4F01h 101h: windowed and linear, window A 64 KiB at A000h, WinFuncPtr. */
    f = vf(0x4F01, 0, 0x101, 0); f.es = 0x2000;
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && !dosvm_read(v, 0x20000, info, 256));
    CHECK(vm_u16(info) == 0x009B && info[2] == 7 && !info[3] && vm_u16(info + 4) == 64 && vm_u16(info + 6) == 64);
    CHECK(vm_u16(info + 8) == 0xA000 && !vm_u16(info + 10) && vm_u32(info + 12) == 0xF0000104);
    CHECK(vm_u16(info + 16) == 640 && vm_u16(info + 18) == 640 && vm_u16(info + 20) == 480);
    CHECK(info[24] == 1 && info[25] == 8 && info[26] == 1 && info[27] == 4 && info[29] == 11 && info[30] == 1);
    CHECK(vm_u32(info + 40) == DOS_VBE_PHYS);
    f = vf(0x4F01, 0, 0x111, 0); f.es = 0x2000;
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && !dosvm_read(v, 0x20000, info, 256));
    CHECK(vm_u16(info) == 0x00BB && info[25] == 16 && info[27] == 6 && info[31] == 5 && info[32] == 11);
    /* The direct-call window function: mov ax,4F05h; pushf; call far F000:0100; retf. */
    static const uint8_t stub[] = {0xB8, 0x05, 0x4F, 0x9C, 0x9A, 0x00, 0x01, 0x00, 0xF0, 0xCB};
    uint8_t rom[sizeof(stub) + 4]; CHECK(!dosvm_read(v, 0xF0100, rom, sizeof(rom)));
    CHECK(rom[0] == 0xCD && rom[1] == 0xFE && rom[2] == 0xCF && !memcmp(rom + 4, stub, sizeof(stub)));
    /* 4F0Ah: the real-mode pointer and length of the protected-mode table:
     * SetWindow at 8, SetDisplayStart at 12h, SetPrimaryPalette at 1Ch, no
     * ports/memory sub-table. BL other than 0 fails. fx-dosvesa2: each entry
     * far-calls its host stub (CALL 1FFFh:127h/128h/129h), never INT 10h. */
    f = vf(0x4F0A, 0, 0, 0); f.es = 0x1234; f.tf.edi = 0x5678;
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && f.es == 0xF000 &&
          (uint16_t)f.tf.edi == DOSVM_VBE_PM_TABLE && (uint16_t)f.tf.ecx == sizeof(vbe_pm_table));
    uint8_t pm[sizeof(vbe_pm_table)]; CHECK(!dosvm_read(v, 0xF0000 + DOSVM_VBE_PM_TABLE, pm, sizeof(pm)));
    CHECK(vm_u16(pm) == 8 && vm_u16(pm + 2) == 0x12 && vm_u16(pm + 4) == 0x1C && vm_u16(pm + 6) == sizeof(vbe_pm_table)-4);
    static const uint8_t set_window[] = {0x50, 0x9A, 0x27, 0x01, 0x00, 0x00, 0xFF, 0x1F, 0x58, 0xC3};
    CHECK(!memcmp(pm + 8, set_window, sizeof(set_window)) && pm[0x12] == 0x50 && pm[sizeof(vbe_pm_table)-5] == 0xC3);
    CHECK(vm_u16(pm + 0x13 + 1) == DPMI_PM_VBE_START && vm_u16(pm + 0x13 + 5) == DPMI_HOST_CS &&
          vm_u16(pm + 0x1D + 1) == DPMI_PM_VBE_PALETTE && vm_u16(pm + 0x1D + 5) == DPMI_HOST_CS);
    for (unsigned i = 0; i + 1 < sizeof(vbe_pm_table); i++) CHECK(pm[i] != 0xCD || pm[i + 1] != 0x10);
    f = vf(0x4F0A, 1, 0, 0); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x014F);
    /* No window yet: 4F05h fails outside a VBE mode. */
    f = vf(0x4F05, 0, 0, 1); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x014F);
    /* 4F02h 101h without D14: the windowed model, bank 0 mapped at once. */
    f = vf(0x4F02, 0x0101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && v->vbe_mode == 0x101 && !v->vbe_linear);
    CHECK(v->vbe_buffer.used && v->vbe_buffer.pages == 1024);
    vbe_window_maps(v, 0);
    f = vf(0x4F03, 0, 0, 0); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.ebx == 0x0101);
    port_out(v, 0x3C8, 1, 7); port_out(v, 0x3C9, 1, 63); port_out(v, 0x3C9, 1, 0); port_out(v, 0x3C9, 1, 0);
    port_out(v, 0x3C8, 1, 9); port_out(v, 0x3C9, 1, 0); port_out(v, 0x3C9, 1, 0); port_out(v, 0x3C9, 1, 63);
    struct ciuki_rect damage;
    memset(frame_buffer, 0xEE, sizeof(frame_buffer));
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks, &damage) == 1 && damage.height == 480);
    CHECK(vbe_window_pixel(0, 0) == 0 && vbe_window_pixel(639, 479) == 0);
    /* Bank 0 store: pixel (10,1) = offset 650. */
    vbe_window_store(v, 650, 7);
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks + 100, &damage) == 1);
    CHECK(vbe_window_pixel(10, 1) == 0xFF0000 && damage.dst_y <= 1 && damage.dst_y + damage.height > 1);
    /* 4F05h: set and get window A; window B and out-of-range banks fail. */
    f = vf(0x4F05, 0, 0, 1); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    vbe_window_maps(v, 1);
    f = vf(0x4F05, 0x0100, 0, 0); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && (uint16_t)f.tf.edx == 1);
    f = vf(0x4F05, 0x0001, 0, 2); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x014F);
    f = vf(0x4F05, 0, 0, 64); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x014F && v->vbe_bank == 1);
    /* Bank 1 store at window offset 0x100: buffer 65792 = pixel (512,102);
     * the bank switch carried bank 0's D pages, not new damage. */
    vbe_window_store(v, 0x100, 9);
    uint8_t byte = 0; CHECK(!dosvm_read(v, v->vbe_buffer.base + 65536 + 0x100, &byte, 1) && byte == 9);
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks + 200, &damage) == 1);
    CHECK(vbe_window_pixel(512, 102) == 0x0000FF && vbe_window_pixel(10, 1) == 0xFF0000);
    CHECK(damage.dst_y <= 102 && damage.dst_y + damage.height > 102);
    /* A kernel store into the window (a DOS read into A000h) lands in the
     * current bank and is damage for the presenter. */
    uint8_t row[4] = {7, 7, 7, 7};
    CHECK(!dosvm_write(v, 0xA0000 + 640 * 2, row, sizeof(row)));
    CHECK(!dosvm_read(v, v->vbe_buffer.base + 65536 + 1280, &byte, 1) && byte == 7);
    CHECK(dosvm_vga_present(v, capture_row, frame_buffer, g_ticks + 300, &damage) == 1);
    CHECK(vbe_window_pixel(256, 104) == 0xFF0000 && vbe_window_pixel(259, 104) == 0xFF0000);
    CHECK(!dosvm_read(v, 0xA0000 + 0x100, &byte, 1) && byte == 9);
    /* PTEs replaced behind the window (a full-screen aperture restore): the
     * next guest access maps it again instead of reaching the VGA planes. */
    dosvm_vga_sync(v, true);
    CHECK(!v->video_direct && !(*window_pte(v, 0xA0000) & PTE_U));
    CHECK(dosvm_vga_retry(v, 0xA0005, 0x30000, false));
    vbe_window_maps(v, 1);
    CHECK(!dosvm_vga_retry(v, 0xA0005, 0x30000, false)); /* already mapped: no retry loop */
    CHECK(!dosvm_vga_retry(v, 0xB8000, 0x30000, false));
    /* DPMI 0800h maps the private linear token without a native provider. */
    v->dpmi.clients = 1;
    f = vf(0x0800, DOS_VBE_PHYS >> 16, 0, 0); f.tf.esi = 16;
    CHECK(!dosvm_vbe_map(v, &f, 0x0800) && (((f.tf.ebx & 65535) << 16) | (f.tf.ecx & 65535)) == v->vbe_buffer.base);
    f = vf(0x0801, v->vbe_buffer.base >> 16, v->vbe_buffer.base & 65535, 0);
    CHECK(!dosvm_vbe_map(v, &f, 0x0801)); v->dpmi.clients = 0;
    /* D14: the linear model closes the window; 4F05h then fails with 03h. */
    f = vf(0x4F02, 0xC101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && v->vbe_linear && !v->video_direct);
    CHECK(!(*window_pte(v, 0xA0000) & PTE_U) && !dosvm_vga_retry(v, 0xA0000, 0x30000, false));
    f = vf(0x4F03, 0, 0, 0); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.ebx == 0xC101);
    f = vf(0x4F05, 0, 0, 1); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x034F);
    /* Back to the windowed model, then a VGA mode: the BIOS clears the VGA
     * planes, the window closes and A0000h is the VGA model again. */
    f = vf(0x4F02, 0x8101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && !v->vbe_linear);
    vbe_window_maps(v, 0);
    CHECK(!dosvm_read(v, v->vbe_buffer.base + 650, &byte, 1) && byte == 7); /* D15: memory kept */
    v->vga.plane[0][0] = 0x5A;
    int10(v, 0x13, 0, 0, 0);
    CHECK(!v->vbe_mode && v->video_direct != VIDEO_BANK && !v->vga.plane[0][0]);
    CHECK((*window_pte(v, 0xA0000) & ~0xFFFu) != dosvm_vbe_frame(v, 0));
    byte = 0x33; CHECK(!dosvm_write(v, 0xA0000, &byte, 1) && cvga_peek_vram(&v->vga, 0xA0000) == 0x33);
    /* Teardown with the window open: the alias is closed before the
     * address space frees the buffer frames (no double free). */
    f = vf(0x4F02, 0x0103, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && v->vbe_mode == 0x103);
    f = vf(0x4F05, 0, 0, 7); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    vbe_window_maps(v, 7);
    destroy(v, true); empty();

    /* Full-screen entry without a provider stays windowed (unchanged). */
    window_fixtures();
    struct ciuki_dosvm_command w; CHECK(!create_window(0, "VBE window", &w));
    struct dosvm_key key = {w.id, w.generation}; v = dosvm_lookup(key);
    CHECK(dosvm_input_focus(key, true)); v->fullscreen_parked = true;
    f = vf(0x4F02, 0x0101, 0, 0); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    CHECK(dosvm_fullscreen_enter(key) == DISPLAY_FULLSCREEN_WINDOWED && !v->fullscreen);
    vbe_window_maps(v, 0);
    /* With a native provider the windowed mode uses the linear full-screen
     * path: the window reopens on the first access and its D pages reach
     * the native frame buffer through the flush. */
    fs_vbe_available = true;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->video_direct);
    CHECK(dosvm_vga_retry(v, 0xA1000, 0x30000, false));
    vbe_window_maps(v, 0);
    vbe_window_store(v, 0x1000, 0x42);
    dosvm_fullscreen_poll(); CHECK(fs_linear[0x1000] == 0x42);
    f = vf(0x4F05, 0, 0, 2); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    vbe_window_maps(v, 2);
    vbe_window_store(v, 3, 0x24);
    dosvm_fullscreen_poll(); CHECK(fs_linear[2 * 65536 + 3] == 0x24);
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen && !fs_display);
    vbe_window_maps(v, 2);
    /* 101-dosvid2 direct LFB lease (merge 2026-10-25): a windowed mode never
     * borrows the provider's LFB; it keeps the RAM buffer, the bank window
     * and the copy flush. */
    fs_direct_available = true; fs_direct_phys = 0x300000; fs_direct_cache = 0; fs_expected_owner = v;
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->vbe_direct.pages && !v->video_direct);
    CHECK(dosvm_vga_retry(v, 0xA0000, 0x30000, false));
    vbe_window_maps(v, 2);
    vbe_window_store(v, 7, 0x55);
    dosvm_fullscreen_poll(); CHECK(fs_linear[2 * 65536 + 7] == 0x55 && !v->vbe_direct.pages);
    CHECK(!dosvm_fullscreen_leave(key, false) && !v->fullscreen);
    /* The linear model (D14, memory kept) takes the lease; no bank window. */
    f = vf(0x4F02, 0xC101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && v->vbe_linear && !v->video_direct);
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && v->vbe_direct.pages);
    CHECK(!dosvm_vbe_frame(v, 0) && !dosvm_vga_retry(v, 0xA0000, 0x30000, false));
    f = vf(0x4F05, 0, 0, 1); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x034F);
    *(uint8_t *)P2V(fs_direct_phys + 2 * 65536 + 9) = 0x66;   /* a guest store through the lease */
    /* A windowed mode set in full screen (D15): the lease is revoked with
     * its copy-back before the mode changes, and ownership stays full screen.
     * Explicitly leave next to verify the window's retained RAM copy. */
    f = vf(0x4F02, 0x8101, 0, 0);
    CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F && !v->vbe_linear);
    CHECK(!v->vbe_direct.pages && !v->vbe_direct.copying && !v->fullscreen_hold);
    CHECK(v->fullscreen && !fullscreen_return && fs_display);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(!v->fullscreen && !v->fullscreen_hold && !fs_display);
    CHECK(v->video_direct==VIDEO_BANK || dosvm_vga_retry(v, 0xA0000, 0x30000, false));
    vbe_window_maps(v, 0);
    f = vf(0x4F05, 0, 0, 2); CHECK(!dosvm_vga_bios(v, &f) && (uint16_t)f.tf.eax == 0x004F);
    vbe_window_maps(v, 2);
    uint8_t leased = 0; CHECK(!dosvm_read(v, 0xA0009, &leased, 1) && leased == 0x66);
    CHECK(!dosvm_read(v, 0xA0007, &leased, 1) && leased == 0x55);
    fs_direct_available = false; fs_expected_owner = 0;
    /* Review P2: banked mode -> native full screen -> reopened bank -> mode
     * 13h -> full-screen return. The VGA mode set closes the bank window
     * itself (nothing else touches A0000h in a VBE full screen), so a native
     * mode 13h store after the return faults into the VGA path instead of
     * landing in the old VBE bank. */
    CHECK(!dosvm_fullscreen_enter(key) && v->fullscreen && !v->video_direct);
    CHECK(dosvm_vga_retry(v, 0xA0000, 0x30000, false));
    vbe_window_maps(v, 2);
    vbe_window_store(v, 0x20, 0x5E);                             /* a pending bank store */
    uint8_t banked = 0; CHECK(!dosvm_read(v, v->vbe_buffer.base + 2 * 65536 + 5, &banked, 1));
    int10(v, 0x13, 0, 0, 0);
    CHECK(!v->vbe_mode && v->video_direct != VIDEO_BANK && !v->fullscreen_hold && v->fullscreen);
    for (unsigned page = 0; page < 16; page++) {
        uint32_t address=0xA0000+page*PAGE_SIZE;
        uint32_t pte=*window_pte(v,address);
        CHECK((pte&PTE_U) && (pte&~0xFFFu)==address);
    }
    CHECK(*vbe_pte(v, 32) & PTE_D); /* bank store harvested before the mode changes */
    hardware=card_bus; vga_hardware_load(&v->vga,&hardware);
    CHECK(!dosvm_fullscreen_leave(key,false));
    CHECK(!v->fullscreen && !v->fullscreen_hold && !fs_display);
    CHECK(!(*window_pte(v, 0xA0000) & PTE_U) && (*window_pte(v, 0xA0000) & ~0xFFFu) == v->frames[0xA0]);
    CHECK(dosvm_vga_retry(v, 0xA0005, 0x30000, false) && v->video_direct == VIDEO_LINEAR);
    linear_store(v, 5, 0x3C);                                    /* native mode 13h store */
    dosvm_vga_sync(v, true);
    CHECK(cvga_peek_vram(&v->vga, 0xA0005) == 0x3C);
    uint8_t unchanged = 0;
    CHECK(!dosvm_read(v, v->vbe_buffer.base + 2 * 65536 + 5, &unchanged, 1) && unchanged == banked);
    CHECK(!dosvm_read(v, v->vbe_buffer.base + 2 * 65536 + 0x20, &unchanged, 1) && unchanged == 0x5E);
    struct ciuki_dosvm_command close = command_for(key.id, key.generation);
    CHECK(!finish_test_vm(&close, sizeof(close))); empty();
#ifdef CIUKI_DOSVM_GUEST_CPU
    vbe_window_function_cpu();
#endif
    fs_vbe_available = available;
    puts("PASS war2vbe windowed VBE without a native provider: 4F00h/4F01h/4F02h/4F03h/4F05h, WinFuncPtr stub, bank aliasing, "
         "window and kernel stores presented with the DAC palette, linear/VGA returns, teardown, native full-screen flush, "
         "direct LFB lease for linear modes only with its copy-back seen through the bank window, "
         "VGA mode set in a VBE full screen closes the bank window");
}
