/* SPDX-License-Identifier: MIT
 * G2: the Windows 98 Recycle Bin. Compiled into model.c (this file is
 * #included at its end and uses its helpers), so every program that links the
 * Files model has the bin and no build list changes. Design, sources and the
 * INFO2 layout: docs/design/recycle-bin.md. */

int64_t (*rb_clock_hook)(void);
uint64_t (*rb_capacity_hook)(char drive);
int (*rb_context_hook)(char drive, uint32_t *uid, int *admin);

const char *rb_policy_file(void)
{
    return fm_session_file(FM_SESSION_RECYCLE);
}
static int rb_context(char drive, uint32_t *uid, int *admin)
{
    if (rb_context_hook) return rb_context_hook(drive,uid,admin);
#if defined(__ciuki__) || defined(__i386__)
    char root[16]; struct stat st;
    if (drive=='C' || drive=='c') strcpy(root,"/");
    else snprintf(root,sizeof(root),"/mnt/%c",(char)(drive>='a'?drive:drive+32));
    if (stat(root,&st)) return -errno;
    *uid=(uint32_t)getuid(); if (*uid==UINT32_MAX) return -EACCES;
    *admin=!*uid;
    gid_t groups[8]; int n=getgroups(8,groups); if(n<0) return -errno;
    for(int i=0;i<n;i++) if(groups[i]==544) *admin=1;
    return st.st_uid!=UINT32_MAX;
#else
    (void)drive; *uid=0; *admin=1; return 0; /* ownerless host adapter */
#endif
}

static int64_t rb_now(void) { return rb_clock_hook ? rb_clock_hook() : (int64_t)time(NULL); }
uint64_t rb_capacity(char drive)
{
    if (rb_capacity_hook) return rb_capacity_hook(drive);
#if defined(__ciuki__) || defined(__i386__)
    unsigned d = (unsigned)(drive >= 'a' && drive <= 'z' ? drive-'a' : drive-'A');
    if (d >= 26) return 0;
    struct ciuki_media_space sp = {.version=CIUKI_MEDIA_VERSION,.size=sizeof(sp),.drive=d};
    int fd = open("/dev/media", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    int e = ciuki_devctl(fd, MEDIA_GET_SPACE, &sp, sizeof(sp));
    close(fd);
    return e ? 0 : (uint64_t)sp.total_clusters * sp.cluster_bytes;
#else
    return 0; /* unknown capacity: never invent a destructive quota */
#endif
}
int fm_is_recycle(const char *path) { return path && !compare(path, FM_RECYCLE); }

/* ---- small helpers ---- */
static int rb_letter(char drive) { unsigned c = fold((unsigned char)drive); return c >= 'a' && c <= 'z' ? (int)(c - 'a') : -1; }
static char rb_upper(char drive) { int i = rb_letter(drive); return i < 0 ? 0 : (char)('A' + i); }

static int rb_legacy_dir(char drive, char out[RB_DIRLEN])
{
    int i = rb_letter(drive);
    if (i < 2) return -EINVAL;                                  /* A: and B: are floppies */
    if (i == 2) snprintf(out, RB_DIRLEN, "/" RB_DIR);
    else snprintf(out, RB_DIRLEN, "/mnt/%c/" RB_DIR, 'a' + i);
    return 0;
}
int rb_dir(char drive, char out[RB_DIRLEN])
{
    int i=rb_letter(drive); if(i<2) return -EINVAL;
    uint32_t uid; int admin; int managed=rb_context(drive,&uid,&admin);
    if(managed<0) return managed;
    if(!managed) return rb_legacy_dir(drive,out);
    if(i==2) snprintf(out,RB_DIRLEN,"/RECYCLER/u%08x",uid);
    else snprintf(out,RB_DIRLEN,"/mnt/%c/RECYCLER/u%08x",'a'+i,uid);
    return 0;
}
int rb_item_dir(const struct rb_item *item, char out[RB_DIRLEN])
{ return item->legacy?rb_legacy_dir(item->drive,out):rb_dir(item->drive,out); }
static int rb_root(char drive, char out[FM_PATH])
{
    int i = rb_letter(drive);
    if (i < 2) return -EINVAL;
    if (i == 2) strcpy(out, "/"); else snprintf(out, FM_PATH, "/mnt/%c", 'a' + i);
    return 0;
}
static int rb_join(char *out, const char *dir, const char *name)
{
    size_t n = strlen(dir), m = strlen(name);
    if (n + m + 2 > FM_PATH) return -ENAMETOOLONG;
    memcpy(out, dir, n);
    if (n && out[n - 1] != '/') out[n++] = '/';
    memcpy(out + n, name, m + 1);
    return 0;
}
static const char *rb_leaf(const char *dos)
{
    const char *leaf = dos;
    for (const char *p = dos; *p; p++) if (*p == '\\' || *p == '/') leaf = p + 1;
    return leaf;
}
static void rb_stored_name(char drive, uint32_t index, const char *original, char out[RB_NAME])
{
    const char *leaf = rb_leaf(original), *dot = strrchr(leaf, '.');
    const char *ext = dot && dot != leaf && dot[1] && strlen(dot) <= 17 ? dot : "";
    snprintf(out, RB_NAME, "D%c%u%s", (char)fold((unsigned char)drive), (unsigned)index, ext);
}
void rb_item_name(const struct rb_item *item, char out[FM_NAME])
{
    snprintf(out, FM_NAME, "%s", item->original[0] ? rb_leaf(item->original) : item->stored);
}
void rb_item_location(const struct rb_item *item, char out[RB_PATH])
{
    out[0] = 0;
    if (!item->original[0]) return;
    const char *leaf = rb_leaf(item->original);
    size_t n = (size_t)(leaf - item->original);
    if (n > 3) n--;                                             /* C:\folder\name -> C:\folder, but C:\name -> C:\ */
    snprintf(out, RB_PATH, "%.*s", (int)n, item->original);
}
int rb_item_compare_location(const struct rb_item *a, const struct rb_item *b)
{
    /* Compare the folder parts of the original paths in place. */
    size_t an = (size_t)(rb_leaf(a->original) - a->original), bn = (size_t)(rb_leaf(b->original) - b->original);
    size_t n = an < bn ? an : bn;
    for (size_t i = 0; i < n; i++) {
        int d = (int)fold((unsigned char)a->original[i]) - (int)fold((unsigned char)b->original[i]);
        if (d) return d;
    }
    return an < bn ? -1 : an > bn;
}
const char *rb_item_leaf(const struct rb_item *item) { return item->original[0] ? rb_leaf(item->original) : item->stored; }
const struct rb_item *rb_entry_item(const struct fm_model *m, const struct fm_entry *e)
{ return e->bin && e->bin <= m->bin_count ? &m->bin[e->bin - 1] : NULL; }

/* ---- files ---- */
static int rb_read_file(const struct fm_vfs *fs, const char *path, unsigned char **out, size_t *size, size_t max, unsigned chunk)
{
    *out = NULL; *size = 0;
    int fd = fs->open(fs->ctx, path, 0);
    if (fd < 0) return fd;
    size_t cap = 4096, used = 0; unsigned char *buffer = malloc(cap + 1); int r = 0;
    if (!buffer) { fs->close(fs->ctx, fd); return -ENOMEM; }
    for (;;) {
        if (used == cap) {
            if (cap >= max) { r = -EFBIG; break; }
            cap *= 2; unsigned char *p = realloc(buffer, cap + 1);
            if (!p) { r = -ENOMEM; break; }
            buffer = p;
        }
        unsigned want = (unsigned)(cap - used);
        if (want > chunk) want = chunk;
        int got = fs->read(fs->ctx, fd, buffer + used, want);
        if (got == -EINTR) continue;
        if (got < 0) { r = got; break; }
        if (!got) break;
        used += (size_t)got;
    }
    int closed = fs->close(fs->ctx, fd);
    if (!r) r = closed;
    if (r) { free(buffer); return r; }
    buffer[used] = 0; *out = buffer; *size = used;
    return 0;
}
static int rb_write_all(const struct fm_vfs *fs, int fd, const unsigned char *data, size_t n)
{
    while (n) {
        int put = fs->write(fs->ctx, fd, data, n > FM_WRITE_BATCH ? FM_WRITE_BATCH : (unsigned)n);
        if (put == -EINTR) continue;
        if (put <= 0) return put ? put : -EIO;
        data += put; n -= (size_t)put;
    }
    return 0;
}
/* The previous content survives a failed write: exclusive temporary, sync,
 * replacing rename (the same publication as the file clipboard). */
static int rb_publish(const struct fm_vfs *fs, const char *path, const char *temp, const unsigned char *data, size_t n)
{
    /* A reserved name can belong to another writer or a crash. Neither
     * grants ownership: preserve it and create an exclusive alternate. */
    char *owned=malloc(FM_PATH); if (!owned) return -ENOMEM;
    int fd=-EEXIST;
    for (unsigned attempt=0;attempt<32 && fd==-EEXIST;attempt++) {
        int length=attempt ? snprintf(owned,FM_PATH,"%s.%u",temp,attempt) : snprintf(owned,FM_PATH,"%s",temp);
        if (length<0 || length>=FM_PATH) { free(owned); return -ENAMETOOLONG; }
        fd=fs->open(fs->ctx,owned,1);
    }
    if (fd < 0) { free(owned); return fd; }
    int r = rb_write_all(fs, fd, data, n);
    if (!r) r = fs->sync(fs->ctx, fd);
    int closed = fs->close(fs->ctx, fd);
    if (!r) r = closed;
    if (!r) r = fs->rename(fs->ctx, owned, path);
    if (r) fs->unlink(fs->ctx, owned);
    free(owned); return r;
}

/* ---- policy (Recycle Bin Properties) ---- */
void rb_policy_default(struct rb_policy *p)
{
    memset(p, 0, sizeof(*p));
    p->confirm = 1; p->percent = RB_DEFAULT_PERCENT;
    for (unsigned i = 0; i < 26; i++) p->drive_percent[i] = RB_DEFAULT_PERCENT;
}
unsigned rb_policy_percent(const struct rb_policy *p, char drive)
{
    int i = rb_letter(drive);
    return p->independent && i >= 0 ? p->drive_percent[i] : p->percent;
}
int rb_policy_nuke(const struct rb_policy *p, char drive)
{
    int i = rb_letter(drive);
    return p->independent && i >= 0 ? p->drive_nuke[i] : p->nuke;
}
uint64_t rb_limit(const struct rb_policy *p, char drive)
{
    unsigned percent = rb_policy_percent(p, drive);
    if (percent > 100) percent = 100;
    uint64_t capacity = rb_capacity(drive);
    return capacity / 100u * percent + capacity % 100u * percent / 100u;
}
static unsigned rb_percent_value(const char *text)
{
    char *end; unsigned long v = strtoul(text, &end, 10);
    return end == text ? RB_DEFAULT_PERCENT : v < 1 ? 1 : v > 100 ? 100 : (unsigned)v;
}
int rb_policy_load(const struct fm_vfs *fs, struct rb_policy *p)
{
    rb_policy_default(p);
    unsigned char *data; size_t n;
    int r = rb_read_file(fs, RB_POLICY_FILE, &data, &n, 16384, 128);   /* tiny: read in small pieces, also on a UI thread */
    if (r == -ENOENT) return 0;
    if (r) return r;
    for (char *line = (char *)data; line && *line;) {
        char *next = strpbrk(line, "\r\n");
        if (next) { *next++ = 0; while (*next == '\r' || *next == '\n') next++; }
        char *eq = strchr(line, '=');
        if (eq && line[0] != '#') {
            *eq++ = 0;
            if (!strcmp(line, "confirm")) p->confirm = atoi(eq) != 0;
            else if (!strcmp(line, "independent")) p->independent = atoi(eq) != 0;
            else if (!strcmp(line, "nuke")) p->nuke = atoi(eq) != 0;
            else if (!strcmp(line, "percent")) p->percent = rb_percent_value(eq);
            else if (!strncmp(line, "drive.", 6) && line[6] && line[7] == '.' ) {
                int i = rb_letter(line[6]);
                if (i >= 0 && !strcmp(line + 8, "nuke")) p->drive_nuke[i] = atoi(eq) != 0;
                else if (i >= 0 && !strcmp(line + 8, "percent")) p->drive_percent[i] = rb_percent_value(eq);
            }
        }
        line = next;
    }
    free(data);
    return 0;
}
int rb_policy_save(const struct fm_vfs *fs, const struct rb_policy *p)
{
    char text[2048]; size_t at = 0;
    at += (size_t)snprintf(text + at, sizeof(text) - at, "# CiukiOS Recycle Bin\nconfirm=%d\nindependent=%d\nnuke=%d\npercent=%u\n",
                           p->confirm != 0, p->independent != 0, p->nuke != 0, p->percent < 1 ? 1 : p->percent > 100 ? 100 : p->percent);
    for (unsigned i = 2; i < 26 && at + 80 < sizeof(text); i++)
        at += (size_t)snprintf(text + at, sizeof(text) - at, "drive.%c.nuke=%d\ndrive.%c.percent=%u\n", 'a' + i, p->drive_nuke[i] != 0,
                               'a' + i, p->drive_percent[i] < 1 ? 1 : p->drive_percent[i] > 100 ? 100 : p->drive_percent[i]);
    char temp[FM_PATH]; int r=fm_parent(temp,RB_POLICY_FILE); if(r) return r;
    r=fs->mkdir(fs->ctx,temp);
    if (r && r != -EEXIST) return r;
    if (snprintf(temp,sizeof(temp),"%s.new",RB_POLICY_FILE)>=(int)sizeof(temp)) return -ENAMETOOLONG;
    return rb_publish(fs, RB_POLICY_FILE, temp, (const unsigned char *)text, at);
}

/* ---- INFO2 and the bin of one drive ---- */
struct rb_bin { char drive; struct rb_item *items; unsigned count, capacity; uint32_t next; int dirty, locked; char dir[RB_DIRLEN]; };
static void rb_bin_free(struct rb_bin *b) { free(b->items); memset(b, 0, sizeof(*b)); }
static uint32_t rb_get32(const unsigned char *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void rb_put32(unsigned char *p, uint32_t v) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); p[2] = (unsigned char)(v >> 16); p[3] = (unsigned char)(v >> 24); }
#define RB_EPOCH 11644473600ll          /* seconds between 1601 and 1970 (FILETIME) */
static uint64_t rb_filetime(int64_t seconds)
{ return (uint64_t)((seconds < 0 ? 0 : seconds) + RB_EPOCH) * 10000000ull; }
static int rb_add(struct rb_bin *b, const struct rb_item *item)
{
    if (b->count == b->capacity) {
        unsigned cap = b->capacity ? b->capacity * 2 : 32;
        struct rb_item *p = realloc(b->items, cap * sizeof(*p));
        if (!p) return -ENOMEM;
        b->items = p; b->capacity = cap;
    }
    b->items[b->count++] = *item;
    return 0;
}
struct rb_dirent { char name[RB_NAME]; struct fm_meta meta; uint8_t used; };
/* fx-bigfolders round 4: preview, when given, is called once with the first INFO2 records whose stored items are among
 * the first RB_PREVIEW_AT names of the bin's directory, while the directory is still being listed (a large bin shows
 * its first page before the whole directory is read, as a folder does); the complete load follows unchanged. */
