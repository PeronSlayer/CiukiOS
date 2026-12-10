/* SPDX-License-Identifier: MIT
 * Tango 0.8.90 system icon store reader (CIUKICS1).
 *
 * The store is built by apps/desktop/convert_icons.py from the pinned Tango
 * archive (Public Domain) and installed as /system/icons/tango.cis; its
 * format is documented in assets/icons/README.md. Only the index is kept in
 * memory: each icon is read and decoded on first use (QOI 1.0 chunk stream,
 * https://qoiformat.org/qoi-specification.pdf, or the integer area filter of
 * another stored image) and stays cached for the life of the process.
 * "ciuki" is the identity icon: the approved portrait conversion
 * (/system/assets/ciuki-portrait.xrgb, pinned by convert_portrait.py)
 * reduced with the same area filter. Integer arithmetic only, 32-bit
 * intermediates. After du_icons_async_start, only the icon worker accesses
 * the decoder/store; callers use a bounded immutable-result mailbox. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "deskui.h"
#include "l10n.h"   /* fx-acctpics: the account pictures' display names */
#include "../desktop/worker_role.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include "mailbox.h"
#include <sys/stat.h>
#include <time.h>
#ifdef __linux__ /* The native host's unistd enums follow different _SC values. */
#undef _SC_ARG_MAX
#undef _SC_OPEN_MAX
#undef _SC_PAGESIZE
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#endif
#include <unistd.h>

#ifndef DU_ICON_STORE_PATH
#define DU_ICON_STORE_PATH "/system/icons/tango.cis"
#endif
#ifndef DU_ICON_PORTRAIT_PATH
#define DU_ICON_PORTRAIT_PATH "/system/assets/ciuki-portrait.xrgb"
#endif
#ifndef DU_ICON_STARTUP_PATH
#define DU_ICON_STARTUP_PATH "/system/icons/startup.cia"
#endif

#define HEADER 48u
#define ENTRY 16u
#define NONE 0xffffu
#define INDEX_MAX (1u << 20)        /* names, images and strings */
#define DATA_MAX (64u << 20)
#define PORTRAIT 256u

struct cached { struct du_icon icon; uint32_t pixels[]; };

static const unsigned sizes[4] = {16, 22, 32, 48};
static struct du_icon unavailable;   /* negative cache marker */
static int startup_used;
static struct {
    int state;                      /* 0 not opened, 1 open, -1 unavailable */
    int file;
    uint8_t *index;                 /* store bytes [0, data offset) */
    uint32_t images_off, strings_off, strings_len, data_off, data_len, notice;
    unsigned names, images;
    const struct du_icon **cache;   /* names * 4 */
    const struct du_icon *ciuki[4];
    char store[256], portrait[256];
    struct du_icon_stats stats;
} S;

static void *allocate(size_t bytes, int zero)
{
    void *p = zero ? calloc(1, bytes) : malloc(bytes);
    if (p) {
        S.stats.heap_bytes += (uint32_t)bytes;
        if (S.stats.heap_bytes > S.stats.peak_bytes) S.stats.peak_bytes = S.stats.heap_bytes;
    }
    return p;
}
static void release(void *p, size_t bytes)
{ if (p) { S.stats.heap_bytes -= (uint32_t)bytes; free(p); } }

/* No stdio read-ahead or repeated header read: exactly the requested range.
 * POSIX pread may be short, interrupted, or return EOF before completion. */
