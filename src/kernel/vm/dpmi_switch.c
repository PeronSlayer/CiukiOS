/* DPMI 0.9 mode transitions: suspended-context records, host stacks,
 * reflection to V86, host-issued DOS calls, translation services
 * 0300h-0306h, real-mode callbacks and raw switches (DPMI 0.9 sections 3
 * and 11). Every transition is a kernel record; nothing about the host is
 * kept in guest memory except the frames the specification defines.
 * Research and decisions: docs/design/f3-acceptance.md, f3-04.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/kernel.h>
#include "dosvm_internal.h"


/* Suspend the context in f. A protected-mode context already on the locked
 * stack keeps everything above its ESP: nested entries go below it. */
int dpmi_push_record(struct dosvm *v, const struct v86_frame *f, uint8_t kind, struct dpmi_record **out)
{
    struct dpmi *d = &v->dpmi;
    if (d->depth >= DPMI_DEPTH) return -ENOSPC;
    struct dpmi_record *r = &d->rec[d->depth++];
    memset(r, 0, sizeof(*r));
    r->kind = kind;
    r->client = (uint8_t)d->clients;
    dosvm_context_save(v, &r->saved, f);
    r->saved_pm = v->frame_pm;
    r->decode_valid = d->decode_valid;
    r->decode_cs = d->decode_cs;
    r->decode_eip = d->decode_eip;
    r->decode_stack_valid = d->decode_stack_valid;
    memcpy(r->decode_stack, d->decode_stack, sizeof(r->decode_stack));
    r->decode_ds_valid = d->decode_ds_valid;
    r->decode_stack_linear = d->decode_stack_linear;
    r->decode_ds_base = d->decode_ds_base;
    r->lock_top = d->lock_top;
    r->rstack_top = d->rstack_top;
    r->tlb_top = d->tlb_top;
    dpmi_lock_below(v, f);
    if (d->depth > d->stats.max_depth) d->stats.max_depth = d->depth;
    if (d->return_steps) { d->return_replan = true; dpmi_reload_debug(v); }
    *out = r;
    return 0;
}
void dpmi_lock_below(struct dosvm *v, const struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (!v->frame_pm || (uint16_t)f->tf.user_ss != DPMI_HOST_SS) return;
    uint32_t esp = d->bits32 ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
    if (esp < d->lock_top) d->lock_top = esp & ~3u;
}
static void pop_record(struct dosvm *v)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_record *r = &d->rec[d->depth - 1];
    d->lock_top = r->lock_top;
    d->rstack_top = r->rstack_top;
    d->tlb_top = r->tlb_top;
    if (r->kind == DPMI_REC_CALLBACK) dpmi_free_ldt(v, DPMI_IDX_TEMP + d->depth - 1);
    d->depth--;
    if (d->return_steps) dpmi_reload_debug(v);
}
/* Drop records above depth without guest help (termination, faults). */
void dpmi_unwind(struct dosvm *v, unsigned depth)
{
    while (v->dpmi.depth > depth) pop_record(v);
    if (v->mouse.active && v->mouse.callback_pm && v->mouse.callback_depth > v->dpmi.depth) {
        v->mouse.active = v->mouse.callback_pm = false;
    }
}

/* Switch the working frame's mode. The VM's V86 A20 state is preserved
 * across protected-mode execution, which always runs with A20 enabled
 * (dos-dpmi-contract.md, memory services). */
void dpmi_set_pm(struct dosvm *v, bool pm)
{
    struct dpmi *d = &v->dpmi;
    if (!pm && d->return_steps && d->depth == d->return_depth && d->clients == d->return_client)
        dpmi_return_cancel(v); /* raw mode transfer has no suspended parent record */
    if (pm != v->frame_pm) {
        if (pm) { d->rm_a20 = v->a20; if (!v->a20) dosvm_set_a20(v, true); }
        else if (v->a20 != d->rm_a20) dosvm_set_a20(v, d->rm_a20);
    }
    v->frame_pm = pm;
    v->monitor.shadow = false;
    d->shadow = false;
    if (d->return_steps) dpmi_reload_debug(v);
}

int dpmi_rm_stack(struct dosvm *v, uint16_t *ss, uint16_t *sp)
{
    struct dpmi *d = &v->dpmi;
    if (d->rstack_top < DPMI_RSTACK_LEVEL) return -ENOSPC;
    *ss = DPMI_RSTACK_SEG;
    *sp = d->rstack_top;
    d->rstack_top -= DPMI_RSTACK_LEVEL;
    return 0;
}

static bool rm_push(struct dosvm *v, struct v86_frame *f, uint16_t value)
{
    uint16_t sp = (uint16_t)(f->tf.user_esp - 2);
    if (f->tf.user_ss > 0xFFFF) return false;
    if (dosvm_write(v, ((f->tf.user_ss & 0xFFFFu) << 4) + sp, &value, 2)) return false;
    dpmi_low(&f->tf.user_esp, sp);
    return true;
}
bool dpmi_rm_pop(struct dosvm *v, struct v86_frame *f, uint16_t *value)
{
    uint16_t sp = (uint16_t)f->tf.user_esp;
    if (f->tf.user_ss > 0xFFFF || sp > 0xFFFE) return false;
    if (dosvm_read(v, ((f->tf.user_ss & 0xFFFFu) << 4) + sp, value, 2)) return false;
    dpmi_low(&f->tf.user_esp, sp + 2);
    return true;
}
static bool rm_code(struct dosvm *v, uint32_t cs, uint32_t ip)
{ return cs <= 0xFFFF && ip <= 0xFFFF && dosvm_range(v, (cs << 4) + ip, 1, false); }
/* Known host callbacks, including Apogee's CALL FAR/IRET trampoline, must
 * be live before an IRQ is acknowledged. Arbitrary guest instructions are
 * still checked by the normal execution/fault paths. */
