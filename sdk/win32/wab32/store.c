/* wab32.dll: the CiukiOS Address Book store as Win32 programs see it.
 * SPDX-License-Identifier: LGPL-2.1-or-later
 *
 * The store is the one Mail and News, Find People and the Address Book use
 * (apps/files/people.c, apps/mail/wab.c, apps/mail/groups.c):
 * <AppData>\CiukiOS\Address Book\contacts.tsv ("CiukiOS Address Book 2",
 * name TAB e-mail TAB phone [TAB key=value...]) and groups.tsv ("CiukiOS
 * Address Book Groups 1", name TAB member...). Writers hold the same
 * <book>\.profile-lock directory as apps/control/profile_lock.h: a private
 * directory holding owner-<pid>-... with the pid is renamed into place, so
 * a native writer and a Win32 writer never interleave, and a lock left by a
 * dead process is reclaimed by either side. */
#include "internal.h"
extern BOOL W32API MoveFileA(const char *, const char *);
extern BOOL W32API RemoveDirectoryA(const char *);
extern BOOL W32API FindClose(HANDLE);
extern DWORD W32API GetCurrentProcessId(void);
extern DWORD W32API GetTickCount(void);
extern HANDLE W32API OpenProcess(DWORD, BOOL, DWORD);
extern LONG W32API RegOpenKeyExA(DWORD, const char *, DWORD, DWORD, DWORD *);
extern LONG W32API RegQueryValueExA(DWORD, const char *, void *, DWORD *, void *, DWORD *);
extern LONG W32API RegCloseKey(DWORD);

#define CONTACTS_HEADER "CiukiOS Address Book 3 next="
#define CONTACTS_HEADER_V2 "CiukiOS Address Book 2\n"
#define CONTACTS_HEADER_V1 "CiukiOS Address Book 1\n"
#define GROUPS_HEADER "CiukiOS Address Book Groups 2 next="
#define GROUPS_HEADER_V1 "CiukiOS Address Book Groups 1\n"
#define LINE_BYTES (336 + WAB_EXTRA)          /* id, three fields and the details of one contact */
#define GROUP_BYTES (WAB_MEMBERS * 257 + 112)
#define INVALID ((HANDLE)(intptr_t)-1)

static uint32_t slen(const char *s) { uint32_t n = 0; if (s) while (s[n]) n++; return n; }
static int scopy(char *d, uint32_t cap, const char *s)
{
    uint32_t n = slen(s);
    if (n >= cap) return -1;
    wab_bytes_copy(d, s, n + 1);
    return 0;
}
static int sjoin(char *d, uint32_t cap, const char *a, const char *b)
{
    uint32_t x = slen(a), y = slen(b);
    if (x + y + 2 > cap) return -1;
    wab_bytes_copy(d, a, x);
    uint32_t o = x;
    if (o && d[o - 1] != '\\') d[o++] = '\\';
    wab_bytes_copy(d + o, b, y + 1);
    return 0;
}
static int sequal(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int sequal_fold(const char *a, const char *b) { while (*a && lower(*a) == lower(*b)) { a++; b++; } return lower(*a) == lower(*b); }
static void decimal(char *out, uint32_t v) { char t[12]; int n = 0; do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v); int i = 0; while (n) out[i++] = t[--n]; out[i] = 0; }
/* A stored entry id: 1..WAB_ID_MAX in decimal, no leading zero; the first byte after it in *end. */
static int id_parse(const char *s, uint32_t *out, const char **end)
{
    uint64_t v = 0; const char *p = s;
    if (*p < '1' || *p > '9') return 0;
    for (; *p >= '0' && *p <= '9'; p++) { v = v * 10 + (uint64_t)(*p - '0'); if (v > WAB_ID_MAX) return 0; }
    *out = (uint32_t)v; *end = p;
    return 1;
}
/* The header of a file (version 3 / 2 with "next=<id>\n", else the older ones): the version and the first record. */
static int header_version(const char *data, uint32_t n, const char *current, const char *older, int older_version, uint32_t *next, uint32_t *start)
{
    uint32_t h = slen(current), k = slen(older); const char *end;
    if (n > h && wab_bytes_equal(data, current, h) && id_parse(data + h, next, &end) && *end == '\n') { *start = (uint32_t)(end + 1 - data); return older_version + 1; }
    if (n >= k && wab_bytes_equal(data, older, k)) { *start = k; return older_version; }
    return 0;
}

/* ---- location ---- */
void wab_make_dirs(char *path)
{
    for (uint32_t i = 3; ; i++) {
        if (path[i] && path[i] != '\\') continue;
        char c = path[i]; path[i] = 0;
        CreateDirectoryA(path, 0);
        path[i] = c;
        if (!c) break;
    }
}
/* CSIDL_APPDATA as sdk/win32/shell/folders.c resolves it: the user's
 * Shell Folders value, else USERPROFILE\Application Data, else the
 * Windows 98 single-user folder; then CiukiOS\Address Book below it. */
int wab_store_path(char out[260])
{
    char base[260]; DWORD type = 0, n = sizeof(base), key;
    base[0] = 0;
    if (!RegOpenKeyExA(0x80000001u, "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders", 0, 1, &key)) {
        if (RegQueryValueExA(key, "AppData", 0, &type, base, &n) || type != 1 || n < 4 || n > 260 || base[n - 1] || base[1] != ':') base[0] = 0;
        RegCloseKey(key);
    }
    if (!base[0]) {
        char root[200]; DWORD r = GetEnvironmentVariableA("USERPROFILE", root, sizeof(root));
        if (r >= 4 && r < sizeof(root) && root[1] == ':') {
            for (DWORD i = 0; i < r; i++) if (root[i] == '/') root[i] = '\\';
            while (r > 3 && root[r - 1] == '\\') root[--r] = 0;
            if (sjoin(base, sizeof(base), root, "Application Data")) base[0] = 0;
        }
    }
    if (!base[0]) scopy(base, sizeof(base), "C:\\WINDOWS\\Application Data");
    if (sjoin(out, 260, base, "CiukiOS\\Address Book")) return -1;
    wab_make_dirs(out);
    return 0;
}

