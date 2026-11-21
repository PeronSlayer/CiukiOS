/* fx-ota ssh: the remote shell's path rule, defence in depth only.
 *
 * The boundary is the kernel: the shell, scp and every program the shell
 * starts run under the authenticated administrator's own credential
 * (CIUKI_SECURITY_SPAWN_REMOTE, src/kernel/proc/spawn.c proc_spawn_remote),
 * so src/kernel/fs/security_policy.c refuses SECRET paths and writes to
 * SEALED ones exactly as for that administrator at the console, whatever
 * spelling (case, '\', 8.3 alias) reaches it. This file only refuses early,
 * with a clear message, what the kernel would refuse anyway:
 *
 *   the kernel's SECRET and SEALED defaults (policy_init), its name rules
 *   (hive slots SYSTEM.CRG/USER.CRG[.0|.1] under /Windows and in a profile,
 *   a profile's Settings/Registry and Settings/Restart, the boot inputs of
 *   boot_input()), the update lane's staging and rollback folders, and any
 *   8.3 alias component ("NAME~1") under /System, /Windows or /Programs;
 *   (fx-sshchk item 8 and round 3 decision 3) downloads and uploads,
 *   recursive ones included, anywhere the administrator may read or write
 *   (Windows' administrative share C$): the kernel still refuses SECRET
 *   paths and writes to SEALED ones.
 *
 * Paths are normalised first ("\" to "/", repeated "/", no ".." or ".")
 * and a native-layout spelling (/CiukiOS/...) is checked as its logical
 * view (img53L).
 * No SDK dependency: tests/host/sshd compiles this file. SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
#include <stdio.h>
#include <stdlib.h>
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
    /* boot_input(): SEALED by name in /System and /System/Settings */
    "/System/HWPROF.CFG", "/System/DOSBOOT.CFG", "/System/DOS", "/System/SFC.PND", "/System/SFC.PNT",
    "/System/SFC.CPN", "/System/Settings/performance.cfg", "/System/Settings/hwprofiles.cfg",
    "/System/Settings/ipx.cfg", "/System/Settings/clock.cfg", "/System/Settings/power.cfg",
};