static int read_range(int fd, uint32_t off, void *buffer, uint32_t bytes, int portrait)
{
    uint8_t *p = buffer;
    while (bytes) {
        S.stats.read_requests++;
        if (bytes > S.stats.read_max) S.stats.read_max = bytes;
        ssize_t n = pread(fd, p, bytes, (off_t)off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        if (portrait) S.stats.portrait_bytes += (uint64_t)n;
        else S.stats.store_bytes += (uint64_t)n;
        off += (uint32_t)n; p += n; bytes -= (uint32_t)n;
    }
    return 0;
}

static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

static int slot_of(unsigned size)
{
    for (int i = 0; i < 4; i++) if (sizes[i] == size) return i;
    return -1;
}

int du_icon_paths(const char *store, const char *portrait)
{
    if (startup_used || S.state || S.ciuki[0] || S.ciuki[1] || S.ciuki[2] || S.ciuki[3]) return -1;
    if ((store && strlen(store) >= sizeof(S.store)) || (portrait && strlen(portrait) >= sizeof(S.portrait))) return -1;
    if (store) strcpy(S.store, store);
    if (portrait) strcpy(S.portrait, portrait);
    return 0;
}

static int open_store(void)
{
    if (S.state) return S.state > 0 ? 0 : -1;
    S.state = -1;
    int f = open(S.store[0] ? S.store : DU_ICON_STORE_PATH, O_RDONLY | O_CLOEXEC);
    uint8_t h[HEADER];
    if (f < 0) return -1;
    if (read_range(f, 0, h, HEADER, 0) || memcmp(h, "CIUKICS1", 8) || le16(h + 8) != 1 || le16(h + 10) != HEADER ||
        h[16] != 16 || h[17] != 22 || h[18] != 32 || h[19] != 48) goto fail;
    unsigned names = le16(h + 12), images = le16(h + 14);
    uint32_t names_off = le32(h + 20), images_off = le32(h + 24), strings_off = le32(h + 28);
    uint32_t strings_len = le32(h + 32), data_off = le32(h + 36), data_len = le32(h + 40), notice = le32(h + 44);
    if (!names || !images || names >= NONE || images >= NONE || names_off != HEADER ||
        images_off != names_off + ENTRY * names || strings_off != images_off + ENTRY * images ||
        !strings_len || strings_len > INDEX_MAX || data_off > INDEX_MAX || strings_off + strings_len > data_off ||
        data_len > DATA_MAX || notice >= strings_len) goto fail;
    struct stat st;
    if (fstat(f, &st) || st.st_size != (off_t)(data_off + data_len)) goto fail;
    uint8_t *index = allocate(data_off, 0);
    size_t cache_bytes = (size_t)names * 4 * sizeof(*S.cache);
    const struct du_icon **cache = allocate(cache_bytes, 1);
    if (index) memcpy(index, h, HEADER);
    if (!index || !cache || read_range(f, HEADER, index + HEADER, data_off - HEADER, 0) || index[strings_off + strings_len - 1]) {
        release(index, data_off); release(cache, cache_bytes); goto fail;
    }
    /* Every name and context offset must point inside the NUL-terminated pool. */
    for (unsigned i = 0; i < names; i++) {
        const uint8_t *e = index + names_off + ENTRY * i;
        if (le32(e) >= strings_len || le32(e + 4) >= strings_len) { release(index, data_off); release(cache, cache_bytes); goto fail; }
    }
    S.file = f; S.index = index; S.cache = cache; S.names = names; S.images = images;
    S.images_off = images_off; S.strings_off = strings_off; S.strings_len = strings_len;
    S.data_off = data_off; S.data_len = data_len; S.notice = notice;
    S.state = 1;
    return 0;
fail:
    close(f);
    return -1;
}

static const char *string_at(uint32_t off) { return (const char *)S.index + S.strings_off + off; }
static const uint8_t *name_entry(unsigned i) { return S.index + HEADER + ENTRY * i; }
static const uint8_t *image_entry(unsigned i) { return S.index + S.images_off + ENTRY * i; }

/* Binary search of the sorted name table; "context/name" also matches. */
static int find(const char *name)
{
    char bare[96];
    const char *slash = strchr(name, '/'), *key = name;
    size_t context = 0;
    if (slash) {
        context = (size_t)(slash - name);
        if (strlen(slash + 1) >= sizeof(bare)) return -1;
        strcpy(bare, slash + 1); key = bare;
    }
    unsigned lo = 0, hi = S.names;
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        int c = strcmp(key, string_at(le32(name_entry(mid))));
        if (!c) {
            const char *ctx = string_at(le32(name_entry(mid) + 4));
            if (slash && (strlen(ctx) != context || memcmp(ctx, name, context))) return -1;
            return (int)mid;
        }
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return -1;
}

static int qoi(const uint8_t *in, uint32_t len, uint32_t *out, uint32_t count)
{
    uint32_t index[64] = {0}, px = 0xff000000u, p = 0, run = 0;
    for (uint32_t i = 0; i < count; i++) {
        if (run) run--;
        else {
            if (p >= len) return -1;
            unsigned b = in[p++];
            int r = (int)(px >> 16 & 255), g = (int)(px >> 8 & 255), bl = (int)(px & 255), a = (int)(px >> 24);
            if (b == 0xfe) {
                if (len - p < 3) return -1;
                r = in[p]; g = in[p + 1]; bl = in[p + 2]; p += 3;
            } else if (b == 0xff) {
                if (len - p < 4) return -1;
                r = in[p]; g = in[p + 1]; bl = in[p + 2]; a = in[p + 3]; p += 4;
            } else if (b >> 6 == 0) {
                uint32_t q = index[b];
                r = (int)(q >> 16 & 255); g = (int)(q >> 8 & 255); bl = (int)(q & 255); a = (int)(q >> 24);
            } else if (b >> 6 == 1) {
                r = (r + (int)(b >> 4 & 3) - 2) & 255; g = (g + (int)(b >> 2 & 3) - 2) & 255; bl = (bl + (int)(b & 3) - 2) & 255;
            } else if (b >> 6 == 2) {
                if (p >= len) return -1;
                unsigned b2 = in[p++];
                int dg = (int)(b & 63) - 32;
                r = (r + dg + (int)(b2 >> 4) - 8) & 255; g = (g + dg) & 255; bl = (bl + dg + (int)(b2 & 15) - 8) & 255;
            } else run = b & 63;
            px = (uint32_t)a << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)bl;
            index[((unsigned)r * 3 + (unsigned)g * 5 + (unsigned)bl * 7 + (unsigned)a * 11) & 63] = px;
        }
        out[i] = px;
    }
    return p == len && !run ? 0 : -1;
}

