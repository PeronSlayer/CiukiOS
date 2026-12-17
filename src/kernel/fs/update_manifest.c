/* fx-ota: the pure half of the update agent: manifest text, path rules,
 * hex and the trial settings file (docs/design/ciukios-update.md 3, 5.4).
 * Freestanding; shared by the kernel, the storage harness and
 * tests/host/update/update_test.c. SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/update.h>
#include <ciuki/bootstat.h>
#include "fs_port.h"

static const char *const forbidden[] = {
    UPDATE_DIR, UPDATE_ROLLBACK_DIR, "/System/Security", "/System/Registry", "/System/Logs",
    "/System/Settings", "/System/SysBckup", "/System/PAGEFILE.SWP", "/Windows/Profiles", "/Documents",
    "/System/Drivers", "/System/DOSBOOT.CFG", "/System/BOOT.CFG",
    /* fx-layout R3-8: packages name files by their logical (legacy) spelling
     * on either layout. The layout-1 backing spellings of the same excluded
     * objects, and the profile and shared-data roots, are refused as well, so
     * no package reaches them by naming the physical directory. */
    "/CiukiOS/Users", "/CiukiOS/Shared/Documents", "/CiukiOS/Shared/Pictures", "/CiukiOS/Shared/Music",
    "/CiukiOS/Shared/Videos", "/CiukiOS/Shared/Favorites", "/CiukiOS/Shared/Templates", "/CiukiOS/Shared/AppData",
    "/CiukiOS/System/Update", "/CiukiOS/System/Rollback", "/CiukiOS/System/Security", "/CiukiOS/System/Registry",
    "/CiukiOS/System/Logs", "/CiukiOS/System/Settings", "/CiukiOS/System/SysBckup", "/CiukiOS/System/PAGEFILE.SWP",
    "/CiukiOS/System/Drivers", "/CiukiOS/System/DOSBOOT.CFG", "/CiukiOS/System/BOOT.CFG" };

/* ---- text helpers (freestanding) ---- */
size_t update_slen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
bool update_same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
bool update_same_fold(const char *a, const char *b)
{
    while (*a && *b) {
        char x = *a >= 'a' && *a <= 'z' ? (char)(*a - 32) : *a, y = *b >= 'a' && *b <= 'z' ? (char)(*b - 32) : *b;
        if (x != y) return false;
        a++; b++;
    }
    return !*a && !*b;
}
static bool starts_fold(const char *path, const char *prefix)
{
    size_t n = update_slen(prefix);
    for (size_t i = 0; i < n; i++) {
        char x = path[i] >= 'a' && path[i] <= 'z' ? (char)(path[i] - 32) : path[i];
        char y = prefix[i] >= 'a' && prefix[i] <= 'z' ? (char)(prefix[i] - 32) : prefix[i];
        if (!path[i] || x != y) return false;
    }
    return path[n] == 0 || path[n] == '/';
}
static int hexval(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
int update_hex(const uint8_t *digest, size_t n, char *out, size_t cap)
{
    static const char digits[] = "0123456789abcdef";
    if (cap < 2 * n + 1) return -FS_ENAMETOOLONG;
    for (size_t i = 0; i < n; i++) { out[2 * i] = digits[digest[i] >> 4]; out[2 * i + 1] = digits[digest[i] & 15]; }
    out[2 * n] = 0;
    return 0;
}
int update_unhex(const char *hex, uint8_t *out, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        int a = hexval(hex[2 * i]), b = hexval(hex[2 * i + 1]);
        if (a < 0 || b < 0) return -FS_EINVAL;
        out[i] = (uint8_t)(a << 4 | b);
    }
    return hex[2 * n] ? -FS_EINVAL : 0;
}
bool update_hex_text(const char *s, size_t n) { for (size_t i = 0; i < n; i++) if (hexval(s[i]) < 0) return false; return !s[n]; }
static bool copy_field(char *out, size_t cap, const char *s, size_t n)
{
    if (n + 1 > cap) return false;
    for (size_t i = 0; i < n; i++) { if ((unsigned char)s[i] < 32 || (unsigned char)s[i] > 126) return false; out[i] = s[i]; }
    out[n] = 0;
    return true;
}
/* Decimal of at most 10 digits into a uint32. */
static bool parse_u32(const char *s, size_t n, uint32_t *out)
{
    uint64_t v = 0;
    if (!n || n > 10) return false;
    for (size_t i = 0; i < n; i++) { if (s[i] < '0' || s[i] > '9') return false; v = v * 10 + (uint64_t)(s[i] - '0'); }
    if (v > UINT32_MAX) return false;
    *out = (uint32_t)v;
    return true;
}

