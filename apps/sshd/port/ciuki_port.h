/* fx-ota ssh: force-included into every Dropbear translation unit
 * (build_sshd.py -include). It supplies what the CiukiOS SDK's POSIX subset
 * lacks and Dropbear references unconditionally; the implementations are in
 * ciuki_compat.c. Nothing here changes Dropbear's protocol code.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_DROPBEAR_PORT_H
#define CIUKI_DROPBEAR_PORT_H
#include "../../../sdk/private/namespace_walk.h"
#include <sys/types.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <signal.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/stat.h>
#include <getopt.h>
#include <fcntl.h>
#include <sys/socket.h>
/* newlib's string.h maps basename to __xpg_basename, which the SDK libc does
 * not ship; Dropbear's compat.c provides basename(). */
#undef basename
/* newlib declares vasprintf only for _GNU_SOURCE builds; libc.a has it. */
int vasprintf(char **out, const char *format, va_list ap);
/* Address families Dropbear names in netio.c; CiukiOS sockets are AF_INET. */
#ifndef AF_UNIX
#define AF_UNIX 1
#endif
#ifndef PF_UNSPEC
#define PF_UNSPEC 0
#endif
#ifndef AF_MAX
#define AF_MAX 32
#endif
/* Mode bits scp keeps in its wire protocol; FAT has no modes, the kernel
 * reports the fixed class bits in st_mode. */
#ifndef S_IRWXU
#define S_IRWXU 0700
#endif
#ifndef S_IRWXG
#define S_IRWXG 0070
#endif
#ifndef S_IRWXO
#define S_IRWXO 0007
#endif
#ifndef S_ISUID
#define S_ISUID 04000
#endif
#ifndef S_ISGID
#define S_ISGID 02000
#endif
#ifndef F_OK
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#endif
int access(const char *path, int mode);
#ifndef timerisset
#define timerisset(tv) ((tv)->tv_sec || (tv)->tv_usec)
#define timerclear(tv) ((tv)->tv_sec = (tv)->tv_usec = 0)
#define timercmp(a, b, op) (((a)->tv_sec == (b)->tv_sec) ? ((a)->tv_usec op (b)->tv_usec) : ((a)->tv_sec op (b)->tv_sec))
#endif

/* The SDK's <signal.h> defines SA_NOCLDSTOP since fx-ota-rt: the libc
 * accepts it and keeps it from the kernel (whose sigaction takes only
 * SA_SIGINFO), and builds the kernel record itself, so Dropbear's partially
 * assigned stack `struct sigaction` is fine. This fallback is for an older
 * SDK only, whose libc must not see the flag. */
#ifndef SA_NOCLDSTOP
#define SA_NOCLDSTOP 0
#endif
/* Signals CiukiOS does not deliver; they only name entries of Dropbear's
 * SSH signal table (common-chansession.c) and are never raised. kill() with
 * one of them returns EINVAL, which the session treats as a failed signal. */
#ifndef SIGHUP
#define SIGHUP 101
#endif
#ifndef SIGQUIT
#define SIGQUIT 103
#endif
#ifndef SIGALRM
#define SIGALRM 114
#endif
#ifndef SIGWINCH
#define SIGWINCH 128
#endif
#ifndef SIGTRAP
#define SIGTRAP 105
#endif
/* scp -p: FAT timestamps are left as written (ciuki_compat.c). */
int utimes(const char *path, const struct timeval times[2]);
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
/* fake-rfc2553's reverse lookup branch (DO_HOST_LOOKUP 0 never takes it). */
struct hostent { char *h_name; char **h_aliases; int h_addrtype; int h_length; char **h_addr_list; };
struct hostent *gethostbyaddr(const void *address, socklen_t length, int family);

/* <sys/resource.h> of the SDK has rusage only. */
struct rlimit { unsigned long rlim_cur, rlim_max; };
#define RLIMIT_CORE 4
#define RLIM_INFINITY (~0ul)
int getrlimit(int resource, struct rlimit *out);
int setrlimit(int resource, const struct rlimit *in);

pid_t setsid(void);
int gethostname(char *name, size_t length);
int clearenv(void);
int initgroups(const char *user, gid_t group);
int ioctl(int fd, unsigned long request, ...);

