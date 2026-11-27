/* SPDX-License-Identifier: MIT */
#include "pointprint_smb.h"
#include "pointprint_rpc.h"
#include "../files/smb_client.h"
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
int pp_smb_discover98(struct smb_client *client, const char *queue, struct pp_metadata *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    unsigned bytes = 65535;
    unsigned char reply[6], *data = malloc(bytes);
    if (!data) return -ENOMEM;
    int e = smb_print_driver52(client, queue, reply, data, &bytes);
    if (!e) e = pp_rap_info52(reply, sizeof(reply), data, bytes, out);
    free(data);
    return e;
}
struct pipe {
    struct smb_client *client;
    uint16_t fid;
    int (*poll)(void *);
    void *ctx;
};
static int pipe_write(void *v, const void *p, unsigned n)
{
    struct pipe *s = v;
    /* A complete RPC fragment fits a single pipe write. Refuse rather than
     * silently split a message without CIFS RAW_MODE/MSG_START handling. */
    if (s->client->max_buffer <= 128 || n > s->client->max_buffer - 128 || n > SMB_CHUNK) return -EMSGSIZE;
    int wrote = smb_write(s->client, s->fid, 0, p, n);
    return wrote >= 0 && (unsigned)wrote != n ? -EIO : wrote;
}
static int pipe_read(void *v, void *p, unsigned n)
{ struct pipe *s = v; return smb_read(s->client, s->fid, 0, p, n); }
static int pipe_poll(void *v)
{ struct pipe *s = v; return s->poll(s->ctx); }
int pp_smb_discover_nt(struct smb_client *client, const char *server, const char *queue,
                       int (*poll)(void *), void *ctx, struct pp_metadata *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!client || !server || !queue || !poll || !client->ipc || client->printer) return -EINVAL;
    size_t sn = strlen(server), qn = strlen(queue);
    if (!sn || sn > 127 || !qn || qn > 127) return -EINVAL;
    for (unsigned part = 0; part < 2; part++) {
        const char *s = part ? queue : server;
        if (!strcmp(s, ".") || !strcmp(s, "..")) return -EINVAL;
        for (; *s; s++) if ((unsigned char)*s < 33 || (unsigned char)*s >= 127 || strchr("\\/:*?\"<>|%", *s)) return -EINVAL;
    }
    char unc[PP_PATH], source[PP_PATH];
    snprintf(unc, sizeof(unc), "\\\\%s\\%s", server, queue);
    snprintf(source, sizeof(source), "\\\\%s\\print$\\win40\\0", server);
    struct pipe p = {.client = client, .poll = poll, .ctx = ctx};
    int e = poll(ctx);
    if (!e) e = smb_spoolss_open(client, &p.fid);
    if (e) return e;
    struct pp_rpc_io io = {&p, pipe_write, pipe_read, pipe_poll};
    e = pp_rpc_discover_nt(&io, unc, source, out);
    /* Closing the private pipe also runs down a remote handle after broken
     * RPC. It never closes the initiating tree/session or other user files. */
    int closed = client->dead ? 0 : smb_close(client, p.fid);
    if (closed && e >= 0) e = closed;
    if (e < 0) memset(out, 0, sizeof(*out));
    return e;
}
