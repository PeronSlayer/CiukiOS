/* fx-f9update: drive-letter paths in the native C runtime's file calls.
 *
 * An administrator types Windows paths in the Terminal (cmd.exe semantics),
 * and cmd.exe hands a program its arguments as typed: `ciuki-update trust
 * add E:\FIXTURE.CER` reaches the program as "E:\FIXTURE.CER". On Windows the
 * C runtime's open/fopen/stat/... accept that spelling, because the Win32
 * file API takes drive-letter paths with '\' or '/' separators (Microsoft,
 * "Naming Files, Paths, and Namespaces"). The CiukiOS kernel's public path
 * parser keeps POSIX syntax (posix-subset.md: a backslash or colon returns
 * EINVAL), so the native C runtime respells a drive-letter path before the
 * call, with the drive mapping the whole system uses (posix-subset.md "POSIX
 * paths over the drive VFS", apps/files/model.c fm_posix_path, the
 * Terminal's term_path): C: is the native root "/", A:, B: and D:..Z: are
 * /mnt/<letter>.
 *
 * Round 2 (review r1, finding 1): ONLY a string that starts with a drive
 * prefix is respelled:
 *   X:            the root of drive X
 *   X:\rest       an absolute path on drive X (either separator)
 *   X:/rest
 * Every other string is passed unchanged, so a backslash anywhere else
 * (`/a/b\..\c`, a relative `a\b`, a rooted `\rest`) still reaches the kernel
 * and fails with EINVAL, as the F2 contract promised. That EINVAL is a
 * safety guarantee: programs join untrusted names (a mail attachment, a
 * received file) under a folder with '/' and check only '/' and "..", and a
 * joined path never starts with a drive prefix. Cygwin, which accepts
 * Win32 paths in its POSIX calls, calls that usage "strongly deprecated";
 * such paths "circumvent all internal integrity checking" (Cygwin User's
 * Guide, "Mapping path names" and "Using native Win32 paths").
 *
 * A drive-relative X:name stays EINVAL, as in Files and the Terminal
 * (Windows reads it relative to drive X's current directory; CiukiOS keeps
 * one current directory per process). Repeated separators collapse to one
 * (Microsoft, "File path formats on Windows systems": canonicalize
 * separators); a trailing separator is kept, so E:\dir\ still names a
 * directory. A ".." never climbs above the drive root ("Parent directories
 * are only removed if they aren't past the root of the path", Microsoft,
 * "File path formats on Windows systems"; the Terminal's term_path does the
 * same): such a ".." is dropped,
 * every other component (".." inside the drive included) is kept, so the
 * kernel still resolves and checks each folder on the way (the kernel never
 * receives a pre-normalized path). Pure string work, no system call.
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_WINDOWS_PATH_H
#define CIUKI_WINDOWS_PATH_H
#include <errno.h>
#include <stddef.h>
#include <string.h>

static inline int cu_path_separator(char c) { return c == '/' || c == '\\'; }
static inline int cu_path_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static inline char cu_path_lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

/* 1 when `in` starts with a drive prefix this helper respells (X:, X:\..., X:/...). */
static inline int cu_windows_drive_path(const char *in)
{
    return in && cu_path_letter(in[0]) && in[1] == ':' && (!in[2] || cu_path_separator(in[2]));
}

static inline int cu_path_append(char *out, size_t cap, size_t *used, const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '/' && *used && out[*used - 1] == '/') continue;   /* one separator */
        if (*used + 1 >= cap) return -ENAMETOOLONG;
        out[(*used)++] = s[i];
    }
    return 0;
}

/* 0: `in` is not a drive-letter path (use it unchanged); 1: `out` holds the
 * native spelling; -errno: refused (EINVAL drive-relative X:name,
 * ENAMETOOLONG when the native spelling does not fit `cap`). */
static inline int cu_windows_path(const char *in, char *out, size_t cap)
{
    if (!in || !out || cap < 8 || !cu_path_letter(in[0]) || in[1] != ':') return 0;
    if (in[2] && !cu_path_separator(in[2])) return -EINVAL;              /* drive-relative X:name */
    char letter = cu_path_lower(in[0]);
    size_t used = 0;
    int e = letter == 'c' ? cu_path_append(out, cap, &used, "/", 1)
                          : cu_path_append(out, cap, &used, "/mnt/", 5);
    if (!e && letter != 'c') e = cu_path_append(out, cap, &used, &letter, 1);
    size_t depth = 0;
    const char *p = in + 2;
    while (!e && *p) {
        while (cu_path_separator(*p)) p++;
        const char *name = p;
        while (*p && !cu_path_separator(*p)) p++;
        size_t n = (size_t)(p - name);
        if (!n) break;
        if (n == 2 && name[0] == '.' && name[1] == '.') {
            if (!depth) continue;                                         /* never above the drive root */
            depth--;
        } else if (!(n == 1 && name[0] == '.')) {
            depth++;
        }
        e = cu_path_append(out, cap, &used, "/", 1);
        if (!e) e = cu_path_append(out, cap, &used, name, n);
    }
    size_t len = strlen(in);
    if (!e && len > 2 && cu_path_separator(in[len - 1])) e = cu_path_append(out, cap, &used, "/", 1);
    if (e) return e;
    out[used] = 0;
    return 1;
}
#endif
