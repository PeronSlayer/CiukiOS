/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2 (docs/design/ssh-admin.md section 4): accounts, sharing,
 * programs, Windows Setup, services and scheduled tasks from the command
 * prompt, on the graphical tools' own providers (admin_users.h):
 *
 *   NET USER, NET LOCALGROUP   User Accounts (ACCOUNTS service, cpa_execute)
 *   NET SHARE                  the Sharing window's store (NS_CONFIG)
 *   NET CONFIG                 the Network applet's provider (cp_provider_run)
 *   PROGRAMS                   Add/Remove Programs (apps/control/programs.c)
 *   SETUP                      the Windows Setup and Startup Disk tabs
 *   SC                         the CiukiOS services (process list, Server
 *                              through the Network applet's provider)
 *   SCHTASKS                   Scheduled Tasks (apps/systools/sched.c store)
 *
 * Names, switches, messages and exit codes follow the Windows command
 * reference (learn.microsoft.com/windows-server/administration/
 * windows-commands/net-user, net-localgroup (cc725622), net-config; NET SHARE:
 * previous-versions/windows/it-pro/windows-server-2012-r2-and-2012/hh750728),
 * sc-query, sc-start, sc-stop, sc-config, sc-qc, schtasks-create, schtasks-query, schtasks-delete, schtasks-run, schtasks-change); NET exits
 * with 2 on an error, SC with the Win32 error number, SCHTASKS with 1.
 * Where Windows has only a dialog (Windows 98 share-level passwords, Remote
 * Administration, Add/Remove Programs, Windows Setup, Startup Disk) the
 * switches are CiukiOS's own and documented in the /? text. Every change and
 * every refusal is audited (t->host.audit). */
#include "terminal.h"
#include "l10n.h"
#include "admin_users.h"
#include "../tasks/model.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

const struct term_usage_row term_users_usage[] = {
    {"NET USER", N_("Lists, adds, changes and deletes user accounts.\n\nNET USER\nNET USER username\nNET USER username {password | *} [/ACTIVE:{YES | NO}]\nNET USER username [password | *] /ADD [/ACTIVE:{YES | NO}]\nNET USER username /DELETE\n  *  asks for the password without showing it\n")},   /* l10n-ignore: the command names of the /? table */
    {"NET LOCALGROUP", N_("Lists the groups and their members, and changes the account type.\n\nNET LOCALGROUP\nNET LOCALGROUP groupname\nNET LOCALGROUP Administrators username [...] {/ADD | /DELETE}\nNET LOCALGROUP Users username [...] /ADD\nOn CiukiOS the groups are fixed: Administrators, Users and Guests.\nAdding to or removing from Administrators changes the account type.\n")},   /* l10n-ignore: the command names of the /? table */
    {"NET SHARE", N_("Lists, creates, changes and stops the shared folders and printers.\n\nNET SHARE\nNET SHARE sharename\nNET SHARE sharename=drive:path [/REMARK:\"text\"] [/GRANT:EVERYONE,{READ | FULL}]\n          [/READPASSWORD:{password | *}] [/FULLPASSWORD:{password | *}] [/NOPASSWORD]\nNET SHARE sharename /PRINTER:n [/REMARK:\"text\"]\nNET SHARE sharename [switches]\nNET SHARE sharename /CHANGEPASSWORD:{READ | FULL}\nNET SHARE sharename /DELETE\nA password switch makes the access depend on the password (Windows 98 share-level access).\nA share name ending in $ is hidden when browsing.\n")},   /* l10n-ignore: the command names of the /? table */
    {"NET CONFIG", N_("Shows or changes the network identity and the sharing services.\n\nNET CONFIG [SERVER | WORKSTATION]\nNET CONFIG SERVER [/SRVCOMMENT:\"text\"] [/HIDDEN:{YES | NO}] [/FILES:{YES | NO}]\n                  [/PRINTERS:{YES | NO}] [/REMOTEADMIN:{YES | NO} [/PASSWORD:{password | *}]]\nNET CONFIG WORKSTATION [/NAME:computername] [/WORKGROUP:name] [/WINS:{address[,address] | NONE}]\n")},   /* l10n-ignore: the command names of the /? table */
    {"PROGRAMS", N_("Lists, removes and repairs the installed programs (Add/Remove Programs).\n\nPROGRAMS [LIST]\nPROGRAMS UNINSTALL {name | number} [/Y]\nPROGRAMS REPAIR {name | number}\n  number  the program's number in PROGRAMS LIST\n  /Y      removes without asking\n")},
    {"SETUP", N_("Adds or removes Windows components and makes a startup disk.\n\nSETUP COMPONENTS [LIST]\nSETUP COMPONENTS {INSTALL | REMOVE} id\nSETUP STARTDISK [A:] [/Y]\n")},
    {"SC", N_("Shows and controls the CiukiOS services.\n\nSC QUERY [servicename | state= all]\nSC QC servicename\nSC START servicename\nSC STOP servicename\nSC CONFIG servicename start= {auto | demand | disabled}\n")},
    {"SCHTASKS", N_("Shows and changes the scheduled tasks.\n\nSCHTASKS [/QUERY] [/FO {TABLE | LIST | CSV}] [/NH] [/V] [/RU user]\nSCHTASKS /CREATE /TN taskname /TR program /SC {MINUTE | HOURLY | DAILY | WEEKLY | MONTHLY | ONCE |\n         ONSTART | ONLOGON | ONIDLE} [/MO modifier] [/D days] [/M months] [/ST hh:mm] [/I minutes]\n         [/RI minutes] [/ET hh:mm | /DU hhhh:mm] [/K] [/SD date] [/ED date] [/RU user] [/F]\nSCHTASKS /DELETE /TN taskname [/RU user] [/F]\nSCHTASKS /RUN /TN taskname\nSCHTASKS /CHANGE /TN taskname [/TR program] [/ST hh:mm] [/SD date] [/ED date] [/RI minutes]\n         [/ET hh:mm | /DU hhhh:mm] [/K] [/ENABLE | /DISABLE] [/RU user]\n  /MO  MINUTE 1-1439, HOURLY 1-23, DAILY 1-365 days, WEEKLY 1-52 weeks, MONTHLY 1-12 months or\n       FIRST | SECOND | THIRD | FOURTH | LAST (with /D weekday) or LASTDAY (with /M)\n  /RU  an administrator works on the task list of another user\n")},
    {NULL, NULL},
};

#define NET_FAILED 2   /* net.exe's exit status after an error */
static int same(const char *a, const char *b) { return !strcasecmp(a, b); }
/* "/NAME:value" (case-insensitive name) -> value, else NULL. */
static const char *option(const char *arg, const char *name)
{
    size_t n = strlen(name);
    return !strncasecmp(arg, name, n) && arg[n] == ':' ? arg + n + 1 : NULL;
}
static void audit(struct terminal *t, const char *format, ...) __attribute__((format(printf, 2, 3)));
static void audit(struct terminal *t, const char *format, ...)
{
    if (!t->host.audit) return;
    char text[200]; va_list ap; va_start(ap, format); vsnprintf(text, sizeof(text), format, ap); va_end(ap);
    for (char *p = text; *p; p++) if ((unsigned char)*p < 0x20) *p = '.';
    t->host.audit(t->host.ctx, text);
}
static const struct term_users_host *users(const struct terminal *t) { return t->host.users; }
static void wipe(void *p, size_t n) { volatile unsigned char *b = p; while (n--) *b++ = 0; }
static int yes_no(const char *value, int *out)
{
    if (same(value, "YES") || same(value, "Y")) { *out = 1; return 0; }
    if (same(value, "NO") || same(value, "N")) { *out = 0; return 0; }
    return -EINVAL;
}
static void computer_name(struct terminal *t, char out[64])
{
    snprintf(out, 64, "CIUKIOS");   /* l10n-ignore: the default NetBIOS name */
    if (!t->host.system_info) return;
    struct term_system_info *s = calloc(1, sizeof(*s));
    if (s && !t->host.system_info(t->host.ctx, s) && s->host_name[0]) snprintf(out, 64, "%s", s->host_name);
    free(s);
}
static void dashes(struct terminal *t) { term_write(t, "-------------------------------------------------------------------------------\n"); }
static void completed(struct terminal *t) { term_write(t, _("The command completed successfully.\n\n")); }
/* A line typed at the console (the program-input path of a running command)
 * or the next line of redirected input. secret: echoed as '*'. The input
 * stays this command's until read_done (term_admin_users, after the
 * command), so the lines typed ahead for the next prompt are kept. */
static int reading;
static void read_done(struct terminal *t)
{
    if (!reading) return;
    reading = 0;
    term_foreground_end(t);   /* also wipes what the command did not read */
}
static int read_line(struct terminal *t, const char *prompt, int secret, char *out, size_t cap)
{
    out[0] = 0;
    term_write(t, prompt);
    if (t->in_data || t->in_finite) {
        const char *s = t->in_data ? t->in_data : "";
        size_t n = 0; while (n < t->in_length && s[n] != '\n') n++;
        if (!n && !t->in_length) return -EPIPE;
        size_t k = n && s[n - 1] == '\r' ? n - 1 : n;
        if (k >= cap) return -E2BIG;
        memcpy(out, s, k); out[k] = 0;
        size_t used = n < t->in_length ? n + 1 : n;
        t->in_data = s + used; t->in_length -= used;
        term_write(t, "\n");
        return 0;
    }
    if (!t->host.pump) return -ENOTTY;
    if (!reading) {
        int r = term_foreground_begin(t, TERM_FOREGROUND_CHILD);
        if (r) return r;
        reading = 1;
    }
    t->input_secret = secret;
    const char *end = NULL;
    for (;;) {
        end = memchr(t->child_input, '\n', t->child_length);
        if (end || t->child_eof || t->interrupted || t->quit) break;
        t->host.pump(t->host.ctx);
        end = memchr(t->child_input, '\n', t->child_length);
        if (end || t->child_eof || t->interrupted || t->quit) break;
        struct timespec pause = {.tv_sec = 0, .tv_nsec = 10000000}; nanosleep(&pause, NULL);
    }
    int r = 0;
    if (end) {
        size_t line = (size_t)(end - t->child_input), k = line;
        if (k && t->child_input[k - 1] == '\r') k--;
        if (k >= cap) r = -E2BIG; else { memcpy(out, t->child_input, k); out[k] = 0; }
        wipe(t->child_input, line + 1);
        memmove(t->child_input, t->child_input + line + 1, t->child_length - line - 1);
        t->child_length -= line + 1;
    } else r = t->interrupted || t->quit ? -EINTR : -EPIPE;
    t->input_secret = 0;
    return r;
}
int term_network_password(struct terminal *t,char *out,size_t cap)
{
    int r=read_line(t,_("Enter Network Password: "),1,out,cap);
    read_done(t);return r;
}
static int confirm(struct terminal *t, const char *question)
{
    char answer[16];
    int r = read_line(t, question, 0, answer, sizeof(answer));
    return !r && (same(answer, "Y") || same(answer, "YES") || same(answer, "S") || same(answer, "SI"));
}
/* fx-sshchk: Windows sizes from the one shared formatter (fx-winunits,
 * StrFormatByteSize), the same text the Control Panel's list shows. */
static void size_text(char *out, size_t cap, uint64_t kb)
{
    ciuki_format_size_as(out, cap, kb * 1024ull, _("%llu bytes"));
}

/* ======================= NET USER, NET LOCALGROUP ======================= */
static void account_error(struct terminal *t, int e)
{
    switch (e) {
    case -EACCES: case -EPERM: term_write(t, _("System error 5 has occurred.\n\nAccess is denied.\n\n")); break;
    case -ENOENT: term_write(t, _("The user name could not be found.\n\nMore help is available by typing NET HELPMSG 2221.\n\n")); break;
    case -EEXIST: term_write(t, _("The account already exists.\n\nMore help is available by typing NET HELPMSG 2224.\n\n")); break;
    case -EBUSY: term_write(t, _("The account is in use by a logged-on session. Log it off first.\n\n")); break;
    case -EDOM: term_write(t, _("The passwords do not match.\n\n")); break;
    case -ENAMETOOLONG: case -EILSEQ: term_write(t, _("The user name is not valid: up to 20 characters, without \" / \\ [ ] : | < > + = ; ? , *.\n\n")); break;
    case -ENOSPC: term_write(t, _("No more accounts can be created.\n\n")); break;
    case -ENOSYS: term_write(t, _("The account service is not available.\n\n")); break;
    default: term_printf(t, _("System error %d has occurred.\n\n%s\n\n"), -e, term_strerror(-e)); break;
    }
}
static int account_call(struct terminal *t, struct cpa_request *q, struct cpa_view *v)
{
    const struct term_users_host *u = users(t);
    int e = u && u->accounts ? u->accounts(t->host.ctx, q, v) : -ENOSYS;
    cpa_wipe(q->old_password, sizeof(q->old_password)); cpa_wipe(q->password, sizeof(q->password)); cpa_wipe(q->confirm, sizeof(q->confirm));
    return e;
}
static const struct cpa_record *account_named(const struct cpa_view *v, const char *name)
{
    for (unsigned i = 0; i < v->count; i++) if (!strcasecmp(v->records[i].name, name)) return &v->records[i];
    return NULL;
}
/* fx-sshchk round 3: DIR /Q's owner column (dir.inc). LookupAccountSid
 * names the local SYSTEM account "NT AUTHORITY\SYSTEM" and a local account
 * "<computer name>\<account>"; an owner it cannot resolve leaves the
 * column empty, as cmd (Wine programs/cmd/directory.c WCMD_getfileowner). */