struct rb_dirs {
    struct rb_dirent *v; unsigned count, capacity;
    const struct fm_vfs *fs; const struct rb_bin *bin; int legacy, previewed, error;
    int (*preview)(void *, const struct rb_bin *); void *ctx;
};
#define RB_PREVIEW_AT 2048u
#define RB_PREVIEW_RECORDS 256u
static void rb_preview(struct rb_dirs *d);
static int rb_reserved(const char *name)
{
    if (!compare(name, RB_INFO) || !compare(name, RB_INFO ".bak") || !compare(name, RB_INFO ".tmp") || !compare(name, RB_INFO ".lck") || !compare(name, "desktop.ini")) return 1;
    /* rb_publish's exact alternate family; unrelated names remain orphans.
     * Keep sdk/win32/shell/fileop.c's reader consistent. */
    const char *prefix = RB_INFO ".tmp.";
    for (; *prefix; prefix++, name++) if (fold((unsigned char)*name) != fold((unsigned char)*prefix)) return 0;
    if (name[0] >= '1' && name[0] <= '9' && !name[1]) return 1;
    return name[0] >= '1' && name[0] <= '3' && name[1] >= '0' && name[1] <= '9' && !name[2] && (name[0] < '3' || name[1] <= '1');
}
static int rb_dirs_emit(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct rb_dirs *d = ctx;
    if (!strcmp(name, ".") || !strcmp(name, "..") || strlen(name) >= RB_NAME || rb_reserved(name)) return 0;
    if (d->count >= FM_LISTING_MAX) return -E2BIG;   /* fx-bigfolders: a bin of any size (was 4,160, the rest silently left out) */
    if (d->count == d->capacity) {
        unsigned cap = d->capacity ? d->capacity * 2 : 64;
        struct rb_dirent *p = realloc(d->v, cap * sizeof(*p));
        if (!p) return -ENOMEM;
        d->v = p; d->capacity = cap;
    }
    struct rb_dirent *e = &d->v[d->count++];
    memset(e, 0, sizeof(*e)); snprintf(e->name, sizeof(e->name), "%s", name); e->meta = *meta;
    if (d->preview && !d->previewed && d->count == RB_PREVIEW_AT) { rb_preview(d); return d->error; }
    return 0;
}
static int rb_dirent_order(const void *x, const void *y)
{ return compare(((const struct rb_dirent *)x)->name, ((const struct rb_dirent *)y)->name); }
static struct rb_dirent *rb_dirent_find(struct rb_dirs *d, const char *name)
{
    struct rb_dirent key; snprintf(key.name, sizeof(key.name), "%s", name);
    if (!d->count) return NULL;
    return bsearch(&key, d->v, d->count, sizeof(*d->v), rb_dirent_order);
}
/* Parses D<l><digits>[.ext]; returns the record number or UINT32_MAX. */
static uint32_t rb_parse_stored(const char *name, char drive)
{
    if (fold((unsigned char)name[0]) != 'd' || fold((unsigned char)name[1]) != fold((unsigned char)drive) || name[2] < '0' || name[2] > '9') return UINT32_MAX;
    unsigned long long v = 0; const char *p = name + 2;
    while (*p >= '0' && *p <= '9' && v < 0xffffffffull) v = v * 10 + (unsigned)(*p++ - '0');
    return (!*p || *p == '.') && v < 0xffffffffull ? (uint32_t)v : UINT32_MAX;
}

/* Reads INFO2, keeps the records whose stored item exists, adopts stored
 * items that have no record (a crash between the rename and the INFO2 write)
 * as unrestorable "orphans". The caller holds the lock when it will save. */
/* Measure trees through the incremental worker's heap frames: no
 * directory-sized recursion on the native 4 KiB thread stack. */
