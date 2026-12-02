/* The kernel's AF_IPX datagram socket behind struct pp_ipx_ops (pointprint_ncp_ipx.h): the endpoint the SAP lookup, the NCP
 * service connection and the NetWare print job run over. One unconnected SOCK_DGRAM IPX socket bound to a dynamic socket number;
 * SO_BROADCAST is on (the SAP query goes to the broadcast node); the packet type of each datagram is set with IPX_PTYPE before it
 * is sent (4 for SAP, 0x11 for NCP) and every packet type is received (no IPX_FILTERPTYPE: replies are 4 and 0x11).
 * Facts: abi.h (AF_IPX 6, NSPROTO_IPX 1000, IPX_PTYPE 0x4000, SOL_SOCKET 1, SO_BROADCAST 6, the 16-byte struct
 * ciuki_sockaddr_ipx), src/kernel/net/ipx.c (the carrier's socket field holds the wire bytes, network order; bind assigns a
 * socket from 0x4000 when it is 0; send refuses a zero node and a remote network without a router; SO_BROADCAST gates broadcasts),
 * docs/design/win32-ipx.md, Microsoft's IPX socket options (IPX_PTYPE sets the type of sent packets, IPX_FILTERPTYPE filters
 * received ones). The constants are repeated here so that this header needs no libc socket header (the host's AF_IPX is another
 * number); tests/host/net/pointprint_ipxsock_test.c asserts them against abi.h. The libc calls are behind struct
 * pp_ipx_sock_sys so that host tests can model the kernel. SPDX-License-Identifier: MIT */
#ifndef CIUKI_POINTPRINT_IPX_SOCK_H
#define CIUKI_POINTPRINT_IPX_SOCK_H
#include "pointprint_ncp_ipx.h"

#define PP_IPXS_AF_IPX 6
#define PP_IPXS_SOCK_DGRAM 2
#define PP_IPXS_NSPROTO_IPX 1000
#define PP_IPXS_PTYPE 0x4000
#define PP_IPXS_SOL_SOCKET 1
#define PP_IPXS_SO_BROADCAST 6
/* struct ciuki_sockaddr_ipx, field for field (16 bytes). */
struct pp_ipxs_carrier {
    uint16_t family;
    uint8_t network[4];
    uint8_t node[6];
    uint16_t socket;       /* the two wire bytes as they lie in memory: high byte first */
    uint16_t reserved;
};
/* Every call returns >= 0 on success (the descriptor, the byte count) and the negative errno on failure. */
struct pp_ipx_sock_sys {
    int (*socket)(int family, int type, int protocol);
    int (*setsockopt)(int fd, int level, int name, const void *value, unsigned length);
    int (*bind)(int fd, const void *address, unsigned length);
    long (*sendto)(int fd, const void *data, size_t n, const void *address, unsigned length);
    long (*recvfrom)(int fd, void *data, size_t cap, void *address, unsigned *length);
    /* 1 when a datagram can be read within timeout_ms, 0 on timeout, a negative errno otherwise. */
    int (*wait_readable)(int fd, unsigned timeout_ms);
    int (*close)(int fd);
};
struct pp_ipx_sock {
    const struct pp_ipx_sock_sys *sys;
    int fd;
    int ptype;                       /* the type currently set on the socket, -1 before the first send */
    int (*poll)(void *);             /* the session's live-and-not-cancelled test (copied into the ops), may be NULL */
    void *poll_ctx;
};
/* The libc-backed table of the native build (__CIUKIOS__; NULL elsewhere: callers pass their own). */
const struct pp_ipx_sock_sys *pp_ipx_sock_native(void);
/* Opens and binds the endpoint: 0, or the negative errno of the failing call (-EAFNOSUPPORT without the IPX stack). `sys` NULL takes
 * the native table. On failure nothing stays open. */
int pp_ipx_sock_open(struct pp_ipx_sock *, const struct pp_ipx_sock_sys *sys, int (*poll)(void *), void *poll_ctx);
void pp_ipx_sock_close(struct pp_ipx_sock *);
/* The pp_ipx_ops of an open endpoint. send: the packet type goes through IPX_PTYPE only when it changes; a short send is -EIO. recv:
 * the byte count, 0 on timeout, a negative errno; a datagram from a non-IPX address is dropped as an error (-EPROTO). */
struct pp_ipx_ops pp_ipx_sock_ops(struct pp_ipx_sock *);
#endif