/* ---- manifest ---- */
bool update_path_allowed(const char *path)
{
    size_t n = update_slen(path);
    if (n < 2 || n >= UPDATE_PATH_MAX || path[0] != '/' || path[n - 1] == '/') return false;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)path[i];
        if (c < 32 || c > 126 || c == '\\' || c == '*' || c == '?' || c == ':' || c == '"' || c == '<' || c == '>' || c == '|') return false;
        /* per component: "~" is the FAT alias marker (VMM~1.ELF names the
         * same file as a longer name), a trailing dot or space is dropped by
         * FAT lookups; both would slip past the prefix rules below */
        if (c == '~') return false;
        if (path[i] == '/') {
            size_t j = i + 1; while (j < n && path[j] != '/') j++;
            size_t len = j - i - 1;
            if (!len) return false;                                     /* "//" or a trailing "/" */
            if (path[i + 1] == '.' && (len == 1 || (len == 2 && path[i + 2] == '.'))) return false;
            if (path[j - 1] == '.' || path[j - 1] == ' ' || path[i + 1] == ' ') return false;
        }
    }
    /* a root-level file is never a system file (the loader lives in sectors) */
    { size_t k = 1; while (k < n && path[k] != '/') k++; if (k == n) return false; }
    /* <path>.cup is this module's own temporary name. */
    if (n > 4 && update_same_fold(path + n - 4, UPDATE_TEMP_SUFFIX)) return false;
    for (unsigned i = 0; i < sizeof(forbidden) / sizeof(*forbidden); i++) if (starts_fold(path, forbidden[i])) return false;
    return true;
}
/* One "key=value" or "file ..." line: [at, end) without the LF. */
static int header_line(struct update_header *h, const char *s, size_t n)
{
    const char *eq = 0;
    /* fx-updatedist (ciukios-update.md 14.3): no control byte in a header
     * line, so no signed manifest can begin with the NUL-terminated feed
     * signature domain and no feed can be read as a manifest. */
    for (size_t i = 0; i < n; i++) if ((unsigned char)s[i] < 0x20u || (unsigned char)s[i] == 0x7fu) return -FS_EINVAL;
    for (size_t i = 0; i < n; i++) if (s[i] == '=') { eq = s + i; break; }
    if (!eq) return -FS_EINVAL;
    size_t k = (size_t)(eq - s), v = n - k - 1;
    const char *val = eq + 1;
    if (k == 5 && !__builtin_memcmp(s, "title", 5)) return copy_field(h->title, sizeof(h->title), val, v) ? 0 : -FS_EINVAL;
    if (k == 10 && !__builtin_memcmp(s, "components", 10)) return copy_field(h->components, sizeof(h->components), val, v) ? 0 : -FS_EINVAL;
    if (k == 5 && !__builtin_memcmp(s, "apply", 5)) {
        if (h->classified || !((v == 4 && !__builtin_memcmp(val,"live",4)) ||
                              (v == 7 && !__builtin_memcmp(val,"restart",7)))) return -FS_EINVAL;
        h->classified = true; h->restart = v == 7; return 0;
    }
    if (k == 13 && !__builtin_memcmp(s, "restart_files", 13)) {
        if (h->restart_files != UINT32_MAX || !parse_u32(val,v,&h->restart_files)) return -FS_EINVAL;
        return 0;
    }
    if (k == 3 && !__builtin_memcmp(s, "cup", 3)) { uint32_t x; if (!parse_u32(val, v, &x)) return -FS_EINVAL; h->cup = x; return 0; }
    if (k == 7 && !__builtin_memcmp(s, "version", 7)) return copy_field(h->version, sizeof(h->version), val, v) ? 0 : -FS_EINVAL;
    if (k == 7 && !__builtin_memcmp(s, "created", 7)) return copy_field(h->created, sizeof(h->created), val, v) ? 0 : -FS_EINVAL;
    if (k == 17 && !__builtin_memcmp(s, "base_image_sha256", 17)) {
        if (!copy_field(h->base_image, sizeof(h->base_image), val, v)) return -FS_EINVAL;
        return update_same(h->base_image, "unknown") || update_hex_text(h->base_image, 64) ? 0 : -FS_EINVAL;
    }
    if (k == 13 && !__builtin_memcmp(s, "base_identity", 13)) {
        /* L3: a package always names the installed version it was built for. */
        if (!copy_field(h->base_identity, sizeof(h->base_identity), val, v)) return -FS_EINVAL;
        return update_hex_text(h->base_identity, 64) ? 0 : -FS_EINVAL;
    }
    if (k == 15 && !__builtin_memcmp(s, "target_identity", 15)) {
        if (!copy_field(h->target_identity, sizeof(h->target_identity), val, v)) return -FS_EINVAL;
        return update_hex_text(h->target_identity, 64) ? 0 : -FS_EINVAL;
    }
    /* fx-layout-exec: one package installs the bridge and asks for the
     * migration; a kernel without the executor ignores the key. */
    if (k == 10 && !__builtin_memcmp(s, "capability", 10)) {
        if (v == 21 && !__builtin_memcmp(val, "layout-migration=nlm1", 21)) h->layout_migration = true;
        return 0;
    }
    return 0; /* unknown keys are for newer tools; the signature covers them */
}
/* One space-separated field: [*w, *w + k) with the cursor moved past it and
 * its separator; false when no separator (and so no later field) follows. */
