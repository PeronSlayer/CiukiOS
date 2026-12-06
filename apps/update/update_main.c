/* fx-ota: /WINDOWS/COMMAND/ciuki-update, the CiukiOS Update command (administrators;
 * docs/design/ciukios-update.md 7). Plain argv program for a shell, the SSH
 * session's `ciuki-update <package>` and scripts/ciuki_deploy.py; records go
 * to the console (the kernel copies them to the serial line and the boot log
 * as "[console] ciuki-update ..."). Exit status 0 on success, 1 on a refused
 * or failed action, 2 on usage.
 *   ciuki-update [status]
 *   ciuki-update stage <package.cup>                (also: ciuki-update <package.cup>)
 *   ciuki-update confirm | cancel | rollback | retry
 *   ciuki-update trial on [key=value ...] | trial off
 * The restart that applies a staged package is the caller's: the desktop's
 * Restart, or the SSH session's reboot command (call 73 is the desktop's
 * alone, ciuki/power.h). SPDX-License-Identifier: MIT */
#include <ciuki/abi.h>
#include "l10n.h"
#include <ciuki/recovery.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../../src/kernel/include/ciuki/system_settings.h"
#include "../../sdk/private/machine_folders.h" /* fx-folderids */
#include "../desktop/console_bridge.h"
#include "../desktop/animation_trace.h"
#include "../logon/logon_proto.h"
#include "../logon/sys_ciuki.h"

static int desktop_trace(int argc, char **argv)
{
    if (argc!=1 || strncmp(argv[0],"trace=",6)) return 2;
    const char *s=argv[0]+6;
    unsigned n=0;
    if (!*s) return 2;
    for (;*s;s++) {
        if (*s<'0' || *s>'9' || n>DESK_TRACE_MAX_ANIMATIONS/10u) return 2;
        n=n*10u+(unsigned)(*s-'0');
        if (n>DESK_TRACE_MAX_ANIMATIONS) return 2;
    }
    struct desk_bridge_request q={.magic=DESK_BRIDGE_MAGIC,.version=DESK_BRIDGE_VERSION,
        .op=DESK_BRIDGE_ANIMATION_TRACE,.serial=1,.values={n}};
    struct desk_bridge_reply r={0};
    struct lgn_client link;
    lgn_client_init(&link,&lgn_client_ciuki,CIUKI_SECURITY_SERVICE_DESKTOP,CIUKI_SECURITY_ROLE_DESKTOP);
    size_t used=0; int status=0;
    int e=lgn_client_call(&link,q.op,0,&q,sizeof(q),&r,sizeof(r),&used,&status,DESK_BRIDGE_TIMEOUT_MS);
    lgn_client_close(&link);
    if (!e) e=status;
    if (!e && (used!=sizeof(r) || r.magic!=q.magic || r.version!=q.version || r.op!=q.op || r.serial!=q.serial)) e=-EIO;
    if (!e) e=r.result;
    printf("desktop trace=%u result=%d\n",n,e); /* l10n-ignore: machine-readable CLI record */
    return e ? 1 : 0;
}