bool dpmi_rm_target_live(struct dosvm *v, uint16_t cs, uint16_t ip)
{
    if (!rm_code(v, cs, ip)) return false;
    if (cs != 0xF000 || ip < DPMI_RM_CALLBACK || ip >= DPMI_RM_END) {
        uint8_t stub[6];
        if (ip > 0xFFFA || dosvm_read(v, ((uint32_t)cs << 4) + ip, stub, sizeof(stub)) ||
            stub[0] != 0x9A || stub[5] != 0xCF) return true;
        ip = (uint16_t)(stub[1] | ((uint16_t)stub[2] << 8));
        cs = (uint16_t)(stub[3] | ((uint16_t)stub[4] << 8));
        if (cs != 0xF000 || ip < DPMI_RM_CALLBACK || ip >= DPMI_RM_END) return true;
    }
    if ((ip - DPMI_RM_CALLBACK) % 4) return false;
    unsigned index = (ip - DPMI_RM_CALLBACK) / 4;
    struct dpmi_client *client = &v->dpmi.client[index / DPMI_CALLBACKS];
    struct dpmi_callback *cb = &client->cb[index % DPMI_CALLBACKS];
    uint32_t lin;
    return client->used && cb->used && dpmi_handler_live(v, (struct dpmi_vec){cb->off, cb->sel}) &&
           dpmi_ptr(v, cb->struct_sel, cb->struct_off, 0x32, true, &lin);
}
static uint16_t flags_image(const struct dosvm *v, uint32_t eflags)
{ return (uint16_t)((eflags & 0x0CD5u) | (v86_vif(&v->monitor) ? V86_IF : 0) | 2u); }

/* Enter the real-mode handler of vector through the IVT with an IRET frame
 * returning to the host stub; INT semantics clear virtual IF and TF. */
int dpmi_real_int(struct dosvm *v, struct v86_frame *n, uint8_t vector, uint16_t image)
{
    uint16_t ivt[2];
    if (dosvm_read(v, (uint32_t)vector * 4, ivt, 4) || !dpmi_rm_target_live(v, ivt[1], ivt[0])) return -EFAULT;
    if (!rm_push(v, n, image) || !rm_push(v, n, 0xF000) || !rm_push(v, n, DPMI_RM_RETURN)) return -EFAULT;
    n->tf.cs = ivt[1];
    n->tf.eip = ivt[0];
    n->tf.eflags = (image & 0x0CD5u & ~V86_TF) | V86_VM | V86_IF | 2u;
    v86_set_vif(&v->monitor, false);
    if (vector==0x2f) {
        int windows=dosvm_windows_reflect(v,n,image);
        if (windows!=-ENOSYS) return windows;
        int clip=dosvm_clipboard_reflect(v,n,image);
        if (clip!=-ENOSYS) return clip;
    }
    if (dosvm_file_reflect && (vector==0x21 || vector==0x2f)) {
        unsigned origin=v->dpmi.depth && v->dpmi.rec[v->dpmi.depth-1].kind==DPMI_REC_HOSTCALL ? 3 : 2;
        int file=dosvm_file_reflect(v,n,vector,origin,image);
        if (file!=-ENOSYS) return file;
    }
    v86_set_vif(&v->monitor, false);
    return 0;
}

/* Default reflection of a PM interrupt (0.9 section 3.2): EAX-EBP and flags
 * cross unchanged, segment registers are undefined (zero), the host real
 * mode stack carries the IRET frame. kind is REFLECT; flags may request a
 * complete restore of the interrupted PM frame (hardware interrupts). */
int dpmi_to_real_int(struct dosvm *v, struct v86_frame *f, uint8_t kind, uint8_t vector, uint8_t flags)
{
    struct dpmi_record *r;
    int e = dpmi_push_record(v, f, kind, &r);
    if (e) return e;
    r->vector = vector;
    r->flags = flags;
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    dpmi_gprs(&n, f);
    uint16_t ss, sp;
    if ((e = dpmi_rm_stack(v, &ss, &sp))) { pop_record(v); return e; }
    n.tf.user_ss = ss;
    n.tf.user_esp = sp;
    uint16_t image = flags_image(v, f->tf.eflags);
    bool vif = v86_vif(&v->monitor);
    if ((e = dpmi_real_int(v, &n, vector, image))) { v86_set_vif(&v->monitor, vif); pop_record(v); return e; }
    dpmi_set_pm(v, false);
    *f = n;
    if (flags & DPMI_RF_HWINT) v->dpmi.stats.irqs_reflected++;
    else v->dpmi.stats.soft_reflected++;
    return 0;
}

int dpmi_hostcall(struct dosvm *v, struct v86_frame *f, uint8_t op, const struct v86_frame *regs)
{
    struct dpmi_record *r;
    int e = dpmi_push_record(v, f, DPMI_REC_HOSTCALL, &r);
    if (e) return e;
    r->op = op;
    struct v86_frame n = *regs;
    uint16_t ss, sp;
    if ((e = dpmi_rm_stack(v, &ss, &sp))) { pop_record(v); return e; }
    n.tf.user_ss = ss;
    n.tf.user_esp = sp;
    bool vif = v86_vif(&v->monitor);
    if ((e = dpmi_real_int(v, &n, 0x21, flags_image(v, 0)))) { v86_set_vif(&v->monitor, vif); pop_record(v); return e; }
    dpmi_set_pm(v, false);
    *f = n;
    v->dpmi.stats.hostcalls++;
    return 0;
}