struct term_owner_snapshot { struct cpa_view view; char host[64]; };
void *term_accounts_snapshot(struct terminal *t)
{
    struct cpa_request *q = calloc(1, sizeof(*q)); struct term_owner_snapshot *v = calloc(1, sizeof(*v));
    if (!q || !v) { free(q); free(v); return NULL; }
    q->action = CPA_READ;
    int e = account_call(t, q, &v->view);
    free(q);
    if (e) { free(v); return NULL; }
    computer_name(t, v->host);
    return v;
}
void term_account_owner(struct terminal *t, const void *snapshot, uint32_t uid, char *out, size_t cap)
{
    (void)t;
    if (!cap) return;
    out[0] = 0;
    if (!uid) { snprintf(out, cap, "NT AUTHORITY\\SYSTEM"); return; }   /* l10n-ignore: well-known account name */
    const struct term_owner_snapshot *v = snapshot;
    if (!v || uid == UINT32_MAX) return;
    for (unsigned i = 0; i < v->view.count && i < CPA_MAX; i++)
        if (v->view.records[i].uid == uid) { snprintf(out, cap, "%s\\%s", v->host, v->view.records[i].name); return; }
}
static int in_group(const struct cpa_record *r, unsigned group)   /* 0 Administrators, 1 Users, 2 Guests */
{
    return group == 0 ? r->groups == 3 : group == 1 ? r->groups == 3 || r->groups == 2 : r->groups == 4;
}
static const char *const group_names[3] = {"Administrators", "Users", "Guests"};   /* l10n-ignore: the group names */
static int group_index(const char *name)
{
    for (unsigned i = 0; i < 3; i++) if (same(name, group_names[i])) return (int)i;
    return -1;
}
/* A password argument: the text, or "*" asks twice without echo. */
static int password_argument(struct terminal *t, const char *arg, char *out, char *confirm_out, size_t cap)
{
    if (strcmp(arg, "*")) {
        if (strlen(arg) >= cap) return -E2BIG;
        strcpy(out, arg); strcpy(confirm_out, arg); return 0;
    }
    int r = read_line(t, _("Type a password for the user: "), 1, out, cap);
    if (!r) r = read_line(t, _("Retype the password to confirm: "), 1, confirm_out, cap);
    if (!r && strcmp(out, confirm_out)) r = -EDOM;
    return r;
}
static void user_list(struct terminal *t, const struct cpa_view *v)
{
    char host[64]; computer_name(t, host);
    term_printf(t, _("\nUser accounts for \\\\%s\n\n"), host);
    dashes(t);
    for (unsigned i = 0; i < v->count; i++)
        term_printf(t, "%-25s%s", v->records[i].name, i % 3 == 2 || i + 1 == v->count ? "\n" : "");
    completed(t);
}
static void user_details(struct terminal *t, const struct cpa_record *r)
{
    term_printf(t, _("User name                    %s\n"), r->name);
    term_printf(t, _("Account active               %s\n"), r->flags & CPA_ENABLED ? _("Yes") : _("No"));
    term_printf(t, _("Account type                 %s\n"), r->groups == 3 ? _("Administrator") : r->groups == 4 ? _("Guest") : _("Standard user"));
    term_printf(t, _("Password required            %s\n"), r->flags & CPA_BLANK ? _("No") : _("Yes"));
    term_write(t, _("Local Group Memberships      "));
    for (unsigned g = 0; g < 3; g++) if (in_group(r, g)) term_printf(t, "*%-20s", group_names[g]);
    term_write(t, _("\nGlobal Group memberships     *None\n"));
    completed(t);
}
static int net_user(struct terminal *t, int n, char **a)
{
    const char *name = NULL, *password = NULL; int add = 0, del = 0, active = -1;
    for (int i = 2; i < n; i++) {
        const char *v;
        if (same(a[i], "/ADD")) add = 1;
        else if (same(a[i], "/DELETE") || same(a[i], "/DEL")) del = 1;
        else if ((v = option(a[i], "/ACTIVE"))) { if (yes_no(v, &active)) return -EINVAL; }
        else if (same(a[i], "/DOMAIN")) { term_write(t, _("This computer is not a member of a domain.\n\n")); return NET_FAILED; }
        else if (a[i][0] == '/') return -EINVAL;
        else if (!name) name = a[i];
        else if (!password) password = a[i];
        else return -EINVAL;
    }
    if ((add && del) || (del && (password || active >= 0)) || ((add || del || password || active >= 0) && !name)) return -EINVAL;
    struct cpa_request *q = calloc(1, sizeof(*q)); struct cpa_view *v = calloc(1, sizeof(*v));
    if (!q || !v) { free(q); free(v); return -ENOMEM; }
    int r = 0, e;
    q->action = CPA_READ;
    if ((e = account_call(t, q, v))) { account_error(t, e); r = NET_FAILED; goto done; }
    if (!name) { user_list(t, v); goto done; }
    const struct cpa_record *record = account_named(v, name);
    if (!add && !del && !password && active < 0) {
        if (!record) { account_error(t, -ENOENT); r = NET_FAILED; } else user_details(t, record);
        goto done;
    }
    if (add) {
        char trimmed[CPA_NAME]; snprintf(trimmed, sizeof(trimmed), "%s", name);
        const struct term_users_host *u = users(t);
        if (u->name_trim) u->name_trim(trimmed);
        if (u->name_check && (e = u->name_check(v, trimmed, 0))) { account_error(t, e == -EINVAL ? -EILSEQ : e); audit(t, "refused net user add name=%s error=%d", trimmed, e); r = NET_FAILED; goto done; }   /* l10n-ignore */
        memset(q, 0, sizeof(*q)); q->action = CPA_CREATE; snprintf(q->name, sizeof(q->name), "%s", trimmed);
        q->enable = active != 0;
        if (password && (e = password_argument(t, password, q->password, q->confirm, sizeof(q->password)))) {
            cpa_wipe(q, sizeof(*q)); account_error(t, e); r = NET_FAILED; goto done;
        }
        e = account_call(t, q, v);
        audit(t, "net user add name=%s result=%d", trimmed, e);   /* l10n-ignore */
        if (e) { account_error(t, e); r = NET_FAILED; } else completed(t);
        goto done;
    }
    if (!record) { account_error(t, -ENOENT); audit(t, "refused net user name=%s: no such account", name); r = NET_FAILED; goto done; }   /* l10n-ignore */
    uint32_t uid = record->uid; char shown[CPA_NAME]; snprintf(shown, sizeof(shown), "%s", record->name);
    if (del) {
        memset(q, 0, sizeof(*q)); q->action = CPA_DELETE; q->uid = uid;
        e = account_call(t, q, v);
        audit(t, "net user delete name=%s uid=%u result=%d", shown, (unsigned)uid, e);   /* l10n-ignore */
        if (e) { account_error(t, e); r = NET_FAILED; } else completed(t);
        goto done;
    }
    if (password) {
        memset(q, 0, sizeof(*q)); q->action = CPA_PASSWORD; q->uid = uid;
        if ((e = password_argument(t, password, q->password, q->confirm, sizeof(q->password)))) {
            cpa_wipe(q, sizeof(*q)); account_error(t, e); r = NET_FAILED; goto done;
        }
        e = account_call(t, q, v);
        audit(t, "net user password name=%s uid=%u result=%d", shown, (unsigned)uid, e);   /* l10n-ignore: never the password */
        if (e) { account_error(t, e == -EINVAL ? -EDOM : e); r = NET_FAILED; goto done; }
    }
    if (active >= 0) {
        memset(q, 0, sizeof(*q)); q->action = CPA_ENABLE; q->uid = uid; q->enable = active;
        e = account_call(t, q, v);
        audit(t, "net user active name=%s uid=%u active=%d result=%d", shown, (unsigned)uid, active, e);   /* l10n-ignore */
        if (e) { account_error(t, e); r = NET_FAILED; goto done; }
    }
    completed(t);
done:
    cpa_wipe(q, sizeof(*q)); free(q); free(v);
    return r;
}
static int net_localgroup(struct terminal *t, int n, char **a)
{
    const char *group = NULL; const char *members[TERM_ARGS]; unsigned count = 0; int add = 0, del = 0;
    for (int i = 2; i < n; i++) {
        if (same(a[i], "/ADD")) add = 1;
        else if (same(a[i], "/DELETE") || same(a[i], "/DEL")) del = 1;
        else if (same(a[i], "/DOMAIN")) { term_write(t, _("This computer is not a member of a domain.\n\n")); return NET_FAILED; }
        else if (option(a[i], "/COMMENT") || a[i][0] == '/') return -EINVAL;
        else if (!group) group = a[i];
        else members[count++] = a[i];
    }
    if ((add && del) || (count && !add && !del)) return -EINVAL;
    int g = group ? group_index(group) : 0;
    if (group && g < 0) {
        if (add || del) { term_write(t, _("CiukiOS has the fixed groups Administrators, Users and Guests.\n\n")); audit(t, "refused net localgroup %s: no custom groups", group); }   /* l10n-ignore */
        else term_write(t, _("The specified local group does not exist.\n\nMore help is available by typing NET HELPMSG 3780.\n\n"));
        return NET_FAILED;
    }
    if (group && (add || del) && !count) { term_write(t, _("CiukiOS has the fixed groups Administrators, Users and Guests.\n\n")); return NET_FAILED; }
    struct cpa_request *q = calloc(1, sizeof(*q)); struct cpa_view *v = calloc(1, sizeof(*v));
    if (!q || !v) { free(q); free(v); return -ENOMEM; }
    int r = 0, e;
    q->action = CPA_READ;
    if ((e = account_call(t, q, v))) { account_error(t, e); r = NET_FAILED; goto done; }
    if (!group) {
        char host[64]; computer_name(t, host);
        term_printf(t, _("\nAliases for \\\\%s\n\n"), host);
        dashes(t);
        for (unsigned i = 0; i < 3; i++) term_printf(t, "*%s\n", group_names[i]);
        completed(t); goto done;
    }
    if (!count) {
        static const char *const comments[3] = {
            N_("Administrators have complete and unrestricted access to the computer"),
            N_("Users are prevented from making system-wide changes"),
            N_("Guests have the same access as members of the Users group by default, except for the Guest account which is further restricted")};
        term_printf(t, _("Alias name     %s\nComment        %s\n\nMembers\n\n"), group_names[g], _(comments[g]));
        dashes(t);
        for (unsigned i = 0; i < v->count; i++) if (in_group(&v->records[i], (unsigned)g)) term_printf(t, "%s\n", v->records[i].name);
        completed(t); goto done;
    }
    if (g != 0) {   /* Users and Guests follow from the account type */
        int member_all = 1;
        for (unsigned k = 0; k < count; k++) { const struct cpa_record *m = account_named(v, members[k]); if (!m || !in_group(m, (unsigned)g)) member_all = 0; }
        if (g == 1 && add && member_all) { term_write(t, _("System error 1378 has occurred.\n\nThe specified account name is already a member of the group.\n\n")); r = NET_FAILED; goto done; }
        term_write(t, _("On CiukiOS the group follows the account type: every account except Guest is in Users, Guest is the only guest account.\nChange the type with NET LOCALGROUP Administrators username /ADD or /DELETE.\n\n"));
        audit(t, "refused net localgroup %s %s: membership follows the account type", group_names[g], add ? "add" : "delete");   /* l10n-ignore */
        r = NET_FAILED; goto done;
    }
    for (unsigned k = 0; k < count; k++) {
        const struct cpa_record *m = account_named(v, members[k]);
        if (!m) { term_write(t, _("System error 1387 has occurred.\n\nA member could not be added to or removed from the local group because the member does not exist.\n\n")); r = NET_FAILED; goto done; }
        if (add == in_group(m, 0)) {
            term_write(t, add ? _("System error 1378 has occurred.\n\nThe specified account name is already a member of the group.\n\n")
                              : _("System error 1377 has occurred.\n\nThe specified account name is not a member of the group.\n\n"));
            r = NET_FAILED; goto done;
        }
        uint32_t uid = m->uid; char shown[CPA_NAME]; snprintf(shown, sizeof(shown), "%s", m->name);
        memset(q, 0, sizeof(*q)); q->action = CPA_TYPE; q->uid = uid; q->admin = add;
        e = account_call(t, q, v);
        audit(t, "net localgroup Administrators %s name=%s uid=%u result=%d", add ? "add" : "delete", shown, (unsigned)uid, e);   /* l10n-ignore */
        if (e) { account_error(t, e); r = NET_FAILED; goto done; }
    }
    completed(t);
done:
    free(q); free(v);
    return r;
}

