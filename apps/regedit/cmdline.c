/* SPDX-License-Identifier: MIT
 * fx-rtfm round 3 (XF-5): the Windows 98 Registry Editor command line, without the window.
 *
 *   REGEDIT [/S] filename...           import (merge) registration files
 *   REGEDIT [/S] /E filename regpath   export a branch as a REGEDIT4 file
 *   REGEDIT [/S] /D regpath...         delete a key and its subkeys (OSR2 and later)
 *
 * Sources: Windows 98 Resource Kit ch. 31 "Importing and Exporting Registry Data" (REGEDIT4 files, the
 * MS-DOS form REGEDIT /L:system /R:user filename, the /C caution) and appendix D's Msbatch.inf sample
 * (`regedit.exe /s "FileName.reg"` from RunOnce); Microsoft TechNet "Reconstructing a Corrupted Registry"
 * (Windows 98 Resource Kit, https://technet.microsoft.com/en-us/library/cc751047.aspx: /E filename3
 * [regpath1], "defaults to exporting the entire registry", /C filename2, /D regpath2 OSR2); Microsoft KB 310516
 * (https://support.microsoft.com/kb/310516: /s does not display the messages); Wine 10.0
 * programs/regedit/regedit.c ProcessCmdLine (switch parsing: '/' or '-' then one letter, an argument of more
 * than two characters whose third is not ':' is a file name, /L /R /C /M unhandled, /V ignored; /E takes the
 * file then an optional key). CiukiOS differences, each refused with a message rather than guessed:
 *  - /C (create the whole registry from a file) is refused: it would replace every root;
 *  - /E needs regpath: the native registry is four separate roots (System, Desktop, Programs, Users), and an
 *    import is one root's transaction (registry.h), so a whole-registry file could not be imported back;
 *  - regpath is a native path ("Desktop\Software\X", the root first, as the window shows it);
 *  - a file's root is the one its keys name: native "[Root\...]" sections, or the
 *    HKEY_LOCAL_MACHINE\SOFTWARE\CiukiOS\<Root>\ prefix of a CiukiOS export; other Windows keys go to System
 *    (keeping their HKEY_* component, docs/validation/fx-gap61-formats.md); keys of two roots are refused;
 *  - without /S, inside a desktop session (fx-rtfm round 4), each file is confirmed and each message shown in a
 *    message box that is the program's only window (Microsoft KB 310516: "Are you sure you want to add the
 *    information in <path of .reg file> to the registry?", then "Information in <path of .reg file> has been
 *    successfully entered into the registry."); No skips that file. Without a desktop (a console with no channel)
 *    the messages go to standard output (errors to standard error) and nothing is asked, as Wine's regedit.
 * /L:system and /R:user name SYSTEM.DAT and USER.DAT, which CiukiOS does not have: accepted and ignored, as Wine
 * does. Exit status 0 when every action succeeded, 1 when one failed, 2 for a usage error. */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>   /* before regedit.h: the host's unistd.h and ciuki/abi.h both name _SC_* */
#include "regedit.h"
#include "windows.h"
#include "../libdeskui/native_path.h"
#include "l10n.h"

static const char *const cmd_roots[] = {"System", "Desktop", "Programs", "Users"}; /* l10n-ignore: registry root names */
static const char exchange[] = "HKEY_LOCAL_MACHINE\\SOFTWARE\\CiukiOS\\"; /* l10n-ignore: libreg exchange prefix */

