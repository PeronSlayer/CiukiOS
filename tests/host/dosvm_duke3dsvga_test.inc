/* fx-duke3dsvga: production VBE/DPMI and audio lifecycle, no game payload.
 * Included after the EXEC-return, display and mixer fixtures.
 * SPDX-License-Identifier: GPL-2.0-only */
static void duke_map(struct dosvm *v, uint32_t address, uint32_t bytes, bool ok)
{
    cur.tf.ebx=0x004B0000u|(address>>16);cur.tf.ecx=address&65535u;
    cur.tf.esi=0x004B0000u|(bytes>>16);cur.tf.edi=bytes&65535u;
    int31(v,0x0800);CHECK(cf()!=ok);
    if (ok) CHECK((((cur.tf.ebx&65535u)<<16)|(cur.tf.ecx&65535u))==
                  v->vbe_buffer.base+address-DOS_VBE_PHYS);
}
static void test_duke_svga_mapping(void)
{
    struct ciuki_boot_info saved=g_boot;
    /* QEMU legacy inventory, T23 3 MiB frame, QEMU 16 MiB VRAM. */
    for (unsigned profile=0;profile<3;profile++) for (unsigned bits=0;bits<2;bits++) {
        memset(&g_boot.display,0,sizeof(g_boot.display));edid_inventory=profile!=0;
        if (edid_inventory) {
            g_boot.display.tag=CBI_DISPLAY_TAG;g_boot.display.size=sizeof(g_boot.display);
            g_boot.display.mode_count=1;
            g_boot.display.modes[0]=(struct ciuki_boot_display_mode){0x118,1024,768,32,4096,1,0};
            g_boot.panel_width=1024;g_boot.panel_height=768;g_boot.vbe_mode=0x118;
            g_boot.fb_phys=profile==1 ? 0xE8000000u : 0xFD000000u;
            if (profile==2) g_boot.display.vram_bytes=16u*1024*1024;
        }
        struct dosvm *v=dpmi_vm_commitment(true,DOSVM_LOW_CAP+VM_POOL_CAP);v86_start();enter(v,bits);
        if (profile==2) {
            /* A game has already consumed half the pool. Retaining all
             * 16 MiB of host VRAM would fail, while the guest's 4 MiB fits. */
            struct vm_block program;
            CHECK(dosvm_pool_alloc(v,&program,12u*1024*1024));
            CHECK(v->vbe_bytes==4u*1024*1024 && !v->vbe_buffer.used);
            v->vbe_bytes=g_boot.display.vram_bytes;
            duke_map(v,DOS_VBE_PHYS,0x003FFFFF,false);
            CHECK(!v->vbe_buffer.used);v->vbe_bytes=4u*1024*1024;
        }
        uint8_t info[512];const unsigned modes[]={0x101,0x103,0x140};
        for (unsigned mode=0;mode<(profile ? 3u : 2u);mode++) {
            struct v86_frame f=vf(0x4F01,0,modes[mode],0);f.es=0x2000;
            CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
            CHECK(!dosvm_read(v,0x20000,info,256) && vm_u32(info+40)==DOS_VBE_PHYS);
            uint32_t token=vm_u32(info+40);
            f=vf(0x4F02,0x4000|modes[mode],0,0);
            CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
            /* Exact trial registers: size is bytes, not an inclusive limit. */
            if (profile==1 && !mode) {
                unsigned capacity=v->vbe_bytes;v->vbe_bytes=3u*1024*1024;
                duke_map(v,token,0x003FFFFF,false);v->vbe_bytes=capacity;
            }
            duke_map(v,token,0x003FFFFF,true);
            duke_map(v,token,0x00400000,true); /* Quake's fixed aperture */
            CHECK(v->vbe_buffer.bytes==v->vbe_bytes && v->vbe_bytes>=0x400000);
            uint8_t tail=0xA7,read=0;
            CHECK(!dosvm_write(v,v->vbe_buffer.base+0x3FFFFE,&tail,1));
            CHECK(!dosvm_read(v,v->vbe_buffer.base+0x3FFFFE,&read,1) && read==tail);
            cur.tf.ebx=v->vbe_buffer.base>>16;cur.tf.ecx=v->vbe_buffer.base&65535u;
            int31(v,0x0801);CHECK(!cf() && v->vbe_mapped[0]);
            int31(v,0x0801);CHECK(!cf() && !v->vbe_mapped[0]);
        }
        duke_map(v,DOS_VBE_PHYS+v->vbe_bytes-1,1,true);
        duke_map(v,DOS_VBE_PHYS+v->vbe_bytes-1,2,false);
        duke_map(v,DOS_VBE_PHYS,0,false);duke_map(v,DOS_VBE_PHYS-1,2,false);
        duke_map(v,0xFFFFF000u,0x2000,false);duke_map(v,0x00100000u,PAGE_SIZE,false);
        duke_map(v,0xE8000000u,PAGE_SIZE,false); /* host BAR is not a guest token */
        cur.tf.ecx=1;int31(v,0x0000);CHECK(!cf());uint16_t sel=(uint16_t)cur.tf.eax;
        cur.tf.ebx=sel;cur.tf.ecx=0x8092;int31(v,0x0009);CHECK(cf());
        cur.tf.ecx=0x80F2;int31(v,0x0009);CHECK(!cf());
        cur.tf.ebx=sel;int31(v,0x0001);CHECK(!cf());
        destroy(v,true);empty();
    }
    edid_inventory=false;g_boot=saved;
    puts("PASS fx-duke3dsvga: 640/800/1024 LFB, trial 003FFFFFh map, 16/32-bit clients, T23/QEMU inventories, exact bounds and selector rights");
}
static void test_duke_svga_lease(void)
{
    window_fixtures();fs_vbe_available=true;fs_direct_available=true;fs_vbe_passthrough=true;
    fs_direct_phys=0xE8000000;fs_direct_cache=0;
    fs_direct_mmio=calloc(1,4u*1024*1024);CHECK(fs_direct_mmio);
    struct dosvm *v;CHECK(!dosvm_create(0,&v));struct dosvm_key key=dosvm_key(v);
    v->owner_pid=10;fs_expected_owner=v;CHECK(dosvm_input_focus(key,true));v->fullscreen_parked=true;
    struct v86_frame f=vf(0x4F02,0x4101,0,0);
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    v->dpmi.clients=1;
    f=vf(0x0800,DOS_VBE_PHYS>>16,0,0);f.tf.esi=0x3F;f.tf.edi=0xFFFF;
    CHECK(!dosvm_vbe_map(v,&f,0x0800));uint32_t linear=v->vbe_buffer.base;
    CHECK(!dosvm_fullscreen_enter(key) && v->vbe_direct.pages);
    f=vf(0x4F01,0,0x101,0);f.es=0x2000;uint8_t info[256];
    CHECK(!dosvm_vbe_bios(v,&f) && (uint16_t)f.tf.eax==0x004F);
    CHECK(!dosvm_read(v,0x20000,info,sizeof(info)) && vm_u32(info+40)==DOS_VBE_PHYS);
    f=vf(0x0800,DOS_VBE_PHYS>>16,0,0);f.tf.esi=0x40;
    CHECK(!dosvm_vbe_map(v,&f,0x0800) && linear==v->vbe_buffer.base);
    CHECK(as_lookup(&v->as,linear,0)==fs_direct_phys);fs_direct_mmio[0]=0x6D;
    CHECK(!dosvm_fullscreen_leave(key,false) && !v->vbe_direct.pages);
    uint8_t retained=0;CHECK(!dosvm_read(v,linear,&retained,1) && retained==0x6D);
    CHECK(as_lookup(&v->as,linear,0)!=fs_direct_phys);
    v->dpmi.clients=0;fs_expected_owner=0;destroy(v,true);empty();
    free(fs_direct_mmio);fs_direct_mmio=0;fs_direct_available=false;fs_vbe_passthrough=false;
    puts("PASS fx-duke3dsvga: fullscreen 4F01h token, stable DPMI address through E8000000h lease and retained RAM after revocation");
}
static void duke_audio_start(struct dosvm *v)
{
    uint8_t pcm[1024];memset(pcm,0xC0,sizeof(pcm));CHECK(!dosvm_write(v,0x30000,pcm,sizeof(pcm)));
    dsp_reset(v);unity(v);dma8(v,1,0x30000,sizeof(pcm)-1,true);
    dsp(v,0x41);dsp(v,0x56);dsp(v,0x22); /* 22050 Hz */
    dsp(v,0xD1);dsp(v,0xC6);dsp(v,0);dsp(v,0xFF);dsp(v,1);
    opl_note(v,0);
    a_out(v,0x331,0x3F);a_out(v,0x330,0x90);a_out(v,0x330,60);a_out(v,0x330,127);
}
static void test_duke_audio_lifetime(void)
{
    {
        struct dosvm *v=dpmi_vm(true);struct vm_block dma;
        CHECK(dosvm_pool_alloc(v,&dma,65536));unsigned pinned=v->memory.pool.pinned;
        dma8(v,1,dma.base,1023,true);dosvm_pool_settle(v);
        CHECK(v->memory.pool.dma_pages[1]==16 && v->memory.pool.pinned==pinned+16);
        dosvm_audio_reset(v);dosvm_pool_settle(v);
        CHECK(!v->memory.pool.dma_pages[1] && v->memory.pool.pinned==pinned);
        destroy(v,true);empty();
    }
    /* Rendered chips and 44.1 kHz lookahead, alongside a second live VM. */
    for (unsigned rate=0;rate<2;rate++) for (unsigned kind=0;kind<3;kind++) {
        vq_begin();audio.caps.output_rate=rate ? 44100 : 48000;
        struct dosvm *v=dpmi_vm(true);v86_start();perfdos_settled(v);v->started=true;v->ticks=g_ticks;
        struct dosvm *peer=audio_vm_create();duke_audio_start(peer);duke_audio_start(v);
        CHECK(!audio_vm_set_gain(dosvm_key(v),73,61,false));
        vq_ticks0=g_ticks; /* perfdos_settled advances the fixture's wall clock */
        vq_run(30);CHECK(first_sound(0)<vq_n && v->audio.sb.x.active && v->audio.q.consumer);
        CHECK(vstats(v).pcm.frames && vstats(v).opl.frames && vstats(peer).pcm.frames);
        uint32_t consumer=v->audio.q.consumer,epoch=vstats(v).epoch;
        uint64_t clock=v->audio.clock,units=v->audio.sb.units;uint16_t dma_pos=v->audio.dma.ch[1].address;
        if (!kind) {
            /* A nested child's EXEC completion must not reset the parent. */
            uint16_t frame[3]={0x123,CODE_SEG,V86_IF|2};
            CHECK(!dosvm_write(v,(STACK_SEG<<4)+0x7EA,frame,sizeof(frame)));
            v->exec_pending=2;v->exec_frame[0].ss=STACK_SEG;v->exec_frame[0].sp=0x6F0;
            v->exec_frame[1].ss=STACK_SEG;v->exec_frame[1].sp=0x7F0;
            cur.tf.cs=IRET_SEG;cur.tf.eip=0;cur.tf.user_ss=STACK_SEG;cur.tf.user_esp=0x7EA;
            step(v,13,0);CHECK(v->exec_pending==1 && v->audio.sb.x.active && vstats(v).epoch==epoch);
            dospipe_session=calloc(1,sizeof(*dospipe_session));CHECK(dospipe_session);
            v->unified=dospipe_session;dospipe_return(v,0,0);
            v->unified=NULL;free(dospipe_session);dospipe_session=NULL;
            CHECK(v->audio.reset_pending && v->audio.sb.x.active);
            idle_wait(v,DOSVM_IDLE_28); /* final shell input, after the whole chain */
            CHECK(!v->audio.sb.x.active && !v->audio.sb.speaker && !v->audio.sb.causes &&
                  !v->sb_irq_dispatch_pending && !v->audio.mpu_uart && !v->audio.mpu_ack);
            for (unsigned i=0;i<8;i++) CHECK(v->audio.dma.ch[i].masked);
            for (unsigned i=0;i<512;i++) CHECK(!v->audio.opl.regs[i]);
            for (unsigned i=0;i<sizeof(v->audio.midi_regs);i++) CHECK(!v->audio.midi_regs[i]);
        } else {
            if (kind==1) v->fullscreen_suspended=true;else v->fullscreen_parked=true;
            ms(1);CHECK(v->audio.suspended);
            clock=v->audio.clock;units=v->audio.sb.units;dma_pos=v->audio.dma.ch[1].address;
        }
        CHECK(v->audio.q.consumer==consumer && !v->audio.q.pcm_count && !v->audio.q.seg_count && !v->audio.q.event_count);
        struct audio_vm_stats before=vstats(v),p_before=vstats(peer);vq_run(30);
        struct audio_vm_stats after=vstats(v),p_after=vstats(peer);
        CHECK(after.pcm.frames==before.pcm.frames && after.opl.frames==before.opl.frames);
        if (p_after.pcm.frames<=p_before.pcm.frames)
            fprintf(stderr,"duke audio rate=%u kind=%u peer pcm=%llu/%llu opl=%llu/%llu clock=%llu pos=%llu units=%llu active=%u error=%u\n",
                    audio.caps.output_rate,kind,(unsigned long long)p_before.pcm.frames,(unsigned long long)p_after.pcm.frames,
                    (unsigned long long)p_before.opl.frames,(unsigned long long)p_after.opl.frames,
                    (unsigned long long)peer->audio.clock,(unsigned long long)peer->audio.sb.pos,
                    (unsigned long long)peer->audio.sb.units,peer->audio.sb.x.active,peer->audio.sb.last_error);
        CHECK(p_after.pcm.frames>p_before.pcm.frames);
        CHECK(after.gain[0]==73 && after.gain[1]==61 && after.epoch!=epoch);
        if (kind) {
            CHECK(v->audio.clock==clock && v->audio.sb.units==units && v->audio.dma.ch[1].address==dma_pos);
            v->fullscreen_suspended=v->fullscreen_parked=false;ms(1);
            CHECK(!v->audio.suspended && v->audio.sb.x.active);
            vq_run(30);CHECK(vstats(v).pcm.frames>after.pcm.frames);
        } else {
            CHECK(!v->audio.sb.x.active && v->audio.sb.units==0);
            duke_audio_start(v);vq_run(30);CHECK(vstats(v).pcm.frames>after.pcm.frames);
        }
        destroy(peer,true);destroy(v,true);vq_end();empty();
    }
    puts("PASS fx-duke3dsvga audio: final shell reset after EXEC, suspension/park silence, DMA freeze/resume, PCM/OPL/MIDI reset, 48/44.1 kHz, gain/consumer and second VM preserved");
}
