/* DOS VM NetBIOS (INT 5Ch). The NCB translation and completion core is
 * host-tested (tests/host/net/dosvm_netbios_test.c); the monitor glue below
 * it follows the IPX ESR upcall of dosvm_network.c.
 *
 * IBM NetBIOS: a wait command returns its final code in AL and the NCB; a
 * no-wait command (bit 7) returns AL=0 when accepted, NCB_CMD_CPLT stays FFh
 * until it ends, and a nonzero NCB_POST is then entered like an interrupt
 * handler with ES:BX -> NCB and AL = return code (Microsoft KB Q62562 sample
 * declares it `interrupt far`, ending with IRET).
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dosvm_netbios.h"
#include <string.h>

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void wl16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t linear(uint16_t seg, uint16_t off) { return ((uint32_t)seg << 4) + off; }
static void completed(struct nb_request *r)
{
    struct dosvm_netbios_slot *s = r->context; struct dosvm_netbios *n = s->owner;
    __atomic_store_n(&s->done, 1, __ATOMIC_RELEASE);
    if (n->ops.wake) n->ops.wake(n->ops.arg);
}
static bool data_in(unsigned c)
{ return c == NB_SEND || c == NB_SENDNA || c == NB_CHAINSEND || c == NB_CHAINSENDNA || c == NB_DGSEND || c == NB_DGSENDBC; }
static bool data_out(unsigned c)
{
    return c == NB_RECV || c == NB_RECVANY || c == NB_DGRECV || c == NB_DGRECVBC || c == NB_ASTAT ||
           c == NB_SSTAT || c == NB_FINDNAME || c == NB_ENUM;
}
/* fx-kfix-r7 (review P1-1): the commands a DOS NCB may carry. IBM NetBIOS
 * 3.0 (LAN Technical Reference, NetBIOS chapter) and the Windows 98 VNETBIOS
 * set: sessions 10h-17h, datagrams 20h-23h, names/status/cancel 30h-36h,
 * 70h-73h, FINDNAME 78h, TRACE 79h; NCBENUM 37h as nb30.h. Everything else,
 * in particular the kernel's private 7Dh/7Eh (machine-wide #PRE preload and
 * the resolver), is answered NB_ILLCMD here, before the engine sees it. */
static bool dos_command(unsigned c)
{
    switch (c) {
    case NB_CALL: case NB_LISTEN: case NB_HANGUP: case NB_SEND: case NB_RECV: case NB_RECVANY: case NB_CHAINSEND:
    case NB_DGSEND: case NB_DGRECV: case NB_DGSENDBC: case NB_DGRECVBC:
    case NB_ADDNAME: case NB_DELNAME: case NB_RESET: case NB_ASTAT: case NB_SSTAT: case NB_CANCEL: case NB_ADDGRNAME:
    case NB_ENUM: case NB_UNLINK: case NB_SENDNA: case NB_CHAINSENDNA: case NB_LANSTALERT: case NB_FINDNAME: case NB_TRACE:
        return true;
    default: return false;
    }
}
void dosvm_netbios_init(struct dosvm_netbios *n, const struct dosvm_netbios_ops *ops)
{ memset(n, 0, sizeof(*n)); n->ops = *ops; n->waiting = -1; }
static void slot_free(struct dosvm_netbios *n, struct dosvm_netbios_slot *s)
{
    if (s->data) n->ops.release(n->ops.arg, s->data, s->capacity ? s->capacity : 1);
    memset(s, 0, sizeof(*s));
}
static void immediate(struct dosvm_netbios *n, uint32_t ncb, uint8_t code)
{
    (void)n->ops.write(n->ops.arg, ncb + 0x01, &code, 1);
    (void)n->ops.write(n->ops.arg, ncb + 0x31, &code, 1);
}
/* Results first, then NCB_RETCODE and NCB_CMD_CPLT: a polling program
 * sees a finished NCB only when everything else is in place. */
