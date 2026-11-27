/* SPDX-License-Identifier: MIT
 * fx-sshchk round 5: the Folder Options store, where Windows keeps it.
 *
 * Windows keeps the Explorer view settings of a user in that user's hive,
 * HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced, and the
 * shell reads them from there (Wine 10.0 dlls/shell32/shellord.c
 * SHGetSettings, "the registry path are for win98 (tested)"; ReactOS
 * dll/win32/shell32/wine/shellord.c SHGetSetSettings, SHGSS_GetSetAdv):
 *
 *   Hidden          REG_DWORD 1 show hidden files and folders (fShowAllObjects);
 *                   2 do not show them, system files shown (fShowSysFiles);
 *                   0 neither (Windows 98 "Do not show hidden or system files").
 *                   Written as 1 or 2 (ReactOS: fShowAllObjects ? 1 : 2).
 *   ShowSuperHidden REG_DWORD 1 show protected operating system files
 *                   (SHELLSTATE fShowSuperHidden); CiukiOS "Hide protected
 *                   operating system files" is its inverse.
 *   HideFileExt     REG_DWORD 1 hide known extensions (fShowExtensions inverted).
 *   ShowAttribCol   REG_DWORD 1 Attributes column in Details (fShowAttribCol).
 *   ShowCompColor   REG_DWORD 1 alternate NTFS colours (fShowCompColor).
 *
 * Two Folder Options choices live outside Advanced, as on Windows:
 *   Explorer\ShellState      REG_BINARY REGSHELLSTATE: DWORD cbSize (36) then
 *                            SHELLSTATE (Wine include/shlobj.h); the click style
 *                            is fDoubleClickInWebView (bit 5 of the first flag
 *                            word, 0 = single-click). Every other bit already in
 *                            the value is kept; the Advanced flags are mirrored.
 *   Explorer\CabinetState    "Settings" REG_BINARY CABINETSTATE (12 bytes,
 *                            nVersion 2, Wine shellord.c Read/WriteCabinetState);
 *                            "Open each folder in its own window" is
 *                            fNewWindowMode (bit 5 of the flag word).
 *
 * Files' Folder Options write these values, Files, the desktop and every
 * native Open/Save As and Browse For Folder dialog read them, and Win32
 * programs read them through Wine's SHELL32/COMDLG32: one store for both
 * front-ends. After a change Files asks the desktop to announce it
 * (DESK_SETTINGS_SHELLSTATE); the desktop sends DESK_SETTING_CHANGED to
 * every program, and USER32 turns it into WM_SETTINGCHANGE(0, "ShellState"),
 * as ReactOS SHGetSetSettings broadcasts after a write.
 *
 * Header-only, on the existing w32srv registry records (sdk/win32/include/
 * w32/server.h) through the caller's exchange function: Files and the
 * desktop pass fm_registry_exchange, libdeskui du_registry_exchange. */
#ifndef CIUKI_DESKTOP_EXPLORER_SETTINGS_H
#define CIUKI_DESKTOP_EXPLORER_SETTINGS_H
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include "../../sdk/win32/include/w32/server.h"

#define DESK_EXPLORER_KEY "Software\\Microsoft\\Windows\\CurrentVersion\\Explorer"
#define DESK_EXPLORER_ADVANCED DESK_EXPLORER_KEY "\\Advanced"
#define DESK_EXPLORER_CABINET DESK_EXPLORER_KEY "\\CabinetState"
#define DESK_EXPLORER_SHELLSTATE_BYTES 36u
#define DESK_EXPLORER_CABINET_BYTES 12u
/* SHELLSTATE first flag word (Wine include/shlobj.h bit order). */
#define DESK_SS_SHOWALLOBJECTS 0x0001u
#define DESK_SS_SHOWEXTENSIONS 0x0002u
#define DESK_SS_SHOWSYSFILES 0x0008u
#define DESK_SS_SHOWCOMPCOLOR 0x0010u
#define DESK_SS_DOUBLECLICKINWEBVIEW 0x0020u
#define DESK_SS_SHOWATTRIBCOL 0x0200u
#define DESK_SS_SHOWSUPERHIDDEN 0x8000u
#define DESK_CS_NEWWINDOWMODE 0x0020u

/* The Folder Options this store carries, as Files' model holds them (0/1). */
struct desk_explorer_view {
    int show_hidden;        /* Hidden 1 */
    int hide_system;        /* ShowSuperHidden 0 (Hidden 0 or 2 without ShowSuperHidden); 1 by default */
    int hide_extensions;    /* HideFileExt 1 */
    int attributes;         /* ShowAttribCol 1 */
    int single_click;       /* ShellState without fDoubleClickInWebView */
    int separate_windows;   /* CabinetState fNewWindowMode */
    int show_comp_color;    /* ShowCompColor (XP: on by default) */
};
typedef uint32_t (*desk_explorer_exchange)(const void *, uint32_t, void *, uint32_t, uint32_t *);
/* fx-sshchk round 6: the values a view uses before anything is stored:
 * Windows' Hidden 2 and ShowSuperHidden 0 ("Hide protected operating system
 * files" on); the other choices are Files' own defaults (all off). */
