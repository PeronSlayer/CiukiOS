/* Adapter to the existing V86 memory, ports, PIC and far-call boundary.
 * Conventional guest frames are retained until VM worker teardown, like the
 * DOS file adapter. This first API accepts only those stable conventional
 * mappings: no VGA, EMS window, pageable XMS or host/user pointer is retained.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "dosvm_internal.h"
#include "dosvm_network.h"
#include "dosvm_ne2000.h"
#include "dosvm_ipx.h"
#include "dos_file_hook.h"
#include "dos_unified.h"
#include <ciuki/dosvm_network_abi.h>
#include <ciuki/kpages.h>
/* Standalone DOS fixtures omit native sockets; the production hub is linked. */
extern void net_ipx_port_start(struct net_bridge_port *) __attribute__((weak));

#define NETWORK_PINS (DOSVM_IPX_ECBS * (DOSVM_IPX_FRAGMENTS + 2u) + 1u)
struct network_pin { uint32_t linear; uint16_t length; bool used, write; };
struct dosvm_network {
    struct dosvm *vm;
    struct net_bridge_port *port;
    struct dosvm_key key;
    struct dosvm_ne2000 ne;
    struct dosvm_ipx ipx;
    struct network_pin pin[NETWORK_PINS];
    struct v86_frame saved, *dispatch_frame;
    struct dosvm_ipx_upcall active_call;
    uint64_t host_ms;
    uint32_t rx_overflows;
    unsigned callback_depth;
    unsigned trace_tx, trace_rx, trace_tx_logged;
    uint8_t trace_tx_header[14];
    uint16_t callback_ss, callback_sp;
    bool active, allocated, callback_pm;
};
/* Fixed upper bound and no heap failure in a receive path. The packet pool
 * is supplied separately and shared with physical/native network owners. */
/* fx-bootmap: the BRIDGE_VMS records (about 85 KB) are one NORMAL page run
 * taken by the first attach (VM launch, a task), charged to MM_NET as the
 * image's net BSS region was, and kept for the boot; lookups before it find
 * no network. Never image storage in the 16 MiB boot map. */
static struct dosvm_network *networks;
static struct net_bridge_port *selected_port;
static bool primary_selected;
int dosvm_network_bind_port(struct net_bridge_port *port)
{
    for (unsigned i = 0; networks && i < BRIDGE_VMS; i++) if (networks[i].allocated) return -16;
    if (port && (!port->registered || port->closing)) return -19;
    selected_port = port; primary_selected = false; return 0;
}
int dosvm_network_launch(struct dosvm *v, unsigned mode)
{
    if (mode == CIUKI_DOSVM_NETWORK_OFF) return 0;
    if (mode != CIUKI_DOSVM_NETWORK_IPX) return -EINVAL;
    if (!selected_port || primary_selected) {
        struct net_bridge_port *port;
        int error = net_bridge_primary_port(&port);
        if (error) return error;
        if (port != selected_port) {
            error = dosvm_network_bind_port(port);
            if (error) return error;
        }
        primary_selected = true;
    }
    return dosvm_network_attach(v, selected_port);
}
static uint64_t interval_ticks(uint64_t ms)
{
    return (ms / 65536000u) * 1193182u + (ms % 65536000u) * 1193182u / 65536000u;
}
_Static_assert(BRIDGE_VMS * sizeof(struct dosvm_network) <= 256u * 1024u, "DOS network state exceeds ledger bucket");
_Static_assert(DOSVM_IPX_ENTRY >= DFV2_END, "IPX ROM overlaps the DFV2 gates/descriptor (F000:1C00-1C3F)");
_Static_assert(DOSVM_IPX_RETURN + 3 <= 0x2000, "IPX ROM exceeds F1 page");
static struct dosvm_network *network(const struct dosvm *v)
{
    for (unsigned i = 0; networks && i < BRIDGE_VMS; i++) if (networks[i].allocated && networks[i].vm == v &&
        networks[i].key.id == v->info.key.id && networks[i].key.generation == v->info.key.generation) return &networks[i];
    return 0;
}
static bool live(const struct dosvm_network *n)
{ return n->allocated && n->vm && n->key.generation == n->vm->info.key.generation && n->vm->info.state < DOSVM_STOPPING; }
/* IRQ-off discovery can read this four-byte publication without waiting on
 * the physical worker. The bridge's learned network is shared by every node. */
