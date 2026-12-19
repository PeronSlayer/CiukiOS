/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus round 2: the port's side of pccard_client.h (docs/design/
 * pccard-cardbus.md 9). Every operation is the unchanged Linux v6.12
 * function on the bound struct pcmcia_device; this file only registers the
 * client's driver with ds.c and carries the driver-visible fields between
 * the client's struct pcmcia_device and the port's (struct pcc_state). */
#include <ciuki/abi.h>                   /* first, as pccard.c: CIUKI_PCCARD_FUNCTIONS */
#include "pcmcia_linux.h"
#include <pcmcia/ss.h>
#include <pcmcia/cistpl.h>
#include <pcmcia/cisreg.h>
#include <pcmcia/ds.h>
#include "../../../../third_party/linux-pcmcia-6.12/drivers/pcmcia/cs_internal.h"
#include "pccard_client.h"

_Static_assert(sizeof(struct pcmcia_device_id) == PCC_DEVICE_ID_SIZE &&
               offsetof(struct pcmcia_device_id, prod_id) == offsetof(struct pcc_device_id_layout, prod_id) &&
               offsetof(struct pcmcia_device_id, cisfile) == offsetof(struct pcc_device_id_layout, cisfile),
               "pcmcia_device_id layout");
_Static_assert(PCMCIA_NUM_RESOURCES == PCC_RESOURCES, "PCMCIA_NUM_RESOURCES");

struct client_driver { struct pcmcia_driver drv; struct pcc_driver *client; };
struct pcc_dev {
    struct pcmcia_device *p;
    struct client_driver *driver;
    void *client;
    uint32_t generation, references, calls;
    bool live,removing;
    bool irq_masked;
    struct socket_gate *gate;
    /* pcc_configure_owned's register bytes (COR, CCSR, PRR, SCR), written
     * again after ds.c requests the configuration again (resume, reset). */
    uint8_t values[4];
    bool explicit_config;
    /* The function held its configuration when ds.c suspended it (standby
     * or a Card Services reset). pcmcia_dev_resume requests one for every
     * bound function; a function that held none gets it released again. */
    bool locked_before;
    bool pm_suspended;   /* the client's suspend ran and succeeded in this stage (review r1 finding 1) */
};
static uint32_t insertion_generation;
/* steering_off: ModifyConfiguration turned IRQ steering off (until the
 * socket's last configuration is released); resetter: the thread running
 * a Card Services reset, whose suspend/resume of the functions is no
 * standby (another thread's suspend of the same socket is). */
struct socket_gate { struct socket_gate *next;struct pcmcia_socket *socket;unsigned users,masked;bool steering_off;void *resetter; };
static struct socket_gate *socket_gates;
/* pccard.c's standby stage runs (pcc_power_transition): no Card Services
 * reset starts, and the stage waits for one that runs. */
static bool power_transition;
static char anonymous_thread;
static void *self_thread(void) { void *t=pcp_self();return t?t:&anonymous_thread; }
struct pcc_tuple {
    struct pcc_dev *dev;
    uint32_t generation;
    tuple_t tuple;
    bool started, ended;
};

static struct client_driver *client_of(struct pcmcia_device *p)
{ return p->dev.driver ? container_of(to_pcmcia_drv(p->dev.driver), struct client_driver, drv) : 0; }

/* P -> state: everything a driver may read. */
static void to_state(const struct pcmcia_device *p, struct pcc_state *s)
{
    for (unsigned i = 0; i < PCC_RESOURCES; i++) {
        const struct resource *r = p->resource[i];
        s->resource[i] = r ? (struct pcc_resource){ (uint32_t)r->start, (uint32_t)r->end, (uint32_t)r->flags }
                           : (struct pcc_resource){ 0, 0, 0 };
    }
    s->card_addr = (uint32_t)p->card_addr; s->irq = p->irq; s->vpp = p->vpp;
    s->vcc = p->socket->socket.Vcc;
    s->config_flags = p->config_flags; s->config_base = p->config_base; s->config_index = p->config_index;
    s->config_regs = p->config_regs; s->io_lines = p->io_lines;
    s->func_id = p->func_id; s->manf_id = p->manf_id; s->card_id = p->card_id;
    s->func = p->func; s->device_no = p->device_no;
    s->socket = p->socket->sock;s->functions=p->socket->functions;
    s->has_manf_id = p->has_manf_id; s->has_card_id = p->has_card_id; s->has_func_id = p->has_func_id;
    s->suspended = p->suspended;
    for (unsigned i = 0; i < 4; i++) s->prod_id[i] = p->prod_id[i];
    s->devname = p->devname;
}
/* state -> P: the fields drivers set before a request (Linux drivers write
 * link->resource[n]->start/end/flags, config_flags, config_index,
 * config_regs, io_lines, vpp, card_addr). A resource already in the tree is
 * never rewritten (no driver changes a requested resource). */
static void from_state(struct pcmcia_device *p, const struct pcc_state *s)
{
    for (unsigned i = 0; i < PCC_RESOURCES; i++) {
        struct resource *r = p->resource[i];
        const struct pcc_resource *c = &s->resource[i];
        /* request_window stores win->res in parent even when its optional
         * request_resource cannot link this view under the root. The
         * donor's release can then leave that cookie after freeing it.
         * Assignment is authoritative in WIN_FLAGS_REQ, not that pointer.
         * Never dereference a released cookie or block reconfiguration on
         * it; conversely a failed-but-retained window may have NO parent. */
        if(r && i>=2 && !(r->flags&WIN_FLAGS_REQ)) r->parent=0;
        if (!r || (r->start == c->start && r->end == c->end && r->flags == c->flags)) continue;
        if (r->parent || (i>=2 && (r->flags&WIN_FLAGS_REQ))) { dev_warn(&p->dev, "pccard client: resource %u changed while assigned\n", i); continue; }
        r->start = c->start; r->end = c->end; r->flags = c->flags;
    }
    p->card_addr = s->card_addr;
    p->vpp = s->vpp; p->config_flags = s->config_flags; p->config_index = s->config_index;
    p->config_regs = s->config_regs; p->io_lines = s->io_lines;
}

