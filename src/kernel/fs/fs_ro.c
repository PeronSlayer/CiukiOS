/* Host VFS read-only name views; no filesystem-private cache.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/fs_ro.h>
struct ro_page { struct ro_page *next; unsigned count; struct fs_ro_node nodes[4]; };
struct fs_ro_view { struct fs_ro_view *next; struct ro_page *pages; uint64_t directory; unsigned count; };
_Static_assert(sizeof(struct ro_page) <= 4096, "RO view page");
static struct fs_ro_node *at(struct fs_ro_view *v, unsigned i)
{
    for (struct ro_page *p = v->pages; p; p = p->next) {
        if (i < p->count) return &p->nodes[i];
        i -= p->count;
    }
    return 0;
}
static void view_free(struct fs_ro_view *v)
{
    while (v->pages) { fs_service(); struct ro_page *p = v->pages; v->pages = p->next; fs_page_free(p); }
    fs_free(v);
}
int fs_ro_mount(struct fs_ro_volume *v, const struct fs_ro_ops *ops, struct block_cache *c,
                struct blkdev *d, uint64_t start, uint64_t sectors)
{
    if (!v || !ops || !ops->probe || !ops->mount || !ops->unmount || !ops->root || !ops->lookup ||
        !ops->readdir || !ops->read || !ops->metadata || !ops->generation || !c || !d || !sectors || start >= d->capacity || sectors > d->capacity - start) return -FS_EINVAL;
    memset(v, 0, sizeof(*v)); v->ops = ops; v->cache = c; v->dev = d; v->start = start; v->sectors = sectors;
    uint32_t gen = ops->generation(v);
    int e = gen==UINT32_MAX ? -FS_EIO : ops->probe(c, d, start);
    if (!e) e = ops->mount(v);
    if (!e && gen != ops->generation(v)) e = -FS_EIO;
    if (e) { ops->unmount(v); return e; }
    v->mount_generation = gen; v->mounted = true; return 0;
}
void fs_ro_unmount(struct fs_ro_volume *v)
{
    while (v->views) { struct fs_ro_view *p = v->views; v->views = p->next; view_free(p); }
    v->view_count = 0;
    if (v->ops) v->ops->unmount(v);
    cache_invalidate(v->cache, v->dev, true); v->mounted = false;
}
int fs_ro_check(struct fs_ro_volume *v)
{
    return v && v->mounted && !v->dev->quarantined &&
        v->ops->generation(v) == v->mount_generation ? 0 : -FS_EIO;
}
/* Build a collision-checked complete directory before publishing any alias.
 * Names accepted by path_validate_name are UCS-2/UTF-8, case preserving.
 * Valid supplied DOS aliases are preserved. Generated tails reserve every
 * long name and supplied alias, including entries enumerated later. */
