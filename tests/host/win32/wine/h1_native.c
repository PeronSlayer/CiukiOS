/* fx-triwin32 row 30: the native-process calls HHCTRL's hosted view makes.
 * Test-only, never in an image. SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * sdk/win32/help/help_browser.c starts /Programs/netsurf and talks to it over
 * two message channels with int 0x80. Built with -DH1_NATIVE this file gives
 * those calls the kernel's contract on Linux objects, so the production PE
 * runs against a real browser process (native_browser.py):
 *
 * - a channel is a SOCK_SEQPACKET pair, one whole struct ciuki_message per
 *   packet (the host NetSurf's own transport, sdk/netsurf/port/fetch_ciuki.c),
 *   with the argument checks of src/kernel/proc/channel.c channel_send;
 * - a surface is a memfd whose name carries its geometry, which, as in
 *   src/kernel/proc/surface.c, never changes; a sent descriptor is read-only;
 * - SPAWN, KILL and WAITPID go to the service (request kind 9): this process
 *   is confined and its seccomp filter would be inherited by a child.
 *
 * Everything else stays ENOSYS. */
#include "h1_services.h"
#include <ciuki/abi.h>

#define NATIVE_FD 3000
#define NATIVE_FDS 1000
#define MAPS 64
#define DONTWAIT_FLAG 1u
#define PTR(p) ((ULONG)(uintptr_t)(p))
enum { FREE, CHANNEL, SURFACE, SURFACE_READ_ONLY };
enum { NATIVE_SPAWN, NATIVE_KILL, NATIVE_WAIT };
static uint8_t kinds[NATIVE_FDS];
static struct { uint32_t address, bytes; } maps[MAPS];
static uint32_t child_pid;
static uint8_t request[8192];

static int valid(uint32_t fd, int kind) {
    if (fd < NATIVE_FD || fd >= NATIVE_FD + NATIVE_FDS) return 0;
    int k = kinds[fd - NATIVE_FD];
    return kind == SURFACE ? k == SURFACE || k == SURFACE_READ_ONLY : kind == FREE ? k != FREE : k == kind;
}
static int32_t publish(LONG host, int kind) {
    if (host < 0) return (int32_t)host;
    if (host >= NATIVE_FDS) { host_syscall(6, (ULONG)host, 0, 0, 0, 0, 0); return -24; }
    kinds[host] = (uint8_t)kind;
    return NATIVE_FD + (int32_t)host;
}
static char *number(char *p, uint32_t v) {
    char digits[10];
    unsigned n = 0;
    do digits[n++] = (char)('0' + v % 10); while (v /= 10);
    while (n) *p++ = digits[--n];
    return p;
}
static char *copy_text(char *p, const char *s) { while (*s) *p++ = *s++; *p = 0; return p; }
static void descriptor_path(char *path, uint32_t host) { *number(copy_text(path, "/proc/self/fd/"), host) = 0; }

