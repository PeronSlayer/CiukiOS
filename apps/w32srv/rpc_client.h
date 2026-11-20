/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-w32first2: the w32srv request/reply exchange of the native clients (the
 * desktop's win32_native.c and Files' registry_transport.c), over their own
 * stop-and-wait packet routine.
 *
 * Packets are W32R_PACKET_INLINE (2): the answer to the fragment that
 * completes the request carries the first min(total, 232) reply bytes, so a
 * reply that fits takes no READ exchange and w32srv releases it at once
 * (apps/w32srv/protocol.c wr_packet). The smallest RPC is then one send and
 * one receive, as a Wine server call is one write of request+data and one
 * read of reply+data (Wine 10.0 dlls/ntdll/unix/server.c send_request,
 * wait_reply, read_reply_data). Win32 programs use the same protocol since
 * fx-w32first (sdk/win32/ntdll/server.c).
 *
 * An answer in version 1 (a host fixture that predates the inline reply)
 * carries no reply bytes: the client then reads the whole reply, as before. */
#ifndef CIUKI_W32SRV_RPC_CLIENT_H
#define CIUKI_W32SRV_RPC_CLIENT_H
#include <stdint.h>
#include <string.h>
#include "../../sdk/win32/include/w32/server.h"
/* One packet: send in, receive the answer with in's id; a Win32 error. The
 * routine accepts an answer whose version is in->version or 1. */
typedef uint32_t (*w32r_client_packet_fn)(void *ctx, const struct w32r_packet *in, struct w32r_packet *out);
static inline uint32_t w32r_client_exchange(w32r_client_packet_fn packet, void *ctx, uint32_t id,
                                            const void *input, uint32_t n, void *output, uint32_t cap,
                                            uint32_t *used)
{
    struct w32r_packet in, out;
    uint32_t at = 0, total = 0, error = 0, version = W32R_PACKET_INLINE;
    memset(&out, 0, sizeof(out));
    *used = 0;
    while (!error && at < n) {
        memset(&in, 0, sizeof(in));
        in.version = W32R_PACKET_INLINE; in.id = id; in.kind = at ? W32R_WRITE : W32R_BEGIN;
        in.total = n; in.offset = at;
        uint32_t bytes = n - at;
        if (bytes > sizeof(in.bytes)) bytes = (uint32_t)sizeof(in.bytes);
        memcpy(in.bytes, (const uint8_t *)input + at, bytes);
        error = packet(ctx, &in, &out);
        if (error) break;
        at += bytes;
        if (out.offset != at) { error = 13; break; }
        total = out.total; version = out.version;
    }
    if (!error && (total < sizeof(struct w32r_reply) || total > cap || total > W32R_MAX)) error = 13;
    at = 0;
    if (!error && version == W32R_PACKET_INLINE) {
        at = total < sizeof(out.bytes) ? total : (uint32_t)sizeof(out.bytes);
        memcpy(output, out.bytes, at);
    }
    while (!error && at < total) {
        memset(&in, 0, sizeof(in));
        in.version = version; in.id = id; in.kind = W32R_READ; in.total = total; in.offset = at;
        error = packet(ctx, &in, &out);
        if (error) break;
        uint32_t bytes = total - at;
        if (bytes > sizeof(out.bytes)) bytes = (uint32_t)sizeof(out.bytes);
        if (out.total != total || out.offset != at + bytes) { error = 13; break; }
        memcpy((uint8_t *)output + at, out.bytes, bytes);
        at += bytes;
    }
    if (!error) *used = total;
    return error;
}
#endif