struct rb_walk { const struct fm_vfs *fs; uint64_t bytes; int error; };
static void rb_tree_bytes(struct rb_walk *w, const char *path, unsigned depth)
{
    (void)depth;
    struct fm_job *job=calloc(1,sizeof(*job));
    if (!job) { w->error=-ENOMEM; return; }
    char *paths[]={(char *)path};
    w->error=fm_job_start(job,w->fs,FM_PROPERTIES,paths,1,NULL);
    if (!w->error) {
        for (unsigned i=0;i<50000000u && job->state==FM_RUNNING;i++) fm_job_step(job);
        if (job->state!=FM_DONE) w->error=job->error ? -job->error : -EIO;
        else w->bytes=job->bytes;
    }
    fm_job_destroy(job); free(job);
}
/* fx-bigfolders round 3: one INFO2 record into the bin (rb_load_at). */
static int rb_load_record(const struct fm_vfs *fs, struct rb_bin *b, struct rb_dirs *dirs, const unsigned char *rec, int legacy)
{
    if (!rec[0]) return 0;                                      /* a freed record */
    struct rb_item item; memset(&item, 0, sizeof(item)); item.legacy=(uint8_t)legacy;
    memcpy(item.original, rec, RB_PATH - 1);
    item.index = rb_get32(rec + 260);
    item.drive = b->drive;
    uint64_t ft = (uint64_t)rb_get32(rec + 268) | (uint64_t)rb_get32(rec + 272) << 32;
    item.deleted_filetime = ft;
    item.deleted = (int64_t)(ft / 10000000ull) - RB_EPOCH;
    item.size = rb_get32(rec + 276);
    rb_stored_name(b->drive, item.index, item.original, item.stored);
    struct rb_dirent *e = rb_dirent_find(dirs, item.stored);
    if (!e || e->used) { b->dirty = 1; return 0; }              /* emptied behind our back, or a duplicate number */
    e->used = 1; item.directory = e->meta.type == FM_DIR; item.modified = e->meta.modified;
    if (!item.directory) item.size = e->meta.size; /* INFO2 saturates at 4 GiB */
    else { char path[FM_PATH]; if (!rb_join(path,b->dir,item.stored)) {
        struct rb_walk w={fs,0,0}; rb_tree_bytes(&w,path,0);
        if (w.error) return w.error;
        item.size=w.bytes;
    } }
    if (item.index >= b->next) b->next = item.index + 1;
    return rb_add(b, &item);
}
/* The provisional first page (struct rb_dirs preview): the names seen so far are sorted (the whole listing is sorted
 * again at its end) and the first INFO2 records are taken while their stored items are among them; the first record
 * whose item was not seen ends the page (the page is a prefix of the complete listing's records). Errors leave no
 * page; the complete load decides everything. */
static void rb_preview(struct rb_dirs *d)
{
    d->previewed = 1;
    qsort(d->v, d->count, sizeof(*d->v), rb_dirent_order);
    char path[FM_PATH]; if (rb_join(path, d->bin->dir, RB_INFO)) return;
    int fd = d->fs->open(d->fs->ctx, path, 0);
    if (fd < 0) return;
    size_t want = RB_HEADER + (size_t)RB_RECORD * RB_PREVIEW_RECORDS, held = 0;
    unsigned char *buffer = malloc(want);
    while (buffer && held < want) {
        int got = d->fs->read(d->fs->ctx, fd, buffer + held, (unsigned)(want - held));
        if (got == -EINTR) continue;
        if (got <= 0) break;
        held += (size_t)got;
    }
    (void)d->fs->close(d->fs->ctx, fd);
    struct rb_bin page; memset(&page, 0, sizeof(page));
    page.drive = d->bin->drive; snprintf(page.dir, sizeof(page.dir), "%s", d->bin->dir);
    if (buffer && held >= RB_HEADER && rb_get32(buffer + 12) == RB_RECORD) {
        for (size_t at = RB_HEADER; at + RB_RECORD <= held; at += RB_RECORD) {
            if (!buffer[at]) continue;   /* a freed record */
            unsigned before = page.count;
            if (rb_load_record(d->fs, &page, d, buffer + at, d->legacy) || page.count == before) break;
        }
    }
    free(buffer);
    for (unsigned i = 0; i < d->count; i++) d->v[i].used = 0;   /* the complete load matches them again */
    if (page.count) d->error = d->preview(d->ctx, &page);
    rb_bin_free(&page);
}
/* Reads INFO2 a chunk at a time (records are added as they are read: fx-bigfolders round 3, so a listing can show
 * a large bin's first items while the rest is read; emit, when given, is called after each item added, nonzero
 * stops the load with that error). */
static int rb_load_at_preview(const struct fm_vfs *fs, char drive, const char *directory, int legacy, struct rb_bin *b,
                              int (*emit)(void *, const struct rb_bin *), int (*preview)(void *, const struct rb_bin *), void *ctx);
static int rb_load_at_emit(const struct fm_vfs *fs, char drive, const char *directory, int legacy, struct rb_bin *b,
                           int (*emit)(void *, const struct rb_bin *), void *ctx)
{ return rb_load_at_preview(fs, drive, directory, legacy, b, emit, NULL, ctx); }
static int rb_load_at_preview(const struct fm_vfs *fs, char drive, const char *directory, int legacy, struct rb_bin *b,
                              int (*emit)(void *, const struct rb_bin *), int (*preview)(void *, const struct rb_bin *), void *ctx)
{
    memset(b, 0, sizeof(*b)); b->drive = rb_upper(drive);
    int r=0;
    if(directory) snprintf(b->dir,sizeof(b->dir),"%s",directory);
    else r=legacy?rb_legacy_dir(b->drive,b->dir):rb_dir(b->drive,b->dir);
    if (r) return r;
    struct rb_dirs dirs = {0};
    dirs.fs = fs; dirs.bin = b; dirs.legacy = legacy; dirs.preview = preview; dirs.ctx = ctx;
    r = fs->list(fs->ctx, b->dir, FM_LIST_METADATA, rb_dirs_emit, &dirs);
    if (r == -ENOENT) return 0;                                 /* no bin yet: empty */
    if (r) { free(dirs.v); return r; }
    if (dirs.count) qsort(dirs.v, dirs.count, sizeof(*dirs.v), rb_dirent_order);
    char path[FM_PATH];
    r = rb_join(path, b->dir, RB_INFO);
    int fd = r ? r : fs->open(fs->ctx, path, 0);
    if (fd == -ENOENT) { fd = -1; r = 0; }
    else if (fd < 0) { free(dirs.v); return fd; }
    if (fd >= 0) {
        enum { CHUNK = 65536 };
        unsigned char *buffer = malloc(CHUNK + RB_RECORD);
        size_t held = 0, total = 0; int header = 0, valid = 0;
        if (!buffer) r = -ENOMEM;
        while (!r) {
            int got = fs->read(fs->ctx, fd, buffer + held, (unsigned)(CHUNK + RB_RECORD - held));
            if (got == -EINTR) continue;
            if (got < 0) { r = got; break; }
            if (!got) break;
            held += (size_t)got; total += (size_t)got;
            if (total > (size_t)RB_HEADER + (size_t)RB_RECORD * FM_LISTING_MAX) { r = -EFBIG; break; }
            size_t at = 0;
            if (!header) {
                if (held < RB_HEADER) continue;
                header = 1; valid = rb_get32(buffer + 12) == RB_RECORD;
                if (valid) b->next = rb_get32(buffer + 4);
                at = RB_HEADER;
            }
            for (; valid && !r && at + RB_RECORD <= held && b->count < FM_LISTING_MAX; at += RB_RECORD) {
                unsigned before = b->count;
                r = rb_load_record(fs, b, &dirs, buffer + at, legacy);
                if (!r && emit && b->count != before) r = emit(ctx, b);
            }
            if (!valid) at = held;   /* an unreadable header: rebuilt on the next save; the size is only checked */
            memmove(buffer, buffer + at, held - at); held -= at;
        }
        free(buffer);
        int closed = fs->close(fs->ctx, fd);
        if (!r) r = closed;
        if (r) { free(dirs.v); return r; }
        if (total && !valid) b->dirty = 1;
    }
    for (unsigned i = 0; i < dirs.count; i++) if (!dirs.v[i].used && b->count < FM_LISTING_MAX) {
        struct rb_item item; memset(&item, 0, sizeof(item)); item.legacy=(uint8_t)legacy;
        uint32_t index = rb_parse_stored(dirs.v[i].name, b->drive);
        item.drive = b->drive; item.directory = dirs.v[i].meta.type == FM_DIR; item.size = dirs.v[i].meta.size;
        item.deleted = item.modified = dirs.v[i].meta.modified;
        item.deleted_filetime = rb_filetime(item.deleted);
        snprintf(item.stored, sizeof(item.stored), "%s", dirs.v[i].name);
        if (item.directory) { if (!rb_join(path,b->dir,item.stored)) {
            struct rb_walk w={fs,0,0}; rb_tree_bytes(&w,path,0);
            if (w.error) { free(dirs.v); return w.error; } item.size=w.bytes;
        } }
        item.index = index != UINT32_MAX ? index : 0xffff0000u + i;
        if (index != UINT32_MAX && index >= b->next) b->next = index + 1;
        if ((r = rb_add(b, &item))) { free(dirs.v); return r; }
        if (emit && (r = emit(ctx, b))) { free(dirs.v); return r; }
    }
    free(dirs.v);
    if (!b->next) b->next = 1;
    return 0;
}
static int rb_load_at(const struct fm_vfs *fs, char drive, const char *directory, int legacy, struct rb_bin *b)
{ return rb_load_at_emit(fs, drive, directory, legacy, b, NULL, NULL); }
static int rb_save(const struct fm_vfs *fs, struct rb_bin *b)
{
    unsigned live = 0;
    for (unsigned i = 0; i < b->count; i++) live += b->items[i].original[0] != 0;
    size_t size = RB_HEADER + (size_t)live * RB_RECORD;
    unsigned char *buffer = calloc(1, size);
    if (!buffer) return -ENOMEM;
    rb_put32(buffer, 4);                                        /* Windows 95/98/ME INFO2 */
    rb_put32(buffer + 4, b->next);                              /* CiukiOS: the next record number */
    rb_put32(buffer + 8, live);
    rb_put32(buffer + 12, RB_RECORD);
    size_t at = RB_HEADER;
    for (unsigned i = 0; i < b->count; i++) if (b->items[i].original[0]) {
        const struct rb_item *item = &b->items[i]; unsigned char *rec = buffer + at;
        memcpy(rec, item->original, strnlen(item->original, RB_PATH - 1));
        rb_put32(rec + 260, item->index);
        rb_put32(rec + 264, (uint32_t)(rb_letter(b->drive)));
        uint64_t ft = item->deleted_filetime;
        rb_put32(rec + 268, (uint32_t)ft); rb_put32(rec + 272, (uint32_t)(ft >> 32));
        rb_put32(rec + 276, item->size > 0xffffffffull ? 0xffffffffu : (uint32_t)item->size);
        at += RB_RECORD;
    }
    char path[FM_PATH], temp[FM_PATH];
    int r = rb_join(path, b->dir, RB_INFO);
    if (!r) r = rb_join(temp, b->dir, RB_INFO ".tmp");
    if (!r) r = rb_publish(fs, path, temp, buffer, size);
    free(buffer);
    if (!r) b->dirty = 0;
    return r;
}
/* Called under the broker guard. Startup requires a recorded dead owner;
 * contenders can also recover an interrupted owner publication. */