/* 50-byte real-mode call structure, 0.9 section 11. */
static void struct_read(const uint8_t *s, struct v86_frame *n)
{
    n->tf.edi = vm_u32(s); n->tf.esi = vm_u32(s + 4); n->tf.ebp = vm_u32(s + 8);
    n->tf.ebx = vm_u32(s + 0x10); n->tf.edx = vm_u32(s + 0x14);
    n->tf.ecx = vm_u32(s + 0x18); n->tf.eax = vm_u32(s + 0x1C);
    n->es = vm_u16(s + 0x22); n->ds = vm_u16(s + 0x24); n->fs = vm_u16(s + 0x26); n->gs = vm_u16(s + 0x28);
    n->tf.eip = vm_u16(s + 0x2A); n->tf.cs = vm_u16(s + 0x2C);
    n->tf.user_esp = vm_u16(s + 0x2E); n->tf.user_ss = vm_u16(s + 0x30);
}
static void struct_write(struct dosvm *v, uint8_t *s, const struct v86_frame *f, bool all)
{
    vm_w32(s, f->tf.edi); vm_w32(s + 4, f->tf.esi); vm_w32(s + 8, f->tf.ebp);
    vm_w32(s + 0x10, f->tf.ebx); vm_w32(s + 0x14, f->tf.edx);
    vm_w32(s + 0x18, f->tf.ecx); vm_w32(s + 0x1C, f->tf.eax);
    vm_w16(s + 0x20, flags_image(v, f->tf.eflags));
    vm_w16(s + 0x22, (uint16_t)f->es); vm_w16(s + 0x24, (uint16_t)f->ds);
    vm_w16(s + 0x26, (uint16_t)f->fs); vm_w16(s + 0x28, (uint16_t)f->gs);
    if (all) {
        vm_w16(s + 0x2A, (uint16_t)f->tf.eip); vm_w16(s + 0x2C, (uint16_t)f->tf.cs);
        vm_w16(s + 0x2E, (uint16_t)f->tf.user_esp); vm_w16(s + 0x30, (uint16_t)f->tf.user_ss);
    }
}

/* Guest callbacks may edit/free/reallocate their descriptors and mappings.
 * Cache only a successful segment translation, with no borrowed RAM address. */
static bool real_ptr_checked(struct dosvm *v, uint16_t sel, uint32_t off, uint32_t *linear);
/* fx-kfix-r7 (review P2-3): the 0300h-0302h register structure is the
 * client's: the host writes the results there, never into the DOS system
 * area under Protected (dosvm_client_buffer). */
static bool real_ptr(struct dosvm *v, uint16_t sel, uint32_t off, uint32_t *linear)
{ return real_ptr_checked(v, sel, off, linear) && dosvm_client_buffer(v, *linear, 0x32); }
static bool real_ptr_checked(struct dosvm *v, uint16_t sel, uint32_t off, uint32_t *linear)
{
    struct dpmi *d = &v->dpmi;
    unsigned i = sel >> 3;
    bool ldt = (sel & 4) && d->active && i < DPMI_LDT_ENTRIES && d->kind[i] != DPMI_FREE;
    if (ldt && d->real_cache.valid && d->real_cache.sel == sel && d->real_cache.off == off &&
        !memcmp(d->real_cache.desc, d->ldt[i], sizeof(d->real_cache.desc))) {
        if (!dosvm_range(v, d->real_cache.linear, 0x32, true)) return false;
        *linear = d->real_cache.linear;
        d->chain.cache_hits++;
        return true;
    }
    d->chain.cache_misses++;
    if (!dpmi_ptr(v, sel, off, 0x32, true, linear)) return false;
    if (ldt) {
        d->real_cache.valid = true;
        d->real_cache.sel = sel; d->real_cache.off = off; d->real_cache.linear = *linear;
        memcpy(d->real_cache.desc, d->ldt[i], sizeof(d->real_cache.desc));
    }
    return true;
}

static bool chain_rom(struct dosvm *v, uint32_t offset, const uint8_t *bytes, unsigned size)
{
    uint32_t flags, linear = 0xf0000u + offset;
    uint32_t phys = as_lookup(&v->as, linear, &flags);
    /* The optimization is for our immutable ROM, never a guest mapping
     * that happens to have the same segment and offset. */
    if (!phys || (flags & (PTE_U | PTE_W)) != PTE_U ||
        phys != v->frames[linear >> 12] + (linear & 4095u)) return false;
    return !memcmp(P2V(phys), bytes, size);
}
static bool chain_debug(const struct dosvm *v)
{
    const struct dpmi *d = &v->dpmi;
    return d->client_tf || d->dr7 || d->return_steps || d->return_step ||
           d->if_step || d->if_restore_step || v->irq.rm_active || v->network_attached;
}

/* A trapped IRET already reached the host's private return stub. Execute
 * that stub in this exit, after observers of the real IRET have run. A
 * pending enabled IRQ still gets its original boundary before the stub. */
