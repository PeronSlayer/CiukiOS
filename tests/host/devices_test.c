#include "boot_buffers_fixture.h"
/* F2-41: production inventory and syscall marshalling, synthetic retained
 * hardware/registry state. Never device I/O or guest evidence.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
int ksnprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list args; va_start(args,fmt); int n=vsnprintf(buf,size,fmt,args); va_end(args); return n;
}
#define CIUKI_CPU_H
#include <stdint.h>
static uint32_t irq_save(void);
static void irq_restore(uint32_t);
#define P2V(p) ((void *)(uintptr_t)(p))
#define V2P(p) ((uint32_t)(uintptr_t)(p))
#include <ciuki/kernel.h>
#include <ciuki/task.h>
#include <ciuki/process.h>
#include <ciuki/uaddr.h>
#include <ciuki/firmware.h>
#include <ciuki/ata.h>
#include <ciuki/i8042.h>
#include <ciuki/fbdev.h>
#include <ciuki/display_driver.h>
#include <ciuki/ac97.h>
#include <ciuki/audio_backend.h>
const struct audio_dma_ops audioroute_native_ops = {0};
#include <ciuki/net.h>
#include <ciuki/kmod.h>   /* before registry.c defines its weak scanners (fx-kmod K1) */
#include <ciuki/usb.h>
#include <ciuki/com.h>
#include <ciuki/thinkpad_ec.h>
#include "../../src/kernel/drivers/floppy.h"
static struct fdc floppy_state;
static bool floppy_visible;
const struct fdc *floppy_inventory(void) { return floppy_visible ? &floppy_state : 0; }
#include <ciuki/joystick.h>
static bool gameport_visible;
bool gameport_inventory(unsigned i,uint16_t *base,const struct pci_func **pci,bool *ready,const char **reason)
{
    if (!gameport_visible || i) return false;
    *base=0x201;*pci=NULL;*ready=true;*reason="Native analog joystick; DOS uses a logical subscription.";return true;
}
#include <ciuki/lpt.h>
static struct ciuki_lpt_status lpt_record;
static bool lpt_visible;
bool lpt_snapshot(unsigned i, struct ciuki_lpt_status *out, const char **reason)
{
    if (!lpt_visible || i) return false;
    *out=lpt_record; if (reason) *reason="Retained LPT state."; return true;
}
static struct ciuki_com_status com_records[CIUKI_COM_MAX];
static unsigned com_owners[CIUKI_COM_MAX];
static bool com_visible;
bool com_snapshot(unsigned i, struct ciuki_com_status *out, const char **reason)
{
    if (!com_visible || i>2) return false;
    *out=com_records[i]; if (reason) *reason="Retained COM resource state."; return true;
}
bool com_owner_snapshot(unsigned i, struct ciuki_com_owner *out)
{
    if (!com_visible || i>2) return false;
    *out=(struct ciuki_com_owner){1,sizeof(*out),com_owners[i],7,com_records[i].generation,0}; return true;
}
static struct usb_host usb_context;
static unsigned usb_hosts;
unsigned usb_count(void) { return usb_hosts; }
const struct usb_host *usb_get(unsigned i) { return i < usb_hosts ? &usb_context : NULL; }
#include <ciuki/init.h>
static unsigned writes, copies, ranges, cpu_calls;
static uint32_t flags = 0x200;
static uint32_t irq_save(void) { uint32_t old = flags; flags = 0; return old; }
static void irq_restore(uint32_t f) { flags = f; }
static uint32_t read_eflags(void) { return flags; }
static void outb(uint16_t p, uint8_t v) { (void)p; (void)v; writes++; }
static void outl(uint16_t p, uint32_t v) { (void)p; (void)v; writes++; }
static uint32_t inl(uint16_t p) { (void)p; assert(!"unexpected PCI read"); return 0; }
static uint16_t cpu_inw(uint16_t p) { (void)p; assert(!"unexpected PM read"); return 0; }
static void cpu_outw(uint16_t p, uint16_t v) { (void)p; (void)v; writes++; }   /* registry.c pci_write16 */
static int extended;
static void (*cpu_hook)(void);
static int cpu_mode;   /* 0 = Pentium III signature only, 1 = Pentium III-M (function 2 caches), 2 = AMD Athlon (8000_0005h/6h) */
static void cpuid(uint32_t leaf, uint32_t *a, uint32_t *b, uint32_t *c, uint32_t *d)
{
    if (cpu_hook) cpu_hook();
    cpu_calls++; *a = *b = *c = *d = 0;
    if (leaf == 0) {
        *a = cpu_mode == 1 ? 2 : 1;
        if (cpu_mode == 2) { memcpy(b, "Auth", 4); memcpy(d, "enti", 4); memcpy(c, "cAMD", 4); }
        else { memcpy(b, "Genu", 4); memcpy(d, "ineI", 4); memcpy(c, "ntel", 4); }
    }
    else if (leaf == 1) { *a = cpu_mode == 2 ? 0x642 : 0x6b1; *b = cpu_mode == 1 ? 6 : 0; *c = 0x200; *d = 0x8001; }
    else if (leaf == 2) { assert(cpu_mode == 1); *a = 0x03020101; *d = 0x0C040883; }   /* Pentium III-M: 0Ch L1D 16, 08h L1I 16, 83h L2 512 KB */
    else if (leaf == 0x80000000u) *a = cpu_mode == 2 ? 0x80000006u : extended ? 0x80000004u : 0x80000000u;
    else if (leaf == 0x80000005u) { assert(cpu_mode == 2); *c = 0x40020140u; *d = 0x40020140u; }   /* 64 KB and 64 KB */
    else if (leaf == 0x80000006u) { assert(cpu_mode == 2); *c = 0x01004140u; }   /* 256 KB L2 */
    else {
        assert(extended && leaf >= 0x80000002u && leaf <= 0x80000004u);
        const char brand[48] = "Synthetic Pentium III CPU"; unsigned off = (leaf - 0x80000002u) * 16;
        memcpy(a, brand + off, 4); memcpy(b, brand + off + 4, 4); memcpy(c, brand + off + 8, 4); memcpy(d, brand + off + 12, 4);
    }
}
struct ciuki_boot_info g_boot;
volatile uint64_t g_ticks;
struct ac97_device ac97;
struct audio_state audio;
struct audio_dma_device audio_dma;
static struct netif nic_contexts[NETIF_MAX];
#define nic_context nic_contexts[0]
static unsigned nic_count;
unsigned net_count(void) { return nic_count; }
struct netif *net_get(unsigned i)
{
    assert(nic_count <= NETIF_MAX);
    return i < nic_count ? &nic_contexts[i] : NULL;
}
bool gen_matches(gen_t a, gen_t b) { return a && a == b; }
void klog(const char *s, ...) { (void)s; }
#include "../../src/kernel/core/registry.c"

