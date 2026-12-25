/* fx-cardbus round 2: the PC Card port's client interface
 * (src/kernel/drivers/pcmcia/pccard_client.h) as a model for the netlinux
 * PC Card units (pccard.c, pcnet_cs.c, 3c589_cs.c): one bound 16-bit
 * function whose CIS offers one configuration entry, a window allocator
 * for the I/O and attribute windows, the card's registers through the
 * register models of the ISA tests, and the card's interrupt member. The
 * port side of this interface runs against the real ds.c in
 * tests/host/pcmcia/drivers_test.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "../../../src/kernel/drivers/pcmcia/pccard_client.h"
struct pcc_dev {
    struct pcc_driver *driver;
    void *client;
    unsigned config_index, io_length, io_lines, irq;
    uint32_t io_base, attr_phys;
    bool present, detect, enabled, io_requested, window, irq_member;
    unsigned enables, disables, windows, pages, tuples, requests;
    bool (*irq_handler)(unsigned, void *);
    void *irq_cookie;
    uint8_t attr[4096];                 /* the host window */
    uint8_t card_attr[0x10000];         /* the card's attribute memory */
    uint8_t tuple88[8];
    unsigned tuple88_len;
};
static struct pcc_dev pc;
static struct pcc_driver *pc_drivers[4];
static unsigned pc_driver_count;
static u32 (*pc_read)(void *, u16, unsigned);
static void (*pc_write)(void *, u16, u32, unsigned);
int pcc_driver_register(struct pcc_driver *d)
{
    T(d && d->name && d->id_table && d->probe && d->remove && pc_driver_count < 4);
    pc_drivers[pc_driver_count++] = d; d->port = d; return 0;
}
void pcc_driver_unregister(struct pcc_driver *d) { d->port = 0; }
struct pcc_driver *pcc_driver_of(struct pcc_dev *d) { return d->driver; }
void *pcc_client(struct pcc_dev *d) { return d->client; }
void pcc_set_client(struct pcc_dev *d, void *c) { d->client = c; }
const char *pcc_name(struct pcc_dev *d) { (void)d; return "0.0"; }
static void pc_state(struct pcc_state *s)
{
    for (unsigned i = 0; i < PCC_RESOURCES; i++) s->resource[i] = (struct pcc_resource){ 0, 0, 0 };
    if (pc.io_requested) s->resource[0] = (struct pcc_resource){ pc.io_base, pc.io_base + pc.io_length - 1, 0x100 };
    if (pc.window) s->resource[2] = (struct pcc_resource){ pc.attr_phys, pc.attr_phys + 0xfff, 0x200 | 0x20 | 0x01 | 0x4 };
}
int pcc_loop_config(struct pcc_dev *d, struct pcc_state *s, int (*check)(struct pcc_state *, void *), void *data)
{
    T(d == &pc && !pc.io_requested);
    s->config_index = pc.config_index;
    s->resource[0] = (struct pcc_resource){ 0, pc.io_length, 0 };
    s->resource[1] = (struct pcc_resource){ 0, 0, 0 };
    s->resource[2] = (struct pcc_resource){ 0, 0, 0 };
    s->io_lines = pc.io_lines;
    return check(s, data) ? -ENODEV : 0;
}
int pcc_request_io(struct pcc_dev *d, struct pcc_state *s)
{
    T(d == &pc);
    pc.requests++;
    uint32_t start = s->resource[0].start ? s->resource[0].start : 0x300;
    if (pc.io_requested || s->resource[0].end != pc.io_length || start != 0x300) return -EBUSY;
    pc.io_requested = true; pc.io_base = start; pc.io_lines = s->io_lines;
    pc_state(s);
    return 0;
}
int pcc_enable_device(struct pcc_dev *d, struct pcc_state *s)
{
    T(d == &pc && pc.io_requested && (s->config_flags & 1) && s->config_index == pc.config_index);
    pc.enabled = true; pc.enables++; s->irq = pc.irq; return 0;
}
void pcc_disable_device(struct pcc_dev *d, struct pcc_state *s)
{
    T(d == &pc && !pc.window);
    pc.enabled = pc.io_requested = false; pc.disables++; pc_state(s);
}
int pcc_request_window(struct pcc_dev *d, struct pcc_state *s, unsigned r, unsigned speed)
{
    (void)speed;
    T(d == &pc && r == 2 && (s->resource[2].flags & 0x20) && !pc.window);
    pc.window = true; pc.windows++; pc.attr_phys = 0xd0000; pc_state(s); return 0;
}
/* the window shows the card's 4 KiB page at offset */
int pcc_map_mem_page(struct pcc_dev *d, struct pcc_state *s, unsigned r, unsigned offset)
{
    (void)s; T(d == &pc && r == 2 && pc.window && !(offset & 0xfff) && offset < sizeof(pc.card_attr));
    memcpy(pc.attr, pc.card_attr + offset, sizeof(pc.attr)); pc.pages++; return 0;
}
int pcc_release_window(struct pcc_dev *d, struct pcc_state *s, unsigned r)
{ T(d == &pc && r == 2 && pc.window); pc.window = false; pc_state(s); return 0; }
int pcc_read_config_byte(struct pcc_dev *d, struct pcc_state *s, unsigned w, uint8_t *v) { (void)d; (void)s; (void)w; *v = 0; return 0; }
int pcc_write_config_byte(struct pcc_dev *d, struct pcc_state *s, unsigned w, uint8_t v) { (void)d; (void)s; (void)w; (void)v; return 0; }
size_t pcc_get_tuple(struct pcc_dev *d, uint8_t code, uint8_t *out, size_t max)
{
    T(d == &pc); pc.tuples++;
    if (code != 0x88 || !pc.tuple88_len) return 0;
    size_t n = pc.tuple88_len < max ? pc.tuple88_len : max;
    memcpy(out, pc.tuple88, n); return n;
}
bool pcc_dev_present(struct pcc_dev *d) { return d->present; }
bool pcc_card_detect(struct pcc_dev *d) { return d->detect; }
uint32_t pcc_port_read(unsigned port, unsigned width) { T(pc_read); return pc_read(0, (u16)port, width); }
void pcc_port_write(unsigned port, unsigned width, uint32_t value) { T(pc_write); pc_write(0, (u16)port, value, width); }
uint64_t pcc_now_ms(void) { return model.now; }
void pcc_sleep_ms(unsigned ms) { model.now += ms; }
void pcc_delay_us(unsigned us) { (void)delay_us(&model, us); }
void *pcc_ioremap(uint32_t phys, uint32_t bytes) { T(phys == pc.attr_phys && bytes == 0x1000 && pc.window); return pc.attr; }
void pcc_iounmap(void *v) { T(v == pc.attr); }
int pcc_irq_attach(struct pcc_dev *d, bool (*handler)(unsigned, void *), void *cookie, const char *owner)
{
    T(d == &pc && handler && cookie && owner && !pc.irq_member);
    pc.irq_member = true; pc.irq_handler = handler; pc.irq_cookie = cookie; return 0;
}
void pcc_irq_detach(struct pcc_dev *d, void *cookie) { T(d == &pc && pc.irq_member && cookie == pc.irq_cookie); pc.irq_member = false; }
#ifndef NLC_FRAMEWORK_TEST
/* the original-unit test links the PC Card units without the network layer
 * (net.c); the framework test runs them on the production one */
void kmutex_init(struct kmutex *m) { memset(m, 0, sizeof(*m)); }
int net_pccard_add(const struct netif_driver *d, const struct net_io *io, unsigned irq, void *b,
                   int (*fn)(struct netif *, bool), struct netif **out)
{ (void)d; (void)io; (void)irq; (void)b; (void)fn; if (out) *out = 0; return -ENODEV; }
void net_pccard_remove(struct netif *d) { (void)d; }
void netif_quarantine(struct netif *d, const char *why) { (void)d; (void)why; }
bool netif_irq(struct netif *d) { (void)d; return false; }
#endif
#ifdef NLC_FRAMEWORK_TEST
/* net_pccard_add starts the network worker when none runs; the framework
 * tests drive the interfaces themselves (worker set before they attach). */
struct task *task_create_kernel(const char *name, void (*fn)(void *), void *arg, enum task_prio prio)
{ (void)name; (void)fn; (void)arg; (void)prio; T(!"no worker in the framework test"); return 0; }
void task_start(struct task *t) { (void)t; T(!"no worker in the framework test"); }
void task_exit(int code) { (void)code; T(!"no worker in the framework test"); abort(); }
#endif
