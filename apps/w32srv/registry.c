/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. Single-threaded authenticated owner. */
#define _POSIX_C_SOURCE 200809L
#include "registry.h"
#include "../desktop/session_profile.h"
#include <stdlib.h>
#include <string.h>
#include "../../sdk/libreg/casefold.h"
#include "console_impl.h"

static uint32_t scalar(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t c = *s++, min; unsigned n;
    if (c < 128) { *p = (const char *)s; return c; }
    if (c >= 0xc2 && c <= 0xdf) { c &= 31; n = 1; min = 128; }
    else if (c >= 0xe0 && c <= 0xef) { c &= 15; n = 2; min = 2048; }
    else if (c >= 0xf0 && c <= 0xf4) { c &= 7; n = 3; min = 65536; }
    else return UINT32_MAX;
    while (n--) { if ((*s & 192) != 128) return UINT32_MAX; c = (c << 6) | (*s++ & 63); }
    if (c < min || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff)) return UINT32_MAX;
    *p = (const char *)s; return c;
}
int wr_name(const char *s)
{
    unsigned count = 0;
    if (!s || strlen(s) >= W32R_NAME) return 0;
    while (*s) if (scalar(&s) == UINT32_MAX || ++count > 255) return 0;
    return 1;
}
struct cursor { const char *s; uint32_t pending[3]; unsigned at; };
static uint32_t fold(struct cursor *f)
{
    if (f->at < 3 && f->pending[f->at]) return f->pending[f->at++];
    if (!*f->s) return 0;
    uint32_t c = scalar(&f->s);
    if (c == UINT32_MAX) { f->s = ""; return c; }
    size_t lo = 0, hi = sizeof(folds) / sizeof(*folds);
    while (lo < hi) { size_t m = (lo + hi) / 2; if (folds[m].from < c) lo = m + 1; else hi = m; }
    memset(f->pending, 0, sizeof(f->pending)); f->at = 1;
    if (lo < sizeof(folds) / sizeof(*folds) && folds[lo].from == c) {
        memcpy(f->pending, folds[lo].to, sizeof(f->pending)); return f->pending[0];
    }
    return c;
}
int wr_equal(const char *a, const char *b)
{
    struct cursor x = {.s = a}, y = {.s = b};
    for (;;) { uint32_t c = fold(&x), d = fold(&y); if (c != d || c == UINT32_MAX) return 0; if (!c) return 1; }
}
uint32_t wr_crc(const void *v, size_t n)
{
    const uint8_t *s = v; uint32_t crc = UINT32_MAX;
    while (n--) { crc ^= *s++; for (unsigned b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1))); }
    return ~crc;
}
/* Escaped text accounting is exact, so failure at 4 MiB precedes mutation. */
static size_t escaped(const char *s)
{
    size_t n = 0;
    for (; *s; s++) { unsigned c = (unsigned char)*s; n += c < 32 || c == 127 || c == '\\' || c == '[' || c == ']' || c == '=' || c == ':' ? 4 : 1; }
    return n;
}
static size_t key_path_size(struct wr_key *k)
{
    size_t n = escaped(k->name);
    while (k->parent) { k = k->parent; n += 4 + escaped(k->name); }
    return n;
}
/* fx-sshchk round 4 decision 5: a mounted hive's keys outside its HKU
 * branch (a demoted user's HKU root and .DEFAULT) live in the mount's stash,
 * still reachable through a handle opened before the logon that demoted
 * them; their subkeys are there or, created since, in s->keys. The second
 * list that can hold k's subkeys, NULL for any other key. */