/* ------------------------------------------------ the driver's callbacks */
static int client_probe(struct pcmcia_device *p)
{
    struct client_driver *c = client_of(p);
    if (!c) return -ENODEV;
    struct pcc_dev *d = kzalloc(sizeof(*d), GFP_KERNEL);
    if (!d) return -ENOMEM;
    unsigned long flags;
    local_irq_save(flags);
    if (insertion_generation == UINT32_MAX) {
        local_irq_restore(flags);
        kfree(d);
        return -ENOSPC;
    }
    d->generation = ++insertion_generation;
    d->references = 1;
    d->live = true;
    d->p=p;
    get_device(&p->dev);
    local_irq_restore(flags);
    struct socket_gate *gate=socket_gates;
    while(gate && gate->socket!=p->socket) gate=gate->next;
    if(!gate) {
        gate=kzalloc(sizeof(*gate),GFP_KERNEL);
        if(!gate) { d->live=false;pcc_release(d);return -ENOMEM; }
        gate->socket=p->socket;gate->next=socket_gates;socket_gates=gate;
    }
    gate->users++;d->gate=gate;
    d->p = p; d->driver = c; p->priv = d;
    struct pcc_state s;
    to_state(p, &s);
    int e = c->client->probe(d, &s);
    if (e) { p->priv = 0; d->live = false; d->driver = 0; d->client = 0; pcc_release(d); }
    return e;
}
static void client_remove(struct pcmcia_device *p)
{
    struct pcc_dev *d = p->priv;
    if (!d) return;
    unsigned long flags;local_irq_save(flags);
    d->live = false; /* queued work can no longer acquire this insertion */
    d->removing = true;
    local_irq_restore(flags);
    while(d->calls) msleep(1); /* no socket mutex is held by ds.c here */
    d->driver->client->remove(d);
    if(d->irq_masked && d->gate && d->gate->masked) { d->gate->masked--;d->irq_masked=false; }
    d->removing = false; /* close cleanup before waiting for its last call */
    while(d->calls) msleep(1);
    p->priv = 0;
    d->driver = 0;
    d->client = 0;
    pcc_release(d);
}
static bool resetting(const struct pcc_dev *d)
{
    unsigned long flags;local_irq_save(flags);
    bool r=d->gate && d->gate->resetter==self_thread();
    local_irq_restore(flags);return r;
}
static int client_suspend(struct pcmcia_device *p)
{
    struct pcc_dev *d = p->priv;
    if (d) d->locked_before = p->_locked;   /* ds.c releases it after this */
    if (d && resetting(d)) return 0;  /* ds.c still releases the configuration */
    int e = d && d->driver->client->suspend ? d->driver->client->suspend(d) : 0;
    if (d) d->pm_suspended = !e;
    return e;
}
static int client_resume(struct pcmcia_device *p)
{
    struct pcc_dev *d = p->priv;
    if (d && resetting(d)) return 0;  /* ds.c still requests the configuration */
    return d && d->driver->client->resume ? d->driver->client->resume(d) : 0;
}

int pcc_driver_register(struct pcc_driver *client)
{
    if (!client || !client->name || !client->id_table || !client->probe || !client->remove) return -EINVAL;
    struct client_driver *c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (!c) return -ENOMEM;
    c->client = client;
    c->drv.name = client->name;
    c->drv.id_table = client->id_table;
    c->drv.probe = client_probe;
    c->drv.remove = client_remove;
    c->drv.suspend = client_suspend;
    c->drv.resume = client_resume;
    client->port = c;
    int e = pcmcia_register_driver(&c->drv);
    if (e) { client->port = 0; kfree(c); }
    return e;
}
void pcc_driver_unregister(struct pcc_driver *client)
{
    struct client_driver *c = client ? client->port : 0;
    if (!c) return;
    pcmcia_unregister_driver(&c->drv);
    client->port = 0;
    kfree(c);
}
struct pcc_driver *pcc_driver_of(struct pcc_dev *d) { return d && d->driver ? d->driver->client : 0; }
void *pcc_client(struct pcc_dev *d) { return d ? d->client : 0; }
void pcc_set_client(struct pcc_dev *d, void *client) { if (d) d->client = client; }
const char *pcc_name(struct pcc_dev *d) { return d ? dev_name(&d->p->dev) : ""; }

