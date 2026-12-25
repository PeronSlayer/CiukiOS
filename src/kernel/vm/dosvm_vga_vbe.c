/* VBE with legacy VGA, windowed (banked) and linear modes; pool RAM
 * remains VM-owned and guest physical tokens never grant host memory.
 * A focused window is told the physical mode inventory ahead of the full
 * screen that its first VESA mode set enters (fx-accfail), from the
 * firmware's own answers captured at boot (fx-vbefull, ciuki/vbe_firmware.h).
 * A retained window exposes virtual VGA only.
 * war2vbe (2026-10-25, docs/design/dos-dpmi-contract.md, "VBE modes in the
 * DOS window"): every listed mode works on any display from the VM's own
 * buffer; the window presenter scales it, and a native display mode provider
 * only adds the full-screen path (dosvm_fullscreen.c). 101-dosvid2: in that
 * exclusive full screen a linear (D14) mode may borrow the provider's
 * validated LFB (dosvm_vbe_direct_*); a windowed mode keeps the RAM buffer.
 * Function semantics: VESA BIOS Extension Core Functions 2.0/3.0.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include <ciuki/cpu.h>
#include <ciuki/display.h>
#include <ciuki/mtrr.h>
#include <ciuki/biosvm.h>
#include <ciuki/vbe_timing.h>
#include "dosvm_internal.h"
#include "vbe_coverage.h"

/* Assembled from vbe_pm.inc. Each entry uses the DPMI monitor, including
 * selector validation and physical BIOS palette/retrace on non-VGA cards.
 * Every entry is relocatable and returns with a 32-bit near RET.
 * fx-dosvesa2: entries far-call the host code segment's HLT stubs
 * (DPMI_PM_VBE_*), never INT 10h, which the client's own protected-mode
 * vector (DOS/4GW's) receives first and reflects to real mode. */
static const uint8_t vbe_pm_table[]={
    0x08,0x00,0x12,0x00,0x1C,0x00,0x26,0x00,0x50,0x9A,0x27,0x01,0x00,0x00,0xFF,0x1F,
    0x58,0xC3,0x50,0x9A,0x28,0x01,0x00,0x00,0xFF,0x1F,0x58,0xC3,0x50,0x9A,0x29,0x01,
    0x00,0x00,0xFF,0x1F,0x58,0xC3,0xFF,0xFF,0xFF,0xFF,
};
void dosvm_vbe_init(struct dosvm *v)
{
    /* F3000..F37ff holds the complete 8x8 font; the remaining half of
     * this private, guest-read-only ROM page holds VBE data and the
     * Function 0Ah table that callers copy or call in place. */
    uint8_t *rom=(uint8_t *)P2V(v->frames[0xF3])+0x800;
    /* Build maps 003FFFFFh bytes even for a smaller visible frame. This
     * is virtual adapter capacity, not the host BAR size. Advertise and
     * lazily back the same bounded aperture (fx-duke3dsvga). */
    v->vbe_bytes=4u*1024u*1024u;
    memset(v->vbe_modes,0,sizeof(v->vbe_modes));
    unsigned count=0;
    for (unsigned number=0x100;number<0x200;number++) {
        const struct dos_video_mode *m=dos_video_mode(number);
        bool physical=dos_video_firmware_mode && dos_video_firmware_mode(number);
        if (!m || ((physical || number>=DOS_VBE_DETECTED_FIRST) && dos_video_hardware_available && !dos_video_hardware_available(number))) continue;
        bool duplicate=false;
        for (unsigned old=0x100;old<number;old++) {
            if (!(v->vbe_modes[(old-0x100)/32]&(1u<<(old%32)))) continue;
            const struct dos_video_mode *before=dos_video_mode(old);
            if (before && before->width==m->width && before->height==m->height &&
                before->pitch==m->pitch && before->bpp==m->bpp) { duplicate=true;break; }
        }
        if (duplicate && !physical) continue;
        v->vbe_modes[(number-0x100)/32]|=1u<<(number%32);
        /* The ROM reserves 256 words here, including ten VGA IDs and the
         * terminator. Never overwrite the separate full-screen list. */
        if (count<245) vm_w16(rom+0x100+2*count++,number);
        unsigned bytes=((uint32_t)m->pitch*m->height+65535u)&~65535u;
        if (bytes>v->vbe_bytes) v->vbe_bytes=bytes;
    }
    /* Do not charge the guest pool for all host VRAM (e.g. a 16 MiB
     * Savage aperture). Only the offered virtual capacity is retained;
     * direct scanout still borrows the provider's validated visible pages. */
    const uint16_t vga[]={0,1,2,3,0x0D,0x0E,0x10,0x11,0x12,0x13,0xFFFF};
    for (unsigned i=0;i<ARRAY_SIZE(vga);i++) vm_w16(rom+0x100+2*count++,vga[i]);
    memcpy(rom+0x10,"CiukiOS",8);
    memcpy(rom+0x20,"CiukiOS VBE",12);
    memcpy(rom+0x40,"F3-37",6);
    /* fx-vbefull: the firmware's own identity (VbeInfoBlock OemString,
     * OemVendorName, OemProductName, OemProductRev), for the physical
     * inventory: F000:3E00, 64 bytes each, after the Function 0Ah table. The
     * loader copied at most 63 printable characters of each. */
    if ((g_boot.flags&CBI_F_VBE_CTRL_VALID) && g_boot.display.tag==CBI_DISPLAY_TAG) {
        const char *revision=dos_video_firmware_revision ? dos_video_firmware_revision() : 0;
        const char *text[]={g_boot.display.oem,g_boot.display.vendor,g_boot.display.product,revision ? revision : ""};
        for (unsigned i=0;i<ARRAY_SIZE(text);i++) {
            uint8_t *to=rom+(DOSVM_VBE_FIRMWARE_TEXT-0x3800)+64*i;
            unsigned n=0;
            while (n<63 && text[i][n]) { to[n]=(uint8_t)text[i][n];n++; }
            memset(to+n,0,64-n);
        }
    }
    memcpy(rom+(DOSVM_VBE_PM_TABLE-0x3800),vbe_pm_table,sizeof(vbe_pm_table));
    /* WinFuncPtr (4F01h offset 0Ch), the direct-call window function, in the
     * unused tail of the INT 10h ROM stub slot (F000:0100 is INT FEh; IRET).
     * VBE 1.2 callers load only BH/BL/DX and may not set AX; AX and DX are
     * destroyed (VBE 2.0/3.0, Function 05h notes):
     *   F000:0104  mov ax,4F05h / pushf / call far F000:0100 / retf */
    static const uint8_t window[]={0xB8,0x05,0x4F,0x9C,0x9A,0x00,0x01,0x00,0xF0,0xCB};
    memcpy((uint8_t *)P2V(v->frames[0xF0])+DOSVM_VBE_WINDOW_FUNCTION,window,sizeof(window));
}
/* f3-46: the linear frame buffer is harvested by the presenter and the
 * full-screen flush from other tasks through its PTE dirty bits: its pool
 * pages are pinned resident (and kept out of the global sampler) for the
 * buffer's lifetime, which is the VM's. */
bool dosvm_vbe_backing(struct dosvm *v)
{
    if (v->vbe_buffer.used) return true;
    if (!dosvm_pool_alloc(v,&v->vbe_buffer,v->vbe_bytes ? v->vbe_bytes : DOS_VBE_LEGACY_BYTES)) return false;
    if (!dosvm_pool_pin(v,v->vbe_buffer.base,v->vbe_buffer.pages)) return true;
    dosvm_pool_free(v,&v->vbe_buffer);
    return false;
}
/* war2vbe: the listed modes no longer depend on a native display mode
 * provider (display_fullscreen_supported); the window presents them. */
static bool vbe_available(struct dosvm *v,uint16_t mode)
{
    if (mode<0x100 || mode>=0x200) return false;
    return dos_video_mode(mode) && (v->vbe_modes[(mode-0x100)/32]&(1u<<(mode%32)));
}
static bool vbe_present(const struct dosvm *v)
{
    for (unsigned i=0;i<ARRAY_SIZE(v->vbe_modes);i++) if (v->vbe_modes[i]) return true;
    return false;
}
bool dosvm_vbe_window(const struct dosvm *v,uint32_t linear,uint32_t *buffer)
{
    if (!v->vbe_mode || v->vbe_linear || v->video_bios_active || !v->vbe_buffer.used ||
        linear<0xA0000 || linear>=0xB0000) return false;
    uint32_t offset=(uint32_t)v->vbe_bank*65536u+(linear-0xA0000);
    if (offset>=v->vbe_buffer.bytes) return false;
    *buffer=v->vbe_buffer.base+offset;
    return true;
}
static const cvga_mode_params *vbe_vga_mode(unsigned mode)
{ return mode<=0x13 ? cvga_find_mode(mode) : 0; }
static void vbe_vga_info(uint8_t *info,const cvga_mode_params *m)
{
    bool packed=m->mode==0x13;
    /* Fixed VGA aperture, not a bank-switching or linear framebuffer. */
    vm_w16(info,m->text ? 0x000F : 0x001F); info[2]=6;
    vm_w16(info+4,m->text ? 32 : 64); vm_w16(info+6,m->text ? 32 : 64);
    vm_w16(info+8,m->segment);
    vm_w16(info+16,m->text ? m->columns*2 : packed ? m->width : m->width/8);
    vm_w16(info+18,m->text ? m->columns : m->width);
    vm_w16(info+20,m->text ? m->rows : m->height);
    info[22]=m->text ? m->width/m->columns : 8; info[23]=m->char_height;
    info[24]=m->text || packed ? 1 : 4; info[25]=packed ? 8 : 4;
    info[26]=1; info[27]=m->text ? 0 : packed ? 4 : 3;
    info[29]=m->text ? 7 : packed ? 0 : 0x10000/m->page_bytes-1;
    info[30]=1;
}
static int vbe_output(struct dosvm *v,struct v86_frame *f,const void *data,unsigned bytes)
{
    if (!vm_buffer(v,f->es,f->tf.edi,bytes,true)) return -EFAULT;
    return dosvm_write(v,vm_ptr(f->es,f->tf.edi),data,bytes);
}
/* VBE 06h/07h address the logical framebuffer; physical providers retain
 * their fixed visible pitch. Every viewport must fit a complete image. */
static bool vbe_view_valid(const struct dos_video_mode *m,unsigned pitch,unsigned start,unsigned bytes)
{
    unsigned pixel=(m->bpp+7u)/8u, row=m->width*pixel;
    return pitch>=row && start%pitch+row<=pitch && (start%pitch)%pixel==0 &&
        start<=bytes && (uint64_t)(m->height-1)*pitch+row<=bytes-start;
}
static unsigned vbe_memory(const struct dosvm *v)
{ return v->fullscreen && v->vbe_hardware ? v->vbe_hw_bytes : v->vbe_bytes; }
static unsigned vbe_period(const struct dosvm *v)
{ return v->vbe_frame_us ? v->vbe_frame_us : dos_video_frame_us(dos_video_mode(v->vbe_mode)); }
static int vbe_hardware_call(struct dosvm *v,unsigned ax,unsigned bx,uint32_t cx,uint32_t dx,void *data,unsigned bytes,struct biosvm_regs *out)
{
    struct biosvm_regs r={.eax=ax,.ebx=bx,.ecx=cx,.edx=dx};
    int acquired=dosvm_fullscreen_vbe_begin(v);
    if (acquired<0) return acquired;
    int e=display_fullscreen_vbe(&r,data,bytes);
    dosvm_fullscreen_vbe_end(v,acquired);
    if (!e && out) *out=r;
    return e ? e : (uint16_t)r.eax==0x004F ? 0 : -EOPNOTSUPP;
}
/* fx-e500dos: the firmware's answer to one service of the restore below,
 * whether it ends the full screen or not. The Armada E500 trial (upd13r,
 * boot 152) ended Duke Nukem 3D's 800x600x8 full screen with
 * cause=present-error and no record of the refused function. ax=0000: the
 * firmware was not asked or did not answer. The names are a table so that
 * the hardware-report schema keeps them (scripts/gen_log_schema.py). */