static int switch_letter(const char *arg)
{
    if (arg[0] != '/' && arg[0] != '-') return 0;
    if (!arg[1]) return 0;                         /* "-" (Wine: standard input; not supported here) */
    if (arg[2] && arg[2] != ':') return 0;        /* a path beginning with '/' */
    return arg[1] >= 'a' && arg[1] <= 'z' ? arg[1] - 32 : arg[1];
}
/* The launcher's own arguments: --channel-fd=N (3..127, as acc_args) and --test=NAME. */
static int launcher_arg(struct re_cmd *c, const char *arg)
{
    if (!strcmp(arg, "--windows")) { c->windows_mode=1; return 1; }
    if (!strncmp(arg, "--test=", 7)) return 1;
    if (strncmp(arg, "--channel-fd=", 13)) return 0;
    char *end; long n = strtol(arg + 13, &end, 10);
    if (arg[13] && !*end && n >= 3 && n < 128) c->channel = (int)n;
    return 1;
}
int re_cmd_parse(int argc, char **argv, struct re_cmd *c)
{
    memset(c, 0, sizeof(*c));
    c->channel = 3;
    int i = 1, any = 0;
    for (; i < argc; i++) {
        if (launcher_arg(c, argv[i])) continue;
        int letter = switch_letter(argv[i]);
        if (!letter) break;
        any = 1;
        switch (letter) {
        case '?': c->action = RE_CMD_USAGE; return 0;
        case 'S': c->silent = 1; break;
        case 'E': c->action = RE_CMD_EXPORT; break;
        case 'D': c->action = RE_CMD_DELETE; break;
        case 'C': c->action = RE_CMD_CREATE; break;
        case 'L': case 'R': case 'V': case 'M': break;
        default: c->action = RE_CMD_USAGE; c->bad = argv[i]; return -1;
        }
    }
    for (; i < argc; i++) {
        if (launcher_arg(c, argv[i])) continue;
        if (c->count >= RE_CMD_ITEMS) { c->action = RE_CMD_USAGE; c->bad = argv[i]; return -1; }
        c->items[c->count++] = argv[i];
    }
    if (!any && !c->count) { c->action = RE_CMD_GUI; return 0; }   /* no command line: the window */
    if (!c->action) c->action = RE_CMD_IMPORT;
    if (c->action == RE_CMD_EXPORT) {
        if (c->count > 2) { c->action = RE_CMD_USAGE; c->bad = c->items[2]; return -1; }
        c->key = c->count == 2 ? c->items[1] : NULL;
        c->count = c->count ? 1 : 0;
    }
    if (!c->count && c->action != RE_CMD_USAGE) { c->missing = c->action == RE_CMD_DELETE ? 2 : 1; c->action = RE_CMD_USAGE; return -1; }
    return 0;
}
/* The absolute native file name: "C:\x.reg" spelling converted, a relative name joined to the working folder. */
static int cmd_file(const char *in, char *out, size_t cap)
{
    char *native = malloc(cap);
    if (!native) return -ENOMEM;
    int e = du_native_path(in, native, cap);
    if (e >= 0 && native[0] != '/') {
        char *cwd = malloc(cap);
        if (!cwd || !getcwd(cwd, cap)) e = errno ? -errno : -ENOENT;
        else if ((size_t)snprintf(out, cap, "%s/%s", strcmp(cwd, "/") ? cwd : "", native) >= cap) e = -ENAMETOOLONG;
        else e = 0;
        free(cwd);
    } else if (e >= 0) { snprintf(out, cap, "%s", native); e = 0; }
    free(native);
    return e;
}
/* The root a native regpath names first ("Desktop\Software" -> Desktop), -1 for none. */
static int cmd_root_of(const char *path, size_t n)
{
    for (unsigned r = 0; r < sizeof(cmd_roots) / sizeof(*cmd_roots); r++) {
        size_t len = strlen(cmd_roots[r]);
        if (len == n && !strncasecmp(path, cmd_roots[r], n)) return (int)r;
    }
    return -1;
}
static int cmd_key_root(const char *key)
{
    if (!key || !*key) return -1;
    return cmd_root_of(key, strcspn(key, "\\"));
}
/* The root a registration file's keys name (see the header); -EINVAL for none known or two of them. Reads at most
 * the import limit; a UTF-16LE file (Registry Editor 5.00) is read through its low bytes, as only the ASCII section
 * headers matter here. */