/* fx-xf5: the RegLoadKey hive h (WR_HIVE_FILE+f), NULL for any other. */
static struct wr_file_hive *file_hive(const struct wr_server *s, unsigned h)
{
    if (!WR_FILE_HIVE(h) || !s->files) return NULL;
    unsigned f = h - WR_HIVE_FILE;
    return f < s->file_count && s->files[f].used ? &s->files[f] : NULL;
}
static void hive_free(struct wr_server *);   /* hive.inc */
static struct wr_key *stash_of(const struct wr_server *s, const struct wr_key *k)
{
    if (!k || k->hive < WR_HIVE_MOUNT || !s->mounts) return NULL;
    unsigned m = k->hive - WR_HIVE_MOUNT;
    return m < s->mount_count && s->mounts[m].used ? s->mounts[m].stash : NULL;
}
struct wr_key *wr_child(struct wr_server *s, struct wr_key *parent, const char *name)
{
    for (unsigned l = 0; l < 2; l++)
        for (struct wr_key *k = l ? stash_of(s, parent) : s->keys; k; k = k->next)
            if (!k->deleted && k->parent == parent && wr_equal(k->name, name)) return k;
    return NULL;
}
static void dirty(struct wr_server *s, unsigned h)
{
    if (!WR_PERSISTENT(h)) return;
    /* fx-xf5: a loaded hive's file is written by its client at unload
     * (W32R_HIVE_UNLOAD); round 2: its changes go to the service's
     * LOADED.CRG record by the lazy rule meanwhile. */
    struct wr_file_hive *f = file_hive(s, h);
    if (f) {
        f->unsaved = 1; f->generation++;
        if (!s->loaded.dirty) s->loaded.dirty_since = s->now;
        s->loaded.dirty = 1; return;
    }
    struct wr_hive *v = wr_hive_at(s, h);
    if (!v) return;
    if (!v->dirty) v->dirty_since = s->now;
    v->dirty = 1;
}
struct wr_key *wr_add_key(struct wr_server *s, struct wr_key *parent, const char *name, unsigned h)
{
    if (!wr_name(name) || strchr(name, '\\')) return NULL;
    size_t length = strlen(name); unsigned depth = 1;
    for (struct wr_key *p = parent; p; p = p->parent) {
        length += strlen(p->name) + 1;
        if (++depth > 255 || length >= W32R_PATH) return NULL;
    }
    size_t cost = escaped(name) + (parent ? key_path_size(parent) + 4 : 0) + 3;
    struct wr_hive *state = WR_PERSISTENT(h) ? wr_hive_at(s, h) : NULL;
    if (state && state->text + cost > W32R_TEXT) return NULL;
    struct wr_key *k = calloc(1, sizeof(*k));
    if (!k) return NULL;
    k->name = strdup(name);
    if (!k->name) { free(k); return NULL; }
    k->parent = parent; k->hive = h;
    struct wr_key **tail = &s->keys; while (*tail) tail = &(*tail)->next; *tail = k;
    if (state) state->text += cost;
    dirty(s, h); return k;
}
static struct wr_value *value(struct wr_key *k, const char *name)
{
    for (struct wr_value *v = k->values; v; v = v->next) if (wr_equal(v->name, name)) return v;
    return NULL;
}
static size_t value_cost(struct wr_value *v) { return escaped(v->name) + 11 + (size_t)v->bytes * 2; }
static uint32_t characters(const char *text, int wide)
{
    uint32_t n = 0;
    while (*text) { uint32_t c = scalar(&text); n += wide && c > 65535 ? 2 : 1; }
    return n;
}
uint32_t wr_put(struct wr_server *s, struct wr_key *k, const char *name, uint32_t type, const void *data, uint32_t n)
{
    if (!wr_name(name) || n > W32R_DATA || (!data && n)) return 87;
    if (type != 0 && type != 1 && type != 2 && type != 3 && type != 4 && type != 7) return 87;
    if (type == 4 && n != 4) return 87;
    struct wr_value *v = value(k, name);
    size_t cost = escaped(name) + 11 + (size_t)n * 2, old = v ? value_cost(v) : 0;
    struct wr_hive *state = WR_PERSISTENT(k->hive) ? wr_hive_at(s, k->hive) : NULL;
    if (state && state->text - old + cost > W32R_TEXT) return 8;
    /* fx-netshare-io: rewriting a value with the same type and data is not a
     * change; it must not mark the hive dirty (a 2 s commit with syncs). */
    if (v && v->type == type && v->bytes == n && (!n || !memcmp(v->data, data, n))) return 0;
    uint8_t *copy = malloc(n ? n : 1);
    if (!copy) return 8;
    if (n) memcpy(copy, data, n);
    if (!v) {
        v = calloc(1, sizeof(*v));
        if (!v) { free(copy); return 8; }
        v->name = strdup(name);
        if (!v->name) { free(v); free(copy); return 8; }
        struct wr_value **tail = &k->values; while (*tail) tail = &(*tail)->next; *tail = v;
    }
    free(v->data); v->data = copy; v->type = type; v->bytes = n;
    if (state) state->text = state->text - old + cost;
    dirty(s, k->hive); return 0;
}
static void free_values(struct wr_value *v)
{
    while (v) { struct wr_value *next = v->next; free(v->name); free(v->data); free(v); v = next; }
}
uint32_t wr_remove_value(struct wr_server *s, struct wr_key *k, const char *name)
{
    if (!WR_PERSISTENT(k->hive)) return 5;
    struct wr_value **at = &k->values; while (*at && !wr_equal((*at)->name, name)) at = &(*at)->next;
    if (!*at) return 2;
    struct wr_value *v = *at; *at = v->next; struct wr_hive *state = wr_hive_at(s, k->hive); if (state) state->text -= value_cost(v); v->next = NULL; free_values(v); dirty(s, k->hive);
    return 0;
}
struct wr_key *wr_walk(struct wr_server *s, unsigned hive, const char *path)
{
    struct wr_key *k = hive < 4 ? s->roots[hive] : NULL; char part[W32R_NAME];
    while (k && path && *path) {
        const char *e = strchr(path, '\\'); size_t n = e ? (size_t)(e - path) : strlen(path);
        if (!n || n >= sizeof(part)) return NULL;
        memcpy(part, path, n); part[n] = 0; k = wr_child(s, k, part);
        if (!e) break; path = e + 1;
    }
    return k;
}
uint32_t wr_client_join(struct wr_server *s,uint32_t pid)
{
    if(!pid)return 87;
    for(unsigned i=0;i<s->live_count;i++)if(s->live[i]==pid)return 0;
    if(s->live_count>=WR_LIVE)return 8;
    /* A process-local identity in the existing durable SERVICE.CRS store
     * survives a service crash even for a program with no USER windows.
     * Reconcile checks the OS process snapshot before restoring it. */
    struct w32r_request a={.op=W32R_ATOM_FIND,.index=1};struct w32r_reply r={0};uint8_t bytes[W32R_NAME];
    uint32_t e=wr_directory_call(s,pid,&a,WR_CLIENT_MARKER,NULL,&r,bytes);
    if(e==6){a.op=W32R_ATOM_ADD;e=wr_directory_call(s,pid,&a,WR_CLIENT_MARKER,NULL,&r,bytes);}
    if(e)return e;
    s->live[s->live_count++]=pid;return 0;
}
void wr_destroy(struct wr_server *s)
{
    wc_destroy(s);
    free(s->ending); free(s->power); free(s->power_query);
    while (s->handles) { struct wr_handle *h = s->handles; s->handles = h->next; free(h); }
    while (s->keys) { struct wr_key *k = s->keys; s->keys = k->next; free_values(k->values); free(k->name); free(k); }
    for (unsigned m = 0; s->mounts && m < s->mount_count; m++)   /* fx-sshchk decision 3 */
        while (s->mounts[m].stash) { struct wr_key *k = s->mounts[m].stash; s->mounts[m].stash = k->next; free_values(k->values); free(k->name); free(k); }
    free(s->mounts);
    hive_free(s);   /* fx-xf5: loaded-hive records and stages (their keys are in s->keys) */
    wr_directory_free(s); memset(s, 0, sizeof(*s));
}
int wr_init(struct wr_server *s, const struct wr_io *io, uint64_t now)
{
    memset(s, 0, sizeof(*s)); s->io = *io; s->now = now;
    if (!wr_load(s) || !wr_directory_init(s)) { wr_destroy(s); return 0; }
    return 1;
}
int wr_init_secure_at(struct wr_server *s,const struct wr_io *io,uint64_t now,uint32_t boot)
{
    memset(s,0,sizeof(*s));s->io=*io;s->now=now;s->secured=1;
    s->boot_epoch=boot;   /* fx-xf5 round 3: LOADED.CRG's boot check (wr_loaded_restore) */
    strcpy(s->user_branch,".DEFAULT"); /* SYSTEM logon/template context only */
    if(!wr_load(s)){wr_destroy(s);return 0;}
    return 1;
}
int wr_init_secure(struct wr_server *s,const struct wr_io *io,uint64_t now){return wr_init_secure_at(s,io,now,0);}
/* fx-sshchk round 3: hive state by index; mounts keep theirs in the record. */
unsigned wr_hive_end(const struct wr_server *s) { return WR_HIVE_MOUNT + (s->mounts ? s->mount_count : 0); }
int wr_hive_loaded(const struct wr_server *s, unsigned h)
{
    if (h < WR_HIVE_MOUNT) return 1;
    if (WR_FILE_HIVE(h)) return file_hive(s, h) != NULL;   /* fx-xf5 */
    return s->mounts && h - WR_HIVE_MOUNT < s->mount_count && s->mounts[h - WR_HIVE_MOUNT].used;
}
struct wr_hive *wr_hive_at(struct wr_server *s, unsigned h)
{
    if (h < WR_HIVE_MOUNT) return &s->hive[h];
    if (WR_FILE_HIVE(h)) { struct wr_file_hive *f = file_hive(s, h); return f ? &f->state : NULL; }   /* fx-xf5 */
    return wr_hive_loaded(s, h) ? &s->mounts[h - WR_HIVE_MOUNT].state : NULL;
}
/* fx-w32fix round 3 (lead decision 1): a hive's lazy commit waits while
 * requests flow, as the window directory's checkpoint does (wr_lazy_due:
 * 2000 ms after the first change and WR_DIRECTORY_QUIET after the last
 * request, at the latest WR_DIRECTORY_CAP after the first change). */
