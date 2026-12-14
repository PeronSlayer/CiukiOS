/* fx-pointprint continuation 19: the AF_IPX socket endpoint of the NetWare transport (apps/libprint/pointprint_ipx_sock.c) over a
 * model of the kernel's IPX datagram socket (src/kernel/net/ipx.c rules: SO_BROADCAST gates the broadcast node, the carrier's socket
 * holds the wire bytes, a zero node or socket is refused, bind assigns a socket, IPX_PTYPE sets the type of what is sent next).
 * It drives pp_sap_find and pp_ncpc_open/close through the endpoint. SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_ipx_sock.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    int open, fd, family, type, protocol, broadcast, ptype, bound, closed, wait_calls, refuse_socket, refuse_bind, short_send, recv_garbage;
    struct pp_ipxs_carrier local;
    unsigned sends, ptype_sets, options;
    struct { uint8_t d[600]; size_t n; struct pp_ipxs_carrier from; } rx[8];
    unsigned head, count;
    unsigned long virtual_ms;
    struct pp_ipxs_carrier last_to; uint8_t last_ptype;
} k;
static void push(const void *d, size_t n, const struct pp_ipxs_carrier *from)
{
    assert(k.count < 8 && n <= sizeof(k.rx[0].d));
    unsigned at = (k.head + k.count++) % 8; memcpy(k.rx[at].d, d, n); k.rx[at].n = n; k.rx[at].from = *from;
}
static int s_socket(int family, int type, int protocol)
{
    if (k.refuse_socket) return -EAFNOSUPPORT;
    assert(!k.open); k.open = 1; k.fd = 9; k.family = family; k.type = type; k.protocol = protocol; k.closed = 0;
    return k.fd;
}
static int s_setsockopt(int fd, int level, int name, const void *value, unsigned length)
{
    assert(fd == k.fd && length == 4); int v; memcpy(&v, value, 4); k.options++;
    if (level == PP_IPXS_SOL_SOCKET && name == PP_IPXS_SO_BROADCAST) { k.broadcast = !!v; return 0; }
    if (level == PP_IPXS_NSPROTO_IPX && name == PP_IPXS_PTYPE) { k.ptype = v; k.ptype_sets++; return 0; }
    return -ENOPROTOOPT;
}
static int s_bind(int fd, const void *address, unsigned length)
{
    assert(fd == k.fd && length == 16); if (k.refuse_bind) return -EADDRINUSE;
    struct pp_ipxs_carrier a; memcpy(&a, address, sizeof(a));
    assert(a.family == 6 && !a.socket && !a.reserved);
    k.local = a; k.local.node[5] = 0x42; ((uint8_t *)&k.local.socket)[0] = 0x40; ((uint8_t *)&k.local.socket)[1] = 0x00; k.bound = 1;   /* node and socket assigned */
    return 0;
}
static unsigned sap_replies; static const uint8_t SERVER_NET[4] = {0, 0, 0, 1}, SERVER_NODE[6] = {0, 0, 0, 0, 0, 2};
static long s_sendto(int fd, const void *data, size_t n, const void *address, unsigned length)
{
    assert(fd == k.fd && length == 16 && k.bound);
    struct pp_ipxs_carrier to; memcpy(&to, address, sizeof(to)); const uint8_t *p = data;
    if (to.family != 6 || to.reserved) return -EAFNOSUPPORT;
    int broadcast = 1; for (unsigned i = 0; i < 6; i++) broadcast &= to.node[i] == 0xff;
    int zero = 1; for (unsigned i = 0; i < 6; i++) zero &= !to.node[i];
    if (zero || !*(uint16_t *)&to.socket) return -EADDRNOTAVAIL;
    if (broadcast && !k.broadcast) return -EACCES;
    k.sends++; k.last_to = to; k.last_ptype = (uint8_t)k.ptype;
    if (k.short_send) return (long)n - 1;
    unsigned dest = (unsigned)((uint8_t *)&to.socket)[0] << 8 | ((uint8_t *)&to.socket)[1];
    struct pp_ipxs_carrier from = {.family = 6, .reserved = 0}; memcpy(from.network, SERVER_NET, 4); memcpy(from.node, SERVER_NODE, 6);
    if (dest == 0x0452) {                                            /* SAP nearest-server query: answer with one file server */
        assert(k.ptype == 4 && n == 4 && p[0] == 0 && p[1] == 3 && p[2] == 0 && p[3] == 4);
        ((uint8_t *)&from.socket)[0] = 0x04; ((uint8_t *)&from.socket)[1] = 0x52;
        uint8_t r[66]; memset(r, 0, sizeof(r)); r[0] = 0; r[1] = 4; r[2] = 0; r[3] = 4; memcpy(r + 4, "NW_SRV", 6);
        memcpy(r + 52, SERVER_NET, 4); memcpy(r + 56, SERVER_NODE, 6); r[62] = 0x04; r[63] = 0x51; r[65] = 1;
        push(r, sizeof(r), &from); sap_replies++; return (long)n;
    }
    assert(dest == 0x0451 && k.ptype == 0x11 && n >= 7);              /* NCP: type 0x1111 slot request, 0x5555 release */
    ((uint8_t *)&from.socket)[0] = 0x04; ((uint8_t *)&from.socket)[1] = 0x51;
    uint8_t r[8] = {0x33, 0x33, p[2], 0x05, 0x01, 0x00, 0, 0};
    if (p[0] == 0x11 || p[0] == 0x55) push(r, 8, &from);
    return (long)n;
}
static int s_wait(int fd, unsigned timeout_ms)
{
    assert(fd == k.fd); k.wait_calls++;
    if (k.count) return 1;
    k.virtual_ms += timeout_ms; return 0;
}
static long s_recvfrom(int fd, void *data, size_t cap, void *address, unsigned *length)
{
    assert(fd == k.fd && k.count);
    unsigned at = k.head; k.head = (k.head + 1) % 8; k.count--;
    assert(k.rx[at].n <= cap); memcpy(data, k.rx[at].d, k.rx[at].n);
    struct pp_ipxs_carrier from = k.rx[at].from;
    if (k.recv_garbage) { from.family = 2; }
    memcpy(address, &from, sizeof(from)); *length = k.recv_garbage == 2 ? 8 : 16;
    return (long)k.rx[at].n;
}
static int s_close(int fd) { assert(fd == k.fd && k.open); k.open = 0; k.closed = 1; return 0; }
static const struct pp_ipx_sock_sys sys = {s_socket, s_setsockopt, s_bind, s_sendto, s_recvfrom, s_wait, s_close};
static int cancelled;
static int live(void *v) { assert(v == &cancelled); return cancelled ? -ECANCELED : 0; }
int main(void)
{
    struct pp_ipx_sock s;
    /* open: an IPX datagram socket, broadcast on, bound with no address; failures leave nothing open */
    memset(&k, 0, sizeof(k));
    assert(!pp_ipx_sock_open(&s, &sys, live, &cancelled) && k.open && k.family == 6 && k.type == 2 && k.protocol == 1000 && k.broadcast && k.bound && s.fd == 9);
    pp_ipx_sock_close(&s); assert(k.closed && s.fd == -1); pp_ipx_sock_close(&s);
    memset(&k, 0, sizeof(k)); k.refuse_socket = 1; assert(pp_ipx_sock_open(&s, &sys, NULL, NULL) == -EAFNOSUPPORT && !k.open);
    memset(&k, 0, sizeof(k)); k.refuse_bind = 1; assert(pp_ipx_sock_open(&s, &sys, NULL, NULL) == -EADDRINUSE && k.closed && !k.open && s.fd == -1);
    assert(pp_ipx_sock_open(NULL, &sys, NULL, NULL) == -EINVAL);
    struct pp_ipx_sock_sys partial = sys; partial.bind = NULL; assert(pp_ipx_sock_open(&s, &partial, NULL, NULL) == -ENOSYS);
    assert(pp_ipx_sock_open(&s, NULL, NULL, NULL) == -ENOSYS);                                   /* the host has no native table */
    puts("PASS IPX endpoint open: datagram socket, broadcast, bind, failures close, missing table");

    /* SAP lookup and an NCP slot through the endpoint: types per datagram, wire byte order of the socket, no repeated option calls */
    memset(&k, 0, sizeof(k));
    assert(!pp_ipx_sock_open(&s, &sys, live, &cancelled)); struct pp_ipx_ops ops = pp_ipx_sock_ops(&s);
    struct pp_sap_server found;
    assert(!pp_sap_find(&ops, PP_SAP_FILE_SERVER, NULL, 1, 500, &found) && !strcmp(found.name, "NW_SRV") && found.address.socket == 0x0451 &&
           !memcmp(found.address.node, SERVER_NODE, 6) && !memcmp(found.address.network, SERVER_NET, 4));
    assert(k.ptype == 4 && k.ptype_sets == 1 && k.sends == 1 && k.last_ptype == 4 && sap_replies == 1);
    assert(k.last_to.family == 6 && !memcmp(k.last_to.node, "\xff\xff\xff\xff\xff\xff", 6) && ((uint8_t *)&k.last_to.socket)[0] == 0x04 && ((uint8_t *)&k.last_to.socket)[1] == 0x52);
    struct pp_ncpc c; assert(!pp_ncpc_open(&c, &ops, &found.address, 3, 100) && c.connection == 0x0005 && k.ptype == 0x11 && k.ptype_sets == 2 && k.last_ptype == 0x11);
    assert(((uint8_t *)&k.last_to.socket)[0] == 0x04 && ((uint8_t *)&k.last_to.socket)[1] == 0x51);   /* high byte first in memory */
    unsigned sets = k.ptype_sets; pp_ncpc_close(&c); assert(k.ptype_sets == sets && !k.count);     /* the same type is not set again */
    puts("PASS IPX endpoint transport: SAP broadcast type 4, NCP type 0x11 once, socket bytes in wire order, addresses decoded");

    /* the semantic checks of the kernel: no reply is a timeout of the asked length, cancellation comes through poll */
    struct pp_ipx_addr from; uint8_t buf[600];
    unsigned long before = k.virtual_ms; assert(ops.recv(ops.ctx, &from, buf, sizeof(buf), 250) == 0 && k.virtual_ms == before + 250);
    cancelled = 1; assert(ops.poll(ops.ctx) == -ECANCELED); cancelled = 0; assert(!ops.poll(ops.ctx));
    struct pp_ipx_sock quiet; assert(pp_ipx_sock_open(&quiet, &(struct pp_ipx_sock_sys){0}, NULL, NULL) == -ENOSYS);   /* a zeroed table is refused, not used */
    /* send errors surface: zero node, broadcast without SO_BROADCAST (modelled by a socket that never had it), a short send, bad arguments */
    struct pp_ipx_addr to; memset(&to, 0, sizeof(to)); to.socket = 0x0451;
    assert(ops.send(ops.ctx, &to, 0x11, "x", 1) == -EADDRNOTAVAIL);
    memset(to.node, 0xff, 6); k.broadcast = 0; assert(ops.send(ops.ctx, &to, 0x11, "x", 1) == -EACCES); k.broadcast = 1;
    memset(to.node, 1, 6); k.short_send = 1; assert(ops.send(ops.ctx, &to, 0x11, "xyz", 3) == -EIO); k.short_send = 0;
    assert(ops.send(ops.ctx, &to, 0x11, NULL, 1) == -EINVAL && ops.send(ops.ctx, NULL, 0x11, "x", 1) == -EINVAL && ops.send(ops.ctx, &to, 0x11, buf, 577) == -EINVAL);
    to.socket = 0; assert(ops.send(ops.ctx, &to, 0x11, "x", 1) == -EADDRNOTAVAIL);
    /* a datagram that is not IPX, or whose address is cut, is an error and not data */
    to.socket = 0x0451; k.recv_garbage = 1; push("abcd", 4, &(struct pp_ipxs_carrier){.family = 6});
    assert(ops.recv(ops.ctx, &from, buf, sizeof(buf), 10) == -EPROTO);
    k.recv_garbage = 2; push("abcd", 4, &(struct pp_ipxs_carrier){.family = 6}); assert(ops.recv(ops.ctx, &from, buf, sizeof(buf), 10) == -EPROTO); k.recv_garbage = 0;
    assert(ops.recv(ops.ctx, NULL, buf, sizeof(buf), 10) == -EINVAL && ops.recv(ops.ctx, &from, buf, 0, 10) == -EINVAL);
    pp_ipx_sock_close(&s); assert(ops.send(ops.ctx, &to, 0x11, "x", 1) == -EINVAL && ops.recv(ops.ctx, &from, buf, sizeof(buf), 10) == -EINVAL);   /* a closed endpoint is not used */
    puts("PASS IPX endpoint errors: timeouts, cancellation, kernel refusals, short send, argument bounds, foreign datagrams, closed endpoint");
    puts("PASS P3 NetWare AF_IPX endpoint");
    return 0;
}
