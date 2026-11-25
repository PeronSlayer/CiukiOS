/* SPDX-License-Identifier: GPL-2.0-only
 * fx-nv30: the nouveau-specific Linux services of ciuki_nv61_linux.h
 * (round 4: on top of the shared Linux DRM layer, whose port.c provides
 * allocation, printk, locks, time, waits, timers, work, interrupts, pages,
 * DMA and vmap). What stays here is what only the nouveau module needs:
 * MMIO through the owner (ioremap cookies), VGA ports, the PCI function
 * (configuration cycles, capabilities, expansion ROM), the I2C core entry
 * points, the critical-temperature power-off, the recorded PM calls and
 * the string functions the layer does not carry.
 *
 * Freestanding: memcpy, memset, memmove, memcmp, strlen, strcmp and strncmp
 * come from the kernel (or the host libc in the host test). */
#include <ciuki_nv61_linux.h>
#include "port.h"

struct ciuki_nv61_env *ciuki_nv61_env;

static struct ciuki_nv61_env *env(void) { return ciuki_nv61_env; }

/* ---- string functions (lib/string.c, lib/kstrtox.c semantics) ----------- */
size_t ciuki_nv61_strcspn(const char *s, const char *reject)
{
    size_t n = 0;
    while (s[n] && !strchr(reject, s[n]))
        n++;
    return n;
}

int ciuki_nv61_strncasecmp(const char *a, const char *b, size_t n)
{
    while (n--) {
        int ca = tolower((unsigned char)*a++), cb = tolower((unsigned char)*b++);
        if (ca != cb || !ca)
            return ca - cb;
    }
    return 0;
}

int ciuki_nv61_strcasecmp(const char *a, const char *b) { return ciuki_nv61_strncasecmp(a, b, (size_t)-1); }


char *ciuki_nv61_strcpy(char *d, const char *s)
{
    char *r = d;
    while ((*d++ = *s++))
        ;
    return r;
}

char *ciuki_nv61_kstrndup(const char *s, size_t max, gfp_t gfp)
{
    size_t n;
    char *d;
    if (!s)
        return NULL;
    n = strnlen(s, max);
    d = kmalloc(n + 1, gfp);
    if (d) {
        memcpy(d, s, n);
        d[n] = 0;
    }
    return d;
}
size_t ciuki_nv61_strlcpy(char *d, const char *s, size_t n)
{
    size_t len = strlen(s);
    if (n) {
        size_t c = len >= n ? n - 1 : len;
        memcpy(d, s, c);
        d[c] = 0;
    }
    return len;
}

/* lib/kstrtox.c semantics: optional sign (signed only), base prefix when
 * base is 0 or 16, one trailing newline, nothing else. */
static int parse_ull(const char *s, unsigned int base, unsigned long long *res)
{
    unsigned long long v = 0;
    int digits = 0;
    if (base == 0 || base == 16) {
        if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
            s += 2;
            base = 16;
        } else if (base == 0) {
            base = s[0] == '0' ? 8 : 10;
        }
    }
    for (; *s && *s != '\n'; s++) {
        int d;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'z') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'Z') d = *s - 'A' + 10;
        else return -EINVAL;
        if (d >= (int)base)
            return -EINVAL;
        if (v > div64_u64(~0ULL - (unsigned)d, base))   /* no __udivdi3 in the kernel */
            return -ERANGE;
        v = v * base + (unsigned)d;
        digits++;
    }
    if (*s == '\n' && s[1])
        return -EINVAL;
    if (!digits)
        return -EINVAL;
    *res = v;
    return 0;
}

int ciuki_nv61_kstrtoul(const char *s, unsigned int base, unsigned long *res)
{
    unsigned long long v;
    int r;
    if (*s == '+')
        s++;
    r = parse_ull(s, base, &v);
    if (r)
        return r;
    if (v > ULONG_MAX)
        return -ERANGE;
    *res = (unsigned long)v;
    return 0;
}

