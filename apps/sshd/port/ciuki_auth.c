/* CiukiOS SSH account lookup: public LOOKUP followed by the narrowly
 * authorized PROFILE query of the committed ACCOUNT/OWNER binding.
 * A rename never changes HOME; directory existence is not ownership.
 * SPDX-License-Identifier: MIT */
#include "ciuki_port.h"
#include "../../accounts/account_rules.h"
#include "../../../sdk/private/machine_folders.h" /* fx-folderids */
#include <ciuki/abi.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>

int __ciuki_account_rpc(uint32_t, const void *, uint32_t, void *, uint32_t, uint32_t *);
enum { ACCOUNTS_LOOKUP = 1, ACCOUNTS_PROFILE = 8 };
int ciuki_ssh_session_admin;

static uint32_t rd32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v)
{ for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
/* fx-accounts2: the account service's case-insensitive name comparison. */
static int same_name(const char *a, const char *b) { return acct_rule_name_equal(a, b); }
static int field(const uint8_t *p, size_t n)
{
    const uint8_t *end = memchr(p, 0, n);
    if (!end || end == p) return 0;
    for (const uint8_t *q = end; q < p + n; q++) if (*q) return 0;
    return 1;
}

int ciuki_ssh_profile_home(uint32_t uid, char *out, size_t capacity)
{
    if (!out || !capacity || !uid || uid == CIUKI_UID_INVALID) return EINVAL;
    uint8_t body[312] = {0}, reply[272] = {0}; uint32_t used = 0;
    wr32(body, 1); wr32(body + 36, uid);
    int r = __ciuki_account_rpc(ACCOUNTS_PROFILE, body, sizeof(body), reply, sizeof(reply), &used);
    if (r) return r == ESRCH ? ENOENT : r;
    if (used != sizeof(reply) || rd32(reply) != 1 || rd32(reply + 4) != sizeof(reply) ||
        rd32(reply + 8) != uid || rd32(reply + 12) ||
        !(rd32(reply + 16) | rd32(reply + 20)) || !(rd32(reply + 24) | rd32(reply + 28)) ||
        !field(reply + 32, 64) || !field(reply + 96, 96) || reply[32] != '/') return EIO;
    char expected[96];
    int n = snprintf(expected, sizeof(expected), "%s/Documents", (const char *)reply + 32);
    if (n < 0 || (size_t)n >= sizeof(expected) || strcmp(expected, (const char *)reply + 96)) return EIO;
    if ((size_t)n >= capacity) return ENAMETOOLONG;
    memcpy(out, reply + 96, (size_t)n + 1);
    return 0;
}

/* Account names: the account service's rule (apps/accounts/account_rules.h:
 * up to 31 bytes of UTF-8, spaces and accented letters allowed); the SSH
 * user name is matched case-insensitively like the logon screen does, and
 * the stored spelling is returned. */
int ciuki_ssh_account_lookup(const char *name, struct ciuki_ssh_account *out)
{
    if (!name || !out) return EINVAL;
    memset(out, 0, sizeof(*out));
    size_t n = strlen(name);
    if (!n || n > 31 || !acct_rule_name_stored(name)) return ENOENT;
    if (same_name(name, "SYSTEM")) return ENOENT; /* SYSTEM is not an account */
    uint8_t body[312], reply[272];
    uint32_t used = 0;
    memset(body, 0, sizeof(body));
    wr32(body, 1);
    wr32(body + 24, (uint32_t)n);
    memcpy(body + 48, name, n);
    int r = __ciuki_account_rpc(ACCOUNTS_LOOKUP, body, sizeof(body), reply, 160, &used);
    if (r) return r == ESRCH || r == ENOENT ? ENOENT : r;
    uint32_t groups = rd32(reply + 20), flags = rd32(reply + 24);
    if (used != 160 || rd32(reply) != 1 || rd32(reply + 4) != 1 || rd32(reply + 28) || !groups || (groups & ~7u) ||
        !field(reply + 32, 32) || !same_name((const char *)reply + 32, name)) return EIO;
    out->uid = rd32(reply + 16);
    if (out->uid == CIUKI_UID_SYSTEM || out->uid == CIUKI_UID_INVALID) return ENOENT;
    out->gid = (groups & 4u) ? CIUKI_GID_GUESTS : CIUKI_GID_USERS;
    out->admin = groups == 3u; /* ACCT_ADMIN == 3, ACCT_STANDARD == 2, ACCT_GUEST == 4 */
    /* Review decision (design D2, until per-account remote sessions exist):
     * only enabled, non-guest administrator accounts may authenticate; the
     * shell runs in the SYSTEM lineage, so a standard account would read
     * what the kernel denies it at the console. Unknown and refused accounts
     * are the same ENOENT to the client ("nonexistent user" in the log). */
    if (!(flags & 1u) || groups != 3u) return ENOENT; /* enabled and exactly ACCT_ADMIN */
    /* fx-accounts2: Windows XP's "Limit local account use of blank passwords to
     * console logon only" restricts network logons that present a blank
     * password. This server has no password authentication at all
     * (DROPBEAR_SVR_PASSWORD_AUTH 0, localoptions.h): only an administrator's
     * authorized public key logs on, so a blank account password grants nothing
     * over the network and key logons stay allowed. */
    memcpy(out->name, reply + 32, 32);
    int home = ciuki_ssh_profile_home(out->uid, out->home, sizeof(out->home));
    if (home) return home;
    snprintf(out->shell, sizeof(out->shell), "/WINDOWS/COMMAND/ciuki-shell");
    return 0;
}

/* Public keys live where the trial configuration can install them before the
 * first logon creates a profile: /System/Settings/SSH/u<uid hex>/authorized_keys
 * (PROGRAM class: everyone reads, administrators and SYSTEM write). The
 * folder is keyed by uid like the profile roots (a rename of the account
 * keeps its keys; names are case-insensitive and may hold spaces). */
int ciuki_ssh_authorized_keys_path(uint32_t uid, char *out, size_t capacity)
{
    if (!out) return EINVAL;
    /* fx-folderids: the SETTINGS folder of this process's session (the
     * SYSTEM daemon has no profile and keeps the compatibility spelling). */
    char legacy[64], spelled[96];
    snprintf(legacy, sizeof(legacy), "/System/Settings/SSH/u%08x/authorized_keys", (unsigned)uid);
    int n = snprintf(out, capacity, "%s", ciuki_settings_path(legacy, spelled, sizeof(spelled)));
    return n < 0 || (size_t)n >= capacity ? ENAMETOOLONG : 0;
}