static void writeback(struct dosvm_netbios *n, struct dosvm_netbios_slot *s)
{
    unsigned c = s->r.command; uint8_t code = s->r.retcode;
    uint8_t ncb[DOSVM_NETBIOS_NCB];
    if (n->ops.read(n->ops.arg, s->ncb, ncb, sizeof(ncb))) return;
    if (data_out(c)) {
        uint32_t k = s->r.out_length < s->capacity ? s->r.out_length : s->capacity;
        if (k && n->ops.write(n->ops.arg, s->buffer, s->data, k)) { code = NB_BADDR; k = 0; }
        wl16(ncb + 8, k);
    }
    if (c == NB_CALL || c == NB_LISTEN || c == NB_RECVANY) ncb[2] = s->r.out_lsn;
    if (c == NB_ADDNAME || c == NB_ADDGRNAME || c == NB_RECVANY || c == NB_DGRECV) ncb[3] = s->r.out_num;
    if (c == NB_LISTEN || c == NB_DGRECV || c == NB_DGRECVBC) memcpy(ncb + 0x0a, s->r.out_callname, NB_NAME);
    (void)n->ops.write(n->ops.arg, s->ncb + 2, ncb + 2, 2);
    (void)n->ops.write(n->ops.arg, s->ncb + 8, ncb + 8, 2);
    (void)n->ops.write(n->ops.arg, s->ncb + 0x0a, ncb + 0x0a, NB_NAME);
    s->r.retcode = code;
    immediate(n, s->ncb, code);
}
uint8_t dosvm_netbios_call(struct dosvm_netbios *n, uint16_t es, uint16_t bx, bool *wait)
{
    *wait = false;
    uint32_t at = linear(es, bx);
    uint8_t ncb[DOSVM_NETBIOS_NCB];
    if (!n->ops.resident(n->ops.arg, at, sizeof(ncb), true) || n->ops.read(n->ops.arg, at, ncb, sizeof(ncb))) return NB_BADDR;
    unsigned command = ncb[0] & 0x7fu; bool waits = !(ncb[0] & NB_ASYNCH);
    if (!dos_command(command)) { immediate(n, at, NB_ILLCMD); return NB_ILLCMD; }
    if (!n->client && n->ops.open(n->ops.arg, &n->client)) { immediate(n, at, NB_SYSTEM); return NB_SYSTEM; }
    if (waits && n->waiting >= 0) { immediate(n, at, NB_TOOMANY); return NB_TOOMANY; }
    struct dosvm_netbios_slot *s = 0; unsigned index = 0;
    for (unsigned i = 0; i < DOSVM_NETBIOS_SLOTS && !s; i++) if (!n->slot[i].used) { s = &n->slot[i]; index = i; }
    if (!s) { immediate(n, at, NB_TOOMANY); return NB_TOOMANY; }
    uint32_t buffer = linear(le16(ncb + 6), le16(ncb + 4)), length = le16(ncb + 8), length2 = 0, buffer2 = 0;
    bool chain = command == NB_CHAINSEND || command == NB_CHAINSENDNA;
    if (chain) { length2 = le16(ncb + 0x0a); buffer2 = linear(le16(ncb + 0x0e), le16(ncb + 0x0c)); }
    uint32_t capacity = data_in(command) ? length + length2 : data_out(command) ? length : 0;
    if ((data_in(command) || data_out(command)) && length && !n->ops.resident(n->ops.arg, buffer, length, data_out(command))) {
        immediate(n, at, NB_BADDR); return NB_BADDR;
    }
    if (chain && length2 && !n->ops.resident(n->ops.arg, buffer2, length2, false)) { immediate(n, at, NB_BADDR); return NB_BADDR; }
    memset(s, 0, sizeof(*s));
    s->data = n->ops.alloc(n->ops.arg, capacity ? capacity : 1);
    if (!s->data) { immediate(n, at, NB_NORES); return NB_NORES; }
    s->used = true; s->owner = n; s->capacity = capacity; s->ncb = at; s->buffer = buffer; s->wait = waits; s->order = ++n->order;
    s->ncb_seg = es; s->ncb_off = bx;
    if (!waits) { s->post_ip = le16(ncb + 0x2c); s->post_cs = le16(ncb + 0x2e); }
    if (data_in(command)) {
        if ((length && n->ops.read(n->ops.arg, buffer, s->data, length)) ||
            (length2 && n->ops.read(n->ops.arg, buffer2, s->data + length, length2))) {
            slot_free(n, s); immediate(n, at, NB_BADDR); return NB_BADDR;
        }
    }
    struct nb_request *r = &s->r;
    r->command = (uint8_t)command; r->lana = ncb[0x30]; r->lsn = ncb[2]; r->num = ncb[3];
    r->rto = ncb[0x2a]; r->sto = ncb[0x2b];
    memcpy(r->callname, ncb + 0x0a, NB_NAME); memcpy(r->name, ncb + 0x1a, NB_NAME);
    r->buffer = s->data; r->length = capacity; r->tag = at;
    r->client = n->client; r->complete = completed; r->context = s;
    if (command == NB_CANCEL) r->cancel = buffer;
    if (command == NB_RESET) {
        /* IBM NetBIOS 3.0 RESET: NCB_LSN sessions, NCB_NUM commands (0 =
         * defaults). The engine takes the Win32 form: callname[0] sessions. */
        memset(r->callname, 0, NB_NAME); r->callname[0] = ncb[2]; r->lsn = 0;
    }
    uint8_t pending = NB_PENDING;
    (void)n->ops.write(n->ops.arg, at + 0x01, &pending, 1);
    (void)n->ops.write(n->ops.arg, at + 0x31, &pending, 1);
    if (n->ops.submit(n->ops.arg, r)) { slot_free(n, s); immediate(n, at, NB_TOOMANY); return NB_TOOMANY; }
    if (!waits) return NB_GOODRET;
    if (__atomic_load_n(&s->done, __ATOMIC_ACQUIRE)) { writeback(n, s); uint8_t code = s->r.retcode; slot_free(n, s); return code; }
    n->waiting = (int)index; *wait = true; return NB_PENDING;
}
int dosvm_netbios_poll(struct dosvm_netbios *n, uint8_t *al)
{
    if (n->waiting < 0) { *al = NB_SYSTEM; return 1; }
    struct dosvm_netbios_slot *s = &n->slot[n->waiting];
    if (!__atomic_load_n(&s->done, __ATOMIC_ACQUIRE)) return 0;
    writeback(n, s); *al = s->r.retcode; slot_free(n, s); n->waiting = -1;
    return 1;
}
int dosvm_netbios_complete(struct dosvm_netbios *n, struct dosvm_netbios_post *post)
{
    for (;;) {
        struct dosvm_netbios_slot *s = 0;
        for (unsigned i = 0; i < DOSVM_NETBIOS_SLOTS; i++) {
            struct dosvm_netbios_slot *t = &n->slot[i];
            if (t->used && !t->wait && __atomic_load_n(&t->done, __ATOMIC_ACQUIRE) && (!s || t->order < s->order)) s = t;
        }
        if (!s) return 0;
        writeback(n, s);
        bool call = s->post_cs || s->post_ip;
        if (call) *post = (struct dosvm_netbios_post){s->ncb_seg, s->ncb_off, s->post_cs, s->post_ip, s->r.retcode};
        slot_free(n, s);
        if (call) return 1;
    }
}
void dosvm_netbios_destroy(struct dosvm_netbios *n)
{
    if (n->client) n->ops.close(n->ops.arg, n->client);
    n->client = 0;
    for (unsigned i = 0; i < DOSVM_NETBIOS_SLOTS; i++) if (n->slot[i].used) slot_free(n, &n->slot[i]);
    n->waiting = -1;
}

