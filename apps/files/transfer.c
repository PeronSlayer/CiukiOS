#define _POSIX_C_SOURCE 200809L
/* SPDX-License-Identifier: MIT
 * Shared file clipboard over the same VFS as Files. Text remains independent. */
#include "model.h"
#include "operations.h"
#include "../desktop/explorer_settings.h"   /* fx-sshchk round 5: the Folder Options store */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#if defined(__i386__) || defined(CIUKI_SYSTEM_CLIPBOARD)
#define SYSTEM_CLIPBOARD 1
int fm_system_clipboard_save(struct fm_model *);
int fm_system_clipboard_load(struct fm_model *);
int fm_system_clipboard_consume(struct fm_model *);
int fm_system_clipboard_promise(struct fm_model *, uint32_t);
int fm_system_clipboard_publish(struct fm_model *);
int fm_system_clipboard_withdraw(struct fm_model *);
int fm_system_clipboard_finish(struct fm_model *);
#endif
#define CLIP fm_session_file(FM_SESSION_CLIP)   /* host fallback; fx-settings-save-2: per user (model.h) */

static int write_all(const struct fm_vfs *f, int fd, const void *buffer, unsigned n)
{
    const char *p = buffer;
    while (n) { int r = f->write(f->ctx, fd, p, n); if (r <= 0) return r < 0 ? r : -EIO; p += r; n -= (unsigned)r; }
    return 0;
}
/* fx-bigfolders: the item lists (clipboard, drag data object) are written through a 32 KiB buffer, so Select All of
 * a 50,000-item folder costs a few dozen write() calls instead of 100,000 (two per line). */
#define FM_LIST_BLOCK 4096u   /* fx-bigfolders: reads of the item lists (256 bytes before); no larger than a shortcut read (DESK_LINK_BYTES), which copy-data reads exceed */
struct line_writer { const struct fm_vfs *fs; int fd, error; unsigned used; char buffer[32768]; };
static void lw_put(struct line_writer *w, const void *data, unsigned n)
{
    const char *p = data;
    while (n && !w->error) {
        unsigned room = (unsigned)sizeof(w->buffer) - w->used, take = n < room ? n : room;
        memcpy(w->buffer + w->used, p, take); w->used += take; p += take; n -= take;
        if (w->used == sizeof(w->buffer)) { w->error = write_all(w->fs, w->fd, w->buffer, w->used); w->used = 0; }
    }
}
static int lw_flush(struct line_writer *w)
{
    if (!w->error && w->used) w->error = write_all(w->fs, w->fd, w->buffer, w->used);
    w->used = 0; return w->error;
}
/* Doubling growth of a path array (and its type letters): 0 or -ENOMEM. */
static int grow_paths(char ***paths, char **types, unsigned count, unsigned *capacity)
{
    if (count < *capacity) return 0;
    unsigned next = *capacity ? *capacity * 2 : 32;
    char **p = realloc(*paths, (size_t)next * sizeof(*p)); if (!p) return -ENOMEM;
    *paths = p;
    if (types) { char *t = realloc(*types, next); if (!t) return -ENOMEM; *types = t; }
    *capacity = next; return 0;
}
/* fx-explorerperf round 3: a one-line session file (the promises of fm_clipboard_promise and fm_drag_save_pending),
 * written like the item lists (exclusive temporary, sync, replacing rename). */
