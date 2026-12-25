/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus host tests: the simulated machine under the unchanged Linux
 * PC Card units (platform.h implemented on a virtual clock, cooperative
 * threads and register-level socket controller models). */
#ifndef PCMCIA_SIM_H
#define PCMCIA_SIM_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

enum { FAMILY_TI1450, FAMILY_RICOH476 };

struct mcard {
    bool cardbus;
    unsigned key;                 /* the voltage sense: 33 (3.3 V only) or 50 (5 V) */
    /* 16-bit: attribute memory holds the CIS at even addresses */
    const uint8_t *cis;
    size_t cis_len;
    uint32_t config_base;         /* attribute address of the COR */
    uint8_t cor[4];               /* COR of up to four functions (config_base + 0x100 * f in MFC cards) */
    /* fx-ndis round 2: the other configuration registers (PC Card 2.1:
     * CCSR +2, PRR +4, SCR +6, ESR +8); a test sets PRR's status bits */
    uint8_t ccsr[4], prr[4], scr[4], esr[4];
    uint32_t function_base[4];
    unsigned functions;
    uint8_t io[256];
    unsigned io_writes;
    bool ireq;                    /* level interrupt request */
    unsigned ready_us;            /* RDY/BSY low this long after RESET is released */
    /* CardBus: one or two PCI functions (rom_size 0: no expansion ROM) */
    struct { uint32_t cfg[64]; uint32_t bar_size[6]; uint32_t rom_size; bool present; } fn[2];
    /* round 2: a docking card, a PCI-PCI bridge (type-1 header) as function
     * 0 and one function behind it on the bridge's secondary bus */
    bool bridge;
    uint8_t p2p[256];
    struct { uint32_t cfg[64]; uint32_t bar_size[6]; uint32_t rom_size; bool present; } behind;
    /* what happened to the card */
    uint64_t vcc_on_us, reset_assert_us, reset_release_us, first_access_us, ready_at_us;
    unsigned vcc, vpp, max_vcc;   /* tenths of a volt; the highest Vcc ever applied */
    unsigned reset_pulses, reset_pulse_min_us, early_accesses, accesses;
    bool in_reset, powered, overvolted;
};

struct mbridge {
    int family;
    unsigned bus, devfn;
    uint8_t cfg[256];
    uint32_t event, mask, control, power;
    uint8_t exca[0x48];
    struct mcard *card;
    uint64_t interrogate_at, power_good_at;
    bool interrogated, power_good, serial_irq_ok;
    unsigned irq;                 /* the PCI line the platform routes, 0: none */
    /* round 2: the ISA lines the board wires from this controller (IRQSER
     * or parallel IRQ pins, when its interrupt mode uses them) */
    uint16_t isa_wired;
    bool isa_parallel_ok;
    unsigned inta_asserts, csc_reads, bad_vcc_requests;
    bool forwarding;              /* config cycles reach the card bus */
};

/* the machine */
extern uint64_t sim_now_us;
struct mbridge *sim_bridge(int family, unsigned bus, unsigned devfn, unsigned irq);
void sim_p2p(unsigned devfn, unsigned secondary, unsigned subordinate, uint32_t mem_base, uint32_t mem_limit,
             uint16_t io_base, uint16_t io_limit);
void sim_insert(struct mbridge *b, struct mcard *c);
void sim_remove(struct mbridge *b);
void sim_card_irq(struct mcard *c, bool level);
/* round 2: the machine slept without power to the PCI bus (ACPI S3): every
 * controller's configuration header and socket registers are back at their
 * reset values (the firmware's TI/Ricoh settings in 0x80-0x93 stay), cards
 * unpowered and in reset, CardBus functions' headers cleared. */
void sim_power_cycle(void);
/* run the test body as the first thread; returns when it ends */
void sim_run(void (*body)(void));
/* sleep the calling test thread (the virtual clock moves on) */
void sim_sleep_ms(unsigned ms);
bool sim_wait_until(bool (*cond)(void *), void *arg, unsigned ms);
/* the registry the port claims space in */
unsigned sim_claims(void);
unsigned sim_claims_of(unsigned type);
bool sim_claimed(unsigned type, uint32_t start, uint32_t end);
void sim_other_claim(unsigned type, uint32_t start, uint32_t end);
/* hotplug records */
struct sim_pci_event { unsigned bus, devfn, vendor, device, irq, class_code; bool added; uint64_t at_us; };
extern struct sim_pci_event sim_pci_events[32];
extern unsigned sim_pci_event_count;
extern unsigned sim_pci_retired[8][2], sim_retired_count;
extern unsigned sim_driver_stops;
extern const char *sim_bound_driver;
extern unsigned sim_unhandled[16], sim_handled[16], sim_irq_claims;
/* round 2: the 8259A's ISA lines (edge: a rising edge latches IRR) */
extern unsigned sim_isa_handled[16], sim_isa_unhandled[16], sim_isa_edges[16];
void sim_isa_holder(unsigned irq, bool held);     /* a system driver holds the line */
void sim_isa_noise(unsigned irq, unsigned period_ms);   /* an unhandled device chatters */
uint16_t sim_isa_open(void);                     /* lines unmasked now */
unsigned sim_isa_members(unsigned irq);
uint16_t sim_probe_state(void);                  /* autodetect | waiting | open lines of the probe */
/* round 2: Global Settings (pccard.cfg memory=), automatic when manual is false */
extern bool sim_memory_manual;
extern uint32_t sim_memory_start, sim_memory_end;
/* round 2: the system's COM driver as serial8250.c sees it */
struct sim_uart { unsigned iobase, irq, clock; int lease; bool pci, active, suspended; unsigned resumes; };
extern struct sim_uart sim_uarts[8];
/* round 2: the system's ATA layer as libata.c sees it (platform.h pcp_ata_*):
 * one channel; its units answer IDENTIFY with the model, serial and
 * firmware below (unit 1 present when two_units; a ghost copies unit 0);
 * the card whose power and COR the standby calls observe */
struct sim_ata {
    int stop_error, resume_error;
    unsigned adds, starts, removes, suspends, resumes;
    unsigned cmd, ctl, irq;
    bool bits8, surprise, keep[2], active, two_units, ghost;
    bool powered_at_suspend, powered_at_resume;
    uint8_t cor_at_resume;
    struct mcard *card;
};
extern struct sim_ata sim_ata;
extern bool sim_stop_powered;
extern size_t sim_fail_alloc_size;
extern unsigned sim_fail_alloc_after, sim_fail_alloc_hits;
extern unsigned sim_inventory_changes;
/* the log (bounded) */
bool sim_log_has(const char *needle);
void sim_log_dump(void);
#endif
