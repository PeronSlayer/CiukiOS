/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2: apps/terminal/admin_users.c through the console
 * front-end (cmd /C and interactive input over pipes) on fake providers:
 * NET USER, NET LOCALGROUP, NET SHARE, NET CONFIG, PROGRAMS, SETUP, SC and
 * SCHTASKS (the real task store of apps/systools/sched.c), their Windows
 * messages and exit codes, /? and the audit records. */
#include "../../../apps/terminal/console.h"
#include "../../../apps/terminal/admin_users.h"
#include "fake_vfs.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int console_test_pipe(int fds[2]);
long console_test_write(int fd, const void *p, unsigned long n);
int console_test_close(int fd);
int console_test_create(const char *path);
int console_test_unlink(const char *path);
char *console_test_slurp(int fd);

static struct term_console console;
static char output_path[512], audit_log[16384], launched[256], last_password[64];

/* ---- accounts ---- */
static struct cpa_record accounts_rows[CPA_MAX];
static unsigned accounts_count, self_uid = 1000;
static int self_admin_flag = 1;
static void accounts_reset(void)
{
    memset(accounts_rows, 0, sizeof(accounts_rows));
    accounts_rows[0] = (struct cpa_record){500, CPA_ENABLED | CPA_ADMIN, 3, "CiukiAdministrator", ""};
    accounts_rows[1] = (struct cpa_record){501, 0, 4, "Guest", ""};
    accounts_rows[2] = (struct cpa_record){1000, CPA_ENABLED | CPA_ADMIN, 3, "Owner", ""};
    accounts_rows[3] = (struct cpa_record){1001, CPA_ENABLED | CPA_BLANK, 2, "Bob", ""};
    accounts_count = 4;
}
static struct cpa_record *account(uint32_t uid)
{
    for (unsigned i = 0; i < accounts_count; i++) if (accounts_rows[i].uid == uid) return &accounts_rows[i];
    return NULL;
}
static int accounts(void *ctx, struct cpa_request *q, struct cpa_view *v)
{
    (void)ctx; int e = 0; struct cpa_record *r = q->uid ? account(q->uid) : NULL;
    switch (q->action) {
    case CPA_READ: break;
    case CPA_CREATE:
        if (strcmp(q->password, q->confirm)) e = -EDOM;
        else { accounts_rows[accounts_count] = (struct cpa_record){1002 + accounts_count, q->enable ? CPA_ENABLED : 0, q->admin ? 3u : 2u, "", ""};
               snprintf(accounts_rows[accounts_count].name, CPA_NAME, "%s", q->name); accounts_count++; snprintf(last_password, sizeof(last_password), "%s", q->password); }
        break;
    case CPA_DELETE:
        if (!r) e = -ENOENT; else if (r->uid == self_uid || r->uid < 1000) e = -EPERM;
        else { *r = accounts_rows[--accounts_count]; }
        break;
    case CPA_PASSWORD: if (!r) e = -ENOENT; else snprintf(last_password, sizeof(last_password), "%s", q->password); break;
    case CPA_TYPE: if (!r) e = -ENOENT; else if (r->uid == 501) e = -EPERM; else r->groups = q->admin ? 3 : 2; break;
    case CPA_ENABLE: if (!r) e = -ENOENT; else r->flags = q->enable ? (r->flags | CPA_ENABLED) : (r->flags & ~CPA_ENABLED); break;
    default: e = -EINVAL;
    }
    memset(v, 0, sizeof(*v)); v->valid = 1; v->self_uid = self_uid; v->self_admin = self_admin_flag; v->count = accounts_count;
    memcpy(v->records, accounts_rows, sizeof(accounts_rows));
    return e;
}
/* ---- sharing ---- */
static struct ns_config share_state; static int share_saves;   /* checked in test_net_share_config */
static int share_load(void *ctx, struct ns_config *c) { (void)ctx; *c = share_state; return 0; }
static int share_save(void *ctx, struct ns_config *c) { (void)ctx; share_state = *c; share_saves++; return 0; }
static int share_valid(const struct ns_config *c)
{
    for (unsigned i = 0; i < NS_SHARES; i++) {
        const struct ns_share *s = &c->shares[i]; if (!s->present) continue;
        if (!s->name[0] || (s->type == NS_DISK && s->path[0] != '/')) return 0;
        if (s->access == NS_PASSWORD && !s->read_set && !s->full_set) return 0;
        for (unsigned k = i + 1; k < NS_SHARES; k++) if (c->shares[k].present && !strcmp(c->shares[k].name, s->name)) return 0;
    }
    return 1;
}
static int lm_hash(const char *password, uint8_t hash[16]) { memset(hash, 0, 16); memcpy(hash, password, strlen(password) < 16 ? strlen(password) : 16); return 0; }
static struct cp_provider_view provider_state; static int provider_calls;   /* checked in test_sc */
static char remote_password[16];
static int provider(void *ctx, struct cp_provider_request *q, struct cp_provider_view *v)
{
    (void)ctx; provider_calls++;
    int e = 0;
    if (q->operation == CP_PROVIDER_CONFIGURE) {
        provider_state.files = q->view.files; provider_state.printers = q->view.printers; provider_state.browse = q->view.browse;
        memcpy(provider_state.computer, q->view.computer, 16); memcpy(provider_state.workgroup, q->view.workgroup, 16);
        memcpy(provider_state.wins, q->view.wins, sizeof(provider_state.wins));
    } else if (q->operation == CP_PROVIDER_REMOTE_ADMIN) {
        if (q->view.remote_admin && !provider_state.files) e = -ENOTCONN;
        else { provider_state.remote_admin = q->view.remote_admin; snprintf(remote_password, sizeof(remote_password), "%s", q->password); }
    } else if (q->operation == CP_PROVIDER_PASSWORD) e = strcmp(q->old_password, "old") ? -EACCES : 0;
    *v = provider_state;
    memset(q->old_password, 0, sizeof(q->old_password)); memset(q->password, 0, sizeof(q->password)); memset(q->confirm, 0, sizeof(q->confirm));
    return e;
}
/* ---- programs and components ---- */
static struct desk_uninstall_entry programs_rows[3]; static unsigned programs_count; static char removed[64];
static void programs_reset(void)
{
    memset(programs_rows, 0, sizeof(programs_rows));
    snprintf(programs_rows[0].name, 64, "Paint Shop"); programs_rows[0].kind = 0; programs_rows[0].estimated_kb = 1234;
    snprintf(programs_rows[1].name, 64, "Doom"); programs_rows[1].kind = 1; programs_rows[1].disk_bytes = 30u * 1024 * 1024;
    snprintf(programs_rows[2].name, 64, "Calculator"); programs_rows[2].kind = 3; programs_rows[2].no_remove = 1;
    programs_count = 3; removed[0] = 0;
}
static int programs_list(void *ctx, struct desk_uninstall_entry *out, unsigned cap, int *more)
{ (void)ctx; assert(cap >= programs_count); memcpy(out, programs_rows, programs_count * sizeof(*out)); *more = 0; return (int)programs_count; }
static int program_remove(void *ctx, const struct desk_uninstall_entry *e) { (void)ctx; snprintf(removed, sizeof(removed), "%s", e->name); return e->kind == 0 ? -ENOTSUP : 0; }
/* fx-sshchk: the provider's Uninstall registry answer of the last listing. */
static int programs_registry; static int programs_state(void *ctx) { (void)ctx; return programs_registry; }
static struct cp_component components_rows[2]; static char component_change[64];
static int components(void *ctx, int action, const char *id, struct cp_component *rows, unsigned cap, int *change)
{
    (void)ctx; assert(cap >= 2); *change = 0;
    if (action >= 0) {
        snprintf(component_change, sizeof(component_change), "%s:%d", id, action);
        if (!strcmp(id, "games")) *change = CP_COMPONENT_NO_CD;
        else if (strcmp(id, "cdplayer")) *change = -ENOENT;
        else components_rows[0].present = (unsigned)action;
    }
    memcpy(rows, components_rows, sizeof(components_rows)); return 2;
}
static int startdisks;
static int startup_disk(void *ctx, unsigned drive) { (void)ctx; assert(drive == 0); startdisks++; return 0; }
/* ---- scheduled tasks ---- */
static char schedule_text[SS_TEXT]; static size_t schedule_length;
static int schedule_load(void *ctx, char *text, size_t cap, size_t *length)
{ (void)ctx; if (!schedule_length) return -ENOENT; assert(schedule_length <= cap); memcpy(text, schedule_text, schedule_length); *length = schedule_length; return 0; }
static int schedule_save(void *ctx, const char *text, size_t length)
{ (void)ctx; assert(length < sizeof(schedule_text)); memcpy(schedule_text, text, length); schedule_text[length] = 0; schedule_length = length; return 0; }
static int64_t now_minutes(void *ctx) { (void)ctx; return 29920320 + 720; }   /* 2026-11-21 12:00, a Saturday */
/* fx-schtasks round 2: another user's list (SCHTASKS /RU), keyed by uid, with the kernel's refusal simulated */
static char user_text[2][SS_TEXT]; static size_t user_length[2]; static int user_error;
static int user_slot(uint32_t uid) { return uid == 1001 ? 0 : uid == 1000 ? 1 : -1; }
static int schedule_load_user(void *ctx, uint32_t uid, char *text, size_t cap, size_t *length)
{
    (void)ctx; int k = user_slot(uid); if (k < 0) return -ENOENT; if (user_error) return user_error;
    if (!user_length[k]) return -ENOENT; assert(user_length[k] <= cap); memcpy(text, user_text[k], user_length[k]); *length = user_length[k]; return 0;
}
static int schedule_save_user(void *ctx, uint32_t uid, const char *text, size_t length)
{
    (void)ctx; int k = user_slot(uid); if (k < 0) return -ENOENT; if (user_error) return user_error;
    assert(length < sizeof(user_text[k])); memcpy(user_text[k], text, length); user_text[k][length] = 0; user_length[k] = length; return 0;
}
static int boot_identity(char out[ST_BOOT]) { strcpy(out, "boot-9"); return 0; }

