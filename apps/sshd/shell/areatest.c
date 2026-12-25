/* fx-area-selftest: `ciuki-areatest`, the lead's entry to the area self-test
 * (docs/directives/fx-area-selftest.md, docs/design/area-selftest.md).
 *
 *   ciuki-areatest start [only=<id prefixes>] [standby]
 *       writes /System/Settings/areatest.req; the desktop (trial machines
 *       only) starts /Programs/areatest, which drives every check
 *   ciuki-areatest wait [seconds]     follows AREATEST.LOG until its SUMMARY and
 *       serves the driver's screenshot requests meanwhile (fx-areashots)
 *   ciuki-areatest shots [seconds]    only the screenshot server, until the
 *       report is complete: for a second SSH session beside `start`
 *   ciuki-areatest report             evaluates the run: the driver's results,
 *       each check's log predicates over its BOOT.LOG slice, the T-boot
 *       SELFTEST.LOG for the kernel checks; writes and prints
 *       /Documents/SelfTest/AREAREPORT.TXT (one ROW line per inventory row, one
 *       SHOT line per screenshot the run took, in /Documents/SelfTest/shots)
 *   ciuki-areatest run [only=...] [standby]   start, wait, report
 *   ciuki-areatest status             the run record (running, ended, cancelled,
 *       interrupted, refused), a pending request and the driver's last line
 *   ciuki-areatest cancel [id]        cancels the pending or running request
 *       (fx-sshchk item 6: a request runs once, one run at a time; model.h
 *       AT_RUN_PATH, AT_CANCEL_PATH)
 * The logs are read through the administrator log service (call 99
 * CIUKI_RECOVERY_LOG, as ciuki-logs); the report files are under /Documents
 * so `scp` fetches them.
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "l10n.h"
#include "../../areatest/model.h"
#include "../../areatest/shots.h"
#include "../../../sdk/private/machine_folders.h" /* fx-folderids */
#include <ciuki/abi.h>
#include <ciuki/recovery.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static struct at_manifest manifest;

