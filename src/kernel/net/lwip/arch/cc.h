/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIP_CC_H
#define CIUKI_LWIP_CC_H
#include <stdint.h>
#include <stddef.h>
#ifdef LWIP_HOST
#include <sys/types.h>
/* Native host pointers require eight-byte allocator alignment. Protocol and
 * pool-count options stay identical; target measurements use i686 objects. */
#define LWIP_MEM_ALIGN_SIZE(n) (((n) + 7u) & ~7u)
#define LWIP_MEM_ALIGN_BUFFER(n) ((n) + 7u)
#define LWIP_MEM_ALIGN(p) ((void *)(((uintptr_t)(p) + 7u) & ~(uintptr_t)7u))
#endif
#ifndef BYTE_ORDER
#define BYTE_ORDER LITTLE_ENDIAN
#endif
/* Existing physical-driver seam owns netif_poll. */
#define netif_poll ciuki_lwip_netif_poll
#define atoi ciuki_lwip_atoi
#define strcmp ciuki_lwip_strcmp
#define strtol ciuki_lwip_strtol
#define strstr ciuki_lwip_strstr
#define strrchr ciuki_lwip_strrchr
long ciuki_lwip_strtol(const char *,char **,int);
char *ciuki_lwip_strstr(const char *,const char *);
char *ciuki_lwip_strrchr(const char *,int);
int ciuki_lwip_atoi(const char *);
int ciuki_lwip_strcmp(const char *, const char *);
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_STDIO_H 1
#define LWIP_NO_LIMITS_H 0
#define LWIP_PLATFORM_DIAG(x) ((void)0)
#define LWIP_PLATFORM_ASSERT(message) ciuki_lwip_assert_fail(message)
void ciuki_dns_servers_changed(void);
/* fx-resolvqual (patch 0016): the outcome of a failed DNS lookup for the
 * callbacks that follow (sockets.c); weak for harnesses without sockets.c. */
void ciuki_dns_found_status(unsigned) __attribute__((weak));
void ciuki_lwip_assert_fail(const char *);
void ciuki_lwip_assert_core(void);
void ciuki_lwip_mark_core(void);
void ciuki_lwip_alive(void);
uint32_t ciuki_lwip_rand(void);
void ciuki_ppp_seed(const unsigned char *,unsigned);
void ciuki_lwip_seed(uint64_t);
typedef uintptr_t sys_prot_t;
struct netif;
int ciuki_dun_input(struct netif *) __attribute__((weak));
struct pbuf;
/* fx-bc-nw3: NetBIOS-over-TCP name/datagram input (netbios_runtime.c). */
int ciuki_nbt_input(struct pbuf *, struct netif *) __attribute__((weak));
struct ip4_addr;
struct netif *ciuki_ip4_route(const struct ip4_addr *) __attribute__((weak));
/* fx-pppqual round 2: the name a CiukiOS PPP server (Dial-Up Server, Direct
 * Cable Connection host) sends in its CHAP/MS-CHAP Challenge (dialup.c). */
const char *ciuki_ppp_our_name(const void *) __attribute__((weak));
struct pbuf;
void ciuki_stack_dhcp_begin(struct netif *);
void ciuki_stack_dhcp_commit(struct netif *);
void ciuki_stack_dhcp_option(struct netif *,unsigned,unsigned,unsigned,const struct pbuf *,unsigned);
void ciuki_stack_dhcp_dns(struct netif *, unsigned, uint32_t);
/* fx-bc-nw6: a segment announced TCP urgent data (patch 0012, sockets.c). */
struct tcp_pcb;
void ciuki_tcp_urgent(struct tcp_pcb *) __attribute__((weak));
#endif
