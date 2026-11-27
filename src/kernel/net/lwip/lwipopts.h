/* f6-10: identical kernel/host configuration. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_LWIPOPTS_H
#define CIUKI_LWIPOPTS_H
#define NO_SYS 0
#define SYS_LIGHTWEIGHT_PROT 1
#define LWIP_TCPIP_CORE_LOCKING 0
#define LWIP_TCPIP_CORE_LOCKING_INPUT 0
#define LWIP_TIMERS 1
#define LWIP_TIMERS_CUSTOM 0
#define LWIP_NETCONN 1
#define LWIP_SOCKET 0
#define LWIP_NETCONN_FULLDUPLEX 0
#define LWIP_NETCONN_SEM_PER_THREAD 0
#define LWIP_IPV4 1
#define LWIP_IPV6 0
/* Dial-Up Networking: upstream PPP FSM/framing. One PCB each for the
 * Explorer Dial-Up folder link, the Control Panel/Direct Cable Connection
 * serial session and the PPTP tunnel (Microsoft VPN Adapter, pptp.c).
 * PPP_SERVER: the Direct Cable Connection host is the PPP server. */
#define PPP_SUPPORT 1
#define PPP_SERVER 1
#define PPPOS_SUPPORT 1
#define LWIP_PPP_API 1
#define PPP_NOTIFY_PHASE 1
/* fx-pppqual round 2: the CHAP Name field of the server's Challenge (RFC 1994
 * 4.1, "the identification of the system transmitting the packet") is the
 * configured computer name, as the Windows 98 Dial-Up Server and Direct Cable
 * Connection host send it, not upstream's constant "lwIP". Expanded only in
 * auth.c link_established (chap_auth_peer), where pcb is in scope. */
#define PPP_OUR_NAME (ciuki_ppp_our_name ? ciuki_ppp_our_name(pcb) : "lwIP")
#define PAP_SUPPORT 1
#define CHAP_SUPPORT 1
#define MSCHAP_SUPPORT 1
#define CCP_SUPPORT 1
#define MPPE_SUPPORT 1
#define VJ_SUPPORT 1
#define PPP_IPV6_SUPPORT 0
#define MEMP_NUM_PPP_PCB 3
#define MEMP_NUM_PPPOS_INTERFACES 2
#define PPP_INPROC_IRQ_SAFE 0
/* Every frame starts with FLAG, including after a refused serial TX chunk. */
#define PPP_MAXIDLEFLAG 0
#define PPP_DEBUG LWIP_DBG_OFF
#define LWIP_ETHERNET 1
#define LWIP_ARP 1
#define LWIP_ICMP 1
#define LWIP_TCP 1
#define LWIP_UDP 1
#define LWIP_DHCP 1
#define LWIP_DNS 1
#define LWIP_RAW 1
#define MEMP_NUM_RAW_PCB 5   /* four ICMP sockets + the PPTP GRE endpoint */
#define DEFAULT_RAW_RECVMBOX_SIZE 8
#define LWIP_IGMP 0
#define LWIP_AUTOIP 0
#define IP_FORWARD 0
#define IP_REASSEMBLY 0
#define IP_FRAG 0
#define ETHARP_SUPPORT_VLAN 0
#define MEM_ALIGNMENT 4
#define MEM_SIZE 1048576
extern void *ciuki_lwip_heap;
#define LWIP_RAM_HEAP_POINTER ciuki_lwip_heap
#define MEM_LIBC_MALLOC 0
#define MEMP_MEM_MALLOC 0
#define PBUF_POOL_SIZE 128
#define PBUF_POOL_BUFSIZE 1536
#define MEMP_NUM_PBUF 128
#define MEMP_NUM_TCP_PCB 40
#define MEMP_NUM_TCP_PCB_LISTEN 8
#define MEMP_NUM_TCP_SEG 256
#define MEMP_NUM_UDP_PCB 20
#define MEMP_NUM_NETCONN 48
#define MEMP_NUM_NETBUF 64
#define MEMP_NUM_SYS_TIMEOUT 32
#define MEMP_NUM_TCPIP_MSG_API 64
#define MEMP_NUM_TCPIP_MSG_INPKT 64
#define TCPIP_MBOX_SIZE 64
/* Win98 DefaultRcvWindow permits a full unscaled 16-bit receive window.
 * Queue one MSS per slot plus two control/short-segment slots. The existing
 * 128-pbuf shared pool bounds total memory; no eager per-socket data buffer. */
