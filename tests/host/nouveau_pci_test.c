/* SPDX-License-Identifier: MIT
 * Production PCI services with conventional config/W1C/D3 reset behavior.
 * No access to actual host PCI or privileged instructions. */
#include "port.h"
#include "nouveau_drv.h"
extern int printf(const char *, ...);
extern void abort(void);
#define CHECK(x) do { if (!(x)) { printf("FAIL PCI line %u: %s\n", __LINE__, #x); abort(); } } while (0)
static struct ciuki_nv_port port;
static u8 config[2][256];
static unsigned reads, writes, mmio, disabled, delay, refuse, fail_write, fail_read;
static unsigned offsets[128], widths[128];
static void put(unsigned which, unsigned at, unsigned width, u32 v)
{ for (unsigned i=0; i<width; i++) config[which][at+i] = v >> (8*i); }
static u32 get(unsigned which, unsigned at, unsigned width)
{ u32 v=0; for (unsigned i=0; i<width; i++) v |= (u32)config[which][at+i] << (8*i); return v; }
static int rd(void *ctx, u16 bdf, unsigned at, unsigned width, u32 *v)
{
    (void)ctx; reads++;
    if (fail_read || (bdf != 0x100 && bdf != 1)) return -ENODEV;
    *v=get(bdf==1,at,width); return 0;
}
static int wr(void *ctx, u16 bdf, unsigned at, unsigned width, u32 value)
{
    (void)ctx; CHECK(bdf==0x100 && writes<ARRAY_SIZE(offsets));
    offsets[writes]=at; widths[writes++]=width;
    if (fail_write) return -EIO;
    /* PMCSR status W1C. On return to D0, model loss of header registers. */
    if (at==0x44) {
        value=(value&~0x8000u) | (get(0,at,2)&~value&0x8000u);
        if (!refuse && !(value&3)) {
            put(0,4,2,0); put(0,0x10,4,0); put(0,0x14,4,0); put(0,0x50,2,0);
        }
    }
    if (!refuse) put(0,at,width,value);
    return 0;
}
static void wait_us(void *ctx, unsigned us) { (void)ctx; delay+=us; }
static int master(void *ctx, int on) { (void)ctx; CHECK(!on); disabled++; return 0; }
static void regwrite(void *ctx, u32 at, u32 value) { (void)ctx;(void)at;(void)value;mmio++; }
static const struct nv_mesa_io io = {.pci_read=rd,.pci_write=wr,.delay_us=wait_us,.bus_master=master,.write=regwrite};
static void init(void)
{
    memset(&port,0,sizeof(port));memset(config,0,sizeof(config));
    port.io=&io;port.pdev=(struct pci_dev){.bdf=0x100,.vendor=0x10de,.device=0x200};
    reads=writes=mmio=disabled=delay=refuse=fail_read=fail_write=0;
    put(0,0,4,0x020010de);put(1,0,4,0x01a410de);put(1,8,4,0x06000000);
    put(0,4,2,7);put(0,6,2,0xf910);put(0,0x34,1,0x40);
    put(0,0x40,2,1);put(0,0x44,2,0x8100); /* PM, status + PME enable */
    put(0,0x10,4,0xf0000000);put(0,0x14,4,0xe0000008);
    put(0,0x0c,2,0x408);put(0,0x3c,1,11);
    ciuki_nv_current=&port;
}
static void cycle(void)
{
    init();u16 status=get(0,6,2);
    CHECK(pci_find_capability(&port.pdev,1)==0x40);
    CHECK(!pci_save_state(&port.pdev) && port.pdev.state_saved);
    CHECK(pci_set_power_state(&port.pdev,PCI_D3hot)==-EBUSY && !writes);
    pci_disable_device(&port.pdev);CHECK(get(0,4,2)==0 && get(0,6,2)==status);
    CHECK(!pci_set_power_state(&port.pdev,PCI_D3hot) && delay==10000 && get(0,0x44,2)==0x8103);
    CHECK(port.pci_d3 && pci_enable_device(&port.pdev)==-EBUSY);
    unsigned suspended_writes=writes;pci_restore_state(&port.pdev);
    CHECK(writes==suspended_writes && port.pdev.state_saved);
    CHECK(!pci_set_power_state(&port.pdev,PCI_D0) && !port.pci_d3 && delay==20000 && get(0,0x44,2)==0x8000);
    unsigned first=writes;
    pci_restore_state(&port.pdev);CHECK(!port.lost && !port.pdev.state_saved);
    CHECK(get(0,0x10,4)==0xf0000000 && get(0,0x14,4)==0xe0000008 && get(0,4,2)==7 && get(0,6,2)==status);
    CHECK(writes>=first+3 && offsets[writes-1]==4 && widths[writes-1]==2);
    CHECK(!pci_enable_device(&port.pdev) && !mmio && !disabled);
    struct pci_dev *peer=pci_get_bus_and_slot(0,1);
    CHECK(peer && peer->vendor==0x10de && peer->class==0x60000 && peer==pci_get_bus_and_slot(0,1));
    u32 value;CHECK(!pci_read_config_dword(peer,0,&value) && value==0x01a410de);
    CHECK(pci_write_config_dword(peer,0x7c,0)==-EACCES && !port.lost);
    CHECK(!pci_get_bus_and_slot(0,5) && !pci_get_bus_and_slot(256,0));
    pci_dev_put(peer);CHECK(port.pci_peer_count==1);
    CHECK(pci_read_config_dword(&port.pdev,255,&value)==-EINVAL && !port.lost);
    CHECK(pci_read_config_word(&port.pdev,1,NULL)==-EINVAL);
    CHECK(pci_set_power_state(&port.pdev,1)==-EINVAL);
    printf("PCI: D3 reset, D0 restore, BAR-before-command, W1C preservation, peer identity and read-only authority PASS\n");
}
static void capabilities(void)
{
    init();put(0,0x40,2,0x4801);put(0,0x48,2,0x6007);put(0,0x4a,2,0x1234);
    put(0,0x60,2,0x10);put(0,0x62,2,0x41);
    for(unsigned at=0x68;at<=0x7c;at+=8)put(0,at,2,0x42);
    CHECK(!pci_save_state(&port.pdev) && port.pdev.saved_cap_count==5);
    pci_disable_device(&port.pdev);put(0,0x4a,2,0);put(0,0x68,2,0);
    pci_restore_state(&port.pdev);CHECK(get(0,0x4a,2)==0x1234 && get(0,0x68,2)==0x42 && !port.lost);
    init();put(0,0x40,2,0x4002);CHECK(!pci_find_capability(&port.pdev,1) && !port.lost && !disabled && !mmio);
    init();put(0,0x34,1,0x41);CHECK(pci_find_capability(&port.pdev,1)==0x40 && !port.lost && !mmio);
    init();put(0,6,2,0);CHECK(pci_set_power_state(&port.pdev,PCI_D0)==-ENODEV && !port.lost);
    printf("PCI: PCI-X/PCIe controls restored, cyclic list bounded without rejecting GPU, reserved pointer bits ignored, absent PM refused PASS\n");
}
static void faults(void)
{
    for(unsigned mode=0;mode<4;mode++) {
        init();CHECK(!pci_save_state(&port.pdev));pci_disable_device(&port.pdev);
        if(mode==0)fail_read=1;
        if(mode==1)fail_write=1;
        if(mode==2)refuse=1;
        if(mode==3)put(0,0,4,0xffffffff);
        CHECK(pci_set_power_state(&port.pdev,PCI_D3hot)<0 && port.lost && disabled==1 && !mmio);
        unsigned old=reads;pci_restore_state(&port.pdev);CHECK(reads==old && port.pdev.state_saved);
    }
    init();CHECK(!pci_save_state(&port.pdev));pci_disable_device(&port.pdev);
    put(0,0x10,4,0);refuse=1;pci_restore_state(&port.pdev);
    CHECK(port.lost && port.pdev.state_saved && disabled==1 && !mmio && !(get(0,4,2)&7));
    printf("PCI: failed read/write, vanished function, refused D3 and failed BAR restore retain state without MMIO PASS\n");
}
static void access_guards(void)
{
    for (unsigned lost=0;lost<2;lost++) {
        init();port.lost=lost;port.pci_d3=!lost;
        u32 word=0x12345678, output=0;
        CHECK(ciuki_nv_ioread32(&word)==0xffffffff && ciuki_nv_ioread16(&word)==0xffff && ciuki_nv_ioread8(&word)==0xff);
        ciuki_nv_iowrite32(0,&word);ciuki_nv_iowrite16(0,&word);ciuki_nv_iowrite8(0,&word);
        ciuki_nv_memcpy_fromio(&output,&word,sizeof(word));CHECK(output==0xffffffff);
        ciuki_nv_memcpy_toio(&word,&output,sizeof(word));ciuki_nv_memset_io(&word,0,sizeof(word));
        CHECK(word==0x12345678);ciuki_nv_wait_step();CHECK(!mmio && !writes);
        /* These must refuse before dereferencing this deliberately empty
         * device's timer engine or invoking a callback. A fixed all-ones
         * PTIMER value alone would leave original wait loops spinning. */
        struct drm_device dev={0};
        CHECK(!nouveau_wait_eq(&dev,1000,0,0,0));
        CHECK(!nouveau_wait_ne(&dev,1000,0,0,0));
        CHECK(!nouveau_wait_cb(&dev,1000,NULL,NULL));
        u64 t=nv04_timer_read(&dev);CHECK(nv04_timer_read(&dev)>t && !mmio);
        CHECK(__nouveau_fence_wait(NULL,NULL,false,false)==(lost ? -EIO : -EBUSY));
    }
    init();CHECK(!pci_save_state(&port.pdev));pci_disable_device(&port.pdev);port.irq_routed=1;
    CHECK(pci_set_power_state(&port.pdev,PCI_D3hot)==-EBUSY && !port.pci_d3 && !port.lost);
    printf("PCI: D3/failed-device scalar/block I/O and all original register/callback/fence waits refused; detached IRQ required before D3 PASS\n");
}
int main(void) { cycle();capabilities();faults();access_guards();ciuki_nv_current=NULL;return 0; }