int ciuki_nv61_kstrtol(const char *s, unsigned int base, long *res)
{
    unsigned long long v;
    int neg = 0, r;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    r = parse_ull(s, base, &v);
    if (r)
        return r;
    if (neg ? v > (unsigned long long)LONG_MAX + 1 : v > (unsigned long long)LONG_MAX)
        return -ERANGE;
    *res = neg ? (long)(0 - v) : (long)v;
    return 0;
}


/* ---- ioremap cookies ----------------------------------------------------- */
/* ---- ioremap cookies ----------------------------------------------------- */
/* A read-only window over RAM (a VBIOS image the owner copied): reads come
 * from the bytes, writes are refused with a warning. */
void __iomem *ciuki_nv61_map_ram(const void *data, u32 size)
{
    struct ciuki_nv61_env *e = env();
    int w;
    if (!data || !size)
        return NULL;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++)
        if (!e->windows[w].size)
            break;
    if (w == CIUKI_NV61_WINDOWS || e->cookie_next + size > e->cfg.cookie_bytes)
        return NULL;
    e->windows[w].cookie = e->cfg.cookie_base + e->cookie_next;
    e->windows[w].size = size;
    e->windows[w].bar = -1;
    e->windows[w].offset = 0;
    e->windows[w].ram = data;
    e->cookie_next += (u32)round_up(size, PAGE_SIZE);
    return (void __iomem *)e->windows[w].cookie;
}

void __iomem *ciuki_nv61_ioremap(resource_size_t offset, resource_size_t size)
{
    struct ciuki_nv61_env *e = env();
    int bar, w;
    /* Round 2: the PLATFORM ROM address of pdev->rom (device.c). */
    if (e->platform_rom && offset == CIUKI_NV61_PLATFORM_ROM && size && size <= e->platform_rom_bytes)
        return ciuki_nv61_map_ram(e->platform_rom, (u32)size);
    for (bar = 0; bar < 6; bar++) {
        resource_size_t base = e->cfg.bar_bus[bar], len = e->cfg.bar_bytes[bar];
        if (len && offset >= base && offset + size <= base + len)
            break;
    }
    if (bar == 6 || !size)
        return NULL;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++)
        if (!e->windows[w].size)
            break;
    if (w == CIUKI_NV61_WINDOWS || e->cookie_next + size > e->cfg.cookie_bytes)
        return NULL;
    e->windows[w].cookie = e->cfg.cookie_base + e->cookie_next;
    e->windows[w].size = (u32)size;
    e->windows[w].bar = bar;
    e->windows[w].ram = NULL;
    e->windows[w].offset = (u32)(offset - e->cfg.bar_bus[bar]);
    e->cookie_next += (u32)round_up(size, PAGE_SIZE);
    return (void __iomem *)e->windows[w].cookie;
}

void ciuki_nv61_iounmap(volatile void __iomem *addr)
{
    struct ciuki_nv61_env *e = env();
    int w;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++)
        if (e->windows[w].size && e->windows[w].cookie == (uintptr_t)addr) {
            e->windows[w].size = 0;   /* cookie space is not reused: stale cookies stay invalid */
            return;
        }
    WARN(1, "nouveau61: iounmap of an unknown mapping");
}

/* An address inside the owner's cookie range is a BAR mapping of this port;
 * any other address is memory the shared layer mapped (TTM kmaps of VRAM
 * through the owner's aperture mapping, system pages, io_mapping windows)
 * and is accessed directly, as the layer's own accessors do. */
static bool is_cookie(const volatile void __iomem *addr)
{
    struct ciuki_nv61_env *e = env();
    uintptr_t a = (uintptr_t)addr;
    return e && a >= e->cfg.cookie_base && a - e->cfg.cookie_base < e->cfg.cookie_bytes;
}

static const u8 *resolved_ram;  /* set by resolve() for a RAM window */

