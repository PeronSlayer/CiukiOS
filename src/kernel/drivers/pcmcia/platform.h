/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the narrow platform boundary of the PC Card / CardBus port
 * (docs/design/pccard-cardbus.md). The unchanged Linux v6.12 units and the
 * compat layer (pcmcia_linux.h, linux_core.c, pci_core.c) call only these
 * functions; the kernel implements them in kernel.c on CiukiOS services
 * (configuration mechanism #1, vmm_map_mmio, task_create_kernel, kwait,
 * ktimer, the registry and the shared interrupt chain), and the host tests
 * implement them on a register-level socket model (tests/host/pcmcia). */
#ifndef CIUKI_PCMCIA_PLATFORM_H
#define CIUKI_PCMCIA_PLATFORM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* ---- time (HZ = 1000: one jiffy is one millisecond) ---- */
uint64_t pcp_jiffies(void);
uint64_t pcp_now_us(void);
void pcp_udelay(unsigned us);          /* busy wait, any context */
void pcp_msleep(unsigned ms);          /* task context: sleeps */

/* ---- memory ---- */
void *pcp_zalloc(size_t bytes);
void pcp_free(void *p);

/* ---- tasks and the one wait queue of the port ----
 * pcp_wait sleeps the calling task until cond(arg) holds (evaluated with
 * interrupts off) or the deadline (jiffies, UINT64_MAX: none) passes; it
 * returns cond's final value. pcp_wake may be called from any context,
 * interrupts included, and re-evaluates every waiter. */
typedef bool (*pcp_cond_fn)(void *arg);
bool pcp_wait(pcp_cond_fn cond, void *arg, uint64_t deadline);
void pcp_wake(void);
/* A kernel thread running fn(arg); returns an opaque handle or NULL. The
 * thread ends when fn returns. pcp_self is the calling thread's handle
 * (NULL outside threads made here and outside the boot thread's calls). */
void *pcp_thread_start(const char *name, void (*fn)(void *), void *arg);
void *pcp_self(void);
uint32_t pcp_irq_save(void);
void pcp_irq_restore(uint32_t flags);

/* ---- timers (Linux timer_list on the platform timer service) ---- */
struct pcp_timer {
    void (*fn)(void *arg);
    void *arg;
    uint64_t opaque[12];               /* backend storage (struct ktimer) */
    uint32_t generation;
    bool armed, shutdown;
};
void pcp_timer_arm(struct pcp_timer *t, uint64_t expires_jiffies);
bool pcp_timer_cancel(struct pcp_timer *t);       /* true: it was armed */
void pcp_timer_shutdown_sync(struct pcp_timer *t);

/* ---- bus access ---- */
uint32_t pcp_config_read(unsigned bus, unsigned devfn, unsigned where, unsigned bytes);
void pcp_config_write(unsigned bus, unsigned devfn, unsigned where, unsigned bytes, uint32_t value);
uint32_t pcp_port_read(unsigned port, unsigned bytes);
void pcp_port_write(unsigned port, unsigned bytes, uint32_t value);
void *pcp_ioremap(uint64_t phys, size_t bytes);
void pcp_iounmap(void *virt, size_t bytes);
uint32_t pcp_mmio_read(const volatile void *addr, unsigned bytes);
void pcp_mmio_write(volatile void *addr, unsigned bytes, uint32_t value);

/* ---- interrupts: a member of the shared chain of a qualified PCI line ----
 * handler(irq, cookie) returns true when its device raised the interrupt.
 * Each attach is one registry IRQ claim and one chain member; owner is a
 * unique, stable name (copied). 0 or a negative errno. */
typedef bool (*pcp_irq_fn)(unsigned irq, void *cookie);
int pcp_irq_attach(unsigned irq, pcp_irq_fn handler, void *cookie, const char *owner, bool shared);
void pcp_irq_detach(unsigned irq, void *cookie);
/* The line through which a PCI function's INTx reaches the CPU, already
 * qualified by the platform's routing (pci_irq_routed); 0: none. */
unsigned pcp_pci_irq(unsigned bus, unsigned devfn);

/* ---- the system's address space (resources from the existing allocator) ----
 * pcp_space_busy: true when [start, end] (inclusive) holds RAM, firmware,
 * the kernel, a PCI BAR or bridge window, or a registry claim; *next is the
 * first address after the conflicting range. pcp_space_claim records a
 * range the port took in the registry (returns a handle >= 0) and
 * pcp_space_release returns it. */
enum { PCP_SPACE_IO = 1, PCP_SPACE_MEM = 2 };
bool pcp_space_busy(unsigned type, uint64_t start, uint64_t end, uint64_t *next);
int pcp_space_claim(unsigned type, uint64_t start, uint64_t end, const char *owner);
void pcp_space_release(int handle);
/* The lowest memory address a PCI window may take (Linux PCIBIOS_MIN_MEM:
 * the start of the largest e820 gap below 4 GiB). */
uint64_t pcp_min_mem(void);

/* ---- logging ---- */
void pcp_log(int level, const char *text);

/* ---- hotplug notifications to the rest of the system ----
 * A CardBus function added on the card's bus (after its BARs and line
 * were assigned) or removed (drivers told to stop first). */
struct pci_dev;
void pcp_pci_added(struct pci_dev *dev);
/* The CardBus bus range [secondary, subordinate] the firmware had set is
 * renumbered: the functions the boot inventory found there are gone. */
void pcp_pci_bus_retired(unsigned secondary, unsigned subordinate);
void pcp_pci_removing(struct pci_dev *dev);
/* The CiukiOS driver bound to a CardBus function (Device Manager, the
 * PC Card properties), or NULL. */
const char *pcp_pci_driver_name(struct pci_dev *dev);
/* A 16-bit PC Card function appeared (after the CIS was read) or left. */
struct pcmcia_device;
void pcp_card_added(struct pcmcia_device *p);
void pcp_card_removed(struct pcmcia_device *p);
/* A CardBus bridge the port drives and the bus numbers it got (probe.c):
 * from now on its BARs, windows and card functions are the port's. */
void pcp_cardbus_bridge(unsigned bus, unsigned devfn, unsigned secondary, unsigned subordinate);

#endif
