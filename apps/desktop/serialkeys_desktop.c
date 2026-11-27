/* SPDX-License-Identifier: MIT
 * fx-bc-acc1 AC-6: SerialKeys, desktop side. While "Support SerialKey devices" is on, the desktop owns the chosen
 * COM port (/dev/com1..4, the f1-111 native COM ABI), feeds every received byte to the GIDEI engine
 * (serialkeys.c) and delivers its keys through the full input path (the other accessibility filters apply, as
 * keybd_event input does in Windows) and its pointer events as exact pixels. KB 260739: the port uses DTR/RTS
 * hardware handshaking; a NUL is answered with XON when ready; three NULs or a reset fall back to 300 baud;
 * a short beep reports an unknown command. Like Windows NT, the port is busy for other programs meanwhile. */
#include "desktop.h"
#include "serialkeys.h"
#include <ciuki/abi.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int ciuki_devctl(int fd, uint32_t op, void *record, uint32_t size);   /* libciuki (sysroot ciuki/com.h) */

static int sk_live(const struct desktop *d)
{ return d->shell && !d->sh.gate && !d->power.state && (d->sh.cfg.access.serial & ACC_ON); }
static void sk_line(struct desk_access *x, unsigned baud)
{
    struct ciuki_com_line l = {.version = CIUKI_COM_VERSION, .size = sizeof(l), .baud = baud, .data_bits = 8, .stop_bits = 1, .parity = 0};
    if (!ciuki_devctl(x->sk_fd, COM_SET_LINE, &l, sizeof(l))) x->sk_baud = baud;
}
static void sk_deliver(struct desktop *d, const struct sk_out *o)
{
    struct desk_access *x = &d->acc;
    for (unsigned i = 0; i < o->count; i++) {
        const struct sk_event *e = &o->ev[i];
        struct ciuki_input_event in; memset(&in, 0, sizeof(in));
        in.monotonic_ns = d->now_ns;
        switch (e->type) {
        case SK_EV_KEY: in.type = CIUKI_INPUT_KEY; in.code = e->code; in.value = e->value; desk_input(d, &in); break;
        case SK_EV_BUTTON:
            in.type = CIUKI_INPUT_BUTTON; in.code = e->code; in.value = e->value; in.source = DESK_ACCESS_SOURCE;
            desk_input(d, &in); break;
        case SK_EV_MOVE: case SK_EV_GOTO: {
            int dx = e->x, dy = e->y;
            if (e->type == SK_EV_GOTO) { dx = e->x - d->cursor_x; dy = e->y - d->cursor_y; }
            if (!dx && !dy) break;
            in.type = CIUKI_INPUT_MOTION; in.value = dx; in.value2 = dy; in.source = DESK_ACCESS_SOURCE;
            desk_input_unfiltered(d, &in); break;
        }
        case SK_EV_BAUD: if (x->sk_fd >= 0) sk_line(x, (unsigned)e->code); break;
        case SK_EV_STATUS: if (x->sk_fd >= 0) { uint8_t xon = 0x11; (void)!write(x->sk_fd, &xon, 1); } break;
        case SK_EV_ERROR: case SK_EV_RESET: desk_sound(d, SOUND_ERROR); break;
        default: break;
        }
    }
}
static void sk_close(struct desktop *d)
{
    struct desk_access *x = &d->acc;
    if (x->sk_fd < 0) return;
    struct sk_out o; memset(&o, 0, sizeof(o));
    sk_release_all(&x->sk, &o);
    sk_deliver(d, &o);
    close(x->sk_fd); x->sk_fd = -1; x->sk_port = 0;
}
/* Opens, reconfigures or closes the port as the settings say; the descriptor to poll, or -1. */
int desk_serialkeys_fd(struct desktop *d)
{
    struct desk_access *x = &d->acc;
    if (!x->sk_ready) { x->sk_fd = -1; x->sk_ready = 1; }
    const struct access_settings *s = &d->sh.cfg.access;
    if (!sk_live(d)) { sk_close(d); return -1; }
    if (x->sk_fd >= 0 && x->sk_port != s->serial_port) sk_close(d);
    if (x->sk_fd < 0) {
        if (d->now_ns < x->sk_retry_ns) return -1;
        char path[16]; snprintf(path, sizeof(path), "/dev/com%u", (unsigned)s->serial_port);
        x->sk_fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (x->sk_fd < 0) {
            if (!x->sk_logged) fprintf(stderr, "[access] serialkeys port=com%u open errno=%d\n", (unsigned)s->serial_port, errno);
            x->sk_logged = 1; x->sk_retry_ns = d->now_ns + 5000000000ull; return -1;
        }
        x->sk_logged = 0; x->sk_port = s->serial_port; x->sk_setting_baud = s->serial_baud;
        sk_init(&x->sk);
        sk_line(x, s->serial_baud);
        struct ciuki_com_modem m = {.version = CIUKI_COM_VERSION, .size = sizeof(m), .outputs = CIUKI_COM_DTR | CIUKI_COM_RTS | CIUKI_COM_RTS_CTS};
        (void)ciuki_devctl(x->sk_fd, COM_SET_MODEM, &m, sizeof(m));
        fprintf(stderr, "[access] serialkeys port=com%u baud=%u\n", (unsigned)x->sk_port, (unsigned)s->serial_baud);
    } else if (x->sk_setting_baud != s->serial_baud) {   /* the Control Panel chose another rate */
        x->sk_setting_baud = s->serial_baud; sk_line(x, s->serial_baud);
    }
    return x->sk_fd;
}
void desk_serialkeys_service(struct desktop *d)
{
    struct desk_access *x = &d->acc;
    if (!x->sk_ready || x->sk_fd < 0) return;
    uint8_t buffer[128];
    struct sk_out o;
    for (unsigned rounds = 0; rounds < 4; rounds++) {
        ssize_t n = read(x->sk_fd, buffer, sizeof(buffer));
        if (n <= 0) {
            if (n < 0 && errno != EAGAIN && errno != EINTR) { fprintf(stderr, "[access] serialkeys read errno=%d\n", errno); sk_close(d); }
            break;
        }
        for (ssize_t i = 0; i < n; i++) {
            memset(&o, 0, sizeof(o));
            sk_byte(&x->sk, buffer[i], d->cursor_x, d->cursor_y, d->now_ns, &o);
            sk_deliver(d, &o);
            if (x->sk_fd < 0) return;
        }
    }
    memset(&o, 0, sizeof(o));
    sk_tick(&x->sk, d->now_ns, &o);
    sk_deliver(d, &o);
}
uint64_t desk_serialkeys_wake(const struct desktop *d, uint64_t now)
{
    const struct desk_access *x = &d->acc;
    return x->sk_ready && x->sk_fd >= 0 ? sk_wake_ns(&x->sk, now) : 0;
}
