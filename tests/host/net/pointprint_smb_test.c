/* Authored RAP/SMB peer; actual smb_client transaction and print decoder.
 * The input connection represents an already authenticated IPC$ session.
 * Authentication itself remains covered by the existing SMB suites.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/files/smb_client.h"
#include "../../../apps/libprint/pointprint_smb.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned u16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static void w16(unsigned char *p, unsigned n) { p[0] = (unsigned char)n; p[1] = (unsigned char)(n >> 8); }
struct peer {
    unsigned char request[4096], response[8192], payload[2048];
    size_t sent, size, used, bytes;
    unsigned calls;
    const char *fault;
};
static void frame(struct peer *s, const unsigned char *q, unsigned displacement, unsigned n, int first)
{
    unsigned char *hdr = s->response + s->size, *p = hdr + 4;
    size_t bytes = 55 + (first ? 6 : 0) + n;
    memset(hdr, 0, bytes + 4);
    hdr[2] = (unsigned char)(bytes >> 8); hdr[3] = (unsigned char)bytes;
    memcpy(p, q, 32); p[9] |= 0x80; p[32] = 10;
    w16(p + 33, 6); w16(p + 35, (unsigned)s->bytes - 6);
    w16(p + 39, first ? 6 : 0); w16(p + 41, first ? 55 : 0);
    w16(p + 45, n); w16(p + 47, first ? 61 : 55); w16(p + 49, displacement);
    if (first) memcpy(p + 55, s->payload, 6);
    memcpy(p + (first ? 61 : 55), s->payload + 6 + displacement, n);
    w16(p + 53, (first ? 6 : 0) + n);
    if (!strcmp(s->fault, "overlap") && !first) w16(p + 49, 0);
    if (!strcmp(s->fault, "hole") && !first) w16(p + 49, displacement + 1);
    if (!strcmp(s->fault, "total") && !first) w16(p + 35, (unsigned)s->bytes - 7);
    if (!strcmp(s->fault, "offset") && first) w16(p + 47, 1);
    if (!strcmp(s->fault, "param-size")) { w16(p + 33, 5); if (first) w16(p + 39, 5); }
    if (!strcmp(s->fault, "oversize")) w16(p + 35, 65535);
    s->size += 4 + bytes;
}
static void respond(struct peer *s)
{
    const unsigned char *q = s->request + 4; assert(q[4] == 0x25 && q[32] == 14);
    assert(u16(q + 24) == 77 && u16(q + 28) == 33);
    assert(!memcmp(q + 63, "\\PIPE\\LANMAN", 13));
    unsigned offset = u16(q + 53), n = u16(q + 51);
    assert(offset + n <= s->sent - 4 && s->sent - 4 - offset - n < 4);
    const unsigned char *rap = q + offset;
    assert(u16(rap) == 70 && !memcmp(rap + 2, "zWrLh\0WzzzzzzzzN\0LASER\0", 23));
    assert(n == 31 && u16(rap + 25) == 52 && u16(rap + 27) == 65535 && !memcmp(rap + 29, "z\0", 2));
    unsigned data = (unsigned)s->bytes - 6, first = data / 2;
    frame(s, q, 0, first, 1); frame(s, q, first, data - first, 0); s->calls++;
    if (!strcmp(s->fault, "truncated")) s->size -= 3;
}
static int send_bytes(void *v, const void *p, size_t n)
{
    struct peer *s = v;
    if (n > 7) n = 7;
    assert(s->sent + n <= sizeof(s->request)); memcpy(s->request + s->sent, p, n); s->sent += n;
    if (s->sent >= 4 && s->sent == 4u + ((unsigned)s->request[1] << 16) + ((unsigned)s->request[2] << 8) + s->request[3]) respond(s);
    return (int)n;
}
static int recv_bytes(void *v, void *p, size_t n)
{
    struct peer *s = v;
    if (n > 3) n = 3;
    if (n > s->size - s->used) n = s->size - s->used;
    memcpy(p, s->response + s->used, n); s->used += n;
    return (int)n;
}
int main(int argc, char **argv)
{
    assert(argc == 4);
    struct peer *s = calloc(1, sizeof(*s)); struct smb_client *c = calloc(1, sizeof(*c));
    struct pp_metadata *m = malloc(sizeof(*m)); assert(s && c && m);
    s->fault = argv[2]; FILE *f = fopen(argv[1], "rb"); assert(f);
    s->bytes = fread(s->payload, 1, sizeof(s->payload), f); assert(feof(f) && !ferror(f) && s->bytes >= 6); assert(!fclose(f));
    c->io = (struct smb_io){s, send_bytes, recv_bytes}; c->connected = c->ipc = 1; c->tid = 77; c->uid = 33; c->max_buffer = 32768;
    assert(pp_smb_discover98(c, "bad%User", m) == -EINVAL && !s->calls);
    int expected = atoi(argv[3]); int e = pp_smb_discover98(c, "LASER", m);
    if (e != expected) fprintf(stderr, "%s: got %d expected %d\n", s->fault, e, expected);
    assert(e == expected && s->calls == 1 && c->tid == 77);
    if (e) { const unsigned char *p = (void *)m; for (size_t i = 0; i < sizeof(*m); i++) assert(!p[i]); }
    else { assert(!strcmp(m->model, "Authored Laser Printer") && m->count == 4); }
    free(m); free(c); free(s);
    puts("PASS RAP level 52 through SMB transaction and production decoder; no driver execution");
}