static const struct term_users_host fake_users = {
    .accounts = accounts, .name_trim = cpa_name_trim, .name_check = cpa_name_check, .share_load = share_load, .share_save = share_save, .share_valid = share_valid, .lm_hash = lm_hash,
    .provider = provider, .programs_list = programs_list, .program_remove = program_remove, .programs_state = programs_state, .components = components,
    .startup_disk = startup_disk, .schedule_load = schedule_load, .schedule_save = schedule_save, .now_minutes = now_minutes,
    .schedule_load_user = schedule_load_user, .schedule_save_user = schedule_save_user, .boot_identity = boot_identity,
    .st_load = st_load, .st_save = st_save, .st_add = st_add, .st_remove = st_remove, .st_next = st_next, .st_minutes = st_minutes,
};
static int processes(void *ctx, void *buffer, unsigned size)
{
    (void)ctx; assert(size >= sizeof(struct ciuki_proc_system) + 3 * sizeof(struct ciuki_proc_record));
    struct ciuki_proc_system s = {.version = 1, .size = sizeof(s), .records = 3, .processes = 3, .usable_pages = 32768, .free_pages = 16384};
    memcpy(buffer, &s, sizeof(s));
    static const char *const names[] = {"/System/Services/sshd", "/Programs/desktop", "/Programs/netshare"};
    for (unsigned i = 0; i < 3; i++) {
        struct ciuki_proc_record r = {.version = 1, .size = sizeof(r), .pid = 10 + i, .ppid = 1, .state = CIUKI_PROC_LIVE, .resident_pages = 10};
        snprintf(r.name, sizeof(r.name), "%s", names[i]);
        memcpy((char *)buffer + sizeof(s) + i * sizeof(r), &r, sizeof(r));
    }
    return 3;
}
static void audit(void *ctx, const char *text) { (void)ctx; strncat(audit_log, text, sizeof(audit_log) - strlen(audit_log) - 2); strcat(audit_log, "\n"); }
static int launch(void *ctx, const char *name, const char *path) { (void)ctx; snprintf(launched, sizeof(launched), "%s|%s", name, path ? path : "-"); return 0; }
static int cwd(void *ctx, const char *path) { (void)ctx; (void)path; return 0; }
static int system_info(void *ctx, struct term_system_info *s) { (void)ctx; strcpy(s->host_name, "CIUKI-T23"); strcpy(s->user, "Owner"); return 0; }