#ifndef DOSVM_NETBIOS_HOST
/* ---- monitor glue --------------------------------------------------------- */
#include "dosvm_internal.h"
#include "dpmi_internal.h"
#include "../fs/fs_port.h"
#include "../net/netbios_runtime.h"
#include <ciuki/kheap_limits.h>
#include "dosvm_ipx.h"

struct netbios_vm {
    struct dosvm_netbios nb;
    struct dosvm *vm;
    struct v86_frame saved;
    struct dosvm_netbios_post post;
    bool post_pending, active, callback_pm;
    unsigned callback_depth;
    uint16_t callback_ss, callback_sp;
};
static bool in_memory(struct dosvm *v, uint32_t at, unsigned bytes, bool write)
{
    if (!bytes || at > 0x10ffefu) return false;
    bool ok = false;
    if (at < 0xa0000) ok = bytes <= 0xa0000 - at;
    else { uint32_t first, end; dosvm_umb_range(v, &first, &end); ok = first && at >= first && at < end && bytes <= end - at; }
    return ok && dosvm_range(v, at, bytes, write);
}
/* The NCB and its data buffers are the application's: with Protected they
 * may not name the DOS system area (fx-kfix-r7, review P2-3); NB_BADDR. */
static bool resident(void *arg, uint32_t at, unsigned bytes, bool write)
{
    struct netbios_vm *s = arg; struct dosvm *v = s->vm;
    return in_memory(v, at, bytes, write) && (!write || dosvm_user_buffer(v, at, bytes));
}
static int guest_read(void *arg, uint32_t at, void *out, unsigned n) { struct netbios_vm *s = arg; return dosvm_read(s->vm, at, out, n); }
static int guest_write(void *arg, uint32_t at, const void *in, unsigned n) { struct netbios_vm *s = arg; return dosvm_write(s->vm, at, in, n); }
static int open_client(void *arg, struct nb_client **out) { (void)arg; return netbios_vm_open(out); }
static void close_client(void *arg, struct nb_client *c) { (void)arg; netbios_vm_close(c); }
static int submit(void *arg, struct nb_request *r) { (void)arg; return netbios_vm_submit(r); }
static void *buffer_alloc(void *arg, size_t n) { (void)arg; return n <= KHEAP_MAX_REQUEST ? (kzalloc)(n) : fs_contig_alloc(n); }
static void buffer_release(void *arg, void *p, size_t n) { (void)arg; if (n <= KHEAP_MAX_REQUEST) kfree(p); else fs_contig_free(p, n); }
static void wake(void *arg) { struct netbios_vm *s = arg; dosvm_idle_wake(s->vm); }
static struct netbios_vm *state(struct dosvm *v, bool create)
{
    struct netbios_vm *s = v->netbios;
    if (s || !create) return s;
    s = fs_contig_alloc(sizeof(*s)); if (!s) return 0;
    s->vm = v;
    const struct dosvm_netbios_ops ops = {s, guest_read, guest_write, resident, open_client, close_client, submit, buffer_alloc,
                                          buffer_release, wake};
    dosvm_netbios_init(&s->nb, &ops);
    v->netbios = s; return s;
}
void dosvm_netbios_rom_init(struct dosvm *v)
{
    uint8_t *rom = P2V(v->frames[0xf1]);
    static const uint8_t poll[] = {0xfb, 0xcd, 0xfe, 0x75, 0xfb, 0xcf};          /* STI; INT FE; JNZ -5; IRET */
    /* PUSHF; CALL FAR [CS:DOSVM_NETBIOS_POST_SLOT]; RETF. The operand is the
     * slot address itself (lead review 2026-11-11: a4fceeeac moved the slot
     * from 1C48 to 1C88 and the hard-coded operand still read 1C48). */
    static const uint8_t post[] = {0x9c, 0x2e, 0xff, 0x1e, DOSVM_NETBIOS_POST_SLOT & 0xffu,
                                   (DOSVM_NETBIOS_POST_SLOT >> 8) & 0xffu, 0xcb};
    _Static_assert(DOSVM_NETBIOS_POST_SLOT >= DOSVM_NETBIOS_POST + 7 && DOSVM_NETBIOS_POST_SLOT + 4 <= DOSVM_NETBIOS_RETURN,
                   "NetBIOS post slot overlaps the trampoline or the return stub");
    static const uint8_t done[] = {0xcd, 0xfe, 0xf4};                            /* INT FE; HLT */
    memcpy(rom + (DOSVM_NETBIOS_POLL & 4095), poll, sizeof(poll));
    memcpy(rom + (DOSVM_NETBIOS_POST & 4095), post, sizeof(post));
    memset(rom + (DOSVM_NETBIOS_POST_SLOT & 4095), 0, 4);
    memcpy(rom + (DOSVM_NETBIOS_RETURN & 4095), done, sizeof(done));
}
/* Lead integration 2026-11-11: 1C30 lay inside the DFV2 descriptor (1C10-1C3F)
 * and broke every DOS file read; keep the F1-page reservations disjoint. */