static int rb_recover(const struct fm_vfs *fs, const char *path, int require_owner)
{
    int r=0;
    unsigned char saved[25];
    int fd=fs->open(fs->ctx,path,0);
    if (fd>=0) {
        unsigned n=0;
        while (n<sizeof(saved)) {
            int got=fs->read(fs->ctx,fd,saved+n,sizeof(saved)-n);
            if (got==-EINTR) continue;
            if (got<0) { r=got; break; }
            if (!got) break;
            n+=(unsigned)got;
        }
        int closed=fs->close(fs->ctx,fd); if (!r) r=closed;
        if (!r && n==24 && !memcmp(saved,"CIUKRBL1",8) && rb_get32(saved+8) && !rb_get32(saved+12)) {
            uint32_t pid=rb_get32(saved+8),actual=0; uint64_t start=0;
            uint64_t previous=rb_get32(saved+16)|((uint64_t)rb_get32(saved+20)<<32);
            r=undo_owner(pid,&actual,&start);
            if (r==-ESRCH) r=0;
            else if (!r && actual==pid && start==previous) r=-EEXIST;
        } else if (!r && require_owner) r=-EEXIST;
        /* Contenders can recover incomplete publication under the guard. */
        if (!r) r=fs->unlink(fs->ctx,path);
    } else if (fd!=-ENOENT) r=fd;
    return r;
}
/* The broker guard serializes owner publication and stale replacement across
 * native and Win32 clients. Never retain it while scanning or moving items. */
static int rb_try_lock(const struct fm_vfs *fs, const char *path)
{
    int r=undo_guard(1); if (r) return r;
    r=rb_recover(fs,path,0);
    uint32_t pid=0; uint64_t start=0;
    if (!r) r=undo_owner(0,&pid,&start);
    if (!r && !pid) r=-EIO;
    if (!r) {
        unsigned char record[24]={0}; memcpy(record,"CIUKRBL1",8);
        rb_put32(record+8,pid); rb_put32(record+16,(uint32_t)start); rb_put32(record+20,(uint32_t)(start>>32));
        r=fm_write_new(fs,path,record,sizeof(record));
    }
    (void)undo_guard(0); return r;
}
int rb_session_start(const struct fm_vfs *fs)
{
    if (!fs || !fs->open || !fs->read || !fs->close || !fs->unlink) return -ENOSYS;
    int r=undo_guard(1); if (r) return r;
    int error=0;
    for (char drive='C';drive<='Z';drive++) {
        char dir[RB_DIRLEN],path[FM_PATH];
        r=rb_dir(drive,dir); if (!r) r=rb_join(path,dir,RB_INFO ".lck");
        if (!r) r=rb_recover(fs,path,1);
        if (r && r!=-EEXIST && r!=-ENOENT && r!=-ENODEV && r!=-ENXIO && !error) error=r;
    }
    (void)undo_guard(0); return error;
}
static int rb_lock(const struct fm_vfs *fs, struct rb_bin *b)
{
    char path[FM_PATH]; int r = rb_join(path, b->dir, RB_INFO ".lck");
    if (r) return r;
    for (unsigned attempt = 0; attempt < 60; attempt++) {
        r=rb_try_lock(fs,path);
        if (!r) { b->locked=1; return 0; }
        if (r!=-EEXIST) return r;
        struct timespec delay = {.tv_sec = 0, .tv_nsec = 25000000};
        while (nanosleep(&delay, &delay) && errno == EINTR) {}
    }
    return -EBUSY;
}
static void rb_unlock(const struct fm_vfs *fs, struct rb_bin *b)
{
    if (!b->locked) return;
    char path[FM_PATH];
    if (!rb_join(path, b->dir, RB_INFO ".lck")) fs->unlink(fs->ctx, path);
    b->locked = 0;
}

/* ---- the legacy Trash folder of the pre-G2 desktop ---- */
static int rb_count_emit(const char *name, const struct fm_meta *meta, void *ctx)
{ (void)meta; if (strcmp(name, ".") && strcmp(name, "..")) (*(unsigned *)ctx)++; return 0; }
static unsigned rb_legacy_count(const struct fm_vfs *fs)
{
    unsigned n = 0;
    if (fs->list(fs->ctx, RB_LEGACY_TRASH, FM_LIST_NAMES_ONLY, rb_count_emit, &n)) return 0;
    return n;
}

static int rb_migrate_into(const struct fm_vfs *fs, struct rb_bin *b)
{
    struct listing l = {0};
    int r = fs->list(fs->ctx, RB_LEGACY_TRASH, FM_LIST_METADATA, collect, &l);
    if (r) { fm_entries_free(l.entries); return r == -ENOENT ? 0 : r; }
    int64_t now = rb_now();
    char *scratch = malloc(2u * FM_PATH);
    if (!scratch) { fm_entries_free(l.entries); return -ENOMEM; }
    for (unsigned i = 0; i < l.count; i++) {
        const struct fm_entry *e = &l.entries[i];
        if (e->meta.type == FM_OTHER) continue;
        struct rb_item item; memset(&item, 0, sizeof(item));
        char original[RB_PATH + 8], *source = scratch, *target = scratch + FM_PATH;
        if (snprintf(original, sizeof(original), "C:\\Documents\\Desktop\\%s", e->name) >= RB_PATH) continue;
        strcpy(item.original, original);
        item.drive = b->drive; item.index = b->next; item.directory = e->meta.type == FM_DIR;
        item.deleted = e->meta.modified > 0 ? e->meta.modified : now; item.modified = e->meta.modified;
        item.deleted_filetime = rb_filetime(item.deleted);
        if (e->meta.type == FM_FILE) item.size = e->meta.size;
        rb_stored_name(b->drive, item.index, original, item.stored);
        if (rb_join(source, RB_LEGACY_TRASH, e->name) || rb_join(target, b->dir, item.stored)) continue;
        if (e->meta.type == FM_DIR) { struct rb_walk w = {fs, 0, 0}; rb_tree_bytes(&w, source, 0); if (w.error) continue; item.size = w.bytes; }
        if (fs->rename(fs->ctx, source, target)) continue;       /* stays in the Trash folder; tried again later */
        b->next++;
        if ((r = rb_add(b, &item))) { fm_entries_free(l.entries); free(scratch); return r; }
        b->dirty = 1;
    }
    fm_entries_free(l.entries); free(scratch);
    if (!rb_legacy_count(fs)) fs->rmdir(fs->ctx, RB_LEGACY_TRASH);
    return 0;
}

/* ---- opening a bin ---- */
/* fx-sshchk round 6: the bin's folder at the volume root (RECYCLED, Windows
 * 98; RECYCLER, NT) is a hidden folder on Windows (Microsoft KB Q136517,
 * "How the Recycle Bin Stores Files": "Each hard disk contains a hidden
 * folder named Recycled"). CiukiOS gives it the hidden and system
 * attributes, the class its native views already give it
 * (apps/desktop/system_folders.h; hidden+system is the shell's "protected
 * operating system file"), so a Win32 program's listing (FindFirstFile,
 * Wine's shell views, which follow Folder Options by these attributes)
 * hides it exactly as Files does. Set when the bin is opened for writing,
 * which also repairs a folder an earlier release made without them; nothing
 * else of it changes. */
static void rb_mark_system(const struct fm_vfs *fs, const char *folder)
{
    struct fm_meta m;
    if (!fs->metadata || !fs->stat_path || fs->stat_path(fs->ctx, folder, &m) || m.type != FM_DIR) return;
    if ((m.attributes & (CIUKI_ATTR_HIDDEN | CIUKI_ATTR_SYSTEM)) == (CIUKI_ATTR_HIDDEN | CIUKI_ATTR_SYSTEM)) return;
    m.attributes = (m.attributes & (CIUKI_ATTR_READONLY | CIUKI_ATTR_HIDDEN | CIUKI_ATTR_SYSTEM)) | CIUKI_ATTR_HIDDEN | CIUKI_ATTR_SYSTEM;
    (void)fs->metadata(fs->ctx, folder, &m);
}
static int rb_open_at(const struct fm_vfs *fs, char drive, int write, const char *dir, int legacy, struct rb_bin *b)
{
    int r=0;
    if (write && strstr(dir,"/RECYCLER/")) {
        char parent[FM_PATH]; r=fm_parent(parent,dir);
        if(!r) r=fs->mkdir(fs->ctx,parent);
        if(r && r!=-EEXIST) return r;
    }
    if (write) {
        r = fs->mkdir(fs->ctx, dir);
        if (r && r != -EEXIST) return r;
        char top[FM_PATH]; const char *mark = dir;
        if (strstr(dir, "/RECYCLER/") && !fm_parent(top, dir)) mark = top;   /* RECYCLER, not the user's folder */
        rb_mark_system(fs, mark);
    }
    struct rb_bin lock = {0};
    memcpy(lock.dir, dir, strnlen(dir, RB_DIRLEN - 1)); lock.dir[RB_DIRLEN - 1] = 0;   /* "/mnt/x/RECYCLED" */
    if (write) { r = rb_lock(fs, &lock); if (r) return r; }
    if (write && strstr(dir,"/RECYCLER/")) {
        static const unsigned char ini[]="[.ShellClassInfo]\r\nCLSID={645FF040-5081-101B-9F08-00AA002F954E}\r\n";
        char path[FM_PATH]; rb_join(path,dir,"desktop.ini");
        r=fm_write_new(fs,path,ini,sizeof(ini)-1);
        if(r && r!=-EEXIST) { rb_unlock(fs,&lock); return r; }
    }
    if (write) {
        char info[RB_DIRLEN+16],backup[RB_DIRLEN+16];struct fm_meta m;
        rb_join(info,dir,RB_INFO);rb_join(backup,dir,RB_INFO ".bak");
        int has_info=fs->stat_path(fs->ctx,info,&m);
        if (!fs->stat_path(fs->ctx,backup,&m)) {
            r=has_info==-ENOENT ? fs->rename(fs->ctx,backup,info) : !has_info ? fs->unlink(fs->ctx,backup) : has_info;
            if (r) { rb_unlock(fs,&lock); return r; }
        }
    }
    r = rb_load_at(fs, drive, dir, legacy, b);
    if (r) { rb_unlock(fs, &lock); rb_bin_free(b); return r; }
    b->locked = lock.locked;
    if (write && !legacy && rb_upper(drive) == 'C' && rb_legacy_count(fs)) {
        r = rb_migrate_into(fs, b);
        if (r) { rb_unlock(fs, b); rb_bin_free(b); return r; }
    }
    return 0;
}
static int rb_open(const struct fm_vfs *fs, char drive, int write, struct rb_bin *b)
{
    char dir[RB_DIRLEN]; int r=rb_dir(drive,dir);
    return r?r:rb_open_at(fs,drive,write,dir,0,b);
}
static int rb_close(const struct fm_vfs *fs, struct rb_bin *b, int save)
{
    int r = 0;
    if (b->locked && (save || b->dirty)) r = rb_save(fs, b);
    rb_unlock(fs, b); rb_bin_free(b);
    return r;
}
/* Old managed RECYCLED is never attributed to its creator. Only an
 * administrator can inspect it; a committed profile root identifies the
 * owner. Unknown objects stay in this restricted legacy bin. */
