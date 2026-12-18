/* SPDX-License-Identifier: MIT
 * fx-mail (NW-9): opening a received attachment, shared by Mail and News
 * and the desktop's launch admission (apps/desktop/client.c).
 *
 * Outlook Express opens an attachment by saving it to a temporary file and
 * asking the shell to open that file with its registered program
 * (ShellExecute). Mail and News writes the decoded part to a new private
 * folder <TEMP>/ciuki-mail-XXXXXX (mkdtemp, 0700; file 0600, O_EXCL) and
 * sends the desktop a "shell-open" DESK_LAUNCH of that one path, which the
 * desktop admits only when it has exactly this form.
 *
 * Program and script types are never opened from mail, in Mail or in the
 * desktop, as Outlook Express 6 SP1 blocks "unsafe" attachments by default
 * ("Block attachments that could contain a virus",
 * https://technet.microsoft.com/en-us/library/cc736760(v=ws.10); the unsafe
 * list is KB 291387, https://technet.microsoft.com/en-us/library/dd277335.aspx).
 * The list below is Outlook's Level 1 list ("Attachment file types restricted
 * by Office Outlook 2007", https://technet.microsoft.com/EN-US/library/cc179163(v=office.12);
 * KB 829982, https://support.microsoft.com/kb/829982) plus the CiukiOS and
 * Windows 98 driver and library types.
 * A name without an extension is refused as well, because the shell may run
 * a native program by its contents. Such files can still be saved with
 * File > Save Attachments.
 * fx-f9update round 5 (review r4 finding 1): the shell resolves the name's
 * extension through HKCR, so the list is compared by the registry's own rule
 * (sdk/libreg/extfold.h). fx-regcase: that rule is Windows' (one UTF-16 unit
 * at a time after the XP uppercase table): "x.JS" is a .js script, while
 * "x.j<U+017F>" and "x.ln<U+212A>" are not .js or .lnk, there or here. */
#ifndef CIUKI_MAIL_ATTACHMENT_OPEN_H
#define CIUKI_MAIL_ATTACHMENT_OPEN_H
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "../desktop/protocol.h"   /* DESK_ARG_MAX */
#include "../files/reserved_name.h"   /* ciuki_reserved_device_name */
#include "../../sdk/libreg/extfold.h"   /* ciuki_reg_name_is: the registry's comparison */
#define MAIL_OPEN_STEM "/ciuki-mail-"   /* l10n-ignore: file name */
#define MAIL_OPEN_PATH_MAX 150          /* within DESK_ARG_MAX */
/* 1 when the attachment name must not be opened from mail. */
static inline int mail_attachment_blocked(const char *name)
{
    static const char *const blocked[] = {   /* Outlook's Level 1 list, plus the CiukiOS/Windows 98 program and script types */
        "ade", "adp", "app", "asp", "bas", "bat", "cer", "chm", "cmd", "com", "cpl", "crt", "csh", "der", "dll", "exe", "fxp",
        "hlp", "hta", "inf", "ins", "isp", "its", "js", "jse", "ksh", "lnk", "mad", "maf", "mag", "mam", "maq", "mar", "mas",
        "mat", "mau", "mav", "maw", "mda", "mdb", "mde", "mdt", "mdw", "mdz", "msc", "msh", "msi", "msp", "mst", "ocx", "ops",
        "pcd", "pif", "prf", "prg", "pst", "reg", "scf", "scr", "sct", "shb", "shs", "sys", "tmp", "url", "vb", "vbe", "vbs",
        "vxd", "ws", "wsc", "wsf", "wsh", "xnk", "desktop", "sh", "elf"};
    const char *dot = name ? strrchr(name, '.') : NULL;
    if (!dot || dot == name || !dot[1]) return 1;
    /* Trailing dots and spaces are dropped by Windows file names ("a.exe " opens a.exe). */
    if (name[strlen(name) - 1] == ' ' || name[strlen(name) - 1] == '.') return 1;
    for (unsigned i = 0; i < sizeof(blocked) / sizeof(blocked[0]); i++) if (ciuki_reg_name_is(dot + 1, blocked[i])) return 1;
    return 0;
}
/* fx-f9update round 3 (review r2 Low 2), round 4 (review r3 Low 1 and 2): the
 * file name File > Save Attachments and File > Open Attachment write for a
 * received name, as a Windows mail reader does. MS-OXCMAIL 2.2.3.4.1.1 "File
 * Name": "MIME readers SHOULD sanitize the resulting file name by removing
 * characters that are not legal but MAY instead replace illegal characters
 * with an underscore "_" (U+005F)"
 * (https://learn.microsoft.com/en-us/openspecs/exchange_server_protocols/ms-oxcmail/55f34e65-1955-4758-8f3a-ab1c64d74360).
 * Each character Windows forbids in a name ('\\' '/' ':' '*' '?' '"' '<' '>'
 * '|' and 1-31, "Naming Files, Paths, and Namespaces"), DEL and each byte of
 * an ill-formed UTF-8 sequence (RFC 3629) becomes '_'. The kernel stores names
 * in UCS-2 and refuses everything else with EILSEQ (path_decode in
 * src/kernel/fs/path.c; "Invalid UTF-8, surrogate encodings and non-BMP
 * characters MUST fail EILSEQ", docs/design/posix-subset.md), so a well-formed
 * sequence of four bytes (U+10000 and above, such as an emoji) becomes one '_'
 * and so do U+FFFE and U+FFFF: no character of a received name is refused by
 * the kernel. (A name too long for the chosen folder is shortened by
 * mail_attachment_shorten, round 5.)
 * Leading spaces and trailing spaces and dots are removed, as the Windows
 * Object Manager does when it creates a file (KB 2829981,
 * https://learn.microsoft.com/en-us/troubleshoot/windows-client/shell-experience/file-folder-name-whitespace-characters;
 * "Do not end a file or directory name with a space or a period", Naming
 * Files), so "." and ".." become empty. An empty result is attachment.bin. A
 * reserved device name (CON, PRN, AUX, NUL, COM1-9, LPT1-9, with or without
 * an extension, apps/files/reserved_name.h; the rule of Files) gets '_' in
 * front: "nul.txt" is "_nul.txt". A name is cut at a whole character to fit
 * capacity (>= 16). */