uint32_t pcc_generation(struct pcc_dev *d) { return d ? d->generation : 0; }
unsigned pcc_socket_count(void)
{
    unsigned count = 0;
    struct pcmcia_socket *s;
    down_read(&pcmcia_socket_list_rwsem);
    list_for_each_entry(s,&pcmcia_socket_list,socket_list) count++;
    up_read(&pcmcia_socket_list_rwsem);
    return count;
}
bool pcc_owned(struct pcc_dev *d, uint32_t generation)
{
    /* On this UP kernel, don't let remove + reinsertion run between the
     * bound-record check and the socket's two presence checks. A retained
     * old P still points at that socket after its replacement arrives. */
    unsigned long flags;
    local_irq_save(flags);
    bool ok = d && generation && d->generation == generation && d->live &&
              pcc_dev_present(d) && pcc_card_detect(d);
    local_irq_restore(flags);
    return ok;
}
bool pcc_retain(struct pcc_dev *d, uint32_t generation)
{
    unsigned long flags;
    local_irq_save(flags);
    bool ok = pcc_owned(d, generation) && d->references != UINT32_MAX;
    if (ok) d->references++;
    local_irq_restore(flags);
    return ok;
}
void pcc_release(struct pcc_dev *d)
{
    if (!d) return;
    unsigned long flags;
    local_irq_save(flags);
    bool last = d->references && !--d->references;
    local_irq_restore(flags);
    if (last) {
        struct socket_gate *g=d->gate;
        if(g && !--g->users) {
            struct socket_gate **at=&socket_gates;while(*at && *at!=g) at=&(*at)->next;
            if(*at) *at=g->next;
            kfree(g);
        }
        put_device(&d->p->dev); kfree(d);
    }
}
int pcc_snapshot(struct pcc_dev *d, uint32_t generation, struct pcc_state *out)
{
    if (!out) return -EINVAL;
    if (!pcc_owned(d, generation)) return -ENODEV;
    struct pcc_state state = {0};
    to_state(d->p, &state);
    if (!pcc_owned(d, generation)) return -ENODEV;
    *out = state;
    return 0;
}
int pcc_cleanup_snapshot(struct pcc_dev *d,uint32_t generation,struct pcc_state *out)
{
    if(!out) return -EINVAL;
    if(!d || !generation || d->generation!=generation || !d->driver || (!d->live && !d->removing)) return -ENODEV;
    to_state(d->p,out);return 0;
}
static bool call_begin(struct pcc_dev *d,uint32_t generation,bool cleanup)
{
    unsigned long flags;local_irq_save(flags);
    bool ok=d && d->generation==generation && generation && d->driver && d->calls!=UINT32_MAX &&
        (cleanup?(d->live || d->removing):pcc_owned(d,generation));
    if(ok) d->calls++;
    local_irq_restore(flags);return ok;
}
static void call_end(struct pcc_dev *d)
{ unsigned long flags;local_irq_save(flags);d->calls--;local_irq_restore(flags); }
extern unsigned pcc_attribute_window(struct pcmcia_socket *,bool,u_int,void *,u_int);
unsigned pcc_attribute_transfer(struct pcc_dev *d,uint32_t generation,bool write,
                                 uint32_t offset,void *buffer,unsigned bytes)
{
    if(!buffer || !bytes || !call_begin(d,generation,false)) return 0;
    struct pcmcia_socket *socket=d->p->socket;
    mutex_lock(&socket->ops_mutex);
    unsigned done=pcc_owned(d,generation)?pcc_attribute_window(socket,write,offset,buffer,bytes):0;
    mutex_unlock(&socket->ops_mutex);
    call_end(d);return done;
}
int pcc_tuple_open(struct pcc_dev *d, uint32_t generation, uint8_t code,
                   unsigned attributes, struct pcc_tuple **out)
{
    if (!out || (attributes & ~(TUPLE_RETURN_LINK | TUPLE_RETURN_COMMON))) return -EINVAL;
    *out = 0;
    if (!pcc_retain(d, generation)) return -ENODEV;
    struct pcc_tuple *t = kzalloc(sizeof(*t), GFP_KERNEL);
    if (!t) { pcc_release(d); return -ENOMEM; }
    if (!pcc_owned(d, generation)) { kfree(t); pcc_release(d); return -ENODEV; }
    t->dev = d; t->generation = generation;
    t->tuple.DesiredTuple = code; t->tuple.Attributes = attributes;
    *out = t;
    return 0;
}
int pcc_tuple_next(struct pcc_tuple *t, uint8_t *code, uint8_t *length)
{
    if (!t || !code || !length) return -EINVAL;
    if (!pcc_owned(t->dev, t->generation)) return -ENODEV;
    if (t->ended) return -ENOSPC;
    struct pcmcia_device *p = t->dev->p;
    tuple_t next = t->tuple;
    int e = t->started ? pccard_get_next_tuple(p->socket, p->func, &next)
                       : pccard_get_first_tuple(p->socket, p->func, &next);
    if (!pcc_owned(t->dev, t->generation)) return -ENODEV;
    if (e) { if (e == -ENOSPC) t->ended = true; return e; }
    t->tuple = next;
    t->started = true;
    *code = t->tuple.TupleCode; *length = t->tuple.TupleLink;
    return 0;
}
int pcc_tuple_clone(struct pcc_tuple *t,uint8_t code,unsigned attributes,struct pcc_tuple **out)
{
    if(!out) return -EINVAL;
    *out = 0;
    if(!t || (attributes & ~(TUPLE_RETURN_LINK | TUPLE_RETURN_COMMON))) return -EINVAL;
    if(!pcc_retain(t->dev,t->generation)) return -ENODEV;
    struct pcc_tuple *copy = kzalloc(sizeof(*copy),GFP_KERNEL);
    if(!copy) { pcc_release(t->dev);return -ENOMEM; }
    *copy = *t;
    copy->tuple.DesiredTuple = code;copy->tuple.Attributes = attributes;
    if(!pcc_owned(copy->dev,copy->generation)) { pcc_tuple_close(copy);return -ENODEV; }
    *out = copy;
    return 0;
}
int pcc_tuple_read(struct pcc_tuple *t, unsigned offset, void *out, size_t capacity,
                   size_t *copied, size_t *length)
{
    if (!t || !copied || !length || (capacity && !out)) return -EINVAL;
    *copied = *length = 0;
    if (!pcc_owned(t->dev, t->generation)) return -ENODEV;
    if (!t->started || t->ended || offset > t->tuple.TupleLink) return -EINVAL;
    /* A CIS tuple carries at most 255 bytes; never narrow the caller's
     * capacity into TupleDataMax before bounding it. */
    size_t n = t->tuple.TupleLink - offset;
    if (n > capacity) n = capacity;
    uint8_t data[255];
    tuple_t next = t->tuple;
    next.TupleOffset = (uint8_t)offset;
    next.TupleDataMax = (uint8_t)n;
    next.TupleData = data;
    int e = pccard_get_tuple_data(t->dev->p->socket, &next);
    if (!pcc_owned(t->dev, t->generation)) return -ENODEV;
    if (e) return e;
    if (n) memcpy(out, data, n);
    *copied = n; *length = t->tuple.TupleLink;
    return 0;
}
void pcc_tuple_close(struct pcc_tuple *t)
{
    if (t) { pcc_release(t->dev); kfree(t); }
}