uint64_t wr_hive_deadline(struct wr_server *s)
{
    uint64_t due = UINT64_MAX;
    for (unsigned h = 0; h < wr_hive_end(s); h++) {
        struct wr_hive *v = WR_PERSISTENT(h) ? wr_hive_at(s, h) : NULL;
        if (v && v->dirty) { uint64_t at = wr_lazy_due(v->dirty_since, s->request_at); if (at < due) due = at; }
    }
    if (s->loaded.dirty) { uint64_t at = wr_lazy_due(s->loaded.dirty_since, s->request_at); if (at < due) due = at; }   /* fx-xf5 round 2 */
    return due;
}
void wr_hive_retry(struct wr_server *s, uint64_t now)
{
    for (unsigned h = 0; h < wr_hive_end(s); h++) {
        struct wr_hive *v = WR_PERSISTENT(h) ? wr_hive_at(s, h) : NULL;
        if (v && v->dirty) v->dirty_since = now;
    }
    if (s->loaded.dirty) s->loaded.dirty_since = now;   /* fx-xf5 round 2 */
}
/* fx-acc4: the lazily checkpointed window directory (directory.c) commits
 * here in every mode, session_only too, so the orderly exit, a profile
 * switch and RegFlushKey persist it (fx-w32fix round 2: no longer a
 * client's exit, wr_exit); a directory failure does not stop the hive
 * commits. */
uint32_t wr_flush(struct wr_server *s)
{
    uint32_t d = wr_directory_commit(s, 1);
    if(s->session_only)return d;
    for (unsigned h = 0; h < wr_hive_end(s); h++) if (WR_PERSISTENT(h) && wr_hive_loaded(s, h)) { uint32_t e = wr_commit(s, h); if (e) return e; }
    { uint32_t e = wr_loaded_commit(s); if (e) return e; }   /* fx-xf5 round 2: the changed loaded hives */
    return d;
}
uint32_t wr_tick(struct wr_server *s, uint64_t now)
{
    s->now = now;
    uint32_t d = wr_directory_commit(s, 0); /* fx-acc4: after 2000 ms dirty, also in session_only */
    if(s->session_only)return d;
    for (unsigned h = 0; h < wr_hive_end(s); h++) {
        struct wr_hive *v = WR_PERSISTENT(h) && wr_hive_loaded(s, h) ? wr_hive_at(s, h) : NULL;
        if (v && v->dirty && now >= wr_lazy_due(v->dirty_since, s->request_at)) { uint32_t e = wr_commit(s, h); if (e) return e; }
    }
    if (s->loaded.dirty && now >= wr_lazy_due(s->loaded.dirty_since, s->request_at)) { uint32_t e = wr_loaded_commit(s); if (e) return e; }
    return d;
}
static void collect_deleted(struct wr_server *);
static void pc_exit(struct wr_server *, uint32_t pid);
uint32_t wr_exit(struct wr_server *s, uint32_t pid)
{
    wc_exit(s,pid);
    if (s->profile_owner==pid) s->profile_owner=0;
    pc_exit(s,pid);
    if (s->shell_exit) s->shell_exit(s->shell, pid);
    /* A requester that dies before the desktop consumes its request still
     * ends the session: Windows proceeds once ExitWindowsEx has returned,
     * so s->session is deliberately not tied to the requester's lifetime. */
    for (unsigned i = 0; i < s->live_count; i++) if (s->live[i] == pid) { s->live[i] = s->live[--s->live_count]; break; }
    /* fx-w32fix round 2 (lead decision 2): a client's exit commits nothing.
     * Its window and atom removals and the hive changes it made stay with the
     * lazy flusher (wr_tick: wr_directory_commit's rule, hives 2000 ms after
     * they became dirty), as Windows commits a hive on its lazy flush, on
     * RegFlushKey, at unload and at shutdown, never at a process's exit.
     * Before this every link that closed (one per Win32 process, one per
     * Registry Checker call, one per short-lived tool) paid a write and two
     * fsyncs per dirty hive, and every w32srv client exit a directory
     * checkpoint, on the service's only thread. */
    uint32_t d = s->directory&&!s->secured?wr_directory_exit(s, pid):0;
    wr_hive_exit(s, pid);   /* fx-xf5: its staged hive image */
    struct wr_handle **at = &s->handles;
    while (*at) { struct wr_handle *h = *at; if (h->pid == pid) { *at = h->next; free(h); } else at = &h->next; }
    collect_deleted(s);
    return d;
}
static int wr_administrator(const struct wr_server *s)
{
    if(!s->subject.uid)return 1;
    for(unsigned i=0;i<s->subject.group_count&&i<8;i++)if(s->subject.groups[i]==544)return 1;
    return 0;
}
/* fx-instacc round 6 (third review, item 4): k (a key or a prospective
 * child) lies at or below WR_RESERVED_RESTART of the machine hive or of a
 * user branch (HKU\<branch>\Software\CiukiOS\Restart).
 * Round 7 (fourth review, item 3): only the root-relative prefix decides:
 * the walk to the root keeps the four keys nearest the root (a ring), so a
 * key of any depth wr_add_key admits (up to 255) is matched on its real
 * first components; depth alone never makes a key reserved (before, more
 * than 64 ancestors answered "reserved", refusing writes to deep ordinary
 * HKCU/HKLM keys and the deletion of their ancestors). */