static inline void mail_attachment_clean_name(const char *name, char *out, size_t capacity)
{
    const unsigned char *s = (const unsigned char *)(name ? name : "");
    size_t o = 0;
    while (*s == ' ') s++;
    while (*s && o + 1 < capacity) {
        unsigned c = *s, k = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
        int ok = k != 0;
        for (unsigned i = 1; ok && i < k; i++) if ((s[i] & 0xc0) != 0x80) ok = 0;   /* a NUL ends the check */
        if (ok && k == 3 && ((c == 0xe0 && s[1] < 0xa0) || (c == 0xed && s[1] > 0x9f))) ok = 0;   /* overlong, surrogate */
        if (ok && k == 4 && ((c == 0xf0 && s[1] < 0x90) || (c == 0xf4 && s[1] > 0x8f))) ok = 0;   /* overlong, above U+10FFFF */
        if (!ok) { out[o++] = '_'; s++; continue; }
        if (k == 4 || (k == 3 && c == 0xef && s[1] == 0xbf && s[2] >= 0xbe)) { out[o++] = '_'; s += k; continue; }   /* not UCS-2, U+FFFE, U+FFFF */
        if (k == 1) { out[o++] = c < 32 || c == 127 || strchr("\\/:*?\"<>|", (int)c) ? '_' : (char)c; s++; continue; }
        if (o + k >= capacity) break;
        memcpy(out + o, s, k); o += k; s += k;
    }
    while (o && (out[o - 1] == '.' || out[o - 1] == ' ')) o--;
    out[o] = 0;
    if (!o) { snprintf(out, capacity, "%s", "attachment.bin"); return; }   /* l10n-ignore: file name */
    if (ciuki_reserved_device_name(out)) {
        while (o + 1 >= capacity) { o--; while (o && (out[o] & 0xc0) == 0x80) o--; }   /* room for '_': drop a whole character */
        memmove(out + 1, out, o); out[0] = '_'; o++;
        while (o && (out[o - 1] == '.' || out[o - 1] == ' ')) o--;
        out[o] = 0;
    }
}
/* The n-th candidate for a cleaned name: the name itself for n = 1, else
 * "<base> (n)<extension>", the extension being the text from the last dot
 * (none for a leading dot), as Files' fm_unique numbers "name (2)". 0 or
 * -ENAMETOOLONG. */
static inline int mail_attachment_numbered(const char *name, unsigned n, char *out, size_t capacity)
{
    const char *dot = strrchr(name, '.');
    if (!dot || dot == name) dot = name + strlen(name);
    int k = n <= 1 ? snprintf(out, capacity, "%s", name) : snprintf(out, capacity, "%.*s (%u)%s", (int)(dot - name), name, n, dot);
    return k < 0 || (size_t)k >= capacity ? -ENAMETOOLONG : 0;
}
/* fx-f9update round 5 (review r4 finding 3): shortens a cleaned name to at most
 * max_bytes bytes, as Windows shortens a name that does not fit MAX_PATH
 * ("Maximum Path Length Limitation", Naming Files, Paths, and Namespaces):
 * whole characters are removed from the end of the base name, the extension
 * (from the last dot, none for a leading dot) is kept, so the type the shell
 * resolves never changes. A name without an extension loses trailing dots
 * and spaces exposed by the cut; a base that becomes a reserved device name
 * ("console.txt" -> "con.txt") loses one more character. 0, or
 * -ENAMETOOLONG when even one character of base and the extension do not
 * fit (the name is unchanged then). */