/* ------------------------------- Windows 98's device-ID inputs (part 18) */
/* CONFIGMG_Get_CRC_CheckSum, CONFIGMG service 0x31: the two 16-entry tables
 * found byte for byte in the Windows 95 and 98SE DDK debug CONFIGMG.VXD and
 * in DTPL.EXE 6.02.26. HI[15] is 0x4600 there, not CRC-16/ARC's 0x4400. */
static const uint16_t crc_lo[16] = {
    0x0000, 0xC0C1, 0xC181, 0x0140, 0xC301, 0x03C0, 0x0280, 0xC241,
    0xC601, 0x06C0, 0x0780, 0xC741, 0x0500, 0xC5C1, 0xC481, 0x0440 };
static const uint16_t crc_hi[16] = {
    0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
    0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4600 };
uint16_t pcc_windows_crc16(uint16_t crc, const void *data, size_t bytes)
{
    const uint8_t *p = data;
    while (bytes--) {
        unsigned t = (crc ^ *p++) & 0xffu;
        crc = (uint16_t)((crc >> 8) ^ crc_lo[t & 15u] ^ crc_hi[t >> 4]);
    }
    return crc;
}
unsigned pcc_windows_tuple_bytes(uint8_t code, const uint8_t *data, unsigned length, bool attribute,
                                 uint32_t start, uint32_t base)
{
    if (length > 128) length = 128;
    if (attribute && start <= base && base < start + 2u * length) length = (base - start) / 2u;
    if (code == CISTPL_VERS_1) {
        unsigned at = 2;
        for (unsigned k = 0; k < 2; k++) while (at < length) if (!data[at++]) break;
        if (at < length) length = at;
    }
    return length;
}
/* cistpl.c's private struct tuple_flags (v6.12, lines 434-439): space bit 0
 * is IS_ATTR, the memory of the current tuple. */
struct windows_tuple_flags { u_int link_space:4; u_int has_link:1; u_int mfc_fn:3; u_int space:4; };
_Static_assert(sizeof(struct windows_tuple_flags) == sizeof(((tuple_t *)0)->Flags), "tuple_t Flags");
#define WINDOWS_TUPLES 512u     /* bound on one walk; a CIS link may loop */
static int windows_tuple(struct pcmcia_socket *s, tuple_t *t, bool first, uint8_t code)
{
    if (!first) return pccard_get_next_tuple(s, 0, t);
    memset(t, 0, sizeof(*t));
    t->DesiredTuple = code; t->Attributes = TUPLE_RETURN_COMMON;
    return pccard_get_first_tuple(s, 0, t);
}
/* PCCARD's GetTupleData into a 128-byte buffer: n = min(128, link). */
static int windows_body(struct pcmcia_socket *s, tuple_t *t, uint8_t data[129], unsigned *length)
{
    memset(data, 0, 129);
    t->TupleOffset = 0; t->TupleDataMax = 128; t->TupleData = data;
    int e = pccard_get_tuple_data(s, t);
    *length = e ? 0 : t->TupleLink < 128 ? t->TupleLink : 128;
    return e;
}
int pcc_windows_cis(struct pcc_dev *d, uint32_t generation, struct pcc_windows_cis *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!call_begin(d, generation, false)) return -ENODEV;
    struct pcmcia_socket *s = d->p->socket;
    uint8_t data[129]; unsigned length; tuple_t t;
    /* _GetCRC first reads R, the configuration registers' attribute
     * address, from the walk's first CISTPL_CONFIG (_read_conf: at least
     * four bytes, TPCC_RADR little-endian, (TPCC_SZ & 3) + 1 bytes). */
    uint32_t base = 0;
    if (!windows_tuple(s, &t, true, CISTPL_CONFIG) && !windows_body(s, &t, data, &length) && length >= 4)
        for (unsigned i = 0; i <= (data[0] & 3u); i++) base |= (uint32_t)data[2 + i] << (8 * i);
    /* _CreateDeviceID: the first CISTPL_VERS_1, data[length] = 0. */
    if (!windows_tuple(s, &t, true, CISTPL_VERS_1) && !windows_body(s, &t, data, &length)) {
        memcpy(out->vers1, data, length); out->vers1[length] = 0;
        out->vers1_length = (uint8_t)length; out->has_vers1 = true;
    }
    uint16_t crc = 0;
    bool first = true;
    for (unsigned i = 0; i < WINDOWS_TUPLES && !windows_tuple(s, &t, first, RETURN_FIRST_TUPLE); i++, first = false) {
        const uint8_t code = t.TupleCode;
        if (code != CISTPL_DEVICE && code != CISTPL_VERS_1 && code != CISTPL_CONFIG &&
            code != CISTPL_CFTABLE_ENTRY && code != CISTPL_MANFID) continue;
        if (windows_body(s, &t, data, &length)) break;
        struct windows_tuple_flags f; memcpy(&f, &t.Flags, sizeof(f));
        /* CISOffset is the data's offset in the walker's units; attribute
         * memory holds CIS bytes at even addresses (read_cis_mem addr*2),
         * so the data starts at 2*CISOffset, PCCARD's CISOffset+4. */
        crc = pcc_windows_crc16(crc, data, pcc_windows_tuple_bytes(code, data, length, f.space & 1u, 2u * t.CISOffset, base));
    }
    out->crc = crc;
    const bool owned = pcc_owned(d, generation);
    call_end(d);
    return owned ? 0 : -ENODEV;
}

