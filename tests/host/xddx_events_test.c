/* Native event-loop ordering, mutation, ownership and failure tests.
 * SPDX-License-Identifier: MIT */
#include "xddx_events.h"
#include "xddx_objects.h"   /* AddCallback, InitCallbackManager */
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>

static struct xddx instance;
static unsigned live, attempts, fail_at, polls, used;
static int trace[32], action, poll_error;
static uint64_t now_us;
static uint64_t now(void *ctx) { (void)ctx; return now_us; }
static void *allocate(void *ctx, size_t bytes)
{ (void)ctx; if (++attempts == fail_at) return NULL; void *p = calloc(1, bytes); if (p) live++; return p; }
static void release(void *ctx, void *p, size_t bytes)
{ (void)ctx; (void)bytes; assert(p && live); live--; free(p); }
static const struct xddx_services services = {.alloc = allocate, .free = release, .now_us = now};
static int ready(int fd)
{ assert(fd == 0x12345678 || (fd >= 0 && fd < 128)); polls++; return poll_error ? poll_error : fd == 0x12345678; }
static const struct xddx_hooks hooks = {.event_ready = ready};
static const struct xddx_driver driver = {.hooks = &hooks};
static void block(void *, struct timeval **, pointer);
static void wakeup(void *, int, pointer);
static void record(int n) { assert(used < 32); trace[used++] = n; }
static void block(void *data, struct timeval **timeout, pointer mask)
{
    (void)timeout; assert(mask); record((int)(long)data);
    assert(instance.alloc_owner == (unsigned long)data);
    if ((long)data != 1) return;
    if (action == 1) {
        RemoveBlockAndWakeupHandlers(block, wakeup, (void *)2);
        instance.alloc_owner = 3;
        assert(RegisterBlockAndWakeupHandlers(block, wakeup, (void *)3));
    } else if (action == 2) {
        RemoveBlockAndWakeupHandlers(block, wakeup, data);
        assert(xddx_events_references(1, 2) == 1); /* retained through callback return */
    }
    else if (action == 3) {
        assert(xddx_dispatch(&instance) == -16);
        assert(xddx_destroy(&instance) == -16);
        assert(xddx_close(&instance) == -16);
        assert(xddx_leave(&instance) == -16);
        assert(xddx_handoff_3d(&instance) == -16);
    } else if (action == 4) RemoveGeneralSocket(0x12345678);
    else if (action == 5) xddx_free_owner(1);
}
static void wakeup(void *data, int result, pointer mask)
{
    assert(instance.alloc_owner == (unsigned long)data);
    assert(result == (poll_error ? poll_error : action == 4 ? 0 : 1));
    assert(xddx_fd_isset(0x12345678, mask) == (!poll_error && action != 4));
    assert(!xddx_fd_isset(17, mask)); record(-(int)(long)data);
}
static void screen_block(int index, pointer data, pointer timeout, pointer mask)
{ (void)timeout; assert(index == 0 && data == (void *)31 && mask); record(31); }
static void screen_wakeup(int index, pointer data, unsigned long result, pointer mask)
{ (void)result; assert(index == 0 && data == (void *)32 && mask); record(32); }
static void check(const int *expected, unsigned n)
{ assert(used == n); for (unsigned i = 0; i < n; i++) assert(trace[i] == expected[i]); used = 0; }
/* fx-gpumerge round 3: dix/dispatch.c FlushAllOutput (os/io.c CallCallbacks(&FlushCallback))
 * ends each request pass, so every dispatch pass starts with the flush callbacks, under the
 * pass and the screen's owner, before any block handler. */
