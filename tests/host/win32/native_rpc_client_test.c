/* fx-w32first2: the native clients' w32srv exchange (apps/w32srv/rpc_client.h,
 * used by the desktop's win32_native.c and Files' registry_transport.c)
 * against the production w32srv packet layer (apps/w32srv/protocol.c).
 * Counts packets per RPC: an inline reply needs no READ.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <ciuki/abi.h>
#include "../../../apps/w32srv/registry.h"
#include "../../../apps/w32srv/rpc_client.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static struct wr_server server;
static struct wr_session session = {.pid = 10};
static int legacy_answer;
static unsigned sends, reads;
static int absent(void *p, const char *n, uint8_t **b, size_t *len) { (void)p; (void)n; (void)b; (void)len; return 0; }
static int write_noop(void *p, const char *n, const void *v, size_t len) { (void)p; (void)n; (void)v; (void)len; return 0; }
static int patch_noop(void *p, const char *n, size_t at, const void *v, size_t len) { (void)at; return write_noop(p, n, v, len); }
static int sync_noop(void *p, const char *n) { (void)p; (void)n; return 0; }
static void log_noop(void *p, const char *n) { (void)p; (void)n; }
/* PROGMAN_EXECUTE index 100+n answers n data bytes. */
static uint32_t shell(void *p, uint32_t pid, const struct w32r_request *r, const char *path, const char *name,
                      struct w32r_reply *out, uint8_t *bytes, size_t cap)
{
    (void)p; (void)path; (void)name;
    assert(pid == 10 && r->op == W32R_PROGMAN_EXECUTE && r->index >= 100);
    uint32_t n = r->index - 100; assert(n <= cap);
    for (uint32_t i = 0; i < n; i++) bytes[i] = (uint8_t)(i * 5 + 1);
    out->data_bytes = n; out->key = 0x8001; return 0;
}
/* One stop-and-wait packet, as the clients' channel routines carry it. */
static uint32_t packet(void *ctx, const struct w32r_packet *request, struct w32r_packet *out)
{
    assert(ctx == &server);
    struct w32r_packet in = *request;
    assert(in.version == W32R_PACKET_INLINE || (legacy_answer && in.kind == W32R_READ && in.version == 1));
    if (in.kind == W32R_READ) reads++;
    if (legacy_answer) in.version = 1; /* a server answering version 1 (no inline bytes) */
    assert(!wr_packet(&server, &session, &in, out));
    sends++;
    /* The clients accept an answer in the request's version or in 1. */
    return out->version != request->version && out->version != 1 ? 13 : out->error;
}
static uint32_t rpc(uint32_t data, uint8_t *reply, uint32_t cap, uint32_t *used)
{
    struct { struct w32r_request r; char empty[2]; } a = {.r = {.version = 1, .op = W32R_PROGMAN_EXECUTE,
        .index = 100 + data, .path_bytes = 1, .name_bytes = 1}};
    sends = reads = 0;
    static uint32_t id;
    return w32r_client_exchange(packet, &server, ++id, &a, sizeof(a.r) + 2, reply, cap, used);
}
static void check_bytes(const uint8_t *reply, uint32_t n)
{
    const struct w32r_reply *r = (const void *)reply;
    assert(r->version == 1 && r->key == 0x8001 && r->data_bytes == n);
    for (uint32_t i = 0; i < n; i++) assert(reply[sizeof(*r) + i] == (uint8_t)(i * 5 + 1));
}
int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    struct wr_io io = {NULL, absent, write_noop, patch_noop, sync_noop, log_noop};
    assert(wr_init(&server, &io, 0)); server.shell_call = shell;
    static uint8_t reply[sizeof(struct w32r_reply) + 1024];
    uint32_t used = 0;
    /* A small reply rides on the request's answer: one send, no READ. */
    assert(!rpc(16, reply, sizeof(reply), &used) && used == sizeof(struct w32r_reply) + 16);
    assert(sends == 1 && !reads && !session.output); check_bytes(reply, 16);
    /* Exactly one fragment (232 bytes): still one exchange, released. */
    uint32_t fit = 232 - (uint32_t)sizeof(struct w32r_reply);
    assert(!rpc(fit, reply, sizeof(reply), &used) && used == 232 && sends == 1 && !reads && !session.output);
    check_bytes(reply, fit);
    /* 640 bytes: 232 inline, READs of 232 and 176 (one more exchange each). */
    assert(!rpc(600, reply, sizeof(reply), &used) && used == sizeof(struct w32r_reply) + 600);
    assert(sends == 3 && reads == 2 && !session.output); check_bytes(reply, 600);
    unsigned inline_small = 1, inline_large = sends;
    /* A version-1 answer carries no reply bytes: the client reads it all. */
    legacy_answer = 1;
    assert(!rpc(16, reply, sizeof(reply), &used) && used == sizeof(struct w32r_reply) + 16);
    assert(sends == 2 && reads == 1); check_bytes(reply, 16);
    assert(!rpc(600, reply, sizeof(reply), &used) && sends == 4 && reads == 3); check_bytes(reply, 600);
    legacy_answer = 0;
    /* A reply larger than the caller's buffer is refused (13), as before. */
    assert(rpc(600, reply, 200, &used) == 13 && !used);
    wr_session_close(&session); wr_destroy(&server);
    printf("PASS fx-w32first2 native transport: small reply sends=%u (was 2), 640-byte reply sends=%u (was 4), "
           "version-1 answer falls back to READ\n", inline_small, inline_large);
    return 0;
}