enum vbe_restore_decision {
    VBE_RESTORE_FAULT,VBE_RESTORE_FIXED_DAC,VBE_RESTORE_ADAPTER_WIDTH,
    VBE_RESTORE_MODE_SET_WIDTH,VBE_RESTORE_MODE_SET_START,VBE_RESTORE_QUERIED_WIDTH
};
static const char *const vbe_restore_decisions[]={
    "fault","fixed-dac","adapter-width","mode-set-width","mode-set-start","queried-width"
};
static void vbe_restore_record(const struct dosvm *v,unsigned fn,const struct biosvm_regs *r,int e,enum vbe_restore_decision decision)
{
    klog("[dosvm] vbe_restore vm=%u generation=%u mode=%x fn=%04x ax=%04x bx=%04x error=%d decision=%s",
        v->info.key.id,v->info.key.generation,v->vbe_mode,fn,(unsigned)(uint16_t)r->eax,
        (unsigned)(uint16_t)r->ebx,e,vbe_restore_decisions[decision]);
}
/* fx-e500dos round 2 (review F2): a refused 4F08h set is followed by the
 * 4F08h get (BL=01); the record carries both answers and the width the
 * palette loads then use. get ax=0000: no firmware answer to the get. */
static void vbe_restore_dac_record(const struct dosvm *v,const struct biosvm_regs *set,int e,
    const struct biosvm_regs *get,int ge,unsigned width,enum vbe_restore_decision decision)
{
    klog("[dosvm] vbe_restore vm=%u generation=%u mode=%x fn=%04x ax=%04x bx=%04x error=%d get_ax=%04x get_bx=%04x get_error=%d width=%u decision=%s",
        v->info.key.id,v->info.key.generation,v->vbe_mode,0x4F08u,(unsigned)(uint16_t)set->eax,
        (unsigned)(uint16_t)set->ebx,e,(unsigned)(uint16_t)get->eax,(unsigned)(uint16_t)get->ebx,ge,width,
        vbe_restore_decisions[decision]);
}
/* VBE 3.0 Function 08h (p. 53) and VbeInfoBlock Capabilities D0 (p. 26):
 * a mode set returns the DAC to 6 bits per primary, D0=0 means a DAC fixed
 * at 6 bits, and a controller that cannot give the requested width selects
 * the next lower one it can. X.Org vesa asks 4F08h only when D0 is set
 * (vesa.c VESASetMode) and ignores its answer. The restore asks the guest's
 * width as before, except of a fixed DAC; a narrower answer, or a refusal
 * followed by the width the firmware reports (4F08h BL=01), keeps the width
 * the adapter has (still 6 or 8) and the palette is loaded converted to it
 * (dosvm_fullscreen.c dac_native, and vbe_dac_hardware below for the
 * guest's 4F09h and 4F0Ah palette entries). Only a transport fault or a
 * width outside 6/8 ends the full screen. */
static int vbe_restore_dac(struct dosvm *v)
{
    unsigned want=v->vga.dac_bits==8 ? 8 : 6, have=display_fullscreen_dac_bits();
    struct biosvm_regs r={.ebx=want<<8}; /* ax=0000 in a record: no firmware answer */
    if (have==6 && (g_boot.flags&CBI_F_VBE_CTRL_VALID) && !(g_boot.vbe_ctrl[10]&1)) {
        if (want!=6) vbe_restore_record(v,0x4F08,&r,0,VBE_RESTORE_FIXED_DAC);
        return 0;
    }
    int e=vbe_hardware_call(v,0x4F08,want<<8,0,0,NULL,0,&r);
    /* A refusal is the firmware's status in AX; anything else is a fault. */
    if (e && (e!=-EOPNOTSUPP || !(uint16_t)r.eax)) { vbe_restore_record(v,0x4F08,&r,e,VBE_RESTORE_FAULT); return e; }
    if (e) {
        /* Review F2: a firmware that refuses the set (with D0=1 already
         * outside VBE 3.0) need not have reset its DAC at the mode set,
         * e.g. an 8-bit DAC kept from a 24 bpp desktop. Ask the width it
         * has (Function 08h BL=01, VBE 3.0 p. 53); display.c records a
         * 004Fh answer's BH. Only a refused get falls back to the mode
         * set's 6 bits (VBE 3.0 p. 26), which display.c already holds. */
        struct biosvm_regs get={.ebx=1};
        int ge=vbe_hardware_call(v,0x4F08,1,0,0,NULL,0,&get);
        have=display_fullscreen_dac_bits();
        if (ge && (ge!=-EOPNOTSUPP || !(uint16_t)get.eax)) {
            vbe_restore_dac_record(v,&r,e,&get,ge,have,VBE_RESTORE_FAULT); return ge;
        }
        if (have!=6 && have!=8) { vbe_restore_dac_record(v,&r,e,&get,ge,have,VBE_RESTORE_FAULT); return -EOPNOTSUPP; }
        vbe_restore_dac_record(v,&r,e,&get,ge,have,ge ? VBE_RESTORE_MODE_SET_WIDTH : VBE_RESTORE_QUERIED_WIDTH);
        return 0;
    }
    have=display_fullscreen_dac_bits();
    if (have!=6 && have!=8) { vbe_restore_record(v,0x4F08,&r,-EOPNOTSUPP,VBE_RESTORE_FAULT); return -EOPNOTSUPP; }
    if (have!=want) vbe_restore_record(v,0x4F08,&r,e,VBE_RESTORE_ADAPTER_WIDTH);
    return 0;
}
/* The guest's palette entries at the adapter's DAC width (6 or 8). */
static bool vbe_dac_hardware(const struct dosvm *v,uint8_t *palette,unsigned count)
{
    unsigned have=display_fullscreen_dac_bits(), want=v->vga.dac_bits==8 ? 8 : 6;
    if ((have!=6 && have!=8) || have==want) return false;
    for (unsigned i=0;i<count;i++)
        for (unsigned k=0;k<3;k++) {
            uint8_t c=palette[4*i+k];
            palette[4*i+k]=want==8 ? (uint8_t)(c>>2) : (uint8_t)((c&63)<<2|(c&63)>>4);
        }
    return true;
}
/* Reconstitute a retained VDD image after mode setting or Alt+Enter. The
 * bank window remains VM RAM; physical scanout uses identical byte offsets.
 * The broker retains the original desktop snapshot across every call. */
static bool vbe_crtc_physical_valid(const struct dos_video_mode *,const uint8_t *,const uint8_t *);
int dosvm_vbe_fullscreen_restore(struct dosvm *v,bool restore_crtc)
{
    v->vbe_hardware=false;
    if (display_fullscreen_native()) return 0;
    struct display_lfb lfb;
    int e=display_fullscreen_lfb(&lfb);
    if (e) return e;
    struct biosvm_regs r={.ecx=v->vbe_mode};
    e=vbe_hardware_call(v,0x4F01,0,v->vbe_mode,0,v->vbe_hw_info,256,&r);
    if (e) { vbe_restore_record(v,0x4F01,&r,e,VBE_RESTORE_FAULT); return e; }
    v->vbe_hw_bytes=lfb.bytes<v->vbe_bytes ? lfb.bytes : v->vbe_bytes;
    v->vbe_hw_bytes&=~65535u;
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!vbe_view_valid(m,v->vbe_pitch,v->vbe_start,v->vbe_hw_bytes)) return -EOPNOTSUPP;
    if (v->vbe_custom_crtc && restore_crtc) {
        if (!vbe_crtc_physical_valid(m,v->vbe_crtc,v->vbe_hw_info)) return -EOPNOTSUPP;
        e=display_fullscreen_vbe_mode(v->vbe_mode,v->vbe_crtc);
        if (e) return e;
    }
    if (v->vbe_pitch!=m->pitch) {
        r=(struct biosvm_regs){.ebx=2};
        e=vbe_hardware_call(v,0x4F06,2,v->vbe_pitch,0,NULL,0,&r);
        if (e || (uint16_t)r.ebx!=v->vbe_pitch) {
            vbe_restore_record(v,0x4F06,&r,e ? e : -EOPNOTSUPP,VBE_RESTORE_FAULT);
            return e ? e : -EOPNOTSUPP;
        }
    }
    if (m->bpp==8 && (e=vbe_restore_dac(v))) return e;
    v->vbe_hardware=true; v->vbe_copy_scanout=false;
    e=dosvm_vbe_flush(v,true);
    if (e<0) return e;
    unsigned pixel=(m->bpp+7u)/8u;
    r=(struct biosvm_regs){0};
    e=vbe_hardware_call(v,0x4F07,0,(v->vbe_start%v->vbe_pitch)/pixel,v->vbe_start/v->vbe_pitch,NULL,0,&r);
    /* fx-e500dos: the mode set just made by the firmware starts its scanout
     * at offset 0 (the BIOS loads CRTC start address 0Ch/0Dh with the mode's
     * table, IBM VGA Technical Reference). A firmware that refuses 4F07h then
     * already shows the guest's page 0; the guest's own later 4F07h receives
     * the firmware's answer, as on the bare machine. */
    if (e==-EOPNOTSUPP && (uint16_t)r.eax && !v->vbe_start && !v->vbe_stereo) {
        vbe_restore_record(v,0x4F07,&r,e,VBE_RESTORE_MODE_SET_START);
        e=0;
    } else if (e) vbe_restore_record(v,0x4F07,&r,e,VBE_RESTORE_FAULT);
    if (!e && v->vbe_stereo) {
        e=vbe_hardware_call(v,0x4F07,0x83,v->vbe_start,v->vbe_right_start,NULL,0,NULL);
        if (!e) e=vbe_hardware_call(v,0x4F07,5,0,0,NULL,0,NULL);
    }
    if (!e) klog("[dosvm] vbe_scanout vm=%u generation=%u width=%u height=%u bpp=%u pitch=%u bytes=%u provider=firmware",
        v->info.key.id,v->info.key.generation,m->width,m->height,m->bpp,v->vbe_pitch,v->vbe_hw_bytes);
    return e;
}
/* Validate the byte-encoded CRTC record before any firmware transaction.
 * Window mode consumes the exact virtual cadence without programming a PLL. */
static bool vbe_crtc_valid(const struct dos_video_mode *m,const uint8_t *p)
{
    unsigned ht=vm_u16(p),hs=vm_u16(p+2),he=vm_u16(p+4);
    unsigned vt=vm_u16(p+6),vs=vm_u16(p+8),ve=vm_u16(p+10),height=m->height;
    if (p[12]&0xF0) return false;
    if (p[12]&1) height*=2;
    if (hs<m->width || he<=hs || ht<he || vs<height || ve<=vs || vt<ve || !vm_u32(p+13) || !vm_u16(p+17) || (uint64_t)ht*vt*1000000u<vm_u32(p+13)) return false;
    for (unsigned i=19;i<59;i++) if (p[i]) return false;
    return true;
}
/* Entry has not published v->fullscreen yet. Physical admission must not
 * depend on that flag, nor on whether a guest supplied the block this call. */
