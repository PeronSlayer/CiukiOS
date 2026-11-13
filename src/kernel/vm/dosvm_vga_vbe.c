/* Synthetic VBE with legacy VGA, windowed (banked) and linear modes; pool RAM
 * remains VM-owned and guest physical tokens never grant host memory.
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
#include "dosvm_internal.h"
#include "vbe_coverage.h"

/* VBE 2.0 Function 0Ah table at F000:38C0 (war2vbe): word offsets of the
 * 32-bit SetWindow, SetDisplayStart and SetPrimaryPalette code, no
 * ports/memory sub-table (0000h), then relocatable 32-bit code, which callers
 * copy or run in place (VBE Core Functions 3.0, Function 0Ah). SetWindow
 * (BH=0, BL=window, DX=bank) is INT 10h AX=4F05h through the DPMI host;
 * SetDisplayStart has only start 0; SetPrimaryPalette (CX entries from DX,
 * ES:EDI blue/green/red/0) writes the VGA DAC ports. Source, nasm -f bin:
 *   dw window-table, start-table, palette-table, 0
 *   window: push eax / mov ax,4F05h / int 10h / pop eax / ret
 *   start: ret
 *   palette: push eax / push ecx / push edx / push edi / movzx ecx,cx /
 *     mov eax,edx / mov dx,3C8h / out dx,al / inc edx / jecxz done /
 *     next: mov al,[es:edi+2] / out dx,al / mov al,[es:edi+1] / out dx,al /
 *     mov al,[es:edi] / out dx,al / add edi,4 / loop next /
 *     done: pop edi / pop edx / pop ecx / pop eax / ret */