static const char *state_name(uint32_t s)
{
    return s == CIUKI_UPDATE_STATE_ARMED ? "armed" : s == CIUKI_UPDATE_STATE_FALLBACK ? "fallback" : "none";
}
static void show(const struct ciuki_update_job *j)
{
    printf("identity=%s\nbase=%s\nstate=%s\nfails=%u limit=%u generation=%u\n", j->identity, j->base, state_name(j->state), /* l10n-ignore */
           j->fails, j->limit, j->generation);
    printf("pending=%u target=%s version=%s files=%u\n", (j->flags & CIUKI_UPDATE_FLAG_PENDING) ? 1u : 0u,
           j->target[0] ? j->target : "-", j->pending_version[0] ? j->pending_version : "-", j->pending_files);
    printf("rollback_set=%u trial=%u held=%u\n", (j->flags & CIUKI_UPDATE_FLAG_ROLLBACK_SET) ? 1u : 0u,
           (j->flags & CIUKI_UPDATE_FLAG_TRIAL) ? 1u : 0u, (j->flags & CIUKI_UPDATE_FLAG_HELD) ? 1u : 0u);
    printf("phase=%u progress=%u restart_required=%u\n",j->phase,j->progress,(j->flags & CIUKI_UPDATE_FLAG_RESTART) ? 1u : 0u);
    if(j->in_use[0])printf("in_use=%s\n",j->in_use);
    if (j->reason[0]) printf("reason=%s\n", j->reason);
}
static int run(uint32_t action, const char *path)
{
    struct ciuki_update_job j;
    memset(&j, 0, sizeof(j));
    j.action = action;
    if (path) {
        if (strlen(path) >= sizeof(j.path)) { fprintf(stderr, _("ciuki-update: path too long\n")); return 2; }
        memcpy(j.path, path, strlen(path) + 1);
    }
    int r = ciuki_update(&j);
    int saved = errno;
    show(&j);
    if (r) {
        printf("disposition=refused\n");
        printf("result=%d error=%s\n", -saved, saved == EPERM ? _("EPERM (administrators only)") : saved == EILSEQ ? _("EILSEQ (signature or hash)") :
               saved == ESTALE ? _("ESTALE (built for another installed version)") : saved == EBUSY ? _("EBUSY (confirm or roll back first)") :
               saved == ENOENT ? "ENOENT" : saved == ENOSPC ? "ENOSPC" : strerror(saved));
        return 1;
    }
    if(action==CIUKI_UPDATE_STAGE || action==CIUKI_UPDATE_RETRY)
        printf("disposition=%s\n",j.flags & CIUKI_UPDATE_FLAG_LIVE ? "applied-live" :
               j.flags & CIUKI_UPDATE_FLAG_PENDING ? "waiting-user" : "refused");
    printf("result=0\n");
    return 0;
}
/* fx-ota-rt: trial.cfg is shared with the SSH lane (design 6.1): its `ssh`
 * line decides whether PID 1 starts the SSH service at the next boot. The
 * rewrite below replaces the whole file, so the line is carried over: an
 * explicit ssh=0/1 argument wins, then the current file's value, then "1"
 * when this runs inside an SSH session (CIUKI_SSH_USER, set by the service),
 * so `ciuki-update trial on|off` over SSH never locks the lead out. */
