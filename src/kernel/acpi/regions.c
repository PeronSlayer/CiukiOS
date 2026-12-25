/* Generation-aware delegation into the existing authority; no claims made.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "internal.h"
#include "acclib.h"
#include <ciuki/registry.h>
#include "device.h"
#include <ciuki/acpi_nodes.h>
static struct {
    bool used;
    unsigned space;
    int handle;
    uint32_t generation;
    ACPI_PCI_ID pci;
} grants[16];
static bool owner(const struct resource *r)
{ return r && r->owner && (!strcmp(r->owner, "acpi-inventory") || !strcmp(r->owner, "acpi-power")) && r->state == RS_ACTIVE; }
void fw_regions_reset(void) { memset(grants, 0, sizeof(grants)); }
/* fx-intelops round 2, lead decision 4b: the bound Intel IGD's OpRegion and
 * its ASLE (E4h) and SWSCI (E8h) configuration dwords. Linux leaves AML
 * free to touch any memory and configuration space (drivers/acpi/osl.c);
 * the firmware's IGD handlers need exactly these: the SWSCI GPE method
 * (_Lxx -> GFX0.GSCI, intel_opregion.c swsci 315-325 raises it) and the
 * ASLE requests of _BCM/_DOS/hotkey methods read and write the mailboxes
 * in the OpRegion (SystemMemory at ASLS) and the two configuration dwords
 * (IGD OpRegion spec, "SWSCI" and "ASLE"). Granted by the display owner
 * while the i915 module drives the display (intel2d/driver.c), revoked
 * when it gives the display back; every other refusal stays. */
static struct { volatile uint32_t active; ACPI_PCI_ID pci; uint32_t base, bytes; } igd;
int acpi_igd_grant(unsigned bus, unsigned devfn, uint32_t opregion, uint32_t bytes)
{
    if (bus > 255 || devfn > 255 || !opregion || !bytes || bytes > 0x10000u || opregion > UINT32_MAX - bytes)
        return -22;
    __atomic_store_n(&igd.active, 0, __ATOMIC_RELEASE);
    igd.pci = (ACPI_PCI_ID){.Segment = 0, .Bus = (UINT16)bus, .Device = (UINT16)(devfn >> 3), .Function = (UINT16)(devfn & 7u)};
    igd.base = opregion; igd.bytes = bytes;
    __atomic_store_n(&igd.active, 1, __ATOMIC_RELEASE);
    return 0;
}
void acpi_igd_revoke(void) { __atomic_store_n(&igd.active, 0, __ATOMIC_RELEASE); }
bool fw_igd_memory(uint64_t a, uint64_t n)
{
    return __atomic_load_n(&igd.active, __ATOMIC_ACQUIRE) && n && a >= igd.base && a - igd.base <= igd.bytes &&
           n <= igd.bytes - (a - igd.base);
}
bool fw_igd_config(const ACPI_PCI_ID *pci, uint64_t a, unsigned width)
{
    return __atomic_load_n(&igd.active, __ATOMIC_ACQUIRE) && pci && !pci->Segment && pci->Bus == igd.pci.Bus &&
           pci->Device == igd.pci.Device && pci->Function == igd.pci.Function && a >= 0xe4 && a + width / 8 <= 0xec;
}
int fw_region_grant(unsigned space, int handle, uint32_t generation, const ACPI_PCI_ID *pci)
{
    if (space > 2 || handle < 0 || !registry_valid(handle, generation)) return -22;
    const struct resource *r = registry_get(handle);
    if (!owner(r) || r->generation != generation || r->type != (space == 1 ? RES_MMIO : RES_PORT)) return -22;
    if (space == 2 && (!pci || pci->Segment || pci->Bus > 255 || pci->Device > 31 || pci->Function > 7 ||
                      r->start > 0xcf8 || r->end < 0xd00)) return -22;
    for (unsigned i = 0; i < 16; i++) if (!grants[i].used) {
        grants[i].used = true; grants[i].space = space; grants[i].handle = handle;
        grants[i].generation = generation; if (pci) grants[i].pci = *pci; return 0;
    }
    return -28;
}
bool fw_region_check(unsigned space, uint64_t a, unsigned width, const ACPI_PCI_ID *pci)
{
    if (space > 2 || (width != 8 && width != 16 && width != 32 && (width != 64 || space != 1))) return false;
    uint64_t end = a + width / 8;
    if (a > UINT32_MAX || end > (space == 0 ? 65536ull : space == 2 ? 256ull : UINT32_MAX)) return false;
    if (space == 2 && (!pci || pci->Segment || pci->Bus > 255 || pci->Device > 31 || pci->Function > 7 || a % (width / 8))) return false;
    if ((space == 2 && fw_igd_config(pci, a, width)) || (space == 1 && fw_igd_memory(a, width / 8))) return true;
    for (unsigned i = 0; i < 16; i++) if (grants[i].used && grants[i].space == space) {
        if (!registry_valid(grants[i].handle, grants[i].generation)) continue;
        const struct resource *r = registry_get(grants[i].handle);
        if (!owner(r) || r->generation != grants[i].generation) continue;
        if (space == 2) {
            if (memcmp((void *)pci, &grants[i].pci, sizeof(*pci))) continue;
            bool present = false;
            for (unsigned k = 0; k < pci_count(); k++) {
                const struct pci_func *p = pci_get(k);
                if (p && p->bus == pci->Bus && p->dev == pci->Device && p->fn == pci->Function) present = true;
            }
            if (present && r->start <= 0xcf8 && r->end >= 0xd00) return true;
        } else if (r->start <= a && r->end >= end) return true;
    }
    return space==0 && fw_device_port(a,width);
}