/* ============================ NET SHARE ============================ */
static void share_error(struct terminal *t, int e)
{
    switch (e) {
    case -EACCES: case -EPERM: term_write(t, _("System error 5 has occurred.\n\nAccess is denied.\n\n")); break;
    case -ENOSYS: case -ENOTSUP: term_write(t, _("File and printer sharing is not available.\n\n")); break;
    default: term_printf(t, _("System error %d has occurred.\n\n%s\n\n"), -e, term_strerror(-e)); break;
    }
}
static int share_load(struct terminal *t, struct ns_config *c)
{
    const struct term_users_host *u = users(t);
    if (!u || !u->share_load || !u->share_save || !u->share_valid) return -ENOSYS;
    int e = u->share_load(t->host.ctx, c);
    if (e == -ENOENT && u->share_defaults) { u->share_defaults(c); e = 0; }
    return e;
}
static int share_find(const struct ns_config *c, const char *name)
{
    for (unsigned i = 0; i < NS_SHARES; i++) if (c->shares[i].present && !strcasecmp(c->shares[i].name, name)) return (int)i;
    return -1;
}
static void share_resource(const struct ns_share *s, char *out, size_t cap)
{
    if (s->type == NS_PRINTER) { snprintf(out, cap, _("Printer %u"), (unsigned)s->printer + 1); return; }
    char display[FM_PATH]; if (fm_display_path(display, s->path)) snprintf(display, sizeof(display), "%s", s->path);
    snprintf(out, cap, "%s", display);
}
static const char *access_text(const struct ns_share *s)
{
    return s->access == NS_READ ? _("Read-only") : s->access == NS_FULL ? _("Full access") : _("Depends on password");
}
/* A share password (14 characters, the Windows 98 limit); "*" asks for it. */
static int share_password(struct terminal *t, const char *value, int full, uint8_t hash[16])
{
    char password[64] = "", again[64] = "";
    int r = 0;
    if (!strcmp(value, "*")) {
        r = read_line(t, full ? _("Type the full-access password: ") : _("Type the read-only password: "), 1, password, sizeof(password));
        if (!r) r = read_line(t, _("Retype the password to confirm: "), 1, again, sizeof(again));
        if (!r && strcmp(password, again)) r = -EDOM;
    } else if (strlen(value) < sizeof(password)) strcpy(password, value);
    else r = -E2BIG;
    if (!r && (!password[0] || strlen(password) > 14)) r = -E2BIG;
    const struct term_users_host *u = users(t);
    if (!r) r = u && u->lm_hash ? u->lm_hash(password, hash) : -ENOSYS;
    wipe(password, sizeof(password)); wipe(again, sizeof(again));
    if (r == -EDOM) term_write(t, _("The passwords do not match.\n\n"));
    else if (r == -E2BIG) term_write(t, _("A share password has 1 to 14 characters.\n\n"));
    return r;
}
static int share_change_password(struct terminal *t, const char *name, const char *which)
{
    const struct term_users_host *u = users(t);
    if (!u || !u->provider) { share_error(t, -ENOSYS); return NET_FAILED; }
    int full = same(which, "FULL");
    if (!full && !same(which, "READ")) return -EINVAL;
    struct cp_provider_request *q = calloc(1, sizeof(*q)); struct cp_provider_view *v = calloc(1, sizeof(*v));
    if (!q || !v) { free(q); free(v); return -ENOMEM; }
    q->operation = CP_PROVIDER_READ;
    int e = u->provider(t->host.ctx, q, v), r = 0;
    if (!e) {
        memset(q, 0, sizeof(*q)); q->operation = CP_PROVIDER_PASSWORD; q->view = *v; q->full = (unsigned)full;
        snprintf(q->share, sizeof(q->share), "%s", name);
        e = read_line(t, _("Type the old password: "), 1, q->old_password, sizeof(q->old_password));
        if (!e) e = read_line(t, _("Type the new password: "), 1, q->password, sizeof(q->password));
        if (!e) e = read_line(t, _("Retype the new password to confirm: "), 1, q->confirm, sizeof(q->confirm));
        if (!e && strcmp(q->password, q->confirm)) e = -EDOM;
        if (!e) e = u->provider(t->host.ctx, q, v);
        audit(t, "net share %s password %s result=%d", name, full ? "full" : "read", e);   /* l10n-ignore: never the password */
    }
    wipe(q, sizeof(*q)); free(q); free(v);
    if (e == -EDOM) { term_write(t, _("The passwords do not match.\n\n")); r = NET_FAILED; }
    else if (e == -EACCES) { term_write(t, _("The old password is not correct.\n\n")); r = NET_FAILED; }
    else if (e == -ENOENT) { term_write(t, _("This share has no such saved password.\n\n")); r = NET_FAILED; }
    else if (e) { share_error(t, e); r = NET_FAILED; }
    else completed(t);
    return r;
}
static int net_share(struct terminal *t, int n, char **a)
{
    const char *target = NULL, *remark = NULL, *grant = NULL, *read_pw = NULL, *full_pw = NULL, *printer = NULL, *change = NULL;
    int del = 0, clear = 0;
    for (int i = 2; i < n; i++) {
        const char *v;
        if (same(a[i], "/DELETE") || same(a[i], "/DEL")) del = 1;
        else if ((v = option(a[i], "/REMARK"))) remark = v;
        else if ((v = option(a[i], "/GRANT"))) grant = v;
        else if ((v = option(a[i], "/READPASSWORD"))) read_pw = v;
        else if ((v = option(a[i], "/FULLPASSWORD"))) full_pw = v;
        else if ((v = option(a[i], "/PRINTER"))) printer = v;
        else if ((v = option(a[i], "/CHANGEPASSWORD"))) change = v;
        else if (same(a[i], "/NOPASSWORD")) clear = 1;
        else if (same(a[i], "/UNLIMITED")) {}
        else if (option(a[i], "/USERS") || option(a[i], "/CACHE")) { term_write(t, _("Windows 98 share-level sharing has no user limit or caching option.\n\n")); return NET_FAILED; }
        else if (a[i][0] == '/') return -EINVAL;
        else if (!target) target = a[i];
        else return -EINVAL;
    }
    int changes = remark || grant || read_pw || full_pw || printer || clear;
    if ((del && (changes || change)) || (change && changes) || ((del || changes || change) && !target)) return -EINVAL;
    if (change) { if (strchr(target, '=')) return -EINVAL; return share_change_password(t, target, change); }
    struct ns_config *c = calloc(1, sizeof(*c));
    if (!c) return -ENOMEM;
    int r = 0, e = share_load(t, c);
    if (e) { share_error(t, e); r = NET_FAILED; goto done; }
    if (!target) {
        term_write(t, _("\nShare name   Resource                        Remark\n\n"));
        dashes(t);
        for (unsigned i = 0; i < NS_SHARES; i++) {
            const struct ns_share *s = &c->shares[i]; if (!s->present) continue;
            char resource[FM_PATH]; share_resource(s, resource, sizeof(resource));
            term_printf(t, "%-12s %-31s %s\n", s->name, resource, s->comment);
        }
        completed(t); goto done;
    }
    char name[64], path[FM_PATH] = ""; const char *eq = strchr(target, '=');
    if (eq) {
        if ((size_t)(eq - target) >= sizeof(name)) { r = -EINVAL; goto done; }
        memcpy(name, target, (size_t)(eq - target)); name[eq - target] = 0;
        if ((e = term_path(t, eq + 1, path)) || !path[0]) { term_write(t, _("The folder of a share is a folder on a drive, such as C:\\Documents.\n\n")); r = NET_FAILED; goto done; }
    } else snprintf(name, sizeof(name), "%s", target);
    int index = share_find(c, name);
    if (del) {
        if (index < 0) {   /* NET SHARE drive:path /DELETE names the folder */
            char wanted[FM_PATH];
            if (!term_path(t, name, wanted)) for (unsigned i = 0; i < NS_SHARES && index < 0; i++)
                if (c->shares[i].present && c->shares[i].type == NS_DISK && !strcmp(c->shares[i].path, wanted)) index = (int)i;
        }
        if (index < 0) { term_write(t, _("This shared resource does not exist.\n\nMore help is available by typing NET HELPMSG 2310.\n\n")); r = NET_FAILED; goto done; }
        snprintf(name, sizeof(name), "%s", c->shares[index].name);
        memset(&c->shares[index], 0, sizeof(c->shares[index]));
        e = users(t)->share_save(t->host.ctx, c);
        audit(t, "net share delete %s result=%d", name, e);   /* l10n-ignore */
        if (e) { share_error(t, e); r = NET_FAILED; } else term_printf(t, _("%s was deleted successfully.\n\n"), name);
        goto done;
    }
    if (!eq && !changes) {
        if (index < 0) { term_write(t, _("This shared resource does not exist.\n\nMore help is available by typing NET HELPMSG 2310.\n\n")); r = NET_FAILED; goto done; }
        const struct ns_share *s = &c->shares[index]; char resource[FM_PATH]; share_resource(s, resource, sizeof(resource));
        term_printf(t, _("Share name        %s\nPath              %s\nRemark            %s\nMaximum users     No limit\nPermission        Everyone, %s\n"),
                    s->name, resource, s->comment, access_text(s));
        if (s->access == NS_PASSWORD)
            term_printf(t, _("Passwords         read-only %s, full access %s\n"), s->read_set ? _("set") : _("not set"), s->full_set ? _("set") : _("not set"));
        completed(t); goto done;
    }
    if (eq && index >= 0) { term_write(t, _("The name has already been shared.\n\nMore help is available by typing NET HELPMSG 2118.\n\n")); r = NET_FAILED; goto done; }
    if (!eq && index < 0 && !printer) { term_write(t, _("This shared resource does not exist.\n\nMore help is available by typing NET HELPMSG 2310.\n\n")); r = NET_FAILED; goto done; }
    if (index < 0) {
        for (unsigned i = 0; i < NS_SHARES && index < 0; i++) if (!c->shares[i].present) index = (int)i;
        if (index < 0) { term_write(t, _("All share slots are in use.\n\n")); r = NET_FAILED; goto done; }
        memset(&c->shares[index], 0, sizeof(c->shares[index]));
        if (strlen(name) >= sizeof(c->shares[index].name)) { term_write(t, _("A share name has up to 12 characters.\n\n")); r = NET_FAILED; goto done; }
        snprintf(c->shares[index].name, sizeof(c->shares[index].name), "%s", name);
        c->shares[index].present = 1; c->shares[index].access = NS_READ; c->shares[index].type = NS_DISK;
    }
    struct ns_share *s = &c->shares[index], saved = *s;
    if (path[0]) {
        if (strlen(path) >= sizeof(s->path)) { r = -ENAMETOOLONG; goto done; }
        snprintf(s->path, sizeof(s->path), "%s", path); s->type = NS_DISK;
    }
    if (printer) {
        char *end; unsigned long p = strtoul(printer, &end, 10);
        if (*end || p < 1 || p > 8) { *s = saved; r = -EINVAL; goto done; }
        s->type = NS_PRINTER; s->printer = (uint8_t)(p - 1); s->path[0] = 0;
    }
    if (remark) { if (strlen(remark) >= sizeof(s->comment)) { *s = saved; term_write(t, _("A remark has up to 42 characters.\n\n")); r = NET_FAILED; goto done; } snprintf(s->comment, sizeof(s->comment), "%s", remark); }
    if (grant) {
        const char *comma = strchr(grant, ',');
        if (!comma || strncasecmp(grant, "EVERYONE", (size_t)(comma - grant)) || comma - grant != 8) { *s = saved; term_write(t, _("Windows 98 share-level access grants everyone the same access: /GRANT:EVERYONE,READ or /GRANT:EVERYONE,FULL.\n\n")); r = NET_FAILED; goto done; }
        if (same(comma + 1, "READ")) s->access = NS_READ;
        else if (same(comma + 1, "FULL") || same(comma + 1, "CHANGE")) s->access = NS_FULL;
        else { *s = saved; r = -EINVAL; goto done; }
    }
    if (clear) { s->read_set = s->full_set = 0; memset(s->read_hash, 0, 16); memset(s->full_hash, 0, 16); if (s->access == NS_PASSWORD) s->access = NS_READ; }
    if (read_pw) { if (share_password(t, read_pw, 0, s->read_hash)) { *s = saved; r = NET_FAILED; goto done; } s->read_set = 1; s->access = NS_PASSWORD; }
    if (full_pw) { if (share_password(t, full_pw, 1, s->full_hash)) { *s = saved; r = NET_FAILED; goto done; } s->full_set = 1; s->access = NS_PASSWORD; }
    if (!users(t)->share_valid(c)) {
        *s = saved;
        term_write(t, _("Enter a unique share name, an absolute folder and passwords for password-dependent access.\n\n"));
        audit(t, "refused net share %s: invalid share", name);   /* l10n-ignore */
        r = NET_FAILED; goto done;
    }
    e = users(t)->share_save(t->host.ctx, c);
    audit(t, "net share %s type=%s access=%u result=%d", name, s->type == NS_PRINTER ? "printer" : "disk", (unsigned)s->access, e);   /* l10n-ignore */
    if (e) { share_error(t, e); r = NET_FAILED; } else term_printf(t, _("%s was shared successfully.\n\n"), name);
done:
    wipe(c, sizeof(*c)); free(c);
    return r;
}

