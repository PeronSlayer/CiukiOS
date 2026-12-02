/* The AF_IPX socket endpoint of the NetWare print transport. See pointprint_ipx_sock.h. SPDX-License-Identifier: MIT */
#include "pointprint_ipx_sock.h"
#include <errno.h>
#include <string.h>

static int endpoint_poll(void *v)
{
    struct pp_ipx_sock *s = v;
    return s->poll ? s->poll(s->poll_ctx) : 0;
}
int pp_ipx_sock_open(struct pp_ipx_sock *s, const struct pp_ipx_sock_sys *sys, int (*poll)(void *), void *poll_ctx)
{
    if (!s) return -EINVAL;
    memset(s, 0, sizeof(*s));
    s->fd = -1; s->ptype = -1;
    if (!sys) sys = pp_ipx_sock_native();
    if (!sys || !sys->socket || !sys->setsockopt || !sys->bind || !sys->sendto || !sys->recvfrom || !sys->wait_readable || !sys->close) return -ENOSYS;
    int fd = sys->socket(PP_IPXS_AF_IPX, PP_IPXS_SOCK_DGRAM, PP_IPXS_NSPROTO_IPX);
    if (fd < 0) return fd;
    const int on = 1;
    struct pp_ipxs_carrier any;
    memset(&any, 0, sizeof(any));
    any.family = PP_IPXS_AF_IPX;                           /* network 0 (this one), node and socket 0: the stack chooses */
    int e = sys->setsockopt(fd, PP_IPXS_SOL_SOCKET, PP_IPXS_SO_BROADCAST, &on, sizeof(on));
    if (e >= 0) e = sys->bind(fd, &any, sizeof(any));
    if (e < 0) { sys->close(fd); return e; }
    s->sys = sys; s->fd = fd; s->poll = poll; s->poll_ctx = poll_ctx;
    return 0;
}
void pp_ipx_sock_close(struct pp_ipx_sock *s)
{
    if (!s || s->fd < 0 || !s->sys) return;
    (void)s->sys->close(s->fd);
    s->fd = -1;
}
static int sock_send(void *v, const struct pp_ipx_addr *to, uint8_t ptype, const void *data, size_t n)
{
    struct pp_ipx_sock *s = v;
    if (!s || s->fd < 0 || !to || (n && !data) || n > 576) return -EINVAL;      /* the classic IPX payload bound the transport keeps to */
    if (s->ptype != ptype) {
        const int value = ptype;
        int e = s->sys->setsockopt(s->fd, PP_IPXS_NSPROTO_IPX, PP_IPXS_PTYPE, &value, sizeof(value));
        if (e < 0) return e;
        s->ptype = ptype;
    }
    struct pp_ipxs_carrier a;
    memset(&a, 0, sizeof(a));
    a.family = PP_IPXS_AF_IPX;
    memcpy(a.network, to->network, 4); memcpy(a.node, to->node, 6);
    ((uint8_t *)&a.socket)[0] = (uint8_t)(to->socket >> 8); ((uint8_t *)&a.socket)[1] = (uint8_t)to->socket;
    long sent = s->sys->sendto(s->fd, data, n, &a, sizeof(a));
    if (sent < 0) return (int)sent;
    return (size_t)sent == n ? 0 : -EIO;
}
static int sock_recv(void *v, struct pp_ipx_addr *from, void *buf, size_t cap, unsigned timeout_ms)
{
    struct pp_ipx_sock *s = v;
    if (!s || s->fd < 0 || !from || !buf || !cap) return -EINVAL;
    int ready = s->sys->wait_readable(s->fd, timeout_ms);
    if (ready < 0) return ready;
    if (!ready) return 0;
    struct pp_ipxs_carrier a;
    unsigned length = sizeof(a);
    memset(&a, 0, sizeof(a));
    long got = s->sys->recvfrom(s->fd, buf, cap, &a, &length);
    if (got < 0) return (int)got;
    if (length < sizeof(a) || a.family != PP_IPXS_AF_IPX) return -EPROTO;
    memset(from, 0, sizeof(*from));
    memcpy(from->network, a.network, 4); memcpy(from->node, a.node, 6);
    from->socket = (uint16_t)((unsigned)((uint8_t *)&a.socket)[0] << 8 | ((uint8_t *)&a.socket)[1]);
    return (int)got;
}
struct pp_ipx_ops pp_ipx_sock_ops(struct pp_ipx_sock *s)
{
    return (struct pp_ipx_ops){s, endpoint_poll, sock_send, sock_recv};
}
#if defined(__CIUKIOS__) || defined(CIUKI_IPX_SOCK_LIBC)
/* The native table: the CiukiOS libc (sdk/libciuki/socket.c) passes the carrier through unchanged for AF_IPX. Every shim turns the
 * libc convention (-1 and errno) into the negative errno of the seam. */
#include <sys/socket.h>
#include <poll.h>
#include <unistd.h>
static int fail(void) { return errno ? -errno : -EIO; }
static int n_socket(int family, int type, int protocol) { int fd = socket(family, type, protocol); return fd < 0 ? fail() : fd; }
static int n_setsockopt(int fd, int level, int name, const void *value, unsigned length)
{ return setsockopt(fd, level, name, value, (socklen_t)length) < 0 ? fail() : 0; }
static int n_bind(int fd, const void *address, unsigned length)
{ return bind(fd, (const struct sockaddr *)address, (socklen_t)length) < 0 ? fail() : 0; }
static long n_sendto(int fd, const void *data, size_t n, const void *address, unsigned length)
{ ssize_t r = sendto(fd, data, n, 0, (const struct sockaddr *)address, (socklen_t)length); return r < 0 ? fail() : (long)r; }
static long n_recvfrom(int fd, void *data, size_t cap, void *address, unsigned *length)
{
    socklen_t l = (socklen_t)*length;
    ssize_t r = recvfrom(fd, data, cap, 0, (struct sockaddr *)address, &l);
    if (r < 0) return fail();
    *length = (unsigned)l;
    return (long)r;
}
static int n_wait(int fd, unsigned timeout_ms)
{
    struct pollfd p = {.fd = fd, .events = POLLIN};
    int r = poll(&p, 1, timeout_ms > 0x7fffffffu ? 0x7fffffff : (int)timeout_ms);
    if (r < 0) return fail();
    if (r == 0) return 0;
    if (p.revents & POLLNVAL) return -EBADF;
    return 1;                                                  /* readable, or an error/hang-up the next recvfrom reports */
}
static int n_close(int fd) { return close(fd) < 0 ? fail() : 0; }
static const struct pp_ipx_sock_sys native = {n_socket, n_setsockopt, n_bind, n_sendto, n_recvfrom, n_wait, n_close};
const struct pp_ipx_sock_sys *pp_ipx_sock_native(void) { return &native; }
#else
const struct pp_ipx_sock_sys *pp_ipx_sock_native(void) { return NULL; }
#endif