/* ---- files ---- */
HRESULT wab_read_file(const char *path, char **data, uint32_t *size, uint32_t limit)
{
    *data = 0; *size = 0;
    HANDLE h = CreateFileA(path, 0x80000000u, 3, 0, 3, 0x80, 0);
    if (h == INVALID) { DWORD e = GetLastError(); return e == 2 || e == 3 ? S_OK : MAPI_E_NO_ACCESS; }
    DWORD n = GetFileSize(h, 0), got = 0;
    if (n == 0xffffffffu || n > limit) { CloseHandle(h); return MAPI_E_TOO_BIG; }
    char *p = wab_heap(n + 1);
    if (!p) { CloseHandle(h); return MAPI_E_NOT_ENOUGH_MEMORY; }
    BOOL ok = !n || (ReadFile(h, p, n, &got, 0) && got == n);
    CloseHandle(h);
    if (!ok) { wab_heap_free(p); return MAPI_E_CALL_FAILED; }
    p[n] = 0; *data = p; *size = n;
    return S_OK;
}
HRESULT wab_write_file(const char *path, const void *data, uint32_t n)
{
    HANDLE h = CreateFileA(path, 0x40000000u, 0, 0, 2, 0x80, 0);   /* CREATE_ALWAYS: an existing file is overwritten */
    if (h == INVALID) return MAPI_E_NO_ACCESS;
    DWORD done = 0;
    BOOL ok = (!n || (WriteFile(h, data, n, &done, 0) && done == n)) && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileA(path); return MAPI_E_CALL_FAILED; }
    return S_OK;
}
static int text_clean(const char *s) { for (; *s; s++) if ((unsigned char)*s < 32 || *s == 127) return 0; return 1; }
static int extra_clean(const char *s)
{
    for (const char *p = s; *p; p++) {
        if (*p == '\t') { if (p == s || !p[1] || p[1] == '\t') return 0; continue; }
        if ((unsigned char)*p < 32 || *p == 127) return 0;
    }
    return 1;
}
static HRESULT parse_contacts(char *data, uint32_t n, struct wab_store *s)
{
    for (uint32_t i = 0; i < n; i++) if (!data[i]) return MAPI_E_CALL_FAILED;
    uint32_t start = 0, next = 0;
    int version = header_version(data, n, CONTACTS_HEADER, CONTACTS_HEADER_V2, 2, &next, &start);
    if (!version && n >= slen(CONTACTS_HEADER_V1) && wab_bytes_equal(data, CONTACTS_HEADER_V1, slen(CONTACTS_HEADER_V1))) { version = 1; start = slen(CONTACTS_HEADER_V1); }
    if (!version) return MAPI_E_CALL_FAILED;
    uint32_t lines = 0;
    for (uint32_t i = 0; i < n; i++) lines += data[i] == '\n';
    if (lines > WAB_CONTACTS + 1) return MAPI_E_TOO_BIG;
    s->rec = wab_heap((lines ? lines : 1) * (uint32_t)sizeof(struct wab_rec));
    if (!s->rec) return MAPI_E_NOT_ENOUGH_MEMORY;
    for (char *p = data + start, *end = data + n; p < end;) {
        char *nl = p; while (nl < end && *nl != '\n') nl++;
        if (nl == end) return MAPI_E_CALL_FAILED;
        *nl = 0;
        uint32_t id = s->contacts + 1;                 /* versions 1 and 2: the position (the one-time migration) */
        if (version == 3) {
            const char *after;
            if (!id_parse(p, &id, &after) || *after != '\t' || id >= next) return MAPI_E_CALL_FAILED;
            for (unsigned k = 0; k < s->contacts; k++) if (s->rec[k].id == id) return MAPI_E_CALL_FAILED;
            p = (char *)after + 1;
        }
        char *email = p; while (*email && *email != '\t') email++;
        if (!*email) return MAPI_E_CALL_FAILED;
        *email++ = 0;
        char *phone = email; while (*phone && *phone != '\t') phone++;
        if (!*phone) return MAPI_E_CALL_FAILED;
        *phone++ = 0;
        char *extra = 0;
        if (version >= 2) { extra = phone; while (*extra && *extra != '\t') extra++; if (*extra) { *extra++ = 0; if (!*extra) return MAPI_E_CALL_FAILED; } else extra = 0; }
        struct wab_rec *r = &s->rec[s->contacts];
        if (!*p || scopy(r->name, sizeof(r->name), p) || scopy(r->email, sizeof(r->email), email) || scopy(r->phone, sizeof(r->phone), phone)
            || scopy(r->extra, sizeof(r->extra), extra ? extra : "") || !text_clean(r->name) || !text_clean(r->email) || !text_clean(r->phone) || !extra_clean(r->extra))
            return MAPI_E_CALL_FAILED;
        r->id = id;
        s->contacts++;
        p = nl + 1;
    }
    s->next_id = version == 3 ? next : s->contacts + 1;
    return S_OK;
}
static HRESULT parse_groups(char *data, uint32_t n, struct wab_store *s)
{
    uint32_t start = 0, next = 0;
    int version = header_version(data, n, GROUPS_HEADER, GROUPS_HEADER_V1, 1, &next, &start);
    if (!version) return MAPI_E_CALL_FAILED;
    s->grp = wab_heap(WAB_GROUPS * (uint32_t)sizeof(struct wab_grp));
    if (!s->grp) return MAPI_E_NOT_ENOUGH_MEMORY;
    for (char *p = data + start, *end = data + n; p < end;) {
        char *nl = p; while (nl < end && *nl != '\n') nl++;
        if (nl == end) return MAPI_E_CALL_FAILED;
        *nl = 0;
        if (*p) {
            if (s->groups >= WAB_GROUPS) return MAPI_E_TOO_BIG;
            struct wab_grp *g = &s->grp[s->groups];
            g->id = s->groups + 1;
            if (version == 2) {
                const char *after;
                if (!id_parse(p, &g->id, &after) || *after != '\t' || g->id >= next) return MAPI_E_CALL_FAILED;
                for (unsigned k = 0; k < s->groups; k++) if (s->grp[k].id == g->id) return MAPI_E_CALL_FAILED;
                p = (char *)after + 1;
            }
            unsigned k = 0;
            for (char *field = p;;) {
                char *tab = field; while (*tab && *tab != '\t') tab++;
                char c = *tab; *tab = 0;
                if (!k) { if (!*field || scopy(g->name, sizeof(g->name), field)) return MAPI_E_CALL_FAILED; }
                else if (*field) { if (g->count >= WAB_MEMBERS || scopy(g->member[g->count], 256, field)) return MAPI_E_CALL_FAILED; g->count++; }
                k++;
                if (!c) break;
                field = tab + 1;
            }
            s->groups++;
        }
        p = nl + 1;
    }
    s->next_group = version == 2 ? next : s->groups + 1;
    return S_OK;
}
void wab_store_free(struct wab_store *s)
{
    wab_heap_free(s->rec); wab_heap_free(s->grp);
    s->rec = 0; s->grp = 0; s->contacts = s->groups = 0;
}
HRESULT wab_store_load(const char *dir, struct wab_store *s)
{
    s->contacts = s->groups = 0; s->rec = 0; s->grp = 0; s->next_id = s->next_group = 1;
    char path[300]; char *data; uint32_t n;
    if (sjoin(path, sizeof(path), dir, "contacts.tsv")) return MAPI_E_INVALID_PARAMETER;
    HRESULT hr = wab_read_file(path, &data, &n, (WAB_CONTACTS + 1) * LINE_BYTES);
    if (!hr && data) { hr = parse_contacts(data, n, s); wab_heap_free(data); }
    if (!hr && !s->rec && !(s->rec = wab_heap(sizeof(struct wab_rec)))) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    if (!hr) {
        if (sjoin(path, sizeof(path), dir, "groups.tsv")) hr = MAPI_E_INVALID_PARAMETER;
        else if (!(hr = wab_read_file(path, &data, &n, WAB_GROUPS * GROUP_BYTES + 64)) && data) { hr = parse_groups(data, n, s); wab_heap_free(data); }
    }
    if (!hr && !s->grp && !(s->grp = wab_heap(WAB_GROUPS * (uint32_t)sizeof(struct wab_grp)))) hr = MAPI_E_NOT_ENOUGH_MEMORY;
    if (hr) wab_store_free(s);
    return hr;
}