static int session_line(const struct fm_vfs *fs, const char *file, const char *text)
{
    const char *directory = fm_session_file(FM_SESSION_DIR);
    int r = fs->mkdir(fs->ctx, directory);
    if (r && r != -EEXIST) return r;
    char temp[FM_PATH]; int fd = -EEXIST;
    for (unsigned n = 0; n < 1000 && fd == -EEXIST; n++) {
        snprintf(temp, sizeof(temp), "%s/promise.%u.new", directory, n);
        fd = fs->open(fs->ctx, temp, 1);
    }
    if (fd < 0) return fd;
    r = write_all(fs, fd, text, (unsigned)strlen(text));
    if (!r) r = fs->sync(fs->ctx, fd);
    int closed = fs->close(fs->ctx, fd); if (!r) r = closed;
    if (!r) r = fs->rename(fs->ctx, temp, file);
    if (r) fs->unlink(fs->ctx, temp);
    return r;
}
/* 1: file begins with the promise line "P <token>". */
static int session_promise(const struct fm_vfs *fs, const char *file, uint32_t token)
{
    char want[24], got[24]; int n = snprintf(want, sizeof(want), "P %u\n", (unsigned)token);
    int fd = fs->open(fs->ctx, file, 0); if (fd < 0) return 0;
    int r = fs->read(fs->ctx, fd, got, sizeof(got)); fs->close(fs->ctx, fd);
    return n > 0 && r >= n && !memcmp(got, want, (size_t)n);   /* round 4: a drag promise carries its items after the line */
}
int fm_clipboard_save(struct fm_model *m)
{
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_save(m);
#else
    m->clipboard_pending = 0; m->clipboard_promise = 0;   /* fx-explorerperf round 3: a newer copy replaces a promise */
    const char *directory = fm_session_file(FM_SESSION_DIR);
    int r = m->fs.mkdir(m->fs.ctx, directory);
    if (r && r != -EEXIST) return r;
    char temp[FM_PATH]; int fd=-EEXIST;
    /* Exclusive creation allocates each writer its own temporary pathname. */
    for (unsigned n=0;n<1000 && fd==-EEXIST;n++) {
        snprintf(temp,sizeof(temp),"%s/files.%u.new",directory,n);
        fd=m->fs.open(m->fs.ctx,temp,1);
    }
    if (fd<0) return fd;
    struct line_writer *w = malloc(sizeof(*w));
    if (!w) r = -ENOMEM;
    else {
        w->fs = &m->fs; w->fd = fd; w->error = 0; w->used = 0;
        lw_put(w, m->cut ? "M\n" : "C\n", 2);
        for (unsigned i = 0; i < m->clipboard_count && !w->error; i++) {
            if (strchr(m->clipboard[i], '\n') || strchr(m->clipboard[i], '\r')) { w->error = -EINVAL; break; }
            lw_put(w, m->clipboard[i], (unsigned)strlen(m->clipboard[i]));
            lw_put(w, "\n", 1);
        }
        r = lw_flush(w); free(w);
    }
    if (!r) r = m->fs.sync(m->fs.ctx, fd);
    int closed = m->fs.close(m->fs.ctx, fd); if (!r) r = closed;
    if (!r) r = m->fs.rename(m->fs.ctx, temp, CLIP);
    if (r) m->fs.unlink(m->fs.ctx, temp);
    return r;
#endif
}
int fm_clipboard_load(struct fm_model *m)
{
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_load(m);
#else
    int fd = m->fs.open(m->fs.ctx, CLIP, 0);
    if (fd == -ENOENT) { fm_clipboard_clear(m); m->clipboard_pending = 0; return 0; }
    if (fd < 0) return fd;
    struct fm_model *next = calloc(1, sizeof(*next));
    if (!next) { m->fs.close(m->fs.ctx, fd); return -ENOMEM; }
    /* fx-bigfolders: 4 KiB reads (a 50,000-path list was 12,000 reads of 256 bytes). */
    char line[FM_PATH], *block = malloc(FM_LIST_BLOCK); unsigned used = 0, lines = 0, at=0, available=0, held = 0; int r = block ? 0 : -ENOMEM;
    for (;!r;) {
        if (at==available) {
            int got=m->fs.read(m->fs.ctx,fd,block,FM_LIST_BLOCK);
            if (got<=0) { if (got<0) r=got; else if (used || !lines) r=-EINVAL; break; }
            at=0; available=(unsigned)got;
        }
        char c=block[at++];
        if (c != '\n') { if (!c || c == '\r' || used + 1 >= sizeof(line)) { r = -EINVAL; break; } line[used++] = c; continue; }
        line[used] = 0;
        if (!lines && line[0] == 'P' && line[1] == ' ') { r = -EINPROGRESS; break; }   /* fx-explorerperf round 3: a promise */
        if (!lines++) { if (strcmp(line, "M") && strcmp(line, "C")) { r = -EINVAL; break; } next->cut = line[0] == 'M'; }
        else {
            if (line[0] != '/' || next->clipboard_count >= FM_LISTING_MAX) { r = -EINVAL; break; }
            if ((r = grow_paths(&next->clipboard, NULL, next->clipboard_count, &held))) break;
            char **p = next->clipboard;
            p[next->clipboard_count] = malloc(used + 1);
            if (!p[next->clipboard_count]) { r = -ENOMEM; break; }
            memcpy(p[next->clipboard_count++], line, used + 1);
        }
        used = 0;
    }
    free(block);
    int closed = m->fs.close(m->fs.ctx, fd); if (!r) r = closed;
    if (!r) { fm_clipboard_clear(m); m->clipboard = next->clipboard; m->clipboard_count = next->clipboard_count; m->cut = next->cut; next->clipboard = NULL; next->clipboard_count = 0; m->clipboard_pending = 0; }
    if (r == -EINPROGRESS) { fm_clipboard_clear(m); m->clipboard_pending = 1; }
    fm_clipboard_clear(next); free(next); return r;
#endif
}
int fm_clipboard_promise(struct fm_model *m, uint32_t token)
{
    if (!token) return -EINVAL;
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_promise(m, token);
#else
    char line[24]; snprintf(line, sizeof(line), "P %u\n", (unsigned)token);
    int r = session_line(&m->fs, CLIP, line);
    if (!r) { fm_clipboard_clear(m); m->clipboard_pending = 1; m->clipboard_promise = token; }
    return r;
#endif
}
int fm_clipboard_publish(struct fm_model *m)
{
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_publish(m);
#else
    uint32_t token = m->clipboard_promise; m->clipboard_promise = 0;
    if (!token || !session_promise(&m->fs, CLIP, token)) return -ESTALE;
    m->clipboard_pending = 0; return fm_clipboard_save(m);
#endif
}
int fm_clipboard_finish(struct fm_model *m)
{
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_finish(m);
#else
    m->clipboard_finish = 0; return 0;   /* the host file is written whole (no reader holds it open) */
#endif
}
int fm_clipboard_withdraw(struct fm_model *m)
{
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_withdraw(m);
#else
    uint32_t token = m->clipboard_promise; m->clipboard_promise = 0; m->clipboard_pending = 0;
    fm_clipboard_clear(m);
    if (!token || !session_promise(&m->fs, CLIP, token)) return -ESTALE;
    return fm_clipboard_save(m);   /* "C" and no item: an empty clipboard */
#endif
}