static void sync_ipx_network(struct dosvm_network *n)
{
    uint32_t number=__atomic_load_n(&n->port->bridge.ipx_network,__ATOMIC_ACQUIRE);
    if(!number) {
        uint32_t learned;memcpy(&learned,n->ipx.network,4);
        if(learned) {
            uint32_t expected=0;
            if(__atomic_compare_exchange_n(&n->port->bridge.ipx_network,&expected,learned,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))number=learned;
            else number=expected;
        }
    }
    if(number)memcpy(n->ipx.network,&number,4);
}
/* Guest memory that stays resident through teardown: conventional RAM below
 * A0000h or the VM's published UMB arena (the range the DFV2 lifecycle checks
 * use). Video RAM, the EMS frame, ROM and pageable memory are refused. */
static bool resident_range(struct dosvm *v, uint32_t linear, unsigned bytes)
{
    if (!bytes) return false;
    if (linear < 0xa0000) return bytes <= 0xa0000 - linear;
    uint32_t first, end; dosvm_umb_range(v, &first, &end);
    return first && linear >= first && linear < end && bytes <= end - linear;
}
static int guest_pin(void *arg, uint32_t linear, unsigned bytes, bool write, uint32_t *ticket)
{
    struct dosvm_network *n = arg;
    if (!live(n) || bytes > 1500 || !resident_range(n->vm, linear, bytes) ||
        !dosvm_range(n->vm, linear, bytes, write) ||
        (write && !dosvm_user_buffer(n->vm, linear, bytes))) return -EFAULT;   /* fx-kfix-r7: ECB/fragment */
    for (unsigned i = 0; i < NETWORK_PINS; i++) if (!n->pin[i].used) {
        n->pin[i] = (struct network_pin){linear, (uint16_t)bytes, true, write}; *ticket = i + 1; return 0;
    }
    return -ENOSPC;
}
static void guest_unpin(void *arg, uint32_t ticket)
{
    struct dosvm_network *n = arg;
    if (ticket && ticket <= NETWORK_PINS) memset(&n->pin[ticket - 1], 0, sizeof(n->pin[0]));
}
static bool guest_pinned(struct dosvm_network *n, uint32_t at, unsigned bytes, bool write)
{
    for (unsigned i = 0; i < NETWORK_PINS; i++) {
        const struct network_pin *p = &n->pin[i];
        if (p->used && (!write || p->write) && at >= p->linear && bytes <= p->length &&
            at - p->linear <= p->length - bytes) return true;
    }
    return false;
}
static int guest_read(void *arg, uint32_t at, void *out, unsigned bytes)
{
    struct dosvm_network *n = arg;
    if (!guest_pinned(n, at, bytes, false)) return -EFAULT;
    return dosvm_read(n->vm, at, out, bytes);
}
static int guest_write(void *arg, uint32_t at, const void *data, unsigned bytes)
{
    struct dosvm_network *n = arg;
    if (!guest_pinned(n, at, bytes, true)) return -EFAULT;
    return dosvm_write(n->vm, at, data, bytes);
}
static int bridge_send_format(void *arg, const uint8_t *p, unsigned length, bool api)
{
    struct dosvm_network *n = arg;
    if (!live(n)) return -19;
    if (!net_bridge_port_acquire(n->port)) return -16;
    net_bridge_port_carrier(n->port);
    int result = n->port->closing ? -19 : (api ? net_bridge_send_ipx : net_bridge_send)(&n->port->bridge,
        (struct bridge_key){n->key.id,n->key.generation}, p, length, n->host_ms);
    net_bridge_port_release(n->port);
    /* Record bounded evidence here; serial I/O belongs to the worker. */
    if (!result && length >= 44 && p[12] == 0x81 && p[13] == 0x37 && n->trace_tx < 4) {
        n->trace_tx++;
        memcpy(n->trace_tx_header,p,sizeof(n->trace_tx_header));
    }
    return result;
}
static int bridge_send(void *arg,const uint8_t *p,unsigned n)
{ return bridge_send_format(arg,p,n,false); }
static int bridge_send_api(void *arg,const uint8_t *p,unsigned n)
{ return bridge_send_format(arg,p,n,true); }
/* fx-dukeirq: the DP8390 INT output (ISR & IMR) is a level line. The
 * driver clearing ISR before INTA withdraws the request. */