static const char *ssh_value(int argc, char **argv)
{
    for (int i = 1; i < argc; i++)
        if (!strncmp(argv[i], "ssh=", 4)) return argv[i] + 4;
    static char current[2];
    char spelled[96]; /* fx-folderids: this session's SETTINGS folder */
    FILE *f = fopen(ciuki_settings_path("/System/Settings/trial.cfg", spelled, sizeof(spelled)), "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            size_t n = strcspn(line, "\r\n");
            line[n] = 0;
            if (n == 5 && !strncmp(line, "ssh=", 4) && (line[4] == '0' || line[4] == '1')) { current[0] = line[4]; current[1] = 0; }
        }
        fclose(f);
        if (current[0]) return current;
    }
    return getenv("CIUKI_SSH_USER") ? "1" : 0;
}
static int trial(int argc, char **argv)
{
    if (argc < 1) return 2;
    char text[1024];
    const char *ssh = ssh_value(argc, argv);
    if (!strcmp(argv[0], "off")) snprintf(text, sizeof(text), "trial=0\n");
    else if (!strcmp(argv[0], "on")) {
        /* Defaults of the trial configuration; a key=value argument replaces its line. */
        const char *keys[] = { "trial", "update_fallback_boots", "update_confirm", "fatal_restart_seconds", "boot_watchdog_seconds" };
        const char *values[] = { "1", "2", "manual", "10", "300" };
        size_t n = 0;
        for (unsigned k = 0; k < 5; k++) {
            const char *v = values[k];
            for (int i = 1; i < argc; i++) {
                size_t kl = strlen(keys[k]);
                if (!strncmp(argv[i], keys[k], kl) && argv[i][kl] == '=') v = argv[i] + kl + 1;
            }
            n += (size_t)snprintf(text + n, sizeof(text) - n, "%s=%s\n", keys[k], v);
        }
        for (int i = 1; i < argc; i++) {
            bool known = !strncmp(argv[i], "ssh=", 4); /* written once below */
            for (unsigned k = 0; k < 5; k++) { size_t kl = strlen(keys[k]); if (!strncmp(argv[i], keys[k], kl) && argv[i][kl] == '=') known = true; }
            if (!known && strchr(argv[i], '=')) n += (size_t)snprintf(text + n, sizeof(text) - n, "%s\n", argv[i]);
        }
    } else return 2;
    if (ssh) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof(text) - n, "ssh=%s\n", ssh);
    }
    if (ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_TRIAL, text, strlen(text))) {
        printf("trial=refused error=%d\n", errno);
        return 1;
    }
    printf("trial=written\n%s", text);
    return 0;
}
/* fx-agpport: `ciuki-update display3d [agp=auto|0|1] [present_overlap=0|1]`
 * rewrites C:\SYSTEM\SETTINGS\display3d.cfg through the SYSTEM setting
 * service (administrators, as `trial`); a key not given keeps its current
 * value (AGP default auto, overlap 0). Read at the next boot.
 * fx-q3cpu round 6: [shadow=auto|0|1], X.Org's Option "ShadowStatus" for the
 * Savage shadow status page (default auto, which is not written, so the file
 * stays valid for kernels that predate the key; system_settings.h).
 * fx-i740 round 5: [agp_rate=auto|1x], Intel's Force1XRate (default auto,
 * not written either).
 * fx-hlshell round 2: [panel=expand|center], the flat-panel choice for a
 * full-screen mode smaller than the panel (the S3 driver's Center/Expand;
 * default expand, not written). A key this command does not set keeps the
 * file's value: before, a rewrite dropped panel=center. */