static int resolve(const volatile void __iomem *addr, unsigned bytes, int *bar, u32 *off)
{
    struct ciuki_nv61_env *e = env();
    uintptr_t a = (uintptr_t)addr;
    int w;
    for (w = 0; w < CIUKI_NV61_WINDOWS; w++) {
        const struct ciuki_nv61_window *win = &e->windows[w];
        if (win->size && a >= win->cookie && a + bytes <= win->cookie + win->size) {
            *bar = win->bar;
            *off = win->offset + (u32)(a - win->cookie);
            resolved_ram = win->ram ? win->ram + *off : NULL;
            return 0;
        }
    }
    /* A cookie outside every live mapping (stale or out of bounds): the
     * layer's BUG quarantines the device and unwinds (doc section 6). */
    BUG();
}

/* A write into a read-only RAM window: refused, recorded. */
static int ram_write(int bar)
{
    if (bar >= 0)
        return 0;
    WARN(1, "nouveau61: write into a read-only ROM window");
    return 1;
}

u32 ciuki_nv61_ioread32(const volatile void __iomem *addr)
{
    int bar; u32 off;
    if (!is_cookie(addr))
        return *(const volatile u32 *)addr;
    if (resolve(addr, 4, &bar, &off))
        return ~0u;
    env()->stats.reads++;
    if (bar < 0)
        return (u32)resolved_ram[0] | (u32)resolved_ram[1] << 8 | (u32)resolved_ram[2] << 16 |
               (u32)resolved_ram[3] << 24;
    return env()->io.read(env()->io.ctx, bar, off);
}

void ciuki_nv61_iowrite32(u32 v, volatile void __iomem *addr)
{
    int bar; u32 off;
    if (!is_cookie(addr)) {
        *(volatile u32 *)addr = v;
        return;
    }
    if (resolve(addr, 4, &bar, &off) || ram_write(bar))
        return;
    env()->stats.writes++;
    env()->io.write(env()->io.ctx, bar, off, v);
}

u16 ciuki_nv61_ioread16(const volatile void __iomem *addr)
{
    int bar; u32 off;
    if (!is_cookie(addr))
        return *(const volatile u16 *)addr;
    if (resolve(addr, 2, &bar, &off))
        return 0xffff;
    env()->stats.reads++;
    if (bar < 0)
        return (u16)(resolved_ram[0] | resolved_ram[1] << 8);
    return env()->io.read16(env()->io.ctx, bar, off);
}

void ciuki_nv61_iowrite16(u16 v, volatile void __iomem *addr)
{
    int bar; u32 off;
    if (!is_cookie(addr)) {
        *(volatile u16 *)addr = v;
        return;
    }
    if (resolve(addr, 2, &bar, &off) || ram_write(bar))
        return;
    env()->stats.writes++;
    env()->io.write16(env()->io.ctx, bar, off, v);
}

u8 ciuki_nv61_ioread8(const volatile void __iomem *addr)
{
    int bar; u32 off;
    if (!is_cookie(addr))
        return *(const volatile u8 *)addr;
    if (resolve(addr, 1, &bar, &off))
        return 0xff;
    env()->stats.reads++;
    if (bar < 0)
        return resolved_ram[0];
    return env()->io.read8(env()->io.ctx, bar, off);
}

void ciuki_nv61_iowrite8(u8 v, volatile void __iomem *addr)
{
    int bar; u32 off;
    if (!is_cookie(addr)) {
        *(volatile u8 *)addr = v;
        return;
    }
    if (resolve(addr, 1, &bar, &off) || ram_write(bar))
        return;
    env()->stats.writes++;
    env()->io.write8(env()->io.ctx, bar, off, v);
}

/* include/asm-generic/io.h memcpy_fromio/memcpy_toio/memset_io, byte-wise
 * through the accessors above (a cookie never reaches the CPU). */
void ciuki_nv61_memcpy_fromio(void *dst, const volatile void __iomem *src, size_t n)
{
    u8 *d = dst;
    size_t i;
    if (!is_cookie(src)) {
        memcpy(dst, (const void *)src, n);
        return;
    }
    for (i = 0; i < n; i++)
        d[i] = ciuki_nv61_ioread8((const volatile u8 __iomem *)src + i);
}