int re_cmd_file_root(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -errno;
    size_t cap = 4u << 20, n = 0;
    unsigned char *b = malloc(cap + 1);
    if (!b) { fclose(f); return -ENOMEM; }
    n = fread(b, 1, cap, f);
    int bad = ferror(f); fclose(f);
    if (bad) { free(b); return -EIO; }
    if (n >= 2 && b[0] == 0xff && b[1] == 0xfe) {   /* UTF-16LE: keep the low bytes */
        size_t w = 0;
        for (size_t k = 2; k + 1 < n; k += 2) b[w++] = b[k + 1] ? '?' : b[k];
        n = w;
    }
    b[n] = 0;
    int windows = n >= 8 && (!strncmp((char *)b, "REGEDIT4", 8) || !strncmp((char *)b, "Windows Registry Editor", 23));
    int root = -1, other = 0;
    for (size_t at = 0; at < n;) {
        size_t end = at; while (end < n && b[end] != '\n') end++;
        const char *line = (const char *)b + at; size_t len = end - at;
        while (len && (*line == ' ' || *line == '\t')) { line++; len--; }
        if (len && line[0] == '[') {
            line++; len--;
            if (len && line[0] == '-') { line++; len--; }
            int r;
            if (!windows) r = cmd_root_of(line, strcspn(line, "\\]"));
            else if (len > sizeof(exchange) - 1 && !strncasecmp(line, exchange, sizeof(exchange) - 1)) {
                const char *x = line + sizeof(exchange) - 1;
                r = cmd_root_of(x, strcspn(x, "\\]"));
            } else r = 0;   /* a Windows key: System, below its HKEY_* component */
            if (r < 0) other = 1;
            else if (root < 0) root = r;
            else if (root != r) other = 1;
        }
        at = end + 1;
    }
    free(b);
    return other || root < 0 ? -EINVAL : root;
}
/* A message box inside a desktop session (fx-rtfm round 4); -1: none can be shown. */
static int box(const struct re_cmd *c, int kind, const char *text)
{
    return c->silent || !c->box ? -1 : c->box(c->box_ctx, kind, text);
}
static void say(const struct re_cmd *c, int failed, const char *text)
{
    if (c->silent && !failed) return;
    if (c->silent) { fprintf(stderr, "regedit: %s\n", text); return; }   /* a failure still reaches a log */
    if (box(c, failed ? RE_BOX_ERROR : RE_BOX_INFO, text) >= 0) return;
    fprintf(failed ? stderr : stdout, "%s\n", text);
}
/* 0 imported, 1 declined at the confirmation, -errno failed. */
static int import_one(const struct re_cmd *c, const char *directory, const char *name, char *text, size_t cap)
{
    char path[512];
    snprintf(text, cap, _("Are you sure you want to add the information in %.200s to the registry?"), name);
    if (!box(c, RE_BOX_QUESTION, text)) return 1;   /* No (or the box closed): this file is left alone */
    int e = cmd_file(name, path, sizeof(path)), root = -1;
    if (!e) {
        int kind = reg_file_kind(path);
        if (kind < 0) e = -errno;
        else if (kind == REG_FILE_CREG) e = -EINVAL;   /* hives merge at a key the window selects */
        else root = re_cmd_file_root(path), e = root < 0 ? root : 0;
    }
    struct reg_root *r = e ? NULL : reg_open_root_at(cmd_roots[root], directory);
    if (!e && !r) e = -errno;
    if (!e && reg_import(r, path)) e = -errno;
    reg_close_root(r);
    if (e == -ENOENT || e == -EACCES || e == -EIO)
        snprintf(text, cap, _("Cannot import %.200s: Error opening the file. There may be a disk or file system error."), name);
    else if (e)
        snprintf(text, cap, _("Cannot import %.200s: The specified file is not a registry script. You can only import binary registry files from within the registry editor."), name);
    else snprintf(text, cap, _("Information in %.200s has been successfully entered into the registry."), name);
    say(c, e != 0, text);
    return e;
}
int re_cmd_run(const struct re_cmd *c, const char *directory)
{
    if(c->windows_mode && c->action!=RE_CMD_USAGE && c->action!=RE_CMD_CREATE) return re_windows_run(c);
    char *text = malloc(768);
    if (!text) return 1;
    int failed = 0;
    if (c->action == RE_CMD_USAGE || c->action == RE_CMD_CREATE) {
        if (c->action == RE_CMD_CREATE) say(c, 1, _("REGEDIT /C is not supported on CiukiOS: it would replace the whole registry."));
        else if (c->missing) say(c, 1, c->missing == 2 ? _("No registry key was specified.") : _("No file name was specified."));
        else if (c->bad) { snprintf(text, 768, _("Invalid switch or argument: %.40s"), c->bad); say(c, 1, text); }
        int usage_error = c->bad || c->missing || c->action == RE_CMD_CREATE;
        fprintf(usage_error ? stderr : stdout, "%s\n",
                _("Imports and exports registry sections to and from text files.\n\n"
                  "REGEDIT [/S] filename...\n"
                  "REGEDIT [/S] /E filename regpath\n"
                  "REGEDIT [/S] /D regpath...\n\n"
                  "/S          Does not display messages.\n"
                  "filename    A registration file (REGEDIT4, Registry Editor 5.00 or CiukiOS text) to merge.\n"
                  "/E filename Exports regpath to filename as a REGEDIT4 file.\n"
                  "regpath     A key, its root first: System, Desktop, Programs or Users (Desktop\\Software\\X).\n"
                  "/D regpath  Deletes the key and its subkeys."));
        free(text);
        return usage_error ? 2 : 0;
    }
    if (c->action == RE_CMD_IMPORT)
        for (unsigned i = 0; i < c->count; i++) failed |= import_one(c, directory, c->items[i], text, 768) < 0;
    else if (c->action == RE_CMD_EXPORT) {
        char path[512];
        int root = cmd_key_root(c->key), e = root < 0 ? -EINVAL : cmd_file(c->items[0], path, sizeof(path));
        struct reg_root *r = e ? NULL : reg_open_root_at(cmd_roots[root], directory);
        if (!e && !r) e = -errno;
        if (!e && reg_export_as(r, c->key, path, REG_FILE_REGEDIT4)) e = -errno;
        reg_close_root(r);
        if (!c->key) snprintf(text, 768, _("Cannot export %.200s: name the branch to export (System, Desktop, Programs or Users first)."), c->items[0]);
        else if (e == -ENOENT || root < 0) snprintf(text, 768, _("Cannot export %.200s: The specified registry key does not exist."), c->items[0]);
        else if (e) snprintf(text, 768, _("Cannot export %.200s: Error creating or writing to the file."), c->items[0]);
        if (e) { say(c, 1, text); failed = 1; }
    } else if (c->action == RE_CMD_DELETE)
        for (unsigned i = 0; i < c->count; i++) {
            const char *key = c->items[i];
            int root = cmd_key_root(key), e = root < 0 ? -EINVAL : 0;
            if (!e && !strchr(key, '\\')) e = -EACCES;   /* a root itself */
            struct reg_root *r = e ? NULL : reg_open_root_at(cmd_roots[root], directory);
            if (!e && !r) e = -errno;
            if (!e && reg_delete(r, key, NULL)) e = -errno;
            reg_close_root(r);
            if (e) {
                snprintf(text, 768, _("Cannot delete %.200s: %s"), key, e == -ENOENT ? _("The specified registry key does not exist.") : strerror(-e));
                say(c, 1, text); failed = 1;
            }
        }
    free(text);
    return failed ? 1 : 0;
}
