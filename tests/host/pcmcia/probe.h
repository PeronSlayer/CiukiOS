/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus host tests: probe.c's view of the Linux units for the test. */
#ifndef PCMCIA_PROBE_H
#define PCMCIA_PROBE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
struct tprobe_socket {
    unsigned state, setup_done, pci_irq, irq_mask, features, vcc, vpp, bus, devfn, card_bus, card_sub;
    unsigned functions, devices;
    uint32_t win_start[4], win_end[4], win_flags[4], bar0;
};
struct tprobe_device {
    unsigned func, device_no, func_id, manf_id, card_id, has_manf, config_base, config_index, irq;
    bool bound, locked;
    char prod[4][48];
    uint32_t io_start[2], io_end[2];
};
struct tprobe_driver_stats {
    unsigned probes, removes, enabled, irq_calls, config_failures, irq_failures, enable_failures;
    unsigned last_base, last_end, last_irq, last_index;
};
extern struct tprobe_driver_stats tprobe_driver;
unsigned tprobe_socket_count(void);
bool tprobe_socket(unsigned n, struct tprobe_socket *o);
bool tprobe_device(unsigned n, unsigned index, struct tprobe_device *o);
int tprobe_sysfs(unsigned n, const char *name, char *buf, size_t size);
int tprobe_register_driver(void);
unsigned tprobe_crc32(const char *s);
unsigned tprobe_state(unsigned n);
bool tprobe_shutdown_waiting(unsigned n);
/* Fault the controller's actual memory-map operation, keeping all donor
 * allocation/release code unchanged. One test socket at a time. */
bool tprobe_mem_fail(unsigned n,bool active,bool disabled);
bool tprobe_configuration_fail(unsigned n,bool socket_fail,bool io_fail);
/* cs_internal.h socket state bits */
#define T_SOCKET_PRESENT 0x0008
#define T_SOCKET_INUSE 0x0010
#define T_SOCKET_CARDBUS 0x8000
#endif
