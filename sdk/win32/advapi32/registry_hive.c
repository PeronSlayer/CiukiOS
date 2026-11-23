/* fx-xf5: RegLoadKey, RegUnLoadKey, RegSaveKey and RegReplaceKey (A and W)
 * over the registry service's W32R_HIVE request (w32/server.h).
 *
 * The hive files are Windows 9x CREG files (SYSTEM.DAT/USER.DAT format,
 * libyal libcreg). The service (the SYSTEM registry broker) never opens a
 * path a program names. Round 3 (the Windows NT model, ReactOS CmLoadKey):
 * RegLoadKey opens the hive file and its <file>.LOG here, with this
 * process's own rights and view, and hands the open files to the service
 * with the request (ntdll w32_registry_hive_exchange, kernel call 101
 * CIUKI_SECURITY_SERVICE_FILE); the service reads and writes the hive
 * through them until it is unloaded. RegSaveKey and RegReplaceKey's files
 * are still written here. Windows 9x semantics (Win32 SDK, Windows 95/98 notes): no security
 * privileges; RegSaveKey fails with ERROR_REGISTRY_IO_FAILED when the file
 * exists and gives the new file the archive, hidden, read-only and system
 * attributes; RegLoadKey's file must exist (it is not created); RegRestoreKey is
 * unsupported (it stays the W21 ERROR_CALL_NOT_IMPLEMENTED stub). Sources
 * and decisions: docs/validation/fx-xf5.md.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 * Copyright 2026 CiukiOS contributors. */
#include "internal.h"
#ifdef W32_HOST_MODEL
#define IMPORT
#else
#define IMPORT __declspec(dllimport)
#endif
IMPORT void *W32API CreateFileW(const WCHAR *, uint32_t, uint32_t, void *, uint32_t, uint32_t, void *);
IMPORT int W32API ReadFile(void *, void *, uint32_t, uint32_t *, void *);
IMPORT int W32API WriteFile(void *, const void *, uint32_t, uint32_t *, void *);
IMPORT uint32_t W32API GetFileSize(void *, uint32_t *);
IMPORT int W32API CloseHandle(void *);
IMPORT int W32API FlushFileBuffers(void *);
IMPORT int W32API MoveFileW(const WCHAR *, const WCHAR *);
IMPORT int W32API DeleteFileW(const WCHAR *);
IMPORT uint32_t W32API GetFullPathNameW(const WCHAR *, uint32_t, WCHAR *, WCHAR **);
IMPORT uint32_t W32API GetFileAttributesW(const WCHAR *);
IMPORT int W32API SetFileAttributesW(const WCHAR *, uint32_t);
IMPORT uint32_t W32API GetLastError(void);
IMPORT uint32_t W32API GetTickCount(void);
/* ADVAPI32's seam to ntdll's w32_registry_hive_exchange (rpc.c): one
 * W32R_HIVE request with the Win32 file handles files[0] (the hive) and
 * files[1] (its log; 0 none) handed to the service first. */
uint32_t w32r_hive_exchange(const uint32_t files[2], const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used);

#define HIVE_WIDE 1024u               /* characters of each path buffer */
#define HIVE_INVALID ((void *)(intptr_t)-1)
#define HIVE_NO_FILE 0xffffffffu      /* GetFileAttributes failure */
/* FILE_ATTRIBUTE_READONLY | HIDDEN | SYSTEM | ARCHIVE: the Win32 SDK's
 * RegSaveKey, "Windows 95: The new file has the archive, hidden, read-only,
 * and system attributes" (NT: archive only). */
#define HIVE_SAVED 0x27u
#define HIVE_RW 0xc0000000u           /* GENERIC_READ | GENERIC_WRITE */
/* FILE_SHARE_READ | FILE_SHARE_DELETE: while the service holds a loaded
 * hive's files nobody else writes them (NT keeps a hive locked), readers
 * may read them and RegReplaceKey may rename them. */