#define DESK_EXPLORER_VIEW_DEFAULTS {0, 1, 0, 0, 0, 0, 1}
/* files.view (apps/files/transfer.c) written before round 6 ("CiukiFilesView1"
 * and 4 or 6 digits) kept the earlier rule, under which "Show hidden files"
 * off also hid the hidden system items; round 6 appends a seventh digit, 1,
 * for the Windows rule (system_folders.h desk_view_hides). An older copy is
 * read so that the same items stay hidden: hide_system becomes 1 whenever
 * show_hidden was 0. */
static inline int desk_explorer_legacy_hide_system(int show_hidden, int hide_system)
{ return hide_system || !show_hidden; }

static inline uint32_t desk_explorer_le32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void desk_explorer_put_le32(uint8_t *p, uint32_t v)
{ for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (i * 8)); }

/* Win32 error -> negative errno, as Files' registry client maps them
 * (apps/files/operations.inc op_reg_error). */
static inline int desk_explorer_error(uint32_t e)
{
    switch (e) {
    case 0: return 0;
    case 2: case 3: case 259: return -ENOENT;
    case 5: return -EACCES;
    case 8: case 14: return -ENOMEM;
    case 19: return -EROFS;
    case 87: case 13: return -EINVAL;
    case 120: return -ENOSYS;
    case 1062: return -EPIPE;
    default: return -EIO;
    }
}
/* One request. key: a root or an open handle; name/data only where op takes
 * them. On success *reply holds the fixed record and up to cap value bytes
 * are copied to value (*got = their count). Frames stay small (4 KiB limit):
 * the wire and reply buffers carry only these short names and values. */
static inline int desk_explorer_call(desk_explorer_exchange x, unsigned op, uint32_t key, const char *path,
                                     const char *name, unsigned type, const void *data, unsigned bytes,
                                     struct w32r_reply *reply, void *value, unsigned cap, unsigned *got)
{
    if (!x) return -ENOSYS;
    size_t a = strlen(path) + 1, b = strlen(name) + 1;
    uint8_t wire[sizeof(struct w32r_request) + 160 + 32 + 64];
    uint8_t answer[sizeof(struct w32r_reply) + 32 + 64];
    if (a > 160 || b > 32 || bytes > 64) return -E2BIG;
    struct w32r_request q = {.version = W32R_VERSION, .op = op, .key = key,
        .type = op == W32R_SET ? type : 0, .access = op == W32R_CREATE ? 0x2001fu : 0x20019u,
        .path_bytes = (uint32_t)a, .name_bytes = (uint32_t)b, .data_bytes = bytes};
    memcpy(wire, &q, sizeof(q));
    memcpy(wire + sizeof(q), path, a);
    memcpy(wire + sizeof(q) + a, name, b);
    if (bytes) memcpy(wire + sizeof(q) + a + b, data, bytes);
    uint32_t used = 0;
    int e = desk_explorer_error(x(wire, (uint32_t)(sizeof(q) + a + b + bytes), answer, sizeof(answer), &used));
    if (e) return e == -EIO ? -EPIPE : e;   /* the exchange itself failed: the registry is unreachable */
    if (used < sizeof(*reply)) return -EINVAL;
    memcpy(reply, answer, sizeof(*reply));
    unsigned skip = reply->name_bytes ? reply->name_bytes + 1 : 0;
    if (reply->version != W32R_VERSION || used != sizeof(*reply) + skip + reply->data_bytes) return -EINVAL;
    e = desk_explorer_error(reply->error);
    if (e) return e;
    if (got) {
        *got = reply->data_bytes < cap ? reply->data_bytes : cap;
        if (*got) memcpy(value, answer + sizeof(*reply) + skip, *got);
    }
    return 0;
}
static inline void desk_explorer_close(desk_explorer_exchange x, uint32_t handle)
{ struct w32r_reply r; (void)desk_explorer_call(x, W32R_CLOSE, handle, "", "", 0, NULL, 0, &r, NULL, 0, NULL); }
/* 0 and the handle, or -errno (-ENOENT: the key does not exist; OPEN only). */
static inline int desk_explorer_key(desk_explorer_exchange x, unsigned op, const char *path, uint32_t *handle)
{
    struct w32r_reply r;
    int e = desk_explorer_call(x, op, W32R_HKCU, path, "", 0, NULL, 0, &r, NULL, 0, NULL);
    if (!e) *handle = r.key;
    return e;
}
/* A value of handle: 0 with its bytes, 1 absent, -errno otherwise. */
static inline int desk_explorer_value(desk_explorer_exchange x, uint32_t handle, const char *name,
                                      uint8_t *out, unsigned cap, unsigned *got, uint32_t *type)
{
    struct w32r_reply r;
    int e = desk_explorer_call(x, W32R_QUERY, handle, "", name, 0, NULL, 0, &r, out, cap, got);
    if (e == -ENOENT) return 1;
    if (!e) *type = r.type;
    return e;
}
/* A 4-byte flag (REG_DWORD, or REG_BINARY as Windows 9x hives often keep
 * these): 0 and its value, 1 absent or of another shape, -errno. */
