/* fx-ota ssh: Dropbear 2026.94 configure results for the CiukiOS SDK (newlib
 * libc, libciuki POSIX subset, lwIP BSD sockets). Written by hand instead of
 * running ./configure: the SDK has no fork/exec, pty, crypt, syslog, utmp,
 * getnameinfo, IPv6 or /dev/urandom; apps/sshd/port supplies the pieces
 * Dropbear needs (docs/design/ciukios-update.md, SSH lane).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DROPBEAR_CONFIG_H
#define CIUKI_DROPBEAR_CONFIG_H

#define PACKAGE_NAME "dropbear"
#define PACKAGE_TARNAME "dropbear"
#define PACKAGE_VERSION "2026.94"
#define PACKAGE_STRING "dropbear 2026.94"
#define PACKAGE_BUGREPORT "matt@ucc.asn.au"
#define PACKAGE_URL ""

#define BUNDLED_LIBTOM 1
#define STDC_HEADERS 1
#define HAVE_STDINT_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRING_H 1
#define HAVE_STRINGS_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_UNISTD_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_SYS_STAT_H 1
#define HAVE_SYS_SELECT_H 1
#define HAVE_SYS_SOCKET_H 1
#define HAVE_SYS_WAIT_H 1
#define HAVE_NETDB_H 1
#define HAVE_NETINET_IN_H 1
#define HAVE_NETINET_TCP_H 1
/* no basename() in the SDK libc: compat.c supplies Dropbear's own */
#define HAVE_PATHS_H 1
/* no <sys/utmp.h> in the SDK: utmp records are disabled */
#define HAVE_SYS_RANDOM_H 1
#define HAVE_SYS_UIO_H 1

#define HAVE_UINT8_T 1
#define HAVE_UINT16_T 1
#define HAVE_UINT32_T 1
#define HAVE_U_INT8_T 1
#define HAVE_U_INT16_T 1
#define HAVE_U_INT32_T 1
#define HAVE_STATIC_ASSERT 1
#define HAVE_UNDERSCORE_STATIC_ASSERT 1

#define HAVE_GETADDRINFO 1
#define HAVE_FREEADDRINFO 1
#define HAVE_GAI_STRERROR 1
#define HAVE_STRUCT_ADDRINFO 1
/* No getnameinfo, sockaddr_storage, in6_addr or sockaddr_in6: fake-rfc2553
 * supplies them (IPv4 only, LWIP_IPV6 0). */

#define HAVE_STRLCPY 1
#define HAVE_STRLCAT 1
#define HAVE_EXPLICIT_BZERO 1
#define HAVE_CLOCK_GETTIME 1
#define HAVE_PUTENV 1
#define HAVE_WRITEV 1
/* getrandom() is the port's wrapper over the kernel entropy source
 * (libciuki getentropy, system call 91); no /dev/urandom exists. */
#define HAVE_GETRANDOM 1

/* No fork/vfork/exec: DROPBEAR_VFORK stays 0 through the port's spawn model
 * (apps/sshd/port/ciuki_spawn.c replaces fork() + exec with ciuki_spawn). */
#define HAVE_FORK 1

#define DISABLE_SYSLOG 1
#define DISABLE_UTMP 1
#define DISABLE_UTMPX 1
#define DISABLE_WTMP 1
#define DISABLE_WTMPX 1
#define DISABLE_LASTLOG 1
#define DISABLE_PUTUTLINE 1
#define DISABLE_PUTUTXLINE 1
#define DISABLE_ZLIB 1
#define DISABLE_PAM 1

#define _FILE_OFFSET_BITS 64

#endif