#define HIVE_SHARE 5u
struct hive_io {
    WCHAR *full, *other, *hive, *temp, *backup;
    char *sub, *file;                 /* UTF-8 subkey and file path */
    uint8_t *request, *response, *tail;
    struct w32r_reply reply;
};
static struct hive_io *hive_open(void)
{
    uint32_t wide = 5u * HIVE_WIDE * sizeof(WCHAR), text = 2u * W32R_PATH;
    uint8_t *block = w32r_alloc(sizeof(struct hive_io) + wide + text + 2u * W32R_MAX);
    if (!block) return NULL;
    struct hive_io *io = (struct hive_io *)block; w32_fill(io, 0, sizeof(*io));
    WCHAR *w = (WCHAR *)(block + sizeof(*io));
    io->full = w; io->other = w + HIVE_WIDE; io->hive = w + 2 * HIVE_WIDE; io->temp = w + 3 * HIVE_WIDE; io->backup = w + 4 * HIVE_WIDE;
    io->sub = (char *)(block + sizeof(*io) + wide); io->file = io->sub + W32R_PATH;
    io->request = (uint8_t *)io->file + W32R_PATH; io->response = io->request + W32R_MAX;
    return io;
}
static uint32_t failure(uint32_t fallback) { uint32_t e = GetLastError(); return e ? e : fallback; }
static uint32_t wide_length(const WCHAR *s) { uint32_t n = 0; while (s[n]) n++; return n; }
/* One W32R_HIVE exchange; path is UTF-8 (the subkey), data the request
 * tail; with files, the open files go to the service first. */
static uint32_t hive_call(struct hive_io *io, uint32_t index, uint32_t key, const char *path, uint32_t type,
                          uint32_t access, uint32_t flags, const void *data, uint32_t n, const uint32_t *files)
{
    uint32_t path_bytes = w32_strlen(path) + 1;
    if (path_bytes > W32R_PATH || n > W32R_DATA || (!data && n)) return 87;
    struct w32r_request a = {W32R_VERSION, W32R_HIVE, key, index, type, access, flags, path_bytes, 1, n};
    uint8_t *body = io->request + sizeof(a);
    w32_copy(io->request, &a, sizeof(a)); w32_copy(body, path, path_bytes); body[path_bytes] = 0;
    if (n) w32_copy(body + path_bytes + 1, data, n);
    uint32_t used = 0, size = sizeof(a) + path_bytes + 1 + n;
    uint32_t e = files ? w32r_hive_exchange(files, io->request, size, io->response, W32R_MAX, &used)
                       : w32r_exchange(io->request, size, io->response, W32R_MAX, &used);
    if (e) return e;
    if (used < sizeof(io->reply)) return 13;
    w32_copy(&io->reply, io->response, sizeof(io->reply));
    io->tail = io->response + sizeof(io->reply);
    if (io->reply.version != W32R_VERSION || io->reply.name_bytes || io->reply.data_bytes > W32R_DATA ||
        used != sizeof(io->reply) + io->reply.data_bytes) return 13;
    return io->reply.error;
}
/* The reply's NUL-terminated UTF-8 path as a wide string. */
static uint32_t reply_path(struct hive_io *io, WCHAR *out)
{
    uint32_t n = io->reply.data_bytes;
    if (!n || io->tail[n - 1] || w32_strlen((const char *)io->tail) + 1 != n) return 13;
    if (w32r_from_utf8(NULL, 0, (const char *)io->tail, 1) >= HIVE_WIDE) return 206;
    w32r_from_utf8(out, HIVE_WIDE, (const char *)io->tail, 1); return 0;
}
static uint32_t full_path(const WCHAR *in, WCHAR *out)
{
    uint32_t n = GetFullPathNameW(in, HIVE_WIDE, out, NULL);
    if (!n) return failure(3);
    return n >= HIVE_WIDE ? 206 : 0;   /* ERROR_FILENAME_EXCED_RANGE */
}
static uint32_t utf8_of(const WCHAR *in, char *out) { return w32r_to_utf8(out, W32R_PATH, in, 1) ? 0 : 87; }
/* <file>.LOG, the name NT gives a hive's log (ReactOS CmpInitHiveFromFile). */
static uint32_t log_name(const WCHAR *file, WCHAR *out)
{
    uint32_t n = wide_length(file);
    if (n + 5 > HIVE_WIDE) return 206;
    for (uint32_t i = 0; i < n; i++) out[i] = file[i];
    out[n] = '.'; out[n + 1] = 'L'; out[n + 2] = 'O'; out[n + 3] = 'G'; out[n + 4] = 0;
    return 0;
}
/* Opens path for reading and writing with this process's rights. A file
 * with the read-only attribute (RegSaveKey's 0x27 hive) is opened as the
 * Windows 9x registry writes its read-only SYSTEM.DAT/USER.DAT: the
 * attribute is cleared for the open and set again at once; the open keeps
 * write access (the attribute is checked at open, not per write). */