/* Integer area filter, src x src -> dst x dst, both at most 256: the overlap-
 * and alpha-weighted average (premultiplied), rounded half up. With 8-bit
 * channels every sum stays below 2^32 (255 * 255 * 256 * 256 + rounding). */
static void area(const uint32_t *src, unsigned s, uint32_t *dst, unsigned d)
{
    uint32_t total = (uint32_t)s * s;
    for (unsigned dy = 0; dy < d; dy++) for (unsigned dx = 0; dx < d; dx++) {
        uint32_t sa = 0, sr = 0, sg = 0, sb = 0;
        unsigned ylo = dy * s, yhi = ylo + s, xlo = dx * s, xhi = xlo + s;
        for (unsigned sy = ylo / d; sy <= (yhi - 1) / d; sy++) {
            unsigned top = sy * d > ylo ? sy * d : ylo, bottom = (sy + 1) * d < yhi ? (sy + 1) * d : yhi;
            for (unsigned sx = xlo / d; sx <= (xhi - 1) / d; sx++) {
                unsigned left = sx * d > xlo ? sx * d : xlo, right = (sx + 1) * d < xhi ? (sx + 1) * d : xhi;
                uint32_t p = src[sy * s + sx], wa = (uint32_t)(right - left) * (bottom - top) * (p >> 24);
                sa += wa; sr += wa * (p >> 16 & 255); sg += wa * (p >> 8 & 255); sb += wa * (p & 255);
            }
        }
        uint32_t a = (sa + total / 2) / total;
        dst[dy * d + dx] = a ? a << 24 | ((sr + sa / 2) / sa) << 16 | ((sg + sa / 2) / sa) << 8 | (sb + sa / 2) / sa : 0;
    }
}

static uint32_t fnv(const uint32_t *px, uint32_t count)
{
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < count; i++) {
        uint8_t bytes[4] = {(uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i], (uint8_t)(px[i] >> 24)};
        for (int k = 0; k < 4; k++) h = (h ^ bytes[k]) * 0x01000193u;
    }
    return h;
}

/* Private, optional decoded working set (system_icons.py). Keep file buffers
 * process-local: no writable surface or cross-client cache is introduced.
 * Explicit test/custom asset paths use only those assets, never this atlas. */
static struct {
    int state, file;                /* 1 directory loaded, -1 failed */
    uint8_t *index;
    unsigned count, index_bytes, pixel_bytes;
    struct { const char *name; struct du_icon icon; uint32_t offset, hash; int checked; } entries[128];
} warm;

static void startup_fail(void)
{
    for (unsigned i=0;i<warm.count;i++) {
        release((void *)warm.entries[i].icon.argb,warm.entries[i].icon.size*warm.entries[i].icon.size*4);
        warm.entries[i].icon.argb=NULL;
    }
    release(warm.index,warm.index_bytes); warm.index=NULL;
    if (warm.file>=0) close(warm.file);
    warm.file=-1; warm.state=-1;
}