/* The CiukiOS account lookup used instead of getpwnam() (ciuki_auth.c). */
struct ciuki_ssh_account {
    uint32_t uid;
    uint32_t gid;
    int admin; /* member of Administrators (544) */
    char name[32];
    char home[96];
    char shell[80];
};
int ciuki_ssh_account_lookup(const char *name, struct ciuki_ssh_account *out);
/* img53L: <committed profile root>/Documents on either layout (isdir NULL:
 * stat); /Documents when a native profile folder is not found. */
int ciuki_ssh_profile_home(uint32_t uid, char *out, size_t capacity);
/* Set by fill_passwd() for the session's account; read by the environment builder. */
extern int ciuki_ssh_session_admin;
/* /System/Settings/SSH/u<uid hex>/authorized_keys (design D3). */
int ciuki_ssh_authorized_keys_path(uint32_t uid, char *out, size_t capacity);
/* Review items 3-4: the connection is accepted only when the local address
 * is an Ethernet interface's address (ciuki_net_info CONFIG: no PPP, PPTP or
 * DCC slot) and the peer lies in that interface's subnet (and is RFC 1918);
 * at most CIUKI_SSH_SESSIONS_MAX session processes exist at a time. */
#define CIUKI_SSH_SESSIONS_MAX 4
int ciuki_ssh_connection_allowed(int socket_fd, char *reason, size_t capacity);
int ciuki_ssh_session_count(void);
/* Control characters in a log line become '.', so a command cannot forge
 * a second record (ciuki_text.c, host-tested). */
void ciuki_ssh_sanitize(char *text);
/* An scp record name (C/D record, scp.c sink): one component, no '/', '\\',
 * ':', control byte, "." or ".." (ciuki_text.c, host-tested). */
int ciuki_scp_name_allowed(const char *name);

/* ciuki_log.c: kernel log line + C:\SYSTEM\LOGS\SSH.LOG append. */
void ciuki_ssh_log_line(int priority, const char *text);

/* ciuki_spawn.c / ciuki_pty.c: the process model of the port. */
struct ciuki_ssh_child {
    int in_fd;   /* parent writes the child's stdin here (-1: none) */
    int out_fd;  /* parent reads the child's stdout here */
    int err_fd;  /* parent reads the child's stderr here (-1: merged) */
    pid_t pid;
};
/* Starts /System/Services/sshd for an accepted connection: the socket as the
 * child's fd 0 and the pre-authentication pipe end as its fd 3. */
pid_t ciuki_ssh_spawn_session(const char *self_path, int socket_fd, int childpipe_fd);
/* Starts the account's shell (or `shell -c command`) over pipes; with a
 * "pty" request stderr is merged into stdout and CIUKI_PTY=1 plus the window
 * size are added to the environment (the shell echoes and edits lines). */
int ciuki_ssh_spawn_command(const char *shell, const char *command, char *const envp[],
                            int pty, uint32_t uid, struct ciuki_ssh_child *out);
/* fx-sshfix L3: after ciuki_ssh_spawn_command failed with error, the line
 * the client is sent on its stderr stream (CR LF for a pty). The length,
 * or -1. */
int ciuki_ssh_refusal_text(int error, int pty, char *out, size_t cap);
/* A name usable as USER/LOGNAME in the kernel-checked environment. */
int ciuki_ssh_env_name_valid(const char *name);
/* Pseudo-terminal emulation: a pair of pipes, remembered by master number. */
int ciuki_pty_open(int *master, int *slave, char *name, size_t namelen);
void ciuki_pty_close(int master);
void ciuki_pty_window(int master, unsigned rows, unsigned cols, unsigned xpixel, unsigned ypixel);
int ciuki_pty_window_get(int master, unsigned *rows, unsigned *cols);
/* RFC 1918 (10/8, 172.16/12, 192.168/16) and loopback peers only. */
int ciuki_ssh_peer_allowed(uint32_t ipv4_host_order);
/* Host key folder (SECRET) created at service start. */
void ciuki_ssh_prepare_folders(void);

#endif