static bool field(const char **w, size_t *left, size_t *k)
{
    *k = 0;
    while (*k < *left && (*w)[*k] != ' ') (*k)++;
    return *k < *left;
}
static void advance(const char **w, size_t *left, size_t k) { *w += k + 1; *left -= k + 1; }
static bool parse_sha(const char *w, size_t k, uint8_t out[32])
{
    if (k != 64) return false;
    for (unsigned i = 0; i < 32; i++) {
        int a = hexval(w[2 * i]), b = hexval(w[2 * i + 1]);
        if (a < 0 || b < 0) return false;
        out[i] = (uint8_t)(a << 4 | b);
    }
    return true;
}
/* "file <replace|add|remove> <size> <sha256|-> <path>", and with cup=2
 * "file patch <size> <sha256> <base size> <base sha256> <delta size> <delta sha256> <path>" */
static int file_line(const char *s, size_t n, uint32_t cup, struct update_entry *e)
{
    size_t at = 5; /* after "file " */
    if (n < at) return -FS_EINVAL;
    const char *w = s + at; size_t left = n - at, k = 0;
    e->base_size = e->delta_size = 0;
    __builtin_memset(e->base_sha256, 0, 32); __builtin_memset(e->delta_sha256, 0, 32);
    bool more = field(&w, &left, &k);
    if (k == 7 && !__builtin_memcmp(w, "replace", 7)) e->action = UPDATE_REPLACE;
    else if (k == 3 && !__builtin_memcmp(w, "add", 3)) e->action = UPDATE_ADD;
    else if (k == 6 && !__builtin_memcmp(w, "remove", 6)) e->action = UPDATE_REMOVE;
    else if (k == 5 && !__builtin_memcmp(w, "patch", 5) && cup >= 2) e->action = UPDATE_PATCH;
    else return -FS_EINVAL;
    if (!more) return -FS_EINVAL;
    advance(&w, &left, k);
    more = field(&w, &left, &k);
    if (!parse_u32(w, k, &e->size) || !more) return -FS_EINVAL;
    advance(&w, &left, k);
    more = field(&w, &left, &k);
    if (e->action == UPDATE_REMOVE) {
        if (k != 1 || w[0] != '-' || e->size) return -FS_EINVAL;
        __builtin_memset(e->sha256, 0, 32);
    } else if (!parse_sha(w, k, e->sha256)) return -FS_EINVAL;
    if (!more) return -FS_EINVAL;
    advance(&w, &left, k);
    if (e->action == UPDATE_PATCH) {
        /* The base the delta was built against and the delta itself, both
         * covered by the manifest's signature. A delta is at least its header. */
        more = field(&w, &left, &k);
        if (!parse_u32(w, k, &e->base_size) || !more) return -FS_EINVAL;
        advance(&w, &left, k);
        more = field(&w, &left, &k);
        if (!parse_sha(w, k, e->base_sha256) || !more) return -FS_EINVAL;
        advance(&w, &left, k);
        more = field(&w, &left, &k);
        if (!parse_u32(w, k, &e->delta_size) || !more || e->delta_size < UPDATE_DELTA_HEADER) return -FS_EINVAL;
        advance(&w, &left, k);
        more = field(&w, &left, &k);
        if (!parse_sha(w, k, e->delta_sha256) || !more) return -FS_EINVAL;
        advance(&w, &left, k);
    }
    if (!left || left >= sizeof(e->path)) return -FS_ENAMETOOLONG;
    if (!copy_field(e->path, sizeof(e->path), w, left)) return -FS_EINVAL;
    return update_path_allowed(e->path) ? 0 : -FS_EACCES;
}
bool update_restart_path(const char *path)
{
    if (update_same_fold(path,"/System/SFC.LST") || update_same_fold(path,"/System/BUILD.TXT")) return false;
    size_t path_bytes=update_slen(path);
    /* dosvm_disk.c retains base_open until disk close; the live census sees
     * that exact VFS object, including immutable BASES images. */
    if(starts_fold(path,"/System/DOS") && path[11]=='/' && path_bytes>=4 &&
       update_same_fold(path+path_bytes-4,".img"))return false;
    /* fx-kmod KM16: kernel module files (.CKM) apply at restart, together with their kernel. */
    static const char *const driver_suffix[]={".sys",".vxd",".drv",".ko",".ckm"};
    for(unsigned i=0;i<sizeof(driver_suffix)/sizeof(*driver_suffix);i++) {
        size_t bytes=update_slen(driver_suffix[i]);
        if(path_bytes>=bytes && update_same_fold(path+path_bytes-bytes,driver_suffix[i]))return true;
    }
    static const char *const live[] = { "/Programs", "/Library", "/Help", "/Documents",
        "/System/assets", "/System/icons", "/System/licenses", "/System/help", "/System/docs",
        "/System/fonts", "/System/soundfonts", "/System/Win32", "/System/NetSurf",
        "/System/Cursors", "/System/Sounds", "/System/Wallpapers", "/System/hwids" };
    for (unsigned i=0;i<sizeof(live)/sizeof(*live);i++) if (starts_fold(path,live[i]) && path[update_slen(live[i])]=='/') return false;
    if (starts_fold(path,"/Windows") && path[8]=='/') {
        size_t n=update_slen(path);
        static const char *const suffix[] = { ".sys", ".vxd", ".drv", ".ini", ".dat", ".cfg" };
        for (unsigned i=0;i<sizeof(suffix)/sizeof(*suffix);i++)
            if (n>=4 && update_same_fold(path+n-4,suffix[i])) return true;
        return false;
    }
    return true;
}
int update_manifest_parse(const char *text, size_t n, struct update_header *out)
{
    __builtin_memset(out, 0, sizeof(*out));
    if (!text || !n || n > UPDATE_MANIFEST_MAX || text[n - 1] != '\n') return -FS_EINVAL;
    out->restart_files = UINT32_MAX;
    uint32_t restart_files = 0;
    size_t at = 0; bool files = false; uint64_t payload = 0;
    while (at < n) {
        size_t end = at;
        while (end < n && text[end] != '\n') end++;
        if (end == n) return -FS_EINVAL;
        size_t len = end - at;
        if (!len) return -FS_EINVAL;
        if (len >= 5 && !__builtin_memcmp(text + at, "file ", 5)) {
            struct update_entry e;
            int r = file_line(text + at, len, out->cup, &e);
            if (r) return r;
            if (!files) { files = true; out->first_file = at; }
            if (out->files == UPDATE_FILES_MAX) return -FS_EFBIG;
            out->files++;
            if (update_restart_path(e.path)) restart_files++;
            payload += update_entry_payload(&e);
            if (payload > UINT32_MAX) return -FS_EFBIG;
        } else {
            if (files) return -FS_EINVAL; /* header lines precede every file line */
            int r = header_line(out, text + at, len);
            if (r) return r;
        }
        at = end + 1;
    }
    if (out->cup < 1 || out->cup > UPDATE_CUP_MAX || !out->version[0] || !out->base_image[0] || !out->base_identity[0] || !out->target_identity[0] || !out->files)
        return -FS_EINVAL;
    if (out->classified && (out->restart_files != restart_files ||
        out->restart != (restart_files != 0 || out->layout_migration))) return -FS_EINVAL;
    if (!out->classified) { out->restart = true; out->restart_files = out->files; }
    if (!out->title[0]) __builtin_memcpy(out->title,"CiukiOS Update",14);
    return 0;
}
int update_manifest_entry(const char *text, size_t n, const struct update_header *h, unsigned index, struct update_entry *out)
{
    if (index >= h->files) return -FS_ENOENT;
    size_t at = h->first_file; unsigned i = 0; uint32_t offset = 0;
    while (at < n) {
        size_t end = at;
        while (end < n && text[end] != '\n') end++;
        int r = file_line(text + at, end - at, h->cup, out);
        if (r) return r;
        out->payload_offset = offset;
        if (i == index) return 0;
        offset += update_entry_payload(out);
        i++; at = end + 1;
    }
    return -FS_ENOENT;
}
/* fx-delta-update: the in-place publication rule (update.h). The loader
 * reads VMM.ELF and the CiukiDOS kernel straight from FAT, before any apply
 * can resume, so those two are never rewritten in place. */
