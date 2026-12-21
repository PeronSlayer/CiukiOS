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
#include <ciuki/ckm_export.h>
#include <ciuki/display_driver.h>
struct process;
struct proc_thread;
struct user_trap_page;
struct pci_func;
struct ciuki_w32_render3d_args;
struct trap_frame;
struct uaddr;
struct CKM_SCHEMA(CKM_ADDIN) display_addin {
    const char *id;                 /* short ASCII id, the binding's log tag */
    const char *name;
    const char *attempt_files[3];
    uint32_t attempt_3d_mask;
    uint32_t framebuffer_bar;
    const struct display_match *matches CKM_COUNTED_BY(match_count);
    uint32_t match_count;
    /* The CIUKI_R3D_DRM token of the board's private client protocol
     * (abi.h): requests with it go to `call`, never to the display service. */
    uint32_t token;
    /* Identity and resources for this candidate. Rejecting it retains no
     * resource; exit also cleans a failed bind. Never called in Safe Mode. */
    int (*bind)(const struct pci_func *);
    /* No side effects on refusal. Core fences/drains entries before stop.
     * stop returns the relay, proves idle and withdraws all resources. */
    int (*query)(const char **reason);
    int (*stop)(void);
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
    /* fx-tdfxfin Part 11: a ring-3 page fault the address space did not
     * resolve, in the faulting thread with interrupts enabled. true: the
     * board's trapped window (ciuki/user_trap.h) executed the instruction
     * and the thread resumes from the frame; false: the exception tf names is
     * delivered: the page fault as before (not the board's, or nothing
     * retired), or the exception the instruction raised instead (tf->vector
     * changed: #DE, #DB, #BR, #UD, #NP, #SS, #GP, #MF, #XM). *address is
     * the fault address; on a page fault the board leaves there the
     * address the delivered fault names (Part 13: the ordinary access of
     * the instruction that faulted, user_trap_result.cr2). Part 14 (review
     * r2 finding 2): on a page fault the board also leaves in *resolve
     * user_trap_result.resolve, a page the instruction needs that was not
     * resident under the board's lock ({0, 0}: none); the kernel resolves
     * it as its own page fault after the call and, when it can, resumes
     * the thread, which runs the instruction again. */
    bool (*user_fault)(struct proc_thread *, struct trap_frame *, uint32_t *address, struct user_trap_page *resolve);
    /* fx-tdfxfin Part 12: the single-step #DB of an armed copy
     * (user_trap_step_window() names the window fault), in the faulting
     * thread with interrupts enabled: the board completes it with its
     * window (user_trap_step_finish). 0: not this board's window; 1: the
     * thread resumes from the frame; 2: the exception tf names is delivered
     * (#DB after the instruction, or the original page fault at *cr2).
     * Part 15 (review r3 finding 1): on 2 with a page fault the board also
     * leaves in *resolve user_trap_result.resolve, a page the completion
     * needed that was not resident under the board's lock ({0, 0}: none);
     * the copy is undone (tf: the original instruction), the kernel
     * resolves the page after the call and, when it can, resumes the
     * thread, which runs the instruction again, as for user_fault. */
    int (*user_step)(struct proc_thread *, struct trap_frame *, uint32_t *cr2, struct user_trap_page *resolve);
    /* fx-tdfxfin Part 13 (review r1 finding 5): a kernel copy of a syscall
     * buffer reaches [va, va + bytes) of the board's trapped window in the
     * space u (ciuki/uaddr.h ua_trap_set), in the copying thread with
     * interrupts enabled; it may wait and may take a preemption point
     * between bounded runs of operands. Part 14 (review r2 finding 1): it
     * is called with no lock held (no preemption hold, g_current->
     * preempt_holds == 0), so those points take effect; the one exception
     * is a run of at most USER_TRAP_ELEMENTS operands (user_trap_pieces),
     * which is a single hold of the board (about 1 ms), and proc/uaddr.c
     * refuses a longer run from a caller under a hold with -EFAULT and
     * display_addin_user_access_refused. 0: moved (write: into the window);
     * -EFAULT: not this board's window; another -errno: the window went
     * away after *done bytes (a short count). */
    int (*user_access)(struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done);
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
bool display_addin_user_fault(struct proc_thread *, struct trap_frame *, uint32_t *address,
                              struct user_trap_page *resolve);
int display_addin_user_step(struct proc_thread *, struct trap_frame *, uint32_t *cr2, struct user_trap_page *resolve);
int display_addin_user_access(struct uaddr *u, uint32_t va, void *buffer, uint32_t bytes, bool write, uint32_t *done);
/* Part 14 (review r2 finding 1): proc/uaddr.c refused a kernel copy of
 * `operands` window operands made under `holds` preemption holds (a lock
 * held across the copy); logged once. */
void display_addin_user_access_refused(uint32_t va, uint32_t bytes, uint32_t operands, uint32_t holds);
#endif
