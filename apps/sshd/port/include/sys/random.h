/* fx-ota ssh: getrandom() over the kernel entropy source (libciuki
 * getentropy, system call 91). SPDX-License-Identifier: MIT */
#ifndef CIUKI_PORT_SYS_RANDOM_H
#define CIUKI_PORT_SYS_RANDOM_H
#include <sys/types.h>
#define GRND_NONBLOCK 1
#define GRND_RANDOM 2
ssize_t getrandom(void *buffer, size_t length, unsigned flags);
#endif