static unsigned flushes;
static void flush(CallbackListPtr *list, pointer data, pointer call)
{
    (void)call; assert(list == &FlushCallback && data == (void *)30 && instance.event_dispatch == 1);
    assert(instance.alloc_owner == 1 && !used); flushes++;   /* before the screen block handler */
}
static CARD32 timer(OsTimerPtr t, CARD32 ms, pointer data)
{ (void)t; assert(ms == 7 && data == (void *)44 && instance.alloc_owner == 2); record(44); return 0; }
int main(void)
{
    instance.sv = &services; instance.driver = &driver; instance.state = XDDX_ACTIVE; xddx_current = &instance;
    ScrnInfoRec scrn = {.vtSema = TRUE};
    instance.current = &instance.screens[0]; instance.current->scrn = &scrn;
    instance.current->screen.BlockHandler = screen_block;
    instance.current->screen.WakeupHandler = screen_wakeup;
    instance.current->screen.blockData = (void *)31; instance.current->screen.wakeupData = (void *)32;
    instance.alloc_owner = 1;
    fail_at = attempts + 1; assert(!RegisterBlockAndWakeupHandlers(block, wakeup, (void *)1)); fail_at = 0;
    assert(!RegisterBlockAndWakeupHandlers(NULL, wakeup, NULL) && !live);
    fail_at = attempts + 1; AddGeneralSocket(17); fail_at = 0;
    assert(instance.fault && !live); instance.fault = NULL;
    AddGeneralSocket(0x12345678); AddGeneralSocket(0x12345678); AddGeneralSocket(17);
    assert(live == 2); assert(RegisterBlockAndWakeupHandlers(block, wakeup, (void *)1));
    instance.alloc_owner = 2; assert(RegisterBlockAndWakeupHandlers(block, wakeup, (void *)2));
    assert(AddCallback(&FlushCallback, flush, (void *)30));
    instance.alloc_owner = 77;
    assert(xddx_dispatch(&instance) == 1 && polls == 2 && instance.alloc_owner == 77 && flushes == 1);
    check((int[]){31,1,2,-2,-1,32}, 6);
    InitCallbackManager();   /* dix: every callback list and the cleanup table, as a server reset */
    instance.alloc_owner = 2;
    OsTimerPtr t = TimerSet(NULL, 0, 7, timer, (void *)44); assert(t);
    instance.alloc_owner = 77; now_us = 7000;
    assert(xddx_dispatch(&instance) == 1 && instance.alloc_owner == 77);
    check((int[]){31,1,2,-2,-1,32,44}, 7); TimerFree(t);
    action = 1; assert(xddx_dispatch(&instance) == 1);
    check((int[]){31,1,-1,32}, 4);
    action = 0; assert(xddx_dispatch(&instance) == 1);
    check((int[]){31,1,3,-3,-1,32}, 6);
    poll_error = -5; assert(xddx_dispatch(&instance) == -5);
    check((int[]){31,1,3,-3,-1,32}, 6); poll_error = 0;
    action = 3; assert(xddx_dispatch(&instance) == 1);
    check((int[]){31,1,3,-3,-1,32}, 6);
    action = 4; assert(xddx_dispatch(&instance) == 0);
    check((int[]){31,1,3,-3,-1,32}, 6);
    instance.alloc_owner = 1; AddGeneralSocket(0x12345678); instance.alloc_owner = 77;
    action = 2; assert(xddx_dispatch(&instance) == 1);
    check((int[]){31,1,3,-3,32}, 5);
    assert(xddx_events_references(1, 4) == 1); /* only owner 3's live closure */
    xddx_events_release(3); assert(live == 2);
    assert(!xddx_events_references(1, 4));
    instance.state = XDDX_BORROWED_3D; unsigned count = polls; assert(xddx_dispatch(&instance) == -16);
    instance.state = XDDX_AWAY; assert(xddx_dispatch(&instance) == -16);
    instance.state = XDDX_ACTIVE; scrn.vtSema = FALSE; assert(xddx_dispatch(&instance) == -16);
    scrn.vtSema = TRUE; instance.fault = "lost"; assert(xddx_dispatch(&instance) == -5 && polls == count);
    instance.fault = NULL; instance.alloc_owner = 1;
    assert(RegisterBlockAndWakeupHandlers(block, wakeup, (void *)1)); action = 5;
    assert(xddx_dispatch(&instance) == -5 && instance.fault && live == 3);
    instance.fault = NULL; xddx_events_release(~0ul); assert(!live);
    used = 0; action = 0;
    for (unsigned i = 0; i < 128; i++) assert(RegisterBlockAndWakeupHandlers(block, wakeup, (void *)42));
    assert(!RegisterBlockAndWakeupHandlers(block, wakeup, (void *)42) && live == 128);
    xddx_events_release(~0ul); assert(!live);
    for (int i = 0; i < 128; i++) AddGeneralSocket(i);
    assert(!instance.fault && live == 128 && !xddx_dispatch(&instance));
    check((int[]){31,32}, 2);
    AddGeneralSocket(128); assert(instance.fault && live == 128);
    instance.fault = NULL; xddx_events_release(~0ul); assert(!live);
    instance.alloc_owner = 1; AddGeneralSocket(17);
    instance.alloc_owner = 2; AddGeneralSocket(17);
    xddx_events_release(1); assert(live == 1 && !xddx_dispatch(&instance));
    check((int[]){31,32}, 2);
    xddx_events_release(2); assert(!live);
    xddx_free_all(); xddx_current = NULL;
    puts("native events: order, sparse tokens, OOM, callback mutation, VT/CPU ownership and cleanup PASS");
    return 0;
}