static void virtual_irq(void *arg, bool level)
{
    struct dosvm_network *n = arg;
    struct dosvm *v = dosvm_lookup(n->key);
    if (v && (!level || live(n))) dosvm_irq_line(v, DOSVM_NE2000_IRQ, DOSVM_IRQ_NE2000, level);
}
static int virtual_port(struct dosvm *v, uint16_t port, unsigned width, bool write, uint32_t *value, void *arg)
{
    struct dosvm_network *n = arg;
    if (!n || n != network(v) || !live(n) || !value || (width != 1 && width != 2)) return -V86_EPERM;
    if (write) dosvm_ne2000_write(&n->ne, port, width, *value);
    else {
        *value = dosvm_ne2000_read(&n->ne, port, width);
        if (port == DOSVM_NE2000_LAST && width == 1)
            dosvm_irq_line(v, DOSVM_NE2000_IRQ, DOSVM_IRQ_NE2000, false); /* reset port */
    }
    return 0;
}
static void relinquish(void *arg)
{
    struct dosvm_network *n = arg;
    if (live(n) && (read_eflags() & 0x200)) kpreempt_point();
}
static int guest_upcall(void *arg, const struct dosvm_ipx_upcall *call)
{
    struct dosvm_network *n = arg; struct dosvm *v = n->vm;
    struct v86_frame *f = n->dispatch_frame;
    if (!live(n) || call->generation != n->key.generation) return -EFAULT;
    if (!f || n->active || v->mouse.active ||
        !v86_vif(&v->monitor) || v->monitor.shadow || v->dpmi.shadow) return 0;
    if (v->frame_pm) {
        if (v->dpmi.depth >= DPMI_DEPTH || v->dpmi.rstack_top < DPMI_RSTACK_LEVEL) return 0;
        int e = dpmi_to_real_call(v, f, call->cs, call->ip, DOSVM_IPX_RETURN);
        if (e) return e;
        n->callback_pm = true; n->callback_depth = v->dpmi.depth;
        n->callback_ss = f->tf.user_ss; n->callback_sp = (uint16_t)f->tf.user_esp + 4;
    } else {
        if (f->tf.user_ss > 0xffff || (uint16_t)f->tf.user_esp < 4 ||
            !dosvm_range(v, ((uint32_t)call->cs << 4) + call->ip, 1, false)) return -EFAULT;
        uint16_t sp = (uint16_t)f->tf.user_esp - 4;
        uint32_t stack = (f->tf.user_ss << 4) + sp;
        /* Dispatch may run with physical IF clear. Conventional and UMB frames stay
         * resident through teardown; never fault a pageable EMS/DPMI stack here. */
        if (!resident_range(v, stack, 4)) return -EFAULT;
        uint16_t ret[2] = {DOSVM_IPX_RETURN,0xf000};
        if (dosvm_write(v, stack, ret, sizeof(ret))) return -EFAULT;
        dosvm_context_save(v, &n->saved, f); n->callback_pm = false;
        f->tf.user_esp = (f->tf.user_esp & 0xffff0000u) | sp;
        f->tf.cs = call->cs; f->tf.eip = call->ip;
    }
    n->active_call = *call; n->active = true;
    f->es = call->es; f->tf.esi = (f->tf.esi & 0xffff0000u) | call->si;
    f->tf.eax = (f->tf.eax & ~255u) | call->al;
    f->tf.eflags &= ~(V86_TF | 0x400u);
    v86_set_vif(&v->monitor, false); v->monitor.state = V86_RUNNING; return 1;
}
void dosvm_network_rom_init(struct dosvm *v)
{
    uint8_t *rom = P2V(v->frames[0xf1]);
    static const uint8_t entry[] = {0xcd,0x7a,0xcb}; /* INT7A; RETF */
    static const uint8_t done[] = {0xcd,0xfc,0xf4};
    memcpy(rom + (DOSVM_IPX_ENTRY & 4095), entry, sizeof(entry));
    memcpy(rom + (DOSVM_IPX_RETURN & 4095), done, sizeof(done));
}
bool dosvm_network_irq_available(const struct dosvm *v, unsigned irq)
{
    if (irq != DOSVM_NE2000_IRQ) return true;
    /* A physical COM lease or an interrupt-enabled null UART reserves IRQ3.
     * Inactive null UARTs do not prevent launching the network personality. */
    if (v->audio.sb.irq==irq) return false;
    for (unsigned i=1;i<4;i+=2) if (v->uart[i].bound &&
        (v->uart[i].native>=0 || ((v->uart[i].model.mcr&8) && v->uart[i].model.ier))) return false;
    return true;
}
int dosvm_network_attach(struct dosvm *v, struct net_bridge_port *port)
{
    if (!v || !port || network(v) || !dosvm_network_irq_available(v, DOSVM_NE2000_IRQ)) return -EINVAL;
    if (!net_bridge_port_acquire(port)) return -16;
    if (!port->registered || port->closing) { net_bridge_port_release(port); return -19; }
    net_bridge_port_carrier(port);
    if (port->device->generation != port->generation || !port->device->running ||
        !port->device->ready || port->device->stopping || port->device->quarantined) {
        net_bridge_port_release(port); return -19;
    }
    struct dosvm_network *n = 0;
    if (!networks) networks = kpages_alloc_owner(BRIDGE_VMS * sizeof(*networks), MM_NET);
    if (!networks) { net_bridge_port_release(port); return -ENOMEM; }
    for (unsigned i = 0; i < BRIDGE_VMS; i++) if (!networks[i].allocated) { n = &networks[i]; break; }
    if (!n) { net_bridge_port_release(port); return -ENOSPC; }
    memset(n, 0, sizeof(*n)); n->allocated = true; n->vm = v; n->key = v->info.key; n->port = port;
    n->host_ms = g_ticks;
    uint8_t mac[6];
    int error = net_bridge_enable(&port->bridge, (struct bridge_key){n->key.id,n->key.generation}, g_ticks, mac);
    if (error) { net_bridge_port_release(port); memset(n, 0, sizeof(*n)); return error; }
    const struct dosvm_ne2000_ops ne_ops = {n,bridge_send,virtual_irq};
    dosvm_ne2000_init(&n->ne, mac, &ne_ops);
    const struct dosvm_ipx_ops ipx_ops = {n,guest_pin,guest_unpin,guest_read,guest_write,bridge_send_api,relinquish,guest_upcall};
    error = dosvm_ipx_init(&n->ipx, n->key.generation, mac, &ipx_ops);
    if (error) goto fail;
    sync_ipx_network(n);
    dosvm_ipx_service(&n->ipx, interval_ticks(n->host_ms));
    error = dosvm_port_register(n->key, DOSVM_NE2000_BASE, DOSVM_NE2000_LAST, virtual_port, n);
    if (error) goto fail;
    /* fx-27: exits must dispatch this VM's IPX events; no lean port exits. */
    if (net_ipx_port_start) net_ipx_port_start(port); /* gate held; DOS-only RIP discovery */
    v->network_attached = true;
    dosvm_network_rom_init(v); net_bridge_port_release(port); return 0;
fail:
    dosvm_ipx_destroy(&n->ipx);
    net_bridge_disable(&port->bridge, (struct bridge_key){n->key.id,n->key.generation});
    net_bridge_port_release(port);
    memset(n, 0, sizeof(*n)); return error;
}
int dosvm_network_detach(struct dosvm *v)
{
    struct dosvm_network *n = network(v); if (!n) return 0;
    if (!net_bridge_port_acquire(n->port)) return -16;
    (void)dosvm_port_unregister(n->key, DOSVM_NE2000_BASE);
    dosvm_ipx_destroy(&n->ipx);
    dosvm_ne2000_reset(&n->ne);
    net_bridge_disable(&n->port->bridge, (struct bridge_key){n->key.id,n->key.generation});
    bool pending = !n->port->bridge.count && n->port->bridge.promiscuous;
    net_bridge_port_release(n->port);
    dosvm_irq_line(v, DOSVM_NE2000_IRQ, DOSVM_IRQ_NE2000, false);
    if (pending) return -16; /* Retain owner until receive-mode cleanup succeeds. */
    memset(n, 0, sizeof(*n)); v->network_attached = false; return 0;
}
void dosvm_network_service(struct dosvm *v, uint64_t host_ms)
{
    struct dosvm_network *n = network(v); if (!n || !live(n)) return;
    if (!(read_eflags() & 0x200)) return; /* final IRQ-off return boundary */
    if (n->trace_tx != n->trace_tx_logged) {
        const uint8_t *p=n->trace_tx_header;
        n->trace_tx_logged=n->trace_tx;
        klog("[dos-ipx] vm=%u gen=%u event=tx count=%u src=%02x%02x%02x%02x%02x%02x dst=%02x%02x%02x%02x%02x%02x",
             n->key.id,n->key.generation,n->trace_tx,p[6],p[7],p[8],p[9],p[10],p[11],p[0],p[1],p[2],p[3],p[4],p[5]);
    }
    n->host_ms = host_ms;
    if (!net_bridge_port_acquire(n->port)) return;
    net_bridge_port_carrier(n->port);
    bool link = n->port->bridge.link;
    sync_ipx_network(n);
    net_bridge_port_release(n->port);
    if (!link) {
        dosvm_ipx_disconnect(&n->ipx);
        dosvm_ipx_service(&n->ipx, interval_ticks(host_ms)); return;
    }
    /* Approximate BIOS rate with exact PIT source/reload ratio. Divide first
     * to avoid a long-uptime overflow in host_ms * 1193182. */
    uint64_t ticks = interval_ticks(host_ms);
    dosvm_ipx_service(&n->ipx, ticks);
    if (!net_bridge_port_acquire(n->port)) return;
    net_bridge_step(&n->port->bridge);
    const struct bridge_vm *state = net_bridge_vm(&n->port->bridge, (struct bridge_key){n->key.id,n->key.generation});
    if (state && state->rx_overflows != n->rx_overflows) {
        n->rx_overflows = state->rx_overflows; dosvm_ne2000_overflow(&n->ne);
    }
    net_bridge_port_release(n->port);
    uint8_t frame[1514];
    /* At most eight frames, bounded by admitted queue size; yield after each
     * complete frame, never while a guest transfer/publication is partial. */
    for (unsigned i = 0; i < BRIDGE_QUEUE; i++) {
        if (!net_bridge_port_acquire(n->port)) break;
        int bytes = net_bridge_receive(&n->port->bridge, (struct bridge_key){n->key.id,n->key.generation}, frame, sizeof(frame));
        net_bridge_port_release(n->port);
        if (bytes <= 0) break;
        int received = dosvm_ipx_receive(&n->ipx, frame, (unsigned)bytes);
        if (received > 0 && n->trace_rx < 4) {
            n->trace_rx++;
            klog("[dos-ipx] vm=%u gen=%u event=rx count=%u bytes=%u src=%02x%02x%02x%02x%02x%02x dst=%02x%02x%02x%02x%02x%02x",
                 n->key.id,n->key.generation,n->trace_rx,(unsigned)bytes,frame[6],frame[7],frame[8],frame[9],frame[10],frame[11],frame[0],frame[1],frame[2],frame[3],frame[4],frame[5]);
        }
        sync_ipx_network(n);
        (void)dosvm_ne2000_receive(&n->ne, frame, (unsigned)bytes); kpreempt_point();
    }
}
int dosvm_network_dispatch(struct dosvm *v, struct v86_frame *f)
{
    struct dosvm_network *n = network(v); if (!n) return 0;
    n->dispatch_frame = f; int result = dosvm_ipx_dispatch(&n->ipx); n->dispatch_frame = 0;
    return result < 0 ? 0 : result; /* Bad ESR remains local, never kills the host. */
}
int dosvm_network_interrupt(struct dosvm *v, struct v86_frame *f, uint8_t vector)
{
    struct dosvm_network *n = network(v); if (!n) return -ENOSYS;
    if (vector == 0xfc) {
        if (!n->active || n->active_call.generation != n->key.generation || f->tf.cs != 0xf000 ||
            f->tf.eip != DOSVM_IPX_RETURN + 2) return -V86_EPERM;
        if (n->callback_pm) {
            if (v->frame_pm || v->dpmi.depth != n->callback_depth ||
                f->tf.user_ss != n->callback_ss || (uint16_t)f->tf.user_esp != n->callback_sp)
                return -V86_EPERM;
            int e = dpmi_v86_return(v, f);
            if (!e) { n->active = false; n->callback_pm = false; }
            return e;
        }
        if (f->tf.user_ss != n->saved.tf.user_ss || f->tf.user_esp != n->saved.tf.user_esp)
            return -V86_EPERM;
        dosvm_context_restore(v, f, &n->saved); n->active = false; v->monitor.state = V86_RUNNING; return 0;
    }
    struct dosvm_ipx_regs r = {(uint16_t)f->tf.eax,(uint16_t)f->tf.ebx,(uint16_t)f->tf.ecx,
        (uint16_t)f->tf.edx,(uint16_t)f->tf.esi,(uint16_t)f->tf.edi,(uint16_t)f->es};
    n->ipx.psp = v->files ? v->files->selected :
        v->dpmi.clients ? v->dpmi.client[v->dpmi.clients - 1].psp : 0;
    sync_ipx_network(n);
    if (!dosvm_ipx_interrupt(&n->ipx, vector, &r)) return -ENOSYS;
    f->tf.eax = (f->tf.eax & 0xffff0000u) | r.ax;
    f->tf.ecx = (f->tf.ecx & 0xffff0000u) | r.cx;
    f->tf.edx = (f->tf.edx & 0xffff0000u) | r.dx;
    f->tf.edi = (f->tf.edi & 0xffff0000u) | r.di; f->es = r.es;
    return 0;
}
void dosvm_network_process_exit(struct dosvm *v, uint16_t psp)
{
    struct dosvm_network *n = network(v);
    if (n) dosvm_ipx_process_exit(&n->ipx, psp);
}