static int rb_visible_legacy(char drive)
{
    uint32_t uid; int admin; int r=rb_context(drive,&uid,&admin);
    return r>0 && admin;
}
int rb_legacy_visible_dir(char drive, char out[RB_DIRLEN])
{ return rb_visible_legacy(drive) ? rb_legacy_dir(drive,out) : -EACCES; }
static int rb_source_legacy(const char *path)
{
    char dir[RB_DIRLEN]; char drive=fm_drive_letter(path);
    return rb_visible_legacy(drive) && !rb_legacy_dir(drive,dir) && fm_beneath(path,dir);
}
static int rb_migrate_recycled(const struct fm_vfs *fs, char drive)
{
    if(!rb_visible_legacy(drive)) return 0;
    char olddir[RB_DIRLEN]; rb_legacy_dir(drive,olddir);
    struct fm_meta meta; int r=fs->stat_path(fs->ctx,olddir,&meta);
    if(r==-ENOENT) return 0;
    if(r) return r;
    struct rb_bin old; r=rb_open_at(fs,drive,1,olddir,1,&old); if(r) return r;
    char *scratch=malloc(3u*FM_PATH);
    if(!scratch) { rb_close(fs,&old,0); return -ENOMEM; }
    char *original=scratch,*source=scratch+FM_PATH,*target=scratch+2u*FM_PATH;
    for(unsigned i=0;i<old.count && !r;i++) {
        struct rb_item item=old.items[i];
        if(!item.original[0] || fm_posix_path(original,item.original)) continue;
        /* fx-layout L5: a profile root of either layout (profile.h). */
        const char *profile_end=profile_path_tail(original);
        if(!profile_end) continue;
        int clean=1;
        for(const char *part=original;*part;) {
            while(*part=='/') part++;
            size_t n=strcspn(part,"/");
            if((n==1 && part[0]=='.') || (n==2 && part[0]=='.' && part[1]=='.')) clean=0;
            part+=n;
        }
        if(!clean) continue;
        char *end=original+(profile_end-original);
        if(!*end) continue;
        *end=0;
        int owner=fs->stat_path(fs->ctx,original,&meta);
        if(owner || !meta.owner_known || !meta.uid || meta.uid==UINT32_MAX || meta.type!=FM_DIR) continue;
        char targetdir[RB_DIRLEN]; int di=rb_letter(drive);
        if(di==2) snprintf(targetdir,sizeof(targetdir),"/RECYCLER/u%08x",meta.uid);
        else snprintf(targetdir,sizeof(targetdir),"/mnt/%c/RECYCLER/u%08x",'a'+di,meta.uid);
        struct rb_bin dest; r=rb_open_at(fs,drive,1,targetdir,0,&dest); if(r) break;
        rb_join(source,olddir,item.stored);
        do {
            if(!dest.next || dest.next==UINT32_MAX) { r=-EOVERFLOW; break; }
            item.index=dest.next++; item.legacy=0;
            rb_stored_name(drive,item.index,item.original,item.stored);
            rb_join(target,targetdir,item.stored);
            r=fs->stat_path(fs->ctx,target,&meta);
        } while(!r && dest.next);
        if(r==-ENOENT) r=rb_add(&dest,&item);
        if(!r) {
            r=fs->rename(fs->ctx,source,target);
            if(!r) {
                r=rb_save(fs,&dest);
                if(r) { int rollback=fs->rename(fs->ctx,target,source); if(rollback) r=rollback; }
                else { old.items[i].stored[0]=0; old.dirty=1; }
            }
        }
        dest.dirty=0; rb_close(fs,&dest,0);
    }
    unsigned kept=0;
    for(unsigned i=0;i<old.count;i++) if(old.items[i].stored[0]) old.items[kept++]=old.items[i];
    old.count=kept; int closed=rb_close(fs,&old,0);
    free(scratch); return r?r:closed;
}
/* Listing: take the legacy items in first, under the lock. */
static int rb_peek_emit(const struct fm_vfs *fs, char drive, struct rb_bin *b, int (*emit)(void *, const struct rb_bin *),
                        int (*preview)(void *, const struct rb_bin *), void *ctx);
static int rb_peek(const struct fm_vfs *fs, char drive, struct rb_bin *b) { return rb_peek_emit(fs, drive, b, NULL, NULL, NULL); }
static int rb_peek_emit(const struct fm_vfs *fs, char drive, struct rb_bin *b, int (*emit)(void *, const struct rb_bin *),
                        int (*preview)(void *, const struct rb_bin *), void *ctx)
{
    int migrated=rb_migrate_recycled(fs,drive); if(migrated) return migrated;
    if (rb_upper(drive) == 'C' && rb_legacy_count(fs)) {
        struct rb_bin w;
        int r = rb_open(fs, drive, 1, &w);
        if (r) return r;
        r = rb_close(fs, &w, 1);
        if (r) return r;
    }
    int r=rb_load_at_preview(fs, drive, NULL, 0, b, emit, preview, ctx);
    if (r) rb_bin_free(b);
    return r;
}
int rb_migrate(const struct fm_vfs *fs)
{
    int migrated=rb_migrate_recycled(fs,'C'); if(migrated) return migrated;
    if (!rb_legacy_count(fs)) return 0;
    struct rb_bin b; int r = rb_open(fs, 'C', 1, &b);
    return r ? r : rb_close(fs, &b, 1);
}

unsigned rb_drives(const struct fm_vfs *fs, uint32_t fixed, char out[26])
{
    unsigned n = 0; out[n++] = 'C';
    for (unsigned i = 3; i < 26; i++) if (fixed & (1u << i)) {
        char root[FM_PATH]; struct fm_meta meta;
        if (!rb_root((char)('A' + i), root) && !fs->stat_path(fs->ctx, root, &meta) && meta.type == FM_DIR) out[n++] = (char)('A' + i);
    }
    return n;
}
int rb_usage(const struct fm_vfs *fs, char drive, struct rb_usage *u)
{
    memset(u, 0, sizeof(*u));
    struct rb_bin b; int r = rb_peek(fs, drive, &b);
    if (r) return r;
    u->items = b.count;
    for (unsigned i = 0; i < b.count; i++) u->bytes += b.items[i].size;
    rb_bin_free(&b);
    return 0;
}
static int rb_name_emit(const char *name, const struct fm_meta *meta, void *ctx)
{
    (void)meta;
    if (!strcmp(name, ".") || !strcmp(name, "..") || rb_reserved(name)) return 0;
    (*(unsigned *)ctx)++;
    return 0;
}
int rb_describe(const struct fm_vfs *fs, uint32_t fixed, unsigned *count, char name[FM_NAME], int *folder)
{
    char drives[26]; unsigned nd = rb_drives(fs, fixed, drives); int r = 0;
    *count = 0; name[0] = 0; *folder = 0;
    for (unsigned d = 0; d < nd*2; d++) {
        struct rb_bin b;
        if(d>=nd) {
            if(!rb_visible_legacy(drives[d%nd])) continue;
            char legacy[RB_DIRLEN]; rb_legacy_dir(drives[d%nd],legacy);
            r=rb_load_at(fs,drives[d%nd],legacy,1,&b);
        } else r = rb_peek(fs, drives[d], &b);
        if (r == -ENOENT) { r = 0; continue; }
        if (r) return r;
        if (b.count == 1 && !*count) { rb_item_name(&b.items[0], name); *folder = b.items[0].directory; }
        *count += b.count;
        rb_bin_free(&b);
    }
    if (*count != 1) { name[0] = 0; *folder = 0; }
    return 0;
}
int rb_full(const struct fm_vfs *fs, uint32_t fixed)
{
    if (rb_legacy_count(fs)) return 1;
    char drives[26]; unsigned n = rb_drives(fs, fixed, drives);
    for (unsigned i = 0; i < n*2; i++) {
        char dir[FM_PATH], info[FM_PATH]; struct fm_meta meta;
        if(i>=n) {
            if(!rb_visible_legacy(drives[i%n])) continue;
            if(rb_legacy_dir(drives[i%n],dir)) continue;
        } else if(rb_dir(drives[i],dir)) continue;
        if(rb_join(info,dir,RB_INFO)) continue;
        if (!fs->stat_path(fs->ctx, info, &meta) && meta.size > RB_HEADER) return 1;
        unsigned count = 0;
        if (!fs->list(fs->ctx, dir, FM_LIST_NAMES_ONLY, rb_name_emit, &count) && count) return 1;
    }
    return 0;
}

/* ---- the bin as a folder view ---- */
/* fx-bigfolders round 3: the bin's items become listing entries as they are read (rb_load_at_emit), and the
 * listing's progress (fm_model.progress, as a folder's) shows a large bin's first items while the rest is read. */
