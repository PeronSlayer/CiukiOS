/* SPDX-License-Identifier: MIT
 * fx-pointprint continuation 21, reworked in continuation 22: the per-user NetWare credential cache of the print provider, kept where Windows 98 keeps passwords: the
 * user's password list, filled by "Enter Network Password" ("Save this password in your password list") and used for every later connection of that user without
 * asking again (Resource Kit chapter 17, "Access to NetWare servers is denied": Client for NetWare Networks uses the credentials of the preferred server for other
 * servers; "save the password in the cache").
 *
 * Where. The kernel's per-logon password list (the Windows 98 MPR password cache, WNetCachePassword family): unlocked at logon, wiped from memory at logoff, stored
 * in the SYSTEM-only security folder that no user, administrator or program can read as a file (CIUKI_NETWORK_CACHE_SET/GET/REMOVE on /dev/net, nothing else is
 * written to the profile). The continuation 21 file <profile>/Settings/Security/netware.pwl, which held the password-equivalent in an owner-only user file, is gone
 * (a save removes a leftover one). A box left unchecked keeps the entry for this logon only (CP_NWCRED_SESSION: CIUKI_NETWORK_CACHE_SESSION, never written to the list).
 *
 * What is kept. Not the password: for each server the user name, the server's bindery object ID of that user and the 16-byte stored form of the password
 * (pp_nw_password_stored: the password upper-cased and shuffled with the object ID). That is what the NetWare login proof is computed from, so it is a
 * password-equivalent for that one server, but it is not the text the user typed and it is useless to another server or another account; a changed object ID makes
 * an entry unusable (pp_ncpc_login_stored refuses it: -ESTALE). The GUEST account is used only when the user chose it for that server (flag CP_NWCRED_GUEST, no
 * password). The entry is encoded in the list's user and password fields (see nwcred.c).
 *
 * Encryption at rest. Windows 98 encrypts USERNAME.PWL with a key derived from the logon password. The CiukiOS logon never gives the kernel or a program that password
 * (the account service keeps only PBKDF2 verifiers), so the stored list is protected by the SYSTEM-only path policy, not by a logon-derived cipher (decision recorded in
 * docs/design/printing-point-and-print.md, "Continuation 22").
 *
 * "Wanted" records: the print worker has no window. When a queue needs a credential it records the server (and the printer's slot) here and sends the
 * ordinary "Printing failed" notification, whose action "Open Printer" opens the queue; the Printers program then asks "Enter Network Password" once and
 * saves the answer. The file is <profile>/Settings/Security/netware.want (no secret in it). */
#ifndef CIUKI_LIBPRINT_NWCRED_H
#define CIUKI_LIBPRINT_NWCRED_H
#include <stddef.h>
#include <stdint.h>

#define CP_NWCRED_NAME 48u            /* server and user names with their NUL (bindery names are 47 characters at most) */
#define CP_NWCRED_GUEST 1u
#define CP_NWCRED_SESSION 2u          /* save only: keep it for this logon session (the "Save this password" box unchecked) */
#define CP_NWCRED_TYPE 0x4eu          /* the private type byte of the entries in the password list ('N') */
#define CP_NWCRED_KERNEL_FIELD 128u   /* size of the list's user and password fields */
#define CP_NWWANT_MAX 8u
struct cp_nwcred {
    char server[CP_NWCRED_NAME];      /* upper-case */
    char user[CP_NWCRED_NAME];
    uint32_t object_id;               /* of the user on that server; 0 for a GUEST choice that was never verified */
    uint32_t flags;                   /* CP_NWCRED_GUEST; CP_NWCRED_SESSION when saving */
    uint8_t stored[16];
};
struct cp_nwwant { char server[CP_NWCRED_NAME]; uint32_t printer; };
/* The credential folder of the current profile (USERPROFILE of a valid profile root), or NULL: a machine-wide cache would serve every user. */
const char *cp_nwcred_dir(char *out, size_t cap);
/* The password-list transport. op: CP_NWC_SET/GET/REMOVE; resource "NWNP32\\<SERVER>", type CP_NWCRED_TYPE; user and password are the 128-byte fields (GET fills
 * password). Returns 0 or -errno (-ENOENT: no entry). The default is the kernel's list through /dev/net (CiukiOS builds); host fixtures install their own. */
#define CP_NWC_SET 1u
#define CP_NWC_GET 2u
#define CP_NWC_REMOVE 3u
typedef int (*cp_nwcred_control_fn)(unsigned op, const char *resource, unsigned flags, char user[CP_NWCRED_KERNEL_FIELD], char password[CP_NWCRED_KERNEL_FIELD]);
void cp_nwcred_backend(cp_nwcred_control_fn);       /* NULL restores the default */
/* `dir` (cp_nwcred_dir) is the proof that the caller has a profile: an empty or relative one is -EINVAL and no machine-wide cache exists.
 * 0 and the record, -ENOENT, -EIO (a damaged entry), -EINVAL. Server names compare case-insensitively. */
int cp_nwcred_find(const char *dir, const char *server, struct cp_nwcred *out);
/* Adds or replaces the entry of the server: 0, -ENOSPC (the list is full), -EINVAL, -errno. */
int cp_nwcred_save(const char *dir, const struct cp_nwcred *);
int cp_nwcred_forget(const char *dir, const char *server);          /* 0 or -ENOENT */
/* Round c25 (Microsoft Service for NetWare Directory Services): the credential of an NDS tree. An NDS password cannot be kept in the bindery's stored form (the NDS login hash is shuffled with a
 * pseudo object ID the server draws for every login), so the list keeps what Windows 98's password list keeps for any network password: the user name and the password, in the same
 * sealed list (the kernel's per-logon list of the user: nothing readable without that logon, wiped at logoff). Two entries per tree (round c26: "NWNP32\\NDS\\<TREE>" holds the password, "NWNP32\\NDSUSER\\<TREE>" the NDS user name, complete or relative to the name context; 127 characters each, no bound on their sum). CP_NWCRED_SESSION keeps the entry for this logon only, as above. */
#define CP_NWCRED_NDS_PREFIX "NWNP32\\NDS\\"
#define CP_NWCRED_NDSUSER_PREFIX "NWNP32\\NDSUSER\\"      /* round c26: the user name of the tree's credential (nwcred.c) */
struct cp_ndscred {
    char tree[CP_NWCRED_NAME];                 /* upper-case */
    char user[CP_NWCRED_KERNEL_FIELD];
    char password[CP_NWCRED_KERNEL_FIELD];
    uint32_t flags;                            /* CP_NWCRED_SESSION when saving */
};
int cp_nwcred_find_nds(const char *dir, const char *tree, struct cp_ndscred *out);     /* 0 and the record, -ENOENT, -EIO (a damaged entry), -EINVAL; `out` is cleared on a failure */
int cp_nwcred_save_nds(const char *dir, const struct cp_ndscred *);                    /* 0, -ENOSPC, -EINVAL, -errno */
int cp_nwcred_forget_nds(const char *dir, const char *tree);                           /* 0 or -ENOENT */
/* Wanted records: add (per server; 1 when the record is new or moved to another printer, 0 when it was already there, -errno), list, remove. cp_nwwant_list returns the count (>= 0) or -errno. */
int cp_nwwant_add(const char *dir, const char *server, uint32_t printer);
int cp_nwwant_list(const char *dir, struct cp_nwwant out[CP_NWWANT_MAX]);
int cp_nwwant_remove(const char *dir, const char *server);
#endif