static int display3d(int argc, char **argv)
{
    const char *values[2] = { "auto", "0" };
    static const char *const keys[] = { "agp", "present_overlap" };
    static const char *const shadows[] = { "auto", "0", "1" };
    const char *shadow = shadows[0];
    unsigned capture=0;
    static const char *const rates[] = { "auto", "1x" };
    const char *rate = rates[0];
    static const char *const panels[] = { "expand", "center" };
    const char *panel = panels[0];
    char spelled[96]; /* fx-folderids */
    FILE *f = fopen(ciuki_settings_path("/System/Settings/display3d.cfg", spelled, sizeof(spelled)), "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            size_t n = strcspn(line, "\r\n"); line[n] = 0;
            for (unsigned k = 0; k < 2; k++) {
                size_t kl = strlen(keys[k]);
                if (n == kl + 2 && !strncmp(line, keys[k], kl) && line[kl] == '=' && (line[kl + 1] == '0' || line[kl + 1] == '1'))
                    values[k] = line[kl + 1] == '1' ? "1" : "0";
            }
            if (!strncmp(line,"capture=",8) && !system_capture_value(line+8,n-8,&capture)) capture=0;
            if (!strcmp(line, "agp=auto")) values[0] = "auto";
            for (unsigned i = 0; i < 3; i++)
                if (!strncmp(line, "shadow=", 7) && !strcmp(line + 7, shadows[i])) shadow = shadows[i];
            for (unsigned i = 0; i < 2; i++)
                if (!strncmp(line, "agp_rate=", 9) && !strcmp(line + 9, rates[i])) rate = rates[i];
            for (unsigned i = 0; i < 2; i++)
                if (!strncmp(line, "panel=", 6) && !strcmp(line + 6, panels[i])) panel = panels[i];
        }
        fclose(f);
    }
    for (int i = 0; i < argc; i++) {
        bool known = false;
        for (unsigned k = 0; k < 2; k++) {
            size_t kl = strlen(keys[k]);
            if (!strncmp(argv[i], keys[k], kl) && argv[i][kl] == '=' && (argv[i][kl + 1] == '0' || argv[i][kl + 1] == '1') && !argv[i][kl + 2]) {
                values[k] = argv[i][kl + 1] == '1' ? "1" : "0"; known = true;
            }
        }
        if (!strcmp(argv[i], "agp=auto")) { values[0] = "auto"; known = true; }
        for (unsigned v = 0; v < 3; v++)
            if (!strncmp(argv[i], "shadow=", 7) && !strcmp(argv[i] + 7, shadows[v])) { shadow = shadows[v]; known = true; }
        if (!strncmp(argv[i],"capture=",8)) {
            if (!system_capture_value(argv[i]+8,strlen(argv[i]+8),&capture)) return 2;
            known=true;
        }
        for (unsigned v = 0; v < 2; v++)
            if (!strncmp(argv[i], "agp_rate=", 9) && !strcmp(argv[i] + 9, rates[v])) { rate = rates[v]; known = true; }
        for (unsigned v = 0; v < 2; v++)
            if (!strncmp(argv[i], "panel=", 6) && !strcmp(argv[i] + 6, panels[v])) { panel = panels[v]; known = true; }
        if (!known) return 2;
    }
    bool explicit_shadow = strcmp(shadow, shadows[0]) != 0, explicit_rate = strcmp(rate, rates[0]) != 0;
    bool explicit_panel = strcmp(panel, panels[0]) != 0;
    char text[128];
    snprintf(text, sizeof(text), "agp=%s\npresent_overlap=%s\n%s%s%s%s%s%s%s%s%s", values[0], values[1],
             explicit_shadow ? "shadow=" : "", explicit_shadow ? shadow : "", explicit_shadow ? "\n" : "",
             explicit_rate ? "agp_rate=" : "", explicit_rate ? rate : "", explicit_rate ? "\n" : "",
             explicit_panel ? "panel=" : "", explicit_panel ? panel : "", explicit_panel ? "\n" : "");
    if (capture) {
        size_t used=strlen(text);
        snprintf(text+used,sizeof(text)-used,"capture=%u\n",capture);
    }
    if (ciuki_system_setting_set(CIUKI_SYSTEM_SETTING_DISPLAY3D, text, strlen(text))) {
        printf("display3d=refused error=%d\n", errno);
        return 1;
    }
    printf("display3d=written (next boot)\nagp=%s\npresent_overlap=%s\nshadow=%s\nagp_rate=%s\npanel=%s\n", values[0], values[1], shadow, rate, panel); /* l10n-ignore: machine-readable CLI record */
    printf("capture=%u\n",capture); /* l10n-ignore: machine-readable CLI record */
    return 0;
}
int main(int argc, char **argv)
{
    if (argc == 1 || (argc == 2 && !strcmp(argv[1], "status"))) return run(CIUKI_UPDATE_STATUS, 0);
    if (argc == 2 && !strcmp(argv[1], "retry")) return run(CIUKI_UPDATE_RETRY,0);
    if (argc == 2 && !strcmp(argv[1], "confirm")) return run(CIUKI_UPDATE_CONFIRM, 0);
    if (argc == 2 && !strcmp(argv[1], "cancel")) return run(CIUKI_UPDATE_CANCEL, 0);
    if (argc == 2 && !strcmp(argv[1], "rollback")) return run(CIUKI_UPDATE_ROLLBACK, 0);
    if (argc >= 3 && !strcmp(argv[1], "trial")) return trial(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "display3d")) return display3d(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "desktop")) return desktop_trace(argc - 2, argv + 2);
    const char *package = argc == 3 && !strcmp(argv[1], "stage") ? argv[2] : argc == 2 && argv[1][0] == '/' ? argv[1] : 0;
    if (package) return run(CIUKI_UPDATE_STAGE, package);
    fprintf(stderr, _("usage: ciuki-update [status] | stage <package.cup> | confirm | cancel | rollback | retry | trial on [key=value ...] | trial off\n"));
    fprintf(stderr,"       ciuki-update desktop trace=0..256\n"); /* l10n-ignore: diagnostic command syntax */
    return 2;
}