static void *open_rw(const WCHAR *path, uint32_t disposition, uint32_t attributes, uint32_t *error)
{
    void *h = CreateFileW(path, HIVE_RW, HIVE_SHARE, NULL, disposition, attributes, NULL);
    if (h != HIVE_INVALID) return h;
    uint32_t e = failure(5), old = GetFileAttributesW(path);
    if (e == 5 && old != HIVE_NO_FILE && (old & 1u) && !(old & 0x10u) && SetFileAttributesW(path, old & ~1u)) {
        h = CreateFileW(path, HIVE_RW, HIVE_SHARE, NULL, disposition, attributes, NULL);
        if (h == HIVE_INVALID) e = failure(5);
        SetFileAttributesW(path, old);
        if (h != HIVE_INVALID) return h;
    }
    *error = e; return HIVE_INVALID;
}
/* RegLoadKey's files: the hive (it must exist) and its log, created hidden
 * when missing; a log that cannot be opened is left out, as NT tolerates
 * it (the hive is then written in place without one). */
static uint32_t open_files(struct hive_io *io, const WCHAR *file, void *h[2])
{
    uint32_t e = 0, ignored = 0;
    h[1] = HIVE_INVALID;
    h[0] = open_rw(file, 3, 0x80, &e);   /* OPEN_EXISTING */
    if (h[0] == HIVE_INVALID) return e;
    if (!log_name(file, io->temp)) h[1] = open_rw(io->temp, 4, 0x02, &ignored);   /* OPEN_ALWAYS, hidden */
    return 0;
}
static void close_files(void *h[2]) { for (unsigned i = 0; i < 2; i++) if (h[i] != HIVE_INVALID) CloseHandle(h[i]); }
static void handed(void *const h[2], uint32_t files[2])
{
    for (unsigned i = 0; i < 2; i++) files[i] = h[i] == HIVE_INVALID ? 0 : (uint32_t)(uintptr_t)h[i];
}
/* Reads a file into the service's stage for this process (RegReplaceKey's
 * new hive). */
static uint32_t stage_file(struct hive_io *io, const WCHAR *file, uint32_t *size)
{
    void *h = CreateFileW(file, 0x80000000u, 1, NULL, 3, 0x80, NULL);   /* GENERIC_READ, FILE_SHARE_READ, OPEN_EXISTING */
    if (h == HIVE_INVALID) return failure(2);
    uint32_t high = 0, n = GetFileSize(h, &high), e = 0;
    if (n == HIVE_NO_FILE && GetLastError()) e = failure(30);
    else if (high || n > W32R_HIVE_MAX) e = 8;
    else if (n < 32) e = 1009;   /* ERROR_BADDB: not a registry file */
    for (uint32_t at = 0; !e && at < n;) {
        uint32_t take = n - at, got = 0; if (take > W32R_DATA) take = W32R_DATA;
        /* the response buffer is free until the exchange, which copies the request first */
        if (!ReadFile(h, io->response, take, &got, NULL)) e = failure(30);
        else if (got != take) e = 30;   /* ERROR_READ_FAULT: the file changed size */
        else e = hive_call(io, W32R_HIVE_STAGE, 0, "", n, at, 0, io->response, take, NULL);
        at += take;
    }
    CloseHandle(h);
    if (!e) *size = n;
    return e;
}
/* A free name in final's folder: ~RG<n><suffix>. */
static uint32_t sibling(const WCHAR *final, WCHAR *out, const char *suffix, uint32_t seed)
{
    uint32_t n = wide_length(final), cut = n;
    while (cut && final[cut - 1] != '\\' && final[cut - 1] != '/') cut--;
    if (cut + 16 >= HIVE_WIDE) return 206;
    for (uint32_t i = 0; i < cut; i++) out[i] = final[i];
    for (uint32_t attempt = 0; attempt < 64; attempt++) {
        uint32_t v = seed + attempt * 0x9e3779b1u, at = cut;
        out[at++] = '~'; out[at++] = 'R'; out[at++] = 'G';
        for (int b = 20; b >= 0; b -= 4) out[at++] = (WCHAR)"0123456789ABCDEF"[(v >> b) & 15];
        for (const char *s = suffix; *s; s++) out[at++] = (WCHAR)*s;
        out[at] = 0;
        if (GetFileAttributesW(out) == HIVE_NO_FILE) return 0;
    }
    return 80;   /* ERROR_FILE_EXISTS */
}
/* Writes the staged image (size bytes) to the new file `final` through a
 * temporary file in the same folder, flushed, then renamed (RegSaveKey and
 * RegReplaceKey's backup never replace a file: an existing final fails with
 * `exists`). The new file gets `attributes` (0: as created) once its name
 * holds the complete image; a failure to set them is not the call's. A
 * log left under the new file's name by an earlier file of that name is
 * removed, as NT supersedes the log of a new hive (ReactOS
 * CmpOpenHiveFiles), so a later RegLoadKey never recovers it into this file. */