static bool vbe_crtc_physical_valid(const struct dos_video_mode *m,const uint8_t *p,const uint8_t *hw)
{
    unsigned flags=vm_u16(hw);
    return vbe_crtc_valid(m,p) && g_boot.display.vbe_version>=0x300 && (flags&1) &&
        (!(g_boot.flags&CBI_F_EDID_VALID) || vbe_timing_limits(g_boot.edid,vm_u32(p+13),vm_u16(p),vm_u16(p+6))) &&
        (!(p[12]&1) || (flags&0x100)) && (!(p[12]&2) || (flags&0x200)) &&
        (!vm_u32(hw+62) || vm_u32(p+13)<=vm_u32(hw+62));
}
static uint64_t vbe_next_retrace(const struct dosvm *v)
{
    uint64_t now=g_ticks*1000u,period=vbe_period(v);
    return now+period-now%period;
}
static void vbe_wait_retrace(uint64_t due)
{
    uint64_t now=g_ticks*1000u;
    if (due>now) task_sleep_ms((uint32_t)((due-now+999u)/1000u));
}
void dosvm_vbe_update(struct dosvm *v)
{
    if (!v->vbe_mode || !v->vbe_flip_pending) return;
    if (v->fullscreen && v->vbe_hardware) {
        struct biosvm_regs r;
        int e=vbe_hardware_call(v,0x4F07,4,0,0,NULL,0,&r);
        if (e) { if (e!=-EOPNOTSUPP && e!=-EAGAIN) v->fullscreen_error=e;return; }
        if (!(uint16_t)r.ecx) return;
    } else if (g_ticks*1000u<v->vbe_flip_due_us) return;
    v->vbe_start=v->vbe_pending_start; v->vbe_flip_pending=false;
    v->vbe_scanout_dirty=true; v->video_presented=false;
    v->vga.display_changes++;
}
static int vbe_set_start(struct dosvm *v,struct v86_frame *f,unsigned start,unsigned operation)
{
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!m || !vbe_view_valid(m,v->vbe_pitch,start,vbe_memory(v))) return 0;
    if (v->fullscreen && v->vbe_hardware) {
        int e=dosvm_vbe_flush(v,false);
        if (e<0) return e;
        unsigned pixel=(m->bpp+7u)/8u;
        uint32_t cx=operation&2 ? start : (start%v->vbe_pitch)/pixel;
        uint32_t dx=operation&2 ? 0 : start/v->vbe_pitch;
        struct biosvm_regs r;
        r=(struct biosvm_regs){.eax=0x4F07,.ebx=operation,.ecx=cx,.edx=dx};
        e=display_fullscreen_vbe(&r,NULL,0);
        if (e) return e;
        vm_low(&f->tf.eax,(uint16_t)r.eax);
        if ((uint16_t)r.eax!=0x004F) return 2;
        v->vbe_pending_start=start;
        v->vbe_flip_pending=(operation&2) && !(operation&0x80);
        if (!v->vbe_flip_pending) v->vbe_start=start;
        v->video_presented=false; v->vga.display_changes++;
        v->video_starts++; /* fx-dosvesa: vm_perf_video flips= counts VBE flips too */
        return 1;
    }
    if (v->fullscreen && dosvm_fullscreen_mode_begin(v)) return -EAGAIN;
    /* Retain all pages for offscreen drawing. Never expose a host CRTC or
     * change the guest's linear address when its visible page changes. */
    v->vbe_copy_scanout=true;
    v->vbe_pending_start=start;
    v->vbe_flip_due_us=vbe_next_retrace(v);
    v->vbe_flip_pending=operation!=0;
    v->video_starts++; /* fx-dosvesa: as a CRTC start-address flip (dosvm_vga.c) */
    if (!operation) {
        v->vbe_start=start; v->vbe_scanout_dirty=true;
        v->video_presented=false; v->vga.display_changes++;
    } else if (operation&0x80) {
        vbe_wait_retrace(v->vbe_flip_due_us); dosvm_vbe_update(v);
    }
    if (v->fullscreen) dosvm_fullscreen_view_changed(v);
    vm_low(&f->tf.eax,0x004F);
    return 1;
}
/* fx-dosvesa2: the 4F0Ah window entry (host stub DPMI_PM_VBE_WINDOW). The
 * same service as a real-mode INT 10h 4F05h, on the client's registers:
 * BH/BL and DX, AX is the entry's own (VBE 2.0 Function 05h). */
int dosvm_vbe_pm_window(struct dosvm *v,struct v86_frame *f)
{
    vm_low(&f->tf.eax,0x4F05);
    return dosvm_vga_bios(v,f);
}
/* The 4F0Ah display-start entry (host stub DPMI_PM_VBE_START). The PM ABI
 * supplies DX:CX in dwords, unlike the BIOS's pixel coordinates. */
int dosvm_vbe_pm_start(struct dosvm *v,struct v86_frame *f)
{
    unsigned bx=(uint16_t)f->tf.ebx,dx=(uint16_t)f->tf.edx;
    uint32_t units=((uint32_t)(dx&0x3FFF)<<16)|(uint16_t)f->tf.ecx;
    unsigned start=(units<<2)|(dx>>14);
    vm_low(&f->tf.eax,0x014F);
    if (bx!=0 && bx!=0x80) return 0;
    int acquired=v->fullscreen && v->vbe_hardware ? dosvm_fullscreen_vbe_begin(v) : 0;
    if (acquired<0) return acquired;
    int e=vbe_set_start(v,f,start,bx);
    dosvm_fullscreen_vbe_end(v,acquired);
    return e<0 ? e : 0;
}
/* Function 0Ah's palette entry receives ES:EDI in protected mode. The
 * monitor validates that selector, then uses BIOS 09h for a physical DAC,
 * including non-VGA adapters and the requested real retrace wait. */
int dosvm_vbe_pm_palette(struct dosvm *v,struct v86_frame *f)
{
    unsigned bl=f->tf.ebx&255,cx=(uint16_t)f->tf.ecx,dx=(uint16_t)f->tf.edx;
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    uint32_t address;
    if ((bl!=0 && bl!=0x80) || dx>256 || cx>256-dx || (m && m->bpp!=8) ||
        !dpmi_ptr(v,(uint16_t)f->tf.es,f->tf.edi,cx*4,false,&address)) return 0;
    uint8_t palette[1024];
    if (dosvm_read(v,address,palette,cx*4)) return -EFAULT;
    if (v->fullscreen) dosvm_fullscreen_linear_reclaim(v); /* fx-dosvesa: model first */
    /* fx-e500dos round 3 (review 2 N1): under the 3C8h/3C9h fallback for a
     * firmware without Function 09h, this entry (CiukiOS's own, with no
     * status for the client) updates the model, which the worker loads
     * through the DAC ports; a call the firmware refuses first does the
     * same when the fallback applies. It no longer drops the palette. */
    if (v->fullscreen && v->vbe_hardware && !dosvm_fullscreen_palette_ports(v,false)) {
        /* fx-e500dos round 2 (review F3): entries at the adapter's width,
         * as the real-mode 4F09h below; the shadow keeps the guest's own
         * values, read again. */
        bool converted=vbe_dac_hardware(v,palette,cx);
        int e=vbe_hardware_call(v,0x4F09,bl,cx,dx,palette,cx*4,NULL);
        if (e && !(e==-EOPNOTSUPP && dosvm_fullscreen_palette_ports(v,true))) return e==-EOPNOTSUPP ? 0 : e;
        if (converted && dosvm_read(v,address,palette,cx*4)) return -EFAULT;
    } else if (bl==0x80 && m) vbe_wait_retrace(vbe_next_retrace(v));
    for (unsigned i=0;i<cx;i++) for (unsigned k=0;k<3;k++)
        v->vga.dac[dx+i][k]=palette[4*i+2-k]&(v->vga.dac_bits==8 ? 255 : 63);
    v->vga.display_changes++;
    return 0;
}
/* Function 04h saves device state, never framebuffer contents. A compact
 * VM-specific record is opaque to DOS, like a vendor BIOS state block. */
struct vbe_saved_state {
    uint32_t magic;
    uint32_t mask;
    uint16_t mode;
    uint16_t bank;
    uint32_t pitch;
    uint32_t start;
    uint32_t right;
    uint32_t period;
    uint8_t linear;
    uint8_t custom;
    uint8_t stereo;
    uint8_t crtc[59];
    uint8_t registers[offsetof(cvga_state,changes)-offsetof(cvga_state,latch)];
    uint8_t bios[256];
};
static int vbe_state(struct dosvm *v,struct v86_frame *f)
{
    unsigned operation=(uint8_t)f->tf.edx,mask=(uint16_t)f->tf.ecx;
    vm_low(&f->tf.eax,0x014F);
    if (mask&~15u || operation>2) return 0;
    unsigned bytes=(sizeof(struct vbe_saved_state)+63u)&~63u;
    if (!operation) { vm_low(&f->tf.ebx,bytes/64);vm_low(&f->tf.eax,0x004F);return 0; }
    if (!vm_buffer(v,f->es,f->tf.ebx,bytes,operation==1)) return -EFAULT;
    uint32_t address=vm_ptr(f->es,f->tf.ebx);
    struct vbe_saved_state saved={0};
    if (operation==1) {
        saved.magic=0x33534256;saved.mask=mask;
        saved.mode=v->vbe_mode;saved.bank=v->vbe_bank;saved.pitch=v->vbe_pitch;saved.start=v->vbe_start;
        saved.right=v->vbe_right_start;saved.period=v->vbe_frame_us;
        saved.linear=v->vbe_linear;saved.custom=v->vbe_custom_crtc;saved.stereo=v->vbe_stereo;
        memcpy(saved.crtc,v->vbe_crtc,59);
        memcpy(saved.registers,v->vga.latch,sizeof(saved.registers));
        if (dosvm_read(v,0x400,saved.bios,sizeof(saved.bios)) || dosvm_write(v,address,&saved,sizeof(saved))) return -EFAULT;
        uint8_t zero[64]={0};
        if (dosvm_write(v,address+sizeof(saved),zero,bytes-sizeof(saved))) return -EFAULT;
    } else {
        if (dosvm_read(v,address,&saved,sizeof(saved))) return -EFAULT;
        const struct dos_video_mode *m=dos_video_mode(saved.mode);
        if (saved.magic!=0x33534256 || (mask&~saved.mask) || saved.linear>1 || saved.custom>1 || saved.stereo>1 ||
            (!saved.mode && (saved.custom || saved.linear || saved.stereo)) ||
            (saved.mode && (!m || !vbe_available(v,saved.mode) || !vbe_view_valid(m,saved.pitch,saved.start,vbe_memory(v)) ||
             (saved.stereo && !vbe_view_valid(m,saved.pitch,saved.right,vbe_memory(v))) ||
             saved.bank>=v->vbe_bytes/65536 || (saved.custom && !vbe_crtc_valid(m,saved.crtc)) ||
             (v->fullscreen && !display_fullscreen_supported(saved.mode))))) return 0;
        if (saved.custom && v->fullscreen) {
            uint8_t hw[256]={0};
            if (vbe_hardware_call(v,0x4F01,0,m->number,0,hw,256,NULL) ||
                !vbe_crtc_physical_valid(m,saved.crtc,hw)) return 0;
        }
        unsigned bits=saved.registers[offsetof(cvga_state,dac_bits)-offsetof(cvga_state,latch)];
        if ((mask&4) && bits!=6 && bits!=8) return 0;
        if (saved.registers[offsetof(cvga_state,dac_component)-offsetof(cvga_state,latch)]>2) return 0;
        if (saved.mode && !dosvm_vbe_backing(v)) return 0;
        if (v->fullscreen && dosvm_fullscreen_mode_begin(v)) return -EAGAIN;
        if (mask&9) {
            /* Preserve the separately requested DAC portion. */
            unsigned before=offsetof(cvga_state,dac)-offsetof(cvga_state,latch);
            unsigned after=offsetof(cvga_state,seq_index)-offsetof(cvga_state,latch);
            memcpy(v->vga.latch,saved.registers,before);
            memcpy(&v->vga.seq_index,saved.registers+after,sizeof(saved.registers)-after);
            v->vbe_mode=saved.mode;v->vbe_bank=saved.bank;v->vbe_pitch=saved.pitch;v->vbe_start=saved.start;
            v->vbe_right_start=saved.right;v->vbe_frame_us=saved.custom ?
                (uint32_t)((uint64_t)vm_u16(saved.crtc)*vm_u16(saved.crtc+6)*1000000u/vm_u32(saved.crtc+13)) : 0;
            v->vbe_linear=saved.linear;v->vbe_custom_crtc=saved.custom;v->vbe_stereo=saved.stereo;
            memcpy(v->vbe_crtc,saved.crtc,59);v->vbe_flip_pending=false;v->vbe_hardware=false;
            v->vbe_copy_scanout=v->vbe_start!=0 || (m && v->vbe_pitch!=m->pitch);
        }
        if (mask&4) {
            memcpy(v->vga.dac,saved.registers+(offsetof(cvga_state,dac)-offsetof(cvga_state,latch)),sizeof(v->vga.dac));
            v->vga.dac_bits=bits;
        }
        if ((mask&2) && dosvm_write(v,0x400,saved.bios,sizeof(saved.bios))) {
            dosvm_fullscreen_mode_changed(v);return -EFAULT;
        }
        v->video_presented=false;v->video_lut_valid=false;v->vga.display_changes++;
        dosvm_fullscreen_mode_changed(v);dosvm_vga_direct(v);
    }
    vm_low(&f->tf.eax,0x004F);return 0;
}
static void vbe_dac_width(struct dosvm *v,unsigned bits)
{
    v->vga.dac_bits=bits;
    if (bits==6) {
        for (unsigned i=0;i<256;i++) for (unsigned k=0;k<3;k++) v->vga.dac[i][k]&=63;
        for (unsigned k=0;k<3;k++) v->vga.dac_pending[k]&=63;
    }
}
/* fx-vbefull: what a Function 01h answer takes from the firmware's
 * ModeInfoBlock `hw`, for the physical inventory. The same statements serve
 * the full screen (the firmware's answer of that moment) and a window
 * answered ahead of it (the firmware's answer captured at boot), so the two
 * are the same bytes. ModeAttributes D5 (not VGA compatible), D7 with
 * PhysBasePtr (linear buffer), the VBE 3.0 bits D8-D12 (double scan,
 * interlace, triple buffering, stereo, dual display start) bounded by the
 * pages this VM retains, the image pages bounded by the firmware's, and
 * MaxPixelClock. Window layout, WinFuncPtr, the PhysBasePtr token and the
 * pitch are this VM's adapter in both cases (VM RAM and a VM-local token,
 * never the firmware's pointers). `pages` is at least one.
 * The firmware's page count of the mode's own access: VBE 3.0 reports it
 * per buffer, LinNumberOfImagePages (53) for the linear buffer and
 * BnkNumberOfImagePages (52) for the banked one, and NumberOfImagePages (29)
 * only as the larger of the two (VBE Core Functions 3.0, Function 01h, pp.
 * 30-38); a banked-only mode's LinNumberOfImagePages says nothing. */