/* ============================ NET CONFIG ============================ */
static void provider_error(struct terminal *t, int e)
{
    switch (e) {
    case -EAGAIN: term_write(t, _("The network settings changed meanwhile. Run the command again.\n\n")); break;
    case -ENOTCONN: term_write(t, _("Remote Administration uses file sharing: turn it on first (NET CONFIG SERVER /FILES:YES).\n\n")); break;
    case -EINVAL: term_write(t, _("Enter computer and workgroup names of 1 to 15 characters without spaces or punctuation, and passwords of 1 to 14 characters.\n\n")); break;
    default: share_error(t, e); break;
    }
}
static int parse_ipv4(const char *s, uint32_t *out)
{
    unsigned b[4]; char extra;
    if (sscanf(s, "%u.%u.%u.%u%c", &b[0], &b[1], &b[2], &b[3], &extra) != 4 || !b[0] || b[0] >= 224 || b[1] > 255 || b[2] > 255 || b[3] > 255) return -EINVAL;
    uint8_t bytes[4] = {(uint8_t)b[0], (uint8_t)b[1], (uint8_t)b[2], (uint8_t)b[3]}; memcpy(out, bytes, 4); return 0;
}
static void ipv4_text(uint32_t address, char out[16])
{
    const uint8_t *p = (const uint8_t *)&address;
    if (address) snprintf(out, 16, "%u.%u.%u.%u", p[0], p[1], p[2], p[3]); else snprintf(out, 16, "-");
}
static int net_config(struct terminal *t, int n, char **a)
{
    if (n == 2) {
        term_write(t, _("The following running services can be controlled:\n\n   Server\n   Workstation\n\n"));
        completed(t); return 0;
    }
    int server = same(a[2], "SERVER"), workstation = same(a[2], "WORKSTATION") || same(a[2], "RDR");
    if (!server && !workstation) return -EINVAL;
    const char *comment = NULL, *name = NULL, *group = NULL, *wins = NULL, *password = NULL;
    int hidden = -1, files = -1, printers = -1, remote = -1;
    for (int i = 3; i < n; i++) {
        const char *v;
        if (server && (v = option(a[i], "/SRVCOMMENT"))) comment = v;
        else if (server && (v = option(a[i], "/HIDDEN"))) { if (yes_no(v, &hidden)) return -EINVAL; }
        else if (server && (v = option(a[i], "/FILES"))) { if (yes_no(v, &files)) return -EINVAL; }
        else if (server && (v = option(a[i], "/PRINTERS"))) { if (yes_no(v, &printers)) return -EINVAL; }
        else if (server && (v = option(a[i], "/REMOTEADMIN"))) { if (yes_no(v, &remote)) return -EINVAL; }
        else if (server && (v = option(a[i], "/PASSWORD"))) password = v;
        else if (workstation && (v = option(a[i], "/NAME"))) name = v;
        else if (workstation && (v = option(a[i], "/WORKGROUP"))) group = v;
        else if (workstation && (v = option(a[i], "/WINS"))) wins = v;
        else return -EINVAL;
    }
    if ((password && remote != 1) || (remote == 1 && !password)) {
        term_write(t, _("Turning Remote Administration on needs its password: /REMOTEADMIN:YES /PASSWORD:password (or *).\n\n"));
        return NET_FAILED;
    }
    const struct term_users_host *u = users(t);
    if (!u || !u->provider) { share_error(t, -ENOSYS); return NET_FAILED; }
    struct cp_provider_request *q = calloc(1, sizeof(*q)); struct cp_provider_view *v = calloc(1, sizeof(*v));
    struct ns_config *c = calloc(1, sizeof(*c));
    int r = 0, e;
    if (!q || !v || !c) { r = -ENOMEM; goto done; }
    q->operation = CP_PROVIDER_READ;
    if ((e = u->provider(t->host.ctx, q, v))) { provider_error(t, e); r = NET_FAILED; goto done; }
    int configure = hidden >= 0 || files >= 0 || printers >= 0 || name || group || wins;
    if (configure) {
        memset(q, 0, sizeof(*q)); q->operation = CP_PROVIDER_CONFIGURE; q->view = *v;
        if (hidden >= 0) q->view.browse = (unsigned)!hidden;
        if (files >= 0) q->view.files = (unsigned)files;
        if (printers >= 0) q->view.printers = (unsigned)printers;
        if (name) { if (strlen(name) >= sizeof(q->view.computer)) { provider_error(t, -EINVAL); r = NET_FAILED; goto done; } snprintf(q->view.computer, sizeof(q->view.computer), "%s", name); }
        if (group) { if (strlen(group) >= sizeof(q->view.workgroup)) { provider_error(t, -EINVAL); r = NET_FAILED; goto done; } snprintf(q->view.workgroup, sizeof(q->view.workgroup), "%s", group); }
        if (wins) {
            uint32_t w[2] = {0, 0};
            if (!same(wins, "NONE")) {
                char first[32]; const char *comma = strchr(wins, ',');
                size_t k = comma ? (size_t)(comma - wins) : strlen(wins);
                if (k >= sizeof(first)) { r = -EINVAL; goto done; }
                memcpy(first, wins, k); first[k] = 0;
                if (parse_ipv4(first, &w[0]) || (comma && parse_ipv4(comma + 1, &w[1]))) { term_write(t, _("Enter a unicast IPv4 WINS address or NONE.\n\n")); r = NET_FAILED; goto done; }
            }
            memcpy(q->view.wins, w, sizeof(w));
        }
        e = u->provider(t->host.ctx, q, v);
        audit(t, "net config %s files=%u printers=%u browse=%u computer=%s workgroup=%s result=%d", server ? "server" : "workstation",   /* l10n-ignore: audit record */
              q->view.files, q->view.printers, q->view.browse, q->view.computer, q->view.workgroup, e);   /* l10n-ignore */
        if (e) { provider_error(t, e); r = NET_FAILED; goto done; }
    }
    if (remote >= 0) {
        struct cp_provider_view current = *v;
        memset(q, 0, sizeof(*q)); q->operation = CP_PROVIDER_REMOTE_ADMIN; q->view = current; q->view.remote_admin = (unsigned)remote;
        if (remote) {
            if (!strcmp(password, "*")) {
                e = read_line(t, _("Type the Remote Administration password: "), 1, q->password, sizeof(q->password));
                if (!e) e = read_line(t, _("Retype the password to confirm: "), 1, q->confirm, sizeof(q->confirm));
                if (!e && strcmp(q->password, q->confirm)) e = -EDOM;
            } else if (strlen(password) < sizeof(q->password)) { e = 0; strcpy(q->password, password); strcpy(q->confirm, password); }
            else e = -EINVAL;
            if (e) { wipe(q, sizeof(*q)); if (e == -EDOM) term_write(t, _("The passwords do not match.\n\n")); else provider_error(t, e); r = NET_FAILED; goto done; }
        }
        e = u->provider(t->host.ctx, q, v);
        audit(t, "net config server remoteadmin=%d result=%d", remote, e);   /* l10n-ignore: never the password */
        if (e) { provider_error(t, e); r = NET_FAILED; goto done; }
    }
    if (comment) {
        if (strlen(comment) >= sizeof(c->comment)) { term_write(t, _("A remark has up to 42 characters.\n\n")); r = NET_FAILED; goto done; }
        if ((e = share_load(t, c))) { share_error(t, e); r = NET_FAILED; goto done; }
        snprintf(c->comment, sizeof(c->comment), "%s", comment);
        e = u->share_save(t->host.ctx, c);
        audit(t, "net config server comment result=%d", e);   /* l10n-ignore */
        if (e) { share_error(t, e); r = NET_FAILED; goto done; }
    }
    if (configure || remote >= 0 || comment) { completed(t); goto done; }
    char comment_text[48] = "";
    if (!share_load(t, c)) snprintf(comment_text, sizeof(comment_text), "%s", c->comment);
    if (server) {
        term_printf(t, _("Server Name                           \\\\%s\nServer Comment                        %s\n\nSoftware version                      CiukiOS\nServer is active on                   NetBIOS over TCP/IP\n\nServer hidden                         %s\nFile sharing                          %s\nPrinter sharing                       %s\nRemote Administration                 %s\n"),
                    v->computer, comment_text, v->browse ? _("No") : _("Yes"), v->files ? _("Yes") : _("No"), v->printers ? _("Yes") : _("No"), v->remote_admin ? _("Yes") : _("No"));
    } else {
        char w1[16], w2[16]; ipv4_text(v->wins[0], w1); ipv4_text(v->wins[1], w2);
        const char *user = term_getenv(t, "USER"); if (!user) user = "";
        term_printf(t, _("Computer name                        \\\\%s\nUser name                            %s\n\nWorkstation active on                NetBIOS over TCP/IP\nSoftware version                     CiukiOS\n\nWorkstation domain                   %s\nWINS servers                         %s, %s\n"),
                    v->computer, user, v->workgroup, w1, w2);
    }
    completed(t);
done:
    if (q) wipe(q, sizeof(*q));
    if (c) wipe(c, sizeof(*c));
    free(q); free(v); free(c);
    return r;
}