/* ------------------------------------------------- the Linux functions */
struct loop { struct pcc_state *s; int (*check)(struct pcc_state *, void *); void *data; };
static int loop_check(struct pcmcia_device *p, void *priv)
{
    struct loop *l = priv;
    to_state(p, l->s);
    int e = l->check(l->s, l->data);
    from_state(p, l->s);
    return e;
}
int pcc_resource_lease(struct pcc_dev *d,uint32_t generation,unsigned index,int *claim,uint32_t *claim_generation)
{
    if(!d || !generation || d->generation!=generation || !d->driver ||
       (!d->live && !d->removing) || index>=PCC_RESOURCES) return -ENODEV;
    struct resource *r=d->p->resource[index];
    if(!r || !r->parent) return -ENODEV;
    while(r && !r->pcl_claimed) r=r->parent;
    return r && pcp_space_lease(r->pcl_claim,claim,claim_generation)?0:-ENODEV;
}
bool pcc_irq_gate(struct pcc_dev *d,uint32_t generation,bool masked)
{
    if(!d || !generation || d->generation!=generation || !d->gate || (!d->live && !d->removing)) return false;
    struct pcmcia_socket *s=d->p->socket;
    unsigned long flags;local_irq_save(flags);
    struct socket_gate *g=d->gate;
    if(!masked && !pcc_owned(d,generation)) { local_irq_restore(flags);return false; }
    unsigned count=g->masked+(masked && !d->irq_masked?1u:0u)-(!masked && d->irq_masked?1u:0u);
    socket_state_t state=s->socket;state.io_irq=count || g->steering_off?0:s->pcmcia_irq;
    bool ok=s->ops && s->ops->set_socket && !s->ops->set_socket(s,&state);
    if(ok) { g->masked=count;d->irq_masked=masked; }
    local_irq_restore(flags);return ok;
}
int pcc_loop_config(struct pcc_dev *d, struct pcc_state *s, int (*check)(struct pcc_state *, void *), void *data)
{
    struct loop l = { s, check, data };
    from_state(d->p, s);
    int e = pcmcia_loop_config(d->p, loop_check, &l);
    to_state(d->p, s);
    return e;
}
int pcc_loop_config_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,int (*check)(struct pcc_state *,void *),void *data)
{
    if(!s || !check || !call_begin(d,generation,false)) return -ENODEV;
    int e=pcc_loop_config(d,s,check,data);call_end(d);return e;
}
#define CALL(expr) do { from_state(d->p, s); int e_ = (expr); to_state(d->p, s); return e_; } while (0)
int pcc_request_io(struct pcc_dev *d, struct pcc_state *s) { CALL(pcmcia_request_io(d->p)); }
/* The donor keeps release_io static. Its wrapper exposes precisely that
 * function, without duplicating or modifying the donor implementation. */
