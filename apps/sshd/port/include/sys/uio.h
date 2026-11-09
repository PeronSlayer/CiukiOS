/* fx-ota ssh: writev() for Dropbear's packet writer (ciuki_compat.c gathers
 * into one write). SPDX-License-Identifier: MIT */
#ifndef CIUKI_PORT_SYS_UIO_H
#define CIUKI_PORT_SYS_UIO_H
#include <sys/types.h>
struct iovec { void *iov_base; size_t iov_len; };
ssize_t writev(int fd, const struct iovec *iov, int count);
#define IOV_MAX 16
#endif
