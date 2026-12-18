/* fx-f9update: Windows path spellings in the native C runtime's file calls.
 *
 * An administrator types Windows paths in the Terminal (cmd.exe semantics),
 * and cmd.exe hands a program its arguments as typed: `ciuki-update trust
 * add E:\FIXTURE.CER` reaches the program as "E:\FIXTURE.CER". On Windows the
 * C runtime's open/fopen/stat/... accept that spelling, because the Win32
 * file API takes drive-letter paths with '\' or '/' separators (Microsoft,
 * "Naming Files, Paths, and Namespaces"). The CiukiOS kernel's public path
 * parser keeps POSIX syntax (posix-subset.md: a backslash or colon returns
 * EINVAL), so the native C runtime respells a Windows path before the call,
 * with the drive mapping the whole system uses (posix-subset.md "POSIX paths
 * over the drive VFS", apps/files/model.c fm_posix_path, the Terminal's
 * term_path): C: is the native root "/", A:, B: and D:..Z: are /mnt/<letter>.
 *
 * The forms accepted are the Terminal's (terminal-contract.md):
 *   X:            the root of drive X
 *   X:\rest       an absolute path on drive X (either separator)
 *   \rest         the root of the current directory's drive
 *   rel\rest      a relative path with backslash separators
 * A drive-relative X:rest stays EINVAL, as in Files and the Terminal. A UNC
 * name (two leading separators, \\?\ and \\.\ included) is passed unchanged:
 * the kernel's redirector owns it. Any other string is passed unchanged, so
 * every POSIX spelling keeps its exact meaning and error; only strings the
 * kernel refuses with EINVAL are respelled. Repeated separators collapse to
 * one (Microsoft, "File path formats on Windows systems": canonicalize
 * separators); a trailing separator is kept, so E:\dir\ still names a
 * directory (the kernel's trailing-slash rule). Windows reads X:name
 * relative to drive X's current directory; CiukiOS keeps one current
 * directory per process and Files and the Terminal refuse that form, so it
 * stays EINVAL here too. Pure string work: the only system call is the
 * caller's cwd callback, for the \rest form.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WINDOWS_PATH_H
#define CIUKI_WINDOWS_PATH_H
#include <errno.h>
#include <stddef.h>
#include <string.h>

/* The caller's current directory in native spelling: 0 or -errno. */
typedef int (*cu_cwd_fn)(char *out, size_t cap);

static inline int cu_path_separator(char c) { return c == '/' || c == '\\'; }
static inline int cu_path_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static inline char cu_path_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

/* The drive letter of a native spelling: /mnt/<letter>[/...] or C (the root). */
static inline char cu_path_native_drive(const char *native)
{
    if (!strncmp(native, "/mnt/", 5) && cu_path_letter(native[5]) && (!native[6] || native[6] == '/'))
        return cu_path_lower(native[5]);
    return 'c';
}

static inline int cu_path_put(char *out, size_t cap, size_t *used, char c)
{
    if (c == '\\') c = '/';
    if (c == '/' && *used && out[*used - 1] == '/') return 0;   /* collapse repeated separators */
    if (*used + 1 >= cap) return -ENAMETOOLONG;
    out[(*used)++] = c;
    return 0;
}

/* 0: `in` is not a Windows spelling (use it unchanged); 1: `out` holds the
 * native spelling; -errno: refused (EINVAL drive-relative, ENAMETOOLONG). */
static inline int cu_windows_path(const char *in, char *out, size_t cap, cu_cwd_fn cwd)
{
    if (!in || !in[0] || !out || cap < 8) return 0;
    int drive = cu_path_letter(in[0]) && in[1] == ':';
    if (cu_path_separator(in[0]) && cu_path_separator(in[1])) return 0;   /* UNC: the redirector's */
    if (!drive && !strchr(in, '\\')) return 0;                             /* POSIX spelling */
    const char *rest = in;
    char letter = 0;
    if (drive) {
        if (in[2] && !cu_path_separator(in[2])) return -EINVAL;           /* drive-relative X:name */
        letter = cu_path_lower(in[0]);
        rest = in + 2;
    } else if (in[0] == '\\') {
        /* \rest: the root of the current drive (cmd.exe; the Terminal's term_path). */
        letter = 'c';
        if (cwd && !cwd(out, cap) && out[0] == '/') letter = cu_path_native_drive(out);
    }
    size_t used = 0;
    int e = 0;
    if (letter) {
        const char *root = letter == 'c' ? "/" : "/mnt/";
        for (const char *p = root; *p && !e; p++) e = cu_path_put(out, cap, &used, *p);
        if (!e && letter != 'c') e = cu_path_put(out, cap, &used, letter);
        if (!e && *rest) e = cu_path_put(out, cap, &used, '/');
    }
    for (const char *p = rest; *p && !e; p++) e = cu_path_put(out, cap, &used, *p);
    if (e) return e;
    out[used] = 0;
    return 1;
}
#endif
