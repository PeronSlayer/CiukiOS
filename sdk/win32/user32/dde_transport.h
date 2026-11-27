/* Private DDEML execute bridge. The kernel's existing WM_COPYDATA marshaller
 * copies this packet; process-private HSZ/HDDEDATA never cross processes.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DDE_TRANSPORT_H
#define CIUKI_DDE_TRANSPORT_H
#define CIUKI_DDE_CLASS "Ciuki DDEML service"
#define CIUKI_DDE_COPYDATA 0x43444445u
#define CIUKI_DDE_RAW_COPYDATA 0x43444446u
#define CIUKI_DDE_CONNECT 1u
#define CIUKI_DDE_EXECUTE 2u
#define CIUKI_DDE_CLOSE 3u
struct ciuki_dde_packet {
    uint32_t version;
    uint32_t action;
    uint32_t conversation;
    uint32_t bytes;
};
#endif