/* ======================= PROGRAMS, SETUP ======================= */
static const char *kind_text(unsigned kind)
{
    switch (kind) {
    case 0: return _("Windows");
    case 1: return _("MS-DOS (bundled)");
    case 2: case 4: return _("MS-DOS");
    case 3: return _("CiukiOS");
    default: return "?";
    }
}
static int programs_load(struct terminal *t, struct desk_uninstall_entry **out, int *more)
{
    const struct term_users_host *u = users(t);
    *out = NULL; *more = 0;
    if (!u || !u->programs_list) return -ENOSYS;
    struct desk_uninstall_entry *list = calloc(TERM_PROGRAMS_MAX, sizeof(*list));
    if (!list) return -ENOMEM;
    int count = u->programs_list(t->host.ctx, list, TERM_PROGRAMS_MAX, more);
    if (count < 0) { free(list); return count; }
    *out = list; return count;
}
/* A number of PROGRAMS LIST, the exact name, or a unique wildcard match. */
static int program_select(struct terminal *t, const struct desk_uninstall_entry *list, int count, const char *what)
{
    char *end; unsigned long number = strtoul(what, &end, 10);
    if (*what && !*end) { if (number >= 1 && number <= (unsigned long)count) return (int)number - 1; }
    for (int i = 0; i < count; i++) if (!strcasecmp(list[i].name, what)) return i;
    int found = -1, matches = 0;
    for (int i = 0; i < count; i++) if (term_wildcard(what, list[i].name)) { found = i; matches++; }
    if (matches == 1) return found;
    if (matches > 1) term_printf(t, _("More than one program matches \"%s\": use its number from PROGRAMS LIST.\n"), what);
    else term_printf(t, _("No installed program is named \"%s\".\n"), what);
    return -1;
}
static int components_call(struct terminal *t, int action, const char *id, struct cp_component **rows, int *change)
{
    const struct term_users_host *u = users(t);
    *rows = NULL; *change = 0;
    if (!u || !u->components) return -ENOSYS;
    struct cp_component *list = calloc(CP_COMPONENT_MAX, sizeof(*list));
    if (!list) return -ENOMEM;
    int count = u->components(t->host.ctx, action, id, list, CP_COMPONENT_MAX, change);
    if (count < 0) { free(list); return count; }
    *rows = list; return count;
}
static void component_error(struct terminal *t, int e)
{
    if (e == CP_COMPONENT_NO_CD) term_write(t, _("Insert the CiukiOS CD that contains this component, then run the command again.\n"));
    else if (e == CP_COMPONENT_WRONG_CD) term_write(t, _("The CD in the drive is not the CiukiOS CD this component comes from.\n"));
    else if (e == -EPERM || e == -EACCES) term_write(t, _("Access is denied: Windows components are changed by an administrator.\n"));
    else if (e == -ENOENT) term_write(t, _("No Windows component has that id. SETUP COMPONENTS LIST shows them.\n"));
    else if (e == -ENOSYS) term_write(t, _("Windows Setup is not available.\n"));
    else term_printf(t, _("The component could not be changed: %s\n"), term_strerror(e < 0 ? -e : e));
}
static int u_programs_state(struct terminal *t)
{
    const struct term_users_host *u = users(t);
    return u && u->programs_state ? u->programs_state(t->host.ctx) : 0;
}
static int program_list(struct terminal *t)
{
    struct desk_uninstall_entry *list; int more;
    int count = programs_load(t, &list, &more);
    if (count < 0) { if (count == -ENOSYS) term_write(t, _("Add/Remove Programs is not available.\n")); return count == -ENOSYS ? 1 : count; }
    term_write(t, _("  #  Name                                     Type              Size\n---- ---------------------------------------- ----------------- ------------\n"));
    for (int i = 0; i < count; i++) {
        const struct desk_uninstall_entry *e = &list[i];
        uint64_t kb = e->estimated_kb ? e->estimated_kb : (e->disk_bytes + 1023) / 1024;
        char size[32] = ""; if (kb) size_text(size, sizeof(size), kb);
        term_printf(t, "%4d %-40.40s %-17s %12s%s\n", i + 1, e->name, kind_text(e->kind), size, e->no_remove ? _("  (cannot be removed)") : "");
    }
    int windows = u_programs_state(t);
    if (!count && !windows) term_write(t, _("No programs are installed.\n"));
    if (more) term_write(t, _("More programs are installed than this list shows.\n"));
    free(list);
    /* fx-sshchk: never a list that silently lacks the Windows programs. */
    if (windows) { term_printf(t, _("The installed Windows programs could not be read: %s\n"), term_strerror(-windows)); return 1; }
    return 0;
}
static int program_uninstall(struct terminal *t, const char *what, int yes)
{
    struct desk_uninstall_entry *list; int more;
    int count = programs_load(t, &list, &more);
    if (count < 0) { if (count == -ENOSYS) term_write(t, _("Add/Remove Programs is not available.\n")); return count == -ENOSYS ? 1 : count; }
    int i = program_select(t, list, count, what), r = 0;
    if (i < 0) { free(list); return 1; }
    struct desk_uninstall_entry *e = &list[i];
    if (e->no_remove) {
        term_printf(t, _("%s cannot be removed.\n"), e->name);
        audit(t, "refused programs uninstall %s: no removal", e->name);   /* l10n-ignore */
        free(list); return 1;
    }
    if (!yes) {
        char question[160]; snprintf(question, sizeof(question), _("Are you sure you want to remove %s? (Y/N) "), e->name);
        if (!confirm(t, question)) { term_write(t, _("Nothing was removed.\n")); free(list); return 1; }
    }
    term_printf(t, _("Removing %s...\n"), e->name);
    r = users(t)->program_remove ? users(t)->program_remove(t->host.ctx, e) : -ENOSYS;
    audit(t, "programs uninstall name=%s kind=%u result=%d", e->name, e->kind, r);   /* l10n-ignore */
    if (!r) term_printf(t, _("%s was removed.\n"), e->name);
    else if (r == -EPERM || r == -EACCES) { term_write(t, _("Access is denied: this program is removed by an administrator.\n")); r = 1; }
    else if (r == -EBUSY) { term_write(t, _("The program is in use. Close it and try again.\n")); r = 1; }
    else if (r == -ENOTSUP) { term_write(t, _("This program's own uninstaller is a Windows program: it runs on the CiukiOS desktop (Add/Remove Programs).\n")); r = 1; }
    free(list);
    return r;
}
static int program_repair(struct terminal *t, const char *what)
{
    /* Add/Remove Programs repairs what Windows Setup installed: adding a
     * component again restores its files from the CiukiOS CD. */
    struct cp_component *rows; int change;
    int count = components_call(t, -1, NULL, &rows, &change), match = -1;
    for (int i = 0; count > 0 && i < count && match < 0; i++)
        if (same(rows[i].id, what) || !strcasecmp(rows[i].title, what)) match = i;
    if (match < 0) {
        free(rows);
        struct desk_uninstall_entry *list; int more;
        int n = programs_load(t, &list, &more);
        int i = n > 0 ? program_select(t, list, n, what) : -1;
        if (i >= 0) term_printf(t, _("%s is repaired by running its setup program again; only Windows components are repaired here.\n"), list[i].name);
        free(list);
        return 1;
    }
    char id[32]; snprintf(id, sizeof(id), "%s", rows[match].id); free(rows);
    term_printf(t, _("Repairing %s...\n"), id);
    count = components_call(t, CP_COMPONENT_ADD, id, &rows, &change);
    free(rows);
    int e = count < 0 ? count : change;
    audit(t, "programs repair component=%s result=%d", id, e);   /* l10n-ignore */
    if (e) { component_error(t, e); return 1; }
    term_printf(t, _("%s was repaired.\n"), id);
    return 0;
}
static int cmd_programs(struct terminal *t, int n, char **a)
{
    if (n == 1 || (n == 2 && same(a[1], "LIST"))) return program_list(t);
    if (n >= 3 && n <= 4 && (same(a[1], "UNINSTALL") || same(a[1], "REMOVE"))) {
        int yes = n == 4 && same(a[3], "/Y");
        if (n == 4 && !yes) return -EINVAL;
        return program_uninstall(t, a[2], yes);
    }
    if (n == 3 && same(a[1], "REPAIR")) return program_repair(t, a[2]);
    return -EINVAL;
}
static int cmd_setup(struct terminal *t, int n, char **a)
{
    if (n >= 2 && same(a[1], "COMPONENTS")) {
        struct cp_component *rows; int change, action = -1; const char *id = NULL;
        if (n == 2 || (n == 3 && same(a[2], "LIST"))) {}
        else if (n == 4 && (same(a[2], "INSTALL") || same(a[2], "ADD"))) { action = CP_COMPONENT_ADD; id = a[3]; }
        else if (n == 4 && same(a[2], "REMOVE")) { action = CP_COMPONENT_REMOVE; id = a[3]; }
        else return -EINVAL;
        if (action == CP_COMPONENT_REMOVE) {   /* fx-sshchk decision 1: a required CiukiOS part stays */
            int listed = components_call(t, -1, NULL, &rows, &change), required = 0;
            for (int i = 0; listed > 0 && i < listed; i++) if (same(rows[i].id, id) && rows[i].required) required = 1;
            if (listed >= 0) free(rows);
            if (required) { term_printf(t, _("%s is required by CiukiOS and cannot be removed.\n"), id); return 1; }
        }
        if (action >= 0) term_printf(t, action ? _("Adding %s...\n") : _("Removing %s...\n"), id);
        int count = components_call(t, action, id, &rows, &change);
        if (action >= 0) audit(t, "setup component %s %s result=%d", action ? "add" : "remove", id, count < 0 ? count : change);   /* l10n-ignore */
        if (count < 0) { component_error(t, count); return 1; }
        if (action >= 0) {
            free(rows);
            if (change) { component_error(t, change); return 1; }
            term_write(t, action ? _("The component was added.\n") : _("The component was removed.\n"));
            return 0;
        }
        term_write(t, _("Id                   Installed  Size        Component\n-------------------- ---------- ----------- ------------------------------\n"));
        for (int i = 0; i < count; i++) {
            char size[32]; size_text(size, sizeof(size), (rows[i].bytes + 1023) / 1024);
            term_printf(t, "%-20.20s %-10s %11s %s\n", rows[i].id, rows[i].pending ? _("Pending") : rows[i].required ? _("Required") : rows[i].present ? _("Yes") : _("No"), size, rows[i].title);
        }
        free(rows);
        return 0;
    }
    if (n >= 2 && same(a[1], "STARTDISK")) {
        int yes = 0;
        for (int i = 2; i < n; i++) {
            if (same(a[i], "/Y")) yes = 1;
            else if (!same(a[i], "A:")) { term_write(t, _("A startup disk is made in drive A:.\n")); return -EINVAL; }
        }
        const struct term_users_host *u = users(t);
        if (!u || !u->startup_disk) { term_write(t, _("Windows Setup is not available.\n")); return 1; }
        if (!yes && !confirm(t, _("Insert a floppy disk in drive A:. All the data on it will be erased. Continue? (Y/N) "))) { term_write(t, _("No startup disk was made.\n")); return 1; }
        term_write(t, _("Making the startup disk...\n"));
        int e = u->startup_disk(t->host.ctx, 0);
        audit(t, "setup startdisk drive=A result=%d", e);   /* l10n-ignore */
        if (e == -EPERM || e == -EACCES) { term_write(t, _("Access is denied: a startup disk is made by an administrator.\n")); return 1; }
        if (e == -ENXIO || e == -ENODEV) { term_write(t, _("There is no floppy disk in drive A:.\n")); return 1; }
        if (e) { term_printf(t, _("The startup disk could not be made: %s\n"), term_strerror(-e)); return 1; }
        term_write(t, _("The startup disk is ready.\n"));
        return 0;
    }
    return -EINVAL;
}

/* =============================== SC =============================== */
enum { SVC_SYSTEM, SVC_SERVER, SVC_DESKTOP };
struct service_row { const char *name, *display, *image; int kind; };
static const struct service_row services[] = {
    {"Logon", N_("Logon"), "logon", SVC_SYSTEM},
    {"LogonUI", N_("Logon User Interface"), "logon-ui", SVC_SYSTEM},
    {"Accounts", N_("User Accounts"), "accounts", SVC_SYSTEM},
    {"Registry", N_("Registry"), "registry", SVC_SYSTEM},
    {"sshd", N_("SSH Server"), "sshd", SVC_SYSTEM},
    {"W32Srv", N_("Win32 Window Server"), "w32srv", SVC_DESKTOP},
    {"Schedule", N_("Task Scheduler"), "desktop", SVC_DESKTOP},
    {"Spooler", N_("Print Spooler"), "printspool", SVC_DESKTOP},
    {"Server", N_("File and Printer Sharing"), "netshare", SVC_SERVER},
};
static const char *const service_paths[] = {"/System/Services/logon", "/System/Services/logon-ui", "/System/Services/accounts",
    "/System/Services/registry", "/System/Services/sshd", "/System/Win32/w32srv", "/Programs/desktop", "/Programs/printspool", "/Programs/netshare --serve"};
static const struct service_row *service_named(const char *name)
{
    for (size_t i = 0; i < sizeof(services) / sizeof(*services); i++) if (same(services[i].name, name)) return &services[i];
    return NULL;
}
static int process_running(struct terminal *t, const char *image)
{
    if (!t->host.processes) return 0;
    void *buffer = malloc(TM_LIST_BYTES); struct tm_model *m = calloc(1, sizeof(*m)); int found = 0;
    if (buffer && m) {
        tm_init(m);
        int r = t->host.processes(t->host.ctx, buffer, TM_LIST_BYTES);
        if (r >= 0 && tm_update(m, buffer, TM_LIST_BYTES, r) >= 0)
            for (unsigned i = 0; i < m->count && !found; i++) {
                const char *base = strrchr(m->processes[i].name, '/'); base = base ? base + 1 : m->processes[i].name;
                found = !strcmp(base, image);
            }
    }
    free(buffer); free(m);
    return found;
}
/* Server: the configured state (Network applet) and the sharing daemon. */
static int server_state(struct terminal *t, int *configured)
{
    *configured = 0;
    const struct term_users_host *u = users(t);
    struct cp_provider_request *q = calloc(1, sizeof(*q)); struct cp_provider_view *v = calloc(1, sizeof(*v));
    int e = !q || !v ? -ENOMEM : u && u->provider ? (q->operation = CP_PROVIDER_READ, u->provider(t->host.ctx, q, v)) : -ENOSYS;
    if (!e) *configured = v->files || v->printers;
    free(q); free(v);
    return e;
}
static unsigned service_state(struct terminal *t, const struct service_row *s)   /* 1 stopped, 2 start pending, 4 running */
{
    int running = process_running(t, s->image);
    if (s->kind != SVC_SERVER) return running ? 4 : 1;
    int configured; if (server_state(t, &configured) || !configured) return 1;
    return running ? 4 : 2;
}
static void service_block(struct terminal *t, const struct service_row *s)
{
    unsigned state = service_state(t, s);
    static const char *const names[] = {"", "STOPPED", "START_PENDING", "STOP_PENDING", "RUNNING"};
    term_printf(t, "\nSERVICE_NAME: %s\nDISPLAY_NAME: %s\n", s->name, _(s->display));   /* l10n-ignore: sc.exe field names and values, never translated */
    term_printf(t, "        TYPE               : %s\n        STATE              : %u  %s\n", s->kind == SVC_SERVER ? "20  WIN32_SHARE_PROCESS" : "10  WIN32_OWN_PROCESS", state, names[state]);   /* l10n-ignore: sc.exe field names and values, never translated */
    if (state == 4) term_printf(t, "                                (%s, NOT_PAUSABLE, IGNORES_SHUTDOWN)\n", s->kind == SVC_SERVER ? "STOPPABLE" : "NOT_STOPPABLE");   /* l10n-ignore: sc.exe field names and values, never translated */
    term_write(t, "        WIN32_EXIT_CODE    : 0  (0x0)\n        SERVICE_EXIT_CODE  : 0  (0x0)\n        CHECKPOINT         : 0x0\n        WAIT_HINT          : 0x0\n");   /* l10n-ignore: sc.exe field names and values, never translated */
}
static int sc_missing(struct terminal *t, const char *call)
{
    term_printf(t, _("[SC] %s FAILED 1060:\n\nThe specified service does not exist as an installed service.\n\n"), call);
    return 1060;
}
static int sc_server(struct terminal *t, const struct service_row *s, int on, const char *call)
{
    const struct term_users_host *u = users(t);
    if (!u || !u->provider) { term_printf(t, _("[SC] %s FAILED 1058:\n\nThe service cannot be started, either because it is disabled or because it has no enabled devices associated with it.\n\n"), call); return 1058; }
    struct cp_provider_request *q = calloc(1, sizeof(*q)); struct cp_provider_view *v = calloc(1, sizeof(*v));
    if (!q || !v) { free(q); free(v); return -ENOMEM; }
    q->operation = CP_PROVIDER_READ;
    int e = u->provider(t->host.ctx, q, v), r = 0;
    int configured = !e && (v->files || v->printers);
    if (!e && on && configured && !strcmp(call, "StartService")) { term_write(t, _("[SC] StartService FAILED 1056:\n\nAn instance of the service is already running.\n\n")); r = 1056; }
    else if (!e && !on && !configured && !strcmp(call, "ControlService")) { term_write(t, _("[SC] ControlService FAILED 1062:\n\nThe service has not been started.\n\n")); r = 1062; }
    else if (!e) {
        memset(q, 0, sizeof(*q)); q->operation = CP_PROVIDER_CONFIGURE; q->view = *v;
        q->view.files = (unsigned)on; if (!on) q->view.printers = 0;
        e = u->provider(t->host.ctx, q, v);
    }
    audit(t, "sc %s %s result=%d", on ? "start" : "stop", s->name, r ? r : e);   /* l10n-ignore */
    free(q); free(v);
    if (r) return r;
    if (e == -EACCES || e == -EPERM) { term_printf(t, _("[SC] %s FAILED 5:\n\nAccess is denied.\n\n"), call); return 5; }
    if (e) { term_printf(t, _("[SC] %s FAILED %d:\n\n%s\n\n"), call, -e, term_strerror(-e)); return 1; }
    if (!strcmp(call, "ChangeServiceConfig")) { term_write(t, _("[SC] ChangeServiceConfig SUCCESS\n")); return 0; }
    service_block(t, s);
    return 0;
}
static int cmd_sc(struct terminal *t, int n, char **a)
{
    if (n < 2) return -EINVAL;
    const char *op = a[1];
    if (same(op, "QUERY") || same(op, "QUERYEX")) {
        int all = n == 4 && same(a[2], "state=") && same(a[3], "all");
        if (n == 3 && !all) {
            const struct service_row *s = service_named(a[2]);
            if (!s) return sc_missing(t, "EnumQueryServicesStatus:OpenService");
            service_block(t, s); return 0;
        }
        if (n != 2 && !all) return -EINVAL;
        for (size_t i = 0; i < sizeof(services) / sizeof(*services); i++)
            if (all || service_state(t, &services[i]) != 1) service_block(t, &services[i]);
        return 0;
    }
    if (n < 3) return -EINVAL;
    const struct service_row *s = service_named(a[2]);
    if (same(op, "QC")) {
        if (n != 3) return -EINVAL;
        if (!s) return sc_missing(t, "OpenService");
        int start = 2;   /* AUTO_START */
        if (s->kind == SVC_SERVER) { int configured; start = !server_state(t, &configured) && configured ? 2 : 4; }
        term_printf(t, _("[SC] QueryServiceConfig SUCCESS\n\nSERVICE_NAME: %s\n        TYPE               : %s\n        START_TYPE         : %s\n        ERROR_CONTROL      : 1   NORMAL\n        BINARY_PATH_NAME   : %s\n        DISPLAY_NAME       : %s\n        SERVICE_START_NAME : %s\n"),
                    s->name, s->kind == SVC_SERVER ? "20  WIN32_SHARE_PROCESS" : "10  WIN32_OWN_PROCESS", start == 2 ? "2   AUTO_START" : "4   DISABLED",   /* l10n-ignore: sc.exe field names and values, never translated */
                    service_paths[s - services], _(s->display), s->kind == SVC_SYSTEM ? "LocalSystem" : _("the logged-on user"));
        return 0;
    }
    int start = same(op, "START"), stop = same(op, "STOP"), config = same(op, "CONFIG");
    if (!start && !stop && !config) return -EINVAL;
    const char *call = start ? "StartService" : stop ? "ControlService" : "ChangeServiceConfig";
    if (!s) { audit(t, "refused sc %s %s: no such service", op, a[2]); return sc_missing(t, "OpenService"); }   /* l10n-ignore */
    int on = start;
    if (config) {
        if (n != 5 || !same(a[3], "start=")) return -EINVAL;
        if (same(a[4], "auto")) on = 1; else if (same(a[4], "disabled")) on = 0;
        else if (same(a[4], "demand") || same(a[4], "boot") || same(a[4], "system")) { term_write(t, _("[SC] ChangeServiceConfig FAILED 87:\n\nThe parameter is incorrect.\n\n")); return 87; }
        else return -EINVAL;
    } else if (n != 3) return -EINVAL;
    if (s->kind == SVC_SERVER) return sc_server(t, s, on, call);
    /* The other services belong to the system or to the session desktop:
     * PID 1 and the logon session start and end them, as Windows' own
     * system services that accept no control. */
    audit(t, "refused sc %s %s: not controllable", op, s->name);   /* l10n-ignore */
    if (start && service_state(t, s) == 4) { term_write(t, _("[SC] StartService FAILED 1056:\n\nAn instance of the service is already running.\n\n")); return 1056; }
    term_printf(t, _("[SC] %s FAILED 1052:\n\nThe requested control is not valid for this service.\n\n"), call);
    term_printf(t, s->kind == SVC_SYSTEM ? _("%s is a CiukiOS system service: CiukiOS starts it at boot and keeps it running.\n") : _("%s belongs to the logged-on session's desktop: it starts and ends with the session.\n"), s->name);
    return 1052;
}