uint64_t update_inplace_min_bytes = 8u << 20;
bool update_in_place(const char *path, uint32_t size)
{
    if ((uint64_t)size < update_inplace_min_bytes) return false;
    return !update_same_fold(path, "/System/VMM.ELF") && !update_same_fold(path, "/System/DOS/KERNEL.SYS") &&
           !update_same_fold(path, "/CiukiOS/System/VMM.ELF") && !update_same_fold(path, "/CiukiOS/System/DOS/KERNEL.SYS");
}
/* The payload bytes the manifest expects. */
uint32_t update_payload_total(const char *text, size_t n, const struct update_header *h)
{
    struct update_entry e; uint32_t total = 0;
    for (unsigned i = 0; i < h->files; i++) if (!update_manifest_entry(text, n, h, i, &e)) total += update_entry_payload(&e);
    return total;
}

/* ---- trial settings ---- */
void update_trial_defaults(struct update_trial *t)
{
    __builtin_memset(t, 0, sizeof(*t));
    t->fallback_boots = BOOTSTAT_UPDATE_DEFAULT_LIMIT;
}
bool update_trial_parse(const char *text, size_t n, struct update_trial *out)
{
    update_trial_defaults(out);
    size_t at = 0;
    if (n > 2048) return false;
    while (at < n) {
        size_t end = at;
        while (end < n && text[end] != '\n') end++;
        if (end == n) return false;
        size_t len = end - at;
        if (len && text[end - 1] == '\r') len--;
        if (!len || text[at] == '#' || text[at] == ';') { at = end + 1; continue; }
        const char *s = text + at, *eq = 0;
        for (size_t i = 0; i < len; i++) if (s[i] == '=') { eq = s + i; break; }
        if (!eq) return false;
        size_t k = (size_t)(eq - s), v = len - k - 1; const char *val = eq + 1; uint32_t x;
        if (k == 5 && !__builtin_memcmp(s, "trial", 5)) { if (v != 1 || (val[0] != '0' && val[0] != '1')) return false; out->trial = val[0] == '1'; }
        else if (k == 21 && !__builtin_memcmp(s, "update_fallback_boots", 21)) { if (!parse_u32(val, v, &x) || x < 1 || x > BOOTSTAT_UPDATE_LIMIT_MAX) return false; out->fallback_boots = (uint8_t)x; }
        else if (k == 14 && !__builtin_memcmp(s, "update_confirm", 14)) {
            if (v == 6 && !__builtin_memcmp(val, "manual", 6)) out->confirm_manual = true;
            else if (v == 7 && !__builtin_memcmp(val, "desktop", 7)) out->confirm_manual = false;
            else return false;
        }
        else if (k == 21 && !__builtin_memcmp(s, "fatal_restart_seconds", 21)) { if (!parse_u32(val, v, &x) || x > 3600) return false; out->fatal_restart_seconds = (uint16_t)x; }
        else if (k == 21 && !__builtin_memcmp(s, "boot_watchdog_seconds", 21)) { if (!parse_u32(val, v, &x) || x > 3600 || (x && x < 60)) return false; out->boot_watchdog_seconds = (uint16_t)x; }
        /* fx-ota-rt: the file is shared with the SSH lane (design 6.1): its one
         * documented key `ssh` (0/1, read by system_ssh_parse at boot) is
         * validated here and owned there. scripts/ciuki_ssh_setup.py writes
         * ssh=1 first; refusing it discarded the whole trial configuration. */
        else if (k == 3 && !__builtin_memcmp(s, "ssh", 3)) { if (v != 1 || (val[0] != '0' && val[0] != '1')) return false; }
        else return false; /* lead decision: netlog keeps its own netlog.cfg; no other foreign keys here */
        at = end + 1;
    }
    return true;
}