static struct drivers_state driver_state;
static struct i8042_stats input_state;
static struct fb_device framebuffer;
static struct ata_channel channel;
static struct ata_device disk;
static struct activation_entry ledger[] = {
    {.kind = ACTIVATION_DEVICE, .device = "framebuffer", .seq = 2, .reason = "boot_console"},
    {.kind = ACTIVATION_DEVICE, .device = "input", .seq = 3, .reason = "firmware"},
    {.kind = ACTIVATION_DEVICE, .device = "ata", .seq = 4, .reason = "native_discovery"},
};
void drivers_snapshot(struct drivers_state *out) { *out = driver_state; }
unsigned drivers_activation_count(void) { return 3; }
const struct activation_entry *drivers_activation_get(unsigned i) { return i < 3 ? &ledger[i] : NULL; }
void i8042_snapshot(struct i8042_stats *out) { *out = input_state; }
const struct fb_device *fbdev_get(void) { return &framebuffer; }
void display_driver_info(struct ciuki_display_engine_info *out)
{
    memset(out,0,sizeof(*out)); out->version=CIUKI_DISPLAY_ENGINE_VERSION; out->size=sizeof(*out);
    out->kind=CIUKI_ENGINE_SOFTWARE; strcpy(out->driver_id,"swdib"); strcpy(out->display_name,"Software renderer"); strcpy(out->reason,"no_driver"); out->cpu_ready=1;
}
const struct ata_device *ata_inventory_get(unsigned c, unsigned u) { return c == 0 && u == 0 && disk.identified ? &disk : NULL; }
const char *ata_channel_owner(unsigned c) {
    static const char *const names[]={"ata0","ata1","ata2","ata3","ata4","ata5","ata6","ata7"};
    return c<ATA_CHANNELS ? names[c] : "ata?";
}
static struct process process;
struct process *proc_current(void) { return &process; }
static struct ciuki_devices_info user;
static struct ciuki_firmware_page user_firmware;
static struct ciuki_hardware_info user_hardware;
static bool hardware_active, resource_active;
static struct ciuki_resource_status user_resource;
static struct ciuki_driver_catalog user_catalog;   /* fx-kmod K1 */
#include <ciuki/ledger.h>
#include <ciuki/desktop.h>
#include "../../apps/desktop/low_resources.h"   /* fx-commitwait: the notice's rule */
static struct mm_ledger resource_memory;
static struct grants_console_state resource_console;
static int64_t resource_commit;
static bool resource_fullscreen, resource_present;
void ledger_snapshot(struct mm_ledger *out) { *out=resource_memory; }
int64_t ledger_commit_headroom(void) { return resource_commit; }
/* fx-commitwait: the pages the pagefile can still grow by (core/pager.c). */
static uint32_t resource_growable;
#include <ciuki/pager.h>
uint32_t pager_growable_pages(void) { return resource_growable; }
void grants_console_snapshot(struct grants_console_state *out) { *out=resource_console; }
bool display_fullscreen_active(void) { return resource_fullscreen; }
bool display_present_active(void) { return resource_present; }
void thinkpad_ec_smbios_snapshot(struct thinkpad_ec_smbios *s)
{ memset(s,0,sizeof(*s)); s->valid=true; strcpy(s->vendor,"Fixture vendor"); strcpy(s->bios_date,"10/22/1999"); }
bool bootlog_report_snapshot(uint32_t *position,uint32_t *dropped,char *pending,size_t cap,size_t *n)
{ assert(cap==4096); *position=133000; *dropped=2; strcpy(pending,"[ata] count=3\n"); *n=strlen(pending); return true; }
static unsigned firmware_queries;
int firmware_inventory_page(struct ciuki_firmware_page *p)
{
    firmware_queries++;
    if (p->version != 2 || p->size != sizeof(*p) || p->reserved) return -EINVAL;
    if (p->generation == 99) return -EAGAIN;
    uint32_t cursor = p->cursor;
    memset(p, 0, sizeof(*p)); p->version = 2; p->size = sizeof(*p);
    p->count = 1; p->cursor = cursor; p->generation = 7;
    strcpy(p->records[0].hid, "PNP0303"); return 0;
}
static int accessible = 1, copy_error;
bool ua_range(const struct uaddr *u, uint32_t a, uint32_t n, uint32_t prot)
{ (void)u; ranges++; assert((n == sizeof(user) || n == sizeof(user_firmware) || n == sizeof(user_hardware) || n == sizeof(user_resource) || n == sizeof(user_catalog)) && prot == (PROT_READ | PROT_WRITE)); return accessible && a == 0x1000; }
int copy_from_user(void *out, uint32_t a, uint32_t n)
{ assert(a == 0x1000 && (n == 8 || n == 20)); if (copy_error) return copy_error; memcpy(out, resource_active ? (void *)&user_resource : hardware_active ? (void *)&user_hardware : n == 8 ? (void *)&user : (void *)&user_firmware, n); return 0; }
int copy_to_user(uint32_t a, const void *in, uint32_t n)
{ assert(a == 0x1000 && (n == sizeof(user) || n == sizeof(user_firmware) || n == sizeof(user_hardware) || n == sizeof(user_resource) || n == sizeof(user_catalog))); copies++; if (copy_error) return copy_error; memcpy(n == sizeof(user_catalog) ? (void *)&user_catalog : n == sizeof(user_resource) ? (void *)&user_resource : n == sizeof(user_hardware) ? (void *)&user_hardware : n == sizeof(user) ? (void *)&user : (void *)&user_firmware, in, n); return 0; }
extern bool storage_readonly_info(unsigned,char *,unsigned) __attribute__((weak));
static bool volume_locked;
bool storage_readonly_info(unsigned drive,char *text,unsigned bytes)
{
    assert(bytes>=80);
    if (!volume_locked || drive!=2) return false;
    strcpy(text,"chain_bounds; cluster=8192; file=BOOT.LOG");return true;
}
/* fx-kmod K1 (KM13): a fake loader manifest and module status for the driver catalogue. */
#define FAKE_MODULES 24u
#define FAKE_PROVIDERS_PER 8u
static struct kmod_manifest_header fake_header;
static struct kmod_manifest_module fake_modules[FAKE_MODULES];
static struct kmod_manifest_provider fake_providers[FAKE_MODULES * FAKE_PROVIDERS_PER];
static struct kmod_module_status fake_status[FAKE_MODULES];
static struct kmod_manifest fake_manifest = { &fake_header, fake_modules, fake_providers, NULL, NULL };
static bool fake_loader = true;
static uint32_t fake_generation = 7, fake_completions = 5;
const struct kmod_manifest *kmod_manifest(void) { return fake_loader ? &fake_manifest : NULL; }
bool kmod_module_status(unsigned m, struct kmod_module_status *out)
{ if (m >= fake_header.module_count) return false; *out = fake_status[m]; return true; }
uint32_t kmod_generation(void) { return fake_generation; }
uint32_t kmod_request_completions(void) { return fake_completions; }

const char *kmod_reason_name(enum kmod_reason r) { return r == KMOD_R_ASD_SKIPPED ? "asd_skipped" : r == KMOD_R_HASH ? "hash" : "other"; }
#include "../../src/kernel/core/devices.c"
static bool pccard_oom_visible;
static unsigned pccard_ndis_row;
int ndis_installed_isa_record(unsigned i,struct ciuki_device_record *out)
{
    if(pccard_ndis_row!=1 || i>=18) return 0;
    memset(out,0,sizeof(*out));
    if(i==17) *out=(struct ciuki_device_record){.id=CIUKI_ISA_DEVICE_BASE+i,.class_id=CIUKI_DEVICE_NETWORK,
        .bus_type=CIUKI_BUS_PCMCIA,.bus=256,.state=CIUKI_DEVICE_READY,.name="Model PC Card NIC",.driver="modelpc"};
    return 1;
}
int pccard_kernel_query(struct ciuki_pccard_info *out)
{
    memset(out, 0, sizeof(*out));
    if(pccard_ndis_row) {
        out->socket_count=1;out->sockets[0].number=1;out->sockets[0].flags=CIUKI_PCCARD_PRESENT;
        out->sockets[0].function_count=1;
        struct ciuki_pccard_function *f=&out->sockets[0].functions[0];
        f->func_id=6;f->flags=CIUKI_PCCARD_FN_BOUND|CIUKI_PCCARD_FN_CONFIGURED;
        strcpy(f->product,"PC Card NIC");strcpy(f->driver,pccard_ndis_row==1?"ciuki-ndis":"native-nic");return 0;
    }
    if (!pccard_oom_visible) return 0;
    out->socket_count = 1;
    out->sockets[0].number = 1;
    out->sockets[0].flags = CIUKI_PCCARD_PRESENT | CIUKI_PCCARD_CARDBUS;
    out->sockets[0].function_count = 2;
    struct ciuki_pccard_function *f = &out->sockets[0].functions[0];
    f->flags = CIUKI_PCCARD_FN_CARDBUS | CIUKI_PCCARD_FN_RESOURCE_FAILED;
    f->manf_id = 0x10ec; f->card_id = 0x8139; f->func_id = 0x020000;
    strcpy(f->product, "CardBus 10ec:8139");
    out->sockets[0].functions[1].flags = CIUKI_PCCARD_FN_CARDBUS | CIUKI_PCCARD_FN_CONFIGURED;
    return 0;
}

