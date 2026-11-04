/* SPDX-License-Identifier: MIT
 * CiukiOS direct-COM connection format v1; deliberately not HyperTerminal .ht. */
#include "serial.h"
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#if !defined(__linux__) && !defined(__APPLE__)
#include <unistd.h>
#else
int fsync(int);
#endif

/* Canonical ASCII, bounded and exact: no optional/defaulted or ignored fields. */
static int format(const struct serial_term *t, char *out, size_t cap)
{
    return snprintf(out, cap,
        "CiukiOS Serial 1\nport=%u\nbaud=%u\ndata=%d\nparity=%d\nstop=%d\noutputs=%u\necho=%d\nsend_lf=%d\nreceive_lf=%d\nansi=%d\n",
        t->port, t->line.baud, t->line.data_bits, t->line.parity,
        t->line.stop_bits, t->outputs, t->local_echo, t->send_lf, t->receive_lf, t->ansi);
}
static int valid(const struct serial_term *t)
{
    return t->port >= 1 && t->port <= SERIAL_PORTS && serial_baud_valid(t->line.baud) &&
        t->line.data_bits >= 5 && t->line.data_bits <= 8 &&
        t->line.parity >= SERIAL_NONE && t->line.parity <= SERIAL_SPACE &&
        t->line.stop_bits >= 1 && t->line.stop_bits <= 2 && !(t->outputs & ~11u) &&
        (unsigned)t->local_echo <= 1 && (unsigned)t->send_lf <= 1 &&
        (unsigned)t->receive_lf <= 1 && (unsigned)t->ansi <= 1;
}
void serial_profile_new(struct serial_term *t)
{
    struct serial_ops ops = t->ops;
    serial_disconnect(t); serial_close_files(t); serial_init(t, &ops);
}
int serial_profile_save(const struct serial_term *t, const char *path)
{
    char data[256], temp[512];
    if (!path || !*path || !valid(t)) return -EINVAL;
    if (snprintf(temp, sizeof(temp), "%s.tmp", path) >= (int)sizeof(temp)) return -ENAMETOOLONG;
    int n = format(t, data, sizeof(data));
    FILE *f = fopen(temp, "wbx"); /* exclusive: never truncate another writer's staging file */
    if (!f) return -errno;
    int r = 0;
    if (fwrite(data, 1, (size_t)n, f) != (size_t)n || fflush(f) || fsync(fileno(f))) r = -(errno ? errno : EIO);
    if (fclose(f) && !r) r = -(errno ? errno : EIO);
    if (!r && rename(temp, path)) r = -errno;
    if (r) remove(temp);
    return r;
}
int serial_profile_load(struct serial_term *t, const char *path)
{
    if (!path || !*path) return -EINVAL;
    if (strlen(path) >= 512) return -ENAMETOOLONG;
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    char data[256], canonical[256]; size_t n = fread(data, 1, sizeof(data), f);
    int bad = ferror(f); int end = feof(f); if (fclose(f)) bad = 1;
    if (bad) return -EIO;
    if (!end || n >= sizeof(data) || memchr(data, 0, n)) return -EINVAL;
    data[n] = 0;
    /* Bound every conversion to prevent numeric overflow before validation. */
    struct serial_term *p = calloc(1, sizeof(*p));
    if (!p) return -ENOMEM;
    int used = 0;
    int fields = sscanf(data,
        "CiukiOS Serial 1\nport=%3u\nbaud=%6u\ndata=%2d\nparity=%2d\nstop=%2d\noutputs=%3u\necho=%2d\nsend_lf=%2d\nreceive_lf=%2d\nansi=%2d\n%n",
        &p->port, &p->line.baud, &p->line.data_bits, &p->line.parity, &p->line.stop_bits,
        &p->outputs, &p->local_echo, &p->send_lf, &p->receive_lf, &p->ansi, &used);
    int r = -EINVAL;
    if (fields == 10 && used == (int)n && valid(p) && format(p, canonical, sizeof(canonical)) == (int)n && !memcmp(data, canonical, n)) {
        serial_disconnect(t); serial_close_files(t);
        t->port = p->port; t->line = p->line; t->outputs = p->outputs;
        t->local_echo = p->local_echo; t->send_lf = p->send_lf;
        t->receive_lf = p->receive_lf; t->ansi = p->ansi;
        screen_init(&t->screen, t->ansi); t->scroll_back = 0;
        t->message[0] = 0; r = 0;
    }
    free(p);
    return r;
}

int serial_profile_open(struct serial_term *t, const char *path)
{
    int r = serial_profile_load(t, path);
    return r ? r : serial_connect(t);
}