static void vbe_firmware_fields(uint8_t *info,const uint8_t *hw,unsigned pages)
{
    unsigned field=g_boot.display.vbe_version<0x300 ? 29 : (vm_u16(hw)&0x80) ? 53 : 52;
    unsigned hardware_pages=(unsigned)hw[field]+1;
    if (pages>hardware_pages) pages=hardware_pages;
    info[29]=info[52]=info[53]=(uint8_t)(pages-1);
    unsigned flags=vm_u16(hw)&0x1F00;
    if (pages<3) flags&=~0x400u;
    if (pages<2) flags&=~0x1800u;
    vm_w16(info,(vm_u16(info)&~0x20u)|flags|(vm_u16(hw)&0x20));
    vm_w32(info+62,vm_u32(hw+62));
    if (!(vm_u16(hw)&0x80)) { vm_w16(info,vm_u16(info)&~0x80u);vm_w32(info+40,0); }
}
static int vbe_bios(struct dosvm *v,struct v86_frame *f)
{
    unsigned ax=(uint16_t)f->tf.eax,bx=(uint16_t)f->tf.ebx;
    unsigned bl=bx&255;
    unsigned cx=(uint16_t)f->tf.ecx,dx=(uint16_t)f->tf.edx;
    bool physical_inventory=(g_boot.flags&CBI_F_VBE_CTRL_VALID) &&
        g_boot.display.tag==CBI_DISPLAY_TAG && g_boot.display.mode_count;
    if (physical_inventory && v->window_input && !v->fullscreen) {
        /* A malformed probe must not begin a physical ownership transfer. */
        if (ax==0x4F00) {
            uint8_t signature[4];
            if (!vm_buffer(v,f->es,f->tf.edi,4,false) ||
                dosvm_read(v,vm_ptr(f->es,f->tf.edi),signature,4) ||
                !vm_buffer(v,f->es,f->tf.edi,memcmp(signature,"VBE2",4) ? 256 : 512,true)) return -EFAULT;
        } else if (ax==0x4F01 && !vm_buffer(v,f->es,f->tf.edi,256,true)) return -EFAULT;
    }
    /* A VESA mode set is the request for the real adapter: enter before
     * answering. The VM is already stopped in this INT 10h monitor, so it
     * can acknowledge its own park. Other tasks still use the ordinary park
     * handshake.
     * fx-accfail: the information calls no longer take the screen. Windows
     * 98 runs a program full screen when it uses a graphics mode (Resource
     * Kit ch. 25, "Running Games"); Shadow Warrior asks at two points of
     * its start and stays in text mode for a minute of loading in between,
     * and the entry at discovery (fx-dosvideo) put its text screen full
     * screen, which the "full screen for graphics" usage left again at
     * once. Quake enumerates once, before it ever issues 4F02h (vid_ext.c
     * VID_InitExtra): a window that full screen would admit now is answered
     * with that inventory (`deferred`), from the loader's copy of the
     * firmware mode table. The protected-mode table of 4F0Ah is VM-local
     * ROM data and is answered the same way, as it was while discovery held
     * the screen.
     * fx-vbefull: the answer ahead is the firmware's own (the ModeInfoBlock
     * of every listed mode, captured by the loader), so a program reads the
     * same bytes before and after the entry and chooses as it does on the
     * firmware. What decides it is the state of this moment and the last
     * VESA mode set of the running program, not an earlier refusal of
     * another kind (QEMU's standard VGA refuses a BIOS mode by readback and
     * still takes a VESA mode): a refused VESA set makes the next discovery
     * VGA only, as the refused entry at discovery did, until the next
     * program starts (INT 21h 4B00h, dosvm.c) or an entry succeeds. */
    bool windowed=physical_inventory && v->window_input && !v->fullscreen;
    if (windowed && ax==0x4F02 && (bx&0x1FF)>=0x100) {
        bool parked=v->fullscreen_parked;
        if (v->task==g_current) v->fullscreen_parked=true;
        int entered=dosvm_fullscreen_enter(dosvm_key(v));
        v->fullscreen_parked=parked;
        windowed=!v->fullscreen;
        if (!windowed) v->vbe_set_refused=false;
        else if (entered==DISPLAY_FULLSCREEN_WINDOWED) v->vbe_set_refused=true;
    }
    bool deferred=windowed && (ax==0x4F00 || ax==0x4F01 || (ax==0x4F0A && !bl)) &&
        !v->vbe_set_refused && dosvm_fullscreen_admissible(dosvm_key(v));
    bool vga_only=windowed && !deferred;
    /* The inventory of a full screen: held, or answered ahead of its entry. */
    bool full=v->fullscreen || deferred;
    if (vga_only && ax!=0x4F00 &&
        !(ax==0x4F01 && vbe_vga_mode(cx&0x1FF)) &&
        !(ax==0x4F02 && vbe_vga_mode(bx&0x1FF)) && ax!=0x4F03) {
        vm_low(&f->tf.eax,0x014F);return 0;
    }
    /* A game often probes VBE while its mode-13h logo is already full
     * screen. Release the native provider only after parking/revoking the
     * guest, then let the BIOS retain the same VGA mode and desktop snapshot.
     * Physical mode queries must not fail just because that logo was native. */
    if (v->fullscreen && !v->vbe_mode && display_fullscreen_native() &&
        (ax==0x4F00 || ax==0x4F01 || ax==0x4F0B)) {
        uint8_t current;
        if (dosvm_read(v,0x449,&current,1)) return -EFAULT;
        int e=dosvm_fullscreen_mode_begin(v);
        if (e) { dosvm_fullscreen_mode_changed(v);return e; }
        e=display_fullscreen_vbe_prepare(current);
        if (e) { dosvm_fullscreen_mode_changed(v);vm_low(&f->tf.eax,0x014F);return 0; }
        dosvm_fullscreen_view_changed(v);
        if (v->fullscreen_error) { vm_low(&f->tf.eax,0x014F);return 0; }
    }
    dosvm_vbe_update(v);
    bool ok=false;
    uint8_t info[512]={0};
    if (ax==0x4F04) return vbe_state(v,f);
    if (ax==0x4F00 && vbe_present(v)) {
        /* VBE 1.x callers supply 256 bytes; only VBE2 requests permit 512. */
        if (!vm_buffer(v,f->es,f->tf.edi,4,false) ||
            dosvm_read(v,vm_ptr(f->es,f->tf.edi),info,4)) return -EFAULT;
        unsigned bytes=!memcmp(info,"VBE2",4) ? 512 : 256;
        memset(info,0,sizeof(info)); memcpy(info,"VESA",4); vm_w16(info+4,0x0300);
        vm_w32(info+6,0xF0003810);vm_w32(info+10,1);vm_w32(info+14,0xF0003900);
        vm_w16(info+18,vbe_memory(v)/65536);vm_w16(info+20,1);
        vm_w32(info+22,0xF0003810);vm_w32(info+26,0xF0003820);vm_w32(info+30,0xF0003840);
        if (full || vga_only) {
            uint8_t *list=(uint8_t *)P2V(v->frames[0xF3])+0xB00;
            unsigned n=0;
            if (!vga_only && physical_inventory) {
                /* Preserve every firmware ID, including identical tuples.
                 * The desktop projection and native-driver allowlist do not
                 * define DOS capabilities. Memory here is the pre-mode VM
                 * aperture, not the previous mode's smaller scanout lease. */
                for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++) {
                    unsigned id=g_boot.display.modes[i].id;
                    if (vbe_available(v,id) && display_fullscreen_supported(id)) vm_w16(list+2*n++,id);
                }
            } else if (!vga_only) {
                for (unsigned id=0x100;id<0x200;id++)
                    if (vbe_available(v,id) && display_fullscreen_supported(id)) vm_w16(list+2*n++,id);
            } else {
                const uint16_t vga[]={0,1,2,3,0x0D,0x0E,0x10,0x11,0x12,0x13};
                for (unsigned i=0;i<ARRAY_SIZE(vga);i++) vm_w16(list+2*n++,vga[i]);
            }
            vm_w16(list+2*n,0xFFFF); vm_w32(info+14,0xF0003B00);
            if (g_boot.display.vbe_version<0x300) vm_w16(info+4,0x0200);
            vm_w32(info+10,vm_u32(g_boot.vbe_ctrl+10)&(g_boot.display.vbe_version>=0x300 ? 31u : 7u));
            /* fx-vbefull: the firmware's identity in every state of the
             * physical inventory (window, answer ahead, full screen): its
             * strings from the ROM copy made at creation and its
             * OemSoftwareRev. The mode list and the memory stay this VM's. */
            if (physical_inventory) {
                vm_w32(info+6,0xF0000000u|DOSVM_VBE_FIRMWARE_TEXT);
                vm_w16(info+20,vm_u16(g_boot.vbe_ctrl+20));
                vm_w32(info+22,0xF0000000u|(DOSVM_VBE_FIRMWARE_TEXT+64));
                vm_w32(info+26,0xF0000000u|(DOSVM_VBE_FIRMWARE_TEXT+128));
                vm_w32(info+30,0xF0000000u|(DOSVM_VBE_FIRMWARE_TEXT+192));
            }
        }
        int e=vbe_output(v,f,info,bytes); if (e) return e; ok=true;
    } else if (ax==0x4F01 && !(cx&~0x41FFu) &&
               vbe_vga_mode(cx&0x1FF) && vbe_present(v)) {
        vbe_vga_info(info,vbe_vga_mode(cx&0x1FF));
        int e=vbe_output(v,f,info,256); if (e) return e; ok=true;
    } else if (ax==0x4F01 && !(cx&~0x41FFu) && vbe_available(v,cx&0x1FF)) {
        if (full && physical_inventory &&
            (!dos_video_firmware_mode || !dos_video_firmware_mode(cx&0x1FF))) { vm_low(&f->tf.eax,0x014F);return 0; }
        if (full && !display_fullscreen_supported(cx&0x1FF)) { vm_low(&f->tf.eax,0x014F);return 0; }
        const struct dos_video_mode *m=dos_video_mode(cx&0x1FF);
        /* Supported, colour, graphics, VGA-compatible window (D6 clear) and
         * linear buffer (D7); 16-bpp is non-VGA-compatible (D5). Window A:
         * relocatable, readable, writable, 64 KiB at A000h in 64 KiB steps,
         * WinFuncPtr F000:0104; page counts use retained video memory. */
        vm_w16(info,0x009B|(m->bpp!=8 ? 0x20 : 0));
        info[2]=7; vm_w16(info+4,64); vm_w16(info+6,64); vm_w16(info+8,0xA000);
        vm_w32(info+12,0xF0000000u|DOSVM_VBE_WINDOW_FUNCTION);
        vm_w16(info+16,m->pitch); vm_w16(info+18,m->width); vm_w16(info+20,m->height);
        info[22]=8; info[23]=16; info[24]=1; info[25]=m->bpp; info[26]=1;
        info[27]=m->bpp==8 ? 4 : 6; info[30]=1;
        unsigned pages=vbe_memory(v)/(((uint32_t)m->pitch*m->height+65535u)&~65535u);
        if (!pages) { vm_low(&f->tf.eax,0x014F);return 0; }
        info[29]=(uint8_t)(pages>256 ? 255 : pages-1);
        vm_w16(info+50,m->pitch); info[52]=info[53]=info[29];
        if (m->bpp==15 || m->bpp==16) {
            info[31]=5;info[32]=m->bpp==15 ? 10 : 11;
            info[33]=m->bpp==15 ? 5 : 6;info[34]=5;info[35]=5;
            if (m->bpp==15) { info[37]=1;info[38]=15; }
        } else if (m->bpp==24 || m->bpp==32) {
            info[31]=info[33]=info[35]=8;info[32]=16;info[34]=8;
            if (m->bpp==32) { info[37]=8;info[38]=24; }
        }
        vm_w32(info+40,DOS_VBE_PHYS);
        memcpy(info+54,info+31,8);
        vm_w32(info+62,UINT32_MAX);
        const uint8_t *captured=deferred && dos_video_firmware_info ? dos_video_firmware_info(m->number) : NULL;
        if (v->fullscreen) {
            uint8_t hw[256]={0};
            int e=vbe_hardware_call(v,0x4F01,0,m->number,0,hw,256,NULL);
            if (e || !(vm_u16(hw)&1)) { vm_low(&f->tf.eax,0x014F);return 0; }
            vbe_firmware_fields(info,hw,pages);
        } else if (captured) {
            /* fx-vbefull: no firmware call from a window; the block the
             * firmware gave the loader for this mode answers instead. */
            vbe_firmware_fields(info,captured,pages);
        } else if (deferred) {
            /* fx-accfail, for a loader without the capture: the 12-byte
             * table entry only (boot_info.h ciuki_boot_display_mode). Its
             * linear flag is ModeAttributes D7,
             * and the adapter's memory bounds the image pages as the
             * firmware's NumberOfImagePages does. The VBE 3.0 attribute bits
             * D8-D12 stay clear (none promised that the firmware call above
             * has not confirmed), the pixel clock limit stays unbounded as
             * for every mode without a custom CRTC, and a 4F02h with custom
             * timings is still checked against the firmware at the set. */
            const struct ciuki_boot_display_mode *b=NULL;
            for (unsigned i=0;i<g_boot.display.mode_count && i<CBI_DISPLAY_MAX;i++)
                if (g_boot.display.modes[i].id==m->number) { b=&g_boot.display.modes[i];break; }
            if (!b) { vm_low(&f->tf.eax,0x014F);return 0; }
            unsigned frame=((uint32_t)m->pitch*m->height+65535u)&~65535u;
            if (g_boot.display.vram_bytes && pages>g_boot.display.vram_bytes/frame)
                pages=g_boot.display.vram_bytes/frame;
            if (!pages) { vm_low(&f->tf.eax,0x014F);return 0; }
            info[29]=info[52]=info[53]=(uint8_t)(pages>256 ? 255 : pages-1);
            if (!b->linear) { vm_w16(info,vm_u16(info)&~0x80u);vm_w32(info+40,0); }
        }
        int e=vbe_output(v,f,info,256); if (e) return e; ok=true;
    } else if (ax==0x4F02 && !(bx&~0x81FFu) &&
               vbe_vga_mode(bx&0x1FF) && vbe_present(v)) {
        /* Reuse the VGA BIOS transaction, including retained full-screen mode sets,
         * BDA updates, font/palette setup and presenter invalidation. */
        struct v86_frame mode=*f;
        vm_low(&mode.tf.eax,(bx&0x1FF)|((bx&0x8000)>>8));
        int e=dosvm_vga_bios(v,&mode); if (e) return e; ok=true;
    } else if (ax==0x4F02 && !(bx&~0xC9FFu) && vbe_available(v,bx&0x1FF)) {
        if (v->fullscreen && physical_inventory &&
            (!dos_video_firmware_mode || !dos_video_firmware_mode(bx&0x1FF))) { vm_low(&f->tf.eax,0x014F);return 0; }
        if (v->fullscreen && !display_fullscreen_supported(bx&0x1FF)) { vm_low(&f->tf.eax,0x014F);return 0; }
        if (v->fullscreen && physical_inventory && (bx&0x4000)) {
            uint8_t hw[256];
            if (vbe_hardware_call(v,0x4F01,0,bx&0x1FF,0,hw,256,NULL) || !(vm_u16(hw)&0x80)) {
                vm_low(&f->tf.eax,0x014F);return 0;
            }
        }
        uint8_t crtc[59]={0};
        const struct dos_video_mode *m=dos_video_mode(bx&0x1FF);
        if (!vbe_view_valid(m,m->pitch,0,vbe_memory(v))) { vm_low(&f->tf.eax,0x014F);return 0; }
        if (bx&0x800) {
            if (!vm_buffer(v,f->es,f->tf.edi,59,false) || dosvm_read(v,vm_ptr(f->es,f->tf.edi),crtc,59)) return -EFAULT;
            if (!vbe_crtc_valid(m,crtc)) { vm_low(&f->tf.eax,0x014F);return 0; }
        }
        if ((bx&0x800) && v->fullscreen) {
            uint8_t hw[256]={0};
            int e=vbe_hardware_call(v,0x4F01,0,m->number,0,hw,256,NULL);
            if (e || !vbe_crtc_physical_valid(m,crtc,hw)) { vm_low(&f->tf.eax,0x014F);return 0; }
        }
        /* D14 selects the linear model, else the windowed (banked) one. */
        if (dosvm_vbe_backing(v)) {
            uint8_t ctl;
            if (dosvm_read(v,0x487,&ctl,1)) return -EFAULT;
            ctl=(ctl&0x7F)|((bx&0x8000)>>8);
            dosvm_vga_sync(v,true);
            /* Withdraw the old transport before clearing/reusing guest RAM. */
            if (v->fullscreen) {
                int e=dosvm_fullscreen_mode_begin(v);
                if (e) { dosvm_fullscreen_mode_changed(v); return e; }
                /* The old metadata and pixels remain intact until firmware
                 * accepts the new mode. A rejected BIOS set restores the old
                 * transport; it never clears a failed request's guest image. */
                uint64_t until=deadline_after_ms(DOSVM_VBE_MODE_RETRY_MS);
                do {
                    e=display_fullscreen_vbe_mode(m->number,(bx&0x800) ? crtc : NULL);
                    if (e!=-EBUSY || deadline_passed(until)) break;
                    task_sleep_ms(1);
                } while (true);
                if (e) {
                    dosvm_fullscreen_mode_changed(v);
                    vm_low(&f->tf.eax,0x014F);return 0;
                }
            }
            unsigned clear_pages=0;
            if (!(bx&0x8000)) {
                unsigned frame=((uint32_t)m->pitch*m->height+65535u)&~65535u;
                unsigned pages=vbe_memory(v)/frame;
                if (v->fullscreen && !display_fullscreen_native()) {
                    uint8_t hw[256];
                    int e=vbe_hardware_call(v,0x4F01,0,m->number,0,hw,256,NULL);
                    if (e) { dosvm_fullscreen_mode_changed(v);vm_low(&f->tf.eax,0x014F);return 0; }
                    unsigned hardware_pages=(unsigned)hw[g_boot.display.vbe_version>=0x300 ? 53 : 29]+1;
                    if (pages>hardware_pages) pages=hardware_pages;
                }
                clear_pages=pages*frame/PAGE_SIZE;
            }
            if (dosvm_write(v,0x487,&ctl,1)) { dosvm_fullscreen_mode_changed(v);return -EFAULT; }
            if (clear_pages) dosvm_pool_zero(v,v->vbe_buffer.base,clear_pages);
            v->vbe_mode=bx&0x1FF; v->video_presented=false;
            v->vbe_linear=(bx&0x4000)!=0; v->vbe_bank=0;
            v->vbe_pitch=dos_video_mode(v->vbe_mode)->pitch; v->vbe_start=0;
            v->vbe_flip_pending=false; v->vbe_copy_scanout=false; v->vbe_scanout_dirty=true;
            vbe_dac_width(v,6); v->vbe_hardware=false; v->vbe_stereo=false;
            v->vbe_custom_crtc=(bx&0x800)!=0; memcpy(v->vbe_crtc,crtc,59);
            v->vbe_frame_us=0;
            if (v->vbe_custom_crtc) v->vbe_frame_us=(uint32_t)((uint64_t)vm_u16(crtc)*vm_u16(crtc+6)*1000000u/vm_u32(crtc+13));
            v->video_blank=0;v->video_vblank_us=0;
            v->vga.display_changes++;
            bool retained=v->fullscreen;
            dosvm_fullscreen_view_changed(v); /* firmware already programmed */
            if (retained && !v->fullscreen_error) klog("[dosvm] fullscreen_mode vm=%u generation=%u mode=%u result=0",
                v->info.key.id,v->info.key.generation,v->vbe_mode);
            dosvm_vga_direct(v); /* windowed model: open window A at bank 0 */
            dosvm_launch_video(v); ok=!v->fullscreen || !v->fullscreen_error;
        }
    } else if (ax==0x4F03 && vbe_present(v)) {
        uint8_t mode,ctl;
        if (dosvm_read(v,0x449,&mode,1) || dosvm_read(v,0x487,&ctl,1)) return -EFAULT;
        vm_low(&f->tf.ebx,(v->vbe_mode ? v->vbe_mode|(v->vbe_linear ? 0x4000 : 0) : mode)|((ctl&0x80)<<8)); ok=true;
    } else if (ax==0x4F05 && (bx>>8)<=1) {
        /* Window A only (B is absent); 64 KiB granularity. A linear mode
         * fails with AH=03h (VBE Function 05h implementation note). */
        if (v->vbe_mode && !bl && v->vbe_linear) { vm_low(&f->tf.eax,0x034F); return 0; }
        if (!v->vbe_mode || bl) ok=false;
        else if (bx>>8) { vm_low(&f->tf.edx,v->vbe_bank); ok=true; }
        else if (dx<v->vbe_buffer.bytes/65536u) {
            v->vbe_bank=(uint16_t)dx;
            dosvm_vga_direct(v);  /* collect the old bank's D pages, map the new one */
            ok=true;
        }
    } else if (ax==0x4F0A && !bl) {
        /* Real-mode pointer and length of the protected-mode table. */
        f->es=0xF000; vm_low(&f->tf.edi,DOSVM_VBE_PM_TABLE); vm_low(&f->tf.ecx,sizeof(vbe_pm_table)); ok=true;
    } else if (ax==0x4F06 && bl<=3 && v->vbe_mode) {
        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
        if (v->fullscreen && v->vbe_hardware) {
            struct biosvm_regs r={.eax=ax,.ebx=bx,.ecx=cx};
            int e=display_fullscreen_vbe(&r,NULL,0);
            if (e) return e;
            if ((uint16_t)r.eax!=0x004F) { vm_low(&f->tf.eax,(uint16_t)r.eax);return 0; }
            unsigned pitch=(uint16_t)r.ebx;
            if (bl==3 && pitch>vbe_memory(v)/m->height) {
                pitch=(vbe_memory(v)/m->height)&~255u;
                if (pitch<m->pitch) pitch=m->pitch;
                r.ecx=pitch/((m->bpp+7u)/8u);
            }
            if (!pitch || ((bl==0 || bl==2) && !vbe_view_valid(m,pitch,v->vbe_start,vbe_memory(v)))) {
                struct biosvm_regs restored;
                e=vbe_hardware_call(v,0x4F06,2,v->vbe_pitch,0,NULL,0,&restored);
                if (e || (uint16_t)restored.ebx!=v->vbe_pitch)
                    v->fullscreen_error=e ? e : -EIO;
                vm_low(&f->tf.eax,0x024F);return 0;
            }
            if (bl==0 || bl==2) { v->vbe_pitch=pitch;v->vbe_flip_pending=false;v->video_presented=false;v->vga.display_changes++; }
            vm_low(&f->tf.ebx,pitch);vm_low(&f->tf.ecx,(uint16_t)r.ecx);
            unsigned lines=vbe_memory(v)/pitch;
            if (lines>(uint16_t)r.edx) lines=(uint16_t)r.edx;
            vm_low(&f->tf.edx,lines); vm_low(&f->tf.eax,0x004F);return 0;
        }
        unsigned pixel=(m->bpp+7u)/8u;
        unsigned maximum=(vbe_memory(v)/m->height)&~3u;
        if (maximum>65532) maximum=65532;
        unsigned pitch=bl==3 ? maximum : v->vbe_pitch;
        if (bl==0 || bl==2) {
            pitch=(cx*(bl==0 ? pixel : 1u)+3u)&~3u;
            if (!pitch || pitch>maximum || !vbe_view_valid(m,pitch,v->vbe_start,vbe_memory(v))) {
                vm_low(&f->tf.eax,0x024F); return 0;
            }
            if (v->fullscreen && dosvm_fullscreen_mode_begin(v)) return -EAGAIN;
            v->vbe_pitch=pitch; v->vbe_flip_pending=false; v->vbe_copy_scanout=true;
            v->vbe_scanout_dirty=true; v->video_presented=false; v->vga.display_changes++;
            if (v->fullscreen) dosvm_fullscreen_view_changed(v);
        }
        vm_low(&f->tf.ebx,pitch); vm_low(&f->tf.ecx,pitch/pixel);
        unsigned lines=vbe_memory(v)/pitch;
        vm_low(&f->tf.edx,lines>65535 ? 65535 : lines); ok=true;
    } else if (ax==0x4F07 && !(bx&0xFF00) && v->vbe_mode) {
        if (bl==3 || bl==0x83 || bl==5 || bl==6) {
            unsigned flags=vm_u16(v->vbe_hw_info);
            if (!v->fullscreen || !v->vbe_hardware || !(flags&0x800) ||
                ((bl==3 || bl==0x83) && (!(flags&0x1000) ||
                 !vbe_view_valid(dos_video_mode(v->vbe_mode),v->vbe_pitch,f->tf.ecx,vbe_memory(v)) ||
                 !vbe_view_valid(dos_video_mode(v->vbe_mode),v->vbe_pitch,f->tf.edx,vbe_memory(v))))) {
                vm_low(&f->tf.eax,0x014F);return 0;
            }
            int e=dosvm_vbe_flush(v,false); if (e<0) return e;
            struct biosvm_regs r={.eax=ax,.ebx=bx,.ecx=f->tf.ecx,.edx=f->tf.edx};
            e=display_fullscreen_vbe(&r,NULL,0); if (e) return e;
            if ((uint16_t)r.eax==0x004F) {
                if (bl==5 || bl==6) v->vbe_stereo=bl==5;
                else { v->vbe_right_start=f->tf.edx; v->vbe_pending_start=f->tf.ecx;
                    v->vbe_flip_pending=bl==3; if (bl==0x83) v->vbe_start=f->tf.ecx;
                    v->video_starts++; }
            }
            vm_low(&f->tf.eax,(uint16_t)r.eax);return 0;
        }
        if ((bl==1 || bl==4) && v->fullscreen && v->vbe_hardware) {
            struct biosvm_regs r={.eax=ax,.ebx=bx};
            int e=display_fullscreen_vbe(&r,NULL,0);if (e) return e;
            if ((uint16_t)r.eax==0x004F) {
                if (bl==1) {
                    unsigned pixel=(dos_video_mode(v->vbe_mode)->bpp+7u)/8u;
                    uint64_t start=(uint64_t)(uint16_t)r.edx*v->vbe_pitch+(uint16_t)r.ecx*pixel;
                    if (start>UINT32_MAX || !vbe_view_valid(dos_video_mode(v->vbe_mode),v->vbe_pitch,(unsigned)start,vbe_memory(v))) { vm_low(&f->tf.eax,0x014F);return 0; }
                    v->vbe_start=(unsigned)start;
                    vm_low(&f->tf.ecx,(uint16_t)r.ecx);vm_low(&f->tf.edx,(uint16_t)r.edx);
                } else {
                    vm_low(&f->tf.ecx,(uint16_t)r.ecx);
                    if ((uint16_t)r.ecx && v->vbe_flip_pending) { v->vbe_start=v->vbe_pending_start;v->vbe_flip_pending=false; }
                }
            }
            vm_low(&f->tf.eax,(uint16_t)r.eax);return 0;
        }
        if (bl==1) {
            unsigned pixel=(dos_video_mode(v->vbe_mode)->bpp+7u)/8u;
            vm_low(&f->tf.ecx,(v->vbe_start%v->vbe_pitch)/pixel);
            vm_low(&f->tf.edx,v->vbe_start/v->vbe_pitch); ok=true;
        } else if (bl==4) {
            vm_low(&f->tf.ecx,!v->vbe_flip_pending); ok=true;
        } else if (bl==0 || bl==0x80 || bl==2 || bl==0x82) {
            unsigned pixel=(dos_video_mode(v->vbe_mode)->bpp+7u)/8u;
            uint64_t start=(bl&2) ? f->tf.ecx : (uint64_t)dx*v->vbe_pitch+cx*pixel;
            if (start<=UINT32_MAX && ((bl&2) || cx*pixel<v->vbe_pitch)) {
                int e=vbe_set_start(v,f,(unsigned)start,bl);
                if (e<0) return e;
                if (e==2) return 0;
                ok=e!=0;
            }
        }
    } else if (ax==0x4F08 && vbe_present(v) && (bl==0 || bl==1)) {
        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
        if (m && m->bpp!=8) { vm_low(&f->tf.eax,0x034F); return 0; }
        if (v->fullscreen && v->vbe_hardware) {
            struct biosvm_regs r={.eax=ax,.ebx=bx};
            int e=display_fullscreen_vbe(&r,NULL,0); if (e) return e;
            if ((uint16_t)r.eax==0x004F) {
                unsigned bits=(r.ebx>>8)&255;
                if (bits!=6 && bits!=8) { vm_low(&f->tf.eax,0x014F);return 0; }
                vbe_dac_width(v,bits);v->vga.display_changes++;
                vm_low(&f->tf.ebx,(bits<<8)|bl);
            }
            vm_low(&f->tf.eax,(uint16_t)r.eax);return 0;
        }
        if (bl==1 || (bx>>8)>=6) {
            if (!bl) {
                unsigned bits=(bx>>8)>=8 ? 8 : 6;
                if (v->vga.dac_bits!=bits) {
                    vbe_dac_width(v,bits); v->vga.display_changes++;
                }
            }
            vm_low(&f->tf.ebx,((v->vga.dac_bits==8 ? 8 : 6)<<8)|bl); ok=true;
        }
    } else if (ax==0x4F09 && v->vbe_mode && (bl==0 || bl==1 || bl==0x80) && dx<=256 && cx<=256-dx) {
        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
        if (m->bpp!=8) { vm_low(&f->tf.eax,0x034F); return 0; }
        bool read=bl==1; unsigned bytes=cx*4;
        uint8_t palette[1024];
        if (!bytes) { vm_low(&f->tf.eax,0x004F); return 0; }
        if (!vm_buffer(v,f->es,f->tf.edi,bytes,read)) return -EFAULT;
        unsigned at=vm_ptr(f->es,f->tf.edi);
        if (!read && dosvm_read(v,at,palette,bytes)) return -EFAULT;
        if (!read && v->fullscreen && v->vbe_hardware) {
            struct biosvm_regs r={.eax=ax,.ebx=bx,.ecx=cx,.edx=dx};
            /* fx-e500dos: a guest at a width the adapter could not take
             * (vbe_restore_dac) has its entries converted for the firmware;
             * the shadow below keeps the guest's own values, read again. */
            bool converted=vbe_dac_hardware(v,palette,cx);
            int e=display_fullscreen_vbe(&r,palette,bytes); if (e) return e;
            if (converted && dosvm_read(v,at,palette,bytes)) return -EFAULT;
            if ((uint16_t)r.eax!=0x004F) { vm_low(&f->tf.eax,(uint16_t)r.eax);return 0; }
        } else if (bl==0x80) vbe_wait_retrace(vbe_next_retrace(v));
        for (unsigned i=0;i<cx;i++) {
            uint8_t *entry=palette+4*i;
            for (unsigned k=0;k<3;k++) {
                if (read) entry[k]=v->vga.dac[dx+i][2-k];
                else v->vga.dac[dx+i][2-k]=entry[k]&(v->vga.dac_bits==8 ? 255 : 63);
            }
            entry[3]=0;
        }
        if (read && dosvm_write(v,at,palette,bytes)) return -EFAULT;
        if (!read) v->vga.display_changes++;
        ok=true;
    } else if (ax==0x4F0B && !bl && vbe_available(v,dx) && f->tf.ecx) {
        if (v->fullscreen) {
            if (g_boot.display.vbe_version<0x300 || !display_fullscreen_supported(dx)) { vm_low(&f->tf.eax,0x014F);return 0; }
            struct biosvm_regs r;
            int e=vbe_hardware_call(v,ax,bx,f->tf.ecx,dx,NULL,0,&r);
            if (!e) { f->tf.ecx=r.ecx;ok=true; }
        } else ok=true; /* virtual PLL accepts the requested normalized Hz */
    } else if (ax==0x4F09 && (bl==2 || bl==3)) {
        vm_low(&f->tf.eax,0x024F); return 0; /* no secondary palette */
    }
    vm_low(&f->tf.eax,ok ? 0x004F : 0x014F);
    return 0;
}