static unsigned changes;
static void change_generation(void)
{
    if (changes) { inventory_generation++; changes--; }
}
static struct ciuki_devices_info snapshot;
static const struct ciuki_device_record *device(unsigned id)
{
    for (unsigned i = 0; i < snapshot.count; i++) if (snapshot.devices[i].id == id) return &snapshot.devices[i];
    assert(!"missing device"); return NULL;
}
static void second_nic_catalogue(void)
{
    /* The NIC ports of fx-netsis900, fx-netforcedeth and fx-netr8169 (the
     * integration merge 536f21b54 had left both lanes' lines interleaved). */
    static const struct netif_driver new_drivers[] = {
        {.name="e1000"}, {.name="pcnet"}, {.name="tulip"}, {.name="3c905"}, {.name="rhine"}, {.name="sis900"}, {.name="forcedeth"}, {.name="r8169"}
    };
    struct pci_func saved[2] = {pci[0],pci[1]};
    assert(!net_count() && !net_get(0));
    for (unsigned n = 0; n < ARRAY_SIZE(new_drivers); n++) {
        nic_context.driver = &new_drivers[n]; nic_context.pci = pci[0];
        nic_context.ready = nic_context.running = true; nic_context.quarantined = false;
        nic_context.reason = "ready"; nic_count = 1;
        assert(net_get(0) == &nic_context && !net_get(1));
        devices_snapshot(&snapshot);
        assert(snapshot.driver_count == CIUKI_DRIVERS_MAX);
        assert(!strcmp(device(0x10018)->driver, new_drivers[n].name));
        { bool seen = false; /* the new NIC takes the first unbound NIC row (usb-host now owns row 15) */
          for (unsigned j = 12; j < snapshot.driver_count; j++) if (!strcmp(snapshot.drivers[j].name, new_drivers[n].name)) { seen = true; assert(snapshot.drivers[j].bound_devices == 1); }
          assert(seen); }
    }
    /* Four discovered NICs remain visible, with at most NETIF_MAX admitted
     * at once. Replacing unbound catalogue rows must not hide active NICs. */
    npci = 4;
    for (unsigned i = 0; i < npci; i++) {
        pci[i] = saved[0]; pci[i].dev = 3 + i;
    }
    for (unsigned first = 0; first < npci; first += NETIF_MAX) {
        nic_count = npci - first < NETIF_MAX ? npci - first : NETIF_MAX;
        for (unsigned i = 0; i < nic_count; i++) {
            unsigned p = first + i;
            nic_contexts[i] = (struct netif){.pci=pci[p],.driver=&new_drivers[p],.ready=true,.running=true,.reason="ready"};
            assert(net_get(i) == &nic_contexts[i]);
        }
        assert(net_count() == nic_count && !net_get(nic_count));
        assert(!net_get(NETIF_MAX) && !net_get(UINT32_MAX));
        devices_snapshot(&snapshot);
        assert(snapshot.driver_count == CIUKI_DRIVERS_MAX && !(snapshot.flags & CIUKI_DEVICES_TRUNCATED));
        for (unsigned i = 0; i < npci; i++) {
            const struct ciuki_device_record *d = device(0x10000u | (pci[i].dev << 3));
            if (i < first || i >= first + nic_count) {
                assert(!d->driver[0] && d->state != CIUKI_DEVICE_READY);
                continue;
            }
            assert(!strcmp(d->driver, new_drivers[i].name) && d->state == CIUKI_DEVICE_READY);
            bool found = false;
            for (unsigned j = 0; j < snapshot.driver_count; j++) if (!strcmp(snapshot.drivers[j].name, new_drivers[i].name)) {
                found = true; assert(snapshot.drivers[j].bound_devices == 1);
            }
            assert(found);
        }
    }
    pci[0] = saved[0]; pci[1] = saved[1]; npci = 2; nic_count = 0;
    assert(!net_get(0));
    puts("PASS devices: two-netif bounds, four discovered NICs and bounded catalogue bindings");
}
static void com_inventory(void)
{
    unsigned before=writes;
    com_visible=true;
    for (unsigned i=0;i<3;i++) com_records[i]=(struct ciuki_com_status){
        .number=i+1,.base=0x3f8-i*0x100,.irq=4,.origin=CIUKI_COM_BDA};
    com_records[0].flags=CIUKI_COM_LOGGER; com_records[0].fifo_depth=16;
    com_records[1].flags=CIUKI_COM_READY|CIUKI_COM_OPEN; com_records[1].chip=CIUKI_COM_16650;
    com_records[1].fifo_depth=32; com_records[1].generation=77;
    com_records[2].flags=CIUKI_COM_QUARANTINED;
    devices_snapshot(&snapshot);
    const struct ciuki_device_record *d=device(0x70000);
    assert(d->state==CIUKI_DEVICE_READY && strstr(d->name,"kernel log") && strstr(d->name,"unprobed"));
    d=device(0x70001);
    assert(d->state==CIUKI_DEVICE_READY && d->generation==77 && strstr(d->name,"16650") && strstr(d->reason,"Exclusive native"));
    const unsigned owners[]={CIUKI_COM_OWNER_NATIVE,CIUKI_COM_OWNER_VM,CIUKI_COM_OWNER_MOUSE,CIUKI_COM_OWNER_ENUMERATOR};
    const char *labels[]={"Native application","DOS VM","Serial mouse","Serial PnP enumerator"};
    for (unsigned i=0;i<4;i++) {
        com_owners[1]=owners[i]; devices_snapshot(&snapshot); d=device(0x70001);
        assert(strstr(d->reason,labels[i]) && strstr(d->reason,"id=7") && strstr(d->reason,"lease=77"));
    }
    com_owners[0]=CIUKI_COM_OWNER_LOGGER; devices_snapshot(&snapshot);
    assert(strstr(device(0x70000)->reason,"Kernel logger"));
    assert(d->resource_count==2 && d->resources[0].start==0x2f8 && d->resources[0].end==0x300);
    assert(device(0x70002)->state==CIUKI_DEVICE_QUARANTINED && writes==before);
    com_visible=false;
    puts("PASS devices: COM generation/resources/owner/logger/quarantine, no probe on refresh");
}
static void resource_query_test(void)
{
    resource_active=true;
    user_resource=(struct ciuki_resource_status){.version=4,.size=sizeof(user_resource)};
    process.pid=37;
    resource_console=(struct grants_console_state){.user_owner=37,.user_session=8,.active_session=8};
    resource_memory.zone[2].free=1234; resource_memory.zone[1].free=9876;
    resource_memory.low=1024; resource_memory.high=2048; resource_memory.pressure=true;
    resource_memory.reclaim_stalls=7; resource_memory.reclaim_episodes=9;
    resource_commit=-12;
    assert(!devices_query(0x1000,sizeof(user_resource)));
    assert(user_resource.free_pages==1234 && user_resource.low_pages==1024 && user_resource.high_pages==2048);
    assert(user_resource.commit_available_pages==-12 && user_resource.pressure==1);
    /* fx-commitwait: swap the pagefile can still grow by is available commit,
     * as the Windows 98 dynamic swap file is (Resource Kit ch. 26), so the
     * desktop's low-memory notice does not fire while the store can grow. */
    resource_growable=6000;
    assert(!devices_query(0x1000,sizeof(user_resource)) && user_resource.commit_available_pages==6000-12);
    /* The desktop's own rule (apps/desktop/low_resources.h): without memory
     * pressure and 100 pages of RAM headroom, the notice is raised only when
     * the pagefile cannot grow. */
    resource_memory.pressure=false; resource_commit=100;
    struct lr_state notice={0};
    resource_growable=0;
    assert(!devices_query(0x1000,sizeof(user_resource)));
    lr_memory_sample(&notice,&user_resource);
    assert(notice.memory_pending);
    notice=(struct lr_state){0};
    resource_growable=6000;
    assert(!devices_query(0x1000,sizeof(user_resource)) && user_resource.commit_available_pages==6100);
    lr_memory_sample(&notice,&user_resource);
    assert(!notice.memory_pending && !notice.memory_active);
    resource_growable=0; resource_memory.pressure=true; resource_commit=-12;
    puts("PASS fx-commitwait resource status: commit_available_pages counts the growable pagefile; "
         "no low-memory notice while the pagefile can grow");
    assert(user_resource.reclaim_stalls==7 && user_resource.reclaim_episodes==9);
    assert(user_resource.interactive && !user_resource.fullscreen);
    resource_fullscreen=true; assert(!devices_query(0x1000,sizeof(user_resource)) && user_resource.fullscreen);
    resource_fullscreen=false; resource_present=true;
    assert(!devices_query(0x1000,sizeof(user_resource)) && user_resource.fullscreen);
    resource_console.trusted=true;
    assert(!devices_query(0x1000,sizeof(user_resource)) && !user_resource.interactive);
    resource_console.trusted=false; resource_console.active_session=0;
    assert(!devices_query(0x1000,sizeof(user_resource)) && !user_resource.interactive);
    resource_console.active_session=8; resource_console.user_owner=38;
    assert(!devices_query(0x1000,sizeof(user_resource)) && !user_resource.interactive);
    user_resource.version=3; assert(devices_query(0x1000,sizeof(user_resource))==-EINVAL);
    user_resource.version=4; user_resource.size=8; assert(devices_query(0x1000,sizeof(user_resource))==-EINVAL);
    user_resource.size=sizeof(user_resource); accessible=0;
    assert(devices_query(0x1000,sizeof(user_resource))==-EFAULT); accessible=1;
    assert(devices_query(UINT32_MAX-8,sizeof(user_resource))==-EFAULT);
    copy_error=-EFAULT; assert(devices_query(0x1000,sizeof(user_resource))==-EFAULT); copy_error=0;
    resource_active=false;
    puts("PASS ER-6 resource inventory: ledger, reclaim, console, fullscreen, validation");
}
/* ---- fx-kmod K1 (KM13): the driver catalogue, a size-dispatched query of call 76 ------------ */
static struct ciuki_devices_info catalogue_devices;
static struct ciuki_driver_catalog catalogue;
static const struct ciuki_driver_entry *entry(const char *name)
{
    for (unsigned i = 0; i < catalogue.count; i++) if (!strcmp(catalogue.entries[i].name, name)) return &catalogue.entries[i];
    assert(!"missing catalogue row"); return NULL;
}
static void fake_module(unsigned m, const char *file, unsigned class_id, unsigned providers, const char *prefix)
{
    snprintf(fake_modules[m].name, sizeof(fake_modules[m].name), "%s", file);
    fake_modules[m].class_id = class_id;
    for (unsigned k = 0; k < providers; k++) {
        struct kmod_manifest_provider *p = &fake_providers[fake_header.provider_count++];
        snprintf(p->id, sizeof(p->id), "%s%u", prefix, k); snprintf(p->name, sizeof(p->name), "Provider %s%u", prefix, k);
        p->class_id = class_id; p->module = m; p->index = k;
    }
    snprintf(fake_status[m].name, sizeof(fake_status[m].name), "%s", file);
    if (m >= fake_header.module_count) fake_header.module_count = m + 1;
}
static void catalogue_cases(void)
{
    assert(catalog_class(CKM_ADDIN)==CIUKI_DEVICE_DISPLAY);
    /* Built-in rows of every class, with an empty manifest (no module rows). */
    fake_loader = false;
    memset(&catalogue_devices, 0, sizeof(catalogue_devices));
    strcpy(catalogue_devices.devices[0].driver, "fbdev"); catalogue_devices.devices[0].state = CIUKI_DEVICE_READY;
    strcpy(catalogue_devices.devices[1].driver, "e1000"); catalogue_devices.devices[1].state = CIUKI_DEVICE_ABSENT;
    strcpy(catalogue_devices.devices[2].driver, "e1000"); catalogue_devices.devices[2].state = CIUKI_DEVICE_READY;
    catalogue_devices.count = 3;
    devices_catalog(&catalogue, &catalogue_devices);
    assert(catalogue.version == CIUKI_DRIVER_CATALOG_VERSION && catalogue.size == sizeof(catalogue));
    assert(catalogue.count == ARRAY_SIZE(builtins) && catalogue.count == 27 && !catalogue.flags);
    assert(catalogue.count > CIUKI_DRIVERS_MAX);                               /* more than the sixteen rows of version 3 */
    assert(!strcmp(catalogue.entries[0].name, "loader") && catalogue.entries[0].class_id == CIUKI_DEVICE_SYSTEM);
    assert(catalogue.entries[0].kind == CIUKI_DRIVER_KIND_BUILTIN && catalogue.entries[0].state == CIUKI_DRIVER_LIVE);
    assert(!catalogue.entries[0].file[0] && !catalogue.entries[0].reason[0] && !strcmp(catalogue.entries[0].build, CIUKI_BUILD_ID));
    assert(entry("fbdev")->class_id == CIUKI_DEVICE_DISPLAY && entry("fbdev")->bound_devices == 1);
    assert(entry("e1000")->class_id == CIUKI_DEVICE_NETWORK && entry("e1000")->bound_devices == 1);   /* an ABSENT record is not bound */
    assert(entry("ac97")->class_id == CIUKI_DEVICE_SOUND && entry("ata-pio")->class_id == CIUKI_DEVICE_DISK);
    assert(entry("lpt")->class_id == CIUKI_DEVICE_PORT && entry("i8042")->class_id == CIUKI_DEVICE_KEYBOARD);
    assert(catalogue.generation == fake_generation + fake_completions);        /* loader generation + request completions */
    /* The version-3 record is unchanged: its rows still come from the same table, in the same order. */
    devices_snapshot(&snapshot);
    assert(snapshot.version == CIUKI_DEVICES_VERSION && snapshot.size == sizeof(snapshot) && sizeof(snapshot) == 38572);
    assert(snapshot.driver_count >= 12);
    for (unsigned i = 0; i < 11; i++) {   /* row 11 is the audio slot, named after the selected transport */
        if (strcmp(snapshot.drivers[i].name, builtins[i].name) || strcmp(snapshot.drivers[i].policy, builtins[i].policy))
            fprintf(stderr, "row %u: [%s] [%s] vs [%s] [%s]\n", i, snapshot.drivers[i].name, snapshot.drivers[i].policy, builtins[i].name, builtins[i].policy);
        assert(!strcmp(snapshot.drivers[i].name, builtins[i].name) && !strcmp(snapshot.drivers[i].policy, builtins[i].policy));
        assert(!strcmp(snapshot.drivers[i].build, CIUKI_BUILD_ID));
    }
    /* The builtins table keeps its version-3 order: the first sixteen rows. */
    static const char *const v3[16] = {"loader","pic","pit","rtc","uart","isa-dma-guard","pci-inventory","fbdev","i8042","firmware-input",
                                       "ata-pio","ac97","e100","rtl8139","ne2000","usb-host"};
    for (unsigned i = 0; i < 16; i++) assert(!strcmp(builtins[i].name, v3[i]));

    /* Module rows: one per provider of every manifest module, after the built-in rows. */
    fake_loader = true;
    memset(&fake_header, 0, sizeof(fake_header)); memset(fake_modules, 0, sizeof(fake_modules));
    memset(fake_providers, 0, sizeof(fake_providers)); memset(fake_status, 0, sizeof(fake_status));
    fake_module(0, "CIRRUS.CKM", CKM_DISPLAY, 1, "cirrus");
    fake_module(1, "SAVAGE.CKM", CKM_DISPLAY, 1, "savage");
    fake_module(2, "AUDX.CKM", CKM_AUDIO, 2, "audx");
    fake_module(3, "NICX.CKM", CKM_NET, 1, "nicx");
    fake_module(4, "SKIPPED.CKM", CKM_DISPLAY, 1, "skip");
    fake_module(5, "GOING.CKM", CKM_NET, 1, "going");
    fake_header.provider_count = 7;   /* fake_module counted them */
    for (unsigned i = 0; i < 6; i++) { fake_status[i].state = KMOD_FREE; }
    fake_status[0].state = KMOD_LIVE; fake_status[0].bindings = 1; fake_status[0].loads = 2; fake_status[0].unloads = 1;
    fake_status[0].ro_bytes = 12288; fake_status[0].rw_bytes = 4096;
    for (unsigned i = 0; i < 8; i++) fake_status[0].sha256[i] = (uint8_t)(0xa0 + i);
    fake_status[1].state = KMOD_RELEASED; strcpy(fake_status[1].reason, "hash");
    fake_status[2].state = KMOD_LIVE; fake_status[2].bindings = 0;                   /* loaded with no binding */
    fake_status[3].state = KMOD_DEFUNCT; strcpy(fake_status[3].reason, "scan:retained");
    fake_status[4].state = KMOD_FREE; strcpy(fake_status[4].reason, "attempt:asd_skipped");
    fake_status[5].state = KMOD_GOING;
    fake_generation = 41; fake_completions = 3;
    strcpy(catalogue_devices.devices[3].driver, "cirrus0"); catalogue_devices.devices[3].state = CIUKI_DEVICE_READY;
    catalogue_devices.count = 4;
    devices_catalog(&catalogue, &catalogue_devices);
    assert(catalogue.count == 27 + 7 && !catalogue.flags && catalogue.generation == 44);
    const struct ciuki_driver_entry *c = entry("cirrus0");
    assert(c == &catalogue.entries[27] && c->kind == CIUKI_DRIVER_KIND_MODULE && c->class_id == CIUKI_DEVICE_DISPLAY);
    assert(!strcmp(c->file, "CIRRUS.CKM") && c->state == CIUKI_DRIVER_LIVE && c->bound_devices == 1);
    assert(c->loads == 2 && c->unloads == 1 && c->ro_bytes == 12288 && c->rw_bytes == 4096 && !c->reason[0]);
    assert(!strcmp(c->policy, "Loadable driver: Provider cirrus0"));
    assert(strlen(c->build) == (strlen(CIUKI_BUILD_ID) < 14 ? strlen(CIUKI_BUILD_ID) : 14) + 17 && !strncmp(c->build, CIUKI_BUILD_ID, strlen(CIUKI_BUILD_ID) < 14 ? strlen(CIUKI_BUILD_ID) : 14));
    assert(!strcmp(c->build + strlen(c->build) - 17, "+a0a1a2a3a4a5a6a7"));
    assert(entry("savage0")->state == CIUKI_DRIVER_FAILED && !strcmp(entry("savage0")->reason, "hash") && entry("savage0")->bound_devices == 0);
    assert(entry("savage0")->build[0] && !strchr(entry("savage0")->build, '+'));        /* no hash recorded: the build ID alone */
    assert(entry("audx0")->state == CIUKI_DRIVER_LOADED && entry("audx1")->state == CIUKI_DRIVER_LOADED);
    assert(entry("audx0")->class_id == CIUKI_DEVICE_SOUND && !strcmp(entry("audx1")->file, "AUDX.CKM"));
    assert(entry("nicx0")->state == CIUKI_DRIVER_DEFUNCT && entry("nicx0")->class_id == CIUKI_DEVICE_NETWORK);
    assert(entry("skip0")->state == CIUKI_DRIVER_SKIPPED && !strcmp(entry("skip0")->reason, "attempt:asd_skipped"));
    assert(entry("going0")->state == CIUKI_DRIVER_LOADED);
    fake_status[5].state = KMOD_RELEASED;
    devices_catalog(&catalogue, &catalogue_devices);
    assert(entry("going0")->state == CIUKI_DRIVER_AVAILABLE && entry("cirrus0")->state == CIUKI_DRIVER_LIVE);
    fake_status[0].state = KMOD_FREE; fake_status[0].bindings = 0;
    devices_catalog(&catalogue, &catalogue_devices);
    assert(entry("cirrus0")->state == CIUKI_DRIVER_AVAILABLE);                            /* a manifest module that is not loaded */

    /* More rows than the record holds: truncated at CIUKI_DRIVER_CATALOG_MAX, the first rows intact. */
    memset(&fake_header, 0, sizeof(fake_header)); memset(fake_modules, 0, sizeof(fake_modules));
    memset(fake_providers, 0, sizeof(fake_providers)); memset(fake_status, 0, sizeof(fake_status));
    for (unsigned m = 0; m < FAKE_MODULES; m++) { char f[16]; snprintf(f, sizeof(f), "MOD%02u.CKM", m); fake_module(m, f, CKM_NET, FAKE_PROVIDERS_PER, "p"); }
    devices_catalog(&catalogue, &catalogue_devices);
    assert(catalogue.count == CIUKI_DRIVER_CATALOG_MAX && (catalogue.flags & CIUKI_DRIVER_CATALOG_TRUNCATED));
    assert(!strcmp(catalogue.entries[0].name, "loader") && !strcmp(catalogue.entries[27].file, "MOD00.CKM"));
    assert(catalogue.entries[95].kind == CIUKI_DRIVER_KIND_MODULE && !strcmp(catalogue.entries[95].file, "MOD08.CKM"));
    /* A provider that points at a module that does not exist is skipped, never read. */
    memset(&fake_header, 0, sizeof(fake_header)); memset(fake_modules, 0, sizeof(fake_modules)); memset(fake_providers, 0, sizeof(fake_providers));
    fake_module(0, "CIRRUS.CKM", CKM_DISPLAY, 1, "cirrus");
    fake_providers[0].module = 9;
    devices_catalog(&catalogue, &catalogue_devices);
    assert(catalogue.count == 27);

    /* The call: size dispatch beside the version-3 record, header and range validation, one copy out. */
    memset(&fake_header, 0, sizeof(fake_header)); memset(fake_modules, 0, sizeof(fake_modules)); memset(fake_providers, 0, sizeof(fake_providers));
    fake_module(0, "CIRRUS.CKM", CKM_DISPLAY, 1, "cirrus"); fake_status[0].state = KMOD_FREE;
    memset(&user_catalog, 0, sizeof(user_catalog));
    user.version = CIUKI_DRIVER_CATALOG_VERSION; user.size = sizeof(user_catalog);
    unsigned c0 = copies, r0 = ranges;
    assert(devices_query(0x1000, sizeof(user_catalog)) == 0 && copies == c0 + 1 && ranges == r0 + 1);
    assert(user_catalog.version == CIUKI_DRIVER_CATALOG_VERSION && user_catalog.size == sizeof(user_catalog) && user_catalog.count == 28);
    assert(!strcmp(user_catalog.entries[27].name, "cirrus0") && user_catalog.entries[27].state == CIUKI_DRIVER_AVAILABLE);
    assert(user_catalog.generation == fake_generation + fake_completions);
    memset(&user_catalog, 0xaa, sizeof(user_catalog));                                  /* the whole record is rewritten, tail zeroed */
    assert(devices_query(0x1000, sizeof(user_catalog)) == 0 && user_catalog.entries[95].name[0] == 0 && user_catalog.reserved[2] == 0);
    c0 = copies;
    user.version = CIUKI_DRIVER_CATALOG_VERSION + 1; assert(devices_query(0x1000, sizeof(user_catalog)) == -EINVAL && copies == c0);
    user.version = CIUKI_DRIVER_CATALOG_VERSION; user.size = 8; assert(devices_query(0x1000, sizeof(user_catalog)) == -EINVAL && copies == c0);
    user.size = sizeof(user_catalog);
    accessible = 0; assert(devices_query(0x1000, sizeof(user_catalog)) == -EFAULT && copies == c0); accessible = 1;
    assert(devices_query(UINT32_MAX - 10, sizeof(user_catalog)) == -EFAULT && copies == c0);
    copy_error = -EFAULT; assert(devices_query(0x1000, sizeof(user_catalog)) == -EFAULT); copy_error = 0;
    assert(devices_query(0x1000, sizeof(user_catalog) - 1) == -EINVAL);                 /* no other size is a catalogue */
    puts("PASS devices catalogue: built-in rows of every class, module rows with states, more than 16 drivers, truncation, size dispatch");
}