/* "/memfd:ciuki-surface:WIDTHxHEIGHT (deleted)" */
static int surface_geometry(uint32_t host, struct ciuki_surface_info *info) {
    static const char prefix[] = "/memfd:ciuki-surface:";
    char path[32], name[128];
    descriptor_path(path, host);
    LONG n = host_syscall(85, PTR(path), PTR(name), sizeof(name) - 1, 0, 0, 0); /* readlink */
    if (n <= 0) return 0;
    name[n] = 0;
    const char *p = name;
    for (unsigned i = 0; prefix[i]; i++) if (*p++ != prefix[i]) return 0;
    uint32_t value[2] = {0, 0};
    for (unsigned k = 0; k < 2; k++) {
        while (*p >= '0' && *p <= '9') value[k] = value[k] * 10 + (uint32_t)(*p++ - '0');
        if (!k && *p++ != 'x') return 0;
    }
    if (!value[0] || !value[1]) return 0;
    uint32_t bytes = value[0] * CIUKI_SURFACE_PIXEL_BYTES * value[1];
    *info = (struct ciuki_surface_info){sizeof(*info), value[0], value[1], value[0] * CIUKI_SURFACE_PIXEL_BYTES,
                                        CIUKI_SURFACE_XRGB8888, (bytes + 4095) & ~4095u};
    return 1;
}
static int32_t create_surface(uint32_t width, uint32_t height, uint32_t format) {
    if (!width || !height || width > CIUKI_SURFACE_DIMENSION_MAX || height > CIUKI_SURFACE_DIMENSION_MAX ||
        format != CIUKI_SURFACE_XRGB8888) return -22;
    uint64_t bytes = (uint64_t)width * CIUKI_SURFACE_PIXEL_BYTES * height;
    if (bytes > CIUKI_SURFACE_MAX) return -75;
    char name[64];
    *number(copy_text(number(copy_text(name, "ciuki-surface:"), width), "x"), height) = 0;
    LONG host = host_syscall(356, PTR(name), 1 /* MFD_CLOEXEC */, 0, 0, 0, 0);
    if (host < 0) return (int32_t)host;
    LONG failed = host_syscall(93, (ULONG)host, ((uint32_t)bytes + 4095) & ~4095u, 0, 0, 0, 0); /* ftruncate */
    if (failed) { host_syscall(6, (ULONG)host, 0, 0, 0, 0, 0); return (int32_t)failed; }
    return publish(host, SURFACE);
}
static int32_t map_surface(uint32_t fd, uint32_t protection) {
    struct ciuki_surface_info info;
    if (!valid(fd, SURFACE)) return -9;
    if (!protection || protection & ~3u) return -22;
    if ((protection & 2) && kinds[fd - NATIVE_FD] == SURFACE_READ_ONLY) return -13;
    if (!surface_geometry(fd - NATIVE_FD, &info)) return -9;
    for (unsigned i = 0; i < MAPS; i++) if (!maps[i].address) {
        LONG at = host_syscall(192, 0, info.allocation_bytes, protection, 1 /* MAP_SHARED */, fd - NATIVE_FD, 0);
        if ((ULONG)at >= 0xfffff001u) return (int32_t)at;
        maps[i].address = (uint32_t)at;
        maps[i].bytes = info.allocation_bytes;
        return (int32_t)at;
    }
    return -12;
}

struct vector { ULONG base, bytes; };
struct header { ULONG name, name_bytes, vectors, vector_count, control, control_bytes, flags; };
struct control { ULONG bytes; int32_t level, type, fds[CIUKI_MESSAGE_FD_MAX]; };