static int startup_index(void)
{
    warm.state=-1;
    warm.file=open(DU_ICON_STARTUP_PATH,O_RDONLY|O_CLOEXEC);
    if (warm.file<0) return -1;
    struct stat st;
    uint8_t header[32];
    if (fstat(warm.file,&st) || st.st_size<32 || st.st_size>256*1024 ||
        read_range(warm.file,0,header,sizeof(header),0) || memcmp(header,"CIUKIA01",8) ||
        le32(header+8)!=1 || !le32(header+12) || le32(header+12)>128 ||
        le32(header+16)!=32+80*le32(header+12) || le32(header+20)!=(unsigned)st.st_size ||
        le32(header+16)>(unsigned)st.st_size || le32(header+24) || le32(header+28)) goto fail;
    warm.count=le32(header+12); warm.index_bytes=le32(header+16);
    warm.pixel_bytes=(unsigned)st.st_size-warm.index_bytes;
    warm.index=allocate(warm.index_bytes,0);
    if (!warm.index) goto fail;
    memcpy(warm.index,header,sizeof(header));
    if (read_range(warm.file,32,warm.index+32,warm.index_bytes-32,0)) goto fail;
    unsigned at=warm.index_bytes;
    for (unsigned i=0;i<warm.count;i++) {
        const uint8_t *e=warm.index+32+80*i;
        unsigned n=le32(e+64), off=le32(e+68);
        if (!e[0] || !memchr(e,0,64) || slot_of(n)<0 || off!=at ||
            off>(unsigned)st.st_size || n*n*4>(unsigned)st.st_size-off || le32(e+76)) goto fail;
        for (unsigned j=0;j<i;j++)
            if (warm.entries[j].icon.size==n && !strcmp(warm.entries[j].name,(const char *)e)) goto fail;
        warm.entries[i].name=(const char *)e;
        warm.entries[i].icon.size=n;
        warm.entries[i].offset=off-warm.index_bytes;
        warm.entries[i].hash=le32(e+72);
        at+=n*n*4;
    }
    if (at!=(unsigned)st.st_size) goto fail;
    warm.state=1; startup_used=1;
    return 0;
fail:
    startup_fail(); return -1;
}

static const struct du_icon *startup_icon(const char *name,unsigned size)
{
    /* Qualified names retain the store's context check. A miss must not
     * allocate/read the decoded pixel working set, even on the first call. */
    if (S.store[0] || S.portrait[0] || strchr(name,'/')) return NULL;
    if (!warm.state && startup_index()) return NULL;
    if (warm.state<0) return NULL;
    for (unsigned i=0;i<warm.count;i++) if (warm.entries[i].icon.size==size && !strcmp(warm.entries[i].name,name)) {
        if (!warm.entries[i].checked) {
            /* fx-uiperf round 4: a toolbar needs its own icons, not every
             * desktop/menu image. Keep the validated directory and cache
             * each requested image independently (including failed images). */
            unsigned bytes=size*size*4;
            uint32_t *pixels=allocate(bytes,0);
            if (warm.file<0) warm.file=open(DU_ICON_STARTUP_PATH,O_RDONLY|O_CLOEXEC);
            struct stat st;
            int ok=pixels && warm.file>=0 && !fstat(warm.file,&st) &&
                st.st_size==(off_t)(warm.index_bytes+warm.pixel_bytes) &&
                !read_range(warm.file,warm.index_bytes+warm.entries[i].offset,pixels,bytes,0) &&
                fnv(pixels,size*size)==warm.entries[i].hash;
            if (warm.file>=0) close(warm.file);
            warm.file=-1;
            if (ok) {
                warm.entries[i].icon.argb=pixels; warm.entries[i].checked=1; S.stats.cached++;
            } else { release(pixels,bytes); warm.entries[i].checked=-1; }
        }
        return warm.entries[i].checked>0 ? &warm.entries[i].icon : NULL;
    }
    /* Leave the fallback loader its original descriptor budget. Metadata
     * stays useful for a later hit without keeping this optional file open. */
    if (warm.file>=0) { close(warm.file); warm.file=-1; }
    return NULL;
}