void ciuki_nv61_memcpy_toio(volatile void __iomem *dst, const void *src, size_t n)
{
    const u8 *s = src;
    size_t i;
    if (!is_cookie(dst)) {
        memcpy((void *)dst, src, n);
        return;
    }
    for (i = 0; i < n; i++)
        ciuki_nv61_iowrite8(s[i], (volatile u8 __iomem *)dst + i);
}

void ciuki_nv61_memset_io(volatile void __iomem *dst, int c, size_t n)
{
    size_t i;
    if (!is_cookie(dst)) {
        memset((void *)dst, c, n);
        return;
    }
    for (i = 0; i < n; i++)
        ciuki_nv61_iowrite8((u8)c, (volatile u8 __iomem *)dst + i);
}

u8 ciuki_nv61_inb(unsigned long port)
{
    struct ciuki_nv61_env *e = env();
    return e->io.port_in ? e->io.port_in(e->io.ctx, (u16)port) : 0xff;
}

void ciuki_nv61_outb(u8 v, unsigned long port)
{
    struct ciuki_nv61_env *e = env();
    if (e->io.port_out)
        e->io.port_out(e->io.ctx, (u16)port, v);
}

/* ---- PCI function -------------------------------------------------------- */
int ciuki_nv61_pci_read_config(const struct pci_dev *p, int where, u32 *val, int bytes)
{
    struct ciuki_nv61_env *e = env();
    (void)p;
    if (!e->io.config_read) {
        *val = ~0u;
        return -ENODEV;
    }
    return e->io.config_read(e->io.ctx, where, val, bytes);
}

int ciuki_nv61_pci_write_config(const struct pci_dev *p, int where, u32 val, int bytes)
{
    struct ciuki_nv61_env *e = env();
    (void)p;
    return e->io.config_write ? e->io.config_write(e->io.ctx, where, val, bytes) : -ENODEV;
}

/* drivers/pci/pci.c __pci_find_next_cap: the capability list from 0x34. */
int ciuki_nv61_pci_find_capability(struct pci_dev *p, int cap)
{
    u32 status = 0, pos = 0, id = 0;
    int ttl = 48;
    if (pci_read_config_dword(p, 0x04, &status) || !(status & 0x00100000))
        return 0;
    pci_read_config_dword(p, 0x34, &pos);
    pos &= 0xfc;
    while (pos >= 0x40 && ttl--) {
        pci_read_config_dword(p, (int)pos, &id);
        if ((id & 0xff) == 0xff)
            break;
        if ((int)(id & 0xff) == cap)
            return (int)pos;
        pos = (id >> 8) & 0xfc;
    }
    return 0;
}

int ciuki_nv61_pci_enable_device(struct pci_dev *p)
{
    /* The owner enabled memory decoding when it claimed the function. */
    p->enabled = 1;
    return 0;
}

void ciuki_nv61_pci_disable_device(struct pci_dev *p) { p->enabled = 0; }

void ciuki_nv61_pci_set_master(struct pci_dev *p)
{
    struct ciuki_nv61_env *e = env();
    if (e->io.bus_master && e->io.bus_master(e->io.ctx, 1) == 0)
        p->master = 1;
}


bool ciuki_nv61_is_pci(const struct device *d)
{
    struct ciuki_nv61_env *e = env();
    return e && d && d == e->pci_device;
}

/* Runtime PM, D-states and PCI state saving: the owner keeps the function
 * active (lead decision 7, round 4); each call is counted, never acted on. */
void ciuki_nv61_pm_call(const char *what)
{
    struct ciuki_nv61_env *e = env();
    if (e)
        e->stats.pm_calls++;
    (void)what;
}