int dpmi_chain_return(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    static const uint8_t stub[] = {0xcd, 0xfe};
    if (v->frame_pm || !d->active || !d->depth || d->rec[d->depth - 1].kind != DPMI_REC_REALCALL ||
        d->rec[d->depth - 1].arg[0] != 0x0302 ||
        f->tf.cs != 0xf000 || f->tf.eip != DPMI_RM_RETURN ||
        (f->tf.eflags & V86_TF) || chain_debug(v) || v->monitor.shadow ||
        (v86_vif(&v->monitor) && (v86_irq_pending(&v->monitor) >= 0 ||
            (!v->mouse.active && v->mouse.mask && v->mouse.pending_mask))) ||
        !chain_rom(v, DPMI_RM_RETURN, stub, sizeof(stub))) return 0;
    /* The ordinary tail also settles the 8042 and releases owed PIC/PIT
     * requests. Honor that logical IRET boundary before the stub restores
     * the PM caller's (possibly clear) IF; a raw IRR test alone misses it. */
    unsigned depth = d->depth;
    uint32_t ss = f->tf.user_ss, sp = f->tf.user_esp;
    int e = dosvm_deliver_irq(v, f);
    if (e || v->frame_pm || d->depth != depth || f->tf.user_ss != ss || f->tf.user_esp != sp ||
        f->tf.cs != 0xf000 || f->tf.eip != DPMI_RM_RETURN ||
        (f->tf.eflags & V86_TF) || chain_debug(v) || v->monitor.shadow) return e;
    e = v86_emulate(&v->monitor, f);
    if (!e) d->chain.iret++;
    return e;
}

/* Retire only the fixed BIOS IRQ 0 body, with an unhooked INT 1Ch.
 * Preserve its stack writes and use the ordinary instruction/services for
 * EOI, INT 1Ch, both IRETs and the DPMI return. There is no guest-code loop:
 * at most five emulated instructions plus the return stub. */
static int real_timer_chain(struct dosvm *v, struct v86_frame *f, uint16_t image)
{
    struct dpmi *d = &v->dpmi;
    static const uint8_t timer[] = {0xcd,0xfe,0x50,0xb0,0x20,0xe6,0x20,0x58,0xcd,0x1c,0xcf};
    static const uint8_t tick[] = {0xcd,0xfe,0xcf}, stub[] = {0xcd,0xfe};
    uint16_t ivt[2], sp = (uint16_t)f->tf.user_esp;
    uint32_t stack = (f->tf.user_ss << 4) + sp;
    if (f->tf.cs != 0xf000 || f->tf.eip != 0x80 || (image & V86_TF) || chain_debug(v) ||
        d->vec[0x1c].sel != DPMI_HOST_CS || d->vec[0x1c].off != DPMI_PM_INT + 0x1c ||
        dosvm_read(v, 0x1c * 4, ivt, sizeof(ivt)) || ivt[0] != 0x1c0 || ivt[1] != 0xf000 ||
        sp < 6 || (stack - 6 < 0xc0000 && stack + 6 > 0xa0000) ||
        !dosvm_range(v, stack - 6, 12, true) ||
        !chain_rom(v, 0x80, timer, sizeof(timer)) || !chain_rom(v, 0x1c0, tick, sizeof(tick)) ||
        !chain_rom(v, DPMI_RM_RETURN, stub, sizeof(stub))) return 0;
    /* INT FEh at 0080h runs only the host clock service. IF is clear
     * throughout the body until the final IRET loads the caller's image. */
    f->tf.eip = 0x82;
    int e = dosvm_bios(v, f, 8);
    if (e) return e;
    if (!rm_push(v, f, (uint16_t)f->tf.eax)) return -EFAULT;
    f->tf.eax = (f->tf.eax & ~255u) | 0x20;
    f->tf.eip = 0x85;
    if ((e = v86_emulate(&v->monitor, f))) return e; /* OUT 20h,AL */
    uint16_t ax;
    if (!dpmi_rm_pop(v, f, &ax)) return -EFAULT;
    dpmi_low(&f->tf.eax, ax); f->tf.eip = 0x88;
    static const uint16_t ip[] = {0x88, 0x1c0, 0x1c2, 0x8a};
    for (unsigned i = 0; i < 4; i++) {
        /* Stack writes can alias the IVT checked above. Leave any changed
         * target to ordinary execution, keeping the suspended REALCALL. */
        if (v->frame_pm || f->tf.cs != 0xf000 || f->tf.eip != ip[i]) return 1;
        if ((e = v86_emulate(&v->monitor, f))) return e; /* INT 1Ch, FEh, IRET, IRET */
    }
    d->chain.bios++;
    e = dpmi_chain_return(v, f);
    return e ? e : 1;
}

/* 0300h/0301h/0302h. Returns 0 switched, 1 failure (CF), 3 completed in
 * protected mode (fx-t34-dos, CF clear), <0 fault. */