/* ---- the profile lock (apps/control/profile_lock.h) ---- */
static void lock_names(const char *dir, char *lock, char *candidate, char *owner_name, DWORD pid, DWORD tick)
{
    char n1[12], n2[12]; decimal(n1, pid); decimal(n2, tick);
    char leaf[64] = ".lock-w32-"; uint32_t o = slen(leaf);
    for (char *p = n1; *p; p++) leaf[o++] = *p;
    leaf[o++] = '-';
    for (char *p = n2; *p; p++) leaf[o++] = *p;
    leaf[o] = 0;
    sjoin(lock, 300, dir, ".profile-lock");
    sjoin(candidate, 300, dir, leaf);
    char name[64] = "owner-"; o = slen(name);
    for (char *p = n1; *p; p++) name[o++] = *p;
    for (const char *p = "-w32-"; *p; p++) name[o++] = *p;
    for (char *p = n2; *p; p++) name[o++] = *p;
    name[o] = 0;
    scopy(owner_name, 64, name);
}
/* A lock whose owner process is gone is removed, as the native side does. */
static void reclaim_stale(const char *lock)
{
    char pattern[320], path[600];
    if (sjoin(pattern, sizeof(pattern), lock, "owner-*")) return;
    WIN32_FIND_DATAA f; HANDLE h = FindFirstFileA(pattern, &f);
    if (h == INVALID) return;
    do {
        if (sjoin(path, sizeof(path), lock, f.name)) continue;
        char *data; uint32_t n; DWORD pid = 0;
        if (wab_read_file(path, &data, &n, 64) || !data) continue;
        for (char *p = data; *p >= '0' && *p <= '9'; p++) pid = pid * 10 + (DWORD)(*p - '0');
        wab_heap_free(data);
        if (!pid) continue;
        HANDLE process = OpenProcess(0x400, 0, pid);
        if (process) { CloseHandle(process); continue; }
        if (GetLastError() == 87) { DeleteFileA(path); RemoveDirectoryA(lock); }
    } while (FindNextFileA(h, &f));
    FindClose(h);
}
HRESULT wab_store_lock(const char *dir, char owner[300])
{
    char lock[300], candidate[300], name[64], path[400];
    DWORD pid = GetCurrentProcessId();
    lock_names(dir, lock, candidate, name, pid, GetTickCount());
    if (!CreateDirectoryA(candidate, 0) || sjoin(path, sizeof(path), candidate, name)) return MAPI_E_NO_ACCESS;
    HANDLE h = CreateFileA(path, 0x40000000u, 0, 0, 1, 0x80, 0);
    char text[16]; decimal(text, pid); uint32_t n = slen(text); text[n++] = '\n';
    DWORD done = 0;
    BOOL ok = h != INVALID && WriteFile(h, text, n, &done, 0) && done == n && FlushFileBuffers(h);
    if (h != INVALID) CloseHandle(h);
    if (!ok) { DeleteFileA(path); RemoveDirectoryA(candidate); return MAPI_E_NO_ACCESS; }
    for (unsigned attempt = 0; attempt < 500; attempt++) {
        if (MoveFileA(candidate, lock)) { sjoin(owner, 300, lock, name); return S_OK; }
        if (attempt % 50 == 49) reclaim_stale(lock);
        Sleep(10);
    }
    DeleteFileA(path); RemoveDirectoryA(candidate);
    return MAPI_E_CALL_FAILED;   /* another writer kept the Address Book for 5 s */
}
void wab_store_unlock(const char *dir, const char *owner)
{
    char lock[300];
    DeleteFileA(owner);
    if (!sjoin(lock, sizeof(lock), dir, ".profile-lock")) RemoveDirectoryA(lock);
}

