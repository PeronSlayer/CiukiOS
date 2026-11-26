/* 3D add-in boards (display-driver-model.md DM12, fx-integfix6). A PCI 3D
 * accelerator that is not a display adapter: it never owns the desktop, is
 * not nominated by the display_driver table and shows its frames through
 * its own output or a VGA pass-through relay. Generic kernel code reaches
 * such a board only through this descriptor; the declarative table is
 * drivers/video/addin.c, and the family's binding fills the descriptor.
 *
 * The kernel broadcasts its lifecycle events to every listed board, as
 * the Windows 98 VMM sends system control messages (Sys_Critical_Init,
 * Sys_Critical_Exit, power messages) to each VxD's control procedure and
 * as the Linux PCI core calls a struct pci_driver's own methods: generic
 * code never names a board family.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_DISPLAY_ADDIN_H
#define CIUKI_DISPLAY_ADDIN_H
#include <stdbool.h>
#include <stdint.h>
struct process;
struct proc_thread;
struct ciuki_w32_render3d_args;
struct display_addin {
    const char *id;                 /* short ASCII id, the binding's log tag */
    /* The CIUKI_R3D_DRM token of the board's private client protocol
     * (abi.h): requests with it go to `call`, never to the display service. */
    uint32_t token;
    /* Identity and resource claim at boot; not called in safe mode. */
    void (*boot)(void);
    /* One request in the calling thread, after the generic argument checks;
     * sets args->result/error and returns 0 as w32_render3d_call does. */
    uint32_t (*call)(struct proc_thread *, struct ciuki_w32_render3d_args *);
    /* The process ended (exit or fault): its board session ends. */
    void (*process_exit)(struct process *);
    /* The screen changes hands. pid: the program a lease was granted to
     * ("grant") or 0; reason: "grant", "revoke", "attention" or "dos".
     * Never waits behind a long board request. */
    void (*display_event)(uint32_t pid, const char *reason);
    /* The terminal power sequences (forced off, orderly shutdown); not
     * standby. Bounded; never a refusal. */
    void (*power_down)(void);
};
/* Dispatchers (drivers/video/addin.c). The callers name them weakly so the
 * host fixtures that link a caller without the table still link. */
void display_addin_boot(void);
/* true: args carries an add-in board's token and was answered (*result is
 * the call's return value); false: not an add-in board's request. */
bool display_addin_route(struct proc_thread *, struct ciuki_w32_render3d_args *, uint32_t *result);
void display_addin_process_exit(struct process *);
void display_addin_display_event(uint32_t pid, const char *reason);
void display_addin_power_down(void);
#endif