int dosvm_vbe_bios(struct dosvm *v,struct v86_frame *f)
{
    unsigned ax=(uint16_t)f->tf.eax;
    int acquired=0;
    /* 4F05h changes the VM's RAM window, never the physical BIOS bank.
     * A firmware pin sets fullscreen_hold, which deliberately blocks PTE
     * remaps in video_direct(): pinning this local call acknowledged every
     * bank while leaving A000h mapped to bank zero (Warcraft II's 102-row
     * strip). No firmware continuation or yielding work needs that pin. */
    if (v->fullscreen && v->vbe_hardware && ax!=0x4F02 && ax!=0x4F04 && ax!=0x4F05) {
        acquired=dosvm_fullscreen_vbe_begin(v);
        if (acquired<0) return acquired;
    }
    int e=vbe_bios(v,f);
    dosvm_fullscreen_vbe_end(v,acquired);
    return e;
}

int dosvm_vbe_map(struct dosvm *v,struct v86_frame *f,unsigned ax)
{
    if (!v->dpmi.clients) return 1;
    unsigned client=v->dpmi.clients-1;
    uint32_t address=((uint32_t)(uint16_t)f->tf.ebx<<16)|(uint16_t)f->tf.ecx;
    if (ax==0x0801) {
        for (unsigned i=0;i<8;i++) if (v->vbe_map_refs[client][i] && v->vbe_map_address[client][i]==address) {
            v->vbe_map_refs[client][i]--;
            bool mapped=false;
            for (unsigned j=0;j<8;j++) mapped|=v->vbe_map_refs[client][j]!=0;
            v->vbe_mapped[client]=mapped;
            return 0;
        }
        return 1;
    }
    uint32_t bytes=((uint32_t)(uint16_t)f->tf.esi<<16)|(uint16_t)f->tf.edi;
    unsigned offset=address-DOS_VBE_PHYS;
    if (ax==0x0800 && !v->vbe_mapped[client] && address==DOS_VBE_PHYS && v->vbe_map_reports<4) {
        v->vbe_map_reports++;
        klog("[dosvm] vbe_map vm=%u generation=%u token=%08x bytes=%u capacity=%u hardware_bytes=%u pool_used=%u pool_quota=%u",
             v->info.key.id,v->info.key.generation,address,bytes,v->vbe_bytes,
             g_boot.display.vram_bytes,v->info.pool_used,v->memory.quota);
    }
    if (ax!=0x0800 || !bytes || offset>=v->vbe_bytes || bytes>v->vbe_bytes-offset ||
        !vbe_present(v) || !dosvm_vbe_backing(v)) return 1;
    unsigned slot=8;
    for (unsigned i=0;i<8;i++) {
        if (v->vbe_map_refs[client][i] && v->vbe_map_address[client][i]==v->vbe_buffer.base+offset) { slot=i;break; }
        if (!v->vbe_map_refs[client][i]) slot=i;
    }
    if (slot==8 || v->vbe_map_refs[client][slot]==UINT32_MAX) return 1;
    v->vbe_map_address[client][slot]=v->vbe_buffer.base+offset;
    v->vbe_map_refs[client][slot]++;
    v->vbe_mapped[client]=true;
    vm_low(&f->tf.ebx,(v->vbe_buffer.base+offset)>>16); vm_low(&f->tf.ecx,v->vbe_buffer.base+offset);
    return 0;
}