struct rb_listing { struct listing *l; unsigned capacity, converted; };
static int rb_list_emit(void *ctx, const struct rb_bin *b)
{
    struct rb_listing *x = ctx; struct listing *l = x->l; int r = 0;
    for (; x->converted < b->count && !r; x->converted++) {
        if (l->count >= FM_LISTING_MAX) { x->converted = b->count; break; }
        if (l->count == x->capacity) {
            unsigned capacity = x->capacity ? x->capacity * 2 : 32; if (capacity > FM_LISTING_MAX) capacity = FM_LISTING_MAX;
            struct fm_entry *pe = fm_entries_resize(l->entries, capacity);
            if (pe) l->entries = pe;
            struct rb_item *pb = pe ? realloc(l->bin, capacity * sizeof(*pb)) : NULL;
            if (!pe || !pb) return -ENOMEM;
            l->bin = pb; l->capacity = x->capacity = capacity;
        }
        const struct rb_item *item = &b->items[x->converted];
        struct fm_entry *e = &l->entries[l->count];
        memset(e, 0, sizeof(*e));
        char stored_name[FM_NAME + 8]; snprintf(stored_name, sizeof(stored_name), "%s%s", item->legacy?"legacy:":"", item->stored);
        if (!(e->name = fm_entries_name(l->entries, stored_name))) return -ENOMEM;
        e->meta = (struct fm_meta){.type=item->directory ? FM_DIR : FM_FILE, .size=item->size,
            .ino=item->index, .dev=(uint32_t)item->drive, .mode=item->directory ? 0040777u : 0100666u,
            .modified=item->modified ? item->modified : item->deleted};
        l->bin[l->count] = *item;
        e->bin = ++l->count;
        l->bin_count = l->count;
        if (l->progress && l->count >= l->next_progress) {
            l->next_progress = l->count > FM_LISTING_MAX / FM_PROGRESS_GROWTH ? FM_LISTING_MAX : l->count * FM_PROGRESS_GROWTH;
            r = l->progress(l->progress_ctx, l->path, l->entries, l->count, l->bin);
        }
    }
    return r;
}
/* fx-bigfolders round 4: a bin's provisional first page (rb_preview) shown as a partial listing of its own, before the
 * listing has anything to show; the listing's own partial listings and the complete one follow and replace it. */
static int rb_list_preview(void *ctx, const struct rb_bin *page)
{
    struct rb_listing *x = ctx; struct listing *l = x->l;
    if (!l->progress || l->count) return 0;
    struct listing p; memset(&p, 0, sizeof(p));
    struct rb_listing px = {&p, 0, 0};
    int r = rb_list_emit(&px, page);
    if (!r && p.count) r = l->progress(l->progress_ctx, l->path, p.entries, p.count, p.bin);
    fm_entries_free(p.entries); free(p.bin);
    return r == -ENOMEM ? 0 : r;   /* no memory for a page: the complete listing still comes */
}
static int rb_list_into(const struct fm_vfs *fs, uint32_t fixed, struct listing *l)
{
    char drives[26]; unsigned nd = rb_drives(fs, fixed, drives);
    struct rb_listing x = {l, 0, 0}; int r = 0;
    for (unsigned d = 0; d < nd*2 && !r; d++) {
        struct rb_bin b;
        x.converted = 0;
        if(d>=nd) {
            if(!rb_visible_legacy(drives[d%nd])) continue;
            char legacy[RB_DIRLEN]; rb_legacy_dir(drives[d%nd],legacy);
            r=rb_load_at_emit(fs,drives[d%nd],legacy,1,&b,rb_list_emit,&x);
            if (r) rb_bin_free(&b);
        } else r = rb_peek_emit(fs, drives[d], &b, rb_list_emit, rb_list_preview, &x);
        if (r == -ENOENT) { r = 0; continue; }
        if (r) break;
        r = rb_list_emit(&x, &b);   /* items the load added without a call (none today) */
        rb_bin_free(&b);
    }
    l->progress = NULL;
    if (r) { fm_entries_free(l->entries); free(l->bin); memset(l, 0, sizeof(*l)); }
    return r;
}

/* ---- deciding what to recycle ---- */
int rb_would_recycle(const struct rb_policy *policy, uint32_t fixed, unsigned flags, const char *path)
{
    if (flags & RB_PERMANENT) return 0;
    char drive = fm_drive_letter(path);
    if (!drive || rb_letter(drive) < 2) return 0;
    if (drive != 'C' && !(fixed & (1u << rb_letter(drive)))) return 0;          /* removable media: Windows 98 deletes at once */
    if (rb_policy_nuke(policy, drive)) return 0;
    char dir[FM_PATH];
    if (rb_dir(drive, dir)) return 1; /* begin will report the error, preserving the source */
    if (fm_beneath(path, dir) || rb_source_legacy(path)) return 0;                  /* inside a bin: a permanent delete */
    if (fm_beneath(path, RB_LEGACY_TRASH)) return 0;
    return 1;
}
unsigned rb_classify(const struct rb_policy *policy, uint32_t fixed, unsigned flags, char *const *paths, unsigned count)
{
    unsigned n = 0;
    for (unsigned i = 0; i < count; i++) n += rb_would_recycle(policy, fixed, flags, paths[i]) != 0;
    return n;
}
void rb_delete_prompt(unsigned count, int folder, const char *name, int recycle, char *title, size_t title_size, char *text, size_t text_size)
{
    if (!count) {   /* Empty Recycle Bin when the number of items is not at hand */
        snprintf(title, title_size, _("Confirm Multiple File Delete"));
        snprintf(text, text_size, _("Are you sure you want to delete all of the items in the Recycle Bin?"));
    } else if (count > 1) {
        snprintf(title, title_size, _("Confirm Multiple File Delete"));
        snprintf(text, text_size, recycle ? _("Are you sure you want to send these %u items to the Recycle Bin?") : _("Are you sure you want to delete these %u items?"), count);
    } else if (folder) {
        snprintf(title, title_size, _("Confirm Folder Delete"));
        snprintf(text, text_size, recycle ? _("Are you sure you want to remove the folder '%.120s' and move all its contents to the Recycle Bin?") :
                 _("Are you sure you want to remove the folder '%.120s' and all its contents?"), name);
    } else {
        snprintf(title, title_size, _("Confirm File Delete"));
        snprintf(text, text_size, recycle ? _("Are you sure you want to send '%.120s' to the Recycle Bin?") : _("Are you sure you want to delete '%.120s'?"), name);
    }
}
const char *rb_refusal_text(int reason)
{
    switch (reason) {
    case RB_REFUSE_LARGE: return _("is too large for the Recycle Bin and was not deleted.\nIncrease the Recycle Bin's maximum size, or hold Shift while you delete to remove it permanently.");
    case RB_REFUSE_LONG: return _("has a path that is too long for the Recycle Bin and was not deleted.\nHold Shift while you delete to remove it permanently.");
    case RB_REFUSE_UNKNOWN: return _("cannot be restored because its original location is not known.\nDrag it out of the Recycle Bin instead.");
    default: return _("was not deleted.");
    }
}

/* ---- jobs ---- */
static void rb_job_free(struct fm_job *j)
{
    struct rb_job *b = j->bin;
    if (!b) return;
    for (unsigned i = 0; b->target && i < j->count; i++) free(b->target[i]);
    free(b->target); free(b->item); free(b->recycle); free(b->done); free(b->refused);
    free(b); j->bin = NULL;
}
static int rb_job_attach(struct fm_job *j, enum rb_mode mode, const struct rb_policy *policy, uint32_t fixed)
{
    struct rb_job *b = calloc(1, sizeof(*b));
    if (!b) return -ENOMEM;
    b->mode = mode; if (policy) b->policy = *policy; else rb_policy_default(&b->policy);
    b->fixed = fixed | (1u << 2);
    b->target = calloc(j->count, sizeof(*b->target)); b->item = calloc(j->count, sizeof(*b->item));
    b->recycle = calloc(j->count, 1); b->done = calloc(j->count, 1); b->refused = calloc(j->count, 1);
    if (!b->target || !b->item || !b->recycle || !b->done || !b->refused) {
        free(b->target); free(b->item); free(b->recycle); free(b->done); free(b->refused); free(b);
        return -ENOMEM;
    }
    j->bin = b;
    return 0;
}
static void rb_refuse(struct fm_job *j, unsigned i, int reason)
{
    struct rb_job *b = j->bin;
    b->refused[i] = 1; b->recycle[i] = 0; b->refused_count++;
    if (!b->refused_reason) { b->refused_reason = reason; snprintf(b->refused_name, sizeof(b->refused_name), "%s", fm_basename(j->sources[i])); }
}
int rb_delete_job(struct fm_job *j, const struct fm_vfs *fs, char *const *paths, unsigned count,
                  const struct rb_policy *policy, uint32_t fixed, unsigned flags)
{
    for (unsigned i = 0; i < count; i++) if (fm_drive_root(paths[i])) return -EBUSY;
    int r = fm_job_start(j, fs, FM_DELETE, paths, count, NULL);
    if (r) return r;
    r = rb_job_attach(j, RB_RECYCLE, policy, fixed);
    if (r) { fm_job_destroy(j); return r; }
    for (unsigned i = 0; i < count; i++) j->bin->recycle[i] = (uint8_t)(rb_would_recycle(&j->bin->policy, j->bin->fixed, flags, paths[i]) != 0);
    return 0;
}
/* Items already inside a bin: stored paths. */
static int rb_inside_bin(char *const *paths, unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        char drive = fm_drive_letter(paths[i]), dir[FM_PATH];
        if (!drive) return 0;
        int r=rb_source_legacy(paths[i])?rb_legacy_dir(drive,dir):rb_dir(drive,dir);
        if(r || !fm_beneath(paths[i],dir) || fm_same_path(paths[i],dir)) return 0;
    }
    return 1;
}
int rb_stored_path(const char *path)
{
    char parent[FM_PATH],dir[RB_DIRLEN];
    return !fm_parent(parent,path) &&
        !(rb_source_legacy(path)?rb_legacy_dir(fm_drive_letter(path),dir):rb_dir(fm_drive_letter(path),dir)) &&
        fm_same_path(parent,dir) && !rb_reserved(fm_basename(path));
}
/* Every native recipient uses fm_job_start, including the desktop. Keep the
 * stored paths in the drag object; resolve original names on the worker so
 * an INFO2 read never runs in a mouse callback. */