static int read_file(const char *path, char **out, size_t *length)
{
    char spelled[160]; /* fx-folderids: the request/cancel files by folder ID */
    int fd = open(ciuki_settings_path(path, spelled, sizeof(spelled)), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -errno;
    struct stat st;
    if (fstat(fd, &st) || st.st_size < 0 || st.st_size > 2 * 1024 * 1024) { close(fd); return -EFBIG; }
    char *b = malloc((size_t)st.st_size + 1);
    if (!b) { close(fd); return -ENOMEM; }
    size_t done = 0;
    while (done < (size_t)st.st_size) { ssize_t n = read(fd, b + done, (size_t)st.st_size - done); if (n <= 0) break; done += (size_t)n; }
    close(fd);
    b[done] = 0; *out = b; *length = done;
    return 0;
}
static int write_file(const char *path, const char *text, size_t n)
{
    char spelled[160], temp[176]; /* fx-folderids */
    path = ciuki_settings_path(path, spelled, sizeof(spelled));
    snprintf(temp, sizeof(temp), "%s.tmp", path);
    int fd = open(temp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
    if (fd < 0) return -errno;
    size_t done = 0; int e = 0;
    while (done < n) { ssize_t w = write(fd, text + done, n - done); if (w <= 0) { e = -EIO; break; } done += (size_t)w; }
    if (!e && fsync(fd)) e = -errno;
    close(fd);
    if (!e && rename(temp, path)) { e = -errno; if (!unlink(path) && !rename(temp, path)) e = 0; }
    if (e) unlink(temp);
    return e;
}
/* A whole system log (C:\SYSTEM\LOGS\<name>) through the log service. */
static int read_system_log(const char *name, char **out, size_t *length)
{
    uint32_t offset = 0, total = 0;
    size_t cap = 0, n = 0; char *b = NULL;
    static char chunk[4096];
    for (;;) {
        size_t got = 0;
        if (ciuki_system_log_read(CIUKI_SYSTEM_LOG_MACHINE, name, offset, chunk, sizeof(chunk), &got, &total) < 0) { int e = -errno; free(b); return e; }
        if (n + got + 1 > cap) {
            size_t want = (n + got + 1) * 2;
            char *grown = realloc(b, want);
            if (!grown) { free(b); return -ENOMEM; }
            b = grown; cap = want;
        }
        memcpy(b + n, chunk, got); n += got; offset += (uint32_t)got;
        if (!got || offset >= total) break;
    }
    if (!b) { b = malloc(1); if (!b) return -ENOMEM; }
    b[n] = 0; *out = b; *length = n;
    return 0;
}
static int load_manifest(struct shell *s)
{
    char *text = NULL; size_t n = 0; char error[96];
    int e = read_file(AT_MANIFEST_PATH, &text, &n);
    if (e) { shell_printf(s, _("ciuki-areatest: %s: %s\n"), AT_MANIFEST_PATH, strerror(-e)); return 1; }
    e = at_manifest_parse(&manifest, text, n, error, sizeof(error));
    free(text);
    if (e) { shell_printf(s, _("ciuki-areatest: manifest: %s\n"), error); return 1; }
    return 0;
}

/* fx-sshchk item 6: the desktop's run record (none when absent or invalid). */
static void run_record(struct at_run *r)
{
    char *text = NULL; size_t n = 0;
    if (read_file(AT_RUN_PATH, &text, &n) || at_run_parse(r, text, n)) memset(r, 0, sizeof(*r));
    free(text);
}
/* The request file's request when it is fresh and the desktop has not consumed it yet. */
static int pending_request(const struct at_run *run, struct at_request *q)
{
    char *text = NULL; size_t n = 0;
    int e = read_file(AT_REQUEST_PATH, &text, &n);
    if (!e) e = at_request_parse(q, text, n);
    free(text);
    return !e && at_request_fresh(q, (uint64_t)time(NULL)) && !at_run_consumed(run, q->id);
}
static void pause_ms(unsigned ms)
{
    struct timespec pause = {.tv_sec = (time_t)(ms / 1000u), .tv_nsec = (long)(ms % 1000u) * 1000000L};
    nanosleep(&pause, NULL);
}
#define VERDICT_WAIT_MS 8000u   /* the desktop polls every two seconds */

static void shots_clear(void);
static int start(struct shell *s, int argc, char *argv[], char id_out[16])
{
    struct at_request r;
    memset(&r, 0, sizeof(r));
    for (int i = 0; i < argc; i++) {
        if (!strncmp(argv[i], "only=", 5)) snprintf(r.only, sizeof(r.only), "%s", argv[i] + 5);
        else if (!strcmp(argv[i], "standby")) r.standby = 1;
        else { shell_printf(s, _("ciuki-areatest: unknown option %s\n"), argv[i]); return 2; }
    }
    uint32_t random = 0;
    if (getentropy(&random, sizeof(random))) random = (uint32_t)time(NULL) * 2654435761u;
    snprintf(r.id, sizeof(r.id), "%08x", (unsigned)random);
    r.time = (uint64_t)time(NULL);
    char text[AT_LINE_MAX];
    size_t n = at_request_format(text, sizeof(text), &r);
    struct at_request check;
    if (!n || at_request_parse(&check, text, n)) { shell_write(s, _("ciuki-areatest: invalid only= list (letters, digits, . _ - and commas)\n")); return 2; }
    /* fx-sshchk item 6: one run at a time; a second request is refused here,
     * and by the desktop when two requests race */
    struct at_run run; struct at_request pending;
    run_record(&run);
    if (run.state == AT_RUN_RUNNING) {
        shell_printf(s, _("ciuki-areatest: self-test %s is still running (pid %u); `ciuki-areatest cancel` stops it\n"), run.id, (unsigned)run.pid);
        return 1;
    }
    if (pending_request(&run, &pending)) {
        shell_printf(s, _("ciuki-areatest: self-test request %s is still pending; `ciuki-areatest cancel` withdraws it\n"), pending.id);
        return 1;
    }
    shots_clear();   /* fx-areashots: the previous run's pictures are not this run's */
    int e = write_file(AT_REQUEST_PATH, text, n);
    if (e) { shell_printf(s, _("ciuki-areatest: %s: %s\n"), AT_REQUEST_PATH, strerror(-e)); return 1; }
    shell_audit(s, "areatest request id=%s only=%s standby=%d", r.id, r.only[0] ? r.only : "-", r.standby);  /* l10n-ignore */
    if (id_out) snprintf(id_out, 16, "%s", r.id);
    for (unsigned waited = 0; waited < VERDICT_WAIT_MS; waited += 250) {
        pause_ms(250);
        run_record(&run);
        if (!strcmp(run.refused, r.id)) {
            shell_printf(s, _("ciuki-areatest: request %s refused: self-test %s is running\n"), r.id, run.id);
            return 1;
        }
        if (!strcmp(run.id, r.id)) {
            if (run.state == AT_RUN_FAILED) { shell_printf(s, _("ciuki-areatest: the desktop could not start self-test %s\n"), r.id); return 1; }
            shell_printf(s, _("Self-test %s started (%s).\n"), r.id, at_run_state_name(run.state));
            return run.state == AT_RUN_RUNNING || run.state == AT_RUN_ENDED ? 0 : 1;
        }
    }
    shell_printf(s, _("Self-test requested (id %s). The desktop starts it within a few seconds if trial.cfg has ssh=1.\n"), r.id);
    return 0;
}

static int cancel(struct shell *s, const char *wanted)
{
    struct at_run run; struct at_request pending;
    run_record(&run);
    int has_pending = pending_request(&run, &pending);
    const char *id = wanted && wanted[0] ? wanted : has_pending ? pending.id : run.state == AT_RUN_RUNNING ? run.id : NULL;
    if (!id) { shell_write(s, _("ciuki-areatest: no pending or running self-test\n")); return 1; }
    char text[AT_LINE_MAX];
    size_t n = at_cancel_format(text, sizeof(text), id, (uint64_t)time(NULL));
    if (!n) { shell_printf(s, _("ciuki-areatest: invalid request id %s\n"), id); return 2; }
    int is_pending = has_pending && !strcmp(pending.id, id), is_running = run.state == AT_RUN_RUNNING && !strcmp(run.id, id);
    if (!is_pending && !is_running) { shell_printf(s, _("ciuki-areatest: self-test %s is neither pending nor running\n"), id); return 1; }
    int e = write_file(AT_CANCEL_PATH, text, n);
    if (e) { shell_printf(s, _("ciuki-areatest: %s: %s\n"), AT_CANCEL_PATH, strerror(-e)); return 1; }
    char spelled[160];
    if (is_pending) (void)unlink(ciuki_settings_path(AT_REQUEST_PATH, spelled, sizeof(spelled)));   /* withdrawn before the desktop saw it */
    shell_audit(s, "areatest cancel id=%s %s", id, is_pending ? "pending" : "running");  /* l10n-ignore */
    if (is_pending) { shell_printf(s, _("Self-test request %s withdrawn.\n"), id); return 0; }
    /* the desktop asks the driver to close; the driver also stops by itself within a second */
    for (unsigned waited = 0; waited < 4 * VERDICT_WAIT_MS; waited += 250) {
        pause_ms(250);
        run_record(&run);
        if (strcmp(run.id, id) || run.state != AT_RUN_RUNNING) {
            shell_printf(s, _("Self-test %s stopped (%s).\n"), id, at_run_state_name(run.state));
            return 0;
        }
    }
    shell_printf(s, _("Cancel of self-test %s requested; it stops after its current step.\n"), id);
    return 0;
}

static int report_state(char *request, size_t request_size, char *last, size_t last_size, int *complete);
static int status_command(struct shell *s)
{
    struct at_run run; struct at_request pending;
    run_record(&run);
    if (run.state != AT_RUN_NONE)
        shell_printf(s, "run=%s state=%s pid=%u started=%llu changed=%llu\n", run.id, at_run_state_name(run.state), (unsigned)run.pid,  /* l10n-ignore: report grammar */
                     (unsigned long long)run.started, (unsigned long long)run.changed);
    else shell_write(s, "run=- state=none\n");  /* l10n-ignore: report grammar */
    if (run.refused[0]) shell_printf(s, "refused=%s refused_time=%llu\n", run.refused, (unsigned long long)run.refused_time);  /* l10n-ignore */
    if (pending_request(&run, &pending)) shell_printf(s, "pending=%s time=%llu only=%s\n", pending.id, (unsigned long long)pending.time, pending.only[0] ? pending.only : "-");  /* l10n-ignore */
    char request[16], last[AT_LINE_MAX]; int complete = 0;
    if (report_state(request, sizeof(request), last, sizeof(last), &complete)) { shell_write(s, _("ciuki-areatest: no report yet\n")); return run.state == AT_RUN_NONE ? 1 : 0; }
    shell_printf(s, "request=%s complete=%d\n%s\n", request, complete, last);  /* l10n-ignore */
    return 0;
}

/* The report's request id and its last line. */
static int report_state(char *request, size_t request_size, char *last, size_t last_size, int *complete)
{
    char *text = NULL; size_t n = 0;
    if (read_file(AT_REPORT_PATH, &text, &n)) return -1;
    *complete = strstr(text, "\nSUMMARY ") != NULL;
    request[0] = 0; last[0] = 0;
    const char *r = strstr(text, " request=");
    if (r) { size_t k = strcspn(r + 9, " \n"); if (k >= request_size) k = request_size - 1; memcpy(request, r + 9, k); request[k] = 0; }
    size_t end = n; while (end && (text[end - 1] == '\n')) end--;
    size_t begin = end; while (begin && text[begin - 1] != '\n') begin--;
    size_t k = end - begin; if (k >= last_size) k = last_size - 1;
    memcpy(last, text + begin, k); last[k] = 0;
    free(text);
    return 0;
}
/* ---- fx-areashots: the screenshot server ----------------------------------
 * The driver (desktop lineage) may not capture the panel; this command runs in
 * the SSH service lineage for the whole run, so it answers the driver's
 * request files (shots.h): capture, crop to the window rectangle, write the
 * BMP, write the ack. A request is answered once; a stale one (the driver gave
 * up) is dropped. */
struct shot_server { uint32_t answered; unsigned served, failed; };
static void shot_ack(const struct at_shot_request *r, int result, const char *file, uint32_t width, uint32_t height)
{
    struct at_shot_ack a;
    memset(&a, 0, sizeof(a));
    a.serial = r->serial; a.result = result; a.width = width; a.height = height;
    if (file) snprintf(a.file, sizeof(a.file), "%s", file);
    char text[AT_SHOT_LINE_MAX];
    size_t n = at_shot_ack_format(text, sizeof(text), &a);
    if (n) (void)write_file(AT_SHOT_ACK_PATH, text, n);
}
/* Serves the pending request, if any; returns 1 when one was answered. */
static int serve_shot(struct shell *s, struct shot_server *srv)
{
    char *text = NULL; size_t n = 0;
    if (read_file(AT_SHOT_REQUEST_PATH, &text, &n)) return 0;
    struct at_shot_request r;
    int bad = at_shot_request_parse(&r, text, n);
    free(text);
    if (bad || r.serial == srv->answered) return 0;
    srv->answered = r.serial;
    if (!at_shot_request_fresh(&r, (uint64_t)time(NULL))) return 0;   /* the driver has moved on */
    char *ack_text = NULL; size_t ack_n = 0;
    if (!read_file(AT_SHOT_ACK_PATH, &ack_text, &ack_n)) {   /* another waiter answered it */
        struct at_shot_ack seen;
        int done = !at_shot_ack_parse(&seen, ack_text, ack_n) && seen.serial == r.serial;
        free(ack_text);
        if (done) return 0;
    }
    shot_ack(&r, AT_SHOT_CLAIMED, NULL, 0, 0);   /* fx-testsgreen: the driver now waits for the capture and the write to end */
    struct shell_capture c;
    if (shell_capture_panel(s, "ciuki-areatest", &c)) { srv->failed++; shot_ack(&r, errno ? -errno : -EIO, NULL, 0, 0); return 1; }
    struct at_shot_rect rect;
    if (at_shot_crop(&r, c.width, c.height, &rect)) { free(c.pixels); srv->failed++; shot_ack(&r, -ERANGE, NULL, c.width, c.height); return 1; }
    (void)mkdir(AT_SHOT_DIR, 0777);
    char file[AT_SHOT_FILE_MAX], path[sizeof(AT_SHOT_DIR) + AT_SHOT_FILE_MAX + 2];
    snprintf(file, sizeof(file), "%s.bmp", r.name);
    snprintf(path, sizeof(path), AT_SHOT_DIR "/%s", file);
    int e = shell_capture_write_bmp(&c, &rect, path);
    int saved = errno;
    free(c.pixels);
    if (e) { srv->failed++; shot_ack(&r, saved ? -saved : -EIO, NULL, rect.w, rect.h); return 1; }
    /* fx-areafix2: kept only while the driver still waits for this request
     * (shots.h at_shot_request_current); a withdrawn one is not its screen. */
    text = NULL; n = 0;
    int pending = !read_file(AT_SHOT_REQUEST_PATH, &text, &n) && at_shot_request_current(&r, text, n);
    free(text);
    if (!pending) { (void)unlink(path); srv->failed++; return 1; }
    srv->served++;
    shot_ack(&r, 0, file, rect.w, rect.h);
    shell_audit(s, "areatest shot %s %ux%u", file, (unsigned)rect.w, (unsigned)rect.h);  /* l10n-ignore */
    return 1;
}
static void shot_pause(void)
{
    struct timespec pause = {.tv_sec = 0, .tv_nsec = (long)AT_SHOT_POLL_MS * 1000000L};
    nanosleep(&pause, NULL);
}
/* A new run starts with an empty shots folder and no stale request or ack. */
static void shots_clear(void)
{
    (void)unlink(AT_SHOT_REQUEST_PATH);
    (void)unlink(AT_SHOT_ACK_PATH);
    DIR *d = opendir(AT_SHOT_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t k = strlen(e->d_name);
        if (k < 5 || strcmp(e->d_name + k - 4, ".bmp") || k >= AT_SHOT_FILE_MAX) continue;
        char path[sizeof(AT_SHOT_DIR) + AT_SHOT_FILE_MAX + 2];
        snprintf(path, sizeof(path), AT_SHOT_DIR "/%s", e->d_name);
        (void)unlink(path);
    }
    closedir(d);
}

/* The id of the request the last `start` wrote (the run `wait` and `shots` follow), or "" when none. */
static void pending_request_id(char id[16])
{
    char *text = NULL; size_t n = 0; struct at_request r;
    id[0] = 0;
    if (read_file(AT_REQUEST_PATH, &text, &n)) return;
    if (!at_request_parse(&r, text, n)) snprintf(id, 16, "%s", r.id);
    free(text);
}
/* Follows the report of run `id` (any run when NULL) while serving shots. With
 * `shots_only` it stops at the run's SUMMARY without printing the report lines. */
static int wait_run(struct shell *s, const char *id, unsigned seconds, int shots_only)
{
    char request[16], last[AT_LINE_MAX], shown[AT_LINE_MAX] = "";
    struct shot_server srv = {0, 0, 0};
    unsigned polls_per_second = 1000u / AT_SHOT_POLL_MS;
    for (unsigned t = 0; t < seconds; t++) {
        int complete = 0;
        if (!report_state(request, sizeof(request), last, sizeof(last), &complete) && (!id || !strcmp(request, id))) {
            if (!shots_only && strcmp(last, shown)) { shell_printf(s, "%s\n", last); snprintf(shown, sizeof(shown), "%s", last); }
            if (complete) {
                while (serve_shot(s, &srv)) {}
                shell_printf(s, "shots served=%u failed=%u\n", srv.served, srv.failed);  /* l10n-ignore: report grammar */
                return 0;
            }
        }
        /* fx-sshchk item 6: a refused, cancelled, failed or interrupted request ends the wait */
        struct at_run run;
        run_record(&run);
        if (id && !strcmp(run.refused, id)) { shell_printf(s, _("ciuki-areatest: request %s refused: self-test %s is running\n"), id, run.id); return 1; }
        if (id && !strcmp(run.id, id) && (run.state == AT_RUN_CANCELLED || run.state == AT_RUN_FAILED || run.state == AT_RUN_INTERRUPTED) &&
            !(complete && !strcmp(request, id))) {
            shell_printf(s, _("ciuki-areatest: self-test %s %s\n"), id, at_run_state_name(run.state));
            return 1;
        }
        for (unsigned k = 0; k < polls_per_second; k++) { (void)serve_shot(s, &srv); shot_pause(); }
    }
    if (shots_only) { shell_printf(s, "shots served=%u failed=%u\n", srv.served, srv.failed); return 0; }  /* l10n-ignore: report grammar */
    shell_printf(s, _("ciuki-areatest: no complete report after %u s\n"), seconds);
    return 1;
}

static int report(struct shell *s)
{
    if (load_manifest(s)) return 1;
    char *text = NULL; size_t n = 0; char run[16] = ""; int complete = 0;
    int e = read_file(AT_REPORT_PATH, &text, &n);
    if (e) { shell_printf(s, _("ciuki-areatest: %s: %s\n"), AT_REPORT_PATH, strerror(-e)); return 1; }
    int loaded = at_report_load(&manifest, text, n, run, sizeof(run), &complete);
    static char shot_lines[AT_SHOT_REPORT_MAX];   /* fx-areashots: the driver's SHOT lines carry over verbatim */
    unsigned shots = 0;
    size_t shot_bytes = at_report_shot_lines(shot_lines, sizeof(shot_lines), text, n, &shots);
    char header[AT_LINE_MAX]; size_t h = strcspn(text, "\n"); if (h >= sizeof(header)) h = sizeof(header) - 1;
    memcpy(header, text, h); header[h] = 0;
    free(text);
    if (loaded < 0) { shell_write(s, _("ciuki-areatest: the report has no valid header\n")); return 1; }
    /* the kernel-log slices of this run */
    char *log = NULL; size_t log_n = 0;
    int slices = 0;
    if (!read_system_log("BOOT.LOG", &log, &log_n)) {
        static struct at_slice slice;
        static char segments[SHELL_BOOT_SEGMENTS_MAX][SHELL_LOG_NAME_MAX];
        at_slice_begin(&slice, run);
        /* fx-t23logs D2: BOOT.LOG, then the segments the ring continued in,
         * in order; each holds whole lines (one file at a time in memory). */
        unsigned count = shell_boot_segments("BOOT.LOG", segments, SHELL_BOOT_SEGMENTS_MAX);
        for (unsigned k = 0;; k++) {
            for (size_t at = 0; at < log_n;) {
                size_t first = at; while (at < log_n && log[at] != '\n') at++;
                at_slice_line(&slice, &manifest, log + first, at - first);
                if (at < log_n) at++;
            }
            free(log); log = NULL; log_n = 0;
            while (k < count && read_system_log(segments[k], &log, &log_n)) k++;
            if (k >= count) break;
        }
        at_slice_apply(&slice, &manifest);
        slices = (int)slice.seen_end;
    } else shell_printf(s, _("ciuki-areatest: BOOT.LOG unreadable (%s); log predicates not evaluated\n"), strerror(errno));
    /* the T-boot self-test, when one ran on this disk */
    int kernel = 0;
    if (!read_system_log("SELFTEST.LOG", &log, &log_n)) { kernel = at_kernel_apply(&manifest, log, log_n); free(log); }
    at_rows_aggregate(&manifest);
    static char out[AT_CHECKS_MAX * AT_LINE_MAX + AT_ROWS_MAX * 160 + 1024];
    size_t w = (size_t)snprintf(out, sizeof(out), "%s\n", header);
    /* fx-areafix item 4: a run the driver stopped early says so, and after which check */
    char stopped[24 + AT_ID_MAX + AT_REASON_MAX] = "";
    if (manifest.aborted) snprintf(stopped, sizeof(stopped), " aborted=1 aborted_by=%s abort_reason=%s", manifest.aborted_by, manifest.abort_reason);  /* l10n-ignore: report grammar */
    w += (size_t)snprintf(out + w, sizeof(out) - w, "EVALUATED driver_complete=%d log_slices=%d kernel_checks=%d shots=%u%s\n", complete, slices, kernel, shots, stopped);  /* l10n-ignore: report grammar */
    for (unsigned i = 0; i < manifest.check_count; i++) w += at_report_check(out + w, sizeof(out) - w, &manifest.checks[i]);
    if (shot_bytes && shot_bytes < sizeof(out) - w) { memcpy(out + w, shot_lines, shot_bytes); w += shot_bytes; }
    for (unsigned i = 0; i < manifest.row_count; i++) w += at_report_row(out + w, sizeof(out) - w, &manifest, i);
    w += at_report_summary(out + w, sizeof(out) - w, &manifest, 0);
    e = write_file(AT_FINAL_PATH, out, w);
    if (e) shell_printf(s, _("ciuki-areatest: %s: %s\n"), AT_FINAL_PATH, strerror(-e));
    struct at_counts k; at_counts(&manifest, &k);
    for (unsigned i = 0; i < manifest.check_count; i++)
        if (manifest.checks[i].status == AT_FAIL)
            shell_printf(s, "FAIL %s reason=%s\n", manifest.checks[i].id, manifest.checks[i].reason);  /* l10n-ignore: report grammar */
    if (manifest.aborted)
        shell_printf(s, "ABORTED after=%s reason=%s pending=%u\n", manifest.aborted_by, manifest.abort_reason,  /* l10n-ignore: report grammar */
                     k.checks[AT_PENDING] + k.checks[AT_UNCHECKED]);
    shell_printf(s, "checks pass=%u fail=%u skip=%u kernel=%u pending=%u | rows pass=%u fail=%u skip=%u kernel=%u unchecked=%u\n",  /* l10n-ignore */
                 k.checks[AT_PASS], k.checks[AT_FAIL], k.checks[AT_SKIP], k.checks[AT_KERNEL], k.checks[AT_PENDING] + k.checks[AT_UNCHECKED],
                 k.rows[AT_PASS], k.rows[AT_FAIL], k.rows[AT_SKIP], k.rows[AT_KERNEL], k.rows[AT_UNCHECKED] + k.rows[AT_PENDING]);
    shell_printf(s, _("Report: %s (scp it from %s)\n"), AT_FINAL_PATH, AT_REPORT_DIR);
    if (shots) shell_printf(s, "shots=%u in %s (scp -r it; area_selftest.py shots-index <dir> makes the contact sheet)\n", shots, AT_SHOT_DIR);  /* l10n-ignore */
    return complete && !manifest.aborted && !k.checks[AT_FAIL] && !k.rows[AT_FAIL] ? 0 : 1;
}

int shell_areatest(struct shell *s, int argc, char *argv[])
{
    const char *sub = argc > 1 ? argv[1] : "";
    if (!strcmp(sub, "start")) return start(s, argc - 2, argv + 2, NULL);
    if (!strcmp(sub, "wait") || !strcmp(sub, "shots")) {
        /* follows the run the last `start` requested, so an older complete report ends nothing early */
        char id[16];
        pending_request_id(id);
        return wait_run(s, id[0] ? id : NULL, argc > 2 ? (unsigned)strtoul(argv[2], NULL, 10) : 1800u, sub[0] == 's');
    }
    if (!strcmp(sub, "report")) return report(s);
    if (!strcmp(sub, "status")) return status_command(s);
    if (!strcmp(sub, "cancel")) return cancel(s, argc > 2 ? argv[2] : NULL);
    if (!strcmp(sub, "run")) {
        char id[16];
        int e = start(s, argc - 2, argv + 2, id);
        if (e) return e;
        if (wait_run(s, id, 1800, 0)) return 1;
        return report(s);
    }
    shell_write(s, _("usage: ciuki-areatest start [only=<prefixes>] [standby] | wait [seconds] | shots [seconds] | report | run [...] | status | cancel [id]\n"));
    return 2;
}
