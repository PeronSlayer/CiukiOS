/* fx-accounts2: the SSH service's account lookup (apps/sshd/port/ciuki_auth.c)
 * against the production ACCOUNT service's LOOKUP decoder and public-record
 * encoder (apps/accounts/protocol.c). Windows XP's "Accounts: Limit local
 * account use of blank passwords to console logon only" (enabled by
 * default) restricts blank-password network logons; this server has no
 * password authentication, so a blank-password administrator still logs on
 * with an authorized public key (the lead's update path); Windows-like names (spaces, accented letters) are looked up
 * case-insensitively; Standard users stay refused (design D2).
 * Built and run by tests/host/test_sshd.py. SPDX-License-Identifier: MIT */
#include "accounts.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

struct ciuki_ssh_account { uint32_t uid; uint32_t gid; int admin; char name[32]; char home[96]; char shell[80]; };
int ciuki_ssh_account_lookup(const char *name, struct ciuki_ssh_account *out);

int ciuki_ssh_profile_home(uint32_t uid, const char *name, int (*isdir)(const char *), char *out, size_t capacity);
/* img53L: a fake volume's directories for the home derivation. */
static const char *const *dirs;
static int fake_isdir(const char *path)
{
    for (unsigned i = 0; dirs && dirs[i]; i++) if (!strcmp(dirs[i], path)) return 1;
    return 0;
}

static int failures;
#define CHECK(x) do { if (!(x)) { failures++; fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

static struct acct_public fixture[] = {
    { 1000, ACCT_ENABLED | 2u, ACCT_ADMIN, "Mario Rossi", "" },
    { 1001, ACCT_ENABLED | 2u | ACCT_PUBLIC_BLANK_LOGON, ACCT_ADMIN, "Casa", "" },
    { 1002, ACCT_ENABLED | 2u, ACCT_ADMIN, "Nicol\xc3\xb2", "" },
    { 1003, ACCT_ENABLED, ACCT_STANDARD, "Bimbo", "" },
};
static char logged[400];
static unsigned rpcs;
void ciuki_ssh_log_line(int priority, const char *text) { (void)priority; snprintf(logged, sizeof(logged), "%s", text); }
/* The service side of ACCOUNTS LOOKUP: the real decoder must accept the
 * version-1 selector body the SSH service sends; the reply is the real
 * public encoding of the matching record. */
int __ciuki_account_rpc(uint32_t op, const void *body, uint32_t n, void *reply, uint32_t cap, uint32_t *used)
{
    rpcs++;
    struct acct_request q;
    if (op != 1 || acct_body_decode(2, 1, body, n, 0, &q) || q.operation != ACCT_LOOKUP) return EINVAL;
    struct acct_response r; memset(&r, 0, sizeof(r)); r.generation = 7;
    for (unsigned i = 0; i < sizeof(fixture) / sizeof(fixture[0]); i++)
        if (acct_name_equal(fixture[i].name, q.name)) { r.records[0] = fixture[i]; r.count = 1; }
    if (!r.count) return ESRCH;
    size_t bytes = 0;
    if (acct_public_encode(&r, reply, cap, &bytes)) return EIO;
    *used = (uint32_t)bytes;
    return 0;
}

int main(void)
{
    struct ciuki_ssh_account a;
    CHECK(!ciuki_ssh_account_lookup("mario rossi", &a) && a.uid == 1000 && a.admin && !strcmp(a.name, "Mario Rossi"));
    CHECK(!ciuki_ssh_account_lookup("NICOL\xc3\x92", &a) && a.uid == 1002 && !strcmp(a.name, "Nicol\xc3\xb2"));
    CHECK(!ciuki_ssh_account_lookup("casa", &a) && a.uid && a.admin);  /* key-only server: blank password grants nothing */
    CHECK(ciuki_ssh_account_lookup("Bimbo", &a) == ENOENT);                 /* Standard user (design D2) */
    unsigned before = rpcs;
    CHECK(ciuki_ssh_account_lookup("a/b", &a) == ENOENT && rpcs == before);   /* refused before any request */
    CHECK(ciuki_ssh_account_lookup("Nessuno", &a) == ENOENT);
    /* img53L: the session home follows the committed profile of either layout. */
    char home[96];
    static const char *const layout0[] = {"/Windows/Profiles", NULL};
    dirs = layout0;
    CHECK(!ciuki_ssh_profile_home(1000, "CiukiUser", fake_isdir, home, sizeof(home)) &&
          !strcmp(home, "/Windows/Profiles/u000003e8/Documents"));
    static const char *const native[] = {"/CiukiOS/Users", "/CiukiOS/Users/CiukiUser", "/CiukiOS/Users/Mario Rossi-000003e9",
                                         "/CiukiOS/Users/Mario Rossi", "/CiukiOS/Users/u000003ea", NULL};
    dirs = native;
    CHECK(!ciuki_ssh_profile_home(1000, "CiukiUser", fake_isdir, home, sizeof(home)) &&
          !strcmp(home, "/CiukiOS/Users/CiukiUser/Documents"));
    /* a uid-keyed folder belongs to this uid only and wins over a retired same-name folder */
    CHECK(!ciuki_ssh_profile_home(1001, "Mario Rossi", fake_isdir, home, sizeof(home)) &&
          !strcmp(home, "/CiukiOS/Users/Mario Rossi-000003e9/Documents"));
    CHECK(!ciuki_ssh_profile_home(1002, "NUL", fake_isdir, home, sizeof(home)) &&
          !strcmp(home, "/CiukiOS/Users/u000003ea/Documents"));
    CHECK(!ciuki_ssh_profile_home(1003, "Nessuno", fake_isdir, home, sizeof(home)) && !strcmp(home, "/Documents"));
    CHECK(!ciuki_ssh_profile_home(1000, "../System", fake_isdir, home, sizeof(home)) && !strcmp(home, "/Documents"));
    CHECK(ciuki_ssh_profile_home(1000, "CiukiUser", fake_isdir, home, 8) == ENAMETOOLONG);
    if (failures) return 1;
    puts("PASS SSH account lookup fx-accounts2: blank-password administrator keeps key-only SSH logon, "
         "Windows-like names case-insensitive through the real LOOKUP codec, Standard users and malformed names refused; "
         "img53L home on both profile layouts");
    return 0;
}