static int rb_export_attach(struct fm_job *j)
{
    for (unsigned i=0;i<j->count;i++) if (rb_stored_path(j->sources[i])) {
        char dir[RB_DIRLEN];
        if (!rb_dir(fm_drive_letter(j->destination),dir) && fm_beneath(j->destination,dir)) return -EPERM;
        return rb_job_attach(j,RB_EXPORT,NULL,0);
    }
    return 0;
}
int rb_purge_job(struct fm_job *j, const struct fm_vfs *fs, char *const *paths, unsigned count)
{
    if (!count || !rb_inside_bin(paths, count)) return -EINVAL;
    int r = fm_job_start(j, fs, FM_DELETE, paths, count, NULL);
    if (r) return r;
    r = rb_job_attach(j, RB_PURGE, NULL, 0);
    if (r) fm_job_destroy(j);
    return r;
}
int rb_restore_job(struct fm_job *j, const struct fm_vfs *fs, char *const *paths, unsigned count)
{
    if (!count || !rb_inside_bin(paths, count)) return -EINVAL;
    int r = job_start(j, fs, FM_MOVE, paths, count, "/");
    if (r) return r;
    r = rb_job_attach(j, RB_RESTORE, NULL, 0);
    if (r) fm_job_destroy(j);
    return r;
}
struct rb_names { char **v; unsigned count, capacity; const char *dir; };
static int rb_names_emit(const char *name, const struct fm_meta *meta, void *ctx)
{
    struct rb_names *n = ctx; (void)meta;
    if (!strcmp(name, ".") || !strcmp(name, "..") || rb_reserved(name)) return 0;
    if (n->count >= FM_LISTING_MAX) return -E2BIG;
    if (n->count == n->capacity) {
        unsigned cap = n->capacity ? n->capacity * 2 : 32;
        char **p = realloc(n->v, cap * sizeof(*p));
        if (!p) return -ENOMEM;
        n->v = p; n->capacity = cap;
    }
    char *path = malloc(FM_PATH);
    if (!path) return -ENOMEM;
    if (rb_join(path, n->dir, name)) { free(path); return 0; }
    n->v[n->count++] = path;
    return 0;
}
int rb_empty_job(struct fm_job *j, const struct fm_vfs *fs, uint32_t fixed)
{
    char drives[26]; unsigned nd = rb_drives(fs, fixed, drives);
    struct rb_names names = {0}; int r = 0;
    for (unsigned d = 0; d < nd*2 && !r; d++) {
        char dir[FM_PATH];
        if(d>=nd) { if(!rb_visible_legacy(drives[d%nd])) continue; rb_legacy_dir(drives[d%nd],dir); }
        else if(rb_dir(drives[d],dir)) continue;
        names.dir = dir;
        r = fs->list(fs->ctx, dir, FM_LIST_NAMES_ONLY, rb_names_emit, &names);
        if (r == -ENOENT) r = 0;
    }
    if (!r && !names.count) r = -ENOENT;                         /* nothing to empty */
    if (!r) r = rb_purge_job(j, fs, names.v, names.count);
    for (unsigned i = 0; i < names.count; i++) free(names.v[i]);
    free(names.v);
    return r;
}

/* mkdir -p for a restore into a folder that has been removed since. */
static int rb_mkdir_p(const struct fm_vfs *fs, const char *path)
{
    char partial[FM_PATH]; size_t n = strlen(path);
    if (n >= FM_PATH) return -ENAMETOOLONG;
    for (size_t i = 1; i <= n; i++) if (path[i] == '/' || !path[i]) {
        memcpy(partial, path, i); partial[i] = 0;
        struct fm_meta meta;
        int r = fs->stat_path(fs->ctx, partial, &meta);
        if (!r) { if (meta.type != FM_DIR) return -ENOTDIR; continue; }
        if (r != -ENOENT) return r;
        r = fs->mkdir(fs->ctx, partial);
        if (r && r != -EEXIST) return r;
    }
    return 0;
}
__attribute__((noinline)) static int rb_begin_restore(struct fm_job *j)
{
    struct rb_job *b = j->bin;
    struct rb_bin *bins = calloc(52, sizeof(*bins)); uint64_t loaded = 0; int r = 0, first = 1;
    if (!bins) return -ENOMEM;
    for (unsigned i = 0; i < j->count && !r; i++) {
        char drive = fm_drive_letter(j->sources[i]); int di = rb_letter(drive);
        if (di < 0) continue;
        if(rb_source_legacy(j->sources[i])) di+=26;
        if (!(loaded & (UINT64_C(1) << di))) { r = di>=26?rb_load_at(&j->fs,drive,NULL,1,&bins[di]):rb_peek(&j->fs, drive, &bins[di]); if (r) break; loaded |= UINT64_C(1) << di; }
        const struct rb_item *item = NULL;
        for (unsigned k = 0; k < bins[di].count; k++) if (!compare(bins[di].items[k].stored, fm_basename(j->sources[i]))) item = &bins[di].items[k];
        char posix[FM_PATH], parent[FM_PATH];
        if (!item || !item->original[0] || fm_posix_path(posix, item->original) || !posix[0] || fm_parent(parent, posix)) { rb_refuse(j, i, RB_REFUSE_UNKNOWN); continue; }
        b->item[i]=*item;
        r = rb_mkdir_p(&j->fs, parent);
        if (r) break;
        b->target[i] = strdup(posix);
        if (!b->target[i]) { r = -ENOMEM; break; }
        if (first) { snprintf(j->destination, sizeof(j->destination), "%s", parent); first = 0; }
    }
    for (unsigned d = 0; d < 52; d++) rb_bin_free(&bins[d]);
    free(bins);
    return r;
}
__attribute__((noinline)) static int rb_begin_export(struct fm_job *j)
{
    struct rb_bin *bins=calloc(52,sizeof(*bins));
    if (!bins) return -ENOMEM;
    uint64_t loaded=0; int r=0;
    for (unsigned i=0;i<j->count && !r;i++) {
        if (!rb_stored_path(j->sources[i])) continue;
        char drive=fm_drive_letter(j->sources[i]); int di=rb_letter(drive);
        if (di<0) { r=-EINVAL; break; }
        if(rb_source_legacy(j->sources[i])) di+=26;
        if (!(loaded & (UINT64_C(1)<<di))) {
            r=di>=26?rb_load_at(&j->fs,drive,NULL,1,&bins[di]):rb_peek(&j->fs,drive,&bins[di]);
            if (r) break;
            loaded|=UINT64_C(1)<<di;
        }
        const struct rb_item *item=NULL;
        for (unsigned k=0;k<bins[di].count;k++)
            if (!compare(bins[di].items[k].stored,fm_basename(j->sources[i]))) item=&bins[di].items[k];
        if (!item) { r=-ENOENT; break; }
        j->bin->item[i]=*item;
        char target[FM_PATH];
        r=fm_join(target,j->destination,rb_item_leaf(item));
        if (!r) { j->bin->target[i]=strdup(target); if (!j->bin->target[i]) r=-ENOMEM; }
    }
    for (unsigned i=0;i<52;i++) rb_bin_free(&bins[i]);
    free(bins); return r;
}
/* Recycle preparation and index publication share transfer Retry/Cancel.
 * The adapter retries the refused VFS boundary, preserving reserved names,
 * descriptors, completed siblings and partial write offsets. */