_Static_assert(DOSVM_NETBIOS_POLL >= DOSVM_IPX_RETURN + 3 && DOSVM_NETBIOS_RETURN + 3 <= 0x2000u, "NetBIOS ROM overlaps IPX/DFV2 or leaves the F1 page");
static void set_al(struct v86_frame *f, uint8_t al) { f->tf.eax = (f->tf.eax & ~0xffu) | al; }
int dosvm_netbios_interrupt(struct dosvm *v, struct v86_frame *f, unsigned service)
{
    if (service == 0x5c) {
        struct netbios_vm *s = state(v, true);
        if (!s) { set_al(f, NB_SYSTEM); return 0; }
        bool wait = false;
        uint8_t al = dosvm_netbios_call(&s->nb, (uint16_t)f->es, (uint16_t)f->tf.ebx, &wait);
        set_al(f, al);
        /* The ROM stub's INT 5Ch frame stays on the stack: the poll loop
         * runs with interrupts enabled and its IRET returns to the caller. */
        if (wait) { f->tf.cs = 0xf000; f->tf.eip = DOSVM_NETBIOS_POLL; }
        return 0;
    }
    struct netbios_vm *s = state(v, false);
    if (!s || f->tf.cs != 0xf000) return -V86_EPERM;
    if (f->tf.eip == DOSVM_NETBIOS_POLL + 3) {
        /* Sample before the test: a completion after it ends the wait. */
        uint32_t events = dosvm_idle_events(v);
        uint8_t al;
        if (dosvm_netbios_poll(&s->nb, &al)) { set_al(f, al); f->tf.eflags |= V86_ZF; return 0; }
        f->tf.eflags &= ~V86_ZF;
        /* fx-kfix-r7 (review P2-4): the stub ran STI; block like HLT until
         * the command completes (ops.wake) or an IRQ is due, then the loop
         * polls again (its next STI opens the interrupt window). */
        dosvm_idle_block(v, events);
        return 0;
    }
    if (f->tf.eip == DOSVM_NETBIOS_RETURN + 2) {
        if (!s->active) return -V86_EPERM;
        if (s->callback_pm) {
            if (v->frame_pm || v->dpmi.depth != s->callback_depth ||
                f->tf.user_ss != s->callback_ss || (uint16_t)f->tf.user_esp != s->callback_sp) return -V86_EPERM;
            int e = dpmi_v86_return(v, f);
            if (!e) { s->active = false; s->callback_pm = false; }
            return e;
        }
        if (f->tf.user_ss != s->saved.tf.user_ss || f->tf.user_esp != s->saved.tf.user_esp) return -V86_EPERM;
        dosvm_context_restore(v, f, &s->saved); s->active = false; v->monitor.state = V86_RUNNING;
        return 0;
    }
    return -ENOSYS;
}
static int upcall(struct netbios_vm *s, struct v86_frame *f)
{
    struct dosvm *v = s->vm;
    if (s->active || v->mouse.active || !v86_vif(&v->monitor) || v->monitor.shadow || v->dpmi.shadow) return 0;
    uint8_t *rom = P2V(v->frames[0xf1]);
    wl16(rom + (DOSVM_NETBIOS_POST_SLOT & 4095), s->post.ip); wl16(rom + (DOSVM_NETBIOS_POST_SLOT & 4095) + 2, s->post.cs);
    if (v->frame_pm) {
        if (v->dpmi.depth >= DPMI_DEPTH || v->dpmi.rstack_top < DPMI_RSTACK_LEVEL) return 0;
        int e = dpmi_to_real_call(v, f, 0xf000, DOSVM_NETBIOS_POST, DOSVM_NETBIOS_RETURN);
        if (e) return e;
        s->callback_pm = true; s->callback_depth = v->dpmi.depth;
        s->callback_ss = f->tf.user_ss; s->callback_sp = (uint16_t)f->tf.user_esp + 4;
    } else {
        if (f->tf.user_ss > 0xffff || (uint16_t)f->tf.user_esp < 4) return -EFAULT;
        uint16_t sp = (uint16_t)f->tf.user_esp - 4;
        uint32_t stack = (f->tf.user_ss << 4) + sp;
        /* An interrupt-style frame push on the interrupted stack (maybe the
         * kernel's): the VMM's own store, not an application buffer. */
        if (!in_memory(v, stack, 4, true)) return -EFAULT;
        uint16_t ret[2] = {DOSVM_NETBIOS_RETURN, 0xf000};
        if (dosvm_write(v, stack, ret, sizeof(ret))) return -EFAULT;
        dosvm_context_save(v, &s->saved, f); s->callback_pm = false;
        f->tf.user_esp = (f->tf.user_esp & 0xffff0000u) | sp;
        f->tf.cs = 0xf000; f->tf.eip = DOSVM_NETBIOS_POST;
    }
    s->active = true;
    f->es = s->post.es; f->tf.ebx = (f->tf.ebx & 0xffff0000u) | s->post.bx; set_al(f, s->post.al);
    f->tf.eflags &= ~(V86_TF | 0x400u);
    v86_set_vif(&v->monitor, false); v->monitor.state = V86_RUNNING;
    return 1;
}
int dosvm_netbios_dispatch(struct dosvm *v, struct v86_frame *f)
{
    struct netbios_vm *s = state(v, false);
    if (!s || s->active) return 0;
    if (!s->post_pending) s->post_pending = dosvm_netbios_complete(&s->nb, &s->post) == 1;
    if (!s->post_pending) return 0;
    int e = upcall(s, f);
    if (e == 1) { s->post_pending = false; return 1; }
    if (e < 0) s->post_pending = false; /* an invalid stack never kills the host */
    return 0;
}
void dosvm_netbios_detach(struct dosvm *v)
{
    struct netbios_vm *s = state(v, false);
    if (!s) return;
    dosvm_netbios_destroy(&s->nb);
    v->netbios = 0; fs_contig_free(s, sizeof(*s));
}
#endif