static bool conflict(struct fs_ro_view *v, const char *name, unsigned self)
{
    for (unsigned i = 0; i < v->count; i++) if (i != self) {
        /* Four UTF-8 comparisons/page walks: <= 1 ms at 250 us each. */
        if (!(i&3)) { fs_service(); if (fs_request_check()) return true; }
        struct fs_ro_node *n = at(v, i);
        if (path_equal(name, n->name) || (n->alias[0] && path_equal(name, n->alias))) return true;
    }
    return false;
}
static uint16_t upper437(uint16_t ch) {
    uint16_t upper=path_upper(ch);
    return path_cp437(upper)>=0 ? upper : path_cp437(ch)>=0 ? ch : '_';
}
static bool short_character(uint16_t ch) {
    if (ch<33 || ch==127 || path_cp437(ch)<0) return false;
    const char *bad="\"*+,/:;<=>?[\\]|";
    for (;*bad;bad++) if (ch==(uint8_t)*bad) return false;
    return true;
}
bool fs_ro_short_name(const char *s,char out[40]) {
    uint16_t units[12]; unsigned a=0,b=0,n=0; bool dot=false;
    while (*s) {
        uint16_t ch; if (path_decode(&s,&ch) || path_cp437(ch)<0) return false;
        ch=upper437(ch);
        if (ch=='.') { if (dot || !a) return false; dot=true; }
        else {
            if (!short_character(ch)) return false;
            if (dot) { if (++b>3) return false; } else if (++a>8) return false;
        }
        if (n==12) return false; units[n++]=ch;
    }
    return a && (!dot || b) && !path_from_ucs2(units,n,out,40);
}
static int byte_order(const struct fs_ro_node *a,const struct fs_ro_node *b) {
    const uint8_t *x=(const uint8_t *)a->name,*y=(const uint8_t *)b->name;
    while (*x && *x==*y) { x++; y++; }
    if (*x!=*y) return *x<*y ? -1 : 1;
    return a->id<b->id ? -1 : a->id>b->id;
}
static int sort_view(struct fs_ro_view *v) {
    /* Once per directory generation, before aliases are assigned. */
    for (unsigned i=1;i<v->count;i++) {
        fs_service(); int e=fs_request_check(); if (e) return e;
        struct fs_ro_node node=*at(v,i); unsigned j=i;
        while (j && byte_order(&node,at(v,j-1))<0) {
            if (!(j&1)) { fs_service(); if ((e=fs_request_check())) return e; }
            *at(v,j)=*at(v,j-1); j--;
        }
        *at(v,j)=node;
    }
    return 0;
}

