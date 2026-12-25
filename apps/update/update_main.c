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
 *   ciuki-update check | download | install          (fx-updatedist: the feed, 14.6)
 *   ciuki-update config [automatic=download|notify|off] [feed=<url>] [channel=<name>]   (14.7)
 *   ciuki-update repair [channel=<name>] [sequence=<n>] [confirm=<n>]   (rounds 3-5: the record of accepted feeds, administrators)
 *   ciuki-update reset [channel=<name>] sequence=<n> [confirm=<n>]   (round 6: a channel's floor set exactly, administrators)
 *   ciuki-update trust list | add <root.cer> | remove <sha256>   (round 3: the machine trust store)
 * check/download print key=value records (result=up-to-date|found|other-version
 * or the failure word of ota_status_word); install stages the downloaded
 * package (administrators) and reports the disposition as stage does.
 * Round 2: install names the package it installs: the record the accepted
 * feed (C:\SYSTEM\UPDATE\FEED.TXT) offers to this computer, read now, or the
 * one a new check finds; the kernel stages the download only if it is that
 * package and the feed still offers it (op UPDATE_CACHE STAGE). Before a
 * download and before installing, drive C: must have the feed's free_space
 * (result=no-space needed_mb=<MB, Windows units>).
 * Round 3: install without the network reads the stored feed as the online
 * path reads a fetched one (channel, expiry against the clock: stored_feed=
 * expired|clock|bad-feed, then the online path); `repair` gives a channel
 * of C:\SYSTEM\UPDATE\FEEDSEQ.TXT whose row is damaged its floor again
 * (op UPDATE_CACHE REPAIR; result=record from check/download/install says
 * when; round 4: sequence= when the kernel cannot recover it, the
 * sequence= line of ciuki-update check); `trust` manages the machine trust store that CiukiOS Update and
 * Automatic Updates use (C:\SYSTEM\SETTINGS\Trusted Roots, the Windows XP
 * Local Computer store: administrators write it, every session reads it;
 * never a user's personal roots).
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
#include "../../sdk/private/windows_path.h" /* fx-f9update round 2: E:\PKG.CUP */
#include "../desktop/console_bridge.h"
#include "../desktop/animation_trace.h"
#include "../logon/logon_proto.h"
#include "../logon/sys_ciuki.h"
#include "ota_native.h"
#include "../../sdk/netsurf/port/trust_store.h"   /* round 3: the machine trust store */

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
/* ---- fx-updatedist: the feed from the command line (SSH, scripts) ---- */
static void record(const struct ota_check *c)
{
    const struct update_feed_record *r = &c->record;
    printf("version=%s\nsize=%u\nsha256=%s\nrestart=%s\npackage=%s\n", r->version, r->size, r->sha256, /* l10n-ignore: machine-readable CLI record */
           r->restart ? "restart" : "live", ota_package_name(r));
}
/* Bytes as whole MB (1 MB = 1,048,576 bytes, as Windows counts), rounded up. */
static unsigned long long megabytes(uint64_t bytes) { return (unsigned long long)((bytes + 1048575u) / 1048576u); }
/* Round 2: install the downloaded package of this record (ota_install). */
static int install_record(const struct ota_io *io, const struct update_config *cfg, const struct update_feed_record *r)
{
    struct ciuki_update_cache cache; uint64_t needed = 0;
    enum ota_status s = ota_install(io, cfg, r, &cache, &needed);
    if (s) {
        if (s == OTA_NO_SPACE) printf("needed_mb=%llu\n", megabytes(needed)); /* l10n-ignore: machine-readable CLI record */
        if (cache.reason[0]) printf("reason=%s\n", cache.reason); /* l10n-ignore: machine-readable CLI record */
        printf("disposition=refused\nresult=%s error=%d\n", ota_status_word(s), cache.error); /* l10n-ignore: machine-readable CLI record */
        return 1;
    }
    struct ciuki_update_job j;
    if (ota_native_status(&j)) { printf("result=system error=%d\n", -errno); return 1; } /* l10n-ignore: machine-readable CLI record */
    show(&j);
    printf("disposition=%s\nresult=0\n", j.flags & CIUKI_UPDATE_FLAG_LIVE ? "applied-live" : /* l10n-ignore: machine-readable CLI record */
           j.flags & CIUKI_UPDATE_FLAG_PENDING ? "waiting-user" : "refused");
    return 0;
}
/* The record of the accepted feed for this computer, when its package is
 * downloaded completely: installed without the network (an SSH session has
 * none, 13.2b). Round 3 (finding 7): the stored feed is the configured
 * channel's and has not expired at this computer's date, as the online path
 * requires of a fetched feed; otherwise stored_feed=<status> and the online
 * path decides. */
static bool offered_download(const struct ota_io *io, const struct update_config *cfg, const struct ota_local *local, struct ota_check *out)
{
    char *text = malloc(UPDATE_FEED_MAX + 1); size_t n = 0; bool ok = false;
    if (text && !ota_native_last_feed(text, UPDATE_FEED_MAX + 1, &n, NULL) && n <= UPDATE_FEED_MAX) {
        char reason[96];
        enum ota_status s = ota_stored_feed(text, n, cfg->channel, io->utc ? io->utc(io->ctx) : -1, NULL, reason);
        if (s) printf("stored_feed=%s\nstored_reason=%s\n", ota_status_word(s), reason); /* l10n-ignore: machine-readable CLI record */
        else if (ota_match(text, n, local, out) == OTA_FOUND) {
            struct ciuki_update_cache cache;
            ok = ota_cached(io, cfg, &out->record, &cache);
        }
    }
    free(text);
    return ok;
}
static int feed_command(const char *what)
{
    struct update_config cfg; ota_native_config(&cfg);
    struct ota_local local;
    int e = ota_native_local(&local);
    if (e) { printf("result=system error=%d\n", e); return 1; } /* l10n-ignore: machine-readable CLI record */
    struct ota_native *native = ota_native_open(NULL, NULL, NULL);
    struct ota_check *check = calloc(1, sizeof(*check));
    if (!native || !check) { ota_native_close(native); free(check); return 1; }
    const struct ota_io *io = ota_native_io(native);
    if (!strcmp(what, "install") && offered_download(io, &cfg, &local, check)) {
        record(check);
        int status = install_record(io, &cfg, &check->record);
        ota_native_close(native); free(check);
        return status;
    }
    memset(check, 0, sizeof(*check));
    enum ota_status s = ota_check(io, &cfg, &local, check);
    printf("channel=%s\nidentity=%s\nsequence=%u\nexpires=%s\n", cfg.channel, local.identity, check->header.sequence, /* l10n-ignore: machine-readable CLI record */
           check->header.expires[0] ? check->header.expires : "-");
    int status = 0;
    if (s == OTA_FOUND) {
        record(check);
        struct ciuki_update_cache cache;
        bool ready = ota_cached(io, &cfg, &check->record, &cache);
        printf("downloaded=%u held=%u\n", ready ? 1u : 0u, cache.held); /* l10n-ignore: machine-readable CLI record */
        if (strcmp(what, "check")) {
            char reason[96] = "";
            enum ota_status d = ready ? OTA_OK : ota_download(io, &cfg, &check->record, &cache, reason);
            printf("download=%s held=%u\n", ota_status_word(d), cache.held); /* l10n-ignore: machine-readable CLI record */
            if (d == OTA_NO_SPACE) printf("needed_mb=%llu\n", megabytes(ota_space_needed(&check->record, cache.held))); /* l10n-ignore: machine-readable CLI record */
            if (reason[0]) printf("reason=%s\n", reason); /* l10n-ignore: machine-readable CLI record */
            if (d) status = 1;
            else if (!strcmp(what, "install")) {
                status = install_record(io, &cfg, &check->record);
                ota_native_close(native); free(check);
                return status;
            }
        }
    } else if (s == OTA_OTHER_VERSION) {
        printf("installed_version=%s\nlatest=%s\nneeds=%s\n", local.version[0] ? local.version : "-", check->latest, check->needs); /* l10n-ignore: machine-readable CLI record */
        status = 1;
    } else if (s != OTA_UP_TO_DATE) status = 1;
    if (check->reason[0]) printf("reason=%s\n", check->reason); /* l10n-ignore: machine-readable CLI record */
    printf("result=%s\n", ota_status_word(s)); /* l10n-ignore: machine-readable CLI record */
    ota_native_close(native); free(check);
    return status;
}
/* Rounds 3-5: ciuki-update repair [channel=<name>] [sequence=<n>]
 * (administrators). The kernel gives the channel (default: the configured
 * one) whose row of the record of accepted feeds is damaged a row (op
 * UPDATE_CACHE REPAIR) at the highest of its readable sequence, the one it
 * saw in this boot and (round 5) the stored FEED.TXT when that is the
 * channel's authentic feed. Round 5: sequence= is used only when none of
 * these is known (the kernel never raises a known floor with it); with none
 * known and none given it refuses and the administrator gives sequence=
 * (the sequence= line ciuki-update check prints for the published feed: the
 * same sequence is accepted again, an older one stays refused). Before
 * anything is written the command prints what the kernel recovers (INFO):
 * floor=<n>|unknown, record=damaged|sound, and given=<n> used=no when a
 * sequence= will not be used. A channel whose record is not damaged is left
 * as it is (repair=done with that reason). */
static int repair_cache(void *ctx, struct ciuki_update_cache *job, const void *data)
{
    (void)ctx; (void)data;
    return ciuki_update_cache(job) ? -errno : 0;
}
static const char *repair_error(int saved)
{
    return saved == EPERM ? _("EPERM (administrators only)") : saved == EBUSY ? _("EBUSY (try again later)") : strerror(saved);
}
/* Round 6 (finding 2): a sequence the kernel will take as the floor is typed
 * twice: confirm=<n> on the command line, or, at a terminal, typed again at
 * the prompt. 0 when both agree; otherwise the command's exit status. */
static int confirm_sequence(const char *what, uint32_t n, const char *confirm)
{
    char line[32];
    if (!confirm) {
        if (!isatty(0)) {
            printf("%s=refused\nconfirm=needed\nresult=1\n", what); /* l10n-ignore: machine-readable CLI record */
            fprintf(stderr, _("ciuki-update: give the sequence again as confirm=<n>\n"));
            return 1;
        }
        fprintf(stderr, _("Type the sequence number again to confirm: "));
        fflush(stderr);
        if (!fgets(line, sizeof(line), stdin)) line[0] = 0;
        confirm = line;
    }
    if (ota_confirm_number(confirm, n)) return 0;
    printf("%s=refused\nconfirm=mismatch\nresult=1\n", what); /* l10n-ignore: machine-readable CLI record */
    fprintf(stderr, _("ciuki-update: the two numbers differ; nothing was changed\n"));
    return 1;
}
/* repair and reset share their arguments: channel=, sequence=, confirm=. */
static int floor_arguments(int argc, char **argv, struct ciuki_update_cache *job, const char **confirm)
{
    struct update_config cfg; ota_native_config(&cfg);
    snprintf(job->channel, sizeof(job->channel), "%s", cfg.channel);
    *confirm = 0;
    for (int i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (!strncmp(a, "channel=", 8) && a[8] && strlen(a + 8) < sizeof(job->channel)) snprintf(job->channel, sizeof(job->channel), "%s", a + 8);
        else if (!strncmp(a, "sequence=", 9) && ota_sequence_text(a + 9, strlen(a + 9), &job->sequence)) {}
        else if (!strncmp(a, "confirm=", 8) && ota_sequence_text(a + 8, strlen(a + 8), NULL)) *confirm = a + 8;
        else { printf("result=invalid argument=%d\n", i + 1); return 2; } /* l10n-ignore: machine-readable CLI record */
    }
    return 0;
}
static int repair_command(int argc, char **argv)
{
    struct ciuki_update_cache job; memset(&job, 0, sizeof(job));
    const char *confirm;
    int bad = floor_arguments(argc, argv, &job, &confirm);
    if (bad) return bad;
    job.action = CIUKI_UPDATE_CACHE_REPAIR;
    char channel[sizeof(job.channel)]; memcpy(channel, job.channel, sizeof(channel));
    /* Round 5: the recovered floor, before the repair writes anything (ota_repair_preview). */
    const struct ota_io io = { .cache = repair_cache };
    char preview[96];
    if (ota_repair_preview(&io, job.channel, job.sequence, preview, sizeof(preview))) fputs(preview, stdout);
    /* Round 6: with the floor unknown the kernel takes sequence= as it is: typed twice; round 7 (finding 9): also
     * when INFO fails, since the floor may be unknown then (ota_repair_confirm_needed). */
    if (ota_repair_confirm_needed(&io, job.channel, job.sequence)) {
        int c = confirm_sequence("repair", job.sequence, confirm);
        if (c) return c;
    }
    int r = ciuki_update_cache(&job), saved = errno;
    if (job.reason[0]) printf("reason=%s\n", job.reason); /* l10n-ignore: machine-readable CLI record */
    if (r) {
        printf("repair=refused\nchannel=%s\nresult=%d error=%s\n", channel, -saved, repair_error(saved)); /* l10n-ignore: machine-readable CLI record */
        return 1;
    }
    printf("repair=done\nchannel=%s\nsequence=%u\nresult=0\n", channel, job.sequence); /* l10n-ignore: machine-readable CLI record */
    return 0;
}
/* Round 6 (finding 2): ciuki-update reset [channel=<name>] sequence=<n>
 * [confirm=<n>] (administrators). The kernel sets the channel's floor to
 * exactly n (op UPDATE_CACHE RESET): a floor-only row and the boot memory,
 * lower or higher than before, and removes the stored FEED.TXT when it is
 * the channel's feed above n; it may be run again. The command prints the
 * floor, the record and the change first (ota_reset_preview), and the
 * number is always typed twice: lowering a floor lets an older signed feed
 * be accepted again. Use the sequence= line ciuki-update check prints for
 * the published feed. */
static int reset_command(int argc, char **argv)
{
    struct ciuki_update_cache job; memset(&job, 0, sizeof(job));
    const char *confirm;
    int bad = floor_arguments(argc, argv, &job, &confirm);
    if (bad) return bad;
    if (!job.sequence) { printf("result=invalid sequence=needed\n"); return 2; } /* l10n-ignore: machine-readable CLI record */
    job.action = CIUKI_UPDATE_CACHE_RESET;
    char channel[sizeof(job.channel)]; memcpy(channel, job.channel, sizeof(channel));
    const struct ota_io io = { .cache = repair_cache };
    char preview[128];
    if (!ota_reset_preview(&io, job.channel, job.sequence, preview, sizeof(preview))) {
        struct ota_floor_info f;
        int e = ota_floor(&io, job.channel, &f);
        if (f.reason[0]) printf("reason=%s\n", f.reason); /* l10n-ignore: machine-readable CLI record */
        printf("reset=refused\nchannel=%s\nresult=%d error=%s\n", channel, e, repair_error(e ? -e : EIO)); /* l10n-ignore: machine-readable CLI record */
        return 1;
    }
    fputs(preview, stdout);
    int c = confirm_sequence("reset", job.sequence, confirm);
    if (c) return c;
    int r = ciuki_update_cache(&job), saved = errno;
    if (job.reason[0]) printf("reason=%s\n", job.reason); /* l10n-ignore: machine-readable CLI record */
    if (r) {
        printf("reset=refused\nchannel=%s\nresult=%d error=%s\n", channel, -saved, repair_error(saved)); /* l10n-ignore: machine-readable CLI record */
        return 1;
    }
    printf("reset=done\nchannel=%s\nsequence=%u\nresult=0\n", channel, job.sequence); /* l10n-ignore: machine-readable CLI record */
    return 0;
}
/* Round 3: ciuki-update trust list | add <root.cer> | remove <sha256>: the
 * machine trust store (trust_store.h ciuki_trust_machine_path; CA
 * certificates only, DER or PEM, named by their SHA-256 as in the personal
 * store). The kernel's /System/Settings policy refuses a standard user's
 * write (result=refused error=13). */
static int trust_command(int argc, char **argv)
{
    char root[256]; int e = ciuki_trust_machine_path(root);
    if (e) { printf("result=system error=%d\n", -e); return 1; } /* l10n-ignore: machine-readable CLI record */
    if (argc == 1 && !strcmp(argv[0], "list")) {
        struct ciuki_trust_cert *certs[CIUKI_TRUST_MAX]; unsigned count = 0;
        e = ciuki_trust_load(root, certs, &count);
        if (e) { printf("result=system error=%d\n", -e); return 1; } /* l10n-ignore: machine-readable CLI record */
        for (unsigned i = 0; i < count; i++) { printf("root=%s\n", certs[i]->id); free(certs[i]); } /* l10n-ignore: machine-readable CLI record */
        printf("count=%u\nresult=ok\n", count); /* l10n-ignore: machine-readable CLI record */
        return 0;
    }
    if (argc == 2 && !strcmp(argv[0], "add")) {
        struct ciuki_trust_cert *c = malloc(sizeof(*c));
        if (!c) { printf("result=system error=%d\n", ENOMEM); return 1; } /* l10n-ignore: machine-readable CLI record */
        e = ciuki_trust_read(argv[1], c);
        if (!e && mkdir(root, 0755) && errno != EEXIST) e = -errno;
        if (!e) e = ciuki_trust_install(root, c);
        printf("root=%s\nresult=%s error=%d\n", e && e != -EEXIST ? "-" : c->id, /* l10n-ignore: machine-readable CLI record */
               !e ? "ok" : e == -EEXIST ? "exists" : e == -EACCES || e == -EPERM ? "refused" : "invalid", -e);
        free(c);
        return e && e != -EEXIST ? 1 : 0;
    }
    if (argc == 2 && !strcmp(argv[0], "remove")) {
        e = ciuki_trust_remove(root, argv[1]);
        printf("result=%s error=%d\n", !e ? "ok" : e == -ENOENT ? "absent" : e == -EACCES || e == -EPERM ? "refused" : "invalid", -e); /* l10n-ignore: machine-readable CLI record */
        return e ? 1 : 0;
    }
    return 2;
}
/* ciuki-update config [automatic=download|notify|off] [feed=<url>] [channel=<name>]:
 * the Automatic Updates settings (14.7); with arguments an administrator
 * changes them (system setting 14), each value checked as the agent reads it. */
static int config_command(int argc, char **argv)
{
    struct update_config c; ota_native_config(&c);
    static const char *const modes[] = {"download", "notify", "off"};
    for (int i = 0; i < argc; i++) {
        char line[UPDATE_CONFIG_MAX + 2]; struct update_config one;
        int n = snprintf(line, sizeof(line), "%s\n", argv[i]);
        if (n < 0 || (size_t)n >= sizeof(line) || !update_config_parse(line, (size_t)n, &one)) {
            printf("result=invalid argument=%d\n", i + 1); /* l10n-ignore: machine-readable CLI record */
            return 2;
        }
        if (!strncmp(argv[i], "automatic=", 10)) c.automatic = one.automatic;
        else if (!strncmp(argv[i], "feed=", 5)) memcpy(c.feed, one.feed, sizeof(c.feed));
        else if (!strncmp(argv[i], "channel=", 8)) memcpy(c.channel, one.channel, sizeof(c.channel));
    }
    if (argc) {
        int e = ota_native_save_config(&c);
        if (e) { printf("result=refused error=%d\n", -e); return 1; } /* l10n-ignore: machine-readable CLI record */
    }
    printf("automatic=%s\nfeed=%s\nchannel=%s\nresult=ok\n", modes[c.automatic <= UPDATE_AUTO_OFF ? c.automatic : 0], /* l10n-ignore: machine-readable CLI record */
           c.feed, c.channel);
    return 0;
}
/* ciuki-update stage <package.cup> | ciuki-update <package.cup>: the package
 * path, or 0 when the arguments are not a stage request. fx-f9update round 2
 * (review r1 finding 5): an administrator types the Windows path in the
 * Terminal (cmd.exe hands it over as typed), so a drive-letter path
 * (E:\PKG.CUP, E:/PKG.CUP) is respelled here with the C runtime's own helper
 * (sdk/private/windows_path.h: C: is /, other drives /mnt/<letter>) before the
 * system call; the kernel's UPDATE stage call keeps taking a native absolute
 * path only (syscalls_sysvc.c). Any other spelling is passed unchanged and
 * the kernel's refusal stays the answer (a drive-relative E:PKG.CUP too). */
static const char *stage_argument(int argc, char **argv, char *native, size_t cap)
{
    const char *package = argc == 3 && !strcmp(argv[1], "stage") ? argv[2]
                        : argc == 2 && (argv[1][0] == '/' || cu_windows_drive_path(argv[1])) ? argv[1] : 0;
    if (package && cu_windows_path(package, native, cap) > 0) package = native;
    return package;
}
int main(int argc, char **argv)
{
    if (argc == 2 && (!strcmp(argv[1], "check") || !strcmp(argv[1], "download") || !strcmp(argv[1], "install"))) return feed_command(argv[1]);
    if (argc >= 2 && !strcmp(argv[1], "config")) return config_command(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "repair")) return repair_command(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "reset")) return reset_command(argc - 2, argv + 2);
    if (argc >= 3 && !strcmp(argv[1], "trust")) { int r = trust_command(argc - 2, argv + 2); if (r != 2) return r; }
    if (argc == 1 || (argc == 2 && !strcmp(argv[1], "status"))) return run(CIUKI_UPDATE_STATUS, 0);
    if (argc == 2 && !strcmp(argv[1], "retry")) return run(CIUKI_UPDATE_RETRY,0);
    if (argc == 2 && !strcmp(argv[1], "confirm")) return run(CIUKI_UPDATE_CONFIRM, 0);
    if (argc == 2 && !strcmp(argv[1], "cancel")) return run(CIUKI_UPDATE_CANCEL, 0);
    if (argc == 2 && !strcmp(argv[1], "rollback")) return run(CIUKI_UPDATE_ROLLBACK, 0);
    if (argc >= 3 && !strcmp(argv[1], "trial")) return trial(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "display3d")) return display3d(argc - 2, argv + 2);
    if (argc >= 2 && !strcmp(argv[1], "desktop")) return desktop_trace(argc - 2, argv + 2);
    char native[CIUKI_PATH_MAX];
    const char *package = stage_argument(argc, argv, native, sizeof(native));
    if (package) return run(CIUKI_UPDATE_STAGE, package);
    fprintf(stderr, _("usage: ciuki-update [status] | stage <package.cup> | confirm | cancel | rollback | retry | trial on [key=value ...] | trial off\n"));
    fprintf(stderr, _("       ciuki-update check | download | install | config [automatic=download|notify|off] [feed=<url>] [channel=<name>]\n"));
    fprintf(stderr, _("       ciuki-update repair [channel=<name>] [sequence=<n>] [confirm=<n>] | reset [channel=<name>] sequence=<n> [confirm=<n>]\n"));
    fprintf(stderr, _("       ciuki-update trust list | trust add <root.cer> | trust remove <sha256>\n"));
    fprintf(stderr,"       ciuki-update desktop trace=0..256\n"); /* l10n-ignore: diagnostic command syntax */
    return 2;
}
