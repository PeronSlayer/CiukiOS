/* f7-family-radeon-r300 21.22: the KMS composition's DRI2 v3 event handler
 * definitions (third_party/xf86-video-ati-6.14.6/ciuki/radeon_dri2_events.c)
 * end the server's use of the device as the pinned RTLD_LAZY loader would
 * at a first call of an unbound reference: logged, fault latched, the event
 * data untouched. SPDX-License-Identifier: MIT */
#include "config.h"
#undef malloc
#undef calloc
#undef realloc
#undef free
#include "xddx.h"
#include "radeon.h"
#include "radeon_dri2.h"
#undef fprintf
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct xddx server;
static char logged[4][160];
static unsigned logs;
static void *allocate(void *ctx, size_t bytes) { (void)ctx; return calloc(1, bytes); }
static void release(void *ctx, void *p, size_t bytes) { (void)ctx; (void)bytes; free(p); }
static void record(void *ctx, const char *format, va_list args)
{ (void)ctx; assert(logs < 4); vsnprintf(logged[logs++], sizeof(logged[0]), format, args); }
static const struct xddx_services services = {.alloc = allocate, .free = release, .log = record};

int main(void)
{
    unsigned char event[64];
    memset(event, 0xa5, sizeof(event));
    /* Outside a server there is nothing to end, and nothing is touched. */
    radeon_dri2_frame_event_handler(1, 2, 3, event);
    radeon_dri2_flip_event_handler(1, 2, 3, event);
    assert(!logs);
    server.sv = &services; server.state = XDDX_ACTIVE; xddx_current = &server;
    radeon_dri2_frame_event_handler(7, 8, 9, event);
    assert(server.fault && !strcmp(server.fault, "unbound_symbol") && logs == 1);
    assert(strstr(logged[0], "symbol lookup error") && strstr(logged[0], "radeon_dri2_frame_event_handler"));
    /* The first fault stays; the second reference is still reported. */
    server.fault = "earlier";
    radeon_dri2_flip_event_handler(7, 8, 9, event);
    assert(!strcmp(server.fault, "earlier") && logs == 2 && strstr(logged[1], "radeon_dri2_flip_event_handler"));
    server.fault = NULL;
    radeon_dri2_flip_event_handler(7, 8, 9, NULL);
    assert(server.fault && !strcmp(server.fault, "unbound_symbol") && logs == 3);
    for (unsigned i = 0; i < sizeof(event); i++) assert(event[i] == 0xa5);
    xddx_current = NULL;
    puts("ATI DRI2 v3 event handlers: unbound-reference outcome, event data untouched PASS");
    return 0;
}