static uint32_t write_image(struct hive_io *io, uint32_t size, const WCHAR *final, uint32_t exists, uint32_t attributes)
{
    uint32_t seed = GetTickCount() ^ (uint32_t)(uintptr_t)io;
    uint32_t e = sibling(final, io->temp, ".TMP", seed); if (e) return e;
    void *h = CreateFileW(io->temp, 0x40000000u, 0, NULL, 1, 0x80, NULL);   /* GENERIC_WRITE, CREATE_NEW */
    if (h == HIVE_INVALID) return failure(1016);
    for (uint32_t at = 0; !e && at < size;) {
        uint32_t wrote = 0;
        e = hive_call(io, W32R_HIVE_READ, 0, "", 0, at, 0, NULL, 0, NULL);
        if (!e && (io->reply.count != size || !io->reply.data_bytes || io->reply.data_bytes > size - at)) e = 13;
        if (!e && (!WriteFile(h, io->tail, io->reply.data_bytes, &wrote, NULL) || wrote != io->reply.data_bytes)) e = failure(29);
        at += io->reply.data_bytes;
    }
    if (!e && !FlushFileBuffers(h)) e = failure(29);
    if (!CloseHandle(h) && !e) e = failure(29);
    if (e) { DeleteFileW(io->temp); return e; }
    if (GetFileAttributesW(final) != HIVE_NO_FILE) { DeleteFileW(io->temp); return exists; }
    if (!MoveFileW(io->temp, final)) { e = failure(1016); DeleteFileW(io->temp); return e == 80 || e == 183 ? exists : e; }
    if (attributes) SetFileAttributesW(final, attributes);
    if (!log_name(final, io->backup)) {
        uint32_t stale = GetFileAttributesW(io->backup);
        if (stale != HIVE_NO_FILE && !(stale & 0x10u)) { if (stale & 1u) SetFileAttributesW(io->backup, 0x80); DeleteFileW(io->backup); }
    }
    return 0;
}
/* MoveFile with Windows's result for a read-only file: CiukiOS's kernel
 * refuses to rename one (src/kernel/proc/posixpath.c), Windows does not, so
 * the attribute is cleared for the rename and set again on the new name.
 * 0 or the error. */
static uint32_t move_file(const WCHAR *from, const WCHAR *to)
{
    if (MoveFileW(from, to)) return 0;
    uint32_t e = failure(1016), old = GetFileAttributesW(from);
    if (e != 5 || old == HIVE_NO_FILE || !(old & 1u) || !SetFileAttributesW(from, old & ~1u)) return e;
    if (MoveFileW(from, to)) { SetFileAttributesW(to, old); return 0; }
    e = failure(1016); SetFileAttributesW(from, old); return e;
}
static int predefined_branch(uint32_t key)
{
    return key == 0x80000000u || key == 0x80000001u || key == 0x80000004u || key == 0x80000005u || key == 0x80000006u;
}