static uint32_t *vbe_pte(struct dosvm *v,unsigned page)
{
    uint32_t va=v->vbe_buffer.base+page*PAGE_SIZE;
    uint32_t *pd=P2V(v->as.pd_phys);
    return &((uint32_t *)P2V(pd[va>>22]&~0xFFFu))[(va>>12)&1023];
}
/* war2vbe: the buffer pages are pinned resident (vbe_backing), so a present
 * PTE names a stable frame the bank window may alias. While a direct LFB
 * lease holds the buffer's PTEs they name the provider's borrowed aperture,
 * never a frame to alias (a lease exists only for linear modes, see
 * dosvm_vbe_direct_enter, so no bank window is open then). */
uint32_t dosvm_vbe_frame(struct dosvm *v,unsigned page)
{
    if (!v->vbe_buffer.used || page>=v->vbe_buffer.pages || !v->as.pd_phys || v->vbe_direct.pages) return 0;
    uint32_t va=v->vbe_buffer.base+page*PAGE_SIZE;
    if (!(((uint32_t *)P2V(v->as.pd_phys))[va>>22]&PTE_P)) return 0;
    uint32_t pte=*vbe_pte(v,page);
    return pte&PTE_P ? pte&~0xFFFu : 0;
}
/* Window and kernel stores reach the presenter and the full-screen flush as
 * the D bits a linear store sets (the VDD's Get_Mod model, fx-27). */