/* fx-19 drag data object: "X\n" then one "<D|F>/path\n" per item, written
 * like the clipboard (exclusive temporary, sync, replacing rename). */
/* fx-settings-save-2: the session's personal directory (model.h), where
 * every reader of the session (libdeskui du_drop_entry, the DOS Box, the
 * desktop) resolves it the same way. */
#define DRAG fm_session_file(FM_SESSION_DRAG)
static int drag_write(const struct fm_vfs *fs, const char *first, char *const *paths, const char *types, unsigned count);
int fm_drag_save(const struct fm_vfs *fs, char *const *paths, const char *types, unsigned count)
{ return drag_write(fs, "X\n", paths, types, count); }
/* fx-explorerperf round 4: "P <token>" then the items, as the drag shows them (model.h). */
int fm_drag_save_promise(const struct fm_vfs *fs, uint32_t token, char *const *paths, const char *types, unsigned count)
{
    if (!token) return -EINVAL;
    char line[24]; snprintf(line, sizeof(line), "P %u\n", (unsigned)token);
    return drag_write(fs, line, paths, types, count);
}
static int drag_write(const struct fm_vfs *fs, const char *first, char *const *paths, const char *types, unsigned count)
{
    if (!count || count > FM_LISTING_MAX) return -EINVAL;
    const char *directory = fm_session_file(FM_SESSION_DIR);
    int r = fs->mkdir(fs->ctx, directory);
    if (r && r != -EEXIST) return r;
    char temp[FM_PATH]; int fd = -EEXIST;
    for (unsigned n = 0; n < 1000 && fd == -EEXIST; n++) {
        snprintf(temp, sizeof(temp), "%s/drag.%u.new", directory, n);
        fd = fs->open(fs->ctx, temp, 1);
    }
    if (fd < 0) return fd;
    struct line_writer *w = malloc(sizeof(*w));
    if (!w) r = -ENOMEM;
    else {
        w->fs = fs; w->fd = fd; w->error = 0; w->used = 0;
        lw_put(w, first, (unsigned)strlen(first));
        for (unsigned i = 0; i < count && !w->error; i++) {
            size_t n = strlen(paths[i]);
            if (paths[i][0] != '/' || n >= FM_PATH || strchr(paths[i], '\n') || strchr(paths[i], '\r')) { w->error = -EINVAL; break; }
            char type = types && types[i] == 'D' ? 'D' : types && types[i]=='S' ? 'S' : 'F';
            lw_put(w, &type, 1); lw_put(w, paths[i], (unsigned)n); lw_put(w, "\n", 1);
        }
        r = lw_flush(w); free(w);
    }
    if (!r) r = fs->sync(fs->ctx, fd);
    int closed = fs->close(fs->ctx, fd); if (!r) r = closed;
    if (!r) r = fs->rename(fs->ctx, temp, DRAG);
    if (r) fs->unlink(fs->ctx, temp);
    return r;
}
int fm_drag_save_pending(const struct fm_vfs *fs, uint32_t token)
{
    if (!token) return -EINVAL;
    char line[24]; snprintf(line, sizeof(line), "P %u\n", (unsigned)token);
    return session_line(fs, DRAG, line);
}
int fm_drag_publish(const struct fm_vfs *fs, uint32_t token, char *const *paths, const char *types, unsigned count)
{
    if (!token || !session_promise(fs, DRAG, token)) return -ESTALE;
    return fm_drag_save(fs, paths, types, count);
}
int fm_drag_withdraw(const struct fm_vfs *fs, uint32_t token)
{
    if (!token || !session_promise(fs, DRAG, token)) return -ESTALE;
    return fs->unlink(fs->ctx, DRAG);
}
void fm_drag_free(char **paths, char *types, unsigned count)
{
    for (unsigned i = 0; paths && i < count; i++) free(paths[i]);
    free(paths); free(types);
}
static int drag_read(const struct fm_vfs *fs, char ***out, char **out_types, unsigned *out_count, int promise);
int fm_drag_load(const struct fm_vfs *fs, char ***out, char **out_types, unsigned *out_count)
{ return drag_read(fs, out, out_types, out_count, 0); }
int fm_drag_load_promise(const struct fm_vfs *fs, char ***out, char **out_types, unsigned *out_count)
{ return drag_read(fs, out, out_types, out_count, 1); }
/* promise 0: an "X" object (-EINPROGRESS for a promise); 1: a promise's items (-EINPROGRESS for one without items, as
 * round 3 wrote them; -EALREADY for an "X" object). */
