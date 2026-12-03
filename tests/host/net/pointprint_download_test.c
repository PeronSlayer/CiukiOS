/* Driver-share lease/staging fixture. Byte peers are independently authored
 * in pointprint_download_peer.py; production SMB codecs are used here.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_download.h"
#include "../../../apps/libprint/pointprint_smb.h"
#include "../../../apps/libprint/pointprint_stage.h"
#include "../../../apps/files/smb_client.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
struct owner;
struct channel { struct owner *owner; unsigned id; };
struct owner {
    struct smb_client ipc, disk;
    struct channel channels[2];
    uint64_t time, deadline[2];
    unsigned acquires, releases, arms, reads, cancelled;
    const char *fault;
};
static void write_all(const void *v, size_t n)
{
    const unsigned char *p = v;
    while (n) { ssize_t k = write(1, p, n); assert(k > 0); p += k; n -= (size_t)k; }
}
static int send_bytes(void *v, const void *p, size_t n)
{
    struct channel *c = v;
    assert(c->owner->deadline[c->id] >= c->owner->time);
    if (n > 97) n = 97;
    unsigned char tag[3] = {(unsigned char)c->id, (unsigned char)n, (unsigned char)(n >> 8)};
    write_all(tag, sizeof(tag)); write_all(p, n);
    return (int)n;
}
static int recv_bytes(void *v, void *p, size_t n)
{
    struct channel *c = v;
    assert(c->owner->deadline[c->id] >= c->owner->time);
    if (n > 131) n = 131;
    ssize_t r = read(0, p, n);
    return r < 0 ? -errno : (int)r;
}
static uint64_t now(void *v) { return ++((struct owner *)v)->time; }
static int poll(void *v)
{
    struct owner *s = v;
    if (!strcmp(s->fault, "cancel") && s->reads >= 3) s->cancelled = 1;
    return s->cancelled ? -ECANCELED : 0;
}
static int arm(void *v, struct smb_client *c, uint64_t deadline, int cleanup)
{
    struct owner *s = v;
    assert(c == &s->ipc || c == &s->disk);
    assert(deadline >= s->time && deadline - s->time <= PP_OPERATION_MS);
    s->deadline[c == &s->disk] = deadline; s->arms++;
    if (!cleanup && c == &s->disk) {
        s->reads++;
        if (!strcmp(s->fault, "deadline") && s->reads == 3) return -ETIMEDOUT;
    }
    return 0;
}
static int acquire(void *v, const char *source, uint64_t deadline, struct smb_client **client, void **lease)
{
    struct owner *s = v;
    assert(!s->acquires++ && !s->releases && deadline >= s->time);
    /* A different-server referral reaches the independent authorization
     * boundary as a resource identity, with no origin password argument. */
    assert(!strcmp(source, "\\\\win98\\PRINTER$") || !strcmp(source, "\\\\fileserver\\PRINTER$") ||
           !strcmp(source, "\\\\win98\\print$\\win40\\0"));
    if (!strcmp(s->fault, "share-denied")) return -EACCES;
    if (!strcmp(s->fault, "alias-client")) *client = &s->ipc;
    else *client = &s->disk;
    *lease = &s->disk;
    return 0;
}
static void release(void *v, void *lease)
{
    struct owner *s = v;
    assert(lease == &s->disk && s->acquires == 1 && !s->releases++);
    /* This fixture owns the entire independent disk connection. Its byte
     * peer checks successful CLOSE; dead/cancelled cleanup retires this
     * lease, never the discovery session or preexisting user mappings. */
}
int main(int argc, char **argv)
{
    assert(argc == 5);
    struct owner *s = calloc(1, sizeof(*s));
    struct pp_metadata *m = malloc(sizeof(*m));
    struct pp_manifest *manifest = malloc(sizeof(*manifest));
    struct pp_stage *stage = malloc(sizeof(*stage)); assert(s && m && manifest && stage);
    s->fault = argv[4];
    for (unsigned i = 0; i < 2; i++) {
        s->channels[i] = (struct channel){s, i}; s->deadline[i] = PP_OPERATION_MS;
        struct smb_client *c = i ? &s->disk : &s->ipc;
        c->io = (struct smb_io){&s->channels[i], send_bytes, recv_bytes};
        c->connected = 1; c->tid = i ? 88 : 77; c->uid = i ? 44 : 33;
        c->ipc = !i; c->caps = strcmp(argv[3], "lanman") ? 16 : 0; c->max_buffer = 32768;
    }
    if(!strcmp(argv[3], "nt-spoolss"))assert(!pp_smb_discover_nt(&s->ipc,"win98","LASER",poll,s,m));
    else assert(!pp_smb_discover98(&s->ipc, "LASER", m));
    uint8_t nonce[16] = {0x73, 0x19};
    assert(!pp_stage_init(stage, argv[1], nonce));
    struct pp_smb_download_ops ops = {s, now, poll, arm, acquire, release};
    struct pp_smb_origin origin = {&s->ipc, "win98", "LASER"};
    int e = pp_smb_download(m, &origin, &ops, stage, manifest), expected = atoi(argv[2]);
    if (e != expected) fprintf(stderr, "%s: got %d expected %d\n", s->fault, e, expected);
    assert(e == expected);
    assert(s->ipc.tid == 77 && s->ipc.uid == 33 && s->ipc.connected && !s->ipc.dead);
    assert(s->acquires <= 1 && s->releases == (s->acquires && strcmp(s->fault, "share-denied")));
    if (!e) {
        assert(stage->sealed && manifest->count == m->count);
        fprintf(stderr, "STAGED %s\n", stage->path);
    } else {
        const unsigned char *p = (void *)manifest;
        for (size_t i = 0; i < sizeof(*manifest); i++) assert(!p[i]);
        assert(!stage->owned);
    }
    free(stage); free(manifest); free(m); free(s);
    fprintf(stderr, "PASS disk-share download ownership and staging\n");
    return 0;
}