/* ---- saving (under the lock) ---- */
struct out { char *p; uint32_t n, cap; int bad; };
static void emit(struct out *o, const char *s)
{
    uint32_t k = slen(s);
    if (o->n + k + 1 > o->cap) { o->bad = 1; return; }
    wab_bytes_copy(o->p + o->n, s, k); o->n += k;
}
static HRESULT replace_file(const char *dir, const char *leaf, const char *data, uint32_t n)
{
    char path[300], temp[320], backup[320];
    if (sjoin(path, sizeof(path), dir, leaf) || scopy(temp, sizeof(temp), path) || scopy(backup, sizeof(backup), path)) return MAPI_E_INVALID_PARAMETER;
    uint32_t k = slen(path);
    wab_bytes_copy(temp + k, "-w32.tmp", 9); wab_bytes_copy(backup + k, "-w32.bak", 9);
    DeleteFileA(temp);
    HANDLE h = CreateFileA(temp, 0x40000000u, 0, 0, 1, 0x80, 0);
    if (h == INVALID) return MAPI_E_NO_ACCESS;
    DWORD done = 0;
    BOOL ok = (!n || (WriteFile(h, data, n, &done, 0) && done == n)) && FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) { DeleteFileA(temp); return MAPI_E_CALL_FAILED; }
    /* Windows 98 MoveFileEx cannot replace (ERROR_CALL_NOT_IMPLEMENTED), so
     * the old file is moved aside first and restored on failure. */
    DeleteFileA(backup);
    int had = GetFileAttributesA(path) != 0xffffffffu;
    if (had && !MoveFileA(path, backup)) { DeleteFileA(temp); return MAPI_E_NO_ACCESS; }
    if (!MoveFileA(temp, path)) { if (had) MoveFileA(backup, path); DeleteFileA(temp); return MAPI_E_NO_ACCESS; }
    if (had) DeleteFileA(backup);
    return S_OK;
}
HRESULT wab_store_save(const char *dir, const struct wab_store *s, int contacts, int groups)
{
    HRESULT hr = wab_store_save_only(dir, s, contacts, groups);
    char file[260];
    if (!hr && !wab_store_file(dir, file)) hr = wab_file_write_back(dir, s);   /* fx-gap61 round 4: a program's .wab file follows */
    return hr;
}
HRESULT wab_store_save_only(const char *dir, const struct wab_store *s, int contacts, int groups)
{
    HRESULT hr = S_OK;
    char number[12];
    if (contacts) {
        struct out o = {wab_heap(s->contacts * LINE_BYTES + 64), 0, s->contacts * LINE_BYTES + 64, 0};
        if (!o.p) return MAPI_E_NOT_ENOUGH_MEMORY;
        emit(&o, CONTACTS_HEADER); decimal(number, s->next_id); emit(&o, number); emit(&o, "\n");
        for (unsigned i = 0; i < s->contacts; i++) {
            const struct wab_rec *r = &s->rec[i];
            if (!r->name[0] || !text_clean(r->name) || !text_clean(r->email) || !text_clean(r->phone) || !extra_clean(r->extra)
                || !r->id || r->id >= s->next_id) { o.bad = 1; break; }
            for (unsigned j = 0; j < i; j++) if (s->rec[j].id == r->id) o.bad = 1;
            decimal(number, r->id); emit(&o, number); emit(&o, "\t");
            emit(&o, r->name); emit(&o, "\t"); emit(&o, r->email); emit(&o, "\t"); emit(&o, r->phone);
            if (r->extra[0]) { emit(&o, "\t"); emit(&o, r->extra); }
            emit(&o, "\n");
        }
        hr = o.bad ? MAPI_E_CALL_FAILED : replace_file(dir, "contacts.tsv", o.p, o.n);
        wab_heap_free(o.p);
        if (hr) return hr;
    }
    if (groups) {
        struct out o = {wab_heap(s->groups * GROUP_BYTES + 64), 0, s->groups * GROUP_BYTES + 64, 0};
        if (!o.p) return MAPI_E_NOT_ENOUGH_MEMORY;
        emit(&o, GROUPS_HEADER); decimal(number, s->next_group); emit(&o, number); emit(&o, "\n");
        for (unsigned i = 0; i < s->groups && !o.bad; i++) {
            const struct wab_grp *g = &s->grp[i];
            if (!g->name[0] || !text_clean(g->name) || !g->id || g->id >= s->next_group) { o.bad = 1; break; }
            for (unsigned j = 0; j < i; j++) if (sequal_fold(g->name, s->grp[j].name) || s->grp[j].id == g->id) o.bad = 1;
            decimal(number, g->id); emit(&o, number); emit(&o, "\t");
            emit(&o, g->name);
            for (unsigned m = 0; m < g->count; m++) { if (!g->member[m][0] || !text_clean(g->member[m])) o.bad = 1; emit(&o, "\t"); emit(&o, g->member[m]); }
            emit(&o, "\n");
        }
        hr = o.bad ? MAPI_E_CALL_FAILED : replace_file(dir, "groups.tsv", o.p, o.n);
        wab_heap_free(o.p);
    }
    return hr;
}