/* fx-kmod K2 (directive "Disable/driver override for every bus as Windows
 * 98 does"): devices_control_target answers the control request from the
 * live snapshot with the boot admission's own rule (profile_governed). */
static void control_target_cases(void)
{
    unsigned bus = 99;
    assert(!devices_control_target(0x71000, &bus) && bus == CIUKI_BUS_LEGACY);              /* LPT1 */
    bus = 99; assert(!devices_control_target(0x72000, &bus) && bus == CIUKI_BUS_LEGACY);    /* the gameport */
    bus = 99; assert(!devices_control_target(CIUKI_DEVICE_ACCELERATOR_ID, &bus) && bus == CIUKI_BUS_LOADER);
    assert(!devices_control_target(0x30000, &bus));   /* the firmware display */
    assert(!devices_control_target(0x30002, &bus));   /* the keyboard */
    assert(devices_control_target(0x7fffe, &bus) == -ENODEV);   /* listed on no bus */
    /* every listed record: governed exactly when the boot admission governs it */
    devices_snapshot(&snapshot);
    unsigned governed = 0;
    for (unsigned i = 0; i < snapshot.count; i++) {
        const struct ciuki_device_record *d = &snapshot.devices[i];
        int e = devices_control_target(d->id, &bus);
        bool first = true;   /* a duplicated id answers for its first record, as the search does */
        for (unsigned k = 0; k < i; k++) if (snapshot.devices[k].id == d->id) first = false;
        if (!first) continue;
        assert(e == 0 && bus == d->bus_type); governed++;
    }
    assert(governed >= 6);
    struct devices_buffers *keep = devices_storage;
    devices_storage = NULL;
    assert(devices_control_target(0x71000, &bus) == -ENOMEM);
    devices_storage = keep;
    printf("PASS devices control target: %u records on every bus, boot-critical devices included, unknown ids -ENODEV\n", governed);
}
/* VirtualBox-shaped PIIX3/PIIX4 inventory, including kernel legacy rows.
 * Hardware snapshots, not hand-authored ciuki_device_records. */