/* ============================ SCHTASKS ============================ */
static void civil(int64_t z, int *y, int *m, int *d)
{
    z += 719468; int64_t era = (z >= 0 ? z : z - 146096) / 146097; unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; int64_t year = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1); *m = (int)(mp < 10 ? mp + 3 : mp - 9); *y = (int)(year + (*m <= 2));
}
static void minutes_text(int64_t minutes, char *out, size_t cap)
{
    if (minutes < 0) { snprintf(out, cap, "%s", _("N/A")); return; }
    int y, m, d; civil(minutes / 1440, &y, &m, &d);
    snprintf(out, cap, "%04d-%02d-%02d %02u:%02u", y, m, d, (unsigned)(minutes % 1440 / 60), (unsigned)(minutes % 60));
}
/* The task list a command works on: the caller's own, or (/RU, an administrator) another user's. */
struct sched_owner { int other; uint32_t uid; char name[CPA_NAME]; };
static int sched_ready(const struct term_users_host *u)
{
    return u && u->schedule_load && u->schedule_save && u->now_minutes && u->st_load && u->st_save && u->st_add && u->st_remove && u->st_next && u->st_minutes;
}
static int sched_load(struct terminal *t, const struct sched_owner *o, struct st_store *s, char *text)
{
    const struct term_users_host *u = users(t); size_t length = 0;
    int e = o->other ? (u->schedule_load_user ? u->schedule_load_user(t->host.ctx, o->uid, text, SS_TEXT - 1, &length) : -ENOSYS)
                     : u->schedule_load(t->host.ctx, text, SS_TEXT - 1, &length);
    if (e == -ENOENT) { u->st_load(s, ""); return 0; }
    if (e) return e;
    text[length] = 0; u->st_load(s, text); return 0;
}
static int sched_save(struct terminal *t, const struct sched_owner *o, const struct st_store *s, char *text)
{
    const struct term_users_host *u = users(t);
    int k = u->st_save(s, text, SS_TEXT);
    if (k < 0) return k;
    if (o->other) return u->schedule_save_user ? u->schedule_save_user(t->host.ctx, o->uid, text, (size_t)k) : -ENOSYS;
    return u->schedule_save(t->host.ctx, text, (size_t)k);
}
static int sched_find(const struct st_store *s, const char *name)
{
    for (unsigned i = 0; i < s->count; i++) if (!strcasecmp(s->t[i].name, name)) return (int)i;
    return -1;
}
/* The event kinds (ONSTART, ONLOGON, ONIDLE) have no time of day: they run on an event of the owner's session. */
static int event_kind(int kind) { return kind >= ST_AT_START && kind <= ST_WHEN_IDLE; }
static const char *kind_name(int kind)
{
    static const char *const kinds[] = {N_("Daily"), N_("Weekly"), N_("Monthly"), N_("One Time Only"), N_("At system start up"), N_("At logon time"), N_("When idle")};
    return kind >= 0 && kind <= ST_WHEN_IDLE ? _(kinds[kind]) : "?";
}
/* The Schedule Type column: the kind, then what is not the default of its schedule (every N, the Nth weekday, months, repeat,
 * end date) or, for a When idle task, its minutes. The day and month names are the /D and /M tokens. */