static int drag_read(const struct fm_vfs *fs, char ***out, char **out_types, unsigned *out_count, int promise)
{
    *out = NULL; if (out_types) *out_types = NULL; *out_count = 0;
    int fd = fs->open(fs->ctx, DRAG, 0);
    if (fd < 0) return fd;
    char **paths = NULL, *types = NULL, line[FM_PATH + 1], *block = malloc(FM_LIST_BLOCK);
    unsigned count = 0, used = 0, lines = 0, at = 0, available = 0, held = 0; int r = block ? 0 : -ENOMEM;
    for (;!r;) {
        if (at == available) {
            int got = fs->read(fs->ctx, fd, block, FM_LIST_BLOCK);
            if (got <= 0) { if (got < 0) r = got; else if (used) r = -EINVAL; else if (lines < 2) r = promise && lines == 1 ? -EINPROGRESS : -EINVAL; break; }
            at = 0; available = (unsigned)got;
        }
        char c = block[at++];
        if (c != '\n') { if (!c || c == '\r' || used + 1 >= sizeof(line)) { r = -EINVAL; break; } line[used++] = c; continue; }
        line[used] = 0;
        if (!lines && line[0] == 'P' && line[1] == ' ' && !promise) { r = -EINPROGRESS; break; }   /* fx-explorerperf round 3: copies still coming */
        if (!lines++) {
            if (promise && !strcmp(line, "X")) { r = -EALREADY; break; }
            if (promise ? line[0] != 'P' || line[1] != ' ' : strcmp(line, "X") != 0) { r = -EINVAL; break; }
        }
        else {
            if ((line[0] != 'D' && line[0] != 'F' && line[0]!='S') || line[1] != '/' || count >= FM_LISTING_MAX) { r = -EINVAL; break; }
            if ((r = grow_paths(&paths, &types, count, &held))) break;
            paths[count] = malloc(used);
            if (!paths[count]) { r = -ENOMEM; break; }
            memcpy(paths[count], line + 1, used); types[count++] = line[0];
        }
        used = 0;
    }
    free(block);
    int closed = fs->close(fs->ctx, fd); if (!r) r = closed;
    if (r) { fm_drag_free(paths, types, count); return r; }
    *out = paths; *out_count = count;
    if (out_types) *out_types = types; else free(types);
    return 0;
}

int fm_clipboard_consume(struct fm_model *m)
{
#ifdef SYSTEM_CLIPBOARD
    return fm_system_clipboard_consume(m);
#else
    struct fm_model *now=calloc(1,sizeof(*now)); if (!now) return -ENOMEM;
    now->fs=m->fs; int r=fm_clipboard_load(now);
    int same=!r && now->cut==m->cut && now->clipboard_count==m->clipboard_count;
    for (unsigned i=0;same && i<m->clipboard_count;i++) same=fm_same_path(now->clipboard[i],m->clipboard[i]);
    if (same) { fm_clipboard_clear(now); r=fm_clipboard_save(now); }
    fm_destroy(now); free(now); fm_clipboard_clear(m); return r;
#endif
}

