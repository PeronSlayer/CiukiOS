/* SPDX-License-Identifier: MIT
 * fx-acctpics: account pictures (Windows XP user tiles), included by icons.c
 * so every libdeskui build and host harness that links the icon reader also
 * has them (no new source file in the toolkit lists).
 *
 * Catalogue: DU_ACCOUNT_PICTURE_ROOT (/System/Assets/AccountPictures, a
 * PROGRAM folder: every account reads it, only the installer and
 * administrators change it). Each picture is "<id>.qoi", a square QOI 1.0
 * image (https://qoiformat.org/qoi-specification.pdf) of 96 px, beside
 * "<id>.64.qoi", "<id>.48.qoi" and "<id>.32.qoi" converted from the same
 * original (assets/account-pictures/README.md: sources, authors, licences,
 * crop boxes). The account record's picture field holds the catalogue-
 * relative name ("dog.qoi"); the SYSTEM account service checks its syntax
 * and presence (apps/accounts/kernel_adapter.c picture_valid). An empty or
 * unusable field shows the deterministic default of the account's uid,
 * computed at display time, so installed accounts need no migration.
 *
 * Other sizes come from the smallest stored size at or above them through
 * the store's integer area filter (area() in icons.c); ROUND masks the
 * picture to its inscribed circle with 4x4 supersampled coverage. Decoded
 * pictures stay cached for the life of the process (at most AP_CACHE
 * entries), so a returned pointer never dangles. The cache is guarded by
 * one mutex: the desktop's icon worker and a UI thread may both ask. */
#ifndef DU_ACCOUNT_PICTURE_PATH   /* host harnesses: the repository's catalogue */
#define DU_ACCOUNT_PICTURE_PATH DU_ACCOUNT_PICTURE_ROOT
#endif
#define AP_CACHE 512u   /* entries (picture, size, shape); the UI uses a few dozen */
#define AP_MIN 8u
#define AP_MAX 128u
#define AP_SOURCE_MAX 256u
#define AP_NAME 96u

static const struct { const char *id, *label; } ap_catalogue[DU_ACCOUNT_PICTURES] = {
    {"dog.qoi", NC_("account picture", "Dog")},
    {"cat.qoi", NC_("account picture", "Cat")},
    {"horse.qoi", NC_("account picture", "Horse")},
    {"fish.qoi", NC_("account picture", "Fish")},
    {"butterfly.qoi", NC_("account picture", "Butterfly")},
    {"duck.qoi", NC_("account picture", "Duck")},
    {"sunflower.qoi", NC_("account picture", "Sunflower")},
    {"leaf.qoi", NC_("account picture", "Leaf")},
    {"mountain.qoi", NC_("account picture", "Mountain")},
    {"guitar.qoi", NC_("account picture", "Guitar")},
    {"chess.qoi", NC_("account picture", "Chess")},
    {"football.qoi", NC_("account picture", "Football")},
    {"car.qoi", NC_("account picture", "Car")},
    {"airplane.qoi", NC_("account picture", "Airplane")},
    {"balloon.qoi", NC_("account picture", "Hot-air balloon")},
};
/* Defaults of ordinary accounts: uid 1000 (the first account Setup creates)
 * gets the dog, the next ones the rest of the catalogue in this order, then
 * the cycle repeats. Built-in accounts have fixed, fitting defaults. */
static const unsigned char ap_default_order[DU_ACCOUNT_PICTURES] = {0, 1, 4, 9, 3, 6, 2, 11, 5, 13, 7, 12, 14, 10, 8};
#define AP_ADMIN_DEFAULT 10u   /* CiukiAdministrator (uid 500): Chess */
#define AP_GUEST_DEFAULT 8u    /* Guest (uid 501): Mountain, a neutral landscape */

struct ap_entry { char name[AP_NAME]; unsigned size, flags; struct du_icon icon; uint32_t pixels[]; };
static struct {
    pthread_mutex_t lock;
    struct ap_entry *entries[AP_CACHE];
    unsigned count;
    char root[160];
} AP = {.lock = PTHREAD_MUTEX_INITIALIZER};