/* Decode stored image k (size x size) into out; scaled images recurse once. */
static int decode(unsigned k, uint32_t *out, unsigned size, int depth)
{
    const uint8_t *e = image_entry(k);
    unsigned encoding = e[1], source = le16(e + 2);
    uint32_t off = le32(e + 4), len = le32(e + 8), count = (uint32_t)size * size;
    if (e[0] != size) return -1;
    if (encoding == 0) {
        if (off > S.data_len || len > S.data_len - off || !len || len > count * 5) return -1;
        uint8_t *buffer = allocate(len, 0);
        int ok = buffer && !read_range(S.file, S.data_off + off, buffer, len, 0) &&
                 !qoi(buffer, len, out, count);
        release(buffer, len);
        if (!ok) return -1;
        S.stats.decoded++;
    } else if (encoding == 1 && !depth && source < S.images) {
        unsigned from = image_entry(source)[0];
        uint32_t *temp = from ? allocate((size_t)from * from * 4, 0) : NULL;
        int ok = temp && image_entry(source)[1] == 0 && !decode(source, temp, from, 1);
        if (ok) area(temp, from, out, size);
        release(temp, (size_t)from * from * 4);
        if (!ok) return -1;
    } else return -1;
    return fnv(out, count) == le32(e + 12) ? 0 : -1;
}

static const struct du_icon *ciuki(int slot)
{
    if (S.ciuki[slot]) return S.ciuki[slot] == &unavailable ? NULL : S.ciuki[slot];
    /* Read the approved conversion once. Four small derived caches use
     * 16,272 pixel bytes, versus retaining a 256 KiB source per process. */
    uint32_t *portrait = allocate(PORTRAIT * PORTRAIT * 4, 0);
    int f = open(S.portrait[0] ? S.portrait : DU_ICON_PORTRAIT_PATH, O_RDONLY | O_CLOEXEC);
    struct stat st;
    int ok = portrait && f >= 0 && !fstat(f, &st) && st.st_size == PORTRAIT * PORTRAIT * 4 &&
             !read_range(f, 0, portrait, PORTRAIT * PORTRAIT * 4, 1);
    if (f >= 0) close(f);
    if (ok) for (unsigned i = 0; i < PORTRAIT * PORTRAIT; i++) portrait[i] = 0xff000000u | (portrait[i] & 0xffffffu);
    for (int s = 0; s < 4; s++) {
        unsigned size = sizes[s];
        size_t bytes = sizeof(struct cached) + (size_t)size * size * 4;
        struct cached *icon = ok ? allocate(bytes, 0) : NULL;
        if (icon) {
            area(portrait, PORTRAIT, icon->pixels, size);
            icon->icon.size = size; icon->icon.argb = icon->pixels;
            S.ciuki[s] = &icon->icon; S.stats.cached++;
        } else S.ciuki[s] = &unavailable;
    }
    release(portrait, PORTRAIT * PORTRAIT * 4);
    return S.ciuki[slot] == &unavailable ? NULL : S.ciuki[slot];
}

static const struct du_icon *icon_load(const char *tango_name, unsigned size)
{
    int slot = slot_of(size);
    if (!tango_name || slot < 0) return NULL;
    /* fx-acctpics: "account-picture:<catalogue name>" is an account picture
     * at an icon size (menus, dialogs, lists): account_picture.inc. */
    if (!strncmp(tango_name, DU_ICON_ACCOUNT_PREFIX, sizeof(DU_ICON_ACCOUNT_PREFIX) - 1))
        return du_account_picture(tango_name + sizeof(DU_ICON_ACCOUNT_PREFIX) - 1, 0, size, 0);
    const struct du_icon *ready=startup_icon(tango_name,size);
    if (ready) return ready;
    if (!strcmp(tango_name, DU_ICON_CIUKI)) return ciuki(slot);
    if (open_store()) return NULL;
    int n = find(tango_name);
    if (n < 0) return NULL;
    const struct du_icon **cell = &S.cache[(unsigned)n * 4 + (unsigned)slot];
    if (*cell) return *cell == &unavailable ? NULL : *cell;
    unsigned k = le16(name_entry((unsigned)n) + 8 + 2 * (unsigned)slot);
    size_t bytes = sizeof(struct cached) + (size_t)size * size * 4;
    struct cached *icon = k < S.images ? allocate(bytes, 0) : NULL;
    if (!icon || decode(k, icon->pixels, size, 0)) {
        release(icon, bytes);
        *cell = &unavailable;
        return NULL;
    }
    icon->icon.size = size; icon->icon.argb = icon->pixels;
    S.stats.cached++;
    return *cell = &icon->icon;
}

