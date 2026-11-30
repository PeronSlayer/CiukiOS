/* f7-family-radeon-r300 21.22: xddx_leave's per-callback fault record. A
 * fault LeaveVT itself latches keeps ACTIVE/vtSema even after an earlier
 * quiesce fault (the 21.21.1 edge); a completed LeaveVT still leaves the VT
 * with the earlier fault reported; the held fault keeps the shared hardware
 * exclusion during LeaveVT. SPDX-License-Identifier: MIT */
#include "xddx.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct xddx port;
static ScrnInfoRec scrn;
static XAAInfoRec xaa;
static const char *sync_fault, *leave_fault, *seen_fault, *seen_hold;
static unsigned leaves, outs, outs_in_leave;
static bool halt;
static void *allocate(void *ctx, size_t n) { (void)ctx; return calloc(1, n); }
static void release(void *ctx, void *p, size_t n) { (void)ctx; (void)n; free(p); }
static uint64_t now(void *ctx) { (void)ctx; return 0; }
static void port_out(void *ctx, uint16_t p, uint8_t v) { (void)ctx; (void)p; (void)v; outs++; }
static const struct xddx_services services = {.alloc = allocate, .free = release, .now_us = now, .port_out = port_out};
static bool halt_on_fault(void) { return halt; }
static const struct xddx_hooks hooks = {.driver_halt_on_fault = halt_on_fault};
static const struct xddx_driver driver = {.hooks = &hooks};
static void sync_engine(ScrnInfoPtr p) { assert(p == &scrn); if (sync_fault && !port.fault) port.fault = sync_fault; }
static void leave_vt(int index, int flags)
{
    (void)index; (void)flags;
    leaves++; seen_fault = port.fault; seen_hold = port.fault_hold;
    unsigned before = outs;
    xddx_outb(0x3c0, 1); /* a register write LeaveVT makes */
    outs_in_leave = outs - before;
    if (leave_fault && !port.fault) port.fault = leave_fault; /* e.g. FatalError on a failed DropMaster */
}
static int leave(const char *quiesce, const char *own)
{
    sync_fault = quiesce; leave_fault = own; seen_fault = seen_hold = NULL;
    port.state = XDDX_ACTIVE; scrn.vtSema = TRUE; port.fault = NULL; leaves = 0;
    return xddx_leave(&port);
}
int main(void)
{
    struct xddx_screen *screen = &port.screens[0];
    port.sv = &services; port.driver = &driver; port.current = screen; xddx_current = &port;
    scrn.scrnIndex = 0; scrn.pScreen = &screen->screen; scrn.LeaveVT = leave_vt;
    xf86Screens[0] = &scrn; screen->used = true; screen->scrn = &scrn; screen->screen.myNum = 0;
    xaa.Sync = sync_engine; screen->xaa = &xaa;

    /* No fault: LeaveVT completes, the VT is left. */
    assert(!leave(NULL, NULL) && leaves == 1 && port.state == XDDX_AWAY && !scrn.vtSema && !port.fault);
    assert(!seen_fault && !seen_hold && outs_in_leave == 1 && !port.fault_hold);
    /* LeaveVT's own failure keeps the display (21.21). */
    assert(leave(NULL, "x_fatal_error") < 0 && port.state == XDDX_ACTIVE && scrn.vtSema);
    assert(!strcmp(port.fault, "x_fatal_error") && !port.fault_hold);
    /* The 21.21.1 edge: an earlier quiesce fault, then LeaveVT fails too. It
     * runs on its own record, so the failure is seen: ownership is kept and
     * the first fault stays the reported one. */
    assert(leave("xddx_exa_sync_failed", "x_fatal_error") < 0 && leaves == 1);
    assert(port.state == XDDX_ACTIVE && scrn.vtSema && !strcmp(port.fault, "xddx_exa_sync_failed"));
    assert(!seen_fault && seen_hold && !strcmp(seen_hold, "xddx_exa_sync_failed") && !port.fault_hold);
    /* An earlier fault with a completed LeaveVT: the VT is left, the error
     * is still reported (tests/host/mga_ddx_test.c contract). */
    assert(leave("xddx_exa_sync_failed", NULL) < 0 && port.state == XDDX_AWAY && !scrn.vtSema);
    assert(!strcmp(port.fault, "xddx_exa_sync_failed") && !port.fault_hold && outs_in_leave == 1);
    /* A halt-on-fault port keeps its exclusion while the fault is held:
     * LeaveVT's register write is suppressed, yet its own failure is seen. */
    halt = true;
    assert(leave("engine_timeout", NULL) < 0 && port.state == XDDX_AWAY && !outs_in_leave);
    assert(leave("engine_timeout", "x_fatal_error") < 0 && port.state == XDDX_ACTIVE && scrn.vtSema);
    assert(!strcmp(port.fault, "engine_timeout") && !outs_in_leave);
    assert(!leave(NULL, NULL) && outs_in_leave == 1 && port.state == XDDX_AWAY);
    halt = false;
    xddx_current = NULL;
    puts("xddx_leave per-callback fault record: double fault keeps ownership, exclusion held PASS");
    return 0;
}