#define DEFAULT_TCP_RECVMBOX_SIZE ((TCP_WND + TCP_MSS - 1) / TCP_MSS + 2)
#define DEFAULT_UDP_RECVMBOX_SIZE 8
#define DEFAULT_ACCEPTMBOX_SIZE 4
#define TCP_MSS 1460
#define TCP_WND 65535
#define TCP_SND_BUF 11680
#define TCP_SND_QUEUELEN 32
/* fx-dplaylan round 5: Windows 98 MaxDataRetries, default 5 (Windows 98
 * Resource Kit, "TCP/IP Registry Key Entries": "the maximum number of times
 * a segment carrying data or FIN will be retransmitted before the connection
 * is aborted"). Windows aborts when the fifth retransmission's (doubled)
 * timer expires; lwIP removes a PCB at the slow tick after its TCP_MAXRTX-th
 * retransmission, which it sends at that same expiry: 6 gives the Windows
 * abort time (63 x RTO, 189 s from a 3 s RTO). Upstream's 12 kept a vanished
 * peer's stream, and a blocking send into its full buffer, for about 19
 * minutes on a LAN RTO. Zero-window probes count toward the same limit only
 * while unanswered: lwIP restarts the count on every segment from the peer
 * (tcp_in.c tcp_process), so a live receiver is probed indefinitely (RFC 1122
 * 4.2.2.17). Connection attempts keep TCP_SYNMAXRTX 6. */
#define TCP_MAXRTX 6
#define TCP_LISTEN_BACKLOG 1
#define LWIP_WND_SCALE 0
#define LWIP_TCP_KEEPALIVE 0
#define SO_REUSE 1
#define SO_REUSE_RXTOALL 0
#define IP_SOF_BROADCAST 1
#define IP_SOF_BROADCAST_RECV 0
/* With public timeouts outside netconn, api_lib initializes ceil(ms/500)+1
 * polls. 500 selects TWO polls, each 500 ms: transport cleanup <= 1 second. */
#define LWIP_TCP_CLOSE_TIMEOUT_MS_DEFAULT 500
#define LWIP_SO_SNDTIMEO 0
#define LWIP_SO_RCVTIMEO 0
#define LWIP_SO_LINGER 1
#define ARP_TABLE_SIZE 16
#define ARP_QUEUEING 1
#define ARP_QUEUE_LEN 2
#define MEMP_NUM_ARP_QUEUE 32
#define LWIP_DHCP_DOES_ACD_CHECK 1
#define DNS_TABLE_SIZE 8
#define DNS_MAX_NAME_LENGTH 256
#define DNS_MAX_SERVERS 3
#define LWIP_DNS_SECURE 7
#define LWIP_DHCP_MAX_DNS_SERVERS 3
#define LWIP_DHCP_GET_NTP_SRV 0
#define LWIP_NETIF_LOOPBACK 1
#define LWIP_HAVE_LOOPIF 1
#define LWIP_LOOPBACK_MAX_PBUFS 16
#define LWIP_NETIF_STATUS_CALLBACK 1
#define LWIP_NETIF_LINK_CALLBACK 1
/* pptp.c closes the tunnel when its lower interface goes down or away. */
#define LWIP_NETIF_EXT_STATUS_CALLBACK 1
#define LWIP_STATS 1
#define LWIP_STATS_DISPLAY 0
#define LWIP_STATS_LARGE 1
#define MIB2_STATS 1
#define LWIP_SO_RCVBUF 1
#define CHECKSUM_GEN_IP 1
#define CHECKSUM_GEN_UDP 1
#define CHECKSUM_GEN_TCP 1
#define CHECKSUM_GEN_ICMP 1
#define CHECKSUM_CHECK_IP 1
#define CHECKSUM_CHECK_UDP 1
#define CHECKSUM_CHECK_TCP 1
#define CHECKSUM_CHECK_ICMP 1

/* Port hooks, explicitly additional to the contract's option table. */
#define LWIP_ASSERT_CORE_LOCKED() ciuki_lwip_assert_core()
#define LWIP_MARK_TCPIP_THREAD() ciuki_lwip_mark_core()
#define LWIP_TCPIP_THREAD_ALIVE() ciuki_lwip_alive()
#define LWIP_RAND() ciuki_lwip_rand()
#define LWIP_HOOK_TCP_PCB_EXHAUSTED() 1
#define LWIP_HOOK_DHCP_PARSE_OPTION(n,d,s,m,t,o,l,p,a) do {(void)(m);ciuki_stack_dhcp_option(ip_current_input_netif(),t,o,l,p,a);}while(0)
#define LWIP_HOOK_DHCP_DNS_SERVER(n, i, a) ciuki_stack_dhcp_dns(n, i, a)
#define LWIP_HOOK_DNS_SERVER_CHANGED() ciuki_dns_servers_changed()
#define LWIP_HOOK_DNS_FOUND_STATUS(s) do { if (ciuki_dns_found_status) ciuki_dns_found_status(s); } while (0)
#define LWIP_ERRNO_INCLUDE <ciuki/abi.h>
#define LWIP_HOOK_IP4_INPUT(p,n) ((ciuki_dun_input ? ciuki_dun_input(n) : 0) || (ciuki_nbt_input ? ciuki_nbt_input(p,n) : 0))
/* PPTP host route to the tunnel server and class route (pptp.c). */
#define LWIP_HOOK_IP4_ROUTE(dest) (ciuki_ip4_route ? ciuki_ip4_route(dest) : NULL)
#define LWIP_HOOK_TCP_ISN(local, lp, remote, rp) ciuki_lwip_rand()
#define LWIP_NETIF_HOSTNAME 1
#endif
