/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4, PE profile: <sys/poll.h> (POSIX.1-2008 <poll.h>) for
 * src/util/libsync.h:37 (sync_wait on a sync_file descriptor, the svga and
 * nouveau winsys fence paths). msvcrt.dll has no poll and the module imports
 * no Winsock, so no descriptor of a Win32 module is pollable: poll()
 * (platform/pe_files.c) reports POLLNVAL for every entry with a descriptor
 * (POSIX: "the specified fd value is invalid" for this process's poll), and
 * sync_wait then fails with EINVAL (libsync.h:57-60), a bounded failure.
 * The kernel's linuxdrm layer exports no sync_file descriptors (doc 4.5:
 * sync_file and syncobj are excluded), so the path is not reached. Values
 * are Linux's (asm-generic/poll.h). */
#ifndef CIUKI_GALLIUM_PE_POLL_H
#define CIUKI_GALLIUM_PE_POLL_H
#ifdef __cplusplus
extern "C" {
#endif
#define POLLIN 0x001
#define POLLPRI 0x002
#define POLLOUT 0x004
#define POLLERR 0x008
#define POLLHUP 0x010
#define POLLNVAL 0x020
typedef unsigned long nfds_t;
struct pollfd {
    int fd;
    short events;
    short revents;
};
int poll(struct pollfd *, nfds_t, int);
#ifdef __cplusplus
}
#endif
#endif