static const char *schedule_type(const struct st_task *k, char *out, size_t cap)
{
    static const char *const days[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"}, *const months[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    static const char *const nth[] = {"", N_("first"), N_("second"), N_("third"), N_("fourth"), N_("last")};
    if (k->kind == ST_WHEN_IDLE) { snprintf(out, cap, _("When idle for %u min"), k->idle_trigger); return out; }
    size_t at = (size_t)snprintf(out, cap, "%s", k->series == ST_SERIES_MINUTE ? _("Minute") : k->series == ST_SERIES_HOURLY ? _("Hourly") : kind_name(k->kind));
#define ADD(...) do { if (at < cap) at += (size_t)snprintf(out + at, cap - at, __VA_ARGS__); } while (0)
    if (k->interval > 1) ADD(k->kind == ST_DAILY ? _(", every %u days") : k->kind == ST_WEEKLY ? _(", every %u weeks") : _(", every %u months"), k->interval);
    if (k->kind == ST_MONTHLY && k->month_week >= ST_FIRST && k->month_week <= ST_LAST) {
        for (unsigned d = 0; d < 7; d++) if (k->weekday_mask & (1u << d)) ADD(", %s %s", _(nth[k->month_week]), days[d]);   /* l10n-ignore: the /D token */
    } else if (k->kind == ST_MONTHLY && k->month_week == ST_LASTDAY) ADD(_(", last day"));
    if (k->month_mask) { ADD(", "); const char *sep = ""; for (unsigned m = 0; m < 12; m++) if (k->month_mask & (1u << m)) { ADD("%s%s", sep, months[m]); sep = ","; } }   /* l10n-ignore */
    if (k->series) {
        /* a Minute or Hourly task shows its own interval; the duration only when it is not the default day */
        ADD(k->series == ST_SERIES_MINUTE ? _(", every %u min") : _(", every %u h"), k->series == ST_SERIES_MINUTE ? k->repeat_minutes : k->repeat_minutes / 60);
        if (k->repeat_duration != 1440) ADD(_(", for %u min"), k->repeat_duration);
        if (k->repeat_kill) ADD(_(", stop at the end"));
    } else if (k->repeat_minutes) ADD(_(", repeat every %u min for %u min%s"), k->repeat_minutes, k->repeat_duration, k->repeat_kill ? _(", stop at the end") : "");
    if (k->end.year) ADD(_(", until %04d-%02d-%02d"), k->end.year, k->end.month, k->end.day);
#undef ADD
    return out;
}
static void task_status(const struct st_task *k, char *out, size_t cap)
{
    snprintf(out, cap, "%s", !k->enabled ? _("Disabled") : k->last_result == ST_RUNNING ? _("Running") : _("Ready"));
}
/* "/Programs/name args" from what /TR names (program name, native path or C:\ path). */
static int task_command(struct terminal *t, const char *in, char *out, size_t cap)
{
    while (*in == ' ') in++;
    size_t k = 0; int quoted = *in == '"';
    const char *p = in + quoted;
    while (p[k] && (quoted ? p[k] != '"' : p[k] != ' ')) k++;
    char program[FM_PATH], native[FM_PATH];
    if (!k || k >= sizeof(program)) return -EINVAL;
    memcpy(program, p, k); program[k] = 0;
    const char *rest = p + k + (quoted && p[k] == '"'); while (*rest == ' ') rest++;
    if (strchr(program, '/') || strchr(program, '\\') || strchr(program, ':')) { if (term_path(t, program, native) || !native[0]) return -EINVAL; }
    else snprintf(native, sizeof(native), "/Programs/%s", program);
    int w = snprintf(out, cap, "%s%s%s", native, *rest ? " " : "", rest);
    return w < 0 || (size_t)w >= cap ? -E2BIG : 0;
}
static int parse_day_names(const char *s, unsigned *mask)
{
    static const char *const names[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    *mask = 0;
    if (!strcmp(s, "*")) { *mask = 0x7f; return 0; }
    char copy[64]; snprintf(copy, sizeof(copy), "%s", s);
    for (char *save = NULL, *w = strtok_r(copy, ",", &save); w; w = strtok_r(NULL, ",", &save)) {
        int hit = -1; for (int i = 0; i < 7; i++) if (same(w, names[i])) hit = i;
        if (hit < 0) return -EINVAL;
        *mask |= 1u << hit;
    }
    return *mask ? 0 : -EINVAL;
}
static int parse_hhmm(const char *s, unsigned *minute)
{
    unsigned h, m, sec = 0; char tail;
    int k = sscanf(s, "%u:%u:%u%c", &h, &m, &sec, &tail);
    if (k < 2 || k > 3 || h > 23 || m > 59 || sec > 59) return -EINVAL;
    *minute = h * 60 + m; return 0;
}
static int parse_day(const char *s, struct st_date *d)
{
    unsigned a, b, c; char s1, s2, tail;
    if (sscanf(s, "%u%c%u%c%u%c", &a, &s1, &b, &s2, &c, &tail) != 5 || s1 != s2 || !strchr("-/.", s1)) return -EINVAL;
    if (a >= 1000) { d->year = (int)a; d->month = (int)b; d->day = (int)c; } else { d->day = (int)a; d->month = (int)b; d->year = (int)c; }
    return d->month >= 1 && d->month <= 12 && d->day >= 1 && d->day <= 31 && d->year >= 1970 && d->year < 3000 ? 0 : -EINVAL;
}
static int parse_number(const char *s, unsigned lo, unsigned hi, unsigned *out)
{
    char *end = NULL;
    if (!*s || *s < '0' || *s > '9') return -EINVAL;
    unsigned long v = strtoul(s, &end, 10);
    if (*end || v < lo || v > hi) return -EINVAL;
    *out = (unsigned)v; return 0;
}
/* /DU: hhhh:mm, at least one minute and at most 9999 hours. */
static int parse_duration(const char *s, unsigned *minutes)
{
    unsigned h, m; char tail;
    if (sscanf(s, "%u:%u%c", &h, &m, &tail) != 2 || h > 9999 || m > 59 || (unsigned long)h * 60 + m < 1 || (unsigned long)h * 60 + m > ST_REPEAT_MAX) return -EINVAL;
    *minutes = h * 60 + m; return 0;
}
/* /M: JAN..DEC separated by commas, or * for every month. */
static int parse_months(const char *s, unsigned *mask)
{
    static const char *const names[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    *mask = 0;
    if (!strcmp(s, "*")) return 0;
    char copy[64]; snprintf(copy, sizeof(copy), "%s", s);
    for (char *save = NULL, *w = strtok_r(copy, ",", &save); w; w = strtok_r(NULL, ",", &save)) {
        int hit = -1; for (int i = 0; i < 12; i++) if (same(w, names[i])) hit = i;
        if (hit < 0) return -EINVAL;
        *mask |= 1u << hit;
    }
    return *mask ? 0 : -EINVAL;
}
/* The repetition options of a calendar task (Windows 98 Advanced Schedule Options: repeat every N minutes until a time or for a
 * duration, stop the program at the end). `minutely`: /SC MINUTE or HOURLY, whose interval /MO already set and which repeat for a
 * day unless /ET or /DU says otherwise. Otherwise /RI needs /ET or /DU (or an existing duration, for /CHANGE) and /ET or /DU alone
 * repeat every 10 minutes (schtasks). The end time is an exclusive time of day after the start time, kept as a duration. Returns
 * an error text, or NULL. */
static const char *repeat_options(struct st_task *k, int minutely, const char *ri, const char *et, const char *du, int kill)
{
    if (et && du) return _("The /ET and /DU options cannot be used together.");
    if (!minutely && !ri && !et && !du && !kill) return NULL;
    if (minutely && ri) return _("The /RI option is not used with /SC MINUTE or HOURLY: /MO is the interval.");
    unsigned interval = k->repeat_minutes, duration = k->repeat_duration;
    if (ri && parse_number(ri, 1, ST_REPEAT_MAX, &interval)) return _("Invalid value for /RI option: a whole number of minutes from 1 to 599940.");
    if (!ri && !minutely && !k->repeat_minutes) interval = 10;
    if (et) {
        unsigned end;
        if (parse_hhmm(et, &end)) return _("Invalid value for /ET option.");
        duration = (end + 1440 - k->minute_of_day) % 1440; if (!duration) duration = 1440;
    } else if (du) {
        if (parse_duration(du, &duration)) return _("Invalid value for /DU option: hhhh:mm, from one minute to 9999 hours.");
    } else if (minutely) duration = 1440;
    else if (!k->repeat_duration) return !ri ? _("The /K option needs a repetition: use /RI with /ET or /DU.") : _("The /RI option needs /ET or /DU.");
    if (duration < interval) return _("The end time or duration must be longer than the repeat interval.");
    k->repeat_minutes = interval; k->repeat_duration = duration;
    if (kill) k->repeat_kill = 1;
    return NULL;
}
static int sched_error(struct terminal *t, const char *text)
{
    term_printf(t, "ERROR: %s\n", text);   /* l10n-ignore: the prefix schtasks prints */
    return 1;
}
/* /RU: the account whose task list the command works on. An administrator names another user's (the accounts service and the
 * kernel check the file again at every access); anyone may name themselves. Prints the error and returns 1, or 0. */
static int sched_resolve(struct terminal *t, const char *given, struct sched_owner *o)
{
    const struct term_users_host *u = users(t);
    const char *name = given;
    if (!strncmp(name, ".\\", 2)) name += 2;                  /* the local computer's account */
    if (!*name || strchr(name, '\\')) return sched_error(t, _("Only accounts of this computer are used: type the user name, or .\\user."));
    if (same(name, "SYSTEM")) return sched_error(t, _("Scheduled tasks run in the session of a user: SYSTEM is not a user account."));
    struct cpa_request *q = calloc(1, sizeof(*q)); struct cpa_view *v = calloc(1, sizeof(*v));
    if (!q || !v) { free(q); free(v); return sched_error(t, term_strerror(ENOMEM)); }
    int r = 0, e;
    q->action = CPA_READ;
    const struct cpa_record *rec = NULL;
    if ((e = account_call(t, q, v))) r = sched_error(t, e == -ENOSYS ? _("The account service is not available.") : term_strerror(-e));
    else if (!(rec = account_named(v, name))) { audit(t, "refused schtasks /RU %s: no such account", name); r = sched_error(t, _("No mapping between account names and security IDs was done.")); }   /* l10n-ignore */
    else if (rec->uid != v->self_uid && !v->self_admin) { audit(t, "refused schtasks /RU %s: not an administrator", rec->name); r = sched_error(t, _("Access is denied: the tasks of another user are managed by an administrator.")); }   /* l10n-ignore */
    else if (rec->uid != v->self_uid && !(u->schedule_load_user && u->schedule_save_user)) r = sched_error(t, _("Scheduled Tasks is not available."));
    if (!r) { o->other = rec->uid != v->self_uid; o->uid = rec->uid; snprintf(o->name, sizeof(o->name), "%s", rec->name); }
    free(q); free(v);
    return r;
}
/* Audit text for a command on another user's list. */
static const char *owner_note(const struct sched_owner *o, char *out, size_t cap)
{
    if (o->other) snprintf(out, cap, " for=%s", o->name); else out[0] = 0;   /* l10n-ignore */
    return out;
}
static int cmd_schtasks(struct terminal *t, int n, char **a)
{
    const struct term_users_host *u = users(t);
    int query = n == 1, create = 0, del = 0, run = 0, change = 0, force = 0, header = 1, verbose = 0, enable = -1, format = 0, kill = 0;
    const char *name = NULL, *program = NULL, *schedule = NULL, *start_time = NULL, *start_day = NULL, *days = NULL, *idle_text = NULL;
    const char *channel = NULL, *modifier = NULL, *months_text = NULL, *repeat_text = NULL, *end_time = NULL, *duration_text = NULL, *end_day = NULL, *run_as = NULL;
    for (int i = 1; i < n; i++) {
        const char *s = a[i]; int more = i + 1 < n;
        if (same(s, "/QUERY")) query = 1;
        else if (same(s, "/CREATE")) create = 1;
        else if (same(s, "/DELETE")) del = 1;
        else if (same(s, "/RUN")) run = 1;
        else if (same(s, "/CHANGE")) change = 1;
        else if (same(s, "/F")) force = 1;
        else if (same(s, "/NH")) header = 0;
        else if (same(s, "/V")) verbose = 1;
        else if (same(s, "/K")) kill = 1;
        else if (same(s, "/ENABLE")) enable = 1;
        else if (same(s, "/DISABLE")) enable = 0;
        else if (same(s, "/FO") && more) { i++; format = same(a[i], "TABLE") ? 0 : same(a[i], "LIST") ? 1 : same(a[i], "CSV") ? 2 : -1; if (format < 0) return sched_error(t, _("Invalid value for /FO option.")); }
        else if (same(s, "/TN") && more) name = a[++i];
        else if (same(s, "/TR") && more) program = a[++i];
        else if (same(s, "/SC") && more) schedule = a[++i];
        else if (same(s, "/ST") && more) start_time = a[++i];
        else if (same(s, "/SD") && more) start_day = a[++i];
        else if (same(s, "/ED") && more) end_day = a[++i];
        else if (same(s, "/I") && more) idle_text = a[++i];
        else if (same(s, "/D") && more) days = a[++i];
        else if (same(s, "/M") && more) months_text = a[++i];
        else if (same(s, "/MO") && more) modifier = a[++i];
        else if (same(s, "/RI") && more) repeat_text = a[++i];
        else if (same(s, "/ET") && more) end_time = a[++i];
        else if (same(s, "/DU") && more) duration_text = a[++i];
        else if (same(s, "/RU") && more) run_as = a[++i];
        else if (same(s, "/EC") && more) channel = a[++i];          /* only ONEVENT takes an event channel, and ONEVENT is refused */
        else if (same(s, "/RP") || same(s, "/S") || same(s, "/U") || same(s, "/P")) return sched_error(t, _("Scheduled tasks run on this computer in the session of the user whose task list holds them: no password or remote computer is used."));
        else return sched_error(t, _("Invalid argument/option."));
    }
    if (query + create + del + run + change != 1) return sched_error(t, _("Invalid syntax. Type \"SCHTASKS /?\" for usage."));
    if (!query && !name) return sched_error(t, _("Invalid syntax. Mandatory option '/TN' is missing."));
    if (channel && !create) return sched_error(t, _("Invalid argument/option."));
    if (idle_text && !create) return sched_error(t, _("The /I option is used with /SC ONIDLE."));
    if (run && run_as) return sched_error(t, _("The /RU option is not used with /RUN: a task starts in the session of its owner."));
    if (!sched_ready(u)) return sched_error(t, _("Scheduled Tasks is not available."));
    struct sched_owner owner = {0};
    if (run_as && sched_resolve(t, run_as, &owner)) return 1;
    char who[CPA_NAME + 8];
    owner_note(&owner, who, sizeof(who));
    struct st_store *s = calloc(1, sizeof(*s)); char *text = malloc(SS_TEXT);
    int r = 0, e;
    if (!s || !text) { free(s); free(text); return -ENOMEM; }
    if ((e = sched_load(t, &owner, s, text))) { if (owner.other) audit(t, "refused schtasks%s: result=%d", who, e); r = sched_error(t, e == -EACCES || e == -EPERM ? _("Access is denied.") : term_strerror(-e)); goto done; }   /* l10n-ignore */
    int64_t now = u->now_minutes(t->host.ctx);
    int index = name ? sched_find(s, name) : -1;
    if (query) {
        if (format == 1 && !header) { r = sched_error(t, _("/NH is valid only with the TABLE and CSV formats.")); goto done; }
        if (format == 0 && header) term_write(t, _("\nTaskName                                 Next Run Time          Status\n======================================== ====================== ===============\n"));
        if (format == 2 && header) term_write(t, verbose ? _("\"TaskName\",\"Next Run Time\",\"Status\",\"Last Run Time\",\"Last Result\",\"Task To Run\",\"Schedule Type\"\n") : _("\"TaskName\",\"Next Run Time\",\"Status\"\n"));
        for (unsigned i = 0; i < s->count; i++) {
            const struct st_task *k = &s->t[i]; char next[40], last[40], status[32], type[200];
            if (event_kind(k->kind)) snprintf(next, sizeof(next), "%s", kind_name(k->kind)); else minutes_text(k->enabled ? u->st_next(k, now) : -1, next, sizeof(next));
            minutes_text(k->last_run, last, sizeof(last)); task_status(k, status, sizeof(status)); schedule_type(k, type, sizeof(type));
            if (format == 0) {
                term_printf(t, "%-40.40s %-22s %s\n", k->name, next, status);
                if (verbose) term_printf(t, _("    Last Run Time: %s  Last Result: %d  Schedule: %s\n    Task To Run: %s\n"), last, k->last_run < 0 ? 0 : k->last_result == ST_RUNNING ? 0 : k->last_result, type, k->command);
            } else if (format == 2) {
                term_printf(t, "\"%s\",\"%s\",\"%s\"", k->name, next, status);
                if (verbose) term_printf(t, ",\"%s\",\"%d\",\"%s\",\"%s\"", last, k->last_run < 0 ? 0 : k->last_result, k->command, type);
                term_write(t, "\n");
            } else {
                term_printf(t, _("\nTaskName:      %s\nNext Run Time: %s\nStatus:        %s\n"), k->name, next, status);
                if (verbose) term_printf(t, _("Last Run Time: %s\nLast Result:   %d\nTask To Run:   %s\nSchedule Type: %s\n"), last, k->last_run < 0 ? 0 : k->last_result, k->command, type);
            }
        }
        if (!s->count) term_write(t, _("INFO: There are no scheduled tasks present in the system.\n"));
        if (owner.other) audit(t, "schtasks query%s", who);   /* l10n-ignore */
        goto done;
    }
    if (create) {
        if (!program || !schedule) { r = sched_error(t, _("Invalid syntax. Mandatory options '/TR' and '/SC' are needed.")); goto done; }
        struct st_task k; memset(&k, 0, sizeof(k));
        if (strlen(name) >= sizeof(k.name)) { r = sched_error(t, _("The task name has up to 31 characters.")); goto done; }
        snprintf(k.name, sizeof(k.name), "%s", name);
        if (task_command(t, program, k.command, sizeof(k.command))) { r = sched_error(t, _("Invalid value for /TR option.")); goto done; }
        int minutely = same(schedule, "MINUTE"), hourly = same(schedule, "HOURLY");
        if (channel && !same(schedule, "ONEVENT")) { r = sched_error(t, _("Invalid argument/option.")); goto done; }
        if (same(schedule, "ONEVENT")) { r = sched_error(t, _("ONEVENT is a Windows Vista event-log trigger and is not offered. Scheduled Tasks has the Windows 98 schedules MINUTE, HOURLY, DAILY, WEEKLY, MONTHLY, ONCE, ONSTART, ONLOGON and ONIDLE.")); goto done; }
        k.kind = same(schedule, "DAILY") || minutely || hourly ? ST_DAILY : same(schedule, "WEEKLY") ? ST_WEEKLY : same(schedule, "MONTHLY") ? ST_MONTHLY :
                 same(schedule, "ONCE") ? ST_ONCE : same(schedule, "ONSTART") ? ST_AT_START : same(schedule, "ONLOGON") ? ST_AT_LOGON :
                 same(schedule, "ONIDLE") ? ST_WHEN_IDLE : -1;
        if (k.kind < 0) { r = sched_error(t, _("Invalid value for /SC option. Use MINUTE, HOURLY, DAILY, WEEKLY, MONTHLY, ONCE, ONSTART, ONLOGON or ONIDLE.")); goto done; }
        if (k.kind == ST_WHEN_IDLE) {
            char *end = NULL; unsigned long v = idle_text ? strtoul(idle_text, &end, 10) : 0;
            if (!idle_text) { r = sched_error(t, _("Invalid syntax. Mandatory option '/I' is needed with /SC ONIDLE.")); goto done; }
            if (!*idle_text || *end || v < 1 || v > 999) { r = sched_error(t, _("Invalid value for /I option: a whole number of minutes from 1 to 999.")); goto done; }
            k.idle_trigger = (unsigned)v;
        } else if (idle_text) { r = sched_error(t, _("The /I option is used with /SC ONIDLE.")); goto done; }
        if (start_time && event_kind(k.kind)) { r = sched_error(t, _("The /ST option is used with /SC ONCE, DAILY, WEEKLY or MONTHLY.")); goto done; }
        if (event_kind(k.kind) && (modifier || months_text || repeat_text || end_time || duration_text || kill || end_day)) {
            r = sched_error(t, _("The /MO, /M, /RI, /ET, /DU, /K and /ED options are used with the calendar schedules, not with ONSTART, ONLOGON or ONIDLE.")); goto done;
        }
        int y, m, d; civil(now / 1440, &y, &m, &d);
        k.start = (struct st_date){y, m, d};
        k.minute_of_day = (unsigned)(now % 1440);
        if (start_time && parse_hhmm(start_time, &k.minute_of_day)) { r = sched_error(t, _("Invalid value for /ST option.")); goto done; }
        if (start_day && parse_day(start_day, &k.start)) { r = sched_error(t, _("Invalid value for /SD option.")); goto done; }
        if (event_kind(k.kind)) { if (!start_day) k.start = (struct st_date){1970, 1, 1}; k.minute_of_day = 0; }   /* /SD: the first day the trigger is in force */
        /* /MO: how often within the schedule type */
        unsigned v = 0;
        if (modifier) {
            if (minutely) { if (parse_number(modifier, 1, 1439, &v)) { r = sched_error(t, _("Invalid value for /MO option: MINUTE takes 1 to 1439 minutes.")); goto done; } k.repeat_minutes = v; }
            else if (hourly) { if (parse_number(modifier, 1, 23, &v)) { r = sched_error(t, _("Invalid value for /MO option: HOURLY takes 1 to 23 hours.")); goto done; } k.repeat_minutes = v * 60; }
            else if (k.kind == ST_DAILY) { if (parse_number(modifier, 1, 365, &k.interval)) { r = sched_error(t, _("Invalid value for /MO option: DAILY takes 1 to 365 days.")); goto done; } }
            else if (k.kind == ST_WEEKLY) { if (parse_number(modifier, 1, 52, &k.interval)) { r = sched_error(t, _("Invalid value for /MO option: WEEKLY takes 1 to 52 weeks.")); goto done; } }
            else if (k.kind == ST_MONTHLY) {
                static const char *const words[] = {"FIRST", "SECOND", "THIRD", "FOURTH", "LAST"};
                for (unsigned w = 0; w < 5; w++) if (same(modifier, words[w])) k.month_week = w + 1;
                if (same(modifier, "LASTDAY")) k.month_week = ST_LASTDAY;
                if (!k.month_week && parse_number(modifier, 1, 12, &k.interval)) { r = sched_error(t, _("Invalid value for /MO option: MONTHLY takes 1 to 12 months, FIRST, SECOND, THIRD, FOURTH, LAST or LASTDAY.")); goto done; }
            } else { r = sched_error(t, _("The /MO option is used with /SC MINUTE, HOURLY, DAILY, WEEKLY or MONTHLY.")); goto done; }
        } else if (minutely || hourly) k.repeat_minutes = hourly ? 60 : 1;
        if (months_text) {
            if (k.kind != ST_MONTHLY) { r = sched_error(t, _("The /M option is used with /SC MONTHLY.")); goto done; }
            if (parse_months(months_text, &k.month_mask)) { r = sched_error(t, _("Invalid value for /M option: JAN, FEB, MAR, APR, MAY, JUN, JUL, AUG, SEP, OCT, NOV, DEC or *.")); goto done; }
        }
        if (k.kind == ST_WEEKLY) {
            if (days) { if (parse_day_names(days, &k.weekday_mask)) { r = sched_error(t, _("Invalid value for /D option: MON,TUE,WED,THU,FRI,SAT,SUN or *.")); goto done; } }
            else { int64_t day = now / 1440; k.weekday_mask = 1u << (unsigned)((day % 7 + 11) % 7); }
        } else if (k.kind == ST_MONTHLY && k.month_week == ST_LASTDAY) {
            if (days) { r = sched_error(t, _("The /D option is not used with /MO LASTDAY.")); goto done; }
            if (!months_text) { r = sched_error(t, _("The /M option is needed with /MO LASTDAY: the months, or * for every month.")); goto done; }
        } else if (k.kind == ST_MONTHLY && k.month_week) {
            if (!days || parse_day_names(days, &k.weekday_mask) || strchr(days, ',') || !strcmp(days, "*")) {
                r = sched_error(t, _("Invalid value for /D option: one day, MON, TUE, WED, THU, FRI, SAT or SUN, with /MO FIRST, SECOND, THIRD, FOURTH or LAST.")); goto done;
            }
        } else if (k.kind == ST_MONTHLY) {
            k.day_of_month = 1;   /* schtasks: without /D the task runs on day 1 of the month */
            if (days && parse_number(days, 1, 31, &k.day_of_month)) { r = sched_error(t, _("Invalid value for /D option: a day of the month, 1 to 31.")); goto done; }
        } else if (days) { r = sched_error(t, _("The /D option is used with /SC WEEKLY or MONTHLY.")); goto done; }
        if (end_day) {
            if (k.kind == ST_ONCE) { r = sched_error(t, _("The /ED option is used with /SC MINUTE, HOURLY, DAILY, WEEKLY or MONTHLY.")); goto done; }
            if (parse_day(end_day, &k.end)) { r = sched_error(t, _("Invalid value for /ED option.")); goto done; }
        }
        if (!event_kind(k.kind)) {
            const char *bad = repeat_options(&k, minutely || hourly, repeat_text, end_time, duration_text, kill);
            if (bad) { r = sched_error(t, bad); goto done; }
        }
        k.series = minutely ? ST_SERIES_MINUTE : hourly ? ST_SERIES_HOURLY : ST_SERIES_NONE;
        k.created = now; k.last_run = -1;
        if (k.kind == ST_AT_START && u->boot_identity) (void)u->boot_identity(k.boot);   /* created in this boot: it runs at the next one */
        if (index >= 0) {
            if (!force) {
                char question[160]; snprintf(question, sizeof(question), _("WARNING: The task name \"%s\" already exists. Do you want to replace it (Y/N)? "), name);
                if (!confirm(t, question)) { term_printf(t, _("SUCCESS: The scheduled task \"%s\" was not replaced.\n"), name); goto done; }
            }
            u->st_remove(s, s->t[index].name);
        }
        e = u->st_add(s, &k);
        if (e == -EINVAL) { r = sched_error(t, _("The schedule is not valid.")); goto done; }
        if (!e) e = sched_save(t, &owner, s, text);
        audit(t, "schtasks create %s command=%s result=%d%s", name, k.command, e, who);   /* l10n-ignore */
        if (e == -ENOSPC) r = sched_error(t, _("The task list is full."));
        else if (e == -EACCES || e == -EPERM) r = sched_error(t, _("Access is denied."));
        else if (e) r = sched_error(t, term_strerror(-e));
        else term_printf(t, _("SUCCESS: The scheduled task \"%s\" has successfully been created.\n"), name);
        goto done;
    }
    if (index < 0) { audit(t, "refused schtasks %s: no such task%s", name, who); r = sched_error(t, _("The system cannot find the file specified.")); goto done; }   /* l10n-ignore */
    char shown[32]; snprintf(shown, sizeof(shown), "%s", s->t[index].name);
    if (del) {
        if (!force) {
            char question[160]; snprintf(question, sizeof(question), _("WARNING: Are you sure you want to remove the task \"%s\" (Y/N)? "), shown);
            if (!confirm(t, question)) { term_printf(t, _("SUCCESS: The scheduled task \"%s\" was not deleted.\n"), shown); goto done; }
        }
        e = u->st_remove(s, shown);
        if (!e) e = sched_save(t, &owner, s, text);
        audit(t, "schtasks delete %s result=%d%s", shown, e, who);   /* l10n-ignore */
        if (e == -EACCES || e == -EPERM) r = sched_error(t, _("Access is denied."));
        else if (e) r = sched_error(t, term_strerror(-e)); else term_printf(t, _("SUCCESS: The scheduled task \"%s\" was successfully deleted.\n"), shown);
        goto done;
    }
    if (run) {
        /* Started now as the scheduler starts it: through the desktop's
         * launcher (START), so the task opens in the console session. */
        char command[ST_COMMAND]; snprintf(command, sizeof(command), "%s", s->t[index].command);
        char *space = strchr(command, ' '); const char *argument = NULL;
        if (space) { *space = 0; argument = space + 1; }
        const char *program_name = !strncmp(command, "/Programs/", 10) ? command + 10 : command;
        char path[FM_PATH];
        if (argument && *argument && (term_path(t, argument, path) || !path[0])) argument = NULL;
        e = t->host.launch ? t->host.launch(t->host.ctx, program_name, argument && *argument ? path : NULL) : -ENOSYS;
        audit(t, "schtasks run %s result=%d", shown, e);   /* l10n-ignore */
        if (e) r = sched_error(t, term_strerror(-e)); else term_printf(t, _("SUCCESS: Attempted to run the scheduled task \"%s\".\n"), shown);
        goto done;
    }
    /* /CHANGE */
    if (enable < 0 && !program && !start_time && !start_day && !end_day && !repeat_text && !end_time && !duration_text && !kill)
        { r = sched_error(t, _("Invalid syntax. Specify at least one of /TR, /ST, /SD, /ED, /RI, /ET, /DU, /K, /ENABLE or /DISABLE.")); goto done; }
    struct st_task k = s->t[index];
    if (start_time && event_kind(k.kind)) { r = sched_error(t, _("The /ST option is used with /SC ONCE, DAILY, WEEKLY or MONTHLY.")); goto done; }
    if (event_kind(k.kind) && (end_day || repeat_text || end_time || duration_text || kill)) {
        r = sched_error(t, _("The /MO, /M, /RI, /ET, /DU, /K and /ED options are used with the calendar schedules, not with ONSTART, ONLOGON or ONIDLE.")); goto done;
    }
    if (program && task_command(t, program, k.command, sizeof(k.command))) { r = sched_error(t, _("Invalid value for /TR option.")); goto done; }
    if (start_time && parse_hhmm(start_time, &k.minute_of_day)) { r = sched_error(t, _("Invalid value for /ST option.")); goto done; }
    if (start_day && parse_day(start_day, &k.start)) { r = sched_error(t, _("Invalid value for /SD option.")); goto done; }
    if (end_day && parse_day(end_day, &k.end)) { r = sched_error(t, _("Invalid value for /ED option.")); goto done; }
    if (!event_kind(k.kind)) {
        const char *bad = repeat_options(&k, 0, repeat_text, end_time, duration_text, kill);
        if (bad) { r = sched_error(t, bad); goto done; }
    }
    if (enable >= 0) k.enabled = enable;
    struct st_store *copy = malloc(sizeof(*copy));
    if (!copy) { r = -ENOMEM; goto done; }
    *copy = *s;
    u->st_remove(copy, shown);
    int64_t last = k.last_run; int keep = k.enabled, result = k.last_result;
    e = u->st_add(copy, &k);
    if (!e) { copy->t[copy->count - 1].enabled = keep; copy->t[copy->count - 1].last_run = last; copy->t[copy->count - 1].last_result = result; e = sched_save(t, &owner, copy, text); }
    free(copy);
    audit(t, "schtasks change %s enabled=%d result=%d%s", shown, keep, e, who);   /* l10n-ignore */
    if (e == -EINVAL) r = sched_error(t, _("The task's new schedule is not valid."));
    else if (e == -EACCES || e == -EPERM) r = sched_error(t, _("Access is denied."));
    else if (e) r = sched_error(t, term_strerror(-e));
    else term_printf(t, _("SUCCESS: The parameters of scheduled task \"%s\" have been changed.\n"), shown);
done:
    free(s); free(text);
    return r;
}

int term_admin_users(struct terminal *t, int n, char **a, int *result)
{
    const char *c = a[0];
    if (same(c, "NET") && n >= 2) {
        if (same(a[1], "USER") || same(a[1], "USERS")) *result = net_user(t, n, a);
        else if (same(a[1], "LOCALGROUP")) *result = net_localgroup(t, n, a);
        else if (same(a[1], "SHARE")) *result = net_share(t, n, a);
        else if (same(a[1], "CONFIG")) *result = net_config(t, n, a);
        else return 0;
    }
    else if (same(c, "PROGRAMS")) *result = cmd_programs(t, n, a);
    else if (same(c, "SETUP")) *result = cmd_setup(t, n, a);
    else if (same(c, "SC")) *result = cmd_sc(t, n, a);
    else if (same(c, "SCHTASKS")) *result = cmd_schtasks(t, n, a);
    else return 0;
    read_done(t);
    return 1;
}