#include "transfer.h"
#include <time.h>
#include <stdarg.h>
#ifdef __i386__
#include <ciuki/raw.h>
#endif
const char *fm_job_verb(enum fm_job_kind kind)
{ return kind==FM_COPY ? "copy" : kind==FM_MOVE ? "move" : kind==FM_DELETE ? "delete" : "read"; }
uint64_t job_now(void)
{
    struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec;
}
void job_record(const char *fmt, ...)
{
    int saved = errno; char line[241]; va_list ap;
    va_start(ap, fmt); int n = vsnprintf(line, sizeof(line), fmt, ap); va_end(ap);
    if (n > 0) {
        if ((unsigned)n >= sizeof(line)) n = sizeof(line)-1;
#ifdef __i386__
        (void)ciuki_raw_debug_write((uint32_t)(uintptr_t)line, (uint32_t)n, 0, 0, 0, 0);
#else
        fprintf(stderr, "%s\n", line);
#endif
    }
    errno = saved;
}
static void transfer_publish(struct files_transfer *w, uint64_t started, int finished)
{
    struct fm_job *j = w->job;
    uint64_t now=job_now();
    struct transfer_view v = {.state=j->state, .kind=j->kind, .bytes=j->bytes, .total=j->total_bytes,
        .elapsed=job_now()-started, .items=j->items_done,
        .count=j->total_items, .counting=j->counting, .files=j->files, .folders=j->folders,
        .retry_error=w->retry_error};
    uint64_t sampled=w->samples_started ? job_now()-w->samples_started : 0;
    if (sampled >= 2000000000ull && !v.counting) v.rate = v.bytes * 1000ull / (sampled / 1000000ull);
    const char *source = j->count ? j->sources[0] : "";
    if (j->depth) {
        struct fm_frame *f=&j->frames[j->depth-1]; source=f->source;
        v.file_total=f->meta.size;
        if (!j->counting && f->meta.type==FM_FILE && (f->phase==1 || f->phase==3)) v.file_bytes=j->file_bytes;
        v.meta=f->meta; v.existing=f->existing; v.prompt_dir=j->prompt_dir;
        snprintf(v.target,sizeof(v.target),"%s",f->target);
    }
    else if (j->next) source=j->sources[j->next-1];
    snprintf(v.source, sizeof(v.source), "%s", source);
    pthread_mutex_lock(&w->lock);
    int changed=finished || v.state!=w->view.state || v.retry_error!=w->view.retry_error || !w->notified_at || now-w->notified_at>=100000000ull;
    w->view = v;
    w->finished = finished;
    if (changed) w->publication++;
    pthread_mutex_unlock(&w->lock);
    if (changed && w->notify) { w->notified_at=now; w->notify(w->notify_ctx); }
}
/* fx-inuse: one record per refused call, with its errno and, for EBUSY,
 * what the kernel says keeps the item in use (call 98 HOLDER), so a trial
 * log names the holder (Windows 98 Explorer names the reason in its error
 * box). Worker thread, inside the refused call; no lock held. */
static const char *job_failed_path(const struct fm_job *j)
{
    return j->depth ? j->frames[j->depth-1].source : j->next && j->next<=j->count ? j->sources[j->next-1] :
           j->count ? j->sources[0] : "";
}
static void job_record_error(struct files_transfer *w, struct fm_job *j, int error)
{
    if (error>=0 || j->kind==FM_PROPERTIES) return;
    if (!w->logged_error) w->logged_error=-error;
    const char *path=job_failed_path(j);
    char item[FM_PATH]; unsigned n=0;
    for (; path[n] && n+1<sizeof(item); n++) item[n]=(unsigned char)path[n]<32 || path[n]==127 ? '?' : path[n];
    item[n]=0;
    char holder[FM_HOLDER_TEXT]="";
    if (error==-EBUSY && j->fs.holder && j->fs.holder(j->fs.ctx,path,holder)) holder[0]=0;
    if (holder[0]) job_record("[files] job=%s error=%d busy holder=%s item=%s", fm_job_verb(j->kind), -error, holder, item);
    else job_record("[files] job=%s error=%d item=%s", fm_job_verb(j->kind), -error, item);
}
/* Runs inside the failed I/O on the transfer worker. No UI, filesystem call
 * or timed polling under the mailbox lock. Retry resumes that exact I/O. */
