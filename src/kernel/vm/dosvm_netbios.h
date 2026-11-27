/* DOS VM NetBIOS (INT 5Ch) over the kernel NetBIOS engine, as Windows 98
 * VNETBIOS gives every VM the machine's NetBIOS. Real-mode NCBs (IBM NetBIOS
 * 3.0, 64 bytes at ES:BX). SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DOSVM_NETBIOS_H
#define CIUKI_DOSVM_NETBIOS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../net/netbios.h"

#define DOSVM_NETBIOS_SLOTS 32u
/* F000 ROM page F1 (after DFV2 1C00-1C3F and the IPX entry 1C60-1C66):
 *   1C70 STI / INT FEh / JNZ 1C70 / IRET   wait-command poll loop
 *   1C80 PUSHF / CALL FAR [CS:1C88] / RETF post-routine trampoline
 *   1C88 dword: post routine far pointer
 *   1C90 INT FEh / HLT                     post return */
#define DOSVM_NETBIOS_POLL 0x1c70u
#define DOSVM_NETBIOS_POST 0x1c80u
#define DOSVM_NETBIOS_POST_SLOT 0x1c88u
#define DOSVM_NETBIOS_RETURN 0x1c90u
#define DOSVM_NETBIOS_NCB 64u

struct dosvm_netbios;
struct dosvm_netbios_slot {
    struct nb_request r;
    struct dosvm_netbios *owner;   /* completion -> ops.wake */
    uint8_t *data;
    uint32_t capacity, ncb, buffer, order;
    uint16_t ncb_seg, ncb_off, post_cs, post_ip;
    bool used, wait;
    volatile int done;
};
struct dosvm_netbios_ops {
    void *arg;
    int (*read)(void *, uint32_t linear, void *, unsigned);
    int (*write)(void *, uint32_t linear, const void *, unsigned);
    /* Conventional or UMB memory that stays resident: no VGA/EMS/ROM. */
    bool (*resident)(void *, uint32_t linear, unsigned, bool write);
    int (*open)(void *, struct nb_client **);
    void (*close)(void *, struct nb_client *);
    /* Never blocks; the completion callback may run on another thread. */
    int (*submit)(void *, struct nb_request *);
    void *(*alloc)(void *, size_t);
    void (*release)(void *, void *, size_t);
    /* fx-kfix-r7 (review P2-4): a command finished (any thread, after its
     * done flag is published). The VM leaves its idle wait: the wait-NCB
     * poll loop blocks like HLT instead of spinning, and a post routine is
     * entered at the next exit. Optional. */
    void (*wake)(void *);
};
struct dosvm_netbios_post { uint16_t es, bx, cs, ip; uint8_t al; };
struct dosvm_netbios {
    struct dosvm_netbios_ops ops;
    struct nb_client *client;
    struct dosvm_netbios_slot slot[DOSVM_NETBIOS_SLOTS];
    int waiting;  /* slot of the wait command in the poll loop, or -1 */
    uint32_t order;
};
void dosvm_netbios_init(struct dosvm_netbios *, const struct dosvm_netbios_ops *);
/* INT 5Ch with ES:BX -> NCB. Returns the immediate AL. *wait is set when a
 * wait command is still running: the caller enters the poll loop. */
uint8_t dosvm_netbios_call(struct dosvm_netbios *, uint16_t es, uint16_t bx, bool *wait);
/* Poll loop: 1 and *al when the wait command finished (NCB written); 0
 * while it runs (the glue then blocks until ops.wake or an IRQ). */
int dosvm_netbios_poll(struct dosvm_netbios *, uint8_t *al);
/* Writes back every finished no-wait NCB; returns 1 with the oldest one
 * whose post routine must now be called. */
int dosvm_netbios_complete(struct dosvm_netbios *, struct dosvm_netbios_post *);
/* VM teardown: cancels everything, then frees the buffers. */
void dosvm_netbios_destroy(struct dosvm_netbios *);

#ifndef DOSVM_NETBIOS_HOST
struct dosvm;
struct v86_frame;
void dosvm_netbios_rom_init(struct dosvm *);
/* interrupt_dispatch: vector FEh from the INT 5Ch ROM stub (service 5Ch) or
 * from the poll loop / post return. -ENOSYS when not ours. */
int dosvm_netbios_interrupt(struct dosvm *, struct v86_frame *, unsigned service);
int dosvm_netbios_dispatch(struct dosvm *, struct v86_frame *);
void dosvm_netbios_detach(struct dosvm *);
#endif
#endif