int wr_reserved_key(const struct wr_key *k)
{
    static const char *const parts[]={"Software","CiukiOS","Restart"};
    if(!k||WR_FILE_HIVE(k->hive)||!WR_PERSISTENT(k->hive))return 0;
    const struct wr_key *top[4]={0};unsigned count=0;   /* top[i%4]: the i-th key from k upward, the last four kept */
    for(const struct wr_key *p=k;p&&p->parent;p=p->parent)top[count++%4]=p;
    unsigned skip=k->hive?1u:0u;   /* below HKEY_USERS: the user branch first */
    if(count<skip+3)return 0;
    for(unsigned i=0;i<3;i++)if(!wr_equal(top[(count-1-skip-i)%4]->name,parts[i]))return 0;
    return 1;
}
static int descendant(struct wr_key *k, struct wr_key *root);
/* DELETE_KEY of k would take a reserved key with it (k itself, or an
 * ancestor of a reserved key that exists, in the tree or a mount's stash). */
static int reserved_subtree(struct wr_server *s,struct wr_key *k)
{
    if(wr_reserved_key(k))return 1;
    for(unsigned l=0;l<2;l++)
        for(struct wr_key *x=l?stash_of(s,k):s->keys;x;x=x->next)
            if(!x->deleted&&wr_reserved_key(x)&&descendant(x,k))return 1;
    return 0;
}
/* fx-safedisc round 2 (D3): a key holding a volatile key below it (the
 * Configuration Manager keys hardware.inc publishes under HKLM\Enum) is not
 * deleted: the published keys are read-only for every caller, and deleting
 * an ancestor would delete them. */