static int session_mode(int pty, const char *input, int argc, char **argv, char **out)
{
    int in[2]; assert(!console_test_pipe(in));
    size_t n = strlen(input);
    assert(console_test_write(in[1], input, n) == (long)n); console_test_close(in[1]);
    int o = console_test_create(output_path); assert(o >= 0);
    struct term_host h = {0};
    h.fs = fake_vfs; h.processes = processes; h.audit = audit; h.launch = launch; h.cwd = cwd; h.system_info = system_info; h.users = &fake_users;
    memset(&console, 0, sizeof(console));
    assert(!term_console_open(&console, &h, in[0], o, pty));
    int status = term_console_main(&console, argc, argv);
    term_console_close(&console);
    console_test_close(in[0]);
    *out = console_test_slurp(o); assert(*out); console_test_close(o);
    return status;
}
static int session(const char *input, int argc, char **argv, char **out) { return session_mode(0, input, argc, argv, out); }
static int single_input(const char *line, const char *input, char **out)
{
    char *argv[] = {"cmd", "/C", (char *)line, NULL};
    return session(input, 3, argv, out);
}
static int single(const char *line, char **out) { return single_input(line, "", out); }
#define HAS(text, needle) do { if (!strstr(text, needle)) { fprintf(stderr, "missing [%s] in:\n%s\n", needle, text); assert(0); } } while (0)
#define LACKS(text, needle) do { if (strstr(text, needle)) { fprintf(stderr, "unexpected [%s] in:\n%s\n", needle, text); assert(0); } } while (0)
#define RUNIN(line, input, status) do { free(o); o = NULL; int s_ = single_input(line, input, &o); if (s_ != (status)) { fprintf(stderr, "%s -> %d (want %d):\n%s\n", line, s_, (status), o); assert(0); } } while (0)
#define RUN(line, status) do { free(o); o = NULL; int s_ = single(line, &o); if (s_ != (status)) { fprintf(stderr, "%s -> %d (want %d):\n%s\n", line, s_, (status), o); assert(0); } } while (0)

