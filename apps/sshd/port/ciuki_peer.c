/* fx-ota ssh: the service answers LAN peers only (directive item 3: "listens
 * only on the LAN interface (RFC 1918 peers)"). RFC 1918 section 3 private
 * blocks 10/8, 172.16/12, 192.168/16, plus loopback 127/8 (QEMU user-mode
 * hostfwd connections arrive from 10.0.2.2, a private address). No SDK
 * dependency: tests/host/sshd compiles this file on the host.
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
int ciuki_ssh_peer_allowed(uint32_t a)
{
    return (a >> 24) == 10u || (a >> 24) == 127u ||
           (a >> 20) == ((172u << 4) | 1u) || /* 172.16.0.0/12 */
           (a >> 16) == ((192u << 8) | 168u);
}
