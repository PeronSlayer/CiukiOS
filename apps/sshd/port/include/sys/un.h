/* fx-ota ssh: Dropbear includes <sys/un.h> unconditionally; CiukiOS has no
 * AF_UNIX (stream forwarding is compiled out). SPDX-License-Identifier: MIT */
#ifndef CIUKI_PORT_SYS_UN_H
#define CIUKI_PORT_SYS_UN_H
#include <sys/socket.h>
struct sockaddr_un { sa_family_t sun_family; char sun_path[108]; };
#endif
