/* The numbers apps/libprint/pointprint_ipx_sock.h repeats, against the kernel ABI they come from. SPDX-License-Identifier: MIT */
#include "../../../src/kernel/include/ciuki/abi.h"
#include "../../../apps/libprint/pointprint_ipx_sock.h"
_Static_assert(PP_IPXS_AF_IPX == AF_IPX, "AF_IPX");
_Static_assert(PP_IPXS_SOCK_DGRAM == SOCK_DGRAM, "SOCK_DGRAM");
_Static_assert(PP_IPXS_NSPROTO_IPX == NSPROTO_IPX, "NSPROTO_IPX");
_Static_assert(PP_IPXS_PTYPE == IPX_PTYPE, "IPX_PTYPE");
_Static_assert(PP_IPXS_SOL_SOCKET == SOL_SOCKET, "SOL_SOCKET");
_Static_assert(PP_IPXS_SO_BROADCAST == SO_BROADCAST, "SO_BROADCAST");
_Static_assert(sizeof(struct pp_ipxs_carrier) == sizeof(struct ciuki_sockaddr_ipx), "carrier size");
_Static_assert(__builtin_offsetof(struct pp_ipxs_carrier, family) == __builtin_offsetof(struct ciuki_sockaddr_ipx, family), "family");
_Static_assert(__builtin_offsetof(struct pp_ipxs_carrier, network) == __builtin_offsetof(struct ciuki_sockaddr_ipx, network), "network");
_Static_assert(__builtin_offsetof(struct pp_ipxs_carrier, node) == __builtin_offsetof(struct ciuki_sockaddr_ipx, node), "node");
_Static_assert(__builtin_offsetof(struct pp_ipxs_carrier, socket) == __builtin_offsetof(struct ciuki_sockaddr_ipx, socket), "socket");
_Static_assert(__builtin_offsetof(struct pp_ipxs_carrier, reserved) == __builtin_offsetof(struct ciuki_sockaddr_ipx, reserved), "reserved");
_Static_assert(sizeof(struct pp_ipxs_carrier) == 16, "16-byte carrier");