extern void pcl_client_release_io(struct pcmcia_device *);
int pcc_release_io(struct pcc_dev *d,uint32_t generation,struct pcc_state *s)
{
    if(!s) return -EINVAL;
    if(!call_begin(d,generation,true)) return -ENODEV;
    int e=d->p->_locked?-EBUSY:0;
    if(!e) pcl_client_release_io(d->p);
    to_state(d->p,s);call_end(d);return e;
}
int pcc_release_configuration(struct pcc_dev *d,uint32_t generation,struct pcc_state *s)
{
    if(!s) return -EINVAL;
    if(!call_begin(d,generation,true)) return -ENODEV;
    struct pcmcia_device *p=d->p;struct pcmcia_socket *socket=p->socket;
    int e=0;
    /* The donor ignores controller return codes in release_configuration.
     * Program its exact disable operations before changing any allocation
     * state; an error must retain the configuration and its claims. No wait
     * occurs between this bracket and the donor's state update on this UP
     * port. The repeated successful disable operations are idempotent. */
    mutex_lock(&socket->ops_mutex);
    if(p->_locked && socket->lock_count==1) {
        socket_state_t next=socket->socket;
        next.flags=SS_OUTPUT_ENA;next.Vpp=0;next.io_irq=0;
        e=socket->ops->set_socket(socket,&next);
    }
    if(!e && (p->function_config->state&CONFIG_LOCKED) && (p->function_config->state&CONFIG_IO_REQ)) {
        for(unsigned i=0;i<MAX_IO_WIN && !e;i++) if(socket->io[i].res && socket->io[i].Config==1) {
            pccard_io_map io={0,0,0,0,1};io.map=i;
            e=socket->ops->set_io_map(socket,&io);
        }
    }
    mutex_unlock(&socket->ops_mutex);
    if(!e) e=pcmcia_release_configuration(p);
    if(!e) {
        unsigned long flags;local_irq_save(flags);
        d->explicit_config=false;
        if(!socket->lock_count && d->gate) d->gate->steering_off=false;
        local_irq_restore(flags);
    }
    to_state(p,s);call_end(d);return e;
}
int pcc_request_io_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s)
{
    if(!s) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    int e=pcc_request_io(d,s);call_end(d);return e;
}
int pcc_enable_device_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s)
{
    if(!s) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    int e=pcc_enable_device(d,s);call_end(d);return e;
}
int pcc_configure_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,const uint8_t values[4])
{
    if(!s || !values) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    int e=pcc_enable_device(d,s);
    bool enabled=!e;
    /* enable_device supplies socket power, routes and I/O maps. Preserve
     * the original client's complete requested register bytes; the Linux
     * NIC defaults (zero CCSR/PRR/SCR, computed COR) are not this ABI. */
    static const unsigned offsets[4]={CISREG_COR,CISREG_CCSR,CISREG_PRR,CISREG_SCR};
    if(!e) for(unsigned i=0;i<4;i++) if(s->config_regs&(1u<<i)) {
        e=pcmcia_write_config_byte(d->p,(off_t)offsets[i],values[i]);
        if(e) break;
    }
    if(e && enabled) (void)pcmcia_release_configuration(d->p);
    if(!e) { memcpy(d->values,values,4);d->explicit_config=true; }
    to_state(d->p,s);call_end(d);return e;
}
int pcc_enable_device(struct pcc_dev *d, struct pcc_state *s) { CALL(pcmcia_enable_device(d->p)); }
void pcc_disable_device(struct pcc_dev *d, struct pcc_state *s)
{
    from_state(d->p, s);
    pcmcia_disable_device(d->p);
    to_state(d->p, s);
}
int pcc_request_window(struct pcc_dev *d, struct pcc_state *s, unsigned resource, unsigned speed)
{
    if (resource >= PCC_RESOURCES) return -EINVAL;
    CALL(pcmcia_request_window(d->p, d->p->resource[resource], speed));
}
int pcc_map_mem_page(struct pcc_dev *d, struct pcc_state *s, unsigned resource, unsigned offset)
{
    if (resource >= PCC_RESOURCES) return -EINVAL;
    CALL(pcmcia_map_mem_page(d->p, d->p->resource[resource], offset));
}
int pcc_release_window(struct pcc_dev *d, struct pcc_state *s, unsigned resource)
{
    if (resource >= PCC_RESOURCES) return -EINVAL;
    CALL(pcmcia_release_window(d->p, d->p->resource[resource]));
}
extern int pcl_client_request_window(struct pcmcia_device *,struct resource *,unsigned);
extern int pcl_client_release_window(struct pcmcia_device *,struct resource *);
int pcc_request_window_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,unsigned resource,unsigned speed)
{
    if(!s || resource<2 || resource>=PCC_RESOURCES) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    from_state(d->p,s);
    int e=pcl_client_request_window(d->p,d->p->resource[resource],speed);
    to_state(d->p,s);call_end(d);return e;
}
int pcc_release_window_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,unsigned resource)
{
    if(!s || resource<2 || resource>=PCC_RESOURCES) return -EINVAL;
    if(!call_begin(d,generation,true)) return -ENODEV;
    int e=pcl_client_release_window(d->p,d->p->resource[resource]);
    to_state(d->p,s);call_end(d);return e;
}
int pcc_map_mem_page_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,unsigned resource,unsigned offset)
{
    if(!s || resource<2 || resource>=PCC_RESOURCES) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    int e=pcmcia_map_mem_page(d->p,d->p->resource[resource],offset);
    to_state(d->p,s);call_end(d);return e;
}
int pcc_modify_window_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,unsigned resource,unsigned flags,unsigned speed)
{
    if(!s || resource<2 || resource>=PCC_RESOURCES || (flags&~WIN_FLAGS_MAP)) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    struct pcmcia_socket *socket=d->p->socket;
    struct resource *r=d->p->resource[resource];
    unsigned w=((r->flags&WIN_FLAGS_REQ)>>2)-1;int e=-EINVAL;
    mutex_lock(&socket->ops_mutex);
    if(w<MAX_WIN && (d->p->_win&CLIENT_WIN_REQ(w))) {
        pccard_mem_map next=socket->win[w];next.flags=flags;next.speed=speed;
        e=socket->ops->set_mem_map(socket,&next);
        if(!e) { socket->win[w]=next;r->flags=(r->flags&~WIN_FLAGS_MAP)|flags; }
    }
    mutex_unlock(&socket->ops_mutex);
    to_state(d->p,s);call_end(d);return e;
}
int pcc_read_config_byte(struct pcc_dev *d, struct pcc_state *s, unsigned where, uint8_t *v)
{ CALL(pcmcia_read_config_byte(d->p, (off_t)where, v)); }
int pcc_write_config_byte(struct pcc_dev *d, struct pcc_state *s, unsigned where, uint8_t v)
{ CALL(pcmcia_write_config_byte(d->p, (off_t)where, v)); }
#undef CALL
size_t pcc_get_tuple(struct pcc_dev *d, uint8_t code, uint8_t *out, size_t max)
{
    u8 *buf = 0;
    size_t n = pcmcia_get_tuple(d->p, code, &buf);
    if (!buf) return 0;
    if (out) memcpy(out, buf, n < max ? n : max);
    kfree(buf);
    return n < max ? n : max;
}
bool pcc_dev_present(struct pcc_dev *d)
{
    return pcmcia_dev_present(d->p) != 0;
}
bool pcc_card_detect(struct pcc_dev *d)
{
    struct pcmcia_socket *s = d->p->socket;
    unsigned int status = 0;
    if (!s->ops || !s->ops->get_status || s->ops->get_status(s, &status)) return pcmcia_dev_present(d->p) != 0;
    return (status & SS_DETECT) != 0;
}
uint32_t pcc_port_read(unsigned port, unsigned width) { return pcp_port_read(port, width); }
void pcc_port_write(unsigned port, unsigned width, uint32_t value) { pcp_port_write(port, width, value); }
uint64_t pcc_now_ms(void) { return pcp_now_us() / 1000; }
void pcc_sleep_ms(unsigned ms) { pcp_msleep(ms); }
void pcc_delay_us(unsigned us) { pcp_udelay(us); }
void *pcc_ioremap(uint32_t phys, uint32_t bytes) { return ioremap(phys, bytes); }
void pcc_iounmap(void *virt) { iounmap(virt); }
int pcc_irq_attach(struct pcc_dev *d, bool (*handler)(unsigned, void *), void *cookie, const char *owner)
{
    if (!d->p->irq) return -EINVAL;
    return pcp_irq_attach(d->p->irq, handler, cookie, owner, true);
}
void pcc_irq_detach(struct pcc_dev *d, void *cookie) { if (d->p->irq) pcp_irq_detach(d->p->irq, cookie); }