static inline int mail_attachment_shorten(char *name, size_t max_bytes)
{
    size_t n = strlen(name);
    if (n <= max_bytes) return 0;
    const char *dot = strrchr(name, '.');
    size_t base = dot && dot != name ? (size_t)(dot - name) : n, ext = n - base;
    if (ext >= max_bytes) return -ENAMETOOLONG;
    size_t keep = max_bytes - ext;
    while (keep && (name[keep] & 0xc0) == 0x80) keep--;   /* a whole character */
    for (;;) {
        size_t cut = keep;
        if (!ext) while (cut && (name[cut - 1] == '.' || name[cut - 1] == ' ')) cut--;
        if (!cut) return -ENAMETOOLONG;
        char candidate[256];
        if (cut + ext >= sizeof(candidate)) return -ENAMETOOLONG;
        memcpy(candidate, name, cut); memcpy(candidate + cut, name + base, ext); candidate[cut + ext] = 0;
        if (!ciuki_reserved_device_name(candidate)) { memcpy(name, candidate, cut + ext + 1); return 0; }
        keep = cut - 1;
        while (keep && (name[keep] & 0xc0) == 0x80) keep--;
    }
}
/* 1 when path is <temp>/ciuki-mail-XXXXXX/<name>: six mkdtemp characters, one
 * file name component (no "/", control character, quote or leading dot) that
 * mail_attachment_blocked accepts, at most MAIL_OPEN_PATH_MAX bytes. */
static inline int mail_attachment_open_path(const char *temp, const char *path)
{
    size_t t = temp ? strlen(temp) : 0, s = sizeof(MAIL_OPEN_STEM) - 1;
    if (!t || temp[0] != '/' || temp[t - 1] == '/' || strstr(temp, "/.") || !path || strlen(path) > MAIL_OPEN_PATH_MAX) return 0;
    if (strncmp(path, temp, t) || strncmp(path + t, MAIL_OPEN_STEM, s)) return 0;
    const char *x = path + t + s;
    for (int i = 0; i < 6; i++) {
        char c = x[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
    }
    if (x[6] != '/') return 0;
    const char *name = x + 7;
    if (!name[0] || name[0] == '.' || strchr(name, '/')) return 0;
    for (const char *p = name; *p; p++) if ((unsigned char)*p < 32 || *p == 127 || *p == '"' || *p == '\\') return 0;
    return !mail_attachment_blocked(name);
}
/* fx-mail round 2: a link clicked in an HTML message that Mail may ask the desktop to open in the
 * browser (DESK_LAUNCH "netsurf"): one http or https URL with a host, printable ASCII only. The
 * desktop admits Mail's request only for such a URL. Round 3: up to DESK_URL_OPEN_MAX bytes (a
 * longer link than a launch argument travels as DESK_URL_OPEN chunks). */
static inline int mail_link_argument(const char *url)
{
    size_t n = url ? strlen(url) : 0, skip = n >= 7 && !strncasecmp(url, "http://", 7) ? 7 : n >= 8 && !strncasecmp(url, "https://", 8) ? 8 : 0;
    if (!skip || n > DESK_URL_OPEN_MAX || !url[skip] || url[skip] == '/') return 0;
    for (const char *p = url; *p; p++) if ((unsigned char)*p <= ' ' || (unsigned char)*p >= 127) return 0;
    return 1;
}
/* fx-mail round 3: a link too long for DESK_LAUNCH as DESK_URL_OPEN chunks (protocol.h) into
 * out[0..capacity); the count, or 0 when it is not a mail link or does not fit. */
#define MAIL_LINK_CHUNKS ((DESK_URL_OPEN_MAX + DESK_ARG_MAX - 1) / DESK_ARG_MAX)
static inline unsigned mail_link_chunks(const char *url, uint32_t serial, struct ciuki_message *out, unsigned capacity)
{
    size_t total = url ? strlen(url) : 0; unsigned n = 0;
    if (!serial || !mail_link_argument(url)) return 0;
    for (size_t offset = 0; offset < total; n++) {
        size_t bytes = total - offset; if (bytes > DESK_ARG_MAX) bytes = DESK_ARG_MAX;
        if (n == capacity) return 0;
        desk_message(&out[n], DESK_URL_OPEN, 16 + (unsigned)bytes); out[n].data[0] = DESK_SHELL_VERSION;
        desk_put32(out[n].data + 4, (uint32_t)offset); desk_put32(out[n].data + 8, (uint32_t)total); desk_put32(out[n].data + 12, serial);
        memcpy(out[n].data + 16, url + offset, bytes); offset += bytes;
    }
    return n;
}
#endif