static int32_t send_channel(uint32_t fd, const struct ciuki_message *m, uint32_t flags) {
    if (!valid(fd, CHANNEL)) return -9;
    if (flags & ~DONTWAIT_FLAG) return -22;
    if (m->length > CIUKI_MESSAGE_PAYLOAD_MAX || m->fd_count > CIUKI_MESSAGE_FD_MAX) return -90;
    if (m->sender_pid || m->sender_tid) return -22;
    for (unsigned i = m->length; i < sizeof(m->data); i++) if (m->data[i]) return -22;
    for (unsigned i = m->fd_count; i < CIUKI_MESSAGE_FD_MAX; i++) if (m->fds[i]) return -22;
    for (unsigned i = 0; i < m->fd_count; i++) if (!valid((uint32_t)m->fds[i], SURFACE)) return -9;
    struct ciuki_message wire = *m;
    struct vector vector = {PTR(&wire), sizeof(wire)};
    struct control control = {12 + 4 * m->fd_count, 1 /* SOL_SOCKET */, 1 /* SCM_RIGHTS */, {0}};
    struct header header = {0, 0, PTR(&vector), 1, m->fd_count ? PTR(&control) : 0, m->fd_count ? control.bytes : 0, 0};
    int32_t status = 0;
    unsigned opened = 0;
    for (; opened < m->fd_count; opened++) { /* the receiver's description is read-only (surface_attachment) */
        char path[32];
        descriptor_path(path, (uint32_t)m->fds[opened] - NATIVE_FD);
        LONG copy = host_syscall(5, PTR(path), 02000000 /* O_RDONLY|O_CLOEXEC */, 0, 0, 0, 0);
        if (copy < 0) { status = (int32_t)copy; break; }
        control.fds[opened] = (int32_t)copy;
        wire.fds[opened] = 0;
    }
    if (!status) {
        LONG sent = host_syscall(370, fd - NATIVE_FD, PTR(&header), 0x4000 | (flags ? 0x40 : 0), 0, 0, 0); /* sendmsg */
        status = sent < 0 ? (int32_t)sent : sent == (LONG)sizeof(wire) ? 0 : -5;
    }
    for (unsigned i = 0; i < opened; i++) host_syscall(6, (ULONG)control.fds[i], 0, 0, 0, 0, 0);
    return status;
}
static int32_t receive_channel(uint32_t fd, struct ciuki_message *m, uint32_t flags) {
    if (!valid(fd, CHANNEL)) return -9;
    if (flags & ~DONTWAIT_FLAG) return -22;
    struct ciuki_message wire;
    struct vector vector = {PTR(&wire), sizeof(wire)};
    struct control control = {0};
    struct header header = {0, 0, PTR(&vector), 1, PTR(&control), sizeof(control), 0};
    LONG got = host_syscall(372, fd - NATIVE_FD, PTR(&header), 0x40000000 | (flags ? 0x40 : 0), 0, 0, 0); /* recvmsg */
    if (got <= 0) return got == -104 ? 0 : (int32_t)got; /* ECONNRESET: the peer left with unread packets */
    unsigned count = header.control_bytes >= 12 && control.level == 1 && control.type == 1 ? (control.bytes - 12) / 4 : 0;
    int32_t status = got == (LONG)sizeof(wire) && !(header.flags & 0x28 /* MSG_TRUNC|MSG_CTRUNC */) &&
                     count == wire.fd_count ? 1 : -71;
    for (unsigned i = 0; i < CIUKI_MESSAGE_FD_MAX; i++) wire.fds[i] = 0;
    for (unsigned i = 0; i < count; i++) {
        if (status == 1 && (wire.fds[i] = publish(control.fds[i], SURFACE_READ_ONLY)) < 0) status = -24;
        if (status != 1) host_syscall(6, (ULONG)control.fds[i], 0, 0, 0, 0, 0);
    }
    if (status != 1) { host_print("NATIVE malformed channel packet\n"); return status; }
    wire.sender_pid = child_pid;
    *m = wire;
    return 1;
}

static int put_string(uint32_t *at, const char *s) {
    do if (*at >= sizeof(request)) return 0; else request[(*at)++] = (uint8_t)*s; while (*s++);
    return 1;
}
/* [SPAWN, argument count, descriptor count, {host, child} ...] path\0 argument\0 ... */
static int32_t spawn(const struct ciuki_spawn_args *a) {
    if (!a || a->size != sizeof(*a) || !a->path || !a->argv || a->flags || a->reserved || a->fd_count > 8) return -22;
    const struct ciuki_spawn_fd *fds = (const void *)(uintptr_t)a->fd_list;
    const uint32_t *argv = (const void *)(uintptr_t)a->argv;
    uint32_t *word = (uint32_t *)(void *)request, count = 0, used = 0;
    while (argv[count]) count++;
    word[0] = NATIVE_SPAWN; word[1] = count; word[2] = a->fd_count;
    for (uint32_t i = 0; i < a->fd_count; i++) {
        if (!valid((uint32_t)fds[i].source, FREE)) return -9;
        word[3 + 2 * i] = (uint32_t)fds[i].source - NATIVE_FD;
        word[4 + 2 * i] = (uint32_t)fds[i].target;
    }
    uint32_t at = 12 + 8 * a->fd_count;
    if (!put_string(&at, (const char *)(uintptr_t)a->path)) return -7;
    for (uint32_t i = 0; i < count; i++) if (!put_string(&at, (const char *)(uintptr_t)argv[i])) return -7;
    int32_t pid = h1_installer_rpc(9, request, at, 0, 0, &used);
    if (pid > 0) child_pid = (uint32_t)pid;
    host_print("NATIVE spawn ");host_print((const char *)(uintptr_t)a->path);
    host_print(pid > 0 ? " started\n" : " refused\n");
    return pid;
}
static int32_t process_call(uint32_t action, uint32_t pid, uint32_t signal, int32_t *status) {
    uint32_t word[3] = {action, pid, signal}, used = 0;
    int32_t reply = 0, result = h1_installer_rpc(9, word, sizeof(word), &reply, sizeof(reply), &used);
    if (status && result > 0 && used == sizeof(reply)) *status = reply;
    return result;
}