/* ------------------------------------------- fx-ndis round 2: Card Services */
/* A gated (or unsteered) line stays off whenever this file programs the
 * socket. pcc_irq_gate programs a copy; s->socket keeps the routed line. */
static bool gate_applied(struct pcmcia_socket *s,struct socket_gate *g)
{
    unsigned long flags;local_irq_save(flags);
    bool ok=true;
    if(g && (g->masked || g->steering_off) && s->socket.io_irq) {
        socket_state_t state=s->socket;state.io_irq=0;
        ok=s->ops && s->ops->set_socket && !s->ops->set_socket(s,&state);
    }
    local_irq_restore(flags);return ok;
}
static bool client_bound(struct pcmcia_device *p)
{ return p->dev.driver && to_pcmcia_drv(p->dev.driver)->probe==client_probe; }
/* After ds.c's pcmcia_enable_device requested the configuration again:
 * the explicit register bytes of pcc_configure_owned, then the gate. */
static int restore_configuration(struct pcmcia_device *p)
{
    if(!client_bound(p)) return 0;
    struct pcc_dev *d=p->priv;
    if(!d || !d->live || !p->_locked) return 0;
    /* Never configured before the suspend: ds.c's request is not the
     * client's (pcmcia_dev_resume enables every bound function). */
    if(!d->locked_before) return pcmcia_release_configuration(p);
    static const unsigned offsets[4]={CISREG_COR,CISREG_CCSR,CISREG_PRR,CISREG_SCR};
    int e=0;
    if(d->explicit_config) for(unsigned i=0;i<4 && !e;i++)
        if(p->config_regs&(1u<<i)) e=pcmcia_write_config_byte(p,(off_t)offsets[i],d->values[i]);
    if(!gate_applied(p->socket,d->gate) && !e) e=-EIO;
    if(e) dev_warn(&p->dev,"pccard client: configuration not restored (%d)\n",e);
    return e;
}
/* pccard.c's dpm_resume stage, after each function's pcmcia_dev_resume. */
void pcc_client_resumed(struct pcmcia_device *p)
{
    if(!client_bound(p) || p->suspended) return;
    struct pcc_dev *d=p->priv;
    if(!d || !d->live || !d->pm_suspended) return;   /* not suspended by this stage, or refused */
    d->pm_suspended=false;
    (void)restore_configuration(p);
    if(d->driver && d->driver->client->resumed) d->driver->client->resumed(d);
}
static void restore_socket(struct pcmcia_socket *s)
{
    struct pcmcia_device *list[CIUKI_PCCARD_FUNCTIONS*2],*p;unsigned n=0;
    mutex_lock(&s->ops_mutex);
    list_for_each_entry(p,&s->devices_list,socket_device_list) if(n<ARRAY_SIZE(list)) list[n++]=p;
    mutex_unlock(&s->ops_mutex);
    for(unsigned i=0;i<n;i++) if(!list[i]->suspended) (void)restore_configuration(list[i]);
}
/* pcmcia_access_config's read with the part-16 raw attribute window as its
 * accessor: v6.12 pcmcia_read_cis_mem refuses compacted addresses above
 * CISTPL_MAX_CIS_SIZE (0x200, a CIS parser bound), so a configuration
 * register above attribute byte 0x400 (KTI PE520: base 0xFD0) would read as
 * FFh. Its write side has no such bound and stays the donor's
 * pcmcia_write_config_byte. Caller: ops_mutex held, configuration locked. */