int dpmi_translation(struct dosvm *v, struct v86_frame *f, unsigned ax)
{
    struct dpmi *d = &v->dpmi;
    uint16_t sel = (uint16_t)f->tf.es;
    uint32_t off = dpmi_off(v, f->tf.edi), lin, src = 0;
    uint8_t s[0x32];
    if (!real_ptr(v, sel, off, &lin) || dosvm_read(v, lin, s, sizeof(s))) return 1;
    unsigned words = (uint16_t)f->tf.ecx;
    struct dpmi_seg ss;
    if (!dpmi_seg(v, (uint16_t)f->tf.user_ss, &ss)) return 1;
    uint32_t esp = ss.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp;
    if (words && !dpmi_ptr(v, (uint16_t)f->tf.user_ss, esp, words * 2, false, &src)) return 1;
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    struct_read(s, &n);
    uint8_t vector = (uint8_t)f->tf.ebx;
    if (ax == 0x0300) {
        uint16_t ivt[2];
        if (dosvm_read(v, (uint32_t)vector * 4, ivt, 4)) return 1;
        n.tf.eip = ivt[0]; n.tf.cs = ivt[1];
    }
    if (!rm_code(v, n.tf.cs, n.tf.eip)) return 1;
    bool host = !n.tf.user_ss && !n.tf.user_esp;
    unsigned need = words * 2 + (ax == 0x0301 ? 4 : 6);
    if (!host && ((uint16_t)n.tf.user_esp < need ||
                  !dosvm_range(v, (n.tf.user_ss << 4) + (uint16_t)n.tf.user_esp - need, need, true)))
        return 1;
    /* A protected-mode program terminating through the translation service
     * (0.9 section 6: INT 21h/4Ch in protected mode) is cleaned up first. */
    uint8_t ah = (uint8_t)(n.tf.eax >> 8);
    if (ax == 0x0300 && d->clients &&
        ((vector == 0x21 && (ah == 0x4C || ah == 0x00 || ah == 0x31)) || vector == 0x20 || vector == 0x27)) {
        return dpmi_terminate_int(v, f, vector, &n);
    }
    /* fx-t34-dos: a handle read/seek the extender passes to DOS (0300h
     * INT 21h; DOS/4GW calls the IVT 21h entry with an IRET frame, 0302h)
     * is answered here when the monitor answers it for the kernel: no V86
     * entry, no return stub, the call structure as DOS's IRET leaves it. */
    if (dosvm_file_fast21 && !words && (ah == 0x3F || ah == 0x42) && (ax == 0x0300 ? vector == 0x21 : ax == 0x0302)) {
        uint16_t ivt[2];
        if (ax == 0x0300 || (!dosvm_read(v, 0x21 * 4, ivt, sizeof(ivt)) && n.tf.cs == ivt[1] && n.tf.eip == ivt[0])) {
            struct dosvm_fast21 q = {ah, (uint8_t)n.tf.eax, (uint16_t)n.tf.ebx,
                ((uint32_t)(uint16_t)n.ds << 4) + (uint16_t)n.tf.edx, (uint16_t)n.tf.ecx,
                ((uint32_t)(uint16_t)n.tf.ecx << 16) | (uint16_t)n.tf.edx, 0};
            if (dosvm_file_fast21(v, &q)) {
                uint16_t image = vm_u16(s + 0x20);
                dpmi_low(&n.tf.eax, (uint16_t)q.result);
                if (ah == 0x42) dpmi_low(&n.tf.edx, (uint16_t)(q.result >> 16));
                struct_write(v, s, &n, false);
                vm_w16(s + 0x20, (uint16_t)(((image & 0x0cd5u) & ~V86_CF) | 2u | (image & V86_IF)));
                if (dosvm_read(v, lin + 0x0c, s + 0x0c, 4) || dosvm_write(v, lin, s, 0x2a)) return -EFAULT;
                d->stats.realcalls++;
                return 3;
            }
        }
    }
    /* fx-wc2-ems: LIM EMS through 0300h INT 67h, or 0302h to the vector's
     * own entry, answered like the V86 INT 67h trap (dosvm_ems_direct): the
     * structure's real-mode DS/ES name the buffers, no V86 entry, no stub
     * exit, no return stub; the flags come back as the stub's IRET leaves
     * them (EMS reports in AH only). */
    if (!words && (ax == 0x0300 ? vector == 0x67 : ax == 0x0302 && n.tf.cs == 0xF100 && !n.tf.eip)) {
        uint16_t image = vm_u16(s + 0x20);
        int ems = dosvm_ems_direct(v, &n, DOSVM_EMS_CALL);
        if (ems < 0 && ems != -ENOSYS) return ems;
        if (!ems) {
            struct_write(v, s, &n, false);
            vm_w16(s + 0x20, (uint16_t)((image & 0x0cd5u) | 2u | (image & V86_IF)));
            if (dosvm_read(v, lin + 0x0c, s + 0x0c, 4) || dosvm_write(v, lin, s, 0x2a)) return -EFAULT;
            d->stats.realcalls++;
            return 3;
        }
    }
    struct dpmi_record *r;
    if (dpmi_push_record(v, f, DPMI_REC_REALCALL, &r)) return 1;
    r->sel = sel; r->off = off; r->vector = vector;
    r->arg[0] = ax;
    if (host) {
        uint16_t hss, hsp;
        if (dpmi_rm_stack(v, &hss, &hsp)) { pop_record(v); return 1; }
        n.tf.user_ss = hss; n.tf.user_esp = hsp;
    }
    uint16_t sp = (uint16_t)n.tf.user_esp - (uint16_t)(words * 2);
    if (words) {
        uint8_t buf[256];
        for (unsigned done = 0; done < words * 2; ) {
            unsigned k = words * 2 - done > sizeof(buf) ? sizeof(buf) : words * 2 - done;
            if (dosvm_read(v, src + done, buf, k) || dosvm_write(v, (n.tf.user_ss << 4) + sp + done, buf, k)) {
                pop_record(v); return 1;
            }
            done += k;
        }
    }
    dpmi_low(&n.tf.user_esp, sp);
    uint16_t image = (uint16_t)((vm_u16(s + 0x20) & 0x0FD5u) | 2u);
    if ((ax != 0x0301 && !rm_push(v, &n, image)) || !rm_push(v, &n, 0xF000) || !rm_push(v, &n, DPMI_RM_RETURN)) {
        pop_record(v); return 1;
    }
    /* 0300h/0302h: entered with IF and TF clear (0.9 section 11.1/11.3);
     * 0301h: the structure's flags. */
    v86_set_vif(&v->monitor, ax == 0x0301 ? (image & V86_IF) != 0 : false);
    n.tf.eflags = (image & 0x0CD5u & ~V86_TF) | V86_VM | V86_IF | 2u;
    /* fx-10: MSCDEX answers INT 2Fh AH=15h on the translated frame. */
    int cd=-ENOSYS;
    if (ax==0x0300 && vector==0x2f) {
        cd=dosvm_windows_reflect(v,&n,image);
        if (cd==-ENOSYS) cd=dosvm_clipboard_reflect(v,&n,image);
        if (cd!=-ENOSYS && cd) { pop_record(v); return cd; }
    }
    if (cd==-ENOSYS && ax==0x0300 && vector==0x2f && dosvm_cdaudio_reflect) {
        cd=dosvm_cdaudio_reflect(v,&n,image);
        if (cd!=-ENOSYS && cd) { pop_record(v); return cd; }
    }
    if (cd==-ENOSYS && ax==0x0300 && dosvm_file_reflect && (vector==0x21 || vector==0x2f)) {
        int file=dosvm_file_reflect(v,&n,vector,1,image); /* DOS_FILE_DPMI_0300 */
        if (file!=-ENOSYS && file) { pop_record(v); return file; }
    }
    /* Extenders may call the DOS vector directly with an IRET frame
     * (0302h). Observe the same continuation as 0300h; this remains a
     * guest-kernel call, and does not enter the retired v1 bridge. */
    if (ax==0x0302 && v->unified && dosvm_file_reflect) {
        uint16_t ivt[2];
        if (!dosvm_read(v,0x21*4,ivt,sizeof(ivt)) && n.tf.cs==ivt[1] && n.tf.eip==ivt[0])
            (void)dosvm_file_reflect(v,&n,0x21,2,image); /* DOS_FILE_EXTENDER */
    }
    dpmi_set_pm(v, false);
    *f = n;
    d->stats.realcalls++;
    if (ax == 0x0302 && !words) {
        int e = real_timer_chain(v, f, image);
        if (e < 0) return e;
    }
    return 0;
}