int h1_native_syscall(uint32_t call, uint32_t a, uint32_t b, uint32_t c, int32_t *out) {
    switch (call) {
    case CIUKI_SYS_CHANNEL_PAIR: {
        int32_t pair[2], *fds = (int32_t *)(uintptr_t)a;
        if (b) { *out = -22; return 1; }
        *out = (int32_t)host_syscall(360, 1 /* AF_UNIX */, 5 | 02000000 /* SOCK_SEQPACKET|SOCK_CLOEXEC */, 0, PTR(pair), 0, 0);
        if (*out) return 1;
        fds[0] = publish(pair[0], CHANNEL); fds[1] = publish(pair[1], CHANNEL);
        return 1;
    }
    case CIUKI_SYS_CHANNEL_SEND: *out = send_channel(a, (const void *)(uintptr_t)b, c); return 1;
    case CIUKI_SYS_CHANNEL_RECV: *out = receive_channel(a, (void *)(uintptr_t)b, c); return 1;
    case CIUKI_SYS_SURFACE_CREATE: *out = create_surface(a, b, c); return 1;
    case CIUKI_SYS_SURFACE_INFO: {
        struct ciuki_surface_info info;
        *out = !valid(a, SURFACE) || !surface_geometry(a - NATIVE_FD, &info) ? -9 : 0;
        if (!*out) *(struct ciuki_surface_info *)(uintptr_t)b = info;
        return 1;
    }
    case CIUKI_SYS_SURFACE_MAP: *out = map_surface(a, b); return 1;
    case CIUKI_SYS_MUNMAP:
        for (unsigned i = 0; i < MAPS; i++) if (a && maps[i].address == a) {
            *out = maps[i].bytes == b ? (int32_t)host_syscall(91, a, b, 0, 0, 0, 0) : -22;
            if (!*out) maps[i].address = 0;
            return 1;
        }
        return 0;
    case CIUKI_SYS_CLOSE:
        if (!valid(a, FREE)) return 0;
        kinds[a - NATIVE_FD] = FREE;
        *out = (int32_t)host_syscall(6, a - NATIVE_FD, 0, 0, 0, 0, 0);
        return 1;
    case CIUKI_SYS_SPAWN: *out = spawn((const void *)(uintptr_t)a); return 1;
    case CIUKI_SYS_KILL: *out = process_call(NATIVE_KILL, a, b, 0); return 1;
    case CIUKI_SYS_WAITPID: *out = process_call(NATIVE_WAIT, a, 0, (int32_t *)(uintptr_t)b); return 1;
    }
    return 0;
}
/* At the end of a run: descriptors and mappings the PE never released. */
void h1_native_report(void) {
    unsigned fds = 0, mapped = 0;
    char line[64];
    for (unsigned i = 0; i < NATIVE_FDS; i++) fds += kinds[i] != FREE;
    for (unsigned i = 0; i < MAPS; i++) mapped += maps[i].address != 0;
    copy_text(number(copy_text(number(copy_text(line, "NATIVE left open="), fds), " mapped="), mapped), "\n");
    host_print(line);
}
