/* fx-ota ssh: connection admission (review items 3 and 4).
 *
 * Interface rule: the service binds every address (lwIP has one netif per
 * NIC plus the dial-up/PPTP slot), so the source-address check alone would
 * admit a VPN or PPP peer with a private address. The accepted socket's own
 * address (getsockname) must be the address of an Ethernet interface listed
 * by ciuki_net_info(CIUKI_NET_INFO_CONFIG) with the link up (dial-up, DCC
 * and PPTP addresses are reported through ciuki_dialup_control instead and
 * never appear there), and the peer must lie in that interface's subnet (so
 * a routed peer behind the gateway is refused as well). Loopback stays
 * allowed for QEMU user-mode hostfwd, whose peer is 10.0.2.2 on the guest's
 * own 10.0.2.0/24 Ethernet.
 *
 * Session cap: the listener counts its live session children (processes
 * named /System/Services/sshd whose parent is the listener) and refuses the
 * connection beyond CIUKI_SSH_SESSIONS_MAX, so a client cannot exhaust
 * CIUKI_PROCESS_MAX. SPDX-License-Identifier: MIT */
#include "ciuki_port.h"
#include <ciuki/abi.h>
#include <ciuki/net.h>
#include <ciuki/proc.h>
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int ciuki_ssh_connection_allowed(int socket_fd, char *reason, size_t capacity)
{
    struct sockaddr_in local, peer;
    socklen_t n = sizeof(local);
    if (reason && capacity) reason[0] = 0;
    if (getsockname(socket_fd, (struct sockaddr *)&local, &n) || n < sizeof(local) || local.sin_family != AF_INET) {
        if (reason) snprintf(reason, capacity, "local address unknown");
        return 0;
    }
    n = sizeof(peer);
    if (getpeername(socket_fd, (struct sockaddr *)&peer, &n) || n < sizeof(peer) || peer.sin_family != AF_INET) {
        if (reason) snprintf(reason, capacity, "peer address unknown");
        return 0;
    }
    uint32_t me = ntohl(local.sin_addr.s_addr), them = ntohl(peer.sin_addr.s_addr);
    if (!ciuki_ssh_peer_allowed(them)) {
        if (reason) snprintf(reason, capacity, "not a LAN (RFC 1918) address");
        return 0;
    }
    if ((me >> 24) == 127u && (them >> 24) == 127u) return 1;
    struct ciuki_net_control c;
    memset(&c, 0, sizeof(c)); c.version = 1; c.size = sizeof(c);
    if (ciuki_net_info(CIUKI_NET_INFO_CONFIG, &c, sizeof(c))) {
        if (reason) snprintf(reason, capacity, "interface list unavailable");
        return 0;
    }
    unsigned count = c.count;
    for (unsigned i = 0; i < count && i < 8; i++) {
        memset(&c, 0, sizeof(c)); c.version = 1; c.size = sizeof(c); c.index = i;
        if (ciuki_net_info(CIUKI_NET_INFO_CONFIG, &c, sizeof(c)) || !c.address || !c.mask || !c.link) continue;
        uint32_t address = ntohl(c.address), mask = ntohl(c.mask);
        if (address != me) continue;
        if ((them & mask) == (address & mask)) return 1;
        if (reason) snprintf(reason, capacity, "peer outside the interface subnet");
        return 0;
    }
    if (reason) snprintf(reason, capacity, "not an Ethernet interface address");
    return 0;
}

int ciuki_ssh_session_count(void)
{
    size_t bytes = sizeof(struct ciuki_proc_system) + CIUKI_PROCESS_MAX * sizeof(struct ciuki_proc_record);
    uint8_t *buffer = calloc(1, bytes);
    if (!buffer) return -1;
    int n = ciuki_proc_list(buffer, (uint32_t)bytes);
    if (n < 0) { free(buffer); return -1; }
    const struct ciuki_proc_record *r = (const struct ciuki_proc_record *)(buffer + sizeof(struct ciuki_proc_system));
    uint32_t me = (uint32_t)getpid();
    int count = 0;
    for (int i = 0; i < n; i++)
        if (r[i].ppid == me && !strncmp(r[i].name, "/System/Services/sshd", 32)) count++;
    free(buffer);
    return count;
}