static bool config_read_locked(struct pcmcia_device *p,unsigned where,u_char *value)
{ return pcc_attribute_window(p->socket,false,(u_int)((p->config_base+where)>>1),value,1)==1; }
int pcc_status_owned(struct pcc_dev *d,uint32_t generation,uint16_t *card_state,uint16_t *socket_state)
{
    if(!card_state || !socket_state) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    struct pcmcia_device *p=d->p;struct pcmcia_socket *s=p->socket;
    unsigned int val=0;unsigned card=0;int e=0;
    mutex_lock(&s->ops_mutex);
    if(!s->ops || !s->ops->get_status || s->ops->get_status(s,&val)) e=-EIO;
    else if(!(val&SS_DETECT) || !(s->state&SOCKET_PRESENT)) e=-ENODEV;
    else {
        card=PCC_CS_DETECT|(s->socket.Vcc==33?PCC_CS_VCC_33:0u);
        if((p->function_config->state&CONFIG_LOCKED) && (s->socket.flags&SS_IOCARD)) {
            u_char reg=0;
            if(p->config_regs&PRESENT_PIN_REPLACE) {
                if(!config_read_locked(p,CISREG_PRR,&reg)) e=-EIO;
                card|=(reg&PRR_WP_STATUS?PCC_CS_WRITE_PROTECT:0u)|(reg&PRR_READY_STATUS?PCC_CS_READY:0u)|
                    (reg&PRR_BVD2_STATUS?PCC_CS_BATTERY_LOW:0u)|(reg&PRR_BVD1_STATUS?PCC_CS_BATTERY_DEAD:0u);
            } else card|=PCC_CS_READY; /* "No PRR?  Then assume we're always ready" */
            if(p->config_regs&PRESENT_EXT_STATUS) {
                reg=0;
                if(!config_read_locked(p,CISREG_ESR,&reg)) e=-EIO;
                else if(reg&ESR_REQ_ATTN) card|=PCC_CS_REQUEST_ATTENTION;
            }
        } else card|=(val&SS_WRPROT?PCC_CS_WRITE_PROTECT:0u)|(val&SS_BATDEAD?PCC_CS_BATTERY_DEAD:0u)|
                   (val&SS_BATWARN?PCC_CS_BATTERY_LOW:0u)|(val&SS_READY?PCC_CS_READY:0u);
    }
    mutex_unlock(&s->ops_mutex);
    call_end(d);
    if(!e && !pcc_owned(d,generation)) e=-ENODEV;
    if(!e) { *card_state=(uint16_t)card;*socket_state=0; }
    return e;
}
int pcc_vpp_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,unsigned vpp)
{
    if(!s || vpp>255) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    struct pcmcia_device *p=d->p;struct pcmcia_socket *socket=p->socket;int e=0;
    mutex_lock(&socket->ops_mutex);
    if(!(socket->state&SOCKET_PRESENT) || !(p->function_config->state&CONFIG_LOCKED)) e=-EACCES;
    else {
        unsigned long flags;local_irq_save(flags);
        socket_state_t next=socket->socket,hardware;next.Vpp=(u_char)vpp;hardware=next;
        if(d->gate && (d->gate->masked || d->gate->steering_off)) hardware.io_irq=0;
        /* pcmcia_fixup_vpp stores Vpp before set_socket; keep the old
         * value when the controller refuses the new one. */
        if(!socket->ops->set_socket || socket->ops->set_socket(socket,&hardware)) e=-EIO;
        else { socket->socket=next;p->vpp=(u_char)vpp; }
        local_irq_restore(flags);
    }
    mutex_unlock(&socket->ops_mutex);
    to_state(p,s);call_end(d);return e;
}
int pcc_irq_steering_owned(struct pcc_dev *d,uint32_t generation,struct pcc_state *s,bool enable)
{
    if(!s) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    struct pcmcia_device *p=d->p;struct pcmcia_socket *socket=p->socket;int e=0;
    mutex_lock(&socket->ops_mutex);
    if(!(socket->state&SOCKET_PRESENT) || !(p->function_config->state&CONFIG_LOCKED)) e=-EACCES;
    else if(enable && (!socket->pcmcia_irq || !p->irq)) e=-EINVAL;
    else {
        unsigned long flags;local_irq_save(flags);
        socket_state_t next=socket->socket,hardware;
        next.io_irq=enable?socket->pcmcia_irq:0;hardware=next;
        if(d->gate && d->gate->masked) hardware.io_irq=0;
        if(!socket->ops->set_socket || socket->ops->set_socket(socket,&hardware)) e=-EIO;
        else {
            socket->socket=next;
            if(d->gate) d->gate->steering_off=!enable;
            /* ds.c's next pcmcia_enable_device (resume, reset) keeps it */
            if(enable) p->config_flags|=CONF_ENABLE_IRQ;else p->config_flags&=~CONF_ENABLE_IRQ;
        }
        local_irq_restore(flags);
    }
    mutex_unlock(&socket->ops_mutex);
    to_state(p,s);call_end(d);return e;
}
int pcc_config_register_owned(struct pcc_dev *d,uint32_t generation,bool write,unsigned offset,uint8_t *value)
{
    if(!value || offset>255) return -EINVAL;
    if(!call_begin(d,generation,false)) return -ENODEV;
    int e;
    if(write) e=pcmcia_write_config_byte(d->p,(off_t)offset,*value);
    else {
        struct pcmcia_socket *s=d->p->socket;
        mutex_lock(&s->ops_mutex);
        e=!(d->p->function_config->state&CONFIG_LOCKED)?-EACCES:config_read_locked(d->p,offset,value)?0:-EIO;
        mutex_unlock(&s->ops_mutex);
    }
    call_end(d);
    return !e && !pcc_owned(d,generation)?-ENODEV:e;
}
extern int pcl_reset_card_checked(struct pcmcia_socket *,bool (*)(void *),void *,void (*)(struct pcmcia_socket *));
struct reset_check { struct pcc_dev *d;uint32_t generation; };
static bool reset_still(void *context)
{ const struct reset_check *r=context;return pcc_owned(r->d,r->generation); }
int pcc_reset_owned(struct pcc_dev *d,uint32_t generation)
{
    /* A reference keeps the storage; no call is held across skt_mutex,
     * which pccardd holds while client_remove waits for calls to drain. */
    if(!pcc_retain(d,generation)) return -ENODEV;
    struct socket_gate *g=d->gate;
    unsigned long flags;local_irq_save(flags);
    /* -EAGAIN during the standby stage: the reset runs after resume. */
    int e=!g || g->resetter?-EBUSY:power_transition?-EAGAIN:0;
    if(!e) g->resetter=self_thread();
    local_irq_restore(flags);
    if(!e) {
        struct reset_check check={d,generation};
        e=pcl_reset_card_checked(d->p->socket,reset_still,&check,restore_socket);
        local_irq_save(flags);g->resetter=0;local_irq_restore(flags);
    }
    pcc_release(d);return e;
}
/* pccard.c's standby stage: begin before the first function is suspended
 * (waits for a running Card Services reset, bounded by socket_reset), end
 * once the stage is over (resumed, or refused and rolled back). */
void pcc_power_transition(bool begin)
{
    for(;;) {
        unsigned long flags;local_irq_save(flags);
        bool busy=false;
        if(begin) for(struct socket_gate *g=socket_gates;g;g=g->next) if(g->resetter) busy=true;
        if(!busy) power_transition=begin;
        local_irq_restore(flags);
        if(!busy) return;
        msleep(1);
    }
}
