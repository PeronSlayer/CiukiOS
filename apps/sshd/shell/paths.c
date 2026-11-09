/* fx-ota ssh: the remote shell's path rule (review item 2). The shell runs
 * in the service's SYSTEM lineage, so the kernel's file policy would let an
 * administrator over SSH read or replace anything. The shell therefore
 * applies the system volume's classification itself before it reads, writes
 * or hands a path to scp or the screenshot:
 *
 *   SECRET and SEALED paths (the kernel's defaults in
 *   src/kernel/fs/security_policy.c, plus the update lane's staging and
 *   rollback folders) are refused for every operation; system files change
 *   only through ciuki-update's signed manifest.
 *   Writes (scp -t, screenshot) are accepted under /Documents/ (the shared
 *   folder, /Documents/Updates is the update lane's staging input) and under
 *   a profile /Windows/Profiles/<x>/ only.
 *   Reads (type, dir, scp -f) are accepted anywhere not SECRET or SEALED;
 *   logs come through ciuki-logs.
 *
 * Paths are normalised first ("\" to "/", repeated "/", no ".." or ".").
 * No SDK dependency: tests/host/sshd compiles this file. SPDX-License-Identifier: MIT */
#include "shell.h"
#include <string.h>

/* The kernel's SECRET/SEALED defaults (security_policy.c) and the update lane's
 * SYSTEM-only folders (ciukios-update.md 4). Prefix match on path components. */
static const char *const protected_paths[] = {
    "/System/Security", "/System/Services", "/System/Drivers", "/System/Registry", "/System/Logs",
    "/System/Settings/Hardware", "/System/Settings/users.dat", "/System/Settings/users.new",
    "/System/Settings/users.lock", "/Windows/USER.CRG", "/System/PAGEFILE.SWP", "/System/VMM.ELF",
    "/System/BOOT.CFG", "/Programs/setup", "/CIUKILDR", "/BOOT.CFG", "/System/SFC.LST",
    "/System/SETUP.LST", "/System/SFC.CMP", "/System/SysBckup", "/System/Update", "/System/Rollback",
    /* the SSH service's own files and the trial configuration */
    "/System/Settings/SSH", "/System/Settings/trial.cfg",
};

static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }

static int prefix_match(const char *path, const char *prefix)
{
    size_t n = strlen(prefix);
    for (size_t i = 0; i < n; i++) if (lower((unsigned char)path[i]) != lower((unsigned char)prefix[i])) return 0;
    return path[n] == 0 || path[n] == '/';
}

int shell_path_normalize(const char *in, char *out, size_t capacity)
{
    if (!in || !out || capacity < 2) return -1;
    if (in[0] != '/' && in[0] != '\\') return -1; /* the shell has no working folder */
    size_t n = 0;
    const char *p = in;
    while (*p) {
        while (*p == '/' || *p == '\\') p++;
        if (!*p) break;
        const char *start = p;
        while (*p && *p != '/' && *p != '\\') p++;
        size_t len = (size_t)(p - start);
        if ((len == 1 && start[0] == '.') || (len == 2 && start[0] == '.' && start[1] == '.')) return -1;
        if (n + 1 + len + 1 > capacity) return -1;
        out[n++] = '/';
        memcpy(out + n, start, len); n += len;
    }
    if (!n) out[n++] = '/';
    out[n] = 0;
    return 0;
}

int shell_path_protected(const char *path)
{
    char norm[512];
    if (shell_path_normalize(path, norm, sizeof(norm))) return 1;
    for (size_t i = 0; i < sizeof(protected_paths) / sizeof(*protected_paths); i++)
        if (prefix_match(norm, protected_paths[i])) return 1;
    return 0;
}

int shell_path_readable(const char *path)
{
    return !shell_path_protected(path);
}

int shell_path_writable(const char *path)
{
    char norm[512];
    if (shell_path_normalize(path, norm, sizeof(norm)) || shell_path_protected(norm)) return 0;
    if (prefix_match(norm, "/Documents") && norm[10] == '/') return 1;
    if (prefix_match(norm, "/Windows/Profiles") && norm[17] == '/') {
        /* inside a profile, never the Profiles folder itself */
        const char *rest = norm + 18;
        const char *slash = strchr(rest, '/');
        return slash != 0 && slash[1] != 0;
    }
    return 0;
}

/* scp as started by the client: `scp [-v] [-r] [-p] [-d] -t <target>` or
 * `-f <source>`; the path is the last argument. Returns 1 when the transfer
 * direction and path are allowed and fills *path. */
int shell_scp_allowed(int argc, char *argv[], const char **path, const char **why)
{
    int to = 0, from = 0;
    *path = 0; *why = "";
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) { if (*path) { *why = "one path only"; return 0; } *path = a; continue; }
        for (const char *f = a + 1; *f; f++) {
            if (*f == 't') to = 1;
            else if (*f == 'f') from = 1;
            else if (*f != 'v' && *f != 'r' && *f != 'p' && *f != 'd') { *why = "option not allowed"; return 0; }
        }
    }
    if (to == from || !*path) { *why = "scp needs -t or -f and a path"; return 0; }
    if (to && !shell_path_writable(*path)) { *why = "destination outside /Documents or a profile, or protected"; return 0; }
    if (from && !shell_path_readable(*path)) { *why = "protected source"; return 0; }
    return 1;
}
