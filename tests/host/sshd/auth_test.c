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
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

struct ciuki_ssh_account { uint32_t uid; uint32_t gid; int admin; char name[32]; char home[96]; char shell[80]; };
int ciuki_ssh_account_lookup(const char *name, struct ciuki_ssh_account *out);

int ciuki_ssh_profile_home(uint32_t uid, char *out, size_t capacity);
int ciuki_ssh_authorized_keys_path(uint32_t uid, char *out, size_t capacity);
static const char *roots[] = {"/CiukiOS/Users/OldName", "/CiukiOS/Users/Casa-000003e9",
                               "/Windows/Profiles/u00000003", "/CiukiOS/Users/Bimbo"};
static int profile_error, corrupt;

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
    if (acct_body_decode(2, op, body, n, 0, &q)) return EINVAL;
    if (op == 8 && q.operation == ACCT_PROFILE) {
        if (profile_error) return profile_error;
        if (q.uid < 1000 || q.uid >= 1004) return ESRCH;
        if (cap < 272) return EIO;
        uint8_t *p = reply; memset(p,0,272);
        p[0]=1; p[4]=16; p[5]=1; /* version, size=272 */
        p[8]=(uint8_t)q.uid; p[9]=(uint8_t)(q.uid>>8); p[16]=7; p[24]=5;
        snprintf((char *)p+32,64,"%s",roots[q.uid-1000]);
        snprintf((char *)p+96,96,"%s/Documents",roots[q.uid-1000]);
        if (corrupt) p[8]++;
        *used=272; return 0;
    }
    if (op != 1 || q.operation != ACCT_LOOKUP) return EINVAL;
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
    setvbuf(stdout,NULL,_IONBF,0);
    struct ciuki_ssh_account a;
    CHECK(!ciuki_ssh_account_lookup("mario rossi", &a) && a.uid == 1000 && a.admin && !strcmp(a.name, "Mario Rossi"));
    CHECK(!ciuki_ssh_account_lookup("NICOL\xc3\x92", &a) && a.uid == 1002 && !strcmp(a.name, "Nicol\xc3\xb2"));
    CHECK(!ciuki_ssh_account_lookup("casa", &a) && a.uid && a.admin);  /* key-only server: blank password grants nothing */
    CHECK(ciuki_ssh_account_lookup("Bimbo", &a) == ENOENT);                 /* Standard user (design D2) */
    unsigned before = rpcs;
    CHECK(ciuki_ssh_account_lookup("a/b", &a) == ENOENT && rpcs == before);   /* refused before any request */
    CHECK(ciuki_ssh_account_lookup("Nessuno", &a) == ENOENT);
    /* Renamed login and somebody else's plausible suffix never determine HOME. */
    CHECK(!ciuki_ssh_account_lookup("mario rossi", &a) && !strcmp(a.home,"/CiukiOS/Users/OldName/Documents"));
    CHECK(!ciuki_ssh_account_lookup("casa", &a) && !strcmp(a.home,"/CiukiOS/Users/Casa-000003e9/Documents"));
    CHECK(!ciuki_ssh_account_lookup("NICOL\xc3\x92", &a) && !strcmp(a.home,"/Windows/Profiles/u00000003/Documents"));
    char home[96];
    CHECK(ciuki_ssh_profile_home(1000,home,8)==ENAMETOOLONG);
    profile_error=EACCES; CHECK(ciuki_ssh_account_lookup("Casa",&a)==EACCES);
    profile_error=ESRCH; CHECK(ciuki_ssh_account_lookup("Casa",&a)==ENOENT);
    profile_error=0; corrupt=1; CHECK(ciuki_ssh_account_lookup("Casa",&a)==EIO);
    corrupt=0;
    /* fx-folderids round 2: authorized_keys in the SETTINGS folder of the
     * process's session (the SYSTEM daemon has no profile: the layout-0
     * spelling, which the view resolves); a native session names the folder. */
    char keys[128];
    unsetenv("USERPROFILE");
    CHECK(!ciuki_ssh_authorized_keys_path(1000,keys,sizeof(keys)) && !strcmp(keys,"/System/Settings/SSH/u000003e8/authorized_keys"));
    setenv("USERPROFILE","/CiukiOS/Users/Casa",1);
    CHECK(!ciuki_ssh_authorized_keys_path(1000,keys,sizeof(keys)) && !strcmp(keys,"/CiukiOS/System/Settings/SSH/u000003e8/authorized_keys"));
    CHECK(ciuki_ssh_authorized_keys_path(1000,keys,40)==ENAMETOOLONG);
    unsetenv("USERPROFILE");
    if (failures) return 1;
    puts("PASS SSH account lookup fx-accounts2: blank-password administrator keeps key-only SSH logon, "
         "Windows-like names case-insensitive through the real LOOKUP codec, Standard users and malformed names refused; "
         "img53L home on both profile layouts; authorized_keys by the SETTINGS folder ID");
    return 0;
}