/* Callback (0303h) invoked from real mode at F000:DPMI_RM_CALLBACK+4*index. */
int dpmi_callback_enter(struct dosvm *v, struct v86_frame *f, unsigned index)
{
    struct dpmi *d = &v->dpmi;
    unsigned c = index / DPMI_CALLBACKS, k = index % DPMI_CALLBACKS;
    if (c >= DPMI_CLIENTS || !d->client[c].used || !d->client[c].cb[k].used) {
        d->stats.stale++;
        return -EFAULT;                 /* stale real-mode pointer into a freed callback */
    }
    struct dpmi_callback *cb = &d->client[c].cb[k];
    uint32_t lin;
    uint8_t s[0x32];
    if (!dpmi_ptr(v, cb->struct_sel, cb->struct_off, sizeof(s), true, &lin)) { d->stats.stale++; return -EFAULT; }
    if (!dosvm_client_buffer(v, lin, sizeof(s))) return -EFAULT;   /* fx-kfix-r7: the client's structure */
    struct v86_frame rm = *f;
    rm.tf.eip = (uint16_t)(f->tf.eip - 2);   /* CS:IP = the callback address itself */
    struct_write(v, s, &rm, true);
    if (dosvm_write(v, lin, s, sizeof(s))) return -EFAULT;
    if (!dpmi_handler_live(v, (struct dpmi_vec){cb->off, cb->sel})) { d->stats.stale++; return -EFAULT; }
    struct dpmi_record *r;
    if (dpmi_push_record(v, f, DPMI_REC_CALLBACK, &r)) return -ENOSPC;
    r->arg[1] = index;
    unsigned temp = DPMI_IDX_TEMP + d->depth - 1;
    d->kind[temp] = DPMI_HOST; d->owner[temp] = 0;
    dpmi_desc_set(d->ldt[temp], (f->tf.user_ss & 0xFFFFu) << 4, 0xFFFF, 0xF2, 0);
    unsigned w = dpmi_width(v);
    if (d->lock_top < 3 * w + DPMI_HSTACK_RESERVE) { pop_record(v); return -ENOSPC; }
    uint32_t esp = d->lock_top - 3 * w;
    uint32_t frame[3] = {DPMI_PM_CBRET, DPMI_HOST_CS, flags_image(v, f->tf.eflags)};
    for (unsigned i = 0; i < 3; i++)
        if (dosvm_write(v, d->hstack.base + esp + i * w, &frame[i], w)) { pop_record(v); return -EFAULT; }
    r->arg[0] = esp + 3 * w;
    d->lock_top = esp;
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    dpmi_gprs(&n, f);
    n.tf.ds = DPMI_SEL(temp);
    n.tf.esi = (uint16_t)f->tf.user_esp;
    n.tf.es = cb->struct_sel;
    n.tf.edi = cb->struct_off;
    n.tf.cs = cb->sel;
    n.tf.eip = cb->off;
    n.tf.user_ss = DPMI_HOST_SS;
    n.tf.user_esp = esp;
    n.tf.eflags = (f->tf.eflags & 0x0CD5u & ~V86_TF) | V86_IF | 2u;
    dpmi_set_pm(v, true);
    *f = n;
    v86_set_vif(&v->monitor, false);
    d->stats.callbacks++;
    return 0;
}
int dpmi_callback_return(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    struct dpmi_record *r = d->depth ? &d->rec[d->depth - 1] : 0;
    uint32_t lin;
    /* The procedure may IRET from any stack; ES:(E)DI names the structure. */
    if (!r || r->kind != DPMI_REC_CALLBACK) { d->stats.stale++; return -EFAULT; }
    uint8_t s[0x32];
    if (!dpmi_client_ptr(v, f, (uint16_t)f->tf.es, f->tf.edi, sizeof(s), false, &lin) || dosvm_read(v, lin, s, sizeof(s)))
        return -EFAULT;
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    struct_read(s, &n);
    if (!rm_code(v, n.tf.cs, n.tf.eip)) return -EFAULT;
    uint16_t image = vm_u16(s + 0x20);
    n.tf.eflags = (image & 0x0CD5u) | V86_VM | V86_IF | 2u;
    pop_record(v);
    dpmi_set_pm(v, false);
    *f = n;
    v86_set_vif(&v->monitor, (image & V86_IF) != 0);
    return 0;
}