static int volatile_subtree(struct wr_server *s,struct wr_key *k)
{
    for(struct wr_key *x=s->keys;x;x=x->next)
        if(!x->deleted&&!WR_PERSISTENT(x->hive)&&x!=k&&descendant(x,k))return 1;
    return 0;
}
uint32_t wr_key_policy(struct wr_server *s,struct wr_key *k,uint32_t access)
{
    /* round 6: the broker's subtree is written by the broker alone (any server mode, any caller) */
    if((access&~0x20019u)&&wr_reserved_key(k))return 5;
    if(!s->secured)return 0;
    if(!k||s->subject.group_count>8)return 5;
    int write=!!(access&~0x20019u);
    if(!WR_PERSISTENT(k->hive))return write?5:0;
    /* fx-xf5: a RegLoadKey hive under HKLM follows HKLM's rule (everyone
     * reads, administrators write); under HKU it is its loader's and the
     * administrators', as another user's hive is. */
    if(WR_FILE_HIVE(k->hive)){
        const struct wr_file_hive *f=file_hive(s,k->hive);if(!f)return 5;
        if(!f->root)return write&&!wr_administrator(s)?5:0;
        return s->subject.uid==f->uid||wr_administrator(s)?0:5;
    }
    if(k->hive==0){
        struct wr_key *top=k;while(top->parent&&top->parent->parent)top=top->parent;
        if(top->parent&&(wr_equal(top->name,"SAM")||wr_equal(top->name,"SECURITY")))return 5;
        if(top->parent&&wr_equal(top->name,"HARDWARE"))return write?5:0;
        return write&&!wr_administrator(s)?5:0;
    }
    struct wr_key *top=k;while(top->parent&&top->parent->parent)top=top->parent;
    if(!top->parent)return 0; /* prospective child is checked before traversal */
    if(wr_equal(top->name,".DEFAULT"))return s->subject.uid?5:0;
    if(!wr_equal(top->name,s->user_branch)&&!wr_administrator(s))return 5;
    return 0;
}
static uint32_t resolve(struct wr_server *s, uint32_t pid, uint32_t id, uint32_t access, struct wr_key **key)
{
    if (id == W32R_HKLM) *key = s->roots[0];
    else if (id == W32R_HKU) *key = s->roots[1];
    else if (id == W32R_HKCU) *key = wr_child(s, s->roots[1], s->secured?s->user_branch:".DEFAULT");
    else if (id == W32R_HKCR) {
        struct wr_key *software = wr_child(s, s->roots[0], "Software");
        *key = software ? wr_child(s, software, "Classes") : NULL;
    } else if (id == W32R_HKCC) *key = s->roots[2];
    else if (id == W32R_HKDD) *key = s->roots[3];
    else {
        for (struct wr_handle *h = s->handles; h; h = h->next) if (h->id == id && h->pid == pid) {
            if (h->key->deleted) return 1018;
            if ((h->access & access) != access) return 5;
            *key = h->key; return wr_key_policy(s,*key,access);
        }
        return 6;
    }
    return *key ? wr_key_policy(s,*key,access) : 2;
}
static uint32_t walk(struct wr_server *s, struct wr_key *k, const char *path, int create, struct wr_key **out, uint32_t *disposition)
{
    char component[W32R_NAME];
    if (*path == '\\') path++;
    *disposition = 2;
    while (*path) {
        const char *end = strchr(path, '\\'); size_t n = end ? (size_t)(end - path) : strlen(path);
        if (!n || n >= sizeof(component)) return 87;
        memcpy(component, path, n); component[n] = 0;
        if (!wr_name(component)) return 87;
        struct wr_key prospective={.parent=k,.name=component,.hive=k->hive};
        struct wr_key *next = wr_child(s, k, component);
        /* fx-xf5: a RegLoadKey hive's root is its own hive's key; its rule is
         * not its parent's (HKLM or HKU) */
        uint32_t denied=wr_key_policy(s,next&&WR_FILE_HIVE(next->hive)?next:&prospective,create?4u:0u);if(denied)return denied;
        if(s->secured&&!next&&k==s->roots[1])return 2; /* only broker-loaded hives */
        if (!next) {
            if (!create) return 2;
            if (!WR_PERSISTENT(k->hive)) return 5;
            next = wr_add_key(s, k, component, k->hive);
            if (!next) return 8;
            if (!end || !end[1]) *disposition = 1;
        }
        k = next; if (!end) break; path = end + 1;
    }
    *out = k; return 0;
}
static int descendant(struct wr_key *k, struct wr_key *root)
{
    for (; k; k = k->parent) if (k == root) return 1;
    return 0;
}
static void collect_deleted(struct wr_server *s)
{
    /* Keep all ancestors of open deleted handles; no dangling parent links. */
    struct wr_key **at = &s->keys;
    while (*at) {
        struct wr_key *k = *at; int keep = !k->deleted;
        for (struct wr_handle *h = s->handles; !keep && h; h = h->next) keep = descendant(h->key, k);
        if (keep) at = &k->next;
        else { *at = k->next; free_values(k->values); free(k->name); free(k); }
    }
}
/* The keys the predefined handles name (HKLM, HKU, HKCU, HKCR, HKCC, HKDD). */
static int predefined(struct wr_server *s, struct wr_key *k)
{
    struct wr_key *software = wr_child(s, s->roots[0], "Software");
    return !k->parent || k == s->roots[2] || k == s->roots[3] ||
           k == wr_child(s, s->roots[1], ".DEFAULT") ||
           (s->secured&&k==wr_child(s,s->roots[1],s->user_branch)) ||
           (s->secured&&k->parent&&k->parent==s->roots[1]) ||   /* fx-sshchk decision 3: every loaded user hive's root */
           (k->hive>=WR_HIVE_MOUNT&&k->parent&&!k->parent->parent) ||   /* round 4: a demoted file's .DEFAULT in its stash */
           (software && k == wr_child(s, software, "Classes"));
}
static int compat_protected(struct wr_server *s,struct wr_key *k,const char *path,int ancestor)
{
    if(k->hive)return 0;
    const struct wr_key *chain[128];unsigned count=0;
    for(struct wr_key *p=k;p&&p->parent;p=p->parent){if(count==128)return 1;chain[count++]=p;}
    const char *parts[]={"Software","CiukiOS","Win32","AppCompat"};unsigned depth=0;
    while(count){if(!wr_equal(chain[--count]->name,parts[depth++]))return 0;if(depth==4)return 1;}
    while(*path=='\\')path++;
    while(*path){
        const char *end=strchr(path,'\\');size_t n=end?(size_t)(end-path):strlen(path);
        char component[W32R_NAME];if(!n||n>=sizeof(component))return 0;
        memcpy(component,path,n);component[n]=0;if(!wr_equal(component,parts[depth++]))return 0;
        if(depth==4)return 1;if(!end)break;path=end+1;
    }
    (void)s;return ancestor&&depth<4;
}
#include "session_impl.h"
/* f5-07B end-session requests and the desktop-driven virtual restart.
 * The requester is any authenticated Win32 process; the restart actions
 * belong to the supervising desktop, the only authority that can close the
 * personality's processes (compat_writer_pid, f5-09B). */