HRESULT wab_store_add_contact(struct wab_store *s, const struct wab_rec *r, unsigned *index)
{
    if (s->contacts >= WAB_CONTACTS || s->next_id > WAB_ID_MAX) return MAPI_E_TOO_BIG;
    struct wab_rec *grown = wab_heap((s->contacts + 1) * (uint32_t)sizeof(struct wab_rec));
    if (!grown) return MAPI_E_NOT_ENOUGH_MEMORY;
    wab_bytes_copy(grown, s->rec, s->contacts * (uint32_t)sizeof(struct wab_rec));
    wab_heap_free(s->rec); s->rec = grown;
    grown[s->contacts] = *r; grown[s->contacts].id = s->next_id++;
    *index = s->contacts++;
    return S_OK;
}
HRESULT wab_store_add_group(struct wab_store *s, unsigned *index)
{
    if (s->groups >= WAB_GROUPS || s->next_group > WAB_ID_MAX) return MAPI_E_TOO_BIG;
    struct wab_grp *g = &s->grp[s->groups];
    for (uint32_t i = 0; i < sizeof(*g); i++) ((uint8_t *)g)[i] = 0;
    g->id = s->next_group++;
    *index = s->groups++;
    return S_OK;
}

/* ---- contact record <-> properties ---- */
static const struct { const char *key; uint16_t id; } fields[] = {   /* apps/mail/wab.c wab_field_keys */
    {"first", 0x3a06}, {"last", 0x3a11}, {"middle", 0x3a44}, {"nick", 0x3a4f}, {"company", 0x3a16}, {"title", 0x3a17},
    {"dept", 0x3a18}, {"bphone", 0x3a08}, {"hphone", 0x3a09}, {"mobile", 0x3a1c}, {"fax", 0x3a24}, {"pager", 0x3a21},
    {"hstreet", 0x3a5d}, {"hcity", 0x3a59}, {"hregion", 0x3a5c}, {"hpostal", 0x3a5b}, {"hcountry", 0x3a5a},
    {"wstreet", 0x3a29}, {"wcity", 0x3a27}, {"wregion", 0x3a28}, {"wpostal", 0x3a2a}, {"wcountry", 0x3a26},
    {"hpage", 0x3a50}, {"wpage", 0x3a51}, {"notes", 0x3004}};
#define FIELDS (sizeof(fields) / sizeof(fields[0]))
#define VALUE 256
static int field_of(const char *key, uint32_t n)
{
    for (unsigned f = 0; f < FIELDS; f++) if (slen(fields[f].key) == n && wab_bytes_equal(fields[f].key, key, n)) return (int)f;
    return -1;
}
/* "x8000" (a string) or "l8000" (a long): the stored key of a named
 * property value; the id, or -1 for any other key. */
