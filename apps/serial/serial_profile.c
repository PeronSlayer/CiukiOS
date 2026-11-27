/* SPDX-License-Identifier: MIT
 * CiukiOS connections: direct-COM v1 and modem v2; a HyperTerminal .ht is refused with an explanation (no public format). */
#include "serial.h"
#include "l10n.h"
#include <errno.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#if !defined(__linux__) && !defined(__APPLE__)
#include <unistd.h>
#else
int fsync(int);
#endif

/* Canonical ASCII, bounded and exact: no optional/defaulted or ignored fields. */
static int format(const struct serial_term *t, char *out, size_t cap)
{
    int n=snprintf(out, cap,
        "CiukiOS Serial %u\nport=%u\nbaud=%u\ndata=%d\nparity=%d\nstop=%d\noutputs=%u\necho=%d\nsend_lf=%d\nreceive_lf=%d\nansi=%d\n",  /* l10n-ignore */
        t->receive_folder[0] ? 3u : t->phone[0] ? 2u : 1u,t->port, t->line.baud, t->line.data_bits, t->line.parity,
        t->line.stop_bits, t->outputs, t->local_echo, t->send_lf, t->receive_lf, t->ansi);
    if ((t->phone[0] || t->receive_folder[0]) && n>=0 && (size_t)n<cap) n+=snprintf(out+n,cap-(size_t)n,"phone=%s\n",t->phone);
    if (t->receive_folder[0] && n>=0 && (size_t)n<cap) n+=snprintf(out+n,cap-(size_t)n,"auto_zmodem=%d\nfolder=%s\n",t->auto_zmodem,t->receive_folder);
    return n;
}
static int valid(const struct serial_term *t)
{
    return t->port >= 1 && t->port <= SERIAL_PORTS && serial_baud_valid(t->line.baud) &&
        t->line.data_bits >= 5 && t->line.data_bits <= 8 &&
        t->line.parity >= SERIAL_NONE && t->line.parity <= SERIAL_SPACE &&
        t->line.stop_bits >= 1 && t->line.stop_bits <= 2 && !(t->outputs & ~11u) &&
        (unsigned)t->local_echo <= 1 && (unsigned)t->send_lf <= 1 &&
        (unsigned)t->receive_lf <= 1 && (unsigned)t->ansi <= 1 &&
        memchr(t->phone,0,sizeof(t->phone)) && (!t->phone[0] || serial_phone_valid(t->phone)) &&
        (unsigned)t->auto_zmodem<=1 && memchr(t->receive_folder,0,sizeof(t->receive_folder)) &&
        !strpbrk(t->receive_folder,"\r\n") && (!t->auto_zmodem || t->receive_folder[0]);
}
void serial_profile_new(struct serial_term *t)
{
    struct serial_ops ops = t->ops;
    serial_disconnect(t); serial_close_files(t); serial_init(t, &ops);
}
int serial_profile_save(const struct serial_term *t, const char *path)
{
    char data[1024], temp[512];
    if (!path || !*path || !valid(t)) return -EINVAL;
    if (snprintf(temp, sizeof(temp), "%s.tmp", path) >= (int)sizeof(temp)) return -ENAMETOOLONG;
    int n = format(t, data, sizeof(data));
    if (n<0 || (size_t)n>=sizeof(data))return -EFBIG;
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
    /* fx-gap61 axr3: a HyperTerminal connectoid (Microsoft KB Q131227: ".HT files store settings for individual HyperTerminal
     * connections"). Hilgraeve published no description of its binary layout and no real file could be obtained to derive one
     * (docs/validation/fx-gap61-axr3.md), so it is not guessed: the user is told, and nothing is read. */
    size_t length = strlen(path);
    if (length > 3 && !strcasecmp(path + length - 3, ".ht")) {
        snprintf(t->message, sizeof(t->message), "%s", _("A HyperTerminal .ht session cannot be read: its format is not public."));
        return -ENOEXEC;
    }
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    char data[1024], canonical[1024]; size_t n = fread(data, 1, sizeof(data), f);
    int bad = ferror(f); int end = feof(f); if (fclose(f)) bad = 1;
    if (bad) return -EIO;
    if (!end || n >= sizeof(data) || memchr(data, 0, n)) return -EINVAL;
    data[n] = 0;
    /* Bound every conversion to prevent numeric overflow before validation. */
    struct serial_term *p = calloc(1, sizeof(*p));
    if (!p) return -ENOMEM;
    int used = 0; unsigned version=0;
    int fields = sscanf(data,
        "CiukiOS Serial %1u\nport=%3u\nbaud=%6u\ndata=%2d\nparity=%2d\nstop=%2d\noutputs=%3u\necho=%2d\nsend_lf=%2d\nreceive_lf=%2d\nansi=%2d\n%n",  /* l10n-ignore */
        &version,&p->port, &p->line.baud, &p->line.data_bits, &p->line.parity, &p->line.stop_bits,
        &p->outputs, &p->local_echo, &p->send_lf, &p->receive_lf, &p->ansi, &used);
    if (fields==11 && version==2 && used>0 && (size_t)used<n) {
        int tail=0;
        /* net7: canonical addresses ("+39 (02) 1234") keep their formatting. */
        if (sscanf(data+used,"phone=%40[0-9+*#,Ww ()-]\n%n",p->phone,&tail)!=1 || tail<=0) fields=0;
        else used+=tail;
    }
    if (fields==11 && version==3 && used>0 && (size_t)used<n) {
        const char *line=data+used,*endline=strchr(line,'\n');
        if (!endline || strncmp(line,"phone=",6) || endline-line<6 || endline-line>46)fields=0;
        else {
            size_t phone=(size_t)(endline-line)-6;memcpy(p->phone,line+6,phone);p->phone[phone]=0;
            used=(int)(endline-data)+1;int tail=0;
            if (sscanf(data+used,"auto_zmodem=%1d\nfolder=%511[^\r\n]\n%n",&p->auto_zmodem,p->receive_folder,&tail)!=2 || tail<=0)fields=0;
            else used+=tail;
        }
    }
    int r = -EINVAL;
    if (fields == 11 && (version==1 || version==2 || version==3) && used == (int)n && valid(p) && format(p, canonical, sizeof(canonical)) == (int)n && !memcmp(data, canonical, n)) {
        serial_disconnect(t); serial_close_files(t);
        t->port = p->port; t->line = p->line; t->outputs = p->outputs;
        t->local_echo = p->local_echo; t->send_lf = p->send_lf;
        t->receive_lf = p->receive_lf; t->ansi = p->ansi;
        strcpy(t->phone,p->phone);
        strcpy(t->receive_folder,p->receive_folder);t->auto_zmodem=p->auto_zmodem;t->zdetect_used=0;
        screen_init(&t->screen, t->ansi); t->scroll_back = 0;
        t->message[0] = 0; r = 0;
    }
    free(p);
    return r;
}

int serial_profile_open(struct serial_term *t, const char *path)
{
    int r = serial_profile_load(t, path);
    return r ? r : t->phone[0] ? serial_dial(t,t->phone) : serial_connect(t);
}