static bool v_ops_advisory(const struct fs_ro_volume *vol) { return vol->ops->flags & FS_RO_ALIAS_ADVISORY; }
static int view(struct fs_ro_volume *vol, uint64_t dir, struct fs_ro_view **out)
{
    int e = fs_ro_check(vol); if (e) return e;
    for (struct fs_ro_view *v = vol->views; v; v = v->next) if (v->directory == dir) { *out = v; return 0; }
    if (vol->view_count == FS_RO_VIEWS) return -FS_ENOSPC;
    struct fs_ro_view *v = fs_alloc(sizeof(*v)); if (!v) return -FS_ENOMEM;
    memset(v, 0, sizeof(*v)); v->directory = dir;
    struct fs_ro_cursor cursor = { {0} }; struct ro_page **tail = &v->pages;
    for (;;) {
        fs_service(); if ((e=fs_request_check())) break;
        struct fs_ro_node n;
        struct fs_ro_cursor before = cursor;
        e = vol->ops->readdir(vol, dir, &cursor, &n);
        if (e == -FS_ENOENT) { e = 0; break; }
        if (e) break;
        if (!memcmp(&cursor, &before, sizeof(cursor))) { e = -FS_EIO; break; }
        uint16_t units[256]; unsigned length;
        if ((e = path_validate_name(n.name, units, &length))) break;
        if (v->count == FS_RO_ENTRIES) { e = -FS_ENOSPC; break; }
        for (unsigned i = 0; i < v->count; i++) {
            if (!(i&3)) fs_service();
            if (path_equal(n.name, at(v, i)->name)) { e = -FS_EIO; break; }
        }
        if (e) break;
        if (!*tail || (*tail)->count == 4) {
            if (*tail) tail = &(*tail)->next;
            *tail = fs_page_alloc(); if (!*tail) { e = -FS_ENOMEM; break; }
        }
        (*tail)->nodes[(*tail)->count++] = n; v->count++;
    }
    if (!e) e=sort_view(v);
    for (unsigned i = 0; !e && i < v->count; i++) {
        fs_service(); if ((e=fs_request_check())) break;
        struct fs_ro_node *n = at(v, i); char alias[40];
        if (n->alias[0]) {
            if (!fs_ro_short_name(n->alias, alias) || conflict(v, alias, i)) {
                if (v_ops_advisory(vol) && !(e = fs_request_check())) { n->alias[0] = 0; continue; }
                if (!e) e = -FS_EIO;
                break;
            }
            memcpy(n->alias, alias, strlen(alias) + 1);
        }
    }
    for (unsigned i = 0; !e && i < v->count; i++) {
        fs_service(); if ((e=fs_request_check())) break;
        struct fs_ro_node *n = at(v, i); if (n->alias[0]) continue;
        if (fs_ro_short_name(n->name, n->alias) && !conflict(v, n->alias, i)) continue;
        n->alias[0] = 0;
        const char *text=n->name,*dot=0;
        for (const char *p=text;*p;p++) if (*p=='.') dot=p;
        uint16_t base[8],ext[3]; unsigned nb=0,ne=0;
        while (*text && text!=dot) {
            uint16_t ch; path_decode(&text,&ch); ch=upper437(ch);
            if (ch==' ' || ch=='.') continue;
            if (nb<8) base[nb++]=short_character(ch) ? ch : '_';
        }
        if (!nb) base[nb++]='_';
        text=dot ? dot+1 : "";
        while (*text && ne<3) {
            uint16_t ch; path_decode(&text,&ch); ch=upper437(ch);
            ext[ne++]=short_character(ch) ? ch : '_';
        }
        for (unsigned serial=1;serial<=999999;serial++) {
            fs_service(); if ((e=fs_request_check())) break;
            uint16_t result[12]; char digits[6]; unsigned nd=0,x=serial;
            do { digits[nd++]=(char)('0'+x%10); x/=10; } while (x);
            unsigned keep=nb<7-nd ? nb : 7-nd,used=0;
            for (unsigned k=0;k<keep;k++) result[used++]=base[k];
            result[used++]='~'; while (nd) result[used++]=(uint8_t)digits[--nd];
            if (ne) { result[used++]='.'; for (unsigned k=0;k<ne;k++) result[used++]=ext[k]; }
            if (path_from_ucs2(result,used,n->alias,sizeof(n->alias))) { e=-FS_EILSEQ; break; }
            if (!conflict(v,n->alias,i)) break;
            n->alias[0]=0;
        }
        if (!n->alias[0]) e = -FS_ENOSPC;
    }
    if (!e) e = fs_ro_check(vol);
    if (e) { view_free(v); return e; }
    v->next = vol->views; vol->views = v; vol->view_count++; *out = v; return 0;
}
static void parent_note(struct fs_ro_volume *, uint64_t, uint64_t);
int fs_ro_lookup(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out)
{
    if (!name || !out) return -FS_EINVAL;
    if (v && v->ops && (v->ops->flags & FS_RO_STREAM_SYNTAX)) {
        for (const char *p = name; *p; p++) if (*p == ':') return -FS_EOPNOTSUPP;
    }
    struct fs_ro_view *names; int e = view(v, dir, &names); if (e) return e;
    struct fs_ro_node *hit = 0;
    for (unsigned i = 0; i < names->count && !hit; i++) {
        if (!(i&3)) { fs_service(); if ((e=fs_request_check())) return e; }
        struct fs_ro_node *n = at(names, i);
        if (path_equal(name, n->name) || path_equal(name, n->alias)) hit = n;
    }
    if (!hit && (v->ops->flags & FS_RO_DRIVER_COLLATION)) {
        /* The volume's own folding (NTFS $UpCase) may equate names the VFS
         * does not. The driver answers with an id; the view entry carries
         * the names, alias and status. Valid only while the media is live. */
        struct fs_ro_node found;
        e = v->ops->lookup(v, dir, name, &found);
        if (e) return e;
        for (unsigned i = 0; i < names->count && !hit; i++) {
            if (!(i&3)) { fs_service(); if ((e=fs_request_check())) return e; }
            if (at(names, i)->id == found.id) hit = at(names, i);
        }
        if (!hit) return -FS_ENOENT;
    }
    if (!hit) return -FS_ENOENT;
    if (hit->status) return hit->status;
    if (v->changed) parent_note(v, hit->id, dir); /* fx-gap61 w32r4 */
    *out = *hit; return 0;
}
int fs_ro_next(struct fs_ro_volume *v, uint64_t dir, uint32_t *cursor, struct fs_ro_node *out)
{
    struct fs_ro_view *names; int e = view(v, dir, &names); if (e) return e;
    if (*cursor >= names->count) return -FS_ENOENT;
    *out = *at(names, (*cursor)++); return 0;
}
int fs_ro_read(struct fs_ro_volume *v, uint64_t id, uint64_t pos, void *buf, size_t n, size_t *done)
{
    if (!done || (n && !buf)) return -FS_EINVAL;
    *done = 0; int e = fs_ro_check(v);
    if (!e) e = v->ops->read(v, id, pos, buf, n, done);
    if (!e) e = fs_ro_check(v);
    if (e) *done = 0;
    return e;
}