static void test_net_user(void)
{
    char *o = NULL;
    accounts_reset();
    RUN("NET USER", 0);
    HAS(o, "User accounts for \\\\CIUKI-T23"); HAS(o, "CiukiAdministrator"); HAS(o, "Bob"); HAS(o, "The command completed successfully.");
    RUN("net user bob", 0);
    HAS(o, "User name                    Bob"); HAS(o, "Account type                 Standard user"); HAS(o, "Password required            No");
    HAS(o, "*Users"); LACKS(o, "*Administrators");
    RUN("NET USER nobody", 2);
    HAS(o, "The user name could not be found."); HAS(o, "NET HELPMSG 2221");
    RUN("NET USER Carol s3cret /ADD", 0);
    assert(accounts_count == 5 && !strcmp(accounts_rows[4].name, "Carol") && accounts_rows[4].groups == 2 && !strcmp(last_password, "s3cret"));
    HAS(audit_log, "net user add name=Carol result=0"); LACKS(audit_log, "s3cret");
    RUN("NET USER carol x /ADD", 2);
    HAS(o, "The account already exists.");
    RUN("NET USER Bad/Name /ADD", 2);
    HAS(o, "The user name is not valid");
    /* * asks twice without echo; the answers come from the session's input */
    RUNIN("NET USER Bob *", "pa55\npa55\n", 0);
    HAS(o, "Type a password for the user:"); HAS(o, "Retype the password to confirm:"); LACKS(o, "pa55");
    assert(!strcmp(last_password, "pa55"));
    /* The pty: a built-in reads several typed lines through the console's
     * line editor (child_input and pump, as DISKPART's prompt does): echo
     * '*', Backspace, the lines typed ahead in one burst, then the prompt's
     * type-ahead after the command. */
    {
        char *argv[] = {"cmd", NULL};
        free(o); o = NULL;
        const char *keys = "NET USER Bob *\rpq\x7f" "a77\rpa77\rECHO after=%ERRORLEVEL%\r";
        assert(session_mode(1, keys, 1, argv, &o) == 0);
        HAS(o, "Type a password for the user: **\b \b***\r\n"); HAS(o, "Retype the password to confirm: ****\r\n");
        HAS(o, "after=0\r\n"); LACKS(o, "pa77"); assert(!strcmp(last_password, "pa77"));
        free(o); o = NULL;
        assert(session_mode(1, "NET USER Bob *\rab\x03" "ECHO back\r", 1, argv, &o) == 0);
        HAS(o, "^C\r\n"); HAS(o, "back\r\n"); assert(!strcmp(last_password, "pa77"));
    }
    RUNIN("NET USER Bob *", "one\ntwo\n", 2);
    HAS(o, "The passwords do not match.");
    RUN("NET USER Bob /ACTIVE:NO", 0);
    assert(!(account(1001)->flags & CPA_ENABLED)); HAS(audit_log, "net user active name=Bob uid=1001 active=0 result=0");
    RUN("NET USER Owner /DELETE", 2);
    HAS(o, "System error 5 has occurred."); HAS(o, "Access is denied.");
    RUN("NET USER Carol /DELETE", 0);
    assert(accounts_count == 4); HAS(audit_log, "net user delete name=Carol");
    RUN("NET USER Bob /ADD /DELETE", 2);   /* syntax: the engine's error, exit 2 */
    RUN("NET USER /DOMAIN", 2);
    HAS(o, "not a member of a domain");
    free(o);
}
static void test_net_localgroup(void)
{
    char *o = NULL;
    accounts_reset();
    RUN("NET LOCALGROUP", 0);
    HAS(o, "Aliases for \\\\CIUKI-T23"); HAS(o, "*Administrators\n*Users\n*Guests\n");
    RUN("NET LOCALGROUP Administrators", 0);
    HAS(o, "Alias name     Administrators"); HAS(o, "CiukiAdministrator\nOwner\n"); LACKS(o, "Bob\n");
    RUN("NET LOCALGROUP users", 0);
    HAS(o, "Owner\nBob\n");
    RUN("NET LOCALGROUP Administrators Bob /ADD", 0);
    assert(account(1001)->groups == 3); HAS(audit_log, "net localgroup Administrators add name=Bob uid=1001 result=0");
    RUN("NET LOCALGROUP Administrators Bob /ADD", 2);
    HAS(o, "System error 1378");
    RUN("NET LOCALGROUP Administrators Bob /DELETE", 0);
    assert(account(1001)->groups == 2);
    RUN("NET LOCALGROUP Administrators Bob /DELETE", 2);
    HAS(o, "System error 1377");
    RUN("NET LOCALGROUP Administrators Ghost /ADD", 2);
    HAS(o, "System error 1387");
    RUN("NET LOCALGROUP Users Bob /DELETE", 2);
    HAS(o, "the group follows the account type"); HAS(audit_log, "refused net localgroup Users delete");
    RUN("NET LOCALGROUP Users Bob /ADD", 2);
    HAS(o, "System error 1378");
    RUN("NET LOCALGROUP Gamers", 2);
    HAS(o, "The specified local group does not exist.");
    RUN("NET LOCALGROUP Gamers /ADD", 2);
    HAS(o, "fixed groups");
    free(o);
}
static void test_net_share_config(void)
{
    char *o = NULL;
    memset(&share_state, 0, sizeof(share_state));
    memset(&provider_state, 0, sizeof(provider_state));
    strcpy(provider_state.computer, "CIUKI-T23"); strcpy(provider_state.workgroup, "WORKGROUP"); provider_state.browse = 1;
    int saves = share_saves;
    RUN("NET SHARE DOCS=C:\\Documents /REMARK:\"My files\"", 0);
    assert(share_saves == saves + 1);
    HAS(o, "DOCS was shared successfully.");
    assert(share_state.shares[0].present && !strcmp(share_state.shares[0].path, "/Documents") && share_state.shares[0].access == NS_READ);
    HAS(audit_log, "net share DOCS type=disk access=0 result=0");
    RUN("NET SHARE", 0);
    HAS(o, "Share name   Resource"); HAS(o, "DOCS         C:\\Documents"); HAS(o, "My files");
    RUN("NET SHARE DOCS=C:\\Documents", 2);
    HAS(o, "The name has already been shared.");
    RUN("NET SHARE DOCS /GRANT:EVERYONE,FULL", 0);
    assert(share_state.shares[0].access == NS_FULL);
    RUN("NET SHARE DOCS /READPASSWORD:abc /FULLPASSWORD:xyz", 0);
    assert(share_state.shares[0].access == NS_PASSWORD && share_state.shares[0].read_set && share_state.shares[0].full_set);
    LACKS(audit_log, "abc"); LACKS(audit_log, "xyz");
    RUN("NET SHARE DOCS", 0);
    HAS(o, "Permission        Everyone, Depends on password"); HAS(o, "read-only set, full access set");
    RUN("NET SHARE DOCS /FULLPASSWORD:waytoolongpassword", 2);
    HAS(o, "1 to 14 characters");
    RUNIN("NET SHARE DOCS /CHANGEPASSWORD:READ", "old\nnew\nnew\n", 0);
    HAS(o, "Type the old password:"); HAS(audit_log, "net share DOCS password read result=0");
    RUNIN("NET SHARE DOCS /CHANGEPASSWORD:READ", "bad\nnew\nnew\n", 2);
    HAS(o, "The old password is not correct.");
    RUN("NET SHARE PRN /PRINTER:2", 0);
    assert(share_state.shares[1].type == NS_PRINTER && share_state.shares[1].printer == 1);
    RUN("NET SHARE DOCS /GRANT:Bob,READ", 2);
    HAS(o, "everyone the same access");
    RUN("NET SHARE DOCS /USERS:5", 2);
    RUN("NET SHARE C:\\Documents /DELETE", 0);
    HAS(o, "DOCS was deleted successfully."); assert(!share_state.shares[0].present);
    RUN("NET SHARE DOCS /DELETE", 2);
    HAS(o, "This shared resource does not exist.");
    /* NET CONFIG over the Network applet's provider */
    RUN("NET CONFIG", 0);
    HAS(o, "Server\n   Workstation");
    RUN("NET CONFIG SERVER", 0);
    HAS(o, "Server Name                           \\\\CIUKI-T23"); HAS(o, "File sharing                          No");
    RUN("NET CONFIG SERVER /REMOTEADMIN:YES /PASSWORD:adm", 2);
    HAS(o, "turn it on first");
    RUN("NET CONFIG SERVER /FILES:YES /HIDDEN:YES /SRVCOMMENT:\"Lab PC\"", 0);
    assert(provider_state.files == 1 && provider_state.browse == 0 && !strcmp(share_state.comment, "Lab PC"));
    HAS(audit_log, "net config server files=1 printers=0 browse=0");
    RUNIN("NET CONFIG SERVER /REMOTEADMIN:YES /PASSWORD:*", "adm1\nadm1\n", 0);
    assert(provider_state.remote_admin == 1 && !strcmp(remote_password, "adm1")); LACKS(audit_log, "adm1");
    RUN("NET CONFIG SERVER /REMOTEADMIN:YES", 2);
    HAS(o, "needs its password");
    RUN("NET CONFIG WORKSTATION /NAME:LABPC /WORKGROUP:OFFICE /WINS:192.168.1.5", 0);
    assert(!strcmp(provider_state.computer, "LABPC") && !strcmp(provider_state.workgroup, "OFFICE"));
    RUN("NET CONFIG WORKSTATION", 0);
    HAS(o, "Computer name                        \\\\LABPC"); HAS(o, "Workstation domain                   OFFICE"); HAS(o, "192.168.1.5, -");
    RUN("NET CONFIG WORKSTATION /WINS:300.1.1.1", 2);
    RUN("NET CONFIG SERVER /NAME:X", 2);
    free(o);
}
static void test_programs_setup(void)
{
    char *o = NULL;
    programs_reset();
    memset(components_rows, 0, sizeof(components_rows));
    snprintf(components_rows[0].id, 32, "cdplayer"); snprintf(components_rows[0].title, 96, "CD Player"); components_rows[0].bytes = 200 * 1024;
    snprintf(components_rows[1].id, 32, "games"); snprintf(components_rows[1].title, 96, "Games"); components_rows[1].present = 1; components_rows[1].bytes = 50u * 1024 * 1024;
    RUN("PROGRAMS", 0);
    /* fx-sshchk: the shared Windows formatter (fx-winunits), as the Control Panel shows them. */
    HAS(o, "   1 Paint Shop"); HAS(o, "Windows"); HAS(o, "1.20 MB"); HAS(o, "30.0 MB"); HAS(o, "(cannot be removed)");
    LACKS(o, "could not be read");
    /* An unreachable Uninstall registry is said, with exit 1, never a short list. */
    programs_registry = -EPIPE;
    RUN("PROGRAMS LIST", 1);
    HAS(o, "   2 Doom"); HAS(o, "The installed Windows programs could not be read: Broken pipe");
    programs_registry = 0;
    RUN("PROGRAMS UNINSTALL 3 /Y", 1);
    HAS(o, "Calculator cannot be removed."); HAS(audit_log, "refused programs uninstall Calculator");
    RUN("PROGRAMS UNINSTALL doom /Y", 0);
    HAS(o, "Doom was removed."); assert(!strcmp(removed, "Doom")); HAS(audit_log, "programs uninstall name=Doom kind=1 result=0");
    RUNIN("PROGRAMS UNINSTALL Doom", "n\n", 1);
    HAS(o, "Are you sure you want to remove Doom? (Y/N)"); HAS(o, "Nothing was removed.");
    RUN("PROGRAMS UNINSTALL \"Paint*\" /Y", 1);
    HAS(o, "runs on the CiukiOS desktop");
    RUN("PROGRAMS UNINSTALL Nothing /Y", 1);
    HAS(o, "No installed program is named");
    RUN("PROGRAMS REPAIR cdplayer", 0);
    HAS(o, "cdplayer was repaired."); assert(!strcmp(component_change, "cdplayer:1"));
    RUN("PROGRAMS REPAIR Doom", 1);
    HAS(o, "running its setup program again");
    RUN("SETUP COMPONENTS", 0);
    HAS(o, "cdplayer             Yes"); HAS(o, "games                Yes            50.0 MB Games");
    RUN("SETUP COMPONENTS REMOVE cdplayer", 0);
    HAS(o, "The component was removed."); HAS(audit_log, "setup component remove cdplayer result=0");
    RUN("SETUP COMPONENTS INSTALL games", 1);
    HAS(o, "Insert the CiukiOS CD");
    RUN("SETUP COMPONENTS INSTALL nope", 1);
    /* upd13c lead wording: native Setup manages CiukiOS components. */
    HAS(o, "No CiukiOS component has that id. SETUP COMPONENTS LIST shows them.");
    RUNIN("SETUP STARTDISK A:", "y\n", 0);
    HAS(o, "All the data on it will be erased."); HAS(o, "The startup disk is ready."); assert(startdisks == 1);
    RUN("SETUP STARTDISK B:", 2);
    free(o);
}
static void test_sc(void)
{
    char *o = NULL;
    memset(&provider_state, 0, sizeof(provider_state));
    strcpy(provider_state.computer, "CIUKI"); strcpy(provider_state.workgroup, "WG");
    int calls = provider_calls;
    RUN("SC QUERY sshd", 0);
    assert(provider_calls == calls);   /* sshd's state is the process list only */
    HAS(o, "SERVICE_NAME: sshd"); HAS(o, "STATE              : 4  RUNNING"); HAS(o, "NOT_STOPPABLE");
    RUN("SC QUERY", 0);
    HAS(o, "SERVICE_NAME: Schedule"); LACKS(o, "SERVICE_NAME: Logon\n"); LACKS(o, "SERVICE_NAME: Server");
    RUN("SC QUERY state= all", 0);
    HAS(o, "SERVICE_NAME: Logon\n"); HAS(o, "SERVICE_NAME: Server"); HAS(o, "1  STOPPED");
    RUN("SC QUERY nosuch", 1);   /* ERRORLEVEL 1060; exit status 1 (D5: above 255) */
    HAS(o, "FAILED 1060"); HAS(o, "does not exist as an installed service");
    {   /* the Win32 error number is the ERRORLEVEL, as sc.exe */
        char *argv[] = {"cmd", NULL}; free(o);
        assert(session("SC QUERY nosuch\nECHO level=%ERRORLEVEL%\n", 1, argv, &o) == 0);
        HAS(o, "level=1060");
    }
    RUN("SC START Server", 0);
    assert(provider_state.files == 1); HAS(o, "4  RUNNING"); HAS(audit_log, "sc start Server result=0");
    RUN("SC START Server", 1);   /* ERRORLEVEL 1056; exit status 1 (D5: above 255) */
    RUN("SC STOP Server", 0);
    assert(provider_state.files == 0);
    RUN("SC STOP Server", 1);   /* ERRORLEVEL 1062; exit status 1 (D5: above 255) */
    RUN("SC CONFIG Server start= auto", 0);
    HAS(o, "ChangeServiceConfig SUCCESS"); assert(provider_state.files == 1);
    RUN("SC QC Server", 0);
    HAS(o, "AUTO_START"); HAS(o, "/Programs/netshare --serve");
    RUN("SC CONFIG Server start= demand", 87);
    RUN("SC STOP sshd", 1);   /* ERRORLEVEL 1052; exit status 1 (D5: above 255) */
    HAS(o, "The requested control is not valid for this service."); HAS(audit_log, "refused sc STOP sshd: not controllable");
    RUN("SC START sshd", 1);   /* ERRORLEVEL 1056; exit status 1 (D5: above 255) */
    RUN("SC STOP nosuch", 1);   /* ERRORLEVEL 1060; exit status 1 (D5: above 255) */
    free(o);
}
static void test_schtasks(void)
{
    char *o = NULL;
    schedule_length = 0;
    RUN("SCHTASKS", 0);
    HAS(o, "INFO: There are no scheduled tasks present in the system.");
    RUN("SCHTASKS /CREATE /TN Backup /TR \"backup /Documents\" /SC DAILY /ST 23:30", 0);
    HAS(o, "SUCCESS: The scheduled task \"Backup\" has successfully been created.");
    HAS(schedule_text, "task=Backup|0|1|1410|"); HAS(schedule_text, "|/Programs/backup /Documents\n");
    RUN("SCHTASKS /CREATE /TN Weekly /TR C:\\Programs\\diskmaint /SC WEEKLY /D MON,FRI /ST 08:00", 0);
    HAS(schedule_text, "task=Weekly|1|1|480|34|");
    RUN("SCHTASKS /CREATE /TN Boot /TR calc /SC ONSTART", 0);
    RUN("SCHTASKS /QUERY", 0);
    HAS(o, "TaskName"); HAS(o, "Backup                                   2026-11-21 23:30       Ready");
    HAS(o, "Weekly                                   2026-11-23 08:00"); HAS(o, "At system start up");
    RUN("SCHTASKS /QUERY /FO CSV /NH", 0);
    HAS(o, "\"Backup\",\"2026-11-21 23:30\",\"Ready\""); LACKS(o, "TaskName");
    RUN("SCHTASKS /QUERY /FO LIST /V", 0);
    HAS(o, "TaskName:      Weekly"); HAS(o, "Task To Run:   /Programs/diskmaint"); HAS(o, "Schedule Type: Weekly");
    RUN("SCHTASKS /QUERY /FO LIST /NH", 1);
    RUN("SCHTASKS /CREATE /TN Backup /TR calc /SC DAILY /F", 0);
    HAS(schedule_text, "|/Programs/calc\n");
    RUN("SCHTASKS /CHANGE /TN backup /DISABLE", 0);
    HAS(o, "have been changed"); HAS(schedule_text, "task=Backup|0|0|");
    RUN("SCHTASKS /QUERY", 0);
    HAS(o, "N/A                    Disabled");
    RUN("SCHTASKS /RUN /TN Weekly", 0);
    HAS(o, "SUCCESS: Attempted to run the scheduled task \"Weekly\"."); assert(!strcmp(launched, "diskmaint|-"));
    RUN("SCHTASKS /DELETE /TN Weekly /F", 0);
    HAS(o, "was successfully deleted."); LACKS(schedule_text, "Weekly");
    RUNIN("SCHTASKS /DELETE /TN Boot", "n\n", 0);
    HAS(o, "Are you sure you want to remove the task \"Boot\""); HAS(schedule_text, "Boot");
    RUN("SCHTASKS /DELETE /TN Nothing /F", 1);
    HAS(o, "ERROR: The system cannot find the file specified."); HAS(audit_log, "refused schtasks Nothing");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC WEEKDAYS", 1);
    HAS(o, "Invalid value for /SC option.");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RP secret", 1);
    HAS(o, "no password or remote computer is used");
    RUN("SCHTASKS /CREATE /TN X /SC DAILY", 1);
    RUN("SCHTASKS /DELETE", 1);
    HAS(o, "Mandatory option '/TN' is missing.");
    HAS(audit_log, "schtasks create Backup command=/Programs/backup /Documents result=0");
    /* fx-schtasks: ONLOGON, ONSTART and ONIDLE /I are the owner's session events, listed with their kind */
    schedule_length = 0;
    RUN("SCHTASKS /CREATE /TN Login /TR calc /SC ONLOGON", 0);
    HAS(o, "SUCCESS: The scheduled task \"Login\" has successfully been created.");
    HAS(schedule_text, "task=Login|5|1|0|0|0|1970-01-01|");
    RUN("SCHTASKS /CREATE /TN Away /TR \"C:\\Programs\\diskmaint --defrag\" /SC ONIDLE /I 15", 0);
    HAS(schedule_text, "task=Away|6|1|15|0|0|1970-01-01|");           /* the idle minutes take the time-of-day column */
    RUN("SCHTASKS /CREATE /TN Boot /TR calc /SC ONSTART /SD 2030-01-02", 0);
    HAS(schedule_text, "task=Boot|4|1|0|0|0|2030-01-02|");            /* /SD: the first day the trigger is in force */
    RUN("SCHTASKS /QUERY", 0);
    HAS(o, "Login                                    At logon time          Ready");
    HAS(o, "Away                                     When idle              Ready");
    HAS(o, "Boot                                     At system start up     Ready");
    RUN("SCHTASKS /QUERY /FO LIST /V", 0);
    HAS(o, "Schedule Type: At logon time"); HAS(o, "Schedule Type: When idle for 15 min"); HAS(o, "Schedule Type: At system start up");
    RUN("SCHTASKS /QUERY /FO CSV /V /NH", 0);
    HAS(o, "\"Away\",\"When idle\",\"Ready\",\"N/A\",\"0\",\"/Programs/diskmaint --defrag\",\"When idle for 15 min\"");
    RUN("SCHTASKS /CREATE /TN Away /TR calc /SC ONIDLE /I 1 /F", 0);
    HAS(schedule_text, "task=Away|6|1|1|");
    RUN("SCHTASKS /CHANGE /TN Away /DISABLE", 0);
    HAS(schedule_text, "task=Away|6|0|1|");                           /* a change keeps the idle minutes */
    RUN("SCHTASKS /CHANGE /TN Login /SD 2031-05-06", 0);
    HAS(schedule_text, "task=Login|5|1|0|0|0|2031-05-06|");
    RUN("SCHTASKS /CHANGE /TN Login /ST 10:00", 1);
    HAS(o, "The /ST option is used with /SC ONCE, DAILY, WEEKLY or MONTHLY.");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONIDLE", 1);
    HAS(o, "Mandatory option '/I' is needed with /SC ONIDLE.");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONIDLE /I 0", 1);
    HAS(o, "Invalid value for /I option");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONIDLE /I 1000", 1);
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONIDLE /I 5x", 1);
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /I 5", 1);
    HAS(o, "The /I option is used with /SC ONIDLE.");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONLOGON /ST 09:00", 1);
    HAS(o, "The /ST option is used with /SC ONCE, DAILY, WEEKLY or MONTHLY.");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONSTART /D MON", 1);
    RUN("SCHTASKS /DELETE /TN Login /I 5", 1);
    LACKS(schedule_text, "task=X|");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC NEVER", 1);
    HAS(o, "Use MINUTE, HOURLY, DAILY, WEEKLY, MONTHLY, ONCE, ONSTART, ONLOGON or ONIDLE.");
    free(o);
}
/* fx-schtasks round 2: /MO, /M, /RI, /ET, /DU, /K, /ED, ONEVENT, the boot stamp, /RU */
#define NOHAS(cmd, text) do { RUN(cmd, 1); HAS(o, text); LACKS(schedule_text, "task=X|"); } while (0)
static void test_schtasks_options(void)
{
    char *o = NULL;
    schedule_length = 0;
    /* MINUTE and HOURLY are a daily series: /MO is the interval, the duration is a day unless /ET or /DU says otherwise */
    RUN("SCHTASKS /CREATE /TN Hour /TR calc /SC HOURLY /ST 08:00", 0);
    HAS(schedule_text, "task=Hour|0|1|480|"); HAS(schedule_text, "ext=Hour|0|0|0|60|1440|0|-||2\n");
    RUN("SCHTASKS /CREATE /TN Min /TR calc /SC MINUTE /MO 20 /ST 17:00 /ET 08:00 /K", 0);
    HAS(schedule_text, "ext=Min|0|0|0|20|900|1|-||1\n");                                          /* 17:00 to 08:00, stopped at the end */
    RUN("SCHTASKS /CREATE /TN Hours3 /TR calc /SC HOURLY /MO 3 /DU 0012:30 /ST 06:00", 0);
    HAS(schedule_text, "ext=Hours3|0|0|0|180|750|0|-||2\n");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /MO 0", 1); HAS(o, "MINUTE takes 1 to 1439");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /MO 1440", 1);
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC HOURLY /MO 24", 1); HAS(o, "HOURLY takes 1 to 23");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /MO 5x", 1);
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /RI 5", 1); HAS(o, "/MO is the interval");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /MO 50 /DU 00:40", 1); HAS(o, "must be longer than the repeat interval");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /ET 18:00 /DU 05:00", 1); HAS(o, "/ET and /DU options cannot be used together");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /ET 25:00", 1); HAS(o, "Invalid value for /ET option");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /DU 0:00", 1); HAS(o, "Invalid value for /DU option");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MINUTE /DU 10000:00", 1);
    /* a repetition of the other calendar schedules: /ET or /DU alone repeat every 10 minutes, /RI needs one of them */
    RUN("SCHTASKS /CREATE /TN RepA /TR calc /SC DAILY /ST 08:00 /ET 12:00", 0); HAS(schedule_text, "ext=RepA|0|0|0|10|240|0|-|\n");
    RUN("SCHTASKS /CREATE /TN RepB /TR calc /SC ONCE /ST 08:00 /SD 2030-05-06 /RI 30 /DU 02:00 /K", 0); HAS(schedule_text, "ext=RepB|0|0|0|30|120|1|-|\n");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RI 30", 1); HAS(o, "The /RI option needs /ET or /DU");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /K", 1); HAS(o, "The /K option needs a repetition");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RI 200 /DU 01:00", 1); HAS(o, "must be longer");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RI 0 /DU 01:00", 1); HAS(o, "Invalid value for /RI option");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONSTART /RI 5 /DU 01:00", 1); HAS(o, "calendar schedules");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONLOGON /MO 2", 1); RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONIDLE /I 5 /ED 2031-01-01", 1);
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONCE /ST 08:00 /MO 2", 1); HAS(o, "The /MO option is used with /SC MINUTE, HOURLY, DAILY, WEEKLY or MONTHLY");
    /* /MO of DAILY, WEEKLY and MONTHLY */
    RUN("SCHTASKS /CREATE /TN D3 /TR calc /SC DAILY /MO 3 /ST 08:00", 0); HAS(schedule_text, "ext=D3|3|0|0|0|0|0|-|\n");
    RUN("SCHTASKS /CREATE /TN D1 /TR calc /SC DAILY /MO 1 /ST 08:00", 0); LACKS(schedule_text, "ext=D1|");   /* every day is the default */
    RUN("SCHTASKS /CREATE /TN W2 /TR calc /SC WEEKLY /MO 2 /D MON,FRI /ST 08:00", 0); HAS(schedule_text, "task=W2|1|1|480|34|"); HAS(schedule_text, "ext=W2|2|0|0|0|0|0|-|\n");
    RUN("SCHTASKS /CREATE /TN M3 /TR calc /SC MONTHLY /MO 3 /D 15 /M MAR,SEP /ST 01:00", 0);
    HAS(schedule_text, "task=M3|2|1|60|0|15|"); HAS(schedule_text, "ext=M3|3|0|260|0|0|0|-|\n");
    RUN("SCHTASKS /CREATE /TN Nth /TR calc /SC MONTHLY /MO SECOND /D SUN /ST 09:00", 0); HAS(schedule_text, "task=Nth|2|1|540|1|0|"); HAS(schedule_text, "ext=Nth|0|2|0|0|0|0|-|\n");
    RUN("SCHTASKS /CREATE /TN Lst /TR calc /SC MONTHLY /MO last /D fri /M *", 0); HAS(schedule_text, "ext=Lst|0|5|0|0|0|0|-|\n");
    RUN("SCHTASKS /CREATE /TN Ld /TR calc /SC MONTHLY /MO LASTDAY /M FEB,DEC", 0); HAS(schedule_text, "ext=Ld|0|6|2050|0|0|0|-|\n");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /MO 366", 1); HAS(o, "DAILY takes 1 to 365 days");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC WEEKLY /MO 53", 1); HAS(o, "WEEKLY takes 1 to 52 weeks");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /MO 13", 1); HAS(o, "MONTHLY takes 1 to 12 months");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /MO LAST /D MON,TUE", 1); HAS(o, "one day");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /MO FIRST", 1); RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /MO FIRST /D 5", 1);
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /MO LASTDAY", 1); HAS(o, "The /M option is needed with /MO LASTDAY");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /MO LASTDAY /M FEB /D 5", 1); HAS(o, "The /D option is not used with /MO LASTDAY");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /M XYZ", 1); HAS(o, "Invalid value for /M option");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /M JAN", 1); HAS(o, "The /M option is used with /SC MONTHLY");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC MONTHLY /D 32", 1);
    /* /SC MONTHLY without /D runs on day 1 (schtasks), whatever today is */
    RUN("SCHTASKS /CREATE /TN Mday1 /TR calc /SC MONTHLY /ST 08:00", 0); HAS(schedule_text, "task=Mday1|2|1|480|0|1|");
    RUN("SCHTASKS /CREATE /TN Mday9 /TR calc /SC MONTHLY /D 9 /ST 08:00", 0); HAS(schedule_text, "task=Mday9|2|1|480|0|9|");
    /* /ED, ONEVENT */
    RUN("SCHTASKS /CREATE /TN Endy /TR calc /SC DAILY /SD 2030-01-01 /ED 2030-02-01 /ST 08:00", 0); HAS(schedule_text, "ext=Endy|0|0|0|0|0|0|2030-02-01|\n");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /SD 2030-01-02 /ED 2030-01-01", 1); HAS(o, "The schedule is not valid");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONCE /ST 08:00 /ED 2031-01-01", 1); HAS(o, "The /ED option is used with");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /ED nope", 1); HAS(o, "Invalid value for /ED option");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC ONEVENT /EC System", 1); HAS(o, "ONEVENT is a Windows Vista event-log trigger and is not offered");
    LACKS(schedule_text, "task=X|");
    /* At startup: created in this boot, so it runs at the next one */
    RUN("SCHTASKS /CREATE /TN Boot /TR calc /SC ONSTART", 0); HAS(schedule_text, "ext=Boot|0|0|0|0|0|0|-|boot-9\n");
    RUN("SCHTASKS /CREATE /TN Login /TR calc /SC ONLOGON", 0); LACKS(schedule_text, "ext=Login|");
    /* /QUERY says what is not the default */
    RUN("SCHTASKS /QUERY /FO LIST /V", 0);
    HAS(o, "Schedule Type: Hourly, every 1 h"); HAS(o, "Schedule Type: Minute, every 20 min, for 900 min, stop at the end");
    HAS(o, "Schedule Type: Hourly, every 3 h, for 750 min");
    HAS(o, "Schedule Type: Daily, every 3 days"); HAS(o, "Schedule Type: Weekly, every 2 weeks"); HAS(o, "Schedule Type: Monthly, every 3 months, MAR,SEP");
    HAS(o, "Schedule Type: Monthly, second SUN"); HAS(o, "Schedule Type: Monthly, last FRI"); HAS(o, "Schedule Type: Monthly, last day, FEB,DEC");
    HAS(o, "Schedule Type: Daily, until 2030-02-01");
    RUN("SCHTASKS /QUERY", 0); HAS(o, "Hour                                     2026-11-21 13:00");   /* the next slot after 12:00 on a 08:00 hourly series */
    /* /CHANGE of a series and of the end date */
    RUN("SCHTASKS /CHANGE /TN Hour /RI 30 /DU 06:00 /K", 0); HAS(schedule_text, "ext=Hour|0|0|0|30|360|1|-|\n");
    RUN("SCHTASKS /CHANGE /TN Hour /RI 45", 0); HAS(schedule_text, "ext=Hour|0|0|0|45|360|1|-|\n");                 /* the duration is kept */
    RUN("SCHTASKS /CHANGE /TN Hour /RI 400", 1); HAS(o, "must be longer");
    /* the Minute or Hourly label stays while the task is still such a series, and is dropped when it no longer is (Hour above: 30 and 45 minutes) */
    RUN("SCHTASKS /CHANGE /TN Min /RI 7", 0); HAS(schedule_text, "ext=Min|0|0|0|7|900|1|-||1\n");
    RUN("SCHTASKS /CHANGE /TN Hours3 /RI 120", 0); HAS(schedule_text, "ext=Hours3|0|0|0|120|750|0|-||2\n");
    RUN("SCHTASKS /QUERY /FO LIST /V", 0); HAS(o, "Schedule Type: Minute, every 7 min, for 900 min, stop at the end"); HAS(o, "Schedule Type: Hourly, every 2 h, for 750 min");
    HAS(o, "Schedule Type: Daily, repeat every 45 min for 360 min, stop at the end");
    RUN("SCHTASKS /CHANGE /TN D3 /ED 2031-01-01", 0); HAS(schedule_text, "ext=D3|3|0|0|0|0|0|2031-01-01|\n");
    RUN("SCHTASKS /CHANGE /TN D3 /K", 1); HAS(o, "The /K option needs a repetition");
    RUN("SCHTASKS /CHANGE /TN Boot /RI 5", 1); HAS(o, "calendar schedules");
    RUN("SCHTASKS /CHANGE /TN Boot /DISABLE", 0); HAS(schedule_text, "ext=Boot|0|0|0|0|0|0|-|boot-9\n");               /* the boot stamp survives a change */
    free(o);
}
static void test_schtasks_owner(void)
{
    char *o = NULL;
    memset(user_text, 0, sizeof(user_text)); memset(user_length, 0, sizeof(user_length)); user_error = 0; self_admin_flag = 1; schedule_length = 0;
    /* an administrator works on Bob's list; the audit says whose; the administrator's own list is untouched */
    RUN("SCHTASKS /CREATE /TN BobTask /TR calc /SC DAILY /ST 08:00 /RU Bob", 0);
    HAS(o, "has successfully been created"); HAS(user_text[0], "task=BobTask|0|1|480|"); assert(!schedule_length);
    HAS(audit_log, "schtasks create BobTask command=/Programs/calc result=0 for=Bob");
    RUN("SCHTASKS /CREATE /TN OnBoot /TR calc /SC ONSTART /RU bob", 0); HAS(user_text[0], "ext=OnBoot|0|0|0|0|0|0|-|boot-9\n");   /* case-insensitive; the stamp is this boot's */
    RUN("SCHTASKS /QUERY /RU Bob", 0); HAS(o, "BobTask"); HAS(o, "OnBoot"); HAS(audit_log, "schtasks query for=Bob");
    RUN("SCHTASKS /QUERY", 0); LACKS(o, "BobTask");
    RUN("SCHTASKS /CHANGE /TN BobTask /DISABLE /RU .\\Bob", 0); HAS(user_text[0], "task=BobTask|0|0|"); HAS(audit_log, "schtasks change BobTask enabled=0 result=0 for=Bob");
    RUN("SCHTASKS /DELETE /TN BobTask /F /RU Bob", 0); LACKS(user_text[0], "BobTask"); HAS(audit_log, "schtasks delete BobTask result=0 for=Bob");
    RUN("SCHTASKS /CREATE /TN Mine /TR calc /SC DAILY /ST 08:00 /RU Owner", 0); HAS(schedule_text, "task=Mine|"); LACKS(user_text[0], "Mine");   /* oneself: the own list, not Bob's */
    RUN("SCHTASKS /DELETE /TN Mine /F /RU Owner", 0);
    /* refusals */
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RU Nobody", 1); HAS(o, "No mapping between account names and security IDs was done"); HAS(audit_log, "refused schtasks /RU Nobody: no such account");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RU SYSTEM", 1); HAS(o, "SYSTEM is not a user account");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RU CIUKI-T23\\Bob", 1); HAS(o, "Only accounts of this computer");
    RUN("SCHTASKS /RUN /TN OnBoot /RU Bob", 1); HAS(o, "not used with /RUN");
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RU Bob /RP secret", 1);
    LACKS(user_text[0], "task=X|");
    self_admin_flag = 0;                                                      /* a standard user may not touch another's list */
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RU Bob", 1); HAS(o, "managed by an administrator"); HAS(audit_log, "refused schtasks /RU Bob: not an administrator");
    RUN("SCHTASKS /QUERY /RU Bob", 1);
    RUN("SCHTASKS /CREATE /TN Own /TR calc /SC DAILY /ST 08:00 /RU Owner", 0);          /* but may name themselves */
    self_admin_flag = 1;
    user_error = -EACCES;                                                     /* the kernel refuses the file */
    RUN("SCHTASKS /CREATE /TN X /TR calc /SC DAILY /RU Bob", 1); HAS(o, "Access is denied.");
    user_error = 0;
    free(o);
}
static void test_usage(void)
{
    char *o = NULL;
    RUN("PROGRAMS /?", 0); HAS(o, "PROGRAMS UNINSTALL {name | number} [/Y]");
    RUN("SC /?", 0); HAS(o, "SC CONFIG servicename start=");
    RUN("SCHTASKS /?", 0); HAS(o, "SCHTASKS /CREATE /TN taskname"); HAS(o, "ONSTART | ONLOGON | ONIDLE"); HAS(o, "[/I minutes]"); HAS(o, "/RI minutes"); HAS(o, "/MO  MINUTE 1-1439"); HAS(o, "[/RU user]");
    RUN("SETUP /?", 0); HAS(o, "SETUP STARTDISK");
    for (const struct term_usage_row *r = term_users_usage; r->name; r++) assert(r->text && strlen(r->text) > 20);
    free(o);
}
int main(void)
{
    const char *tmp = getenv("TMPDIR");
    snprintf(output_path, sizeof(output_path), "%s/users-output", tmp ? tmp : ".");
    fake_reset();
    assert(fake_create("/Documents", FM_DIR) >= 0);
    test_net_user();
    test_net_localgroup();
    test_net_share_config();
    test_programs_setup();
    test_sc();
    test_schtasks();
    test_schtasks_options();
    test_schtasks_owner();
    test_usage();
    console_test_unlink(output_path);
    puts("terminal-users: PASS");
    return 0;
}