static int transfer_retry(void *ctx,int error)
{
    struct files_transfer *w=ctx;
    job_record_error(w,w->job,error);
    w->retry_error=-error;
    transfer_publish(w,w->started_at,0);
    pthread_mutex_lock(&w->lock);
    uint64_t paused=job_now();
    while (!w->stopping && !w->cancel && w->answer<0)
        pthread_cond_wait(&w->changed,&w->lock);
    if (w->samples_started) w->samples_started+=job_now()-paused;
    int again=!w->stopping && !w->cancel && w->answer==FM_YES;
    w->answer=-1;
    pthread_mutex_unlock(&w->lock);
    w->retry_error=0;
    transfer_publish(w,w->started_at,0);
    return again;
}
static void *transfer_run(void *arg)
{
    struct files_transfer *w = arg;
    for (;;) {
        pthread_mutex_lock(&w->lock);
        while (!w->pending && !w->stopping) pthread_cond_wait(&w->changed, &w->lock);
        if (w->stopping && !w->pending) { pthread_mutex_unlock(&w->lock); break; }
        w->pending = 0; pthread_mutex_unlock(&w->lock);
        struct fm_job *j = w->job;
        uint64_t started=job_now();
        w->samples_started=0; w->logged_error=0;
        int announced=0;
        if (w->prepare) {
            int r=w->prepare(w->ctx);
            if (r) { j->error=-r; j->state=r==-ECANCELED ? FM_CANCELLED : FM_FAILED; }   /* fx-explorerperf round 3: Cancel while a paste waited */
        }
        j->retry_io=w->interactive_errors ? transfer_retry : NULL;
        j->retry_ctx=w;
        for (;;) {
            pthread_mutex_lock(&w->lock);
            int cancel=w->cancel || w->stopping, answer=w->answer;
            w->answer=-1;
            pthread_mutex_unlock(&w->lock);
            if (cancel) fm_job_cancel(j);
            else if (answer >= 0) fm_job_answer(j, (enum fm_replace)answer);
            if (j->state == FM_RUNNING) fm_job_step(j);
            uint64_t now=job_now();
            if (!j->counting && !w->samples_started) w->samples_started=now;
            if (!announced && (!j->counting || j->state != FM_RUNNING)) {
                if (j->kind != FM_PROPERTIES) job_record("[files] job=%s start items=%u bytes=%llu", fm_job_verb(j->kind), j->total_items, (unsigned long long)j->total_bytes);
                announced=1;
            }
            transfer_publish(w, started, 0);
            if (j->state == FM_REPLACE) {
                pthread_mutex_lock(&w->lock);
                while (!w->stopping && !w->cancel && w->answer < 0) {
                    uint64_t paused=job_now();
                    pthread_cond_wait(&w->changed, &w->lock);
                    if (w->samples_started) w->samples_started += job_now()-paused;
                }
                pthread_mutex_unlock(&w->lock);
                continue;
            }
            if (j->state != FM_RUNNING) break;
        }
        j->retry_io=NULL;
        j->retry_ctx=NULL;
        if (j->kind != FM_PROPERTIES) {
            uint64_t ms=(job_now()-started)/1000000ull;
            /* fx-inuse: a failure without the interactive retry is recorded
             * here; a refused call the user then cancelled keeps its errno. */
            if (j->state == FM_FAILED && j->error && j->error != w->logged_error) job_record_error(w, j, -j->error);
            int error = j->error ? j->error : w->logged_error;
            if (j->state == FM_CANCELLED) job_record("[files] job=%s cancel", fm_job_verb(j->kind));
            job_record("[files] job=%s done ms=%u bytes=%llu rate_kbs=%u errors=%u error=%d", fm_job_verb(j->kind),
                (unsigned)ms, (unsigned long long)j->bytes, (unsigned)(ms ? j->bytes*1000/(ms*1024) : 0), error ? 1u : 0u, error);
        }
        if (w->complete) w->complete(w->ctx);
        /* Publish terminal ownership only after the last job access. */
        transfer_publish(w, started, 1);
    }
    return NULL;
}
int fm_transfer_create(struct files_transfer **out, struct fm_job *job)
{
    if (*out) return 0;
    struct files_transfer *w=calloc(1,sizeof(*w));
    if (!w) return -ENOMEM;
    w->job=job; w->answer=-1;
    int e=pthread_mutex_init(&w->lock,NULL);
    if (e) { free(w); return -e; }
    e=pthread_cond_init(&w->changed,NULL);
    if (e) { pthread_mutex_destroy(&w->lock); free(w); return -e; }
    e=pthread_create(&w->thread,NULL,transfer_run,w);
    if (e) { pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock); free(w); return -e; }
    *out=w; return 0;
}
void fm_transfer_command(struct files_transfer *w, int cancel, int answer)
{
    if (!w) return;
    pthread_mutex_lock(&w->lock);
    if (cancel) w->cancel=1;
    if (answer >= 0) w->answer=answer;
    if (cancel || answer >= 0) { w->view.state=FM_RUNNING; w->view.retry_error=0; }
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
}
void fm_transfer_destroy(struct files_transfer *w)
{
    if (!w) return;
    pthread_mutex_lock(&w->lock); w->stopping=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL);
    pthread_cond_destroy(&w->changed); pthread_mutex_destroy(&w->lock);
    free(w);
}