/* ---- fx-bc-ntfsw: mutations ------------------------------------------
 * Name changes drop every view of the volume (rebuilt on the next lookup,
 * so generated aliases are recomputed); data changes patch the size and
 * times of the entries naming the id in place. */
static void views_drop(struct fs_ro_volume *v)
{
    while (v->views) { struct fs_ro_view *p = v->views; v->views = p->next; view_free(p); }
    v->view_count = 0;
}
static void views_patch(struct fs_ro_volume *v, uint64_t id)
{
    struct fs_ro_node fresh;
    if (v->ops->metadata(v, id, &fresh)) { views_drop(v); return; }
    for (struct fs_ro_view *w = v->views; w; w = w->next)
        for (unsigned i = 0; i < w->count; i++) {
            struct fs_ro_node *n = at(w, i);
            if (n->id != id) continue;
            n->size = fresh.size; n->write_time = fresh.write_time; n->access_time = fresh.access_time;
            n->create_time = fresh.create_time;
            n->attr = (uint8_t)((n->attr & FS_RO_DIRECTORY) | (fresh.attr & ~FS_RO_DIRECTORY));
        }
}
/* fx-gap61 w32r4: change events (fs_ro.h). Only cached views are read: no I/O. */
static void report(struct fs_ro_volume *v, const struct fs_ro_change *c)
{
    if (v->changed && c->classes) v->changed(v->changed_ctx, v, c);
}
/* The cached view entry `name` of directory dir (before a remove/rename). */
static bool view_entry(struct fs_ro_volume *v, uint64_t dir, const char *name, struct fs_ro_node *out)
{
    for (struct fs_ro_view *w = v->views; w; w = w->next) {
        if (w->directory != dir) continue;
        for (unsigned i = 0; i < w->count; i++) {
            struct fs_ro_node *n = at(w, i);
            if (path_equal(name, n->name) || (n->alias[0] && path_equal(name, n->alias))) { *out = *n; return true; }
        }
    }
    return false;
}
static void parent_note(struct fs_ro_volume *v, uint64_t id, uint64_t dir)
{
    for (unsigned i = 0; i < FS_RO_PARENT_CACHE; i++)
        if (v->parent_cache[i].id == id && v->parent_cache[i].dir == dir) return;
    unsigned i = v->parent_next++ % FS_RO_PARENT_CACHE;
    v->parent_cache[i].id = id; v->parent_cache[i].dir = dir;
}
/* A known entry left dir (remove: to_dir 0; rename: to_dir); an unknown one clears every pair. */
static void parent_moved(struct fs_ro_volume *v, bool known, uint64_t id, uint64_t dir, uint64_t to_dir)
{
    for (unsigned i = 0; i < FS_RO_PARENT_CACHE; i++) {
        if (!known) { v->parent_cache[i].id = v->parent_cache[i].dir = 0; continue; }
        if (v->parent_cache[i].id != id || v->parent_cache[i].dir != dir) continue;
        if (to_dir) v->parent_cache[i].dir = to_dir; else v->parent_cache[i].id = v->parent_cache[i].dir = 0;
    }
}
struct ro_parents { uint64_t dir[FS_RO_CHANGE_PARENTS]; unsigned count; bool anywhere; };
static void parent_add(struct ro_parents *p, uint64_t dir)
{
    for (unsigned k = 0; k < p->count; k++) if (p->dir[k] == dir) return;
    if (p->count == FS_RO_CHANGE_PARENTS) p->anywhere = true; else p->dir[p->count++] = dir;
}
/* Directories whose cached views list id (taken before views_patch can drop them). */
static void parents(struct fs_ro_volume *v, uint64_t id, struct ro_parents *p)
{
    p->count = 0; p->anywhere = false;
    if (!v->changed) return;
    for (struct fs_ro_view *w = v->views; w && !p->anywhere; w = w->next) {
        bool listed = false;
        for (unsigned i = 0; i < w->count && !listed; i++) listed = at(w, i)->id == id;
        if (listed) parent_add(p, w->directory);
    }
    for (unsigned i = 0; i < FS_RO_PARENT_CACHE; i++)
        if (id && v->parent_cache[i].id == id) parent_add(p, v->parent_cache[i].dir);
    if (!p->count) p->anywhere = true;
}
static void report_data(struct fs_ro_volume *v, const struct ro_parents *p, uint64_t id, uint32_t classes)
{
    struct fs_ro_change c = {.id = id, .classes = classes, .kind = FS_RO_CHANGE_DATA, .anywhere = p->anywhere};
    if (p->anywhere) { report(v, &c); return; }
    for (unsigned k = 0; k < p->count; k++) { c.dir = c.to_dir = p->dir[k]; report(v, &c); }
}
int fs_ro_writable(struct fs_ro_volume *v)
{
    int e = fs_ro_check(v); if (e) return e;
    return v->writable && v->ops->write ? 0 : -FS_EROFS;
}
int fs_ro_create(struct fs_ro_volume *v, uint64_t dir, const char *name, uint8_t attr, bool directory, struct fs_ro_node *out)
{
    uint16_t units[256]; unsigned length;
    int e = fs_ro_writable(v); if (e) return e;
    if (!name || !out) return -FS_EINVAL;
    if ((e = path_validate_name(name, units, &length))) return e;
    if (v->ops->flags & FS_RO_STREAM_SYNTAX) for (const char *p = name; *p; p++) if (*p == ':') return -FS_EOPNOTSUPP;
    views_drop(v);
    e = v->ops->write->create(v, dir, name, attr, directory, out);
    if (!e) parent_note(v, out->id, dir);
    if (!e) report(v, &(struct fs_ro_change){.dir = dir, .to_dir = dir, .id = out->id, .kind = FS_RO_CHANGE_CREATE,
        .classes = directory ? FS_RO_CHANGE_DIR_NAME : FS_RO_CHANGE_FILE_NAME, .directory = directory, .known = true});
    if (!e) e = fs_ro_check(v);
    return e;
}
int fs_ro_write(struct fs_ro_volume *v, uint64_t id, uint64_t pos, const void *buf, size_t n, size_t *done)
{
    if (!done || (n && !buf)) return -FS_EINVAL;
    *done = 0; int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->write(v, id, pos, buf, n, done);
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e || *done) report_data(v, &p, id, FS_RO_CHANGE_SIZE | FS_RO_CHANGE_LAST_WRITE);
    if (!e) e = fs_ro_check(v);
    return e;
}
int fs_ro_resize(struct fs_ro_volume *v, uint64_t id, uint64_t size)
{
    int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->resize(v, id, size);
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e) report_data(v, &p, id, FS_RO_CHANGE_SIZE | FS_RO_CHANGE_LAST_WRITE);
    return e ? e : fs_ro_check(v);
}
int fs_ro_remove(struct fs_ro_volume *v, uint64_t dir, const char *name)
{
    int e = fs_ro_writable(v); if (e) return e;
    if (!name) return -FS_EINVAL;
    struct fs_ro_node old; bool known = v->changed && view_entry(v, dir, name, &old);
    views_drop(v);
    e = v->ops->write->remove(v, dir, name);
    if (!e) parent_moved(v, known, known ? old.id : 0, dir, 0);
    if (!e) {
        bool directory = known && (old.attr & FS_RO_DIRECTORY);
        report(v, &(struct fs_ro_change){.dir = dir, .to_dir = dir, .id = known ? old.id : 0, .kind = FS_RO_CHANGE_REMOVE,
            .classes = !known ? FS_RO_CHANGE_FILE_NAME | FS_RO_CHANGE_DIR_NAME : directory ? FS_RO_CHANGE_DIR_NAME : FS_RO_CHANGE_FILE_NAME,
            .directory = directory, .known = known});
    }
    return e ? e : fs_ro_check(v);
}
int fs_ro_rename(struct fs_ro_volume *v, uint64_t from_dir, const char *from, uint64_t to_dir, const char *to)
{
    uint16_t units[256]; unsigned length;
    int e = fs_ro_writable(v); if (e) return e;
    if (!from || !to) return -FS_EINVAL;
    if ((e = path_validate_name(to, units, &length))) return e;
    struct fs_ro_node old; bool known = v->changed && view_entry(v, from_dir, from, &old);
    views_drop(v);
    e = v->ops->write->rename(v, from_dir, from, to_dir, to);
    if (!e) parent_moved(v, known, known ? old.id : 0, from_dir, to_dir);
    if (!e) {
        bool directory = known && (old.attr & FS_RO_DIRECTORY);
        report(v, &(struct fs_ro_change){.dir = from_dir, .to_dir = to_dir, .id = known ? old.id : 0, .kind = FS_RO_CHANGE_RENAME,
            .classes = !known ? FS_RO_CHANGE_FILE_NAME | FS_RO_CHANGE_DIR_NAME : directory ? FS_RO_CHANGE_DIR_NAME : FS_RO_CHANGE_FILE_NAME,
            .directory = directory, .known = known});
    }
    return e ? e : fs_ro_check(v);
}
int fs_ro_set_attr(struct fs_ro_volume *v, uint64_t id, uint8_t attr)
{
    int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->set_attr(v, id, attr);
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e) report_data(v, &p, id, FS_RO_CHANGE_ATTRIBUTES);
    return e ? e : fs_ro_check(v);
}
int fs_ro_set_times(struct fs_ro_volume *v, uint64_t id, uint64_t create, uint64_t access, uint64_t write)
{
    int e = fs_ro_writable(v); if (e) return e;
    e = v->ops->write->set_times(v, id, create, access, write);
    struct ro_parents p; parents(v, id, &p);
    views_patch(v, id);
    if (!e) report_data(v, &p, id, (create ? FS_RO_CHANGE_CREATION : 0) | (access ? FS_RO_CHANGE_LAST_ACCESS : 0) |
                                   (write ? FS_RO_CHANGE_LAST_WRITE : 0));
    return e ? e : fs_ro_check(v);
}
int fs_ro_sync(struct fs_ro_volume *v)
{
    int e = fs_ro_check(v); if (e) return e;
    if (!v->writable || !v->ops->write) return 0;
    return v->ops->write->sync(v);
}
int fs_ro_free_space(struct fs_ro_volume *v, uint64_t *bytes, uint32_t *cluster_bytes)
{
    if (!bytes || !cluster_bytes) return -FS_EINVAL;
    int e = fs_ro_check(v); if (e) return e;
    *bytes = 0; *cluster_bytes = v->dev->sector_size;
    if (!v->writable || !v->ops->write) return 0;
    return v->ops->write->free_space(v, bytes, cluster_bytes);
}
int fs_ro_refresh(struct fs_ro_volume *v, uint64_t id, struct fs_ro_node *out)
{
    int e = fs_ro_check(v); if (e) return e;
    return v->ops->metadata(v, id, out);
}