/* A CM _SRS/_DIS transaction may address firmware configuration ports
 * outside the device's assigned I/O windows (for example Super I/O index
 * and data ports). Lend only previously unowned bytes, on the worker that
 * entered this scope. The ordinary region policy remains in effect for
 * memory/PCI and for every other AML evaluation. */
struct config_port { struct config_port *next;int handle;gen_t generation; };
static struct config_port *config_ports;
static bool configuring;
static uint64_t configuring_thread;
int registry_claim(enum res_type,uint32_t,uint32_t,const char *,bool) __attribute__((weak));
int registry_activate(int,gen_t) __attribute__((weak));
int registry_quiesce(int,gen_t,registry_idle_proof_fn) __attribute__((weak));
int registry_release(int,gen_t) __attribute__((weak));
int registry_quarantine(int,gen_t) __attribute__((weak));
int fw_device_ports_begin(void)
{
    if(!fw_os) return -95;
    uint32_t flags=fw_os->lock();
    if(configuring || config_ports) { fw_os->unlock(flags);return -16; }
    configuring=true;configuring_thread=fw_os->thread();fw_os->unlock(flags);return 0;
}
static bool config_idle(int handle,gen_t generation)
{ (void)handle;(void)generation;return !configuring; /* synchronous PIO, worker has returned from AML */ }
void fw_device_ports_end(bool safe)
{
    configuring=false;
    while(config_ports) {
        struct config_port *p=config_ports;config_ports=p->next;
        if(safe && registry_quiesce && registry_release && !registry_quiesce(p->handle,p->generation,config_idle))
            (void)registry_release(p->handle,p->generation);
        else if(registry_quarantine) (void)registry_quarantine(p->handle,p->generation);
        fw_os->free(p);
    }
}
bool fw_device_port(uint64_t a,unsigned width)
{
    if(!configuring || configuring_thread!=fw_os->thread() || a>65535 ||
       (width!=8 && width!=16 && width!=32) || width/8u>65536-a) return false;
    /* A byte index write followed by a word/dword access must not collide
     * with this same transaction's narrower lease. Claim each uncovered
     * byte; the native operation still runs only after the whole span fits. */
    if(width>8) {
        for(unsigned i=0;i<width/8u;i++) if(!fw_device_port(a+i,8)) return false;
        return true;
    }
    for(struct config_port *p=config_ports;p;p=p->next) {
        const struct resource *r=registry_get((unsigned)p->handle);
        if(registry_valid(p->handle,p->generation) && r && r->state==RS_ACTIVE && r->start<=a && r->end>=a+width/8u) return true;
    }
    if(!registry_claim || !registry_activate || !registry_release || !registry_quiesce || !registry_quarantine) return false;
    struct config_port *p=fw_os->alloc(sizeof(*p));if(!p) return false;
    int handle=registry_claim(RES_PORT,(uint32_t)a,(uint32_t)a+width/8u,"acpi-config",false);
    if(handle<0) { fw_os->free(p);return false; }
    const struct resource *r=registry_get((unsigned)handle);
    if(!r) { fw_os->free(p);return false; }
    p->handle=handle;p->generation=r->generation;p->next=config_ports;config_ports=p;
    if(registry_activate(handle,p->generation)) return false;
    return true;
}