void dosvm_vbe_mark(struct dosvm *v,unsigned page,uint32_t pages)
{
    for (unsigned i=0;i<32 && pages;i++,pages>>=1)
        if ((pages&1) && dosvm_vbe_frame(v,page+i)) *vbe_pte(v,page+i)|=0x40u;
}
static void vbe_invalidate(struct dosvm *v,unsigned page)
{
    if (read_cr3()==v->as.pd_phys) invlpg(v->vbe_buffer.base+page*PAGE_SIZE);
}
bool dosvm_vbe_direct_enter(struct dosvm *v)
{
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    struct display_lfb lfb={0};
    /* war2vbe: only the linear model (4F02h D14) borrows the LFB. A windowed
     * mode keeps the RAM buffer under its bank window and the copy flush:
     * the provider exposes no bank register, and the window must never alias
     * the borrowed aperture. */
    if (!m || !v->vbe_linear || v->vbe_copy_scanout || v->video_direct || !v->fullscreen_hold || v->vbe_direct.pages ||
        !v->vbe_buffer.used || display_fullscreen_lfb(&lfb)) return false;
    /* fx-dosvesa (trial log duke3d-vesa-800): borrow every page the guest's
     * VBE memory reaches, not only the visible frame. Duke Nukem 3D cycles
     * min(NumberOfImagePages+1, 8) pages of its LFB (BUILD ENGINE.C nextpage,
     * VES2.H setvisualpage); with only page 0 borrowed, frames 1-7 were drawn
     * in RAM and copied to the adapter by dosvm_vbe_flush inside every 4F07h,
     * between the game's own retrace test (qlimitrate) and the CRTC write,
     * and page 0 alone was drawn straight into VRAM: uneven frame times and
     * flips that missed the retrace. A full-screen VM owns the adapter's
     * memory as under the Windows 98 VDD; physical and RAM offsets match. */
    unsigned frame=(m->pitch*m->height+PAGE_SIZE-1)/PAGE_SIZE;
    unsigned pages=frame;
    if (v->vbe_hardware && v->vbe_hw_bytes/PAGE_SIZE>frame) {
        pages=v->vbe_hw_bytes/PAGE_SIZE;
        if (pages>lfb.bytes/PAGE_SIZE) pages=lfb.bytes/PAGE_SIZE;
        if (pages>v->vbe_buffer.pages) pages=v->vbe_buffer.pages;
        if (pages>DOS_VBE_BYTES/PAGE_SIZE) pages=DOS_VBE_BYTES/PAGE_SIZE;
        if (pages<frame) pages=frame; /* the checks below still refuse a short extent */
    }
    uint32_t bytes=pages*PAGE_SIZE;
    if (!lfb.mapped || !lfb.physical || (lfb.physical&(PAGE_SIZE-1)) ||
        (uint64_t)lfb.physical+bytes>0x100000000ull || lfb.bytes<bytes ||
        lfb.width!=m->width || lfb.height!=m->height || lfb.pitch!=m->pitch || lfb.bpp!=m->bpp ||
        (lfb.cache_flags!=0 && lfb.cache_flags!=(PTE_PCD|PTE_PWT)) ||
        !vmm_cache_alias_ok(lfb.physical,bytes,lfb.cache_flags) || pages>v->vbe_buffer.pages)
        return false;
    /* The buffer is pinned for its lifetime. Save every exact PTE before any
     * changes, and prove that it still names the retained pool frame. */
    for (unsigned i=0;i<pages;i++) {
        uint32_t pte=0,phys=0;
        uint32_t va=v->vbe_buffer.base+i*PAGE_SIZE;
        if (!as_lookup(&v->as,va,&pte) || (pte&(PTE_P|PTE_U|PTE_W|PTE_BORROWED))!=(PTE_P|PTE_U|PTE_W) ||
            dosvm_pool_frame(v,va,false,false,&phys) || phys!=(pte&~0xFFFu)) return false;
        unsigned index=(va-VM_POOL_BASE)/PAGE_SIZE;
        for (unsigned w=0;w<VM_POOL_WINDOWS;w++)
            if (v->memory.pool.window[w]==index+1) return false;
        v->vbe_direct.saved[i]=pte;
    }
    /* Include the tail of the last page: it is accessible to the guest too.
     * No guest PTE has changed if the provider refuses any copy. */
    for (unsigned i=0;i<pages;i++)
        if (display_fullscreen_write(i*PAGE_SIZE,P2V(v->vbe_direct.saved[i]&~0xFFFu),PAGE_SIZE)) return false;
    framebuffer_write_drain();
    uint32_t flags=irq_save();
    v->vbe_direct.lfb=lfb; v->vbe_direct.base=v->vbe_buffer.base;
    v->vbe_direct.revoking=false;
    for (unsigned i=0;i<pages;i++) {
        *vbe_pte(v,i)=(lfb.physical+i*PAGE_SIZE)|PTE_P|PTE_U|PTE_W|PTE_BORROWED|lfb.cache_flags;
        vbe_invalidate(v,i);
    }
    v->vbe_direct.pages=pages;
    irq_restore(flags);
    return true;
}
void dosvm_vbe_direct_withdraw(struct dosvm *v)
{
    uint32_t flags=irq_save();
    if (v->vbe_direct.pages && !v->vbe_direct.revoking) {
        v->fullscreen_hold=true;
        v->vbe_direct.revoking=true;
        for (unsigned i=0;i<v->vbe_direct.pages;i++) {
            *vbe_pte(v,i)&=~(PTE_U|PTE_W);
            vbe_invalidate(v,i);
        }
    }
    irq_restore(flags);
}
bool dosvm_vbe_direct_revoke(struct dosvm *v)
{
    uint32_t flags=irq_save();
    if (v->vbe_direct.copying) { irq_restore(flags); return false; }
    if (!v->vbe_direct.pages) { irq_restore(flags); return true; }
    v->vbe_direct.copying=true;
    dosvm_vbe_direct_withdraw(v);
    irq_restore(flags);
    framebuffer_write_drain();
    /* The withdrawn VM cannot issue stores, and pool aliases cannot be
     * republished. No allocation, wait or pool dirty sampler touches MMIO. */
    for (unsigned i=0;i<v->vbe_direct.pages;i++) {
        /* Dword reads: the whole borrowed extent (up to the 16 MiB ceiling)
         * returns on every revocation, and each uncached/WC read is one bus
         * cycle (Intel SDM Vol. 3A 12.3: WC reads are not cached). */
        typedef uint32_t lfb_word __attribute__((may_alias));
        lfb_word *to=P2V(v->vbe_direct.saved[i]&~0xFFFu);
        volatile const lfb_word *from=(volatile const lfb_word *)(v->vbe_direct.lfb.mapped+i*PAGE_SIZE);
        for (unsigned k=0;k<PAGE_SIZE/4;k++) to[k]=from[k];
        uint32_t phys;
        (void)dosvm_pool_frame(v,v->vbe_direct.base+i*PAGE_SIZE,true,false,&phys);
        /* Do not yield inside a fault/IRQ-off stop. A normal display worker
         * remains preemptible, while copying pins the entire transaction. */
        if ((read_eflags()&0x200u) && !(g_current && g_current->preempt_holds)) kpreempt_point();
    }
    flags=irq_save();
    for (unsigned i=0;i<v->vbe_direct.pages;i++) {
        /* Restored RAM is authoritative and dirty even for stores made by
         * the CPU guest rather than the monitor. Preserve original flags. */
        *vbe_pte(v,i)=v->vbe_direct.saved[i]|PTE_D;
        vbe_invalidate(v,i);
    }
    v->vbe_direct.pages=0; v->vbe_direct.copying=false;
    v->vbe_direct.lfb.mapped=0; v->vbe_direct.revoking=false;
    v->video_presented=false; v->video_lut_valid=false;
    irq_restore(flags);
    return true;
}
int dosvm_vbe_direct_transfer(struct dosvm *v,uint32_t linear,void *buffer,unsigned bytes,bool write)
{
    uint32_t flags=irq_save();
    uint32_t off=linear-v->vbe_direct.base;
    if (!v->vbe_direct.pages || off>=v->vbe_direct.pages*PAGE_SIZE) { irq_restore(flags); return 0; }
    if (v->vbe_direct.revoking || bytes>v->vbe_direct.pages*PAGE_SIZE-off) { irq_restore(flags); return -EAGAIN; }
    volatile uint8_t *p=v->vbe_direct.lfb.mapped+off;
    uint8_t *b=buffer;
    for (unsigned i=0;i<bytes;i++) { if (write) p[i]=b[i]; else b[i]=p[i]; }
    if (write) *vbe_pte(v,off/PAGE_SIZE)|=PTE_D;
    irq_restore(flags);
    return 1;
}
bool dosvm_vbe_dirty(struct dosvm *v,bool clear)
{
    bool dirty=false;
    dosvm_vga_bank_collect(v);
    for (unsigned i=0;i<v->vbe_buffer.pages;i++) {
        uint32_t *pte=vbe_pte(v,i);
        if (*pte&0x40) {
            dirty=true;
            if (clear) { *pte&=~0x40u; if (read_cr3()==v->as.pd_phys) invlpg(v->vbe_buffer.base+i*PAGE_SIZE); }
        }
    }
    return dirty;
}
int dosvm_vbe_flush(struct dosvm *v,bool force)
{
    dosvm_vbe_update(v);
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!m || !v->vbe_buffer.used) return -EIO;
    if (v->vbe_hardware && (v->fullscreen || v->fullscreen_hold)) {
        if (v->fullscreen_error) return v->fullscreen_error;
        if (v->vbe_direct.revoking) return 0;
        dosvm_vga_bank_collect(v);
        bool dirty=false;
        for (unsigned i=0;i<v->vbe_hw_bytes/PAGE_SIZE;i++) {
            uint32_t *pte=vbe_pte(v,i);
            if (!force && !(*pte&PTE_D)) continue;
            if (i>=v->vbe_direct.pages) {
                int e=display_fullscreen_write(i*PAGE_SIZE,P2V(*pte&~0xFFFu),PAGE_SIZE);
                if (e) return e;
            }
            dirty|=!!(*pte&PTE_D);*pte&=~PTE_D;
            vbe_invalidate(v,i);
        }
        framebuffer_write_drain();return dirty || force;
    }
    if (v->vbe_copy_scanout) {
        dosvm_vga_bank_collect(v);
        force|=v->vbe_scanout_dirty;
        bool dirty=dosvm_vbe_dirty(v,false);
        if (!force && !dirty) return 0;
        unsigned row=m->width*((m->bpp+7u)/8u);
        for (unsigned y=0;y<m->height;y++) {
            if (dosvm_read(v,v->vbe_buffer.base+v->vbe_start+y*v->vbe_pitch,v->vbe_pixels,row)) return -EFAULT;
            int e=display_fullscreen_write(y*m->pitch,v->vbe_pixels,row);
            if (e) return e;
        }
        (void)dosvm_vbe_dirty(v,true);
        v->vbe_scanout_dirty=false;
        framebuffer_write_drain();
        return dirty || force;
    }
    if (v->vbe_direct.pages) {
        if (v->vbe_direct.revoking) return 0;
        framebuffer_write_drain();
        bool dirty=false;
        for (unsigned i=0;i<v->vbe_direct.pages;i++) {
            uint32_t *pte=vbe_pte(v,i);
            if (*pte&PTE_D) { dirty=true; *pte&=~PTE_D; vbe_invalidate(v,i); }
        }
        return dirty;
    }
    unsigned bytes=m->pitch*m->height; bool dirty=false;
    dosvm_vga_bank_collect(v);
    for (unsigned i=0;i<(bytes+PAGE_SIZE-1)/PAGE_SIZE;i++) {
        uint32_t *pte=vbe_pte(v,i);
        if (!force && !(*pte&0x40)) continue;
        unsigned n=bytes-i*PAGE_SIZE; if (n>PAGE_SIZE) n=PAGE_SIZE;
        int e=display_fullscreen_write(i*PAGE_SIZE,P2V(*pte&~0xFFFu),n);
        if (e) return e;
        dirty|=!!(*pte&0x40); *pte&=~0x40u;
        if (read_cr3()==v->as.pd_phys) invlpg(v->vbe_buffer.base+i*PAGE_SIZE);
    }
    return dirty;
}
/* fx-27: collect and clear the D bits of the visible buffer pages (bounded
 * by DOS_VBE_BYTES / 4 KiB), as the VDD's Get_Mod/Clear_Mod report the
 * video memory modified since the previous update (Windows 3.0 Virtual
 * Device Adaptation Guide 18.4.1) and QEMU vga.c redraws only lines whose
 * pages are dirty (memory_region_snapshot_get_dirty). */