struct rb_retry { struct fm_job *job; struct fm_vfs fs; };
static int rb_retry_stat_path(void *ctx,const char *path,struct fm_meta *meta)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.stat_path(r->fs.ctx,path,meta); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_mkdir(void *ctx,const char *path)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.mkdir(r->fs.ctx,path); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_rename(void *ctx,const char *from,const char *to)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.rename(r->fs.ctx,from,to); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_unlink(void *ctx,const char *path)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.unlink(r->fs.ctx,path); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_rmdir(void *ctx,const char *path)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.rmdir(r->fs.ctx,path); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_open(void *ctx,const char *path,int mode)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.open(r->fs.ctx,path,mode); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_read(void *ctx,int fd,void *data,unsigned bytes)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.read(r->fs.ctx,fd,data,bytes); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_write(void *ctx,int fd,const void *data,unsigned bytes)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.write(r->fs.ctx,fd,data,bytes); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_sync(void *ctx,int fd)
{ struct rb_retry *r=ctx; int e; do { e=r->fs.sync(r->fs.ctx,fd); } while (e<0 && job_retry(r->job,e)); return e; }
static int rb_retry_close(void *ctx,int fd)
{ struct rb_retry *r=ctx; return r->fs.close(r->fs.ctx,fd); }
/* fx-sshchk round 6: the bin folder's attributes (rb_mark_system); best effort, never retried. */
static int rb_retry_metadata(void *ctx,const char *path,const struct fm_meta *meta)
{ struct rb_retry *r=ctx; return r->fs.metadata ? r->fs.metadata(r->fs.ctx,path,meta) : -ENOSYS; }
static int rb_retry_list(void *ctx,const char *path,unsigned flags,fm_emit emit,void *arg)
{
    struct rb_retry *r=ctx; int e; struct listing names;
    do {
        memset(&names,0,sizeof(names));
        e=r->fs.list(r->fs.ctx,path,flags,collect,&names);
        if (e) { fm_entries_free(names.entries); names.entries=NULL; }
    } while (e && job_retry(r->job,e));
    if (!e) for (unsigned i=0;i<names.count && !e;i++) e=emit(names.entries[i].name,&names.entries[i].meta,arg);
    fm_entries_free(names.entries); return e;
}
static struct fm_vfs rb_retry_fs(struct rb_retry *r)
{
    return (struct fm_vfs){.ctx=r,.list=rb_retry_list,.stat_path=rb_retry_stat_path,
        .mkdir=rb_retry_mkdir,.rename=rb_retry_rename,.unlink=rb_retry_unlink,.rmdir=rb_retry_rmdir,
        .open=rb_retry_open,.read=rb_retry_read,.write=rb_retry_write,.sync=rb_retry_sync,.close=rb_retry_close,
        .metadata=r->fs.metadata ? rb_retry_metadata : NULL};
}
static int rb_job_begin_once(struct fm_job *);
__attribute__((noinline)) static int rb_job_begin(struct fm_job *j)
{
    struct rb_retry retry={j,j->fs}; j->fs=rb_retry_fs(&retry);
    int e=rb_job_begin_once(j); j->fs=retry.fs; return e;
}
__attribute__((noinline)) static int rb_job_begin_once(struct fm_job *j)
{
    struct rb_job *b = j->bin;
    if (b->begun) return 0;
    b->begun = 1; b->now = rb_now();
    if (b->mode == RB_RESTORE) return rb_begin_restore(j);
    if (b->mode == RB_EXPORT) return rb_begin_export(j);
    if (b->mode != RB_RECYCLE) return 0;
    uint64_t seen = 0;
    for (unsigned i = 0; i < j->count; i++) {
        if (!b->recycle[i]) continue;
        char drive = fm_drive_letter(j->sources[i]); int di = rb_letter(drive);
        if (di < 0 || (seen & (1u << di))) continue;
        seen |= 1u << di;
        struct rb_bin bin; int r = rb_open(&j->fs, drive, 1, &bin);
        if (r) return r;
        uint64_t budget = rb_limit(&b->policy, drive);
        if (!budget) { rb_close(&j->fs, &bin, 0); return -EIO; }
        b->limit_drive = rb_upper(drive); b->limit_percent = rb_policy_percent(&b->policy, drive); b->limit_bytes = budget;
        for (unsigned k = i; k < j->count; k++) {
            if (!b->recycle[k] || fm_drive_letter(j->sources[k]) != drive) continue;
            char display[FM_PATH];
            if (fm_display_path(display, j->sources[k]) || strlen(display) >= RB_PATH) { rb_refuse(j, k, RB_REFUSE_LONG); continue; }
            uint64_t size = j->totals[k].bytes;
            if (size > budget) { rb_refuse(j, k, RB_REFUSE_LARGE); continue; }
            struct rb_item *item = &b->item[k];
            item->drive = rb_upper(drive); item->index = bin.next++; item->size = size; item->deleted = b->now;
            item->deleted_filetime = rb_filetime(item->deleted);
            item->directory = 0; memcpy(item->original, display, strlen(display) + 1);   /* shorter than RB_PATH: checked above */
            rb_stored_name(drive, item->index, display, item->stored);
            char target[FM_PATH];
            if (rb_join(target, bin.dir, item->stored)) { rb_close(&j->fs, &bin, 0); return -ENAMETOOLONG; }
            b->target[k] = strdup(target);
            if (!b->target[k]) { rb_close(&j->fs, &bin, 0); return -ENOMEM; }
        }
        bin.dirty = 1;                                           /* the reserved record numbers */
        r = rb_close(&j->fs, &bin, 1);
        if (r) return r;
    }
    return 0;
}
static int rb_oldest(const struct rb_bin *b, const uint8_t *keep)
{
    int best = -1;
    for (unsigned i = 0; i < b->count; i++) {
        if (keep[i]) continue;
        if (best < 0 || b->items[i].deleted_filetime < b->items[best].deleted_filetime ||
            (b->items[i].deleted_filetime == b->items[best].deleted_filetime && b->items[i].index < b->items[best].index)) best = (int)i;
    }
    return best;
}
/* Removes stored items from disk for good: an ordinary job, run here. */
static int rb_destroy_stored(const struct fm_vfs *fs, char **paths, unsigned count)
{
    if (!count) return 0;
    struct fm_job *sub = calloc(1, sizeof(*sub));
    if (!sub) return -ENOMEM;
    int e=fm_job_start(sub, fs, FM_DELETE, paths, count, NULL);
    if (!e) {
        for (unsigned i = 0; i < 50000000u && sub->state == FM_RUNNING; i++) fm_job_step(sub);
        if (sub->state!=FM_DONE) e=sub->error ? -sub->error : -EIO;
    }
    fm_job_destroy(sub); free(sub); return e;
}
static void rb_rollback(struct fm_job *j,char drive)
{
    struct rb_job *b=j->bin;
    for (unsigned k=0;k<j->count;k++) {
        if (!b->done[k] || !b->recycle[k] || fm_drive_letter(j->sources[k])!=drive) continue;
        struct fm_meta m; int e=j->fs.stat_path(j->fs.ctx,j->sources[k],&m);
        if (e==-ENOENT) e=j->fs.rename(j->fs.ctx,b->target[k],j->sources[k]);
        else if (!e) e=-EEXIST;
        if (e && !j->cleanup_error) j->cleanup_error=-e;
    }
}
static void rb_job_finish_once(struct fm_job *);
__attribute__((noinline)) static void rb_job_finish(struct fm_job *j)
{
    struct rb_retry retry={j,j->fs}; j->fs=rb_retry_fs(&retry);
    rb_job_finish_once(j); j->fs=retry.fs;
}
__attribute__((noinline)) static void rb_job_finish_once(struct fm_job *j)
{
    struct rb_job *b = j->bin;
    if (b->finished) return;
    b->finished = 1;
    if (!b->begun) return;
    if (b->mode==RB_EXPORT && j->kind==FM_COPY) return;
    uint64_t seen = 0;
    for (unsigned i = 0; i < j->count; i++) {
        if (b->mode==RB_EXPORT && !rb_stored_path(j->sources[i])) continue;
        char drive = fm_drive_letter(j->sources[i]); int di = rb_letter(drive);
        if(di>=0 && rb_source_legacy(j->sources[i])) di+=26;
        if (di < 0 || (seen & (UINT64_C(1) << di)) || !b->done[i] || (b->mode == RB_RECYCLE && !b->recycle[i])) continue;
        if (b->mode!=RB_RECYCLE) {
            struct fm_meta source;
            if (j->fs.stat_path(j->fs.ctx,j->sources[i],&source)!=-ENOENT) continue;
        }
        seen |= UINT64_C(1) << di;
        struct rb_bin bin;
        char dir[RB_DIRLEN];
        int opened=di>=26?rb_legacy_dir(drive,dir):rb_dir(drive,dir);
        if(!opened) opened=rb_open_at(&j->fs,drive,1,dir,di>=26,&bin);
        if (opened) {
            j->error=-opened; j->state=FM_FAILED; j->undo_error=opened;
            if (b->mode==RB_RECYCLE) rb_rollback(j,drive);
            continue;
        }
        if (b->mode == RB_RECYCLE) {
            uint64_t limit = rb_limit(&b->policy, drive);
            if (!limit) {
                /* No quota is known. Preserve the previous journal and all
                 * old contents, and return this job's moved sources. */
                j->error = EIO; j->state = FM_FAILED; j->undo_error = -EIO;
                rb_rollback(j, drive);
                bin.dirty = 0;
                rb_close(&j->fs, &bin, 0);
                continue;
            }
            uint8_t *keep = NULL; char **gone = NULL; unsigned ngone = 0; int ok = 1;
            for (unsigned k = i; k < j->count; k++) {
                if (fm_drive_letter(j->sources[k]) != drive || !b->done[k] || !b->recycle[k]) continue;
                b->item[k].modified = b->now;
                /* The load adopted this job's own finished item as an orphan (its record was not written yet). */
                int replaced = 0;
                for (unsigned x = 0; x < bin.count && !replaced; x++)
                    if (!bin.items[x].original[0] && !compare(bin.items[x].stored, b->item[k].stored)) { bin.items[x] = b->item[k]; replaced = 1; }
                if (!replaced && rb_add(&bin, &b->item[k])) { ok = 0; break; }
            }
            if (ok) {
                keep = calloc(bin.count ? bin.count : 1, 1);
                gone = calloc(bin.count ? bin.count : 1, sizeof(*gone));
            }
            if (keep && gone) {
                uint64_t total = 0;
                for (unsigned k = 0; k < bin.count; k++) total += bin.items[k].size;
                while (total > limit) {
                    int victim = rb_oldest(&bin, keep);
                    if (victim < 0) break;
                    char path[FM_PATH];
                    if (!rb_join(path, bin.dir, bin.items[victim].stored)) {
                        if (j->record_undo) undo_forget(j,path);
                        gone[ngone] = strdup(path);
                        if (gone[ngone]) ngone++; else { ok = 0; break; }
                    }
                    total -= bin.items[victim].size < total ? bin.items[victim].size : total;
                    keep[victim] = 1;                              /* handled; remove from the list below */
                    bin.items[victim].original[0] = 0; bin.items[victim].stored[0] = 0;
                }
                /* Drop the purged records (original cleared) from the in-memory list. */
                unsigned out = 0;
                for (unsigned k = 0; k < bin.count; k++) if (bin.items[k].stored[0] || bin.items[k].original[0]) bin.items[out++] = bin.items[k];
                bin.count = out;
            }
            bin.dirty = 1;
            int saved = ok && keep && gone ? rb_save(&j->fs, &bin) : -ENOMEM;
            if (saved) {
                j->error = -saved; j->state = FM_FAILED; j->undo_error = saved;
                /* No victim has been removed. Return newly moved objects to
                 * their originals; never overwrite a conflicting original. */
                rb_rollback(j,drive);
            } else {
                int purged=rb_destroy_stored(&j->fs, gone, ngone);
                if (purged) { j->error=-purged; j->state=FM_FAILED; j->undo_error=purged; }
            }
            bin.dirty=0; /* already published, or deliberately rolled back */
            rb_close(&j->fs, &bin, 0);
            for (unsigned k = 0; gone && k < ngone; k++) free(gone[k]);
            free(gone); free(keep);
        } else {
            /* PURGE, RESTORE and EXPORT: only items which actually left.
             * A cross-volume move may publish a copy but keep its original. */
            for (unsigned k = i; k < j->count; k++) {
                if (fm_drive_letter(j->sources[k]) != drive || !b->done[k] ||
                    rb_source_legacy(j->sources[k])!=(di>=26)) continue;
                if (b->mode==RB_EXPORT && !rb_stored_path(j->sources[k])) continue;
                struct fm_meta source;
                if (j->fs.stat_path(j->fs.ctx,j->sources[k],&source)!=-ENOENT) continue;
                for (unsigned x = 0; x < bin.count; x++) if (!compare(bin.items[x].stored, fm_basename(j->sources[k]))) {
                    memmove(&bin.items[x], &bin.items[x + 1], (bin.count - x - 1) * sizeof(bin.items[0])); bin.count--; break;
                }
            }
            bin.dirty = 1;
            int saved=rb_close(&j->fs, &bin, 1);
            if (saved) { j->error=-saved; j->state=FM_FAILED; j->undo_error=saved; }
        }
    }
}