void fm_transfer_reset(struct files_transfer *w)
{
    pthread_mutex_lock(&w->lock);
    w->view=(struct transfer_view){.state=FM_RUNNING,.kind=w->job->kind,.counting=w->job->counting,.preparing=w->prepare!=NULL};
    if (w->job->count) snprintf(w->view.source,sizeof(w->view.source),"%s",w->job->sources[0]);
    w->finished=w->cancel=0; w->answer=-1; w->started_at=w->progress_logged=job_now();
    pthread_mutex_unlock(&w->lock);
}
void fm_transfer_submit(struct files_transfer *w)
{
    pthread_mutex_lock(&w->lock); w->pending=1;
    pthread_cond_signal(&w->changed); pthread_mutex_unlock(&w->lock);
}

/* G6 Folder Options: small, versioned shared settings, published with the
 * same exclusive/sync/rename discipline as the file clipboard.
 * fx-sshchk round 5: the store is the user's registry, where Windows keeps
 * them (HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced,
 * apps/desktop/explorer_settings.h), so native and Win32 programs read the
 * same values. <personal directory>/files.view (fx-settings-save-2) is
 * migrated into it once, the first time the registry holds no Folder
 * Options, and then removed; it remains the store only where the registry
 * cannot be reached (no Win32 registry transport in the process). */
static const char view_header[]="CiukiFilesView1\n";
static int view_read(struct fm_model *m,const char *path,int *attributes);
static int view_file_save(struct fm_model *m,int attributes);
static int view_unreachable(int e) { return e==-EPIPE || e==-ENOSYS; }
static void view_to(struct desk_explorer_view *v,const struct fm_model *m,int attributes)
{
    *v=(struct desk_explorer_view){!!m->show_hidden,!!m->hide_system,!!m->hide_extensions,!!attributes,!!m->single_click,!!m->separate_windows,!m->plain_ntfs};
}
static void view_from(struct fm_model *m,int *attributes,const struct desk_explorer_view *v)
{
    m->show_hidden=v->show_hidden; m->hide_system=v->hide_system; m->hide_extensions=v->hide_extensions;
    *attributes=v->attributes; m->single_click=v->single_click; m->separate_windows=v->separate_windows;
    m->plain_ntfs=!v->show_comp_color;
}
/* The files.view copies: the user's own, else the machine copy an earlier
 * release wrote. *source: 0 none (defaults stay), 1 the user's, 2 the machine's. */
static int view_file_load(struct fm_model *m,int *attributes,int *source)
{
    *source=0;
    int r=view_read(m,fm_session_file(FM_SESSION_VIEW),attributes);
    if (!r) { *source=1; return 0; }
    char legacy[FM_PATH];
    if (r!=1 || !desk_session_legacy(legacy,sizeof(legacy),"files.view")) return r==1 ? 0 : r;
    r=view_read(m,legacy,attributes);
    if (!r) *source=2;
    return r==1 ? 0 : r;
}
/* The user's files.view once the registry holds its options (the machine
 * copy stays for the profiles that have not adopted it yet). */