const char *du_account_picture_name(unsigned index)
{ return index < DU_ACCOUNT_PICTURES ? ap_catalogue[index].id : NULL; }
const char *du_account_picture_label(unsigned index)
{ return index < DU_ACCOUNT_PICTURES ? C_("account picture", ap_catalogue[index].label) : NULL; }
int du_account_picture_index(const char *picture)
{
    for (unsigned i = 0; picture && i < DU_ACCOUNT_PICTURES; i++)
        if (!strcmp(picture, ap_catalogue[i].id)) return (int)i;
    return -1;
}
const char *du_account_picture_default(uint32_t uid)
{
    if (uid == DU_ACCOUNT_UID_ADMINISTRATOR) return ap_catalogue[AP_ADMIN_DEFAULT].id;
    if (uid == DU_ACCOUNT_UID_GUEST) return ap_catalogue[AP_GUEST_DEFAULT].id;
    uint32_t n = uid >= 1000u ? uid - 1000u : uid;
    return ap_catalogue[ap_default_order[n % DU_ACCOUNT_PICTURES]].id;
}
/* The account service's rule (apps/accounts/codec.c acct_picture_syntax):
 * relative, components of [A-Za-z0-9_.-], none empty, none starting with a
 * dot, no "..". Repeated here so a toolkit client never opens a path the
 * service would refuse. */
int du_account_picture_syntax(const char *s)
{
    if (!s || !memchr(s, 0, AP_NAME) || !*s || s[0] == '/') return 0;
    unsigned component = 0;
    for (unsigned i = 0; s[i]; ++i) {
        unsigned c = (unsigned char)s[i];
        if (c == '/') {
            if (!component) return 0;
            component = 0;
        } else {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) return 0;
            if (c == '.' && (!component || s[i - 1] == '.')) return 0;
            ++component;
        }
    }
    return component != 0;
}
int du_account_picture_root(const char *root)
{
    if (root && strlen(root) >= sizeof(AP.root)) return -1;
    pthread_mutex_lock(&AP.lock);
    if (AP.count) { pthread_mutex_unlock(&AP.lock); return -1; }   /* before the first lookup only */
    snprintf(AP.root, sizeof(AP.root), "%s", root ? root : "");
    pthread_mutex_unlock(&AP.lock);
    return 0;
}

static uint32_t ap_be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
/* One square QOI file, at most AP_SOURCE_MAX px; *size receives its side.
 * The pixels buffer holds AP_SOURCE_MAX^2 entries. 0 or -1. */