int ciuki_nv61_i2c_transfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num)
{
    /* drivers/i2c/i2c-core-base.c __i2c_transfer without the bus lock (one
     * executor) and without retries on -EAGAIN beyond adap->retries. */
    int ret = -EOPNOTSUPP, tries;
    if (!adap->algo || !adap->algo->master_xfer)
        return -EOPNOTSUPP;
    for (tries = 0; tries <= adap->retries; tries++) {
        ret = adap->algo->master_xfer(adap, msgs, num);
        if (ret != -EAGAIN)
            break;
    }
    return ret;
}

/* ---- round 2: io_mapping, PCI ROM, I2C core, thermal power-off ----------- */


/* drivers/pci/rom.c: the owner copies the expansion ROM (it enables and
 * disables the decoder itself); the port reads the copy through a
 * read-only window, so the VBIOS code path is the upstream one. */
int ciuki_nv61_pci_enable_rom(struct pci_dev *p)
{
    struct ciuki_nv61_env *e = env();
    (void)p;
    return e->io.rom ? 0 : -ENODEV;
}

void ciuki_nv61_pci_disable_rom(struct pci_dev *p)
{
    (void)p;
}

void __iomem *ciuki_nv61_pci_map_rom(struct pci_dev *p, size_t *size)
{
    struct ciuki_nv61_env *e = env();
    size_t bytes = 0;
    const void *rom = e->io.rom ? e->io.rom(e->io.ctx, 0, &bytes) : NULL;
    void __iomem *m;
    (void)p;
    *size = 0;
    if (!rom || !bytes || bytes > 0x1000000)
        return NULL;
    m = ciuki_nv61_map_ram(rom, (u32)bytes);
    if (m)
        *size = bytes;
    return m;
}

void ciuki_nv61_pci_unmap_rom(struct pci_dev *p, void __iomem *rom)
{
    (void)p;
    ciuki_nv61_iounmap(rom);
}

/* drivers/i2c/i2c-core-base.c i2c_register_adapter: a default timeout of
 * one second (HZ jiffies) and a bus number; no device scan, no sysfs. */
int i2c_add_adapter(struct i2c_adapter *adap)
{
    struct ciuki_nv61_env *e = env();
    if (!adap->algo)
        return -EINVAL;
    if (!adap->timeout)
        adap->timeout = HZ;
    adap->nr = e->i2c_adapters++;
    return 0;
}

int i2c_add_numbered_adapter(struct i2c_adapter *adap)
{
    return i2c_add_adapter(adap);
}

void i2c_del_adapter(struct i2c_adapter *adap)
{
    struct ciuki_nv61_env *e = env();
    if (e->i2c_adapters)
        e->i2c_adapters--;
    adap->algo = NULL;
}

/* i2c_new_client_device without a driver match: CiukiOS has none of the
 * Linux I2C hwmon client drivers therm/ic.c looks for (lm90, adt7473...),
 * so the client is created unbound and nvkm keeps its internal sensor. */
struct i2c_client *ciuki_nv61_i2c_new_client_device(struct i2c_adapter *adap, struct i2c_board_info const *info)
{
    struct i2c_client *c = kzalloc(sizeof(*c), GFP_KERNEL);
    if (!c)
        return ERR_PTR(-ENOMEM);
    c->flags = info->flags;
    c->addr = info->addr;
    strscpy(c->name, info->type, sizeof(c->name));
    c->adapter = adap;
    return c;
}

void ciuki_nv61_i2c_unregister_device(struct i2c_client *client)
{
    kfree(client);
}

/* therm/temp.c: the GPU passed its critical temperature. The owner powers
 * the machine off; without that service the port records the event and
 * quarantines itself (no silent success). */
void ciuki_nv61_orderly_poweroff(bool force)
{
    struct ciuki_nv61_env *e = env();
    (void)force;
    ldrm_record("[nouveau61] critical GPU temperature, power-off requested");
    if (e->io.thermal_shutdown)
        e->io.thermal_shutdown(e->io.ctx);
    else
        BUG();
}
