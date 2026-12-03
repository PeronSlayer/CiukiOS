/* SPDX-License-Identifier: GPL-2.0-only
 * fx-cardbus: the CiukiOS PC Card service (pccard.c) as the rest of the
 * kernel and the host tests see it. No Linux type crosses this header. */
#ifndef CIUKI_PCCARD_H
#define CIUKI_PCCARD_H
#include <stdint.h>
#include <stdbool.h>
struct ciuki_pccard_info;
/* Linux's PC Card start order; the number of CardBus bridges, 0 when the
 * machine has none, or a negative errno. Task context, once. */
int pccard_start(void);
/* The sockets and their cards (task context: takes the sockets' locks). */
int pccard_query(struct ciuki_pccard_info *out);
/* Windows 98's Stop: 0 once the card is stopped; -ENODEV, -EALREADY,
 * -ETIMEDOUT (task context). */
int pccard_stop(unsigned socket);
/* Round 2, the standby path (Linux's PM core phases, task context):
 * pccard_suspend after the network layer suspended (0 or -errno, nothing
 * left suspended on error); pccard_resume_early before the system's other
 * drivers resume; pccard_resume_complete after the network layer resumed. */
int pccard_suspend(void);
int pccard_resume_early(void);
void pccard_resume_complete(void);
bool pccard_suspended(void);
/* Changes with every socket, card and Stop event. */
uint32_t pccard_generation(void);
/* pcmciautils config.opts as built in (the host tests compare the file). */
extern const unsigned pccard_config_opts_count;
bool pccard_config_opt(unsigned i, bool *memory, uint32_t *start, uint32_t *end);
/* The 16-bit card drivers CiukiOS registers with ds.c (pccard_drivers.c). */
int pccard_drivers_register(void);
#endif