static int ap_read(const char *path, uint32_t *pixels, unsigned *size)
{
    int f = open(path, O_RDONLY | O_CLOEXEC);
    if (f < 0) return -1;
    struct stat st; int ok = -1;
    uint8_t *data = NULL; size_t bytes = 0;
    if (!fstat(f, &st) && S_ISREG(st.st_mode) && st.st_size > 22 &&
        st.st_size <= (off_t)(14 + 8 + 5 * AP_SOURCE_MAX * AP_SOURCE_MAX)) {
        bytes = (size_t)st.st_size; data = malloc(bytes);
        size_t got = 0;
        while (data && got < bytes) {
            ssize_t n = read(f, data + got, bytes - got);
            if (n <= 0) break;
            got += (size_t)n;
        }
        static const uint8_t end[8] = {0, 0, 0, 0, 0, 0, 0, 1};
        if (data && got == bytes && !memcmp(data, "qoif", 4) && !memcmp(data + bytes - 8, end, 8)) {
            uint32_t w = ap_be32(data + 4), h = ap_be32(data + 8);
            if (w == h && w >= 1 && w <= AP_SOURCE_MAX && (data[12] == 3 || data[12] == 4) && data[13] <= 1 &&
                !qoi(data + 14, (uint32_t)(bytes - 22), pixels, w * h)) {
                if (data[12] == 3) for (uint32_t i = 0; i < w * h; i++) pixels[i] |= 0xff000000u;
                *size = w; ok = 0;
            }
        }
    }
    free(data);
    close(f);
    return ok;
}
/* Coverage of the circle inscribed in a d x d square, 4x4 samples per px. */
static void ap_round(uint32_t *px, unsigned d)
{
    /* Units of 1/8 px: samples at 8x+2s+1, centre and radius 4d. */
    int64_t r2 = (int64_t)d * d * 16;
    for (unsigned y = 0; y < d; y++) for (unsigned x = 0; x < d; x++) {
        unsigned covered = 0;
        for (unsigned sy = 0; sy < 4; sy++) for (unsigned sx = 0; sx < 4; sx++) {
            int64_t dx = (int64_t)(8 * x + 2 * sx + 1) - 4 * (int64_t)d, dy = (int64_t)(8 * y + 2 * sy + 1) - 4 * (int64_t)d;
            covered += dx * dx + dy * dy <= r2;
        }
        uint32_t p = px[y * d + x], a = ((p >> 24) * covered + 8) / 16;
        px[y * d + x] = a ? (a << 24) | (p & 0xffffffu) : 0;
    }
}
/* Decode into a new cache entry (lock held). NULL when unavailable. */
static const struct du_icon *ap_load(const char *name, unsigned size, unsigned flags)
{
    for (unsigned i = 0; i < AP.count; i++) {
        const struct ap_entry *e = AP.entries[i];
        if (e->size == size && e->flags == flags && !strcmp(e->name, name)) return e->icon.argb ? &e->icon : NULL;
    }
    if (AP.count == AP_CACHE) return NULL;
    const char *root = AP.root[0] ? AP.root : DU_ACCOUNT_PICTURE_PATH;
    struct ap_entry *e = calloc(1, sizeof(*e) + (size_t)size * size * 4);
    uint32_t *source = malloc((size_t)AP_SOURCE_MAX * AP_SOURCE_MAX * 4);
    if (!e || !source) { free(e); free(source); return NULL; }
    snprintf(e->name, sizeof(e->name), "%s", name); e->size = size; e->flags = flags;
    char path[160 + AP_NAME + 8]; unsigned have = 0; int ok = -1;
    size_t n = strlen(name);
    struct timespec ap_t0, ap_t1; clock_gettime(CLOCK_MONOTONIC, &ap_t0);
    /* A stored conversion of the same original: the exact size, else the
     * smallest stored size above it (Pillow's Lanczos filter beats the
     * runtime area filter), else the master. */
    static const unsigned stored[3] = {32, 48, 64};
    if (n > 4 && !strcmp(name + n - 4, ".qoi"))
        for (unsigned k = 0; ok && k < 3; k++) if (stored[k] >= size) {
            snprintf(path, sizeof(path), "%s/%.*s.%u.qoi", root, (int)(n - 4), name, stored[k]);
            ok = ap_read(path, source, &have);
            if (!ok && have < size) ok = -1;
        }
    if (ok) { snprintf(path, sizeof(path), "%s/%s", root, name); ok = ap_read(path, source, &have); }
    if (!ok) {
        if (have >= size) area(source, have, e->pixels, size);
        else for (unsigned y = 0; y < size; y++) for (unsigned x = 0; x < size; x++)
            e->pixels[y * size + x] = source[(y * have / size) * have + x * have / size];
        if (flags & DU_ACCOUNT_PICTURE_ROUND) ap_round(e->pixels, size);
        e->icon.size = size; e->icon.argb = e->pixels;
    }
    free(source);
    /* fx-animfluid: one record per picture and size a process decodes (the
     * logon screen, the Start menu, User Accounts); a cached one costs and
     * logs nothing. */
    clock_gettime(CLOCK_MONOTONIC, &ap_t1);
    fprintf(stderr, "[deskui] account-picture name=%s size=%u source=%u decode_us=%lld ok=%d cached=%u\n", name, size, have,
            (long long)(ap_t1.tv_sec - ap_t0.tv_sec) * 1000000ll + (ap_t1.tv_nsec - ap_t0.tv_nsec) / 1000, !ok, AP.count);
    AP.entries[AP.count++] = e;   /* a failure is cached too: no repeated I/O */
    return ok ? NULL : &e->icon;
}
const char *du_account_picture_resolve(const char *picture, uint32_t uid)
{ return picture && du_account_picture_syntax(picture) ? picture : du_account_picture_default(uid); }
const struct du_icon *du_account_picture(const char *picture, uint32_t uid, unsigned size, unsigned flags)
{
    if (size < AP_MIN || size > AP_MAX || (flags & ~(DU_ACCOUNT_PICTURE_ROUND | DU_ACCOUNT_PICTURE_EXACT))) return NULL;
    const char *name = du_account_picture_resolve(picture, uid), *fallback = du_account_picture_default(uid);
    unsigned shape = flags & DU_ACCOUNT_PICTURE_ROUND;
    pthread_mutex_lock(&AP.lock);
    const struct du_icon *icon = ap_load(name, size, shape);
    /* A stored picture that left the catalogue shows the default instead
     * (EXACT: the catalogue grid shows only what exists). */
    if (!icon && !(flags & DU_ACCOUNT_PICTURE_EXACT) && strcmp(name, fallback)) icon = ap_load(fallback, size, shape);
    pthread_mutex_unlock(&AP.lock);
    return icon;
}