static bool vbe_collect(struct dosvm *v, unsigned first,unsigned bytes, uint32_t pages[DOS_VBE_BYTES / PAGE_SIZE / 32])
{
    /* Every buffer page's D bit is consumed, as dosvm_vbe_dirty(v, true)
     * did, so off-screen stores do not keep the present sampler signalled;
     * only visible pages mark rows. */
    bool dirty = false;
    unsigned visible = (bytes + PAGE_SIZE - 1) / PAGE_SIZE;
    dosvm_vga_bank_collect(v);
    for (unsigned i = 0; i < v->vbe_buffer.pages && i < DOS_VBE_BYTES / PAGE_SIZE; i++) {
        uint32_t *pte = vbe_pte(v, i);
        if (!(*pte & 0x40)) continue;
        if (i >= first/PAGE_SIZE && i < visible) { pages[i / 32] |= 1u << (i % 32); dirty = true; }
        *pte &= ~0x40u;
        if (read_cr3() == v->as.pd_phys) invlpg(v->vbe_buffer.base + i * PAGE_SIZE);
    }
    return dirty;
}
static bool vbe_span_dirty(const uint32_t pages[], unsigned first, unsigned bytes)
{
    for (unsigned page = first / PAGE_SIZE; page <= (first + bytes - 1) / PAGE_SIZE; page++)
        if (pages[page / 32] & (1u << (page % 32))) return true;
    return false;
}
/* The existing VGA index cache also fits the 640x480 sampled VBE8 image.
 * PTE dirt alone is not pixel damage. Retain exactly the sampled bytes so
 * changed rows need no shared-surface readback, just like Mode X/13h. */
static unsigned vbe_row_changed(struct dosvm *v,const uint8_t *pixels,unsigned y,
                                unsigned width,bool force,uint8_t mask,const uint32_t delta[8])
{
    uint8_t *previous=v->video_indexes[y];
    bool differs=false;
    if (width==DOSVM_VIDEO_WIDTH) {
        differs=memcmp(previous,pixels,DOSVM_VIDEO_WIDTH)!=0;
        memcpy(previous,pixels,DOSVM_VIDEO_WIDTH);
    } else for (unsigned x=0,sx=0,acc=0;x<DOSVM_VIDEO_WIDTH;x++) {
        differs|=previous[x]!=pixels[sx]; previous[x]=pixels[sx];
        for (acc+=width;acc>=DOSVM_VIDEO_WIDTH;acc-=DOSVM_VIDEO_WIDTH) sx++;
    }
    if (force) return 1;
    if (differs) return 2;
    if (!delta) return 0;
    for (unsigned x=0;x<DOSVM_VIDEO_WIDTH;x++) {
        unsigned index=previous[x]&mask;
        if (delta[index/32]&(1u<<(index%32))) return 2;
    }
    return 0;
}
/* Only rows whose source footprint meets a dirty page or a changed palette
 * are converted; mode changes redraw every row. Native 800x600 uses exact
 * coverage in both axes (vbe_coverage.h); 640x480 keeps the index cache.
 * Both paths use the VGA palette lookup and integer pixel arithmetic. */
static int vbe_render(struct dosvm *v,int (*row)(void *,unsigned,const void *,unsigned),
                      void *arg,uint64_t tick,struct ciuki_rect *damage,bool capture)
{
    dosvm_vbe_update(v);
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!m || !v->vbe_buffer.used) return -EIO;
    unsigned pitch=v->vbe_pitch,start=v->vbe_start;
    uint64_t period=vbe_period(v);
    if (!v->video_presented || v->video_period_us!=period) {
        v->video_due_us=v->video_presented ? v->video_tick*1000u+period : tick*1000u;
        v->video_period_us=period;
    }
    if (v->video_presented && tick<v->video_due_us/1000u) return 0;
    v->present_samples++;
    v->video_due_us=dosvm_vga_next_due(v->video_due_us,period,tick);
    uint64_t begin=dosvm_perf_task_clock();
    unsigned bpp=(m->bpp+7u)/8u, row_bytes=m->width*bpp;
    uint32_t pages[DOS_VBE_BYTES/PAGE_SIZE/32]={0};
    bool dirty=!capture && vbe_collect(v,start,start+(m->height-1)*pitch+row_bytes,pages);
    if (dirty) dosvm_launch_video(v);
    uint32_t display=v->vga.display_changes;
    bool full=!v->video_presented || v->video_display!=display;
    if (!full && !dirty) { v->perf.present_cycles+=dosvm_perf_task_clock()-begin; return 0; }
    uint16_t mode=v->vbe_mode;
    uint32_t base=v->vbe_buffer.base;
    v->video_present_rate=(unsigned)((1000000u+vbe_period(v)/2)/vbe_period(v));
    uint32_t palette_delta[8]={0};
    bool palette_changed=false;
    bool palette_only=v->video_presented && v->video_lut_valid &&
                      v->video_dac_mask==v->vga.dac_mask;
    if (m->bpp==8 && (!v->video_lut_valid || v->video_lut_display!=display)) {
        for (unsigned i=0;i<256;i++) {
            const uint8_t *p=v->vga.dac[i];
            uint32_t color=v->vga.dac_bits==8 ? ((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2] :
                (((p[0]<<2)|(p[0]>>4))<<16)|(((p[1]<<2)|(p[1]>>4))<<8)|(p[2]<<2)|(p[2]>>4);
            if (!v->video_lut_valid || color!=v->video_lut[i]) {
                palette_delta[i/32]|=1u<<(i%32); palette_changed=true;
            }
            v->video_lut[i]=color;
        }
        v->video_lut_display=display; v->video_lut_valid=true;
    }
    uint8_t mask=v->vga.dac_mask;
    /* True-colour scanout does not depend on the VGA DAC or its mask. */
    if (m->bpp!=8) palette_only=v->video_presented;
    bool coverage=m->width==800 && m->height==600 && (m->bpp==8 || m->bpp==16);
    uint8_t *pixels=v->vbe_pixels;
    unsigned first=DOSVM_VIDEO_HEIGHT,last=0,converted=UINT32_MAX;
    v->vbe_cover_row[0]=v->vbe_cover_row[1]=-1;   /* fx-doswin: rows of this present only */
    for (unsigned y=0;y<DOSVM_VIDEO_HEIGHT;y++) {
        if (!(y&3)) kpreempt_point();
        /* A mode change may release/reallocate the linear buffer. Never
         * dereference its old extent after a cooperative point. */
        if (v->vbe_mode!=mode || !v->vbe_buffer.used || v->vbe_buffer.base!=base || v->vbe_pitch!=pitch || v->vbe_start!=start ||
            ((v->fullscreen || v->fullscreen_hold) && !capture) || v->vbe_direct.revoking || v->info.state>=DOSVM_STOPPING) {
            v->video_presented=false;v->perf.present_cycles+=dosvm_perf_task_clock()-begin;return 0;
        }
        unsigned sy=coverage ? y+(y>>2) : y*m->height/DOSVM_VIDEO_HEIGHT;
        bool row_dirty=vbe_span_dirty(pages,start+sy*pitch,row_bytes);
        if (coverage) row_dirty|=vbe_span_dirty(pages,start+(sy+1)*pitch,row_bytes);
        if (!row_dirty && ((!full) || (palette_only && !palette_changed))) continue;
        bool proven=false;
        if (coverage) {
            /* fx-doswin: each source row is read and filtered horizontally
             * once per present; output rows y and y+1 share row sy+1 unless
             * y+1 is a multiple of 4 (vbe_coverage_h, exact). */
            unsigned slot[2];
            for (unsigned k=0;k<2;k++) {
                int32_t row=(int32_t)(sy+k);
                if (v->vbe_cover_row[0]==row) { slot[k]=0; continue; }
                if (v->vbe_cover_row[1]==row) { slot[k]=1; continue; }
                /* Keep the slot holding the bottom row (top: sy+1) or the top row. */
                slot[k]=k ? 1u-slot[0] : v->vbe_cover_row[0]==row+1 ? 1u : 0u;
                if (dosvm_read(v,base+start+(uint32_t)row*pitch,pixels,row_bytes)) {
                    v->vbe_cover_row[0]=v->vbe_cover_row[1]=-1;
                    v->video_presented=false;v->perf.present_cycles+=dosvm_perf_task_clock()-begin;return -EFAULT;
                }
                vbe_coverage_h(v->vbe_cover_rb[slot[k]],v->vbe_cover_g[slot[k]],pixels,bpp,mask,v->video_lut);
                v->vbe_cover_row[slot[k]]=row;
                v->perf.converted_bytes+=row_bytes;
            }
            vbe_coverage_v(v->video_pixels,v->vbe_cover_rb[slot[0]],v->vbe_cover_g[slot[0]],
                           v->vbe_cover_rb[slot[1]],v->vbe_cover_g[slot[1]],4-(y&3));
            /* Every index in both source rows contributes. The 640-column
             * sampled-index cache cannot prove this row unchanged: let the
             * writer compare RGB, including after DAC-only changes. */
        } else if (sy!=converted) {
            if (dosvm_read(v,base+start+sy*pitch,pixels,row_bytes)) {
                v->video_presented=false;v->perf.present_cycles+=dosvm_perf_task_clock()-begin;return -EFAULT;
            }
            if (m->bpp==8) {
                unsigned changed=vbe_row_changed(v,pixels,y,m->width,!palette_only,mask,
                                                 palette_changed ? palette_delta : 0);
                if (!changed) continue;
                proven=changed==2;
            }
            if (m->bpp==8 && m->width==DOSVM_VIDEO_WIDTH) {
                for (unsigned x=0;x<DOSVM_VIDEO_WIDTH;x++) v->video_pixels[x]=v->video_lut[pixels[x]&mask];
            } else for (unsigned x=0,sx=0,acc=0;x<DOSVM_VIDEO_WIDTH;x++) {
                uint32_t color;
                if (m->bpp==15 || m->bpp==16) {
                    unsigned c=vm_u16(pixels+2*sx),r=(c>>(m->bpp==15 ? 10 : 11))&31;
                    unsigned g=(c>>5)&(m->bpp==15 ? 31 : 63),b=c&31;
                    g=m->bpp==15 ? (g<<3)|(g>>2) : (g<<2)|(g>>4);
                    color=(((r<<3)|(r>>2))<<16)|(g<<8)|(b<<3)|(b>>2);
                } else if (m->bpp==24 || m->bpp==32) {
                    const uint8_t *p=pixels+bpp*sx;
                    color=p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16);
                } else color=v->video_lut[pixels[sx]&mask];
                v->video_pixels[x]=color;
                for (acc+=m->width;acc>=DOSVM_VIDEO_WIDTH;acc-=DOSVM_VIDEO_WIDTH) sx++;
            }
            v->perf.converted_bytes+=row_bytes;
            converted=sy;
        }
        v->video_row_proven=proven;
        int e=row(arg,y,v->video_pixels,sizeof(v->video_pixels));
        v->video_row_proven=false;
        if (e<0) { v->video_presented=false; v->perf.present_cycles+=dosvm_perf_task_clock()-begin; return e; }
        if (e>0) continue;
        v->perf.rows++;
        v->video_rows[y/32]|=1u<<(y%32);
        v->video_bands|=1ull<<(y/DOSVM_VIDEO_BAND);
        if(y<first)first=y;
        last=y+1;
    }
    /* A surface writer may yield to the guest. Preserve a pending mode or
     * palette change rather than acknowledging a mixed frame as current. */
    v->video_presented=v->vbe_mode==mode && v->vbe_pitch==pitch && v->vbe_start==start && v->vga.display_changes==display;
    v->video_tick=tick;v->video_display=display;
    v->video_dac_mask=mask;
    v->video_geometry=(cvga_geometry){.width=m->width,.height=m->height};
    v->perf.present_cycles+=dosvm_perf_task_clock()-begin;
    if(!last)return 0;
    v->video_frames++;
    *damage=(struct ciuki_rect){0,(int32_t)first,0,(int32_t)first,DOSVM_VIDEO_WIDTH,last-first};
    return 1;
}
int dosvm_vbe_present(struct dosvm *v,int (*row)(void *,unsigned,const void *,unsigned),
                      void *arg,uint64_t tick,struct ciuki_rect *damage)
{ return vbe_render(v,row,arg,tick,damage,false); }
int dosvm_vbe_capture(struct dosvm *v,int (*row)(void *,unsigned,const void *,unsigned),
                      void *arg,uint64_t tick,struct ciuki_rect *damage)
{
    memset(damage,0,sizeof(*damage));
    v->video_bands=0; memset(v->video_rows,0,sizeof(v->video_rows));
    return vbe_render(v,row,arg,tick,damage,true);
}