static inline int desk_explorer_dword(desk_explorer_exchange x, uint32_t handle, const char *name, uint32_t *v)
{
    uint8_t data[8]; unsigned got = 0; uint32_t type = 0;
    int e = desk_explorer_value(x, handle, name, data, sizeof(data), &got, &type);
    if (e) return e;
    if (got != 4 || (type != 4 && type != 3)) return 1;
    *v = desk_explorer_le32(data);
    return 0;
}

/* Reads the user's Folder Options into v. 0: the store holds them (any of
 * the Advanced values; absent ones keep v's value); 1: it holds none
 * (v unchanged: the caller migrates or keeps its defaults); -EPIPE/-ENOSYS:
 * the registry cannot be reached; other -errno: it refused. */
static inline int desk_explorer_view_read(desk_explorer_exchange x, struct desk_explorer_view *v)
{
    uint32_t key = 0, hidden = 0, super = 0, ext = 0, attrib = 0, color = 0;
    int e = desk_explorer_key(x, W32R_OPEN, DESK_EXPLORER_ADVANCED, &key);
    if (e == -ENOENT) return 1;
    if (e) return e;
    int h = desk_explorer_dword(x, key, "Hidden", &hidden);
    int s = h < 0 ? h : desk_explorer_dword(x, key, "ShowSuperHidden", &super);
    int f = s < 0 ? s : desk_explorer_dword(x, key, "HideFileExt", &ext);
    int c = f < 0 ? f : desk_explorer_dword(x, key, "ShowAttribCol", &attrib);
    int t = c < 0 ? c : desk_explorer_dword(x, key, "ShowCompColor", &color);
    desk_explorer_close(x, key);
    if (t < 0) return t;
    if (h && s && f && c && t) return 1;
    struct desk_explorer_view out = *v;
    if (!h && hidden <= 2) {
        out.show_hidden = hidden == 1;
        /* Without ShowSuperHidden (a Windows 98 hive): 1 "Show all files" shows
         * the hidden system items too; 2 "Do not show hidden files" and 0 "Do
         * not show hidden or system files" hide them (round 6: items with the
         * system attribute alone are always shown, as Windows 2000 and later). */
        if (s) out.hide_system = hidden != 1;
    }
    if (!s) out.hide_system = !super;
    if (!f) out.hide_extensions = !!ext;
    if (!c) out.attributes = !!attrib;
    if (!t) out.show_comp_color = !!color;
    /* The click style and the window mode: their Windows values, when present and well formed. */
    uint8_t data[DESK_EXPLORER_SHELLSTATE_BYTES]; unsigned got = 0; uint32_t type = 0;
    if (!desk_explorer_key(x, W32R_OPEN, DESK_EXPLORER_KEY, &key)) {
        e = desk_explorer_value(x, key, "ShellState", data, sizeof(data), &got, &type);
        desk_explorer_close(x, key);
        if (!e && type == 3 && got == DESK_EXPLORER_SHELLSTATE_BYTES && desk_explorer_le32(data) == got)
            out.single_click = !(desk_explorer_le32(data + 4) & DESK_SS_DOUBLECLICKINWEBVIEW);
    }
    if (!desk_explorer_key(x, W32R_OPEN, DESK_EXPLORER_CABINET, &key)) {
        e = desk_explorer_value(x, key, "Settings", data, sizeof(data), &got, &type);
        desk_explorer_close(x, key);
        if (!e && type == 3 && got == DESK_EXPLORER_CABINET_BYTES && (unsigned)(data[0] | data[1] << 8) == got)
            out.separate_windows = !!(desk_explorer_le32(data + 4) & DESK_CS_NEWWINDOWMODE);
    }
    *v = out;
    return 0;
}

static inline int desk_explorer_set(desk_explorer_exchange x, uint32_t handle, const char *name,
                                    unsigned type, const void *data, unsigned bytes)
{ struct w32r_reply r; return desk_explorer_call(x, W32R_SET, handle, "", name, type, data, bytes, &r, NULL, 0, NULL); }
static inline int desk_explorer_set_dword(desk_explorer_exchange x, uint32_t handle, const char *name, uint32_t v)
{ uint8_t data[4]; desk_explorer_put_le32(data, v); return desk_explorer_set(x, handle, name, 4, data, 4); }

