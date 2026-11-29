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
    uint32_t function_base[4];
    unsigned functions;
    uint8_t io[256];
    unsigned io_writes;
    bool ireq;                    /* level interrupt request */
    unsigned ready_us;            /* RDY/BSY low this long after RESET is released */
    /* CardBus: one or two PCI functions */
    struct { uint32_t cfg[64]; uint32_t bar_size[6]; bool present; } fn[2];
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
struct sim_pci_event { unsigned bus, devfn, vendor, device, irq; bool added; uint64_t at_us; };
extern struct sim_pci_event sim_pci_events[32];
extern unsigned sim_pci_event_count;
extern unsigned sim_pci_retired[8][2], sim_retired_count;
extern unsigned sim_driver_stops;
extern const char *sim_bound_driver;
extern unsigned sim_unhandled[16], sim_handled[16], sim_irq_claims;
/* the log (bounded) */
bool sim_log_has(const char *needle);
void sim_log_dump(void);
#endif