LONG W32API RegLoadKeyW(uint32_t key, const WCHAR *subkey, const WCHAR *file)
{
    /* HKEY_CLASSES_ROOT and HKEY_CURRENT_USER "cannot be specified" (the
     * hive goes at the top of HKLM or HKU); the file must be named. */
    if (!subkey || !*subkey || !file || !*file || predefined_branch(key)) return 87;
    struct hive_io *io = hive_open(); if (!io) return 8;
    void *h[2] = {HIVE_INVALID, HIVE_INVALID}; uint32_t files[2];
    uint32_t e = utf8_of(subkey, io->sub);
    if (!e) e = full_path(file, io->full);
    if (!e) e = utf8_of(io->full, io->file);
    if (!e) e = open_files(io, io->full, h);
    handed(h, files);
    if (!e) e = hive_call(io, W32R_HIVE_LOAD, key, io->sub, 0, 0, 0, io->file, w32_strlen(io->file) + 1, files);
    close_files(h);   /* the service keeps its own references */
    w32r_free(io); return (LONG)e;
}
LONG W32API RegUnLoadKeyW(uint32_t key, const WCHAR *subkey)
{
    if (!subkey || !*subkey || predefined_branch(key)) return 87;
    struct hive_io *io = hive_open(); if (!io) return 8;
    uint32_t e = utf8_of(subkey, io->sub);
    /* The service writes a changed hive through the files it holds, then
     * unloads it (NT: CmUnloadKey flushes, then closes the hive's files). */
    if (!e) e = hive_call(io, W32R_HIVE_UNLOAD, key, io->sub, 0, 0, 0, NULL, 0, NULL);
    if (!e && io->reply.disposition == W32R_HIVE_REOPEN) {
        /* Restored after a restart of the service: it holds no files; this
         * process (the loading account's) opens them again and hands them. */
        void *h[2] = {HIVE_INVALID, HIVE_INVALID}; uint32_t files[2];
        e = reply_path(io, io->hive);
        if (!e) e = open_files(io, io->hive, h);
        handed(h, files);
        if (!e) e = hive_call(io, W32R_HIVE_UNLOAD, key, io->sub, 0, 0, 1, NULL, 0, files);
        close_files(h);
    }
    if (!e && io->reply.disposition) e = 13;
    w32r_free(io); return (LONG)e;
}
LONG W32API RegSaveKeyW(uint32_t key, const WCHAR *file, void *security)
{
    (void)security;   /* Windows 95/98: security attributes are not supported */
    if (!file || !*file) return 87;
    struct hive_io *io = hive_open(); if (!io) return 8;
    uint32_t e = full_path(file, io->full);
    /* Windows 95: "If the file already exists, the function fails with the
     * ERROR_REGISTRY_IO_FAILED error" (NT: ERROR_ALREADY_EXISTS). */
    if (!e && GetFileAttributesW(io->full) != HIVE_NO_FILE) e = 1016;
    if (!e) e = hive_call(io, W32R_HIVE_SAVE, key, "", 0, 0, 0, NULL, 0, NULL);
    if (!e) e = write_image(io, io->reply.count, io->full, 1016, HIVE_SAVED);
    w32r_free(io); return (LONG)e;
}
LONG W32API RegReplaceKeyW(uint32_t key, const WCHAR *subkey, const WCHAR *new_file, const WCHAR *old_file)
{
    if (!new_file || !*new_file || !old_file || !*old_file) return 87;
    struct hive_io *io = hive_open(); if (!io) return 8;
    uint32_t size = 0, kind = 0, e = utf8_of(subkey, io->sub);
    int log_moved = 0;
    if (!e) e = full_path(new_file, io->full);
    if (!e) e = full_path(old_file, io->other);
    if (!e) e = hive_call(io, W32R_HIVE_REPLACE, key, io->sub, 0, 0, 0, NULL, 0, NULL);
    if (!e) kind = io->reply.disposition;
    if (!e && kind == W32R_HIVE_FILE) e = reply_path(io, io->hive);
    else if (!e && kind != W32R_HIVE_SYSTEM) e = 13;
    if (!e && GetFileAttributesW(io->other) != HIVE_NO_FILE) e = 183;   /* the backup is a new file */
    if (e) goto done;
    if (kind == W32R_HIVE_SYSTEM) {
        /* The machine hive: the backup is written now from the service's
         * memory; the new file is validated and kept by the service, which
         * loads it at its next start. */
        e = hive_call(io, W32R_HIVE_SAVE, W32R_HKLM, "", 0, 0, 0, NULL, 0, NULL);
        if (!e) e = write_image(io, io->reply.count, io->other, 183, 0);
        if (e) goto done;
        e = stage_file(io, io->full, &size);
        if (!e) e = hive_call(io, W32R_HIVE_REPLACE, key, io->sub, size, 0, 1, NULL, 0, NULL);
        if (e) DeleteFileW(io->other);
        goto done;
    }
    /* A loaded hive (Windows NT model): its file becomes the backup, the new
     * file takes its name and is what the next RegLoadKey of it reads; the
     * service's descriptors follow the renamed file, so the loaded keys keep
     * writing to the backup until they are unloaded. The hive's log follows
     * its file (a stale log under the backup's name is removed first). */
    e = stage_file(io, io->full, &size);
    if (!e) e = hive_call(io, W32R_HIVE_REPLACE, key, io->sub, size, 0, 1, NULL, 0, NULL);
    if (e) goto done;
    if (log_name(io->hive, io->temp) || log_name(io->other, io->backup)) { e = 206; goto done; }
    if ((e = move_file(io->hive, io->other))) goto done;
    if ((e = move_file(io->full, io->hive))) { move_file(io->other, io->hive); goto done; }
    if (GetFileAttributesW(io->temp) != HIVE_NO_FILE) {
        uint32_t stale = GetFileAttributesW(io->backup);
        if (stale != HIVE_NO_FILE) { if (stale & 1u) SetFileAttributesW(io->backup, 0x80); DeleteFileW(io->backup); }
        log_moved = !move_file(io->temp, io->backup);
    }
    e = utf8_of(io->other, io->file);
    if (!e) e = hive_call(io, W32R_HIVE_REPLACE, key, io->sub, 0, 0, 2, io->file, w32_strlen(io->file) + 1, NULL);
    if (e) {
        if (log_moved) move_file(io->backup, io->temp);
        move_file(io->hive, io->full); move_file(io->other, io->hive);
    }
done:
    w32r_free(io); return (LONG)e;
}