/* Raw switches, 0.9 section 11.7: AX=DS CX=ES DX=SS (E)BX=(E)SP SI=CS
 * (E)DI=(E)IP; (E)BP preserved, FS=GS=0, other registers undefined. */
int dpmi_raw_to_real(struct dosvm *v, struct v86_frame *f)
{
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    dpmi_gprs(&n, f);
    n.ds = (uint16_t)f->tf.eax; n.es = (uint16_t)f->tf.ecx;
    n.tf.user_ss = (uint16_t)f->tf.edx; n.tf.user_esp = (uint16_t)f->tf.ebx;
    n.tf.cs = (uint16_t)f->tf.esi; n.tf.eip = (uint16_t)f->tf.edi;
    if (!rm_code(v, n.tf.cs, n.tf.eip)) return -EFAULT;
    n.tf.eflags = (f->tf.eflags & 0x0CD5u) | V86_VM | V86_IF | 2u;
    bool vif = v86_vif(&v->monitor);
    dpmi_lock_below(v, f);
    dpmi_set_pm(v, false);
    *f = n;
    v86_set_vif(&v->monitor, vif);
    v->dpmi.stats.raw_switches++;
    return 0;
}
int dpmi_raw_to_pm(struct dosvm *v, struct v86_frame *f)
{
    struct v86_frame n;
    memset(&n, 0, sizeof(n));
    dpmi_gprs(&n, f);
    n.tf.ds = (uint16_t)f->tf.eax; n.tf.es = (uint16_t)f->tf.ecx;
    n.tf.user_ss = (uint16_t)f->tf.edx;
    n.tf.user_esp = dpmi_off(v, f->tf.ebx);
    n.tf.cs = (uint16_t)f->tf.esi;
    n.tf.eip = dpmi_off(v, f->tf.edi);
    n.tf.eflags = (f->tf.eflags & 0x0CD5u & ~V86_TF) | V86_IF | 2u;
    bool vif = v86_vif(&v->monitor);
    dpmi_set_pm(v, true);
    if (!dpmi_frame_check(v, &n)) { dpmi_set_pm(v, false); return -EFAULT; }
    *f = n;
    v86_set_vif(&v->monitor, vif);
    v->dpmi.stats.raw_switches++;
    return 0;
}

/* State save/restore entries (0305h): the host keeps no single "other mode"
 * state that a raw switch overwrites (every suspended context is a kernel
 * record), so the buffer size is zero and both routines just return. */
int dpmi_far_return(struct dosvm *v, struct v86_frame *f)
{
    if (!v->frame_pm) {
        uint16_t ip, cs;
        struct v86_frame n = *f;
        if (!dpmi_rm_pop(v, &n, &ip) || !dpmi_rm_pop(v, &n, &cs) || !rm_code(v, cs, ip)) return -EFAULT;
        n.tf.eip = ip; n.tf.cs = cs;
        *f = n;
        return 0;
    }
    uint32_t eip = 0, cs = 0;
    struct v86_frame n = *f;
    if (!dpmi_pop(v, &n, &eip, dpmi_width(v)) || !dpmi_pop(v, &n, &cs, dpmi_width(v))) return dpmi_exception(v, f, 12, 0);
    n.tf.eip = eip; n.tf.cs = (uint16_t)cs;
    *f = n;
    return 0;
}

bool dpmi_push(struct dosvm *v, struct v86_frame *f, uint32_t value, unsigned w)
{
    struct dpmi_seg s;
    uint16_t ss = (uint16_t)f->tf.user_ss;
    if (!dpmi_seg(v, ss, &s)) return false;
    uint32_t esp = s.big ? f->tf.user_esp - w : (uint16_t)(f->tf.user_esp - w), lin;
    if (!dpmi_ptr(v, ss, esp, w, true, &lin) || dosvm_write(v, lin, &value, w)) return false;
    if (s.big) f->tf.user_esp = esp; else dpmi_low(&f->tf.user_esp, esp);
    return true;
}
bool dpmi_pop(struct dosvm *v, struct v86_frame *f, uint32_t *value, unsigned w)
{
    struct dpmi_seg s;
    uint16_t ss = (uint16_t)f->tf.user_ss;
    if (!dpmi_seg(v, ss, &s)) return false;
    uint32_t esp = s.big ? f->tf.user_esp : (uint16_t)f->tf.user_esp, lin;
    *value = 0;
    if (!dpmi_ptr(v, ss, esp, w, false, &lin) || dosvm_read(v, lin, value, w)) return false;
    if (s.big) f->tf.user_esp = esp + w; else dpmi_low(&f->tf.user_esp, esp + w);
    return true;
}

