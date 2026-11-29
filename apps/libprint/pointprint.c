/* Bounded Windows 95/98 driver descriptions; see printing-point-and-print.md
 * for the period Microsoft and Samba protocol references. No vendor code.
 * SPDX-License-Identifier: MIT */
#include "pointprint.h"
#include "pointprint_port.h"
#include <ciuki/sha256.h>

static unsigned u16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t u32(const uint8_t *p) { return u16(p) | (uint32_t)u16(p + 2) << 16; }
static unsigned lower(unsigned c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static int equal(const char *a, const char *b)
{
    while (*a && lower((unsigned char)*a) == lower((unsigned char)*b)) { a++; b++; }
    return *a == *b;
}
static int text(const char *p, size_t cap, int required)
{
    const char *end = memchr(p, 0, cap);
    if (!end || (required && end == p)) return -EINVAL;
    for (; p < end; p++) if ((unsigned char)*p < 32 || (unsigned char)*p >= 127) return -EILSEQ;
    return 0;
}
static int copy_text(char *out, size_t cap, const char *s)
{
    size_t n = strlen(s);
    if (n >= cap) return -ENAMETOOLONG;
    memcpy(out, s, n + 1);
    return 0;
}
static int component(const char *s, size_t n)
{
    if (!n || (n == 1 && *s == '.') || (n == 2 && s[0] == '.' && s[1] == '.')) return -EINVAL;
    if (s[n - 1] == '.' || s[n - 1] == ' ') return -EINVAL;
    for (size_t i = 0; i < n; i++) {
        unsigned c = (unsigned char)s[i];
        if (c < 33 || c >= 127 || strchr("<>:\"/\\|?*~", (int)c)) return -EINVAL;
    }
    return 0;
}
int pp_filename(const char *s, char out[PP_NAME])
{
    if (!s || !out) return -EINVAL;
    out[0] = 0;
    size_t n = strlen(s);
    if (!n || n >= PP_PATH) return -ENAMETOOLONG;
    /* Absolute server-local driver paths are informational (KB Q203604).
     * Validate every component before discarding their directory prefix. */
    const char *p = s;
    if (n > 2 && ((lower((unsigned char)s[0]) >= 'a' && lower((unsigned char)s[0]) <= 'z') && s[1] == ':')) {
        if (s[2] != '\\' && s[2] != '/') return -EINVAL;
        p += 3;
    } else if (*p == '\\' || *p == '/') {
        /* Never turn a remote file's UNC into an implicit referral. */
        return -EINVAL;
    }
    const char *base = p;
    for (;;) {
        const char *end = p;
        while (*end && *end != '\\' && *end != '/') end++;
        if (component(p, (size_t)(end - p))) return -EINVAL;
        base = p;
        if (!*end) break;
        p = end + 1;
    }
    n = strlen(base);
    if (n >= PP_NAME) return -ENAMETOOLONG;
    char stem[PP_NAME]; size_t k = 0;
    while (base[k] && base[k] != '.') { stem[k] = (char)lower((unsigned char)base[k]); k++; }
    stem[k] = 0;
    if (!strcmp(stem, "con") || !strcmp(stem, "prn") || !strcmp(stem, "aux") || !strcmp(stem, "nul") ||
        !strcmp(stem, "clock$") || !strcmp(stem, "conin$") || !strcmp(stem, "conout$") ||
        (k == 4 && (!memcmp(stem, "com", 3) || !memcmp(stem, "lpt", 3)) && stem[3] >= '0' && stem[3] <= '9')) return -EINVAL;
    /* Reserved core DLLs cannot become package-owned System files. */
    if (equal(base, "kernel.dll") || equal(base, "kernel32.dll") || equal(base, "user.exe") ||
        equal(base, "user32.dll") || equal(base, "gdi.exe") || equal(base, "gdi32.dll") ||
        equal(base, "krnl386.exe") || equal(base, "winspool.drv") || equal(base, "ntdll.dll")) return -EACCES;
    for (size_t i = 0; i <= n; i++) out[i] = (char)lower((unsigned char)base[i]);
    return 0;
}
int pp_local_root(const char *s)
{
    if (!s || text(s,PP_PATH,1) || *s!='/') return -EINVAL;
    if (!s[1]) return 0;
    for (const char *p=s+1; *p;) {
        const char *end=strchr(p,'/'); size_t n=end ? (size_t)(end-p) : strlen(p);
        if (!n || n>255 || (n==1 && p[0]=='.') || (n==2 && !memcmp(p,"..",2))) return -EINVAL;
        for (size_t i=0;i<n;i++) if (strchr("\\:*?\"<>|",p[i])) return -EINVAL;
        if (!end) break;
        p=end+1; if (!*p) return -EINVAL;
    }
    return 0;
}
static int source_root(const char *s, enum pp_peer peer)
{
    if (peer==PP_LOCAL) return pp_local_root(s);
    if (text(s, PP_PATH, 1)) return -EINVAL;
    if (s[0] != '\\' || s[1] != '\\') return -EINVAL;
    const char *server = s + 2, *share = strchr(server, '\\');
    if (!share || component(server, (size_t)(share - server))) return -EINVAL;
    share++;
    if (peer == PP_NT) return equal(share, "print$\\win40\\0") ? 0 : -EINVAL;
    if (peer == PP_WIN98) return equal(share, "printer$") || equal(share, "print$\\win40\\0") ? 0 : -EINVAL;
    return -EOPNOTSUPP; /* Bindery/NDS roots are not SMB UNC roots. */
}
int pp_source_file(const char *s)
{
    if (!s) return -EINVAL;
    size_t n = 0;
    while (n < PP_PATH && s[n]) n++;
    if (n == PP_PATH) return -ENAMETOOLONG;
    const char *base = NULL;
    for (size_t i = 0; i < n; i++) if (s[i] == '\\') base = s + i;
    if (!base || base == s || !base[1]) return -EINVAL;
    size_t root_bytes = (size_t)(base - s);
    if (root_bytes >= PP_PATH) return -ENAMETOOLONG;
    char root[PP_PATH] = {0}, name[PP_NAME];
    memcpy(root, s, root_bytes);
    /* Find an allowed root prefix before validating every media directory.
     * The server/share whitelist is unchanged; no implicit referral. */
    char *part = root, *tail = NULL;
    for (;;) {
        char *end = (char *)strchr(part, '\\');
        if (end) *end = 0;
        int allowed = !source_root(root, PP_WIN98);
        if (end) *end = '\\';
        if (allowed) { tail = end; break; }
        if (!end) return -EINVAL;
        part = end + 1;
    }
    if (tail) {
        part = tail + 1;
        for (;;) {
            char *end = (char *)strchr(part, '\\');
            if (end) *end = 0;
            int e = pp_filename(part, name);
            if (e || strcmp(part, name)) return e ? e : -EINVAL;
            if (!end) break;
            part = end + 1;
        }
        *tail = 0;
    }
    int e = source_root(root, PP_WIN98);
    if (!e) e = pp_filename(base + 1, name);
    if (!e && strcmp(base + 1, name)) e = -EINVAL;
    return e;
}
static int file_add(struct pp_metadata *m, const char *path, char *field)
{
    char name[PP_NAME];
    int e = pp_filename(path, name);
    if (e) return e;
    if (field) memcpy(field, name, strlen(name) + 1);
    for (unsigned i = 0; i < m->count; i++) if (!strcmp(name, m->files[i].name)) return 0;
    if (m->count == PP_FILES) return -E2BIG;
    memcpy(m->files[m->count++].name, name, strlen(name) + 1);
    return 0;
}
static int listed(const struct pp_metadata *m, const char *field, int required)
{
    if (text(field, PP_NAME, required)) return -EINVAL;
    if (!field[0]) return 0;
    for (unsigned i = 0; i < m->count; i++) if (!strcmp(field, m->files[i].name)) return 0;
    return -ENOENT;
}
int pp_metadata_valid(const struct pp_metadata *m)
{
    if (!m || (m->peer != PP_NT && m->peer != PP_WIN98 && m->peer != PP_LOCAL)) return -EOPNOTSUPP;
    if (text(m->model, sizeof(m->model), 1) || text(m->environment, sizeof(m->environment), 1) ||
        strcmp(m->environment, PP_ENVIRONMENT) || source_root(m->source, m->peer)) return -EINVAL;
    if (!m->count || m->count > PP_FILES) return -E2BIG;
    if (text(m->monitor, sizeof(m->monitor), 0) || text(m->datatype, sizeof(m->datatype), 1)) return -EINVAL;
    for (unsigned i = 0; i < m->count; i++) {
        char name[PP_NAME];
        if (text(m->files[i].name, PP_NAME, 1)) return -EINVAL;
        int e = pp_filename(m->files[i].name, name);
        if (e) return e;
        if (strcmp(name, m->files[i].name)) return -EINVAL;
        for (unsigned j = 0; j < i; j++) if (!strcmp(m->files[i].name, m->files[j].name)) return -EEXIST;
    }
    int e = listed(m, m->driver, 1);
    if (!e) e = listed(m, m->data, 1);
    if (!e) e = listed(m, m->config, 1);
    if (!e) e = listed(m, m->help, 0);
    return e;
}
/* Decode one bounded ASCII/OEM or UTF-16 string, reporting its byte end.
 * Unsupported non-ASCII is refused instead of guessed through a locale. */
static int string_at(const uint8_t *p, size_t n, size_t off, size_t floor, unsigned width,
                     char *out, size_t cap, size_t *after)
{
    if (!off || off < floor || off >= n || (width == 2 && (off & 1))) return -EPROTO;
    size_t k = 0;
    while (off < n && width <= n - off) {
        unsigned c = width == 2 ? u16(p + off) : p[off]; off += width;
        if (!c) { out[k] = 0; if (after) *after = off; return 0; }
        if (c < 32 || c >= 127) return -EILSEQ;
        if (k + 1 >= cap) return -ENAMETOOLONG;
        out[k++] = (char)c;
    }
    return -EPROTO;
}
static int wide_field(const uint8_t *p, size_t n, unsigned at, char *out, size_t cap, int required)
{
    uint32_t off = u32(p + at);
    if (!off) { out[0] = 0; return required ? -EPROTO : 0; }
    /* Distinct referenced allocations may not consume one another's bytes.
     * Identical offsets (for example driver == config) are legitimate. */
    for (unsigned field = 4; field < 40; field += 4) {
        uint32_t next = u32(p + field);
        if (next > off && next < n) n = next;
    }
    int e = string_at(p, n, off, 40, 2, out, cap, NULL);
    return !e && required && !out[0] ? -EPROTO : e;
}
int pp_driver_info3(const void *data, size_t n, enum pp_peer peer, const char *source, struct pp_metadata *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!data || n < 40 || n > PP_METADATA_BYTES || !source || (peer != PP_NT && peer != PP_WIN98)) return -EINVAL;
    struct pp_metadata *m = calloc(1, sizeof(*m));
    if (!m) return -ENOMEM;
    const uint8_t *p = data;
    m->peer = peer; m->revision = u32(p);
    int e = copy_text(m->source, sizeof(m->source), source);
    if (!e) e = wide_field(p, n, 4, m->model, sizeof(m->model), 1);
    if (!e) e = wide_field(p, n, 8, m->environment, sizeof(m->environment), 1);
    if (!e && strcmp(m->environment, PP_ENVIRONMENT)) e = -EOPNOTSUPP;
    static const unsigned offsets[] = {12, 16, 20, 24};
    char *fields[] = {m->driver, m->data, m->config, m->help};
    char value[PP_PATH];
    for (unsigned i = 0; !e && i < 4; i++) {
        e = wide_field(p, n, offsets[i], value, sizeof(value), i != 3);
        if (!e && value[0]) e = file_add(m, value, fields[i]);
    }
    if (!e) e = wide_field(p, n, 32, m->monitor, sizeof(m->monitor), 0);
    if (!e) e = wide_field(p, n, 36, m->datatype, sizeof(m->datatype), 0);
    if (!e && !m->datatype[0]) memcpy(m->datatype, "RAW", 4);
    size_t off = u32(p + 28), after = 0;
    if (!e && off) {
        size_t limit = n;
        for (unsigned field = 4; field < 40; field += 4) {
            uint32_t next = u32(p + field);
            if (next > off && next < limit) limit = next;
        }
        unsigned entries = 0;
        for (;;) {
            e = string_at(p, limit, off, 40, 2, value, sizeof(value), &after);
            if (e) break;
            if (!value[0]) {
                /* An empty MULTI_SZ still requires TWO NUL code units. */
                if (!entries && (after > limit || limit - after < 2 || u16(p + after))) e = -EPROTO;
                break;
            }
            if (++entries > PP_FILES) { e = -E2BIG; break; }
            e = file_add(m, value, NULL);
            if (e) break;
            off = after;
        }
    }
    if (!e) e = pp_metadata_valid(m);
    if (!e) *out = *m;
    free(m);
    return e;
}
static int rap_field(const uint8_t *p, size_t n, unsigned at, unsigned converter, size_t floor,
                     char *out, size_t cap, int required)
{
    unsigned pointer = u32(p + at) & 65535u;
    if (!pointer) { out[0] = 0; return required ? -EPROTO : 0; }
    if (pointer < converter) return -EPROTO;
    /* Each RAP string owns only its referenced allocation, just as with
     * DRIVER_INFO_3. A missing NUL must not borrow the following field's. */
    unsigned off = pointer - converter;
    for (unsigned field = 2; field < 34; field += 4) {
        unsigned next = u32(p + field) & 65535u;
        if (next >= converter && next - converter > off && next - converter < n) n = next - converter;
    }
    for (unsigned field = 36; field < floor; field += 4) {
        unsigned next = u32(p + field) & 65535u;
        if (next >= converter && next - converter > off && next - converter < n) n = next - converter;
    }
    int e = string_at(p, n, off, floor, 1, out, cap, NULL);
    return !e && required && !out[0] ? -EPROTO : e;
}
int pp_rap_info52(const void *parameters, size_t pn, const void *data, size_t n, struct pp_metadata *out)
{
    if (!out) return -EINVAL;
    memset(out, 0, sizeof(*out));
    if (!parameters || pn != 6 || n > PP_METADATA_BYTES) return -EINVAL;
    const uint8_t *r = parameters, *p = data;
    unsigned status = u16(r), converter = u16(r + 2);
    if (status) {
        if (status == 5 || status == 86) return -EACCES;
        if (status == 50 || status == 124) return -EOPNOTSUPP;
        if (status == 234 || status == 2123) return -EOVERFLOW;
        if (status == 2152) return -ENOENT;
        return -EIO;
    }
    if (!p || n < 36 || u16(r + 4) > n) return -EPROTO;
    if (u16(p) != 0x400) return -EOPNOTSUPP;
    unsigned count = u16(p + 34);
    if (count > PP_FILES || count > (n - 36) / 4) return -E2BIG;
    size_t floor = 36 + 4 * count;
    struct pp_metadata *m = calloc(1, sizeof(*m));
    if (!m) return -ENOMEM;
    m->peer = PP_WIN98;
    memcpy(m->environment, PP_ENVIRONMENT, sizeof(PP_ENVIRONMENT));
    int e = rap_field(p, n, 2, converter, floor, m->model, sizeof(m->model), 1);
    if (!e) e = rap_field(p, n, 18, converter, floor, m->source, sizeof(m->source), 1);
    if (!e) e = rap_field(p, n, 14, converter, floor, m->monitor, sizeof(m->monitor), 0);
    if (!e) e = rap_field(p, n, 22, converter, floor, m->datatype, sizeof(m->datatype), 0);
    if (!e && !m->datatype[0]) memcpy(m->datatype, "RAW", 4);
    const unsigned offsets[] = {6, 10, 26, 30};
    char *fields[] = {m->driver, m->data, m->help, m->config};
    char value[PP_PATH];
    for (unsigned i = 0; !e && i < 4; i++) {
        e = rap_field(p, n, offsets[i], converter, floor, value, sizeof(value), i != 2);
        if (!e && value[0]) e = file_add(m, value, fields[i]);
    }
    for (unsigned i = 0; !e && i < count; i++) {
        e = rap_field(p, n, 36 + i * 4, converter, floor, value, sizeof(value), 1);
        if (!e) e = file_add(m, value, NULL);
    }
    if (!e) e = pp_metadata_valid(m);
    if (!e) *out = *m;
    free(m);
    return e;
}
int pp_signing_policy(const void *p, size_t n, unsigned *out)
{
    if (!out) return -EINVAL;
    if (!p && !n) { *out = PP_SIGNING_DEFAULT; return 0; }
    if (!p || n != 4 || u32(p) > 2) return -EINVAL;
    *out = u32(p);
    return 0;
}
int pp_signature_action(unsigned policy, enum pp_signature signature, enum pp_trust_action *out)
{
    if (!out || policy > 2 || signature < PP_UNSIGNED || signature > PP_UNVERIFIED) return -EINVAL;
    *out = !policy || signature == PP_VERIFIED ? PP_ALLOW : policy == 1 ? PP_WARN : PP_BLOCK;
    return 0;
}
static void hash32(struct sha256_ctx *h, uint32_t n)
{
    uint8_t p[4] = {(uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24)};
    sha256_update(h, p, 4);
}
static void hashtext(struct sha256_ctx *h, const char *s)
{
    size_t n = strlen(s);
    hash32(h, (uint32_t)n); sha256_update(h, s, n);
}
int pp_metadata_digest(const struct pp_metadata *m, uint8_t digest[32])
{
    if (!digest) return -EINVAL;
    int e = pp_metadata_valid(m);
    if (e) return e;
    struct sha256_ctx h; sha256_init(&h);
    hashtext(&h, "CiukiOS Point and Print metadata 1"); /* l10n-ignore: digest domain tag */
    hash32(&h, m->peer); hash32(&h, m->revision);
    hashtext(&h, m->model); hashtext(&h, m->environment); hashtext(&h, m->source);
    hashtext(&h, m->driver); hashtext(&h, m->data); hashtext(&h, m->config);
    hashtext(&h, m->help); hashtext(&h, m->monitor); hashtext(&h, m->datatype);
    hash32(&h, m->count);
    for (unsigned i = 0; i < m->count; i++) hashtext(&h, m->files[i].name);
    sha256_final(&h, digest);
    return 0;
}
int pp_metadata_bound_digest(const struct pp_metadata *m, const uint8_t binding[32], uint8_t out[32])
{
    if (!out) return -EINVAL;
    uint8_t digest[32]; int e = pp_metadata_digest(m, digest);
    if (!e && binding) {
        struct sha256_ctx h; sha256_init(&h);
        static const char domain[] = "CiukiOS Point and Print source binding 1"; /* l10n-ignore: digest domain tag */
        sha256_update(&h, domain, sizeof(domain) - 1);
        sha256_update(&h, digest, 32); sha256_update(&h, binding, 32);
        sha256_final(&h, digest);
    }
    memset(out, 0, 32);
    if (!e) memcpy(out, digest, 32);
    return e;
}
int pp_manifest_digest(const struct pp_manifest *m, uint8_t out[32])
{
    if (!out) return -EINVAL;
    uint8_t digest[32];
    int e = !m || !m->count || m->count > PP_FILES ? -EINVAL : 0;
    uint32_t total = 0;
    for (unsigned i = 0; !e && i < m->count; i++) {
        uint32_t n = m->files[i].bytes;
        if (n > PP_FILE_BYTES || n > PP_PACKAGE_BYTES - total) e = -EFBIG;
        else total += n;
    }
    if (!e && total != m->bytes) e = -EINVAL;
    if (!e) {
        struct sha256_ctx h; sha256_init(&h);
        static const char domain[] = "CiukiOS Point and Print package 1"; /* l10n-ignore: digest domain tag */
        sha256_update(&h, domain, sizeof(domain) - 1); sha256_update(&h, m->metadata, 32);
        hash32(&h, m->count); hash32(&h, m->bytes);
        for (unsigned i = 0; i < m->count; i++) {
            hash32(&h, m->files[i].bytes); sha256_update(&h, m->files[i].digest, 32);
        }
        sha256_final(&h, digest);
    }
    memset(out, 0, 32);
    if (!e) memcpy(out, digest, 32);
    return e;
}
int pp_manifest_check(const struct pp_metadata *metadata, const uint8_t binding[32], const struct pp_manifest *m)
{
    uint8_t digest[32]; int e = pp_metadata_bound_digest(metadata, binding, digest);
    if (!e && (!m || m->count != metadata->count)) e = -EINVAL;
    if (!e && memcmp(digest, m->metadata, 32)) e = -ESTALE;
    if (!e) e = pp_manifest_digest(m, digest);
    if (!e && memcmp(digest, m->digest, 32)) e = -ESTALE;
    return e;
}