static int named_key(const char *k, uint32_t n)
{
    if (n != 5 || (k[0] != 'x' && k[0] != 'l')) return -1;
    uint32_t id = 0;
    for (uint32_t i = 1; i < 5; i++) {
        char c = k[i]; int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        if (v < 0) return -1;
        id = id << 4 | (uint32_t)v;
    }
    return id >= WAB_NAMED_FIRST && id <= WAB_NAMED_LAST ? (int)id : -1;
}
static void search_key(struct wab_bag *b, const char *email)
{
    uint8_t key[180]; uint32_t o = 0;
    for (const char *p = "SMTP:"; *p; p++) key[o++] = (uint8_t)*p;
    for (const char *p = email; *p && o + 1 < sizeof(key); p++) key[o++] = (uint8_t)(*p >= 'a' && *p <= 'z' ? *p - 32 : *p);
    key[o++] = 0;
    wab_bag_set_binary(b, PR_SEARCH_KEY, key, o);
}
HRESULT wab_rec_to_bag(const struct wab_rec *r, struct wab_bag *b)
{
    HRESULT hr = wab_bag_set_utf8(b, PR_DISPLAY_NAME, r->name);
    if (!hr) hr = wab_bag_set_long(b, PR_OBJECT_TYPE, MAPI_MAILUSER);
    if (!hr) hr = wab_bag_set_long(b, PR_DISPLAY_TYPE, DT_MAILUSER);
    char value[VALUE], emails[VALUE]; int phones = 0;
    emails[0] = 0;
    for (const char *s = r->extra; !hr && *s;) {
        const char *end = s; while (*end && *end != '\t') end++;
        const char *eq = s; while (eq < end && *eq != '=') eq++;
        if (eq < end) {
            uint32_t o = 0;
            for (const char *v = eq + 1; v < end && o + 1 < VALUE; v++) {
                if (*v == '\\' && v + 1 < end) { v++; value[o++] = *v == 'n' ? '\n' : *v == 't' ? ' ' : *v; }
                else value[o++] = *v;
            }
            value[o] = 0;
            int f = field_of(s, (uint32_t)(eq - s));
            if (f >= 0) { hr = wab_bag_set_utf8(b, PROP_TAG(PT_UNICODE, fields[f].id), value); phones |= fields[f].id == 0x3a08 || fields[f].id == 0x3a09 || fields[f].id == 0x3a1c; }
            else if (eq - s == 6 && wab_bytes_equal(s, "emails", 6)) scopy(emails, sizeof(emails), value);
            else if (named_key(s, (uint32_t)(eq - s)) >= 0) {                /* a named property (vcard.c names.tsv) */
                uint32_t id = (uint32_t)named_key(s, (uint32_t)(eq - s));
                if (*s == 'x') hr = wab_bag_set_utf8(b, PROP_TAG(PT_UNICODE, id), value);
                else { int32_t v = 0; int neg = value[0] == '-'; for (const char *d = value + neg; *d >= '0' && *d <= '9'; d++) v = v * 10 + (*d - '0'); hr = wab_bag_set_long(b, PROP_TAG(PT_LONG, id), neg ? -v : v); }
            }
        }
        s = *end ? end + 1 : end;
    }
    if (!hr && r->phone[0] && !phones) hr = wab_bag_set_utf8(b, PR_BUSINESS_TELEPHONE_NUMBER, r->phone);
    if (!hr && r->email[0]) {
        hr = wab_bag_set_utf8(b, PR_EMAIL_ADDRESS, r->email);
        if (!hr) hr = wab_bag_set_utf8(b, PR_ADDRTYPE, "SMTP");
        const char *list[32]; char split[VALUE]; unsigned n = 0;
        list[n++] = r->email;
        scopy(split, sizeof(split), emails);
        for (char *p = split; *p && n < 32;) {
            while (*p == ';' || *p == ' ') p++;
            if (!*p) break;
            char *start = p; while (*p && *p != ';') p++;
            char *e = p; while (e > start && e[-1] == ' ') e--;
            char c = *p; *e = 0;
            if (*start) list[n++] = start;
            if (c) p++;
        }
        static const char *const smtp[32] = {"SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP",
                                            "SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP","SMTP"};
        if (!hr) hr = wab_bag_set_mv_utf8(b, PR_CONTACT_EMAIL_ADDRESSES, list, n);
        if (!hr) hr = wab_bag_set_mv_utf8(b, PR_CONTACT_ADDRTYPES, smtp, n);
        if (!hr) hr = wab_bag_set_long(b, PR_CONTACT_DEFAULT_ADDRESS_INDEX, 0);
        if (!hr) search_key(b, r->email);
    }
    return hr;
}
/* UTF-8 text of a string property, cut at a character boundary; controls
 * become spaces except newlines when keep is set. */