/* A decoder miss can wait behind a volume reservation even for a 16px icon.
 * The UI never enters that path after startup. Pixel ownership stays with
 * the original lifetime cache; the mailbox only publishes stable pointers. */
#define ASYNC_ICONS 1024u
struct async_icon { char name[128]; unsigned size, done; const struct du_icon *icon; };
static struct {
    pthread_mutex_t lock;
    pthread_cond_t changed;
    pthread_t thread;
    struct async_icon *entries;
    unsigned count, next, generation, retry;
    int enabled, running, stopping, store_ready;
    void (*wake)(void *);
    void *ctx;
    struct du_icon_stats stats;
} A={.lock=PTHREAD_MUTEX_INITIALIZER,.changed=PTHREAD_COND_INITIALIZER};

static void async_seed(const char *name,unsigned size,const struct du_icon *icon)
{
    if (!icon || icon==&unavailable || A.count==ASYNC_ICONS || strlen(name)>=sizeof(A.entries[0].name)) return;
    struct async_icon *e=&A.entries[A.count++];
    strcpy(e->name,name); e->size=size; e->done=1; e->icon=icon;
}
static void *icons_worker(void *unused)
{
    (void)unused;
    desk_worker_role("system-icons");
    pthread_mutex_lock(&A.lock);
    for (;;) {
        while (A.next==A.count && !A.stopping) pthread_cond_wait(&A.changed,&A.lock);
        if (A.stopping) break;
        struct async_icon *e=&A.entries[A.next++];
        pthread_mutex_unlock(&A.lock);
        const struct du_icon *icon=icon_load(e->name,e->size);
        pthread_mutex_lock(&A.lock);
        e->icon=icon; __atomic_store_n(&e->done,1,__ATOMIC_RELEASE); A.stats=S.stats;
        __atomic_store_n(&A.store_ready,S.state>0,__ATOMIC_RELEASE);
        __atomic_add_fetch(&A.generation,1,__ATOMIC_RELEASE);
        void (*wake)(void *)=A.wake; void *ctx=A.ctx;
        pthread_mutex_unlock(&A.lock);
        if (wake) wake(ctx);
        pthread_mutex_lock(&A.lock);
    }
    pthread_mutex_unlock(&A.lock); return NULL;
}
int du_icons_async_start(void (*wake)(void *),void *ctx)
{
    /* Called once by the desktop after its synchronous startup warmup, before
     * the first input turn. Failure still enables cache-only UI lookups. */
    if (__atomic_load_n(&A.enabled,__ATOMIC_ACQUIRE)) return A.running ? 0 : -EIO;
    pthread_mutex_lock(&A.lock);
    A.entries=calloc(ASYNC_ICONS,sizeof(*A.entries));
    A.wake=wake; A.ctx=ctx; A.stats=S.stats;
    __atomic_store_n(&A.store_ready,S.state>0,__ATOMIC_RELEASE);
    if (!A.entries) {
        __atomic_store_n(&A.enabled,1,__ATOMIC_RELEASE);
        pthread_mutex_unlock(&A.lock); return -ENOMEM;
    }
    for (unsigned i=0;i<warm.count;i++) if (warm.entries[i].checked>0)
        async_seed(warm.entries[i].name,warm.entries[i].icon.size,&warm.entries[i].icon);
    for (unsigned i=0;i<S.names;i++) for (unsigned s=0;s<4;s++)
        async_seed(string_at(le32(name_entry(i))),sizes[s],S.cache[i*4+s]);
    for (unsigned s=0;s<4;s++) async_seed(DU_ICON_CIUKI,sizes[s],S.ciuki[s]);
    A.next=A.count;
    A.stats=S.stats;
    int e=pthread_create(&A.thread,NULL,icons_worker,NULL);
    A.running=!e;
    __atomic_store_n(&A.enabled,1,__ATOMIC_RELEASE);
    pthread_mutex_unlock(&A.lock);
    return -e;
}
unsigned du_icons_async_generation(void)
{ return __atomic_load_n(&A.generation,__ATOMIC_ACQUIRE); }
unsigned du_icons_take_retry(void)
{ return du_mailbox_take_retry(&A.retry); }
int du_icons_lock_free(void)
{
    if (pthread_mutex_trylock(&A.lock)) return 0;
    pthread_mutex_unlock(&A.lock); return 1;
}
void du_icon_snapshot(struct du_icon_stats *out)
{
    if (!out) return;
    if (!__atomic_load_n(&A.enabled,__ATOMIC_ACQUIRE)) { *out=S.stats; return; }
    pthread_mutex_lock(&A.lock); *out=A.stats; pthread_mutex_unlock(&A.lock);
}
void du_icons_async_stop(void)
{
    pthread_mutex_lock(&A.lock); A.stopping=1; pthread_cond_signal(&A.changed); pthread_mutex_unlock(&A.lock);
    if (A.running) pthread_join(A.thread,NULL);
    A.running=0; A.wake=NULL; A.ctx=NULL;
    /* Keep published pointers and cache-only mode valid until process exit. */
}
const struct du_icon *du_icon(const char *name,unsigned size)
{
    if (!__atomic_load_n(&A.enabled,__ATOMIC_ACQUIRE)) return icon_load(name,size);
    int slot=slot_of(size);
    if (!name || slot<0 || strlen(name)>=sizeof(A.entries[0].name)) return NULL;
    if (!A.entries) {
        /* Allocation failure freezes the existing cache; it never re-enters
         * a loader, and the warmed portrait remains available. */
        const struct du_icon *icon=NULL;
        if (!strcmp(name,DU_ICON_CIUKI)) icon=S.ciuki[slot];
        if (warm.state==2) for (unsigned i=0;!icon && i<warm.count;i++)
            if (warm.entries[i].checked>0 && warm.entries[i].icon.size==size && !strcmp(warm.entries[i].name,name)) icon=&warm.entries[i].icon;
        if (!icon && S.state>0) { int n=find(name); if (n>=0) icon=S.cache[(unsigned)n*4+(unsigned)slot]; }
        return icon==&unavailable ? NULL : icon;
    }
    /* Published names and completed pixels live for the process lifetime.
     * Cached hits (including the approved portrait) need no worker lock. */
    unsigned count=__atomic_load_n(&A.count,__ATOMIC_ACQUIRE);
    for (unsigned k=0;k<count;k++) {
        const struct async_icon *e=&A.entries[k];
        if (e->size==size && !strcmp(e->name,name))
            return __atomic_load_n(&e->done,__ATOMIC_ACQUIRE) ? e->icon : NULL;
    }
    /* A new miss must be queued. Even this short owner can be preempted;
     * the UI retries its paint instead of waiting for its time slice. */
    if (du_mailbox_trylock(&A.lock,&A.retry)) return NULL;
    const struct du_icon *icon=NULL;
    unsigned i=0;
    for (;i<A.count;i++) if (A.entries[i].size==size && !strcmp(A.entries[i].name,name)) {
        if (A.entries[i].done) icon=A.entries[i].icon;
        break;
    }
    if (i==A.count && A.count<ASYNC_ICONS && A.running && !A.stopping) {
        struct async_icon *e=&A.entries[A.count]; strcpy(e->name,name); e->size=size;
        __atomic_store_n(&A.count,A.count+1,__ATOMIC_RELEASE);
        pthread_cond_signal(&A.changed);
    }
    pthread_mutex_unlock(&A.lock); return icon;
}

const uint32_t *du_icon_argb(const char *tango_name, unsigned size)
{
    const struct du_icon *icon = du_icon(tango_name, size);
    return icon ? icon->argb : NULL;
}

static int icon_directory_ready(void)
{
    if (__atomic_load_n(&A.enabled,__ATOMIC_ACQUIRE)) return __atomic_load_n(&A.store_ready,__ATOMIC_ACQUIRE) ? 0 : -1;
    return open_store();
}
unsigned du_icon_count(void) { return icon_directory_ready() ? 0 : S.names; }

const char *du_icon_store_name(unsigned index)
{ return icon_directory_ready() || index >= S.names ? NULL : string_at(le32(name_entry(index))); }

const char *du_icon_notice(void) { return icon_directory_ready() ? NULL : string_at(S.notice); }

#include "account_picture.inc"   /* fx-acctpics: after qoi() and area() */
