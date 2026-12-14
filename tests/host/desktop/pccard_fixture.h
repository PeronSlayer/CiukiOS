/* fx-cardbus: call 107 on real data for the Control Panel and shell tests.
 * A laptop with two sockets: socket 0 (TI PCI1450) holds a 3Com Megahertz
 * 3CXEM556 (its linux-firmware CIS: VERS_1 "3Com", "Megahertz 3CXEM556",
 * MANFID 0101/0035, a network and a serial function; Linux binds 3c589_cs
 * and serial_cs to them), socket 1 (Ricoh RL5C476 II) a CardBus RTL8139
 * bound to a native driver. The knobs replay Card Services' events: the
 * 16-bit card absent, inserted (no driver yet), configured, stopped, pulled
 * out without Stop. SPDX-License-Identifier: MIT */
#ifndef PCCARD_FIXTURE_H
#define PCCARD_FIXTURE_H
#include <ciuki/abi.h>
#include <assert.h>
#include <errno.h>
#include <string.h>
static unsigned pccard_stops, pccard_stop_socket;   /* successful or not: every STOP request */
static unsigned pccard_queries;
static unsigned pccard_stopped_mask;                /* sockets whose card was stopped and is still inserted */
static unsigned pccard_events;                      /* insertions and removals: the generation moves */
static int pccard_stop_result;                      /* what the next STOP returns in `result` */
static int pccard_card0_absent, pccard_card0_configured, pccard_card1_absent;
static unsigned pccard_card0_surprises;
static uint32_t pccard_info_flags, pccard_memory_start = 0x000d0000u, pccard_memory_end = 0x000d0fffu;   /* the CIS window rsrc_nonstatic took */
static inline void pccard_fixture_info(struct ciuki_pccard_info *i)
{
    memset(i, 0, sizeof(*i));
    i->version = CIUKI_PCCARD_VERSION; i->size = sizeof(*i); i->generation = 7 + pccard_stops + pccard_events; i->socket_count = 2;
    i->flags = pccard_info_flags; i->memory_start = pccard_memory_start; i->memory_end = pccard_memory_end;
    struct ciuki_pccard_socket *s = &i->sockets[0];
    int stopped = (pccard_stopped_mask & 1u) != 0, card = !pccard_card0_absent && !stopped;
    *s = (struct ciuki_pccard_socket){ .number = 0, .devfn = 0x50, .vendor = 0x104c, .device = 0xac1b, .irq = 11,
        .flags = (card ? CIUKI_PCCARD_PRESENT | CIUKI_PCCARD_POWERED : 0) | (stopped ? CIUKI_PCCARD_STOPPED : 0) |
                 (pccard_card0_absent && pccard_card0_surprises ? CIUKI_PCCARD_SURPRISE : 0),
        .vcc = card ? 50 : 0, .function_count = card ? 2 : 0, .insertions = 1, .surprises = pccard_card0_surprises };
    strcpy(s->controller, "Texas Instruments");
    for (unsigned f = 0; card && f < 2; f++) {
        s->functions[f] = (struct ciuki_pccard_function){ .number = f, .manf_id = 0x0101, .card_id = 0x0035, .func_id = f ? 2 : 6 };
        strcpy(s->functions[f].product, "3Com Megahertz 3CXEM556");
        if (pccard_card0_configured) {
            s->functions[f].flags = CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED;
            strcpy(s->functions[f].driver, f ? "serial_cs" : "3c589_cs");
            s->functions[f].irq = 11; s->functions[f].io_start[0] = f ? 0x2f8 : 0x300; s->functions[f].io_end[0] = f ? 0x2ff : 0x30f;
        }
    }
    s = &i->sockets[1];
    stopped = (pccard_stopped_mask & 2u) != 0; card = !pccard_card1_absent && !stopped;
    *s = (struct ciuki_pccard_socket){ .number = 1, .devfn = 0x58, .vendor = 0x1180, .device = 0x0476, .irq = 10, .card_bus = 5,
        .flags = stopped ? CIUKI_PCCARD_STOPPED : card ? CIUKI_PCCARD_PRESENT | CIUKI_PCCARD_CARDBUS | CIUKI_PCCARD_POWERED : 0,
        .vcc = card ? 33 : 0, .function_count = card ? 1 : 0, .insertions = 1 };
    strcpy(s->controller, "Ricoh");
    if (card) {
        s->functions[0] = (struct ciuki_pccard_function){ .flags = CIUKI_PCCARD_FN_CARDBUS | CIUKI_PCCARD_FN_BOUND | CIUKI_PCCARD_FN_CONFIGURED,
            .manf_id = 0x10ec, .card_id = 0x8139, .func_id = 0x020000, .irq = 10, .io_start = { 0x1c00 }, .io_end = { 0x1cff } };
        strcpy(s->functions[0].product, "CardBus 10ec:8139"); strcpy(s->functions[0].driver, "net-12");
    }
}
static inline int pccard_fixture_call(struct ciuki_pccard_control *c)
{
    assert(c->version == CIUKI_PCCARD_VERSION && c->size == sizeof(*c));
    if (c->operation == CIUKI_PCCARD_STOP) {
        pccard_stops++; pccard_stop_socket = c->socket; c->result = pccard_stop_result;
        if (!pccard_stop_result && c->socket < 2) pccard_stopped_mask |= 1u << c->socket;
    } else { assert(c->operation == CIUKI_PCCARD_QUERY); pccard_queries++; }
    pccard_fixture_info(&c->info);
    return 0;
}
static inline int pccard_fixture(void *ctx, struct ciuki_pccard_control *c) { (void)ctx; return pccard_fixture_call(c); }
#endif