static void text_of(const struct wab_bag *b, ULONG tag, char *out, uint32_t cap, int keep)
{
    out[0] = 0;
    const WCHAR *w = wab_bag_wstr(b, tag);
    if (!w) return;
    char *big = wab_heap(wab_wlen(w) * 3 + 4);
    if (!big) return;
    if (!wab_w_to_utf8(w, big, wab_wlen(w) * 3 + 4)) {
        uint32_t n = slen(big);
        if (n >= cap) { n = cap - 1; while (n && ((unsigned char)big[n] & 0xc0) == 0x80) n--; }
        wab_bytes_copy(out, big, n); out[n] = 0;
        for (char *p = out; *p; p++) if ((unsigned char)*p < 32 || *p == 127) { if (*p == '\r') *p = ' '; else if (!(keep && *p == '\n')) *p = ' '; }
    }
    wab_heap_free(big);
}
static void trim(char *s)
{
    uint32_t n = slen(s), i = 0;
    while (i < n && s[i] == ' ') i++;
    if (i) { wab_bytes_copy(s, s + i, n - i + 1); n -= i; }
    while (n && s[n - 1] == ' ') s[--n] = 0;
}
HRESULT wab_bag_to_rec(const struct wab_bag *b, struct wab_rec *r)
{
    for (uint32_t i = 0; i < sizeof(*r); i++) ((uint8_t *)r)[i] = 0;
    char (*value)[VALUE] = wab_heap(FIELDS * VALUE);
    if (!value) return MAPI_E_NOT_ENOUGH_MEMORY;
    HRESULT hr = S_OK;
    for (unsigned f = 0; f < FIELDS; f++) { text_of(b, PROP_TAG(PT_UNICODE, fields[f].id), value[f], VALUE, fields[f].id == 0x3004); trim(value[f]); }
    char email[160], emails[VALUE];
    text_of(b, PR_EMAIL_ADDRESS, email, sizeof(email), 0); trim(email);
    emails[0] = 0;
    const struct wab_prop *mv = wab_bag_find(b, PR_CONTACT_EMAIL_ADDRESSES);
    if (mv && PROP_TYPE(mv->tag) == PT_MV_UNICODE) {
        int32_t def = wab_bag_long(b, PR_CONTACT_DEFAULT_ADDRESS_INDEX, 0);
        const WCHAR *w = (const WCHAR *)mv->data; uint32_t o = 0;
        for (uint32_t i = 0; i < mv->count; i++, w += wab_wlen(w) + 1) {
            char item[160];
            if (wab_w_to_utf8(w, item, sizeof(item))) continue;
            trim(item);
            if (!item[0] || !text_clean(item)) continue;
            if (!email[0] && (int32_t)i == def) { scopy(email, sizeof(email), item); continue; }
            if (sequal_fold(item, email)) continue;
            uint32_t k = slen(item);
            if (o + k + 2 >= VALUE) break;
            if (o) emails[o++] = ';';
            wab_bytes_copy(emails + o, item, k + 1); o += k;
        }
    }
    char name[96];
    text_of(b, PR_DISPLAY_NAME, name, sizeof(name), 0); trim(name);
    const char *first = value[0], *last = value[1], *nick = value[3];
    if (!name[0] && (first[0] || last[0])) {
        uint32_t o = 0;
        for (const char *p = first; *p && o + 1 < sizeof(name); p++) name[o++] = *p;
        if (first[0] && last[0] && o + 1 < sizeof(name)) name[o++] = ' ';
        for (const char *p = last; *p && o + 1 < sizeof(name); p++) name[o++] = *p;
        while (o && ((unsigned char)name[o] & 0xc0) == 0x80) o--;
        name[o] = 0;
    }
    if (!name[0]) scopy(name, sizeof(name), nick[0] ? nick : email);
    trim(name);
    if (!name[0]) { wab_heap_free(value); return MAPI_E_INVALID_PARAMETER; }   /* an entry needs a name or an address */
    scopy(r->name, sizeof(r->name), name);
    scopy(r->email, sizeof(r->email), email);
    const char *phone = value[7][0] ? value[7] : value[8][0] ? value[8] : value[9];
    scopy(r->phone, sizeof(r->phone), phone);
    uint32_t o = 0;
    for (unsigned f = 0; f <= FIELDS; f++) {
        const char *key = f < 7 ? fields[f].key : f == 7 ? "emails" : fields[f - 1].key;
        const char *v = f < 7 ? value[f] : f == 7 ? emails : value[f - 1];
        if (!v[0]) continue;
        char escaped[VALUE * 2]; uint32_t e = 0;
        for (const unsigned char *s = (const void *)v; *s && e + 2 < sizeof(escaped); s++) {
            if (*s == '\\') { escaped[e++] = '\\'; escaped[e++] = '\\'; }
            else if (*s == '\n') { escaped[e++] = '\\'; escaped[e++] = 'n'; }
            else escaped[e++] = (char)(*s < 32 || *s == 127 ? ' ' : *s);
        }
        while (e && escaped[e - 1] == ' ') e--;
        escaped[e] = 0;
        if (!e) continue;
        uint32_t need = (o ? 1 : 0) + slen(key) + 1 + e;
        if (o + need + 1 > WAB_EXTRA) { hr = MAPI_E_TOO_BIG; break; }   /* the record's 1 KB of details */
        if (o) r->extra[o++] = '\t';
        for (const char *p = key; *p; p++) r->extra[o++] = *p;
        r->extra[o++] = '=';
        wab_bytes_copy(r->extra + o, escaped, e + 1); o += e;
    }
    /* Named property values (strings and longs) follow the fields: "x8000=text", "l8001=-5". */
    for (unsigned i = 0; !hr && i < b->n; i++) {
        ULONG tag = b->p[i].tag, id = PROP_ID(tag), type = PROP_TYPE(tag);
        if (id < WAB_NAMED_FIRST || id > WAB_NAMED_LAST || (type != PT_UNICODE && type != PT_LONG)) continue;
        static const char HEX[] = "0123456789abcdef";
        char key[6] = {type == PT_UNICODE ? 'x' : 'l', HEX[id >> 12 & 15], HEX[id >> 8 & 15], HEX[id >> 4 & 15], HEX[id & 15], 0};
        char escaped[VALUE * 2]; uint32_t e = 0;
        if (type == PT_LONG) {
            int32_t v = wab_bag_long(b, tag, 0); uint32_t u = v < 0 ? 0u - (uint32_t)v : (uint32_t)v; char t[12]; int k = 0;
            do { t[k++] = (char)('0' + u % 10); u /= 10; } while (u);
            if (v < 0) escaped[e++] = '-';
            while (k) escaped[e++] = t[--k];
        } else {
            text_of(b, tag, value[0], VALUE, 1);
            for (const unsigned char *s = (const void *)value[0]; *s && e + 2 < sizeof(escaped); s++) {
                if (*s == '\\') { escaped[e++] = '\\'; escaped[e++] = '\\'; }
                else if (*s == '\n') { escaped[e++] = '\\'; escaped[e++] = 'n'; }
                else escaped[e++] = (char)(*s < 32 || *s == 127 ? ' ' : *s);
            }
        }
        escaped[e] = 0;
        if (!e) continue;
        if (o + (o ? 1 : 0) + 5 + 1 + e + 1 > WAB_EXTRA) { hr = MAPI_E_TOO_BIG; break; }
        if (o) r->extra[o++] = '\t';
        wab_bytes_copy(r->extra + o, key, 5); o += 5; r->extra[o++] = '=';
        wab_bytes_copy(r->extra + o, escaped, e + 1); o += e;
    }
    wab_heap_free(value);
    return hr;
}
int wab_rec_equal(const struct wab_rec *a, const struct wab_rec *b)
{ return a->id == b->id && sequal(a->name, b->name) && sequal(a->email, b->email) && sequal(a->phone, b->phone) && sequal(a->extra, b->extra); }
void wab_member_split(const char *m, char *name, uint32_t ncap, char *addr, uint32_t acap)
{
    const char *lt = m; while (*lt && *lt != '<') lt++;
    if (*lt) {
        const char *gt = lt; while (*gt && *gt != '>') gt++;
        uint32_t n = (uint32_t)(gt - lt - 1);
        if (n >= acap) n = acap - 1;
        wab_bytes_copy(addr, lt + 1, n); addr[n] = 0; trim(addr);
        const char *s = m, *e = lt;
        while (s < e && (*s == ' ' || *s == '"')) s++;
        while (e > s && (e[-1] == ' ' || e[-1] == '"')) e--;
        n = (uint32_t)(e - s); if (n >= ncap) n = ncap - 1;
        wab_bytes_copy(name, s, n); name[n] = 0;
        if (!name[0]) scopy(name, ncap, addr);
    } else {
        uint32_t n = slen(m); if (n >= acap) n = acap - 1;
        wab_bytes_copy(addr, m, n); addr[n] = 0; trim(addr);
        scopy(name, ncap, addr);
    }
}

