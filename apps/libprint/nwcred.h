/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21: the per-user NetWare credential cache of the print provider, kept as Windows 98 keeps passwords: a password list (PWL) per
 * user, filled by "Enter Network Password" and used for every later connection of that user without asking again (Resource Kit chapter 17,
 * "Access to NetWare servers is denied": Client for NetWare Networks uses the credentials of the preferred server for other servers; "save the password in
 * the cache"). The cache is <profile>/Settings/Security/netware.pwl (the folder the file-sharing password list uses), owner-only, written atomically.
 *
 * What is kept. Not the password: for each server the user name, the server's bindery object ID of that user and the 16-byte stored form of the password
 * (pp_nw_password_stored: the password upper-cased and shuffled with the object ID). That is what the NetWare login proof is computed from, so it is a
 * password-equivalent for that one server (the same trade as the LM hashes of the file-sharing list), but it is not the text the user typed and it is useless
 * to another server or another account; a changed object ID makes a cached entry unusable (pp_ncpc_login_stored refuses it: -ESTALE). The GUEST account is used
 * only when the user chose it for that server (flag CP_NWCRED_GUEST, no password).
 *
 * "Wanted" records: the print worker has no window. When a queue needs a credential it records the server (and the printer's slot) here and sends the
 * ordinary "Printing failed" notification, whose action "Open Printer" opens the queue; the Printers program then asks "Enter Network Password" once and
 * saves the answer. The file is <profile>/Settings/Security/netware.want. */
#ifndef CIUKI_LIBPRINT_NWCRED_H
#define CIUKI_LIBPRINT_NWCRED_H
#include <stddef.h>
#include <stdint.h>

#define CP_NWCRED_MAX 16u
#define CP_NWCRED_NAME 48u            /* server and user names with their NUL (bindery names are 47 characters at most) */
#define CP_NWCRED_GUEST 1u
#define CP_NWWANT_MAX 8u
struct cp_nwcred {
    char server[CP_NWCRED_NAME];      /* upper-case */
    char user[CP_NWCRED_NAME];
    uint32_t object_id;               /* of the user on that server; 0 for a GUEST choice that was never verified */
    uint32_t flags;                   /* CP_NWCRED_GUEST */
    uint8_t stored[16];
};
struct cp_nwwant { char server[CP_NWCRED_NAME]; uint32_t printer; };
/* The credential folder of the current profile (USERPROFILE of a valid profile root), or NULL: a machine-wide cache would serve every user. */
const char *cp_nwcred_dir(char *out, size_t cap);
/* 0 and the record, -ENOENT, -EIO (a damaged list), -EINVAL. Server names compare case-insensitively. */
int cp_nwcred_find(const char *dir, const char *server, struct cp_nwcred *out);
/* Adds or replaces the entry of the server: 0, -ENOSPC (CP_NWCRED_MAX servers), -EINVAL, -errno. */
int cp_nwcred_save(const char *dir, const struct cp_nwcred *);
int cp_nwcred_forget(const char *dir, const char *server);          /* 0 or -ENOENT */
/* Wanted records: add (per server; 1 when the record is new or moved to another printer, 0 when it was already there, -errno), list, remove. cp_nwwant_list returns the count (>= 0) or -errno. */
int cp_nwwant_add(const char *dir, const char *server, uint32_t printer);
int cp_nwwant_list(const char *dir, struct cp_nwwant out[CP_NWWANT_MAX]);
int cp_nwwant_remove(const char *dir, const char *server);
#endif