/* INT FEh at F000:DPMI_RM_RETURN: a real-mode routine started by the host
 * returned. The top record identifies the continuation. */
int dpmi_v86_return(struct dosvm *v, struct v86_frame *f)
{
    struct dpmi *d = &v->dpmi;
    if (!d->depth) { d->stats.stale++; return -EFAULT; }
    /* The timer's common REALCALL needs none of the IRQ/translation record
     * payload. Restore its continuation without copying that whole record,
     * then write the RMCS result prefix. Reserved and control fields may
     * have been changed by a nested callback and must not be overwritten. */
    const struct dpmi_record *r = &d->rec[d->depth - 1];
    if (r->kind == DPMI_REC_REALCALL) {
        struct v86_frame result = *f, saved = r->saved;
        uint16_t sel = r->sel;
        uint32_t off = r->off;
        bool pm = r->saved_pm, result_vif = v86_vif(&v->monitor);
        pop_record(v); dpmi_set_pm(v, pm); *f = saved;
        f->tf.eflags &= ~(V86_VIF | V86_VIP);
        dosvm_vif_restore(v, (saved.tf.eflags & V86_VIF) != 0, DOSVM_IF_TRAMPOLINE);
        uint32_t lin; uint8_t s[0x32];
        if (!real_ptr(v, sel, off, &lin)) return -EFAULT;
        struct_write(v, s, &result, false);
        vm_w16(s + 0x20, (uint16_t)((result.tf.eflags & 0x0cd5u) | 2u | (result_vif ? V86_IF : 0)));
        /* One dirtying transaction when the RMCS is on a pool stack.
         * Preserve the reserved dword as it is now, not as it was at entry. */
        if (dosvm_read(v, lin + 0x0c, s + 0x0c, 4) || dosvm_write(v, lin, s, 0x2a)) return -EFAULT;
        dpmi_carry(f, false);
        if (dosvm_file_reflected_return) dosvm_file_reflected_return(v, &result, result_vif);
        return 0;
    }
    struct dpmi_record rec = d->rec[d->depth - 1];
    if (rec.kind != DPMI_REC_REALCALL && rec.kind != DPMI_REC_REFLECT && rec.kind != DPMI_REC_HOSTCALL)
        return -EFAULT;
    struct v86_frame result = *f;
    bool result_vif = v86_vif(&v->monitor);
    dosvm_irq_complete(v, &rec);
    pop_record(v);
    dpmi_set_pm(v, rec.saved_pm);
    *f = rec.saved;
    f->tf.eflags &= ~(V86_VIF | V86_VIP);
    dosvm_vif_restore(v, (rec.saved.tf.eflags & V86_VIF) != 0, DOSVM_IF_TRAMPOLINE);
    if (rec.kind == DPMI_REC_HOSTCALL) {
        int status;
        if (rec.op == DPMI_OP_ENTRY) status=dpmi_entry_complete(v, f, (uint16_t)result.tf.ebx);
        else if (rec.op == DPMI_OP_TERMCHECK) {
            if (d->clients && (uint16_t)result.tf.ebx == d->client[d->clients - 1].psp) {
                /* fx-dosvm-beta1: a resident (31h) client keeps its state. */
                if (rec.vector == 0x21 && (uint8_t)(f->tf.eax >> 8) == 0x31) dpmi_resident(v);
                else { dpmi_exit_record(v, rec.vector, (uint16_t)f->tf.eax, false); dpmi_terminate(v, false); }
            }
            dosvm_observe_arm(v, f, false); dosvm_observe_termination(v); /* fx-claude-vme */
            status=v86_reflect(&v->monitor, f, rec.vector) < 0 ? -EFAULT : 0;
        } else status=dpmi_dos_complete(v, f, &rec, &result);
        if (dosvm_file_reflected_return) dosvm_file_reflected_return(v,&result,result_vif);
        return status;
    }
    /* fx-dpmi21: a translated MS-DOS call copies its results back and may
     * issue its next chunk; the observer sees each DOS return first. */
    if (rec.flags & DPMI_RF_XLAT) {
        if (dosvm_file_reflected_return) dosvm_file_reflected_return(v,&result,result_vif);
        return dpmi_dos_return(v, f, &rec, &result);
    }
    /* REFLECT: registers and arithmetic flags come back (0.9 section 3.2),
     * except for hardware interrupts, which restore the interrupted frame. */
    if (!(rec.flags & DPMI_RF_HWINT)) {
        dpmi_gprs(f, &result);
        f->tf.eflags = (f->tf.eflags & ~0x08D5u) | (result.tf.eflags & 0x08D5u);
    } else {
        d->decode_valid = rec.decode_valid;
        d->decode_cs = rec.decode_cs;
        d->decode_eip = rec.decode_eip;
        d->decode_stack_valid = rec.decode_stack_valid;
        memcpy(d->decode_stack, rec.decode_stack, sizeof(d->decode_stack));
        d->decode_ds_valid = rec.decode_ds_valid;
        d->decode_stack_linear = rec.decode_stack_linear;
        d->decode_ds_base = rec.decode_ds_base;
    }
    if (dosvm_file_reflected_return) dosvm_file_reflected_return(v,&result,result_vif);
    return 0;
}