static void view_file_retire(struct fm_model *m)
{
    const struct fm_vfs *f=&m->fs; struct fm_meta meta;
    if (f->unlink && f->stat_path && !f->stat_path(f->ctx,fm_session_file(FM_SESSION_VIEW),&meta) && meta.type==FM_FILE)
        (void)f->unlink(f->ctx,fm_session_file(FM_SESSION_VIEW));
}
int fm_view_load(struct fm_model *m,int *attributes) { return fm_view_load_store(m,attributes,NULL); }
int fm_view_load_store(struct fm_model *m,int *attributes,int *registry)
{
    int source=0,r;
    if (registry) *registry=0;
    if (fm_registry_exchange) {
        struct desk_explorer_view v; view_to(&v,m,*attributes);
        r=desk_explorer_view_read(fm_registry_exchange,&v);
        if (!r) { view_from(m,attributes,&v); if (registry) *registry=1; return 0; }
        if (r<0 && !view_unreachable(r)) return r;
        if (r==1) {   /* nothing in the registry yet: migrate files.view once */
            if (registry) *registry=1;
            r=view_file_load(m,attributes,&source);
            if (r || !source) return r;
            view_to(&v,m,*attributes);
            if (!desk_explorer_view_write(fm_registry_exchange,&v) && source==1) view_file_retire(m);
            return 0;
        }
    }
    r=view_file_load(m,attributes,&source);
    if (!r && source==2) (void)view_file_save(m,*attributes);   /* the adopted options become the user's own copy */
    return r;
}
/* 1: absent (defaults stay). */
static int view_read(struct fm_model *m,const char *path,int *attributes)
{
    const struct fm_vfs *f=&m->fs; char text[64]; unsigned used=0; int r=0;
    if (!f->open || !f->read || !f->close || !f->stat_path) return 1;
    struct fm_meta meta;
    int state=f->stat_path(f->ctx,path,&meta);
    if (state==-ENOENT || (!state && meta.type!=FM_FILE)) return 1;
    if (state) return state;
    int fd=f->open(f->ctx,path,0);
    if (fd==-ENOENT) return 1;
    if (fd<0) return fd;
    while (used<sizeof(text)) {
        int n=f->read(f->ctx,fd,text+used,(unsigned)sizeof(text)-used);
        if (n<0) { r=n; break; } if (!n) break;
        if ((unsigned)n>sizeof(text)-used) { r=-EIO; break; }
        used+=(unsigned)n;
    }
    int close_error=f->close(f->ctx,fd); if (!r) r=close_error;
    unsigned at=(unsigned)sizeof(view_header)-1;
    if (!r && ((used!=at+5 && used!=at+7 && used!=at+8 && used!=at+9) || memcmp(text,view_header,at) || text[used-1]!='\n')) r=-EINVAL;
    for (unsigned k=0;!r && k<used-at-1;k++) if (text[at+k]!='0' && text[at+k]!='1') r=-EINVAL;
    if (!r && used>=at+8 && text[at+6]!='1') r=-EINVAL;   /* round 6: the rule digit */
    if (!r) { m->show_hidden=text[at]-'0'; m->hide_system=text[at+1]-'0'; m->hide_extensions=text[at+2]-'0'; *attributes=text[at+3]-'0';
        m->single_click=used>=at+7 ? text[at+4]-'0' : 0;
        m->separate_windows=used>=at+7 ? text[at+5]-'0' : 0;
        if (used==at+9) m->plain_ntfs=text[at+7]-'0';
        if (used<at+8) m->hide_system=desk_explorer_legacy_hide_system(m->show_hidden,m->hide_system);
    }
    return r;
}
int fm_view_save(struct fm_model *m,int attributes)
{
    if (fm_registry_exchange) {
        struct desk_explorer_view v; view_to(&v,m,attributes);
        int r=desk_explorer_view_write(fm_registry_exchange,&v);
        if (!r) { view_file_retire(m); return 0; }
        if (!view_unreachable(r)) return r;
    }
    return view_file_save(m,attributes);
}
static int view_file_save(struct fm_model *m,int attributes)
{
    const struct fm_vfs *f=&m->fs;
    if (!f->mkdir || !f->open || !f->write || !f->sync || !f->close || !f->rename || !f->unlink) return -ENOSYS;
    const char *directory=fm_session_file(FM_SESSION_DIR);
    int r=f->mkdir(f->ctx,directory); if (r && r!=-EEXIST) return r;
    char temporary[FM_PATH],text[64]; int fd=-EEXIST;
    for (unsigned k=0;k<1000 && fd==-EEXIST;k++) {
        snprintf(temporary,sizeof(temporary),"%s/view.%u.new",directory,k);
        fd=f->open(f->ctx,temporary,1);
    }
    if (fd<0) return fd;
    int n=snprintf(text,sizeof(text),"%s%d%d%d%d%d%d1%d\n",view_header,!!m->show_hidden,!!m->hide_system,!!m->hide_extensions,!!attributes,!!m->single_click,!!m->separate_windows,!!m->plain_ntfs);
    r=write_all(f,fd,text,(unsigned)n);
    if (!r) r=f->sync(f->ctx,fd);
    int close_error=f->close(f->ctx,fd); if (!r) r=close_error;
    if (!r) r=f->rename(f->ctx,temporary,fm_session_file(FM_SESSION_VIEW));
    if (r) f->unlink(f->ctx,temporary);
    return r;
}

#include "navigation.inc"
#include "maintenance_settings.inc"