static const uint8_t vbe_pm_table[]={
    0x08,0x00,0x11,0x00,0x12,0x00,0x00,0x00,
    0x50,0x66,0xB8,0x05,0x4F,0xCD,0x10,0x58,0xC3,
    0xC3,
    0x50,0x51,0x52,0x57,0x0F,0xB7,0xC9,0x89,0xD0,0x66,0xBA,0xC8,0x03,0xEE,0x42,0xE3,0x13,
    0x26,0x8A,0x47,0x02,0xEE,0x26,0x8A,0x47,0x01,0xEE,0x26,0x8A,0x07,0xEE,0x83,0xC7,0x04,0xE2,0xED,
    0x5F,0x5A,0x59,0x58,0xC3
};
void dosvm_vbe_init(struct dosvm *v)
{
    /* F3000..F37ff holds the complete 8x8 font; the remaining half of
     * this private, guest-read-only ROM page holds VBE data and the
     * Function 0Ah table that callers copy or call in place. */
    uint8_t *rom=(uint8_t *)P2V(v->frames[0xF3])+0x800;
    v->vbe_bytes=DOS_VBE_LEGACY_BYTES;
    memset(v->vbe_modes,0,sizeof(v->vbe_modes));
    unsigned count=0;
    for (unsigned number=0x100;number<0x200;number++) {
        const struct dos_video_mode *m=dos_video_mode(number);
        if (!m || (number>=DOS_VBE_DETECTED_FIRST && dos_video_hardware_available && !dos_video_hardware_available(number))) continue;
        bool duplicate=false;
        for (unsigned old=0x100;old<number;old++) {
            if (!(v->vbe_modes[(old-0x100)/32]&(1u<<(old%32)))) continue;
            const struct dos_video_mode *before=dos_video_mode(old);
            if (before && before->width==m->width && before->height==m->height &&
                before->pitch==m->pitch && before->bpp==m->bpp) { duplicate=true;break; }
        }
        if (duplicate) continue;
        v->vbe_modes[(number-0x100)/32]|=1u<<(number%32);
        vm_w16(rom+0x100+2*count++,number);
        unsigned bytes=((uint32_t)m->pitch*m->height+65535u)&~65535u;
        if (bytes>v->vbe_bytes) v->vbe_bytes=bytes;
    }
    const uint16_t vga[]={0,1,2,3,0x0D,0x0E,0x10,0x11,0x12,0x13,0xFFFF};
    for (unsigned i=0;i<ARRAY_SIZE(vga);i++) vm_w16(rom+0x100+2*count++,vga[i]);
    memcpy(rom+0x10,"CiukiOS",8);
    memcpy(rom+0x20,"CiukiOS VBE",12);
    memcpy(rom+0x40,"F3-37",6);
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
int dosvm_vbe_bios(struct dosvm *v,struct v86_frame *f)
{
    unsigned ax=(uint16_t)f->tf.eax,bx=(uint16_t)f->tf.ebx;
    unsigned bl=bx&255;
    unsigned cx=(uint16_t)f->tf.ecx,dx=(uint16_t)f->tf.edx;
    bool ok=false;
    uint8_t info[512]={0};
    if (ax==0x4F00 && vbe_available(v,0x101)) {
        /* VBE 1.x callers supply 256 bytes; only VBE2 requests permit 512. */
        if (!vm_buffer(v,f->es,f->tf.edi,4,false) ||
            dosvm_read(v,vm_ptr(f->es,f->tf.edi),info,4)) return -EFAULT;
        unsigned bytes=!memcmp(info,"VBE2",4) ? 512 : 256;
        memset(info,0,sizeof(info)); memcpy(info,"VESA",4); vm_w16(info+4,0x0200);
        vm_w32(info+6,0xF0003810);vm_w32(info+14,0xF0003900);
        vm_w16(info+18,v->vbe_bytes/65536);vm_w16(info+20,1);
        vm_w32(info+22,0xF0003810);vm_w32(info+26,0xF0003820);vm_w32(info+30,0xF0003840);
        int e=vbe_output(v,f,info,bytes); if (e) return e; ok=true;
    } else if (ax==0x4F01 && !(cx&~0x41FFu) &&
               vbe_vga_mode(cx&0x1FF) && vbe_available(v,0x101)) {
        vbe_vga_info(info,vbe_vga_mode(cx&0x1FF));
        int e=vbe_output(v,f,info,256); if (e) return e; ok=true;
    } else if (ax==0x4F01 && !(cx&~0x41FFu) && vbe_available(v,cx&0x1FF)) {
        const struct dos_video_mode *m=dos_video_mode(cx&0x1FF);
        /* Supported, colour, graphics, VGA-compatible window (D6 clear) and
         * linear buffer (D7); 16-bpp is non-VGA-compatible (D5). Window A:
         * relocatable, readable, writable, 64 KiB at A000h in 64 KiB steps,
         * WinFuncPtr F000:0104; one bank, no extra image pages. */
        vm_w16(info,0x009B|(m->bpp!=8 ? 0x20 : 0));
        info[2]=7; vm_w16(info+4,64); vm_w16(info+6,64); vm_w16(info+8,0xA000);
        vm_w32(info+12,0xF0000000u|DOSVM_VBE_WINDOW_FUNCTION);
        vm_w16(info+16,m->pitch); vm_w16(info+18,m->width); vm_w16(info+20,m->height);
        info[22]=8; info[23]=16; info[24]=1; info[25]=m->bpp; info[26]=1;
        info[27]=m->bpp==8 ? 4 : 6; info[30]=1;
        if (m->bpp==15 || m->bpp==16) {
            info[31]=5;info[32]=m->bpp==15 ? 10 : 11;
            info[33]=m->bpp==15 ? 5 : 6;info[34]=5;info[35]=5;
            if (m->bpp==15) { info[37]=1;info[38]=15; }
        } else if (m->bpp==24 || m->bpp==32) {
            info[31]=info[33]=info[35]=8;info[32]=16;info[34]=8;
            if (m->bpp==32) { info[37]=8;info[38]=24; }
        }
        vm_w32(info+40,DOS_VBE_PHYS);
        int e=vbe_output(v,f,info,256); if (e) return e; ok=true;
    } else if (ax==0x4F02 && !(bx&~0x81FFu) &&
               vbe_vga_mode(bx&0x1FF) && vbe_available(v,0x101)) {
        /* Reuse the VGA BIOS transaction, including ordered native return,
         * BDA updates, font/palette setup and presenter invalidation. */
        struct v86_frame mode=*f;
        vm_low(&mode.tf.eax,(bx&0x1FF)|((bx&0x8000)>>8));
        int e=dosvm_vga_bios(v,&mode); if (e) return e; ok=true;
    } else if (ax==0x4F02 && !(bx&~0xC1FFu) && vbe_available(v,bx&0x1FF)) {
        /* D14 selects the linear model, else the windowed (banked) one. */
        if (dosvm_vbe_backing(v)) {
            uint8_t ctl;
            if (dosvm_read(v,0x487,&ctl,1)) return -EFAULT;
            ctl=(ctl&0x7F)|((bx&0x8000)>>8);
            if (dosvm_write(v,0x487,&ctl,1)) return -EFAULT;
            dosvm_vga_sync(v,true);
            /* Capture the old VGA transport before changing its model. */
            if (v->fullscreen && !v->vbe_mode) { v->fullscreen_transfer_ax=(uint16_t)ax; dosvm_fullscreen_model_begin(v); }
            /* Save the old frame before a clear or new geometry can replace it. */
            if (v->fullscreen) dosvm_fullscreen_mode_changed(v);
            if (!(bx&0x8000)) dosvm_pool_zero(v,v->vbe_buffer.base,v->vbe_buffer.pages);
            v->vbe_mode=bx&0x1FF; v->video_presented=false;
            v->vbe_linear=(bx&0x4000)!=0; v->vbe_bank=0;
            v->video_blank=0;v->video_vblank_us=0;
            v->vga.display_changes++; dosvm_fullscreen_mode_changed(v);
            dosvm_vga_direct(v); /* windowed model: open window A at bank 0 */
            dosvm_launch_video(v); ok=true;
        }
    } else if (ax==0x4F03 && vbe_available(v,0x101)) {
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
    } else if (ax==0x4F06 && bl==1 && v->vbe_mode) {
        const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
        vm_low(&f->tf.ebx,m->pitch); vm_low(&f->tf.ecx,m->width); vm_low(&f->tf.edx,m->height); ok=true;
    } else if (ax==0x4F07 && v->vbe_mode && (bx==1 || (bx==0 && !cx && !dx))) {
        vm_low(&f->tf.ecx,0); vm_low(&f->tf.edx,0); ok=true;
    } else if (ax==0x4F08 && vbe_available(v,0x101) && (bl==1 || (bl==0 && (bx>>8)==6))) {
        vm_low(&f->tf.ebx,0x0600); ok=true; /* only standard six-bit guest DAC */
    } else if (ax==0x4F09 && v->vbe_mode && (bl==0 || bl==1) && dx<=256 && cx<=256-dx) {
        bool read=bl==1; unsigned bytes=cx*4;
        if (!vm_buffer(v,f->es,f->tf.edi,bytes,read)) return -EFAULT;
        /* Validate the whole transfer before changing any DAC entry. */
        for (unsigned i=0;i<cx;i++) {
            uint8_t entry[4]={0}; unsigned at=vm_ptr(f->es,f->tf.edi)+4*i;
            if (read) {
                for (unsigned k=0;k<3;k++) entry[k]=v->vga.dac[dx+i][2-k];
                if (dosvm_write(v,at,entry,4)) return -EFAULT;
            } else {
                if (dosvm_read(v,at,entry,4)) return -EFAULT;
                for (unsigned k=0;k<3;k++) v->vga.dac[dx+i][2-k]=entry[k]&63;
            }
        }
        if (!read) v->vga.display_changes++; /* sampled once at the next frame */
        ok=true;
    }
    vm_low(&f->tf.eax,ok ? 0x004F : 0x014F);
    return 0;
}

int dosvm_vbe_map(struct dosvm *v,struct v86_frame *f,unsigned ax)
{
    if (!v->dpmi.clients) return 1;
    unsigned client=v->dpmi.clients-1;
    uint32_t address=((uint32_t)(uint16_t)f->tf.ebx<<16)|(uint16_t)f->tf.ecx;
    if (ax==0x0801) {
        if (!v->vbe_mapped[client] || address!=v->vbe_buffer.base) return 1;
        v->vbe_mapped[client]=false; return 0;
    }
    uint32_t bytes=((uint32_t)(uint16_t)f->tf.esi<<16)|(uint16_t)f->tf.edi;
    if (ax!=0x0800 || address!=DOS_VBE_PHYS || !bytes || bytes>v->vbe_bytes ||
        !vbe_available(v,0x101) || !dosvm_vbe_backing(v)) return 1;
    v->vbe_mapped[client]=true;
    vm_low(&f->tf.ebx,v->vbe_buffer.base>>16); vm_low(&f->tf.ecx,v->vbe_buffer.base);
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
    if (!m || !v->vbe_linear || v->video_direct || !v->fullscreen_hold || v->vbe_direct.pages ||
        !v->vbe_buffer.used || display_fullscreen_lfb(&lfb)) return false;
    unsigned pages=(m->pitch*m->height+PAGE_SIZE-1)/PAGE_SIZE;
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
        uint8_t *to=P2V(v->vbe_direct.saved[i]&~0xFFFu);
        volatile const uint8_t *from=v->vbe_direct.lfb.mapped+i*PAGE_SIZE;
        for (unsigned k=0;k<PAGE_SIZE;k++) to[k]=from[k];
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
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!m || !v->vbe_buffer.used) return -EIO;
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
static bool vbe_collect(struct dosvm *v, unsigned bytes, uint32_t pages[DOS_VBE_BYTES / PAGE_SIZE / 32])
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
        if (i < visible) { pages[i / 32] |= 1u << (i % 32); dirty = true; }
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
    const struct dos_video_mode *m=dos_video_mode(v->vbe_mode);
    if (!m || !v->vbe_buffer.used) return -EIO;
    uint64_t period=dos_video_frame_us(m);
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
    bool dirty=!capture && vbe_collect(v,m->pitch*m->height,pages);
    if (dirty) dosvm_launch_video(v);
    uint32_t display=v->vga.display_changes;
    bool full=!v->video_presented || v->video_display!=display;
    if (!full && !dirty) { v->perf.present_cycles+=dosvm_perf_task_clock()-begin; return 0; }
    uint16_t mode=v->vbe_mode;
    uint32_t base=v->vbe_buffer.base;
    v->video_present_rate=(unsigned)((1000000u+dos_video_frame_us(m)/2)/dos_video_frame_us(m));
    uint32_t palette_delta[8]={0};
    bool palette_changed=false;
    bool palette_only=v->video_presented && v->video_lut_valid &&
                      v->video_dac_mask==v->vga.dac_mask;
    if (m->bpp==8 && (!v->video_lut_valid || v->video_lut_display!=display)) {
        for (unsigned i=0;i<256;i++) {
            const uint8_t *p=v->vga.dac[i];
            uint32_t color=(((p[0]<<2)|(p[0]>>4))<<16)|(((p[1]<<2)|(p[1]>>4))<<8)|(p[2]<<2)|(p[2]>>4);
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
    for (unsigned y=0;y<DOSVM_VIDEO_HEIGHT;y++) {
        if (!(y&3)) kpreempt_point();
        /* A mode change may release/reallocate the linear buffer. Never
         * dereference its old extent after a cooperative point. */
        if (v->vbe_mode!=mode || !v->vbe_buffer.used || v->vbe_buffer.base!=base ||
            ((v->fullscreen || v->fullscreen_hold) && !capture) || v->vbe_direct.revoking || v->info.state>=DOSVM_STOPPING) {
            v->video_presented=false;v->perf.present_cycles+=dosvm_perf_task_clock()-begin;return 0;
        }
        unsigned sy=coverage ? y+(y>>2) : y*m->height/DOSVM_VIDEO_HEIGHT;
        bool row_dirty=vbe_span_dirty(pages,sy*m->pitch,row_bytes);
        if (coverage) row_dirty|=vbe_span_dirty(pages,(sy+1)*m->pitch,row_bytes);
        if (!row_dirty && ((!full) || (palette_only && !palette_changed))) continue;
        bool proven=false;
        if (coverage) {
            if (dosvm_read(v,base+sy*m->pitch,pixels,row_bytes) ||
                dosvm_read(v,base+(sy+1)*m->pitch,pixels+row_bytes,row_bytes)) {
                v->video_presented=false;v->perf.present_cycles+=dosvm_perf_task_clock()-begin;return -EFAULT;
            }
            vbe_coverage_row(v->video_pixels,pixels,pixels+row_bytes,bpp,mask,v->video_lut,4-(y&3));
            /* Every index in both source rows contributes. The 640-column
             * sampled-index cache cannot prove this row unchanged: let the
             * writer compare RGB, including after DAC-only changes. */
            v->perf.converted_bytes+=2*row_bytes;
        } else if (sy!=converted) {
            if (dosvm_read(v,base+sy*m->pitch,pixels,row_bytes)) {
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
    v->video_presented=v->vbe_mode==mode && v->vga.display_changes==display;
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
