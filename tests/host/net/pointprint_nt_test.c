/* Pipe-driven authored SMB/NT peer lives in test_pointprint.py.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/files/smb_client.h"
#include "../../../apps/libprint/pointprint_smb.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct context { unsigned polls, cancel; };
static int send_bytes(void *v, const void *p, size_t n)
{ (void)v; if (n > 7) n = 7; ssize_t r = write(1, p, n); return r < 0 ? -errno : (int)r; }
static int recv_bytes(void *v, void *p, size_t n)
{ (void)v; if (n > 3) n = 3; ssize_t r = read(0, p, n); return r < 0 ? -errno : (int)r; }
static int poll_attempt(void *v)
{ struct context *s = v; return s->cancel && ++s->polls == s->cancel ? -ECANCELED : 0; }
int main(int argc, char **argv)
{
    assert(argc == 3);
    struct smb_client *c = calloc(1, sizeof(*c));
    struct pp_metadata *m = malloc(sizeof(*m)); assert(c && m);
    struct context ctx = {.cancel = (unsigned)atoi(argv[2])};
    c->io = (struct smb_io){NULL, send_bytes, recv_bytes};
    c->connected = c->ipc = 1; c->tid = 77; c->uid = 33; c->caps = 16; c->max_buffer = 32768;
    int e = pp_smb_discover_nt(c, "ntpeer", "LASER", poll_attempt, &ctx, m);
    int expected = atoi(argv[1]);
    if (e != expected) fprintf(stderr, "got %d expected %d\n", e, expected);
    assert(e == expected && c->tid == 77 && c->uid == 33 && c->connected);
    if (e < 0) { const unsigned char *p = (void *)m; for (size_t i = 0; i < sizeof(*m); i++) assert(!p[i]); }
    else if (e == PP_MODEL_ONLY) {
        assert(!strcmp(m->model, "Authored Laser Printer") && !m->count && !m->source[0] && !m->driver[0]);
    }
    else assert(!strcmp(m->model, "Authored Laser Printer") && m->count == 4 && m->peer == PP_NT);
    free(m); free(c); fprintf(stderr, "PASS NT discovery through SMB and NDR32\n"); return 0;
}
