/* fx-pointprint continuation 19: the winspool relay (W32R_PRINT_CONNECT, sdk/win32/include/w32/server.h). Included by
 * registry.c. The service only queues the request, hands it to the session's desktop and keeps the result; the consent
 * prompts, the media prompts and the SYSTEM installer broker belong to the Printers program the desktop launches, so no
 * RPC byte can name a queue, a user or a file the caller could not already name. SPDX-License-Identifier: LGPL-2.1-or-later */
static struct wr_print_connection *pc_find(struct wr_server *s, uint32_t token)
{
    for (unsigned i = 0; token && i < W32R_PC_MAX; i++) if (s->print_conn[i].token == token) return &s->print_conn[i];
    return NULL;
}
/* \\server\printer: one server and one printer name, no further separators or control characters. */
static int pc_unc(const char *p)
{
    size_t n = strlen(p);
    if (n < 5 || n >= W32R_PC_PATH || p[0] != '\\' || p[1] != '\\') return 0;
    const char *server = p + 2, *slash = strchr(server, '\\');
    if (!slash || slash == server || !slash[1] || strchr(slash + 1, '\\')) return 0;
    for (const char *c = p; *c; c++) if ((unsigned char)*c < 32 || *c == '/') return 0;
    return 1;
}
/* An absolute directory: "X:\..." or "\\server\share\...", without control characters. */
static int pc_directory(const char *p)
{
    size_t n = strlen(p);
    if (n < 3 || n >= W32R_PC_PATH) return 0;
    int drive = ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z')) && p[1] == ':' && p[2] == '\\';
    int unc = p[0] == '\\' && p[1] == '\\' && p[2] && p[2] != '\\';
    for (const char *c = p; *c; c++) if ((unsigned char)*c < 32) return 0;
    return drive || unc;
}
static uint32_t pc_call(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path, const char *name,
                        struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    if (a->data_bytes || a->access) return 87;
    const int desktop = pid == s->compat_writer_pid && pid;
    struct wr_print_connection *c;
    switch (a->index) {
    case W32R_PC_CONNECT:
    case W32R_PC_DRIVER: {
        if (a->key || a->type || (a->index == W32R_PC_CONNECT ? a->flags : a->flags & ~W32R_PC_EX)) return 87;
        if (a->index == W32R_PC_CONNECT) { if (*name) return 87; if (!pc_unc(path)) return 1801; }
        else if (!pc_directory(path) || !*name || strlen(name) >= W32R_PC_NAME) return 87;
        unsigned used = 0, own = 0, slot = W32R_PC_MAX;
        for (unsigned i = 0; i < W32R_PC_MAX; i++) {
            if (!s->print_conn[i].token) { if (slot == W32R_PC_MAX) slot = i; continue; }
            used++; own += s->print_conn[i].pid == pid;
        }
        if (own >= W32R_PC_PER_CLIENT) return 170;
        if (used >= W32R_PC_MAX || slot == W32R_PC_MAX) return 170;
        uint32_t token;
        do { token = ++s->print_conn_next; if (!token) token = ++s->print_conn_next; } while (pc_find(s, token));
        c = &s->print_conn[slot];
        memset(c, 0, sizeof(*c));
        c->token = token; c->pid = pid; c->kind = a->index; c->state = W32R_PC_QUEUED;
        snprintf(c->path, sizeof(c->path), "%s", path); snprintf(c->name, sizeof(c->name), "%s", name);
        r->key = token; r->disposition = W32R_PC_QUEUED;
        if (s->printconn_notify) s->printconn_notify();   /* the desktop takes it on this event (no polling) */
        return 0;
    }
    case W32R_PC_STATUS:
    case W32R_PC_CANCEL:
        if (a->type || a->flags || *path || *name) return 87;
        if (!(c = pc_find(s, a->key))) return 87;
        if (c->pid != pid) return 5;
        if (a->index == W32R_PC_STATUS) {
            r->disposition = c->state;
            if (c->state == W32R_PC_FINISHED) { r->type = c->result; memset(c, 0, sizeof(*c)); }
            return 0;
        }
        if (c->state == W32R_PC_QUEUED) memset(c, 0, sizeof(*c));
        else if (c->state == W32R_PC_LAUNCHED) {
            c->state = W32R_PC_FINISHED; c->result = 1223;
            if (s->printconn_notify) s->printconn_notify();     /* the desktop looks again: the window it opened for this caller closes */
        }
        return 0;
    case W32R_PC_POLL:
        if (a->type || a->flags || *path || *name) return 87;
        if (!desktop) return 5;
        if (!(c = pc_find(s, a->key))) return 87;
        /* The caller waits while the request is launched and its process is alive (pc_exit clears pid when the client exits). */
        r->disposition = c->state == W32R_PC_LAUNCHED && c->pid ? W32R_PC_LAUNCHED : W32R_PC_FINISHED;
        return 0;
    case W32R_PC_TAKE: {
        if (a->key || a->type || a->flags || *path || *name) return 87;
        if (!desktop) return 5;
        struct wr_print_connection *oldest = NULL;
        for (unsigned i = 0; i < W32R_PC_MAX; i++) {
            c = &s->print_conn[i];
            if (c->token && c->state == W32R_PC_QUEUED && (!oldest || (int32_t)(c->token - oldest->token) < 0)) oldest = c;
        }
        if (!oldest) return 259;
        size_t pl = strlen(oldest->path) + 1, nl = strlen(oldest->name) + 1;
        if (cap < pl + nl) return 87;
        memcpy(bytes, oldest->path, pl); memcpy(bytes + pl, oldest->name, nl);
        r->key = oldest->token; r->type = oldest->kind == W32R_PC_DRIVER ? 2 : 1; r->disposition = oldest->pid;
        r->data_bytes = (uint32_t)(pl + nl);
        oldest->state = W32R_PC_LAUNCHED;
        return 0;
    }
    case W32R_PC_DONE:
        if (a->flags || *path || *name) return 87;
        if (!desktop) return 5;
        if (!(c = pc_find(s, a->key)) || c->state != W32R_PC_LAUNCHED) return 87;
        c->result = a->type; c->state = W32R_PC_FINISHED;
        if (!c->pid) memset(c, 0, sizeof(*c));      /* its client is gone: nobody will ask */
        return 0;
    }
    return 87;
}
/* A client's exit drops its requests; one already launched is finished for the desktop's DONE and then released. */
static void pc_exit(struct wr_server *s, uint32_t pid)
{
    for (unsigned i = 0; i < W32R_PC_MAX; i++) {
        struct wr_print_connection *c = &s->print_conn[i];
        /* The desktop that took a request is gone: nothing will report it, so its client learns ERROR_CANCELLED. */
        if (c->token && c->state == W32R_PC_LAUNCHED && pid == s->compat_writer_pid) {
            if (c->pid) { c->state = W32R_PC_FINISHED; c->result = 1223; } else memset(c, 0, sizeof(*c));
        }
        if (!c->token || c->pid != pid) continue;
        if (c->state == W32R_PC_LAUNCHED) {
            c->pid = 0;      /* DONE still finds it; no client can ask for it any more */
            if (s->printconn_notify) s->printconn_notify();     /* a caller that is gone closes the window it was waiting for */
        }
        else memset(c, 0, sizeof(*c));
    }
}