/* ---- entry identifiers ---- */
static const uint8_t ciuki_uid[16] = {'C', 'i', 'u', 'k', 'i', 'O', 'S', 'W', 'A', 'B', '-', 'E', 'I', 'D', '0', '1'};
static const uint8_t oneoff_uid[16] = {0x81, 0x2b, 0x1f, 0xa4, 0xbe, 0xa3, 0x10, 0x19, 0x9d, 0x6e, 0x00, 0xdd, 0x01, 0x0f, 0x54, 0x02};
/* An entry id names its object by the stable id (fx-gap61 round 4): bytes
 * 24..27 hold it, so an edit (a new name or address) keeps the entry id. */
void wab_eid_make(uint8_t out[WAB_EID_SIZE], unsigned kind, const struct wab_store *s, unsigned index)
{
    for (unsigned i = 0; i < WAB_EID_SIZE; i++) out[i] = 0;
    wab_bytes_copy(out + 4, ciuki_uid, 16);
    out[20] = (uint8_t)kind;
    uint32_t id = kind == WAB_EID_CONTACT ? s->rec[index].id : kind == WAB_EID_GROUP ? s->grp[index].id : 0;
    wab_bytes_copy(out + 24, &id, 4);
}
int wab_eid_kind(const uint8_t *e, ULONG cb)
{
    if (!e) return WAB_EID_NONE;
    if (cb >= 24 && wab_bytes_equal(e + 4, oneoff_uid, 16)) return WAB_EID_ONEOFF;
    if (cb != WAB_EID_SIZE || !wab_bytes_equal(e + 4, ciuki_uid, 16) || e[20] < WAB_EID_ROOT || e[20] > WAB_EID_TEMPLATE_DL) return WAB_EID_NONE;
    return e[20];
}
int wab_eid_find(const uint8_t *e, ULONG cb, const struct wab_store *s)
{
    int kind = wab_eid_kind(e, cb);
    if (kind != WAB_EID_CONTACT && kind != WAB_EID_GROUP) return -1;
    uint32_t id; wab_bytes_copy(&id, e + 24, 4);
    if (!id) return -1;
    unsigned n = kind == WAB_EID_CONTACT ? s->contacts : s->groups;
    for (unsigned i = 0; i < n; i++) if ((kind == WAB_EID_CONTACT ? s->rec[i].id : s->grp[i].id) == id) return (int)i;
    return -1;
}
HRESULT wab_oneoff_make(const WCHAR *name, const WCHAR *type, const WCHAR *address, int unicode, int no_rich, uint8_t **out, uint32_t *n)
{
    const WCHAR *parts[3] = {name, type, address};
    char *ansi[3] = {0, 0, 0};
    uint32_t size = 24;
    for (int i = 0; i < 3; i++) {
        if (unicode) size += (wab_wlen(parts[i]) + 1) * 2;
        else {
            int k = WideCharToMultiByte(0, 0, parts[i], -1, 0, 0, 0, 0);
            if (k <= 0 || !(ansi[i] = wab_heap((uint32_t)k + 1))) { for (int j = 0; j < i; j++) wab_heap_free(ansi[j]); return MAPI_E_NOT_ENOUGH_MEMORY; }
            WideCharToMultiByte(0, 0, parts[i], -1, ansi[i], k, 0, 0);
            size += slen(ansi[i]) + 1;
        }
    }
    uint8_t *e = wab_heap(size);
    HRESULT hr = e ? S_OK : MAPI_E_NOT_ENOUGH_MEMORY;
    if (e) {
        wab_bytes_copy(e + 4, oneoff_uid, 16);
        uint16_t flags = (uint16_t)((unicode ? 0x8000u : 0) | (no_rich ? 0x0001u : 0));
        wab_bytes_copy(e + 22, &flags, 2);
        uint32_t o = 24;
        for (int i = 0; i < 3; i++) {
            if (unicode) { uint32_t k = (wab_wlen(parts[i]) + 1) * 2; wab_bytes_copy(e + o, parts[i], k); o += k; }
            else { uint32_t k = slen(ansi[i]) + 1; wab_bytes_copy(e + o, ansi[i], k); o += k; }
        }
        *out = e; *n = size;
    }
    for (int i = 0; i < 3; i++) wab_heap_free(ansi[i]);
    return hr;
}
int wab_oneoff_parse(const uint8_t *e, ULONG cb, WCHAR **name, WCHAR **type, WCHAR **address)
{
    WCHAR **parts[3] = {name, type, address};
    for (int i = 0; i < 3; i++) *parts[i] = 0;
    if (wab_eid_kind(e, cb) != WAB_EID_ONEOFF || e[20] || e[21]) return -1;
    uint16_t flags; wab_bytes_copy(&flags, e + 22, 2);
    uint32_t o = 24;
    for (int i = 0; i < 3; i++) {
        uint32_t start = o;
        if (flags & 0x8000u) {
            while (o + 1 < cb && (e[o] || e[o + 1])) o += 2;
            if (o + 1 >= cb) goto bad;
            uint32_t chars = (o - start) / 2;
            WCHAR *w = wab_heap((chars + 1) * 2);
            if (!w) goto bad;
            wab_bytes_copy(w, e + start, chars * 2);
            *parts[i] = w; o += 2;
        } else {
            while (o < cb && e[o]) o++;
            if (o >= cb) goto bad;
            if (!(*parts[i] = wab_wdup_ansi((const char *)e + start))) goto bad;
            o++;
        }
    }
    return 0;
bad:
    for (int i = 0; i < 3; i++) { wab_heap_free(*parts[i]); *parts[i] = 0; }
    return -1;
}