/* Writes v as Folder Options does. 0 or the first -errno. */
static inline int desk_explorer_view_write(desk_explorer_exchange x, const struct desk_explorer_view *v)
{
    uint32_t key = 0;
    int e = desk_explorer_key(x, W32R_CREATE, DESK_EXPLORER_ADVANCED, &key);
    if (e) return e;
    e = desk_explorer_set_dword(x, key, "Hidden", v->show_hidden ? 1u : 2u);
    if (!e) e = desk_explorer_set_dword(x, key, "ShowSuperHidden", v->hide_system ? 0u : 1u);
    if (!e) e = desk_explorer_set_dword(x, key, "HideFileExt", v->hide_extensions ? 1u : 0u);
    if (!e) e = desk_explorer_set_dword(x, key, "ShowAttribCol", v->attributes ? 1u : 0u);
    if (!e) e = desk_explorer_set_dword(x, key, "ShowCompColor", v->show_comp_color ? 1u : 0u);
    desk_explorer_close(x, key);
    if (e) return e;
    /* ShellState: the bits Folder Options owns; every other bit and field stays. */
    uint8_t data[DESK_EXPLORER_SHELLSTATE_BYTES]; unsigned got = 0; uint32_t type = 0;
    e = desk_explorer_key(x, W32R_CREATE, DESK_EXPLORER_KEY, &key);
    if (e) return e;
    /* An unreadable old value (too long for this reply, say) is replaced, not
     * fatal: the SET below reports a registry that really failed. */
    int r = desk_explorer_value(x, key, "ShellState", data, sizeof(data), &got, &type);
    if (r || type != 3 || got != DESK_EXPLORER_SHELLSTATE_BYTES || desk_explorer_le32(data) != got) {
        memset(data, 0, sizeof(data));
        desk_explorer_put_le32(data, DESK_EXPLORER_SHELLSTATE_BYTES);
        desk_explorer_put_le32(data + 4, DESK_SS_DOUBLECLICKINWEBVIEW);
    }
    uint32_t flags = desk_explorer_le32(data + 4) & ~(uint32_t)(DESK_SS_SHOWALLOBJECTS | DESK_SS_SHOWEXTENSIONS |
        DESK_SS_SHOWSYSFILES | DESK_SS_SHOWCOMPCOLOR | DESK_SS_DOUBLECLICKINWEBVIEW | DESK_SS_SHOWATTRIBCOL | DESK_SS_SHOWSUPERHIDDEN);
    if (v->show_hidden) flags |= DESK_SS_SHOWALLOBJECTS;
    if (!v->hide_extensions) flags |= DESK_SS_SHOWEXTENSIONS;
    if (!v->hide_system) flags |= DESK_SS_SHOWSYSFILES | DESK_SS_SHOWSUPERHIDDEN;
    if (!v->single_click) flags |= DESK_SS_DOUBLECLICKINWEBVIEW;
    if (v->attributes) flags |= DESK_SS_SHOWATTRIBCOL;
    if (v->show_comp_color) flags |= DESK_SS_SHOWCOMPCOLOR;
    desk_explorer_put_le32(data + 4, flags);
    e = desk_explorer_set(x, key, "ShellState", 3, data, DESK_EXPLORER_SHELLSTATE_BYTES);
    desk_explorer_close(x, key);
    if (e) return e;
    /* CabinetState: fNewWindowMode; absent or malformed values start from
     * Wine's ReadCabinetState defaults (fSaveLocalView, fSimpleDefault,
     * fAdminsCreateCommonGroups, fMenuEnumFilter 96). */
    e = desk_explorer_key(x, W32R_CREATE, DESK_EXPLORER_CABINET, &key);
    if (e) return e;
    r = desk_explorer_value(x, key, "Settings", data, sizeof(data), &got, &type);
    if (r || type != 3 || got != DESK_EXPLORER_CABINET_BYTES || (unsigned)(data[0] | data[1] << 8) != got) {
        memset(data, 0, DESK_EXPLORER_CABINET_BYTES);
        data[0] = DESK_EXPLORER_CABINET_BYTES; data[2] = 2;
        desk_explorer_put_le32(data + 4, 0x0002u | 0x0008u | 0x0100u);
        desk_explorer_put_le32(data + 8, 96);
    }
    flags = desk_explorer_le32(data + 4) & ~(uint32_t)DESK_CS_NEWWINDOWMODE;
    if (v->separate_windows) flags |= DESK_CS_NEWWINDOWMODE;
    desk_explorer_put_le32(data + 4, flags);
    e = desk_explorer_set(x, key, "Settings", 3, data, DESK_EXPLORER_CABINET_BYTES);
    desk_explorer_close(x, key);
    return e;
}
#endif