static void virtualbox_inventory(struct ciuki_devices_info *out, unsigned link)
{
    static const struct pci_func rows[] = {
        {.dev=0,.vendor=0x8086,.device=0x1237,.class_code=6},
        {.dev=1,.vendor=0x8086,.device=0x7000,.class_code=6,.subclass=1},
        {.dev=1,.fn=1,.vendor=0x8086,.device=0x7111,.class_code=1,.subclass=1},
        {.dev=2,.vendor=0x15ad,.device=0x0405,.class_code=3},
        {.dev=3,.vendor=0x8086,.device=0x100e,.class_code=2,.irq_line=9,.irq_pin=1},
        {.dev=4,.vendor=0x80ee,.device=0xcafe,.class_code=8},
        {.dev=6,.vendor=0x106b,.device=0x003f,.class_code=0x0c,.subclass=3,.prog_if=0x10},
        {.dev=7,.vendor=0x8086,.device=0x7113,.class_code=6,.subclass=0x80}
    };
    static const struct netif_driver e1000 = {.name="e1000"};
    nres=npci=0;inventory_truncated=false;fake_loader=false;
    pccard_oom_visible=com_visible=lpt_visible=gameport_visible=floppy_visible=false;usb_hosts=0;
    g_boot.flags=0;g_boot.options[0]=0;
    disk=(struct ata_device){.identified=true,.channel=&channel};
    framebuffer=(struct fb_device){.present=true,.width=640,.height=480,.bpp=32};
    memset(&audio,0,sizeof(audio));memset(&ac97,0,sizeof(ac97));
    uint32_t sizes[PCI_BAR_SLOTS]={0},barflags[PCI_BAR_SLOTS]={0};
    for (unsigned i=0;i<ARRAY_SIZE(rows);i++) assert(registry_pci_add(&rows[i],sizes,barflags)>=0);
    res[nres++] = (struct resource){RES_IRQ,0,1,"timer",1,RS_ACTIVE,false};
    res[nres++] = (struct resource){RES_IRQ,8,9,"rtc",1,RS_ACTIVE,false};
    res[nres++] = (struct resource){RES_PORT,0x20,0x22,"pic",1,RS_ACTIVE,false};
    res[nres++] = (struct resource){RES_PORT,0x60,0x61,"firmware-input",1,RS_ACTIVE,false};
    input_state=(struct i8042_stats){.active=true};
    driver_state=(struct drivers_state){.initialized=true,.firmware=true};
    nic_count=1;nic_context=(struct netif){.pci=rows[4],.driver=&e1000,
        .ready=true,.running=true,.link=link,.reason="admission"};
    devices_snapshot(out);
    assert(!(out->flags&CIUKI_DEVICES_TRUNCATED) && out->count>ARRAY_SIZE(rows) && out->count<CIUKI_DEVICES_MAX);
    unsigned found=0;
    for(unsigned i=0;i<out->count;i++) {
        const struct ciuki_device_record *d=&out->devices[i];
        if(d->vendor!=0x8086 || d->device!=0x100e)continue;
        assert(d->class_id==CIUKI_DEVICE_NETWORK && d->state==CIUKI_DEVICE_READY);
        assert(!strcmp(d->driver,"e1000") && !strcmp(d->reason,"admission"));found++;
    }
    assert(found==1);
}
int main(void)
{
    pccard_oom_visible = true;
    devices_snapshot(&snapshot);
    const struct ciuki_device_record *failed_card = device(0x74010u);
    assert(failed_card && failed_card->state == CIUKI_DEVICE_ABSENT && failed_card->class_id == CIUKI_DEVICE_NETWORK);
    assert(failed_card->vendor == 0x10ec && failed_card->device == 0x8139 && !failed_card->driver[0] && !failed_card->resource_count);
    assert(strstr(failed_card->reason, "not configured"));
    for (unsigned i = 0; i < snapshot.count; i++) assert(snapshot.devices[i].id != 0x74011u);
    pccard_oom_visible = false;
    pccard_ndis_row=1;devices_snapshot(&snapshot);
    for(unsigned i=0;i<snapshot.count;i++) assert(snapshot.devices[i].id!=0x73010u);
    assert(device(CIUKI_ISA_DEVICE_BASE+17) && !strcmp(device(CIUKI_ISA_DEVICE_BASE+17)->name,"Model PC Card NIC"));
    for(unsigned i=0;i<snapshot.count;i++) assert(snapshot.devices[i].id);
    pccard_ndis_row=2;devices_snapshot(&snapshot);
    const struct ciuki_device_record *native_card=device(0x73010u);
    assert(native_card && native_card->bus_type==CIUKI_BUS_PCMCIA && native_card->bus==1 && native_card->function==0);
    pccard_ndis_row=0;
    puts("PASS PC Card Device Manager: NDIS has one package row, native function row preserved");
    struct devices_buffers *bootmap_backing=devices_storage;
    devices_storage=NULL;
    devices_snapshot(&snapshot);
    assert(snapshot.flags & CIUKI_DEVICES_TRUNCATED);
    devices_storage=bootmap_backing;
    resource_query_test();
    hardware_active=true;
    user_hardware=(struct ciuki_hardware_info){.version=3,.size=sizeof(user_hardware)};
    g_boot.memmap_source=1; g_boot.e820_count=3;
    g_boot.e820[0]=(struct ciuki_e820){.length=1024,.type=1};
    g_boot.e820[1]=(struct ciuki_e820){.length=2048,.type=4};
    g_boot.e820[2]=(struct ciuki_e820){.length=4096,.type=99};
    assert(!devices_query(0x1000,sizeof(user_hardware)));
    assert(user_hardware.cpuid_ecx==0x200 && user_hardware.cpuid_edx==0x8001);
    assert(user_hardware.memory_bytes[1]==1024 && user_hardware.memory_bytes[4]==2048 && user_hardware.memory_bytes[0]==4096);
    assert(user_hardware.memmap_count==3 && user_hardware.memmap_source==1 && user_hardware.smbios_valid);
    assert(!strcmp(user_hardware.vendor,"Fixture vendor") && !strcmp(user_hardware.bios_date,"10/22/1999"));
    user_hardware.version=2; assert(devices_query(0x1000,sizeof(user_hardware))==-EINVAL);
    user_hardware.version=3; user_hardware.size=8; assert(devices_query(0x1000,sizeof(user_hardware))==-EINVAL);
    user_hardware.size=sizeof(user_hardware); accessible=0; assert(devices_query(0x1000,sizeof(user_hardware))==-EFAULT); accessible=1;
    assert(devices_query(UINT32_MAX-8,sizeof(user_hardware))==-EFAULT);
    copy_error=-EFAULT; assert(devices_query(0x1000,sizeof(user_hardware))==-EFAULT); copy_error=0;
    assert(user_hardware.log_active && user_hardware.log_position==133000 && user_hardware.log_dropped==2 && user_hardware.log_pending_bytes==14);
    assert(user_hardware.log_ring_start==BOOTLOG_PROTECTED && user_hardware.log_limit==BOOTLOG_LIMIT);
    assert(!writes); hardware_active=false; copies=ranges=cpu_calls=0;
    puts("PASS hardware identity: version/extent/copy checks, CPUID/map/SMBIOS, no port writes");
    g_ticks = 123456; g_boot.flags = CBI_F_SERIAL_LOG; g_boot.input_policy = CBI_INPUT_FIRMWARE;
    strcpy(g_boot.options, "safe=0 serial=1 input=firmware");
    driver_state.initialized = true; driver_state.firmware = true; framebuffer.present = true;
    disk.identified = true; disk.block.quarantined = true; disk.channel = &channel; disk.generation = 27; memcpy(disk.model, "  A_B=C\001\n  \0HIDDEN_\002                    ", 40);
    nres = 4; npci = 2; inventory_generation = 5;
    res[0] = (struct resource){RES_PORT, 0x60, 0x61, "firmware-input", 11, RS_ACTIVE, false};
    res[1] = (struct resource){RES_PORT, 0x64, 0x65, "firmware-input", 12, RS_ACTIVE, false};
    res[2] = (struct resource){RES_PORT, 0x1f0, 0x1f8, "ata0", 27, RS_QUARANTINED, false};
    res[3] = (struct resource){RES_IRQ, 14, 15, "old", 28, RS_RELEASED, false};
    pci[0] = (struct pci_func){.vendor = 0x10ec, .device = 0x8139, .class_code = 2, .dev = 3, .irq_line = 11, .irq_pin = 1, .bar = {0xc001}};
    pci[1] = (struct pci_func){.vendor = 0xabcd, .device = 1, .class_code = 3, .dev = 4, .bar = {0x12345004, 1}};
    memset(&snapshot, 0xa5, sizeof(snapshot)); devices_snapshot(&snapshot);
    assert(snapshot.version == CIUKI_DEVICES_VERSION && snapshot.size == sizeof(snapshot) && snapshot.generation == 5 && snapshot.lease_count == 3);
    assert(snapshot.boot_flags == CBI_F_SERIAL_LOG && snapshot.uptime_ms == 123456);
    assert(!strcmp(snapshot.boot_options, "safe=0 serial=1 input=firmware"));
    /* fx-sshchk: the option file's line break, tabs and padding never reach the record (one display line). */
    strcpy(g_boot.options, "  safe=0\tserial=1  3d=probe\r\nnetlog=192.168.1.210\n");
    devices_snapshot(&snapshot); assert(!strcmp(snapshot.boot_options, "safe=0 serial=1 3d=probe netlog=192.168.1.210"));
    assert(!strcmp(g_boot.options, "  safe=0\tserial=1  3d=probe\r\nnetlog=192.168.1.210\n"));   /* the kernel's own copy is untouched */
    strcpy(g_boot.options, "safe=0 serial=1 input=firmware");
    cpu_calls = 0; memset(&snapshot, 0xa5, sizeof(snapshot)); devices_snapshot(&snapshot);
    assert(!strcmp(snapshot.cpu_vendor, "GenuineIntel") && !snapshot.cpu_brand[0]);
    assert(snapshot.cpu_family == 6 && snapshot.cpu_model == 11 && snapshot.cpu_stepping == 1 && cpu_calls == 3);
    assert(snapshot.cpu_signature == 0x6b1 && snapshot.cpu_brand_index == 0 && snapshot.cpu_extended_max == 0x80000000u && snapshot.build_number == 0);
    assert(snapshot.cpu_cache_source == CIUKI_CPU_CACHE_NONE && !snapshot.cpu_cache_l1d_kb && !snapshot.cpu_cache_l2_kb);
    cpu_mode = 1; memset(&snapshot, 0xa5, sizeof(snapshot)); devices_snapshot(&snapshot);   /* fx-aboutui: Pentium III-M, brand index 6, function 2 */
    assert(snapshot.cpu_signature == 0x6b1 && snapshot.cpu_brand_index == 6 && snapshot.cpu_cache_source == CIUKI_CPU_CACHE_LEAF2);
    assert(snapshot.cpu_cache_l1d_kb == 16 && snapshot.cpu_cache_l1i_kb == 16 && snapshot.cpu_cache_l2_kb == 512 && !snapshot.cpu_cache_l3_kb);
    cpu_mode = 2; extended = 1; memset(&snapshot, 0xa5, sizeof(snapshot)); devices_snapshot(&snapshot);   /* AMD: extended functions 5 and 6 */
    assert(!strcmp(snapshot.cpu_vendor, "AuthenticAMD") && snapshot.cpu_signature == 0x642 && snapshot.cpu_cache_source == CIUKI_CPU_CACHE_EXT);
    assert(snapshot.cpu_cache_l1d_kb == 64 && snapshot.cpu_cache_l1i_kb == 64 && snapshot.cpu_cache_l2_kb == 256 && snapshot.cpu_extended_max == 0x80000006u);
    cpu_mode = 0; extended = 0; memset(&snapshot, 0xa5, sizeof(snapshot)); devices_snapshot(&snapshot);
    const struct ciuki_device_record *nic = device(0x10018);
    assert(nic->class_id == CIUKI_DEVICE_NETWORK && nic->vendor == 0x10ec && nic->device == 0x8139 && !nic->driver[0]);
    assert(nic->state == CIUKI_DEVICE_FIRMWARE_FIRST && nic->resource_count == 2);
    assert(nic->resources[0].start == 0xc000 && nic->resources[0].end == 0xc000 && nic->resources[0].flags == CIUKI_RESOURCE_UNKNOWN_SIZE);
    assert(device(0x10020)->resources[0].start == 0x112345000ull);
    assert(device(0x30002)->state == CIUKI_DEVICE_FIRMWARE_FIRST && device(0x30002)->activation_seq == 3);
    assert(device(0x30002)->generation == 12 && device(0x30002)->resource_count == 2);
    assert(!memcmp(disk.model,"  A_B=C\001\n  \0HIDDEN_\002                    ",40));
    assert(device(0x40100)->state == CIUKI_DEVICE_QUARANTINED && !strcmp(device(0x40100)->name, "  A_B=C??"));
    assert(snapshot.drivers[9].bound_devices == 3 && snapshot.drivers[10].state == CIUKI_DEVICE_QUARANTINED);
    assert(!writes && flags == 0x200);
    /* f1-108 uses the existing v1 reason field; inventory cannot program
     * timings, recover DMA or change resource ownership. */
    res[2].state = RS_ACTIVE; disk.block.quarantined = false; disk.dma_enabled = true; disk.udma_mode = 5;
    struct pci_func ata_pci = {.revision=2}; channel.pci=&ata_pci;
    channel.chipset.family=ATA_CHIP_PIIX; channel.native_irq=true;
    devices_snapshot(&snapshot);
    assert(strstr(device(0x40100)->reason,"UDMA5; PIIX/ICH rev 02; PCI native"));
    /* fx-piixmwdma: a multiword DMA unit; round 2: a Linux ATA_QUIRK_NODMA
     * unit names its own reason, not the channel's last negotiation. */
    disk.mwdma = true; disk.udma_mode = 2; devices_snapshot(&snapshot);
    assert(!strcmp(device(0x40100)->reason,"MWDMA2; PIIX/ICH rev 02; PCI native"));
    static const struct ata_dma_ops bm_ops = {0};
    disk.mwdma = false; disk.dma_enabled = false; disk.quirks = ATA_QUIRK_NODMA;
    channel.dma.ops = &bm_ops; channel.chipset.reason = "identify_no_dma"; devices_snapshot(&snapshot);
    assert(!strcmp(device(0x40100)->reason,"PIO; PIIX/ICH rev 02: nodma_quirk"));
    disk.quirks = 0; devices_snapshot(&snapshot);
    assert(!strcmp(device(0x40100)->reason,"PIO; PIIX/ICH rev 02: identify_no_dma"));
    channel.dma.ops = 0; channel.chipset.reason = 0; disk.udma_mode = 5;
    disk.dma_enabled=false; disk.dma_quarantined=true; devices_snapshot(&snapshot);
    assert(strstr(device(0x40100)->reason,"PIO;")&&strstr(device(0x40100)->reason,"DMA quarantined"));
    assert(!writes && snapshot.version==CIUKI_DEVICES_VERSION && snapshot.size==sizeof(snapshot));
    disk.dma_quarantined=false; disk.block.quarantined=true; res[2].state=RS_QUARANTINED;
    memset(&channel,0,sizeof(channel)); devices_snapshot(&snapshot);
    for (unsigned i = snapshot.count; i < 64; i++) assert(!snapshot.devices[i].id && !snapshot.devices[i].name[0]);
    static const struct netif_driver nic_driver = {.name = "rtl8139"};
    nic_context = (struct netif){.pci = pci[0], .driver = &nic_driver, .ready = true,
        .running = true, .generation = 31, .reason = "ready"};
    strcpy(nic_context.owner, "net-31"); nic_count = 1;
    res[nres++] = (struct resource){RES_PORT, 0xc000, 0xc100, "net-31", 31, RS_ACTIVE, false};
    devices_snapshot(&snapshot); nic = device(0x10018);
    assert(nic->state == CIUKI_DEVICE_READY && !strcmp(nic->driver, "rtl8139") && nic->generation == 31);
    assert(nic->resources[0].end == 0xc100 && !nic->resources[0].flags);
    assert(snapshot.driver_count == 16 && snapshot.drivers[13].bound_devices == 1);
    for (unsigned i = 0; i < snapshot.count; i++) assert(strcmp(snapshot.devices[i].name, "net-31"));
    nic_context.quarantined = true; nic_context.ready = nic_context.running = false; nic_context.reason = "tx_timeout";
    devices_snapshot(&snapshot); nic = device(0x10018);
    assert(nic->state == CIUKI_DEVICE_QUARANTINED && !strcmp(nic->reason, "tx_timeout"));
    assert(snapshot.drivers[13].state == CIUKI_DEVICE_QUARANTINED);
    nic_context.quarantined = false; nic_context.reason = "invalid_bar";
    devices_snapshot(&snapshot); assert(device(0x10018)->state == CIUKI_DEVICE_ABSENT);
    nic_context.pci.fn = 1;
    devices_snapshot(&snapshot); assert(!device(0x10018)->driver[0]);
    nic_count = 0;
    gameport_visible=true;unsigned no_io=writes;devices_snapshot(&snapshot);
    assert(device(0x72000)->class_id==CIUKI_DEVICE_PORT && device(0x72000)->state==CIUKI_DEVICE_READY &&
        !strcmp(device(0x72000)->driver,"gameport") && device(0x72000)->resources[0].start==0x201 && writes==no_io);
    gameport_visible=false;
    usb_hosts = 1;
    usb_context.pci = pci[0]; usb_context.ready = true; usb_context.generation = 41;
    usb_context.reason = "ready_polling"; strcpy(usb_context.owner, "usb-41");
    usb_context.device_count = 1;
    usb_context.devices[0] = (struct usb_device){.address = 2, .vendor = 0x1234, .product = 1,
        .configured = true, .present = true, .generation = 42, .reason = "hid_ready"};
    usb_context.devices[0].hid[0] = (struct usb_hid){.endpoint = 1, .protocol = 1};
    pci[0].class_code = 0x0c; pci[0].subclass = 3;
    res[nres++] = (struct resource){RES_PORT, 0xc000, 0xc020, "usb-41", 41, RS_ACTIVE, false};
    devices_snapshot(&snapshot);
    assert(!strcmp(device(0x10018)->driver, "usb-host") && device(0x10018)->state == CIUKI_DEVICE_READY);
    assert(device(0x60000)->bus_type == CIUKI_BUS_USB && device(0x60000)->vendor == 0x1234 && device(0x60000)->generation == 42);
    static struct usb_hid_reports joystick_reports;
    joystick_reports.caps.classes=CIUKI_HID_JOYSTICK;
    usb_context.devices[0].hid[0].reports=&joystick_reports;
    devices_snapshot(&snapshot);assert(device(0x60000)->class_id==CIUKI_DEVICE_PORT &&
        !strcmp(device(0x60000)->name,"USB HID game controller") && writes==no_io);
    usb_context.devices[0].hid[0].reports=NULL;
    puts("PASS devices: native game port and USB joystick identity/resources, no probe on refresh");
    usb_context.devices[0].quarantined = true; usb_context.devices[0].reason = "hid_stall";
    devices_snapshot(&snapshot); assert(device(0x60000)->state == CIUKI_DEVICE_QUARANTINED && !strcmp(device(0x60000)->reason, "hid_stall"));
    usb_context.devices[0].quarantined=false;
    usb_context.devices[0].storage.bound=true; usb_context.devices[0].storage.ejected=true;
    usb_context.devices[0].reason="safely_removed";
    devices_snapshot(&snapshot);
    assert(device(0x60000)->class_id==CIUKI_DEVICE_DISK && device(0x60000)->state==CIUKI_DEVICE_ABSENT);
    assert(!strcmp(device(0x60000)->driver,"usb-storage") && !strcmp(device(0x60000)->reason,"safely_removed"));
    assert(usb_context.devices[0].present && usb_context.devices[0].configured);
    pci[0].prog_if=usb_context.pci.prog_if=0x20;
    usb_context.ready=false; usb_context.touched=usb_context.owned=true;
    usb_context.reason="route_only_companions_unqualified";
    devices_snapshot(&snapshot);
    assert(device(0x10018)->state==CIUKI_DEVICE_ABSENT);
    assert(!strcmp(device(0x10018)->reason,"route_only_companions_unqualified"));
    pci[0].prog_if=usb_context.pci.prog_if=0;
    usb_context.ready=true; usb_context.reason="ready_polling";
    usb_context.inventory.parent_locator=0x80001d07;
    devices_snapshot(&snapshot);
    assert(strstr(device(0x10018)->reason,"companion of 00:1d.7"));
    usb_context.inventory.parent_locator=0;
    usb_hosts = 0; pci[0].class_code = 2; pci[0].subclass = 0; /* pci[0] is the NIC again for the later catalogue checks */
    pci[2]=(struct pci_func){.vendor=0x1274,.device=0x5000,.class_code=4,.subclass=1,.dev=5,.irq_line=11,.irq_pin=1,.bar={0xd001}};
    npci=3; audio.backend_pci=pci[2]; audio.backend_name="es137x"; audio.backend_touched=true; audio.ready=true;
    audio.reason="ready"; audio.caps.generation=41;
    res[nres++]=(struct resource){RES_PORT,0xd000,0xd040,"es137x",41,RS_ACTIVE,false};
    devices_snapshot(&snapshot);
    assert(device(0x10028)->class_id==CIUKI_DEVICE_SOUND && !strcmp(device(0x10028)->driver,"es137x"));
    assert(device(0x10028)->generation==41 && device(0x10028)->state==CIUKI_DEVICE_READY && device(0x10028)->resources[0].end==0xd040);
    audio_dma.kind=AUDIO_ES1371; audio_dma.state.codec_id=0x414c4761; audio_dma.state.rate=48000;
    ac97_codec_policy_init(&audio_dma.codec,&pci[2],audio_dma.state.codec_id,0,1);
    unsigned io_before=writes; devices_snapshot(&snapshot);
    assert(strstr(device(0x10028)->name,"ALC655 (414c4761)") && strstr(device(0x10028)->reason,"fixed48") && writes==io_before);
    assert(strstr(device(0x10028)->reason,"mix=9f1f/9f1f") && strstr(device(0x10028)->reason,"EAPD=0"));
    assert(snapshot.driver_count==16 && !strcmp(snapshot.drivers[11].name,"es137x") && snapshot.drivers[11].bound_devices==1);
    for (unsigned i=0;i<snapshot.count;i++) assert(strcmp(snapshot.devices[i].name,"es137x"));
    audio.ready=false; audio.quarantined=true; audio.reason="stop_unproved";
    devices_snapshot(&snapshot); assert(device(0x10028)->state==CIUKI_DEVICE_QUARANTINED && snapshot.drivers[11].state==CIUKI_DEVICE_QUARANTINED);
    pci[2].vendor=0x125d; pci[2].device=0x1978; pci[2].sub_vendor=0x0e11; pci[2].sub_device=0xb112;
    audio.backend_pci=pci[2]; audio.backend_name="ess1978"; res[nres-1].owner="ess1978";
    audio_dma.kind=AUDIO_MAESTRO2E;
    devices_snapshot(&snapshot);
    assert(!strcmp(device(0x10028)->driver,"ess1978") && device(0x10028)->state==CIUKI_DEVICE_QUARANTINED);
    assert(snapshot.driver_count==16 && !strcmp(snapshot.drivers[11].name,"ess1978") && snapshot.drivers[11].bound_devices==1);
    for (unsigned i=0;i<snapshot.count;i++) assert(strcmp(snapshot.devices[i].name,"ess1978"));
    pci[2].vendor=0x1102; pci[2].device=2;
    audio.backend_pci=pci[2]; audio.backend_name="emu10k1"; audio.quarantined=false;
    audio_dma.kind=AUDIO_EMU10K1;
    res[nres-1].owner="emu10k1"; res[nres-1].end=0xd020;
    audio.ready=true; audio.reason="ready";
    devices_snapshot(&snapshot);
    assert(device(0x10028)->state==CIUKI_DEVICE_READY && !strcmp(device(0x10028)->driver,"emu10k1"));
    assert(device(0x10028)->resources[0].end==0xd020 && snapshot.drivers[11].bound_devices==1);
    for (unsigned i=0;i<snapshot.count;i++) assert(strcmp(snapshot.devices[i].name,"emu10k1"));
    audio.ready=false; audio.backend_touched=false; audio.reason="routing_unqualified";
    devices_snapshot(&snapshot);
    assert(device(0x10028)->state==CIUKI_DEVICE_ABSENT && !strcmp(device(0x10028)->driver,"emu10k1"));
    assert(!strcmp(device(0x10028)->reason,"routing_unqualified"));
    audio.backend_touched=true; audio.quarantined=true; audio.reason="stop_unproved";
    devices_snapshot(&snapshot);
    assert(device(0x10028)->state==CIUKI_DEVICE_QUARANTINED && !strcmp(device(0x10028)->reason,"stop_unproved"));
    puts("PASS devices: EMU sound binding, exact lease, pre-activation refusal and retained quarantine without extra device rows");
    pci[2].vendor=0x13f6; pci[2].device=0x111; audio.backend_pci=pci[2];
    audio.backend_name="cmipci"; audio.ready=true; audio.quarantined=false; audio.reason="ready";
    audio_dma.kind=AUDIO_CMIPCI;
    res[nres-1].owner="cmipci"; res[nres-1].end=0xd100;
    devices_snapshot(&snapshot);
    assert(device(0x10028)->class_id==CIUKI_DEVICE_SOUND && !strcmp(device(0x10028)->driver,"cmipci"));
    assert(snapshot.driver_count==16 && !strcmp(snapshot.drivers[11].name,"cmipci") && snapshot.drivers[11].bound_devices==1);
    assert(device(0x10028)->resources[0].end==0xd100);
    for (unsigned i=0;i<snapshot.count;i++) assert(strcmp(snapshot.devices[i].name,"cmipci"));
    audio.ready=false; audio.quarantined=true; audio.reason="stop_unproved";
    devices_snapshot(&snapshot); assert(device(0x10028)->state==CIUKI_DEVICE_QUARANTINED && snapshot.drivers[11].state==CIUKI_DEVICE_QUARANTINED);
    pci[2]=(struct pci_func){.vendor=0x1073,.device=0x0012,.class_code=4,.subclass=1,.dev=5,.irq_line=11,.irq_pin=1,.bar={0xe1000000}};
    audio.backend_pci=pci[2]; audio.backend_name="ymfpci"; audio.ready=true; audio.quarantined=false;
    audio_dma.kind=AUDIO_YMFPCI;
    res[nres-1]=(struct resource){RES_MMIO,0xe1000000,0xe1008000,"ymfpci",41,RS_ACTIVE,false};
    devices_snapshot(&snapshot);
    assert(!strcmp(device(0x10028)->driver,"ymfpci") && device(0x10028)->state==CIUKI_DEVICE_READY);
    assert(device(0x10028)->resources[0].start==0xe1000000 && device(0x10028)->resources[0].end==0xe1008000);
    assert(snapshot.driver_count==16 && !strcmp(snapshot.drivers[11].name,"ymfpci") && snapshot.drivers[11].bound_devices==1);
    for (unsigned i=0;i<snapshot.count;i++) assert(strcmp(snapshot.devices[i].name,"ymfpci"));
    audio.ready=false; audio.quarantined=true;
    devices_snapshot(&snapshot); assert(device(0x10028)->state==CIUKI_DEVICE_QUARANTINED);
    audio.quarantined=false; audio.backend_touched=false; audio.reason="routing_unqualified";
    devices_snapshot(&snapshot);
    assert(device(0x10028)->state==CIUKI_DEVICE_ABSENT && !strcmp(device(0x10028)->reason,"routing_unqualified"));
    assert(!strcmp(device(0x10028)->driver,"ymfpci"));
    audio.backend_touched=true;
    audio.backend_pci=(struct pci_func){0}; audio.backend_name="sb16"; audio.ready=true; audio.quarantined=false;
    devices_snapshot(&snapshot); assert(device(0x50001)->bus_type==CIUKI_BUS_LEGACY && !strcmp(device(0x50001)->name,"Creative Sound Blaster 16"));
    assert(!strcmp(snapshot.drivers[11].name,"sb16") && snapshot.drivers[11].bound_devices==1);
    audio.backend_pci=pci[2]; audio.backend_name="ac97"; audio.backend_touched=false; audio.ready=false;
    ac97.pci=pci[2]; ac97.codec_id=0x574d4c13; ac97.failure.access="codec_route_unsupported";
    audio.reason="codec_quirks"; devices_snapshot(&snapshot);
    assert(strstr(device(0x10028)->name,"WM9713/14") && strstr(device(0x10028)->reason,"codec_route_unsupported") && strstr(device(0x10028)->reason,"unverified"));
    assert(device(0x10028)->state==CIUKI_DEVICE_ABSENT && writes==io_before);
    memset(&ac97,0,sizeof(ac97)); memset(&audio_dma,0,sizeof(audio_dma));
    memset(&audio,0,sizeof(audio)); npci=2; nres--;
    com_inventory();
    second_nic_catalogue();
    extended = 1; devices_snapshot(&snapshot); assert(!strcmp(snapshot.cpu_brand, "Synthetic Pentium III CPU"));
    volume_locked=true;devices_snapshot(&snapshot);
    assert(device(0x41002)->state==CIUKI_DEVICE_QUARANTINED && !strcmp(device(0x41002)->driver,"fat"));
    assert(!strcmp(device(0x41002)->reason,"chain_bounds; cluster=8192; file=BOOT.LOG"));
    volume_locked=false;
    puts("PASS devices: live read-only volume reason/file/cluster reaches the unchanged inventory ABI");
    floppy_visible=true;floppy_state.ready=true;floppy_state.reason="fdc_ready";
    floppy_state.drive[0].present=true;floppy_state.drive[0].owner=FDC_NATIVE;
    floppy_state.drive[0].block.media_generation=7;
    devices_snapshot(&snapshot);assert(device(0x40200)->state==CIUKI_DEVICE_READY);
    assert(device(0x40201)->class_id==CIUKI_DEVICE_DISK && device(0x40201)->generation==7);
    assert(!strcmp(device(0x40201)->reason,"Native media lease."));
    floppy_state.quarantined=true;floppy_state.drive[0].block.quarantined=true;
    floppy_state.reason="fdc_stop_unproved";devices_snapshot(&snapshot);
    assert(device(0x40200)->state==CIUKI_DEVICE_QUARANTINED && device(0x40201)->state==CIUKI_DEVICE_QUARANTINED);
    floppy_visible=false;
    puts("PASS devices: FDC/drive/media lease and quarantine are retained facts; no refresh probe");
    /* Count cap and zeroed tail: more unique owners/PCI than device slots. */
    static char owners[64][16]; nres = 64; npci = 32;
    for (unsigned i = 0; i < 64; i++) { snprintf(owners[i], sizeof(owners[i]), "owner-%u", i); res[i] = (struct resource){RES_PORT, i * 2, i * 2 + 1, owners[i], i + 1, RS_CLAIMED, false}; }
    for (unsigned i = 0; i < 32; i++) pci[i] = (struct pci_func){.vendor = 1, .device = 1, .dev = i};
    devices_snapshot(&snapshot); assert(snapshot.count == 64 && snapshot.lease_count == 64 && snapshot.flags & CIUKI_DEVICES_TRUNCATED);
    assert(!registry_activate(0, 1)); devices_snapshot(&snapshot); assert(snapshot.generation == 6);
    /* Validate arguments/full writable extent before changing any user byte. */
    user.version = CIUKI_DEVICES_VERSION; user.size = sizeof(user); unsigned c0 = copies, r0 = ranges;
    assert(devices_query(0x1000, sizeof(user) - 1) == -EINVAL && copies == c0 && ranges == r0);
    assert(devices_query(UINT32_MAX - 10, sizeof(user)) == -EFAULT && copies == c0);
    accessible = 0; assert(devices_query(0x1000, sizeof(user)) == -EFAULT && copies == c0); accessible = 1;
    user.version = CIUKI_DEVICES_VERSION+1; assert(devices_query(0x1000, sizeof(user)) == -EINVAL && copies == c0);
    user.version = CIUKI_DEVICES_VERSION; user.size = 8; assert(devices_query(0x1000, sizeof(user)) == -EINVAL && copies == c0);
    user.size = sizeof(user); assert(!devices_query(0x1000, sizeof(user)) && copies == c0 + 1 && user.count == 64);
    copy_error = -EFAULT; assert(devices_query(0x1000, sizeof(user)) == -EFAULT);
    copy_error = 0; cpu_hook = change_generation; changes = 1;
    assert(!devices_query(0x1000, sizeof(user)) && !changes && user.generation == registry_generation());
    changes = 100; c0 = copies;
    assert(devices_query(0x1000, sizeof(user)) == -EAGAIN && copies == c0);
    user_firmware = (struct ciuki_firmware_page){.version = 2, .size = sizeof(user_firmware)};
    accessible = 0; assert(devices_query(0x1000, sizeof(user_firmware)) == -EFAULT && !firmware_queries); accessible = 1;
    assert(devices_query(UINT32_MAX - 8, sizeof(user_firmware)) == -EFAULT && !firmware_queries);
    user_firmware.version = 1; assert(devices_query(0x1000, sizeof(user_firmware)) == -EINVAL && copies == c0);
    user_firmware.version = 2; user_firmware.reserved = 1;
    assert(devices_query(0x1000, sizeof(user_firmware)) == -EINVAL && copies == c0);
    user_firmware.reserved = 0; user_firmware.generation = 99;
    assert(devices_query(0x1000, sizeof(user_firmware)) == -EAGAIN && copies == c0);
    user_firmware.generation = 0; assert(!devices_query(0x1000, sizeof(user_firmware)) && copies == c0 + 1);
    assert(!strcmp(user_firmware.records[0].hid, "PNP0303") && user_firmware.generation == 7 && !user_firmware.records[3].hid[0]);
    copy_error = -EFAULT; assert(devices_query(0x1000, sizeof(user_firmware)) == -EFAULT);
    copy_error = 0;
    nres=0; npci=0; inventory_truncated=false; lpt_visible=true; gameport_visible=true;
    res[nres++]=(struct resource){RES_PORT,0x378,0x380,"lpt1",90,RS_ACTIVE,false};
    res[nres++]=(struct resource){RES_PORT,0x920,0x923,"lpt1",91,RS_ACTIVE,false};
    res[nres++]=(struct resource){RES_DMA,1,2,"lpt1",92,RS_ACTIVE,false};
    res[nres++]=(struct resource){RES_IRQ,7,8,"lpt1",94,RS_ACTIVE,false};
    /* fx-pirq: the lines PCI steering holds are one legacy row, as Windows 98 shows its holder. */
    res[nres++]=(struct resource){RES_IRQ,10,11,"pci-steering",95,RS_CLAIMED,true};
    res[nres++]=(struct resource){RES_IRQ,11,12,"pci-steering",96,RS_CLAIMED,true};
    lpt_record=(struct ciuki_lpt_status){.number=1,.base=0x378,.base_hi=0x920,.origin=CIUKI_LPT_PNP,
        .flags=CIUKI_LPT_READY|CIUKI_LPT_OPEN|CIUKI_LPT_VM|CIUKI_LPT_RAW,.generation=93,
        .capabilities=31,.owner_id=2,.owner_generation=9,.dma_channel=1};
    devices_snapshot(&snapshot);
    const struct ciuki_device_record *lpt=device(0x71000);
    assert(device(0x72000) && !strcmp(device(0x72000)->driver,"gameport"));
    assert(lpt!=device(0x72000)); /* both classes retain distinct inventory IDs */
    assert(lpt && lpt->class_id==CIUKI_DEVICE_PORT && lpt->state==CIUKI_DEVICE_READY);
    assert(lpt->resource_count==4 && lpt->resources[0].end==0x380 && lpt->resources[1].start==0x920);
    assert(lpt->resources[3].type==RES_IRQ && lpt->resources[3].start==7);
    assert(lpt->generation==93 && strstr(lpt->reason,"VM raw") && strstr(lpt->reason,"2:9"));
    const struct ciuki_device_record *holder=device(0x20000u+4);
    assert(!strcmp(holder->name,"IRQ holder for PCI steering") && !strcmp(holder->driver,"pci-inventory"));
    assert(holder->bus_type==CIUKI_BUS_LEGACY && holder->state==CIUKI_DEVICE_READY && holder->resource_count==2);
    assert(holder->resources[0].type==RES_IRQ && holder->resources[0].start==10 && holder->resources[1].start==11);
    for (unsigned i=0;i<snapshot.count;i++) assert(snapshot.devices[i].id!=0x20000u+5); /* one row for both lines */
    bool driver=false;
    for (unsigned i=0;i<snapshot.driver_count;i++) if (!strcmp(snapshot.drivers[i].name,"lpt"))
        { assert(snapshot.drivers[i].bound_devices==1); driver=true; }
    assert(driver);
    lpt_record.flags=CIUKI_LPT_QUARANTINED;
    devices_snapshot(&snapshot); assert(device(0x71000)->state==CIUKI_DEVICE_QUARANTINED);
    puts("PASS devices LPT: separate extents, DMA, raw VM owner/generation, driver catalogue and quarantine");
    catalogue_cases();
    control_target_cases();
    virtualbox_inventory(&snapshot,NET_LINK_UP);
    printf("PASS VirtualBox-shaped inventory: %u/%u records, bound e1000 READY\n",snapshot.count,CIUKI_DEVICES_MAX);
    virtualbox_inventory(&snapshot,NET_LINK_DOWN);
    assert(!writes);
    puts("PASS devices: retained registry, PCI/64-bit BARs, NIC binding/readiness/quarantine/failure, quarantine, firmware leases, CPUID, zeroed marshalling and bounds");
    fflush(stdout);
    return 0;
}