/* Hive slots (hive_backing()): SECRET in /Windows and in a profile root. */
static const char *const hive_names[] = {
    "SYSTEM.CRG", "SYSTEM.CRG.0", "SYSTEM.CRG.1", "USER.CRG", "USER.CRG.0", "USER.CRG.1",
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

static int name_equal(const char *a, size_t n, const char *b)
{
    for (size_t i = 0; i < n; i++) if (!b[i] || lower((unsigned char)a[i]) != lower((unsigned char)b[i])) return 0;
    return b[n] == 0;
}

/* Component i (0-based) of a normalised path, or 0; *n is its length. */
static const char *component(const char *norm, unsigned index, size_t *n)
{
    const char *p = norm;
    for (unsigned i = 0;; i++) {
        if (*p != '/') return 0;
        p++;
        const char *end = strchr(p, '/');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (!len) return 0;
        if (i == index) { *n = len; return p; }
        if (!end) return 0;
        p = end;
    }
}

/* img53L: the native layout's physical spellings of the folders above.
 * On layout 1 the logical names (/System, /Windows, /Programs, /Documents,
 * /Windows/Profiles) are views onto these (config/native-layout-folders.json,
 * src/kernel/fs/native_namespace.inc); a native spelling is checked as its
 * logical one, so the same rules hold whichever name reaches the shell.
 * Longest prefix first. A normalised path; out has the same capacity. */
static const struct { const char *native, *logical; } native_views[] = {
    {"/CiukiOS/System/Compat/Windows", "/Windows"},
    {"/CiukiOS/System/Applications", "/Programs"},
    {"/CiukiOS/Shared/Documents", "/Documents"},
    {"/CiukiOS/System", "/System"},
    {"/CiukiOS/Users", "/Windows/Profiles"},
};
static int logical_spelling(const char *norm, char *out, size_t capacity)
{
    for (size_t i = 0; i < sizeof(native_views) / sizeof(*native_views); i++) {
        if (!prefix_match(norm, native_views[i].native)) continue;
        const char *rest = norm + strlen(native_views[i].native);
        size_t a = strlen(native_views[i].logical), b = strlen(rest);
        if (a + b >= capacity) return -1;
        memcpy(out, native_views[i].logical, a); memcpy(out + a, rest, b + 1);
        return 0;
    }
    if (strlen(norm) >= capacity) return -1;
    memmove(out, norm, strlen(norm) + 1);
    return 0;
}
/* Normalised and in its logical spelling. */
static int shell_path_logical(const char *path, char *out, size_t capacity)
{
    char norm[512];
    if (shell_path_normalize(path, norm, sizeof(norm))) return -1;
    return logical_spelling(norm, out, capacity);
}

int shell_path_protected(const char *path)
{
    char norm[512];
    if (shell_path_logical(path, norm, sizeof(norm))) return 1;
    for (size_t i = 0; i < sizeof(protected_paths) / sizeof(*protected_paths); i++)
        if (prefix_match(norm, protected_paths[i])) return 1;
    size_t n0 = 0, n1 = 0, n2 = 0, n3 = 0, n4 = 0;
    const char *c0 = component(norm, 0, &n0), *c1 = component(norm, 1, &n1), *c2 = component(norm, 2, &n2),
               *c3 = component(norm, 3, &n3), *c4 = component(norm, 4, &n4);
    if (!c0) return 0;
    int windows = name_equal(c0, n0, "Windows");
    int profile = windows && c1 && name_equal(c1, n1, "Profiles") && c2;  /* l10n-ignore */
    for (size_t i = 0; i < sizeof(hive_names) / sizeof(*hive_names); i++) {
        if (windows && c1 && name_equal(c1, n1, hive_names[i])) return 1;    /* /Windows/USER.CRG */
        if (profile && c3 && name_equal(c3, n3, hive_names[i])) return 1;    /* <profile>/USER.CRG */
    }
    if (profile && c3 && name_equal(c3, n3, "Settings") && c4 &&  /* l10n-ignore */
        (name_equal(c4, n4, "Registry") || name_equal(c4, n4, "Restart"))) return 1;  /* l10n-ignore */
    /* accel*.cfg among the machine settings (the display attempt files) */
    if (name_equal(c0, n0, "System") && c1 && name_equal(c1, n1, "Settings") && c2 && !c3 && n2 >= 9 &&  /* l10n-ignore */
        name_equal(c2, 5, "accel") && name_equal(c2 + n2 - 4, 4, ".cfg")) return 1;
    /* An 8.3 alias (NAME~N) of a system name: the kernel matches the long
     * name it resolves to; the shell refuses the alias spelling outright. */
    if (windows || name_equal(c0, n0, "System") || name_equal(c0, n0, "Programs"))  /* l10n-ignore */
        for (unsigned i = 0;; i++) {
            size_t n;
            const char *c = component(norm, i, &n);
            if (!c) break;
            for (size_t j = 0; j + 1 < n; j++) if (c[j] == '~' && c[j + 1] >= '0' && c[j + 1] <= '9') return 1;
        }
    return 0;
}

int shell_path_readable(const char *path)
{
    return !shell_path_protected(path);
}

/* fx-sshchk round 3 decision 3: an administrator's scp upload (and
 * ciuki-screenshot) writes anywhere the kernel lets that administrator
 * write, as through Windows' administrative share C$, which is read/write
 * for Administrators; the protected paths above are refused here and the
 * kernel refuses SECRET and SEALED ones in any spelling. Both are audited. */
int shell_path_uploadable(const char *path)
{
    char norm[512];
    return !shell_path_logical(path, norm, sizeof(norm)) && !shell_path_protected(norm);
}

int shell_path_writable(const char *path)
{
    char norm[512];
    if (shell_path_logical(path, norm, sizeof(norm)) || shell_path_protected(norm)) return 0;
    if (prefix_match(norm, "/Documents") && norm[10] == '/') return 1;
    if (prefix_match(norm, "/Windows/Profiles") && norm[17] == '/') {
        /* inside a profile, never the Profiles folder itself */
        const char *rest = norm + 18;
        const char *slash = strchr(rest, '/');
        return slash != 0 && slash[1] != 0;
    }
    return 0;
}

/* Case-insensitive command names: the kernel resolves /Programs names
 * without case, so dispatch must too (`SCP -t` is scp). */
int shell_name_equal(const char *a, const char *b)
{
    for (;; a++, b++) {
        int x = lower((unsigned char)*a), y = lower((unsigned char)*b);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

/* Arguments handed to programs: no '\\' (the kernel treats it as a path
 * separator), no ':' (drive spellings) and no '..' component, so an scp
 * record name or a program argument cannot step outside its folder. The
 * kernel's policy decides in the end; this is defence in depth. */
int shell_argument_clean(const char *arg)
{
    if (!arg) return 0;
    if (strchr(arg, '\\') || strchr(arg, ':')) return 0;
    for (const char *p = arg; *p; ) {
        const char *start = p;
        while (*p && *p != '/') p++;
        if (p - start == 2 && start[0] == '.' && start[1] == '.') return 0;
        if (*p) p++;
    }
    return 1;
}

/* scp as started by the client: `scp [-v] [-r] [-p] [-d] -t <target>` or
 * `-f <source>`; the path is the last argument. Returns 1 when the transfer
 * direction and path are allowed and fills *path. */
int shell_scp_allowed(int argc, char *argv[], const char **path, const char **why)
{
    int to = 0, from = 0, recursive = 0;
    *path = 0; *why = "";
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!shell_argument_clean(a)) { *why = N_("argument with \\, : or .."); return 0; }
        if (a[0] != '-' || !a[1]) { if (*path) { *why = N_("one path only"); return 0; } *path = a; continue; }
        for (const char *f = a + 1; *f; f++) {
            if (*f == 't') to = 1;
            else if (*f == 'f') from = 1;
            else if (*f == 'r') recursive = 1;
            else if (*f != 'v' && *f != 'p' && *f != 'd') { *why = N_("option not allowed"); return 0; }
        }
    }
    if (to == from || !*path) { *why = N_("scp needs -t or -f and a path"); return 0; }
    if (to && !shell_path_uploadable(*path)) { *why = N_("protected destination"); return 0; }
    if (from && !shell_path_readable(*path)) { *why = N_("protected source"); return 0; }
    /* fx-sshchk item 8 (owner rule: everything over SSH): an administrator
     * downloads any folder the kernel lets them read, recursively too, as
     * through Windows' administrative share C$; SECRET files stay refused by
     * the kernel (and by shell_path_readable above). Round 3 decision 3:
     * uploads, recursive too, likewise wherever the kernel lets them write
     * (shell_path_uploadable). */
    (void)recursive;
    return 1;
}

/* fx-sshchk item 8: scp's path namespace is cmd's. A drive letter path
 * (C:\Games, C:/Games, D:\x: C: is "/", D:..Z: and A:, B: are /mnt/<x>, as
 * the Terminal's fm_posix_path), '\' as a separator, "~" or a relative path
 * from the account's home folder (HOME, as OpenSSH starts a session there),
 * then the POSIX rules above (no "..", no "."). So C:\Documents and
 * /Documents are the same folder (the shared Documents, C:\CiukiOS\Shared\
 * Documents on the native layout), and a user's own Documents is
 * C:\CiukiOS\Users\<name>\Documents or ~/Documents. 0 or -1. */
int shell_scp_path(const char *in, char *out, size_t capacity)
{
    char work[512];
    size_t n = 0;
    if (!in || !*in || capacity < 2) return -1;
    const char *rest = in;
    if (((in[0] >= 'A' && in[0] <= 'Z') || (in[0] >= 'a' && in[0] <= 'z')) && in[1] == ':' &&
        (!in[2] || in[2] == '/' || in[2] == '\\')) {
        int drive = lower((unsigned char)in[0]);
        int k = drive == 'c' ? snprintf(work, sizeof(work), "/") : snprintf(work, sizeof(work), "/mnt/%c/", drive);
        if (k < 0 || (size_t)k >= sizeof(work)) return -1;
        n = (size_t)k; rest = in + 2;
    } else if (in[0] != '/' && in[0] != '\\') {
        const char *home = getenv("HOME");
        if (!home || home[0] != '/') return -1;   /* no home folder: absolute paths only */
        int k = snprintf(work, sizeof(work), "%s/", home);
        if (k < 0 || (size_t)k >= sizeof(work)) return -1;
        n = (size_t)k;
        rest = in[0] == '~' && (!in[1] || in[1] == '/' || in[1] == '\\') ? in + 1 : in;
        if (!strcmp(rest, ".")) rest = "";
    }
    for (; *rest; rest++) {
        if (n + 2 >= sizeof(work)) return -1;
        work[n++] = *rest == '\\' ? '/' : *rest;
    }
    work[n] = 0;
    return shell_path_normalize(work, out, capacity);
}

/* fx-sshchk item 8: the command line an scp client sends (`scp [options] -f
 * <path>`): OpenSSH's legacy protocol (scp -O) passes the path as typed after
 * "host:", for the remote shell to read, one path per command. The words
 * after "scp" that start with '-' are options ("--" ends them); the rest of
 * the line is the path, spaces included ("/Program Files"), without the
 * quotes around it ('...' or "...") and with "\ " read as a space; any
 * other '\' stays a path separator (C:\Games). argv[0] is "scp"; returns
 * the word count, the path last, or -1. Rewrites `line`. */
int shell_scp_split(char *line, char *argv[], int capacity)
{
    int argc = 0;
    char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (capacity < 3) return -1;
    argv[argc++] = p;
    while (*p && *p != ' ' && *p != '\t') p++;
    if (*p) *p++ = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '-' || !p[1]) break;
        char *word = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = 0;
        if (!strcmp(word, "--")) { while (*p == ' ' || *p == '\t') p++; break; }
        if (argc >= capacity - 2) return -1;
        argv[argc++] = word;
    }
    size_t n = strlen(p);
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t' || p[n - 1] == '\r' || p[n - 1] == '\n')) p[--n] = 0;
    if (!n) { argv[argc] = NULL; return argc; }
    if (n >= 2 && (p[0] == '"' || p[0] == '\'') && p[n - 1] == p[0]) { p[n - 1] = 0; p++; }
    else {
        char *out = p;
        for (char *q = p; *q; q++) { if (*q == '\\' && q[1] == ' ') q++; *out++ = *q; }
        *out = 0;
    }
    argv[argc++] = p;
    argv[argc] = NULL;
    return argc;
}