static uint32_t shutdown_call(struct wr_server *s, uint32_t pid, const struct w32r_request *a, const char *path,
                              struct w32r_reply *r, uint8_t *bytes, size_t cap)
{
    if (a->key || a->data_bytes) return 87;
    if (a->index == W32R_SHUTDOWN_REQUEST) {
        if (a->flags & ~0x1fu || a->type > 315360000u || strlen(path) >= sizeof(s->session.message)) return 87;
        if (s->session.pid) return 1115; /* ERROR_SHUTDOWN_IN_PROGRESS */
        s->session.pid = pid; s->session.flags = a->flags;
        s->session.due = s->now + (uint64_t)a->type * 1000;
        memcpy(s->session.message, path, strlen(path) + 1);
        if (s->shutdown_notify) s->shutdown_notify();   /* fx-idlework: the desktop polls on this event */
        return 0;
    }
    if (a->index == W32R_SHUTDOWN_ABORT) {
        if (a->flags || a->type || *path) return 87;
        if (!s->session.pid || s->session.due <= s->now) return 1116; /* ERROR_NO_SHUTDOWN_IN_PROGRESS */
        memset(&s->session, 0, sizeof(s->session)); return 0;
    }
    if (pid != s->compat_writer_pid || !pid) return 5;
    if (a->index == W32R_SHUTDOWN_POLL) {
        if ((a->flags & ~1u) || a->type || *path) return 87;
        if ((a->flags & 1u) && s->shell_call) { /* pending-work check: stats WININIT.INI */
            struct w32r_request status = {.version = W32R_VERSION, .op = W32R_SHUTDOWN, .index = W32R_SHUTDOWN_STATUS, .path_bytes = 1, .name_bytes = 1};
            struct w32r_reply probe = {.version = W32R_VERSION};
            if (!s->shell_call(s->shell, pid, &status, "", "", &probe, bytes, cap)) r->disposition = probe.disposition;
        }
        if (!s->session.pid) return 0;
        if (s->session.due > s->now) { r->count = (uint32_t)(s->session.due - s->now); r->key = s->session.pid; r->type = s->session.flags; return 0; }
        size_t n = strlen(s->session.message) + 1;
        if (cap < n) return 87;
        r->key = s->session.pid; r->type = s->session.flags; r->data_bytes = (uint32_t)n; memcpy(bytes, s->session.message, n);
        memset(&s->session, 0, sizeof(s->session)); return 0;
    }
    if (a->index == W32R_SHUTDOWN_LIST) {
        if (a->flags || a->type || *path) return 87;
        if (cap < 4u * WR_LIVE) return 87;
        for (unsigned i = 0; i < s->live_count; i++)
            for (unsigned b = 0; b < 4; b++) bytes[i * 4 + b] = (uint8_t)(s->live[i] >> (8 * b));
        r->count = s->live_count; r->data_bytes = s->live_count * 4;
        return 0;
    }
    if (a->index < W32R_SHUTDOWN_STATUS || a->index > W32R_SHUTDOWN_END) return 87;
    return s->shell_call ? s->shell_call(s->shell, pid, a, path, "", r, bytes, cap) : 120;
}
#include "printconn.inc"   /* fx-pointprint c19: the winspool relay */
#include "hive.inc"   /* fx-xf5: W32R_HIVE (RegLoadKey/RegUnLoadKey/RegSaveKey/RegReplaceKey) */
uint32_t wr_dispatch(struct wr_server *s, uint32_t pid, const void *input, size_t n, void *output, size_t cap, size_t *used)
{
    struct w32r_request a; struct w32r_reply r = {.version = W32R_VERSION};
    s->request_at = s->now;   /* fx-w32fix round 2: requests are flowing (the directory checkpoint waits) */
    if (cap < sizeof(r)) return 87;
    uint8_t *bytes = (uint8_t *)output + sizeof(r); *used = sizeof(r);
    if (n < sizeof(a)) { r.error = 87; goto done; }
    memcpy(&a, input, sizeof(a));
    if (a.version != W32R_VERSION || !pid || a.path_bytes == 0 || a.path_bytes > W32R_PATH ||
        a.name_bytes == 0 || a.name_bytes > W32R_NAME || a.data_bytes > W32R_DATA ||
        n != sizeof(a) + (size_t)a.path_bytes + a.name_bytes + a.data_bytes) { r.error = 87; goto done; }
    const char *path = (const char *)input + sizeof(a), *name = path + a.path_bytes;
    const void *data = name + a.name_bytes;
    if (path[a.path_bytes - 1] || name[a.name_bytes - 1] ||
        memchr(path, 0, a.path_bytes - 1) || memchr(name, 0, a.name_bytes - 1) || !wr_name(name)) { r.error = 87; goto done; }
    if(s->session_only&&(a.op<=W32R_FLUSH||a.op==W32R_HIVE||a.op==DESK_W32_PROFILE)){r.error=5;goto done;}
    if(s->session_only&&a.op==W32R_COMPAT){
        if(!s->compat_rpc){r.error=1062;goto done;}
        return s->compat_rpc(input,n,output,cap,used);
    }
    if (a.op==DESK_W32_PROFILE) {
        if (s->secured || pid!=s->compat_writer_pid) r.error=5;
        else if (a.key || a.index || a.type || a.access || a.flags || a.data_bytes) r.error=87;
        else r.error=wr_select_profile(s,name,path);
        goto done;
    }
    if(a.op==W32R_COMPAT){
        struct wr_key *k=s->roots[0];
        const char *parts[]={"Software","CiukiOS","Win32","AppCompat"};
        for(unsigned i=0;k&&i<4;i++)k=wr_child(s,k,parts[i]);
        struct wr_value *v=k?value(k,"Database"):NULL;
        if(!v)r.error=2;
        else if(v->type!=3||v->bytes>65536||cap<sizeof(r)+v->bytes)r.error=13;
        else {r.type=3;r.data_bytes=v->bytes;memcpy(bytes,v->data,v->bytes);}goto done;
    }
    if(a.op==W32R_PRINT_NOTIFY){
        if(*path || *name || a.key || a.index || a.type || a.access || a.flags || a.data_bytes)r.error=87;
        else r.error=s->print_notify?s->print_notify():120;
        goto done;
    }
    if (a.op==W32R_PROCESS_OWNER) {
        if (*path || *name || a.key || a.type || a.access || a.flags || a.data_bytes) r.error=87;
        else if (!s->process_owner) r.error=120;
        else {
            uint64_t start=0; uint32_t owner=a.index ? a.index : pid;
            r.error=s->process_owner(owner,&start);
            if (!r.error) { r.key=owner; r.type=(uint32_t)start; r.count=(uint32_t)(start>>32);r.disposition=s->boot_epoch; }
        }
        goto done;
    }
    if (a.op==W32R_PROFILE_ACQUIRE || a.op==W32R_PROFILE_RELEASE) {
        /* One global INI writer transaction. The service loop serializes all
         * authenticated clients; disconnect/death releases the lease. */
        if (*path || *name || a.key || a.index || a.type || a.access || a.flags || a.data_bytes) r.error=87;
        else if (a.op==W32R_PROFILE_ACQUIRE) {
            if (s->profile_owner) r.error=170;
            else s->profile_owner=pid;
        } else if (s->profile_owner!=pid) r.error=5;
        else s->profile_owner=0;
        goto done;
    }
    if (a.op == W32C_OP) {r.error=wc_call(s,pid,&a,path,data,&r,bytes,cap-sizeof(r));goto done;}
    if (a.op >= W32R_FONT_GLYPHS && a.op <= W32R_FONT_STATS) {
        r.error = s->font_call ? s->font_call(s->fonts, pid, &a, path, data, &r, bytes, cap - sizeof(r)) : 120;
        goto done;
    }
    if (a.op == W32R_CLIENT) {
        if (a.key || a.index || a.type || a.flags || a.data_bytes || *path || *name) r.error=87;
        else if(s->ending && !wr_end_live(s,pid))r.error=1115;
        else if(s->live_count==WR_LIVE && !wr_end_live(s,pid)) r.error=8;
        else r.error=wr_client_join(s,pid);
        goto done;
    }
    if (a.op == W32R_ENDSESSION) {r.error=wr_end_call(s,pid,&a,path,name,data,&r);goto done;}
    if (a.op >= W32R_PROGMAN_EXECUTE && a.op <= W32R_PROGMAN_OPEN) {
        r.error = s->shell_call ? s->shell_call(s->shell, pid, &a, path, name, &r, bytes, cap - sizeof(r)) : 120;
        goto done;
    }
    if (a.op == W32R_PRINT_CONNECT) { r.error = pc_call(s, pid, &a, path, name, &r, bytes, cap - sizeof(r)); goto done; }
    if (a.op == W32R_SHUTDOWN) { r.error = shutdown_call(s, pid, &a, path, &r, bytes, cap - sizeof(r)); goto done; }
    if (a.op == W32R_HIVE) { r.error = *name ? 87 : wr_hive_call(s, pid, &a, path, data, &r, bytes, cap - sizeof(r)); goto done; }
    if (a.op >= W32R_ATOM_ADD) {
        /* fx-xprocwin round 7: the reply this operation can have (server.h). */
        if (cap < sizeof(r) + w32r_directory_reply_max(a.op)) { r.error = 87; goto done; }
        r.error = wr_directory_call(s, pid, &a, name, data, &r, bytes); goto done;
    }
    if (a.op == W32R_USERNAME) {
        if (!s->user_name[0]) { r.error=1245; goto done; } /* ERROR_NOT_LOGGED_ON, Windows 9x */
        size_t len=strlen(s->user_name)+1;
        if (cap < sizeof(r)+len) { r.error=87; goto done; }
        memcpy(bytes,s->user_name,len); r.data_bytes=(uint32_t)len; goto done;
    }
    struct wr_key *k = NULL;
    /* fx-inst-msi: opening or creating a key relative to a handle needs no
     * right on that handle (as OPEN already did): NtCreateKey/NtOpenKey check
     * the target against its own security, never the RootDirectory handle's
     * granted access (Wine 10.0 server/registry.c create_key and open_key
     * take the parent with get_hkey_obj(handle, 0)); Windows 9x checks
     * nothing. wr_key_policy still decides every new or opened key for the
     * subject. Wine's MSI walks Registry-table paths one component at a time
     * with KEY_QUERY_VALUE|KEY_SET_VALUE handles (dlls/msi/action.c open_key).
     * fx-oopcom: the same holds for deleting a named subkey. Wine 10.0
     * kernelbase RegDeleteKeyExW opens the subkey with DELETE and calls
     * NtDeleteKey on that new handle (server/registry.c delete_key checks
     * DELETE on it), so DELETE is checked on the target below, never on the
     * parent handle. Wine's UnRegisterTypeLib deletes "0\\win32", "0",
     * "FLAGS" and "HELPDIR" through a KEY_READ|KEY_WRITE handle; it used to
     * get 5 here and left the TypeLib tree behind. An empty name is
     * NtDeleteKey on the handle itself and still needs DELETE on it. */
    uint32_t required = a.op == W32R_SET || a.op == W32R_DELETE_VALUE ? 2 :
                        a.op == W32R_QUERY || a.op == W32R_ENUM_VALUE || a.op == W32R_INFO ? 1 :
                        a.op == W32R_ENUM_KEY ? 8 : a.op == W32R_DELETE_KEY ? (*path ? 0 : 0x10000) : 0;
    if (a.op == W32R_CLOSE) {
        if (a.key & 0x80000000u) { r.error = resolve(s, pid, a.key, 0, &k); goto done; }
        struct wr_handle **at = &s->handles;
        while (*at && ((*at)->pid != pid || (*at)->id != a.key)) at = &(*at)->next;
        if (!*at) r.error = 6;
        else { struct wr_handle *h = *at; *at = h->next; free(h); collect_deleted(s); }
        goto done;
    }
    r.error = resolve(s, pid, a.key, required, &k); if (r.error) goto done;
    /* fx-followups8 (fx-oopcom finding 4): a name made only of separators names no subkey. Wine 10.0 opens it
     * relative to the handle and server/object.c lookup_named_object refuses a path that starts with a backslash
     * under a root (STATUS_OBJECT_PATH_SYNTAX_BAD, ERROR_BAD_PATHNAME 161): nothing is deleted. Before, walk()
     * skipped the one separator and "\\" was the handle's own key, deleted without DELETE on the handle, and
     * a root constant (HKEY_LOCAL_MACHINE, HKEY_CLASSES_ROOT) was wiped in the normal mode. The only exception is
     * Wine's: kernelbase RegOpenKeyExW drops one leading backslash for HKEY_CLASSES_ROOT, which makes "\\" the
     * empty name, a predefined key that is never deleted (5, as for the empty name below). */
    if (a.op == W32R_DELETE_KEY && *path) {
        const char *rest = path;
        while (*rest == '\\') rest++;
        if (!*rest) {
            r.error = a.key == 0x80000000u && path[0] == '\\' && !path[1] ? 5 : 161;
            goto done;
        }
    }
    if(s->secured&&k==s->roots[1]&&a.op!=W32R_OPEN&&a.op!=W32R_CREATE&&(required&~0x20019u||a.op==W32R_DELETE_KEY)){r.error=5;goto done;}
    if((s->secured ? !wr_administrator(s) : pid!=s->compat_writer_pid) &&
       (a.op==W32R_CREATE||a.op==W32R_SET||a.op==W32R_DELETE_VALUE||a.op==W32R_DELETE_KEY)&&
       compat_protected(s,k,(a.op==W32R_CREATE||a.op==W32R_DELETE_KEY)?path:"",a.op==W32R_DELETE_KEY)){
        r.error=5;goto done;
    }
    if (a.op == W32R_OPEN || a.op == W32R_CREATE) {
        if (a.flags || a.type || (a.access & ~0x000f003fu)) { r.error = 87; goto done; }
        r.error=wr_key_policy(s,k,a.access);if(r.error)goto done;
        /* RegOpenKeyEx: an empty subkey on a predefined key returns that same
         * handle (MSDN); it is admitted by the same policy as a new handle,
         * and every later use of the root is checked again by resolve(). */
        if (a.op == W32R_OPEN && !*path && (a.key & 0x80000000u)) {
            if(s->secured&&k==s->roots[1]&&(a.access&~0x20019u)){r.error=5;goto done;}
            r.key = a.key; goto done;
        }
        r.error = walk(s, k, path, a.op == W32R_CREATE, &k, &r.disposition); if (r.error) goto done;
        r.error=wr_key_policy(s,k,a.access);if(r.error)goto done;
        if(s->secured&&k==s->roots[1]&&(a.access&~0x20019u)){r.error=5;goto done;}
        struct wr_handle *h = calloc(1, sizeof(*h)); if (!h) { r.error = 8; goto done; }
        h->id = wr_new_id(s);
        if (!h->id) { free(h); r.error = 1016; goto done; }
        h->pid = pid; h->key = k; h->access = a.access; h->next = s->handles; s->handles = h; r.key = h->id;
        if (WR_FILE_HIVE(k->hive)) r.type = W32R_KEY_LOADED;   /* fx-xf5: never retained by ntdll */
    } else if (a.op == W32R_FLUSH) r.error = wr_flush(s);
    else if (a.op == W32R_SET) r.error = !WR_PERSISTENT(k->hive) ? 5 : wr_put(s, k, name, a.type, data, a.data_bytes);
    else if (a.op == W32R_QUERY) {
        struct wr_value *v = value(k, name);
        if (!v) r.error = 2;
        else if (cap < sizeof(r) + v->bytes) r.error = 87;
        else { r.type = v->type; r.data_bytes = v->bytes; if (v->bytes) memcpy(bytes, v->data, v->bytes); }
    } else if (a.op == W32R_DELETE_VALUE) r.error = wr_remove_value(s, k, name);
    else if (a.op == W32R_DELETE_KEY) {
        /* f5-20B (directive f5-20 amendment 1, item 3): an empty name
         * deletes the key of an open handle (NtDeleteKey), which `resolve`
         * checked for DELETE access. A predefined key (a root constant, or a
         * handle opened on the key a root names) is never deleted. */
        if ((!*path && ((a.key & 0x80000000u) || predefined(s, k))) || !WR_PERSISTENT(k->hive)) { r.error = 5; goto done; }
        uint32_t d; r.error = walk(s, k, path, 0, &k, &d); if (r.error) goto done;
        r.error = wr_key_policy(s, k, 0x10000); if (r.error) goto done;   /* DELETE on the target */
        /* fx-safedisc round 2 (D3): a volatile key, or a key above one, is
         * the system's (every mode; the secured policy already refuses the
         * volatile target itself) */
        if(!WR_PERSISTENT(k->hive)||volatile_subtree(s,k)){r.error=5;goto done;}
        if(s->secured&&predefined(s,k)){r.error=5;goto done;}
        /* fx-instacc round 6: never the broker's subtree, nor an ancestor holding it */
        if(reserved_subtree(s,k)){r.error=5;goto done;}
        /* fx-xf5: a loaded hive's root goes only with RegUnLoadKey */
        if(WR_FILE_HIVE(k->hive)&&k->parent&&!k->parent->parent){r.error=5;goto done;}
        /* round 4 decision 5: a key in a mount's stash (reached through a
         * handle held across a logon) takes its stash subkeys with it; they
         * stay there marked deleted (never written) until the hive unloads. */
        struct wr_key *stash = stash_of(s, k);
        for (unsigned l = 0; l < 2; l++)
        for (struct wr_key *x = l ? stash : s->keys; x; x = x->next) if (!x->deleted && descendant(x, k)) {
            struct wr_hive *state = wr_hive_at(s, x->hive);
            if (state) {
                state->text -= key_path_size(x) + 3;
                for (struct wr_value *v = x->values; v; v = v->next) state->text -= value_cost(v);
            }
            x->deleted = 1;
        }
        dirty(s, k->hive); collect_deleted(s);
    } else if (a.op == W32R_ENUM_KEY) {
        struct wr_key *found = NULL; uint32_t i = 0;
        for (unsigned l = 0; l < 2 && !found; l++)
            for (struct wr_key *x = l ? stash_of(s, k) : s->keys; x; x = x->next) if (!x->deleted && x->parent == k && !wr_key_policy(s,x,0) && i++ == a.index) { found = x; break; }
        if (!found) r.error = 259;
        else { r.name_bytes = strlen(found->name); if (cap < sizeof(r) + r.name_bytes + 1) r.error = 87; else memcpy(bytes, found->name, r.name_bytes + 1); }
    } else if (a.op == W32R_ENUM_VALUE) {
        struct wr_value *v = k->values; for (uint32_t i = 0; v && i < a.index; i++) v = v->next;
        if (!v) r.error = 259;
        else {
            r.name_bytes = strlen(v->name); r.type = v->type; r.data_bytes = v->bytes;
            if (cap < sizeof(r) + r.name_bytes + 1 + v->bytes) r.error = 87;
            else { memcpy(bytes, v->name, r.name_bytes + 1); if (v->bytes) memcpy(bytes + r.name_bytes + 1, v->data, v->bytes); }
        }
    } else if (a.op == W32R_INFO) {
        for (unsigned l = 0; l < 2; l++)
        for (struct wr_key *x = l ? stash_of(s, k) : s->keys; x; x = x->next) if (!x->deleted && x->parent == k && !wr_key_policy(s,x,0)) { r.count++; uint32_t len = characters(x->name, a.flags != 0); if (len > r.max_name) r.max_name = len; }
        for (struct wr_value *v = k->values; v; v = v->next) {
            r.disposition++; uint32_t len = characters(v->name, a.flags != 0); if (len > r.name_bytes) r.name_bytes = len;
            uint32_t bytes = !a.flags && (v->type == 1 || v->type == 2 || v->type == 7) ? (v->bytes + 1) / 2 : v->bytes;
            if (bytes > r.max_data) r.max_data = bytes;
        }
        /* INFO name_bytes is metadata, not an output tail. */
        r.key = r.name_bytes; r.name_bytes = 0;
    } else r.error = 120;
done:
    wr_session_wake(s);
    if (r.error) r.data_bytes = r.name_bytes = 0;
    *used = sizeof(r) + (r.name_bytes || (n >= sizeof(a) && a.op == W32R_ENUM_VALUE && !r.error) ? r.name_bytes + 1 : 0) + r.data_bytes;
    memcpy(output, &r, sizeof(r)); return 0;
}