/* ANSI entry points: the code page conversion the other registry calls use
 * (w32r_to_utf8), then the wide call. */
static WCHAR *widen(const char *in, WCHAR *out, int *bad)
{
    if (!in) return NULL;
    char *text = w32r_alloc(W32R_PATH);
    if (!text || !w32r_to_utf8(text, W32R_PATH, in, 0) || w32r_from_utf8(NULL, 0, text, 1) >= HIVE_WIDE) *bad = 1;
    else w32r_from_utf8(out, HIVE_WIDE, text, 1);
    w32r_free(text); return out;
}
static WCHAR *wide_block(void) { return w32r_alloc(3u * HIVE_WIDE * sizeof(WCHAR)); }
LONG W32API RegLoadKeyA(uint32_t key, const char *subkey, const char *file)
{
    WCHAR *w = wide_block(); if (!w) return 8;
    int bad = 0; const WCHAR *s = widen(subkey, w, &bad), *f = widen(file, w + HIVE_WIDE, &bad);
    LONG e = bad ? 87 : RegLoadKeyW(key, s, f);
    w32r_free(w); return e;
}
LONG W32API RegUnLoadKeyA(uint32_t key, const char *subkey)
{
    WCHAR *w = wide_block(); if (!w) return 8;
    int bad = 0; const WCHAR *s = widen(subkey, w, &bad);
    LONG e = bad ? 87 : RegUnLoadKeyW(key, s);
    w32r_free(w); return e;
}
LONG W32API RegSaveKeyA(uint32_t key, const char *file, void *security)
{
    WCHAR *w = wide_block(); if (!w) return 8;
    int bad = 0; const WCHAR *f = widen(file, w, &bad);
    LONG e = bad ? 87 : RegSaveKeyW(key, f, security);
    w32r_free(w); return e;
}
LONG W32API RegReplaceKeyA(uint32_t key, const char *subkey, const char *new_file, const char *old_file)
{
    WCHAR *w = wide_block(); if (!w) return 8;
    int bad = 0; const WCHAR *s = widen(subkey, w, &bad);
    const WCHAR *nw = widen(new_file, w + HIVE_WIDE, &bad), *ow = widen(old_file, w + 2 * HIVE_WIDE, &bad);
    LONG e = bad ? 87 : RegReplaceKeyW(key, s, nw, ow);
    w32r_free(w); return e;
}
