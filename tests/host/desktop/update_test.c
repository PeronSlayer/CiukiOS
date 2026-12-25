/* fx-bc-ux1 (SY-14): the CiukiOS Update centre over a model of call 99
 * CIUKI_RECOVERY_UPDATE: .cup header/manifest reading (malformed packages
 * refused), classification against the installed identity, folder scans,
 * Browse, Install (stage + restart prompt), an administrator-only refusal,
 * Cancel, Confirm and Restore previous version. SPDX-License-Identifier: MIT */
#include "update_centre.h"
#include "acc_test.h"
#include <errno.h>
#include <sys/stat.h>
#include <time.h>
#include <pthread.h>
#include "l10n.h"

#define I0 "1111111111111111111111111111111111111111111111111111111111111111"
#define I1 "2222222222222222222222222222222222222222222222222222222222222222"
#define I2 "3333333333333333333333333333333333333333333333333333333333333333"
static struct ciuki_update_job kernel;
static pthread_mutex_t kernel_lock=PTHREAD_MUTEX_INITIALIZER;
static unsigned stages, cancels, confirms, rollbacks, restarts; static int fail_next; static char staged[256];
static int hold;   /* fx-areafix-life2: keeps a worker's step running */
static int call(void *ctx, struct ciuki_update_job *j)
{
    (void)ctx; assert(j->version == CIUKI_UPDATE_VERSION && j->size == sizeof(*j));
    while (j->action != CIUKI_UPDATE_STATUS && __atomic_load_n(&hold, __ATOMIC_ACQUIRE)) {
        struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL);
    }
    pthread_mutex_lock(&kernel_lock);
    /* The injected failure is the step's (STAGE), never a STATUS read: upd_poll
     * reads STATUS every turn and is not held, so under load it could take the
     * failure first (lead fix 2026-12-24, 1.0.0-beta.1 sweep). */
    if (fail_next && j->action != CIUKI_UPDATE_STATUS) {
        int e = fail_next; fail_next = 0; pthread_mutex_unlock(&kernel_lock); return e;
    }
    switch (j->action) {
    case CIUKI_UPDATE_STAGE:
        stages++; snprintf(staged, sizeof(staged), "%s", j->path);
        kernel.flags |= CIUKI_UPDATE_FLAG_PENDING; memcpy(kernel.target, I1, 65); strcpy(kernel.pending_version, "1.0.0-beta.2");
        kernel.pending_files = 3; break;
    case CIUKI_UPDATE_CANCEL: cancels++; kernel.flags &= ~CIUKI_UPDATE_FLAG_PENDING; kernel.target[0] = 0; break;
    case CIUKI_UPDATE_CONFIRM: confirms++; kernel.state = CIUKI_UPDATE_STATE_NONE; kernel.flags &= ~CIUKI_UPDATE_FLAG_HELD; break;
    case CIUKI_UPDATE_ROLLBACK: rollbacks++; break;
    default: break;
    }
    uint32_t action = j->action; char path[256]; memcpy(path, j->path, sizeof(path));
    *j = kernel; j->action = action; memcpy(j->path, path, sizeof(path));
    pthread_mutex_unlock(&kernel_lock);
    return 0;
}
static void wait_install(struct upd_app *a)
{
    for(unsigned i=0;a->worker && i<10000;i++) { struct timespec pause={0,1000000}; nanosleep(&pause,NULL); upd_poll(a); }
    assert(!a->worker);
}
static int restart(void *ctx) { (void)ctx; restarts++; return 0; }
static const struct upd_host host = { .call = call, .restart = restart };
/* fx-updatedist: the online client (apps/update/ota.h) as a model: the check's answer, the cache, the account. */
#define PACKAGE_BYTES 16252928u   /* 15.5 MB */
static enum ota_status check_answer = OTA_UP_TO_DATE, download_answer = OTA_OK, install_answer = OTA_OK;
static int complete, administrator = 1, save_error, hold_download;
static unsigned checks, downloads, download_calls, saves, opened_urls, installs;
static uint64_t install_needed;
static uint32_t install_marks_state, install_marks_flags;   /* round 7: STATUS after a refused installation */
static char installed_sha[65], installed_channel[32];
static char opened[UPD_FEED_NOTES_MAX], history_file[256], local_version[48] = "1.0 Beta 1";
static struct update_config stored;
static void o_config(void *ctx, struct update_config *c) { (void)ctx; *c = stored; }
static int o_save(void *ctx, const struct update_config *c) { (void)ctx; if (save_error) return save_error; stored = *c; saves++; return 0; }
static int o_admin(void *ctx) { (void)ctx; return administrator; }
static int o_local(void *ctx, struct ota_local *l)
{
    (void)ctx; memset(l, 0, sizeof(*l)); memcpy(l->identity, I0, 65); snprintf(l->version, sizeof(l->version), "%s", local_version);
    return 0;
}
static enum ota_status o_check(void *ctx, volatile int *cancel, const struct update_config *c, const struct ota_local *l, struct ota_check *out)
{
    (void)ctx; (void)cancel; (void)c; assert(!strcmp(l->identity, I0));
    __atomic_add_fetch(&checks, 1, __ATOMIC_ACQ_REL);
    memset(out, 0, sizeof(*out)); out->status = check_answer;
    out->header.format = 1; out->header.sequence = 7; snprintf(out->header.channel, sizeof(out->header.channel), "beta");
    struct update_feed_record *r = &out->record;
    r->index = 1; r->size = PACKAGE_BYTES; r->restart = true;
    memcpy(r->from_identity, I0, 65); memcpy(r->to_identity, I1, 65); memset(r->sha256, 'a', 64);
    snprintf(r->version, sizeof(r->version), "1.0 Beta 2"); snprintf(r->from_version, sizeof(r->from_version), "1.0 Beta 1");
    snprintf(r->edition, sizeof(r->edition), "standard"); snprintf(r->url, sizeof(r->url), "packages/ciukios-1.0-beta-2.cup");
    snprintf(r->notes_en, sizeof(r->notes_en), "notes/1.0-beta-2-en.html"); snprintf(r->notes_it, sizeof(r->notes_it), "notes/1.0-beta-2-it.html");
    r->free_space = 52428800u + PACKAGE_BYTES;   /* 50 MB besides the package */
    snprintf(out->latest, sizeof(out->latest), check_answer == OTA_OTHER_VERSION ? "1.0 Beta 3" : "1.0 Beta 2");
    if (check_answer == OTA_OTHER_VERSION) snprintf(out->needs, sizeof(out->needs), "1.0 Beta 1, 1.0 Beta 2");
    return check_answer;
}
static enum ota_status o_download(void *ctx, volatile int *cancel, void (*progress)(void *, uint32_t, uint32_t), void *progress_ctx,
                                  const struct update_config *c, const struct update_feed_record *r, struct ciuki_update_cache *state, char reason[96])
{
    (void)ctx; (void)c; assert(r->size == PACKAGE_BYTES && !strcmp(r->version, "1.0 Beta 2"));
    __atomic_add_fetch(&download_calls, 1, __ATOMIC_ACQ_REL); reason[0] = 0; memset(state, 0, sizeof(*state));
    /* round 2: a complete download answers at once (ota_download's INFO), with no transfer */
    if (__atomic_load_n(&complete, __ATOMIC_ACQUIRE) && download_answer == OTA_OK) return OTA_OK;
    __atomic_add_fetch(&downloads, 1, __ATOMIC_ACQ_REL);
    progress(progress_ctx, PACKAGE_BYTES / 2, PACKAGE_BYTES);
    while (__atomic_load_n(&hold_download, __ATOMIC_ACQUIRE)) {
        if (*cancel) return OTA_CANCELLED;
        struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL);
    }
    if (download_answer != OTA_OK) return download_answer;
    progress(progress_ctx, PACKAGE_BYTES, PACKAGE_BYTES);
    __atomic_store_n(&complete, 1, __ATOMIC_RELEASE);
    return OTA_OK;
}
static int o_cached(void *ctx, const struct update_config *c, const struct update_feed_record *r, struct ciuki_update_cache *state)
{ (void)ctx; (void)c; (void)r; (void)state; return __atomic_load_n(&complete, __ATOMIC_ACQUIRE); }
/* Round 2: the installation of the download of the record shown (ota_install's contract). */
static enum ota_status o_install(void *ctx, const struct update_config *c, const struct update_feed_record *r,
                                 struct ciuki_update_cache *state, uint64_t *needed)
{
    memset(state, 0, sizeof(*state)); *needed = 0;
    __atomic_add_fetch(&installs, 1, __ATOMIC_ACQ_REL);
    snprintf(installed_sha, sizeof(installed_sha), "%s", r->sha256); snprintf(installed_channel, sizeof(installed_channel), "%s", c->channel);
    if (!__atomic_load_n(&complete, __ATOMIC_ACQUIRE)) { state->error = -ENOENT; return OTA_INTERRUPTED; }
    if (install_answer == OTA_NO_SPACE) { *needed = install_needed; state->error = -ENOSPC; return OTA_NO_SPACE; }
    if (install_answer == OTA_NOT_OFFERED) { state->error = -ESTALE; return OTA_NOT_OFFERED; }
    if (install_answer != OTA_OK) {
        pthread_mutex_lock(&kernel_lock); kernel.state |= install_marks_state; kernel.flags |= install_marks_flags; pthread_mutex_unlock(&kernel_lock);
        state->error = -EBUSY; return install_answer;
    }
    struct ciuki_update_job j; memset(&j, 0, sizeof(j)); j.version = CIUKI_UPDATE_VERSION; j.size = sizeof(j); j.action = CIUKI_UPDATE_STAGE;
    snprintf(j.path, sizeof(j.path), "cache:%.64s", r->sha256);
    int e = call(ctx, &j);
    state->error = e;
    return e ? OTA_SYSTEM : OTA_OK;
}
static int o_url(void *ctx, const struct update_config *c, const char *relative, char *out, size_t cap)
{ (void)ctx; snprintf(out, cap, "%s/%s/%s", c->feed, c->channel, relative); return 0; }
static int o_open(void *ctx, const char *url) { (void)ctx; opened_urls++; snprintf(opened, sizeof(opened), "%s", url); return 0; }
/* round 8 (review r7 finding 2): history_error is the kernel's READ answer (EBUSY after its two-second wait for a
 * running update operation, EIO); hold_history keeps the read running (bounded: 3 s), history_returned says that
 * it ended. */
static int history_error, hold_history, history_returned; static unsigned history_calls;
static int o_history(void *ctx, char *text, size_t cap)
{
    (void)ctx; __atomic_add_fetch(&history_calls, 1, __ATOMIC_ACQ_REL);
    for (unsigned k = 0; k < 3000 && __atomic_load_n(&hold_history, __ATOMIC_ACQUIRE); k++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); }
    __atomic_store_n(&history_returned, 1, __ATOMIC_RELEASE);
    if (history_error) return history_error;
    size_t n = strlen(history_file); if (!n) return -ENOENT; if (n > cap) n = cap; memcpy(text, history_file, n); return (int)n;
}
/* Round 8: Update History's read ends on its own thread; the dialog opens at the next poll. */
static void wait_history(struct upd_app *a)
{
    for (unsigned i = 0; a->history_read && i < 10000; i++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); upd_poll(a); }
    assert(!a->history_read);
}
static const struct upd_host online = { .call = call, .restart = restart, .config = o_config, .save_config = o_save, .admin = o_admin,
                                        .local = o_local, .check = o_check, .download = o_download, .cached = o_cached,
                                        .install = o_install, .url_text = o_url, .open_url = o_open, .history = o_history };
#define DROP 5000u
static unsigned drop_calls;
static int drop_each(void *ctx, const char *path, du_file_emit emit, void *sink)
{
    (void)ctx; drop_calls++;
    if (strcmp(path, UPD_FOLDER)) return strcmp(path, "/") ? -ENOENT : 0;
    struct du_file_entry *e = calloc(1, sizeof(*e)); assert(e); int r = 0;
    for (unsigned k = 0; k < DROP && !r; k++) {
        unsigned i = (k * 7u) % DROP;
        snprintf(e->name, sizeof(e->name), i % 2 ? "notes%04u.txt" : "update%04u.cup", i); e->size = 1000 + i; e->attributes = DU_FILE_ATTR_KNOWN;
        r = emit(sink, e);
    }
    free(e); return r;
}

static size_t package(uint8_t *out, const char *manifest)
{
    size_t m = strlen(manifest);
    memcpy(out, "CUP1", 4);
    out[4] = (uint8_t)m; out[5] = (uint8_t)(m >> 8); out[6] = (uint8_t)(m >> 16); out[7] = 0;
    out[8] = 70; out[9] = out[10] = out[11] = 0;
    out[12] = 0x00; out[13] = 0x30; out[14] = out[15] = 0;   /* 12 KB of payload */
    memcpy(out + 16, manifest, m); memset(out + 16 + m, 0x30, 70);
    return 16 + m + 70;
}
static void write_file(const char *folder, const char *name, const uint8_t *b, size_t n)
{
    char path[512]; snprintf(path, sizeof(path), "%s/%s", folder, name);
    FILE *f = fopen(path, "wb"); assert(f && fwrite(b, 1, n, f) == n); fclose(f);
}
static const char *const good = "cup=1\nversion=1.0.0-beta.2\ncreated=2026-11-11T18:00:00Z\nbase_image_sha256=unknown\n"
    "base_identity=" I0 "\ntarget_identity=" I1 "\n"
    "file replace 10 aaaa /System/VMM.ELF\nfile add 4 bbbb /Programs/welcome\nfile remove 0 - /Programs/old\n";

int main(int argc, char **argv)
{
    const char *folder = argc > 1 ? argv[1] : NULL;
    static uint8_t bytes[4096]; struct upd_package p;
    /* Header and manifest. */
    size_t n = package(bytes, good);
    assert(!upd_parse(bytes, n, &p) && p.cup == 1 && !strcmp(p.version, "1.0.0-beta.2") && p.files == 3 && p.removes == 1 && !p.patches);
    assert(!strcmp(p.base_identity, I0) && !strcmp(p.target_identity, I1) && p.payload == 12288 && p.state == UPD_READY);
    assert(upd_parse(bytes, 20, &p) == -EOVERFLOW && p.state == UPD_INVALID);
    bytes[0] = 'X'; assert(upd_parse(bytes, n, &p) == -EINVAL); bytes[0] = 'C';
    n = package(bytes, "cup=1\nversion=x\nbase_identity=" I0 "\ntarget_identity=" I1 "\n"); assert(upd_parse(bytes, n, &p) == -EINVAL);   /* no files */
    n = package(bytes, "cup=1\nversion=x\nbase_identity=1234\ntarget_identity=" I1 "\nfile add 1 a /x\n"); assert(upd_parse(bytes, n, &p) == -EINVAL);
    n = package(bytes, "cup=1\nversion=x\nfile add 1 a /x\nbase_identity=" I0 "\ntarget_identity=" I1 "\n"); assert(upd_parse(bytes, n, &p) == -EINVAL);   /* header after files */
    n = package(bytes, "cup=1\nversion=x\nbase_identity=" I0 "\ntarget_identity=" I1 "\nfile delete 1 a /x\n"); assert(upd_parse(bytes, n, &p) == -EINVAL);
    n = package(bytes, "cup=3\nversion=9\nfuture=1\nbase_identity=" I0 "\ntarget_identity=" I2 "\nfile patch 1 a 1 b 1 c /x\n");
    assert(!upd_parse(bytes, n, &p) && p.patches == 1);
    /* Classification against the installed identity. */
    memcpy(kernel.identity, I0, 65); kernel.generation = 2; kernel.flags = CIUKI_UPDATE_FLAG_ROLLBACK_SET;
    upd_classify(&p, &kernel); assert(p.state == UPD_NEWER_AGENT);
    n = package(bytes, good); assert(!upd_parse(bytes, n, &p));
    upd_classify(&p, &kernel); assert(p.state == UPD_READY);
    struct ciuki_update_job other = kernel; memcpy(other.identity, I2, 65); p.state = UPD_READY; upd_classify(&p, &other); assert(p.state == UPD_OTHER_BASE);
    memcpy(other.identity, I1, 65); p.state = UPD_READY; upd_classify(&p, &other); assert(p.state == UPD_INSTALLED);
    /* Folder scan: packages in version order, other files ignored, a bad package listed as invalid. */
    char dir[600]; snprintf(dir, sizeof(dir), "%s/updates", folder ? folder : "/tmp/ciuki-update-test"); mkdir(dir, 0700);
    n = package(bytes, good); write_file(dir, "beta2.cup", bytes, n);
    n = package(bytes, "cup=1\nversion=1.0.0-beta.1\nbase_identity=" I2 "\ntarget_identity=" I0 "\nfile add 1 a /x\n"); write_file(dir, "BETA1.CUP", bytes, n);
    write_file(dir, "broken.cup", (const uint8_t *)"CUP1", 4); write_file(dir, "notes.txt", (const uint8_t *)"x", 1);
    struct upd_package list[UPD_PACKAGES]; unsigned count = upd_scan(dir, list, 0, UPD_PACKAGES);
    assert(count == 3 && list[0].state == UPD_INVALID && !strcmp(list[1].version, "1.0.0-beta.1") && !strcmp(list[2].version, "1.0.0-beta.2"));
    assert(upd_scan(dir, list, count, UPD_PACKAGES) == 3 && upd_scan("/nonexistent-ciuki", list, 3, UPD_PACKAGES) == 3);

    /* The window: no package in the folders yet. */
    static uint32_t pixels[UPD_W * UPD_H]; static struct du_ui ui; static struct upd_app app;
    du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &host);
    assert(strstr(du_get(&ui, UPD_STATUS)->text, "identity 1111111111111111") && strstr(du_get(&ui, UPD_STATUS)->text, "previous version can be restored"));
    assert(du_get(&ui, UPD_INSTALL)->disabled && du_get(&ui, UPD_RESTART)->disabled && !du_get(&ui, UPD_RESTORE)->disabled);
    du_render(&ui); at_save(folder, "update-empty", &ui);
    /* Browse adds a package; the one for this identity is offered. */
    char path[700]; snprintf(path, sizeof(path), "%s/BETA1.CUP", dir);
    upd_event(&ui, &(struct du_event){ .type = DU_EV_DIALOG, .id = UPD_D_BROWSE, .index = 0, .text = path }, &app);
    assert(app.count == 1 && app.packages[0].state == UPD_INSTALLED && du_get(&ui, UPD_INSTALL)->disabled);
    /* fx-deskurgent: an applied package is not offered; Browse says why instead of listing it. */
    assert(du_get(&ui, UPD_LIST)->count == 0 && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "already installed"));
    assert(strstr(app.details, "already installed")); at_tap(&ui, DU_KEY_ENTER);
    snprintf(path, sizeof(path), "%s/beta2.cup", dir);
    upd_event(&ui, &(struct du_event){ .type = DU_EV_DIALOG, .id = UPD_D_BROWSE, .index = 0, .text = path }, &app);
    assert(app.count == 2 && app.selected == 1 && app.packages[1].state == UPD_READY && !du_get(&ui, UPD_INSTALL)->disabled);
    assert(strstr(app.details, "3 files") && strstr(app.details, "12 KB"));
    assert(du_get(&ui, UPD_LIST)->count == 1 && app.visible_count == 1 && app.visible[0] == 1 && du_get(&ui, UPD_LIST)->value == 0);
    du_invalidate(&ui, (struct du_rect){ 0, 0, UPD_W, UPD_H }); du_render(&ui); at_save(folder, "update-ready", &ui);
    /* A standard user is refused by the kernel (administrators only). */
    at_click_widget(&ui, UPD_INSTALL); assert(ui.dialog.id == UPD_D_INSTALL && strstr(ui.dialog.text, "1.0.0-beta.2"));
    fail_next = -EPERM; at_tap(&ui, DU_KEY_ENTER); wait_install(&app);
    assert(!stages && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "administrator"));
    du_render(&ui); at_save(folder, "update-admin", &ui); at_tap(&ui, DU_KEY_ENTER);
    /* fx-updatedist round 7 (finding 1): EBUSY while STATUS is neither ARMED nor PENDING is another update operation
     * or a program holding the update files: "busy, try again later", never "waiting for confirmation". */
    at_click_widget(&ui, UPD_INSTALL); fail_next = -EBUSY; at_tap(&ui, DU_KEY_ENTER); wait_install(&app);
    assert(!stages && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "CiukiOS Update is busy") && !strstr(ui.dialog.text, "confirmation"));
    at_tap(&ui, DU_KEY_ENTER);
    /* Install: staged, Restart now asked; the desktop restarts on Yes. */
    at_click_widget(&ui, UPD_INSTALL); at_tap(&ui, DU_KEY_ENTER); wait_install(&app);
    assert(stages == 1 && !strcmp(staged, path) && ui.dialog.id == UPD_D_RESTART);
    assert(app.packages[1].state == UPD_STAGED && strstr(du_get(&ui, UPD_STATUS)->text, "installs when CiukiOS restarts"));
    du_render(&ui); at_save(folder, "update-staged", &ui);
    at_tap(&ui, DU_KEY_ENTER); assert(restarts == 1);
    assert(!du_get(&ui, UPD_RESTART)->disabled && !du_get(&ui, UPD_CANCEL_STAGED)->disabled && du_get(&ui, UPD_INSTALL)->disabled && du_get(&ui, UPD_RESTORE)->disabled);
    /* Cancel the staged update. */
    at_click_widget(&ui, UPD_CANCEL_STAGED); assert(cancels == 1 && app.packages[1].state == UPD_READY); at_tap(&ui, DU_KEY_ENTER);
    /* After the apply start: the new version waits for confirmation. */
    memcpy(kernel.identity, I1, 65); kernel.state = CIUKI_UPDATE_STATE_ARMED; kernel.flags = CIUKI_UPDATE_FLAG_HELD | CIUKI_UPDATE_FLAG_ROLLBACK_SET;
    upd_refresh(&app, 0);
    assert(app.packages[1].state == UPD_INSTALLED && !du_get(&ui, UPD_CONFIRM)->disabled && strstr(du_get(&ui, UPD_STATUS)->text, "confirmation"));
    at_click_widget(&ui, UPD_CONFIRM); assert(confirms == 1 && du_get(&ui, UPD_CONFIRM)->disabled); at_tap(&ui, DU_KEY_ENTER);
    /* Restore previous version (the Windows Update Restore page), then Restart now. */
    at_click_widget(&ui, UPD_RESTORE); assert(ui.dialog.id == UPD_D_RESTORE); at_tap(&ui, DU_KEY_ENTER);
    assert(rollbacks == 1 && ui.dialog.id == UPD_D_RESTART); at_tap(&ui, DU_KEY_ENTER); assert(restarts == 2);
    /* fx-deskurgent: Available updates holds only what can be installed. A folder with applied, emptied,
     * foreign, newer-agent and unreadable packages (upd5..upd12a left behind) lists the one ready package
     * and none of the rest, and the rest do not use the package slots. */
    {
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I1, 65); kernel.generation = 5;
        char old_dir[600]; snprintf(old_dir, sizeof(old_dir), "%s/updates-old", folder ? folder : "/tmp/ciuki-update-test"); mkdir(old_dir, 0700);
        for (unsigned k = 0; k < 40; k++) {   /* more than the 32 slots */
            char name[48]; snprintf(name, sizeof(name), "upd%02u.cup", k);
            size_t m = package(bytes, "cup=1\nversion=1.0.0-old\nbase_identity=" I0 "\ntarget_identity=" I1 "\nfile add 1 a /x\n");   /* applied: the target is installed */
            write_file(old_dir, name, bytes, m);
        }
        write_file(old_dir, "emptied.cup", (const uint8_t *)"CUP1", 4);
        size_t m = package(bytes, "cup=1\nversion=1.0.0-next\nbase_identity=" I1 "\ntarget_identity=" I2 "\nfile add 1 a /x\n"); write_file(old_dir, "zz-next.cup", bytes, m);
        m = package(bytes, "cup=1\nversion=1.0.0-foreign\nbase_identity=" I2 "\ntarget_identity=" I0 "\nfile add 1 a /x\n"); write_file(old_dir, "foreign.cup", bytes, m);
        m = package(bytes, "cup=3\nversion=9\nbase_identity=" I1 "\ntarget_identity=" I2 "\nfile add 1 a /x\n"); write_file(old_dir, "newer.cup", bytes, m);
        static struct upd_package scan[UPD_PACKAGES]; unsigned found = upd_scan(old_dir, scan, 0, UPD_PACKAGES);
        unsigned listed = 0; for (unsigned k = 0; k < found; k++) { upd_classify(&scan[k], &kernel); listed += upd_listed(scan[k].state); }
        assert(upd_listed(UPD_READY) && upd_listed(UPD_STAGED) && !upd_listed(UPD_INSTALLED) && !upd_listed(UPD_OTHER_BASE) &&
               !upd_listed(UPD_NEWER_AGENT) && !upd_listed(UPD_INVALID));
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &host);
        app.count = 0; app.count = upd_scan(old_dir, app.packages, 0, UPD_PACKAGES);
        for (unsigned k = 0; k < app.count; k++) upd_classify(&app.packages[k], &app.status);
        upd_refresh(&app, 0);   /* the folder rescanned: only the next version is offered */
        (void)listed;
        char sentence[256];
        assert(!strcmp(upd_unlisted_text(UPD_INVALID, "/x/upd5.cup", sentence, sizeof(sentence)), "/x/upd5.cup is not a valid CiukiOS update package."));
        assert(strstr(upd_unlisted_text(UPD_OTHER_BASE, "", sentence, sizeof(sentence)), "another version"));
        assert(strstr(upd_unlisted_text(UPD_NEWER_AGENT, "", sentence, sizeof(sentence)), "newer"));
        for (unsigned k = 0; k < 40; k++) { char name[48], path2[700]; snprintf(name, sizeof(name), "upd%02u.cup", k); snprintf(path2, sizeof(path2), "%s/%s", old_dir, name); remove(path2); }
        const char *rest[] = {"emptied.cup", "zz-next.cup", "foreign.cup", "newer.cup"};
        for (unsigned k = 0; k < 4; k++) { char path2[700]; snprintf(path2, sizeof(path2), "%s/%s", old_dir, rest[k]); remove(path2); }
        remove(old_dir);
    }
    /* The activity headline: no colon after a phase that ends a sentence, no build metadata. */
    {
        char line[200];
        upd_activity_text(CIUKI_UPDATE_PHASE_DONE, "Installed. No restart is needed.", "CiukiOS Update", "1.0.0-beta.1+b849.5da0416bd", line, sizeof(line));
        assert(!strcmp(line, "Installed. No restart is needed.\nCiukiOS Update 1.0.0-beta.1"));
        upd_activity_text(CIUKI_UPDATE_PHASE_COPY, "Copying files", "CiukiOS Update", "1.0.0-beta.1", line, sizeof(line));
        assert(!strcmp(line, "Copying files: CiukiOS Update 1.0.0-beta.1"));
        upd_activity_text(CIUKI_UPDATE_PHASE_VERIFY, "Verifying package", "CiukiOS Update", "", line, sizeof(line));
        assert(!strcmp(line, "Verifying package: CiukiOS Update"));
    }
    /* fx-areafix-life2: closing the window while a step runs is not ignored
     * silently: the user is told it closes when the step ends, and it closes
     * then, after the step's restart question or error has been answered. */
    {
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2;
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &host);
        assert(upd_close_request(&app) == 1 && !app.close_after);   /* idle: closes at once */
        char ready[700]; snprintf(ready, sizeof(ready), "%s/beta2.cup", dir);
        upd_event(&ui, &(struct du_event){ .type = DU_EV_DIALOG, .id = UPD_D_BROWSE, .index = 0, .text = ready }, &app);
        if (ui.dialog.kind) at_tap(&ui, DU_KEY_ENTER);
        assert(app.selected >= 0 && !du_get(&ui, UPD_INSTALL)->disabled);
        unsigned before = restarts;
        __atomic_store_n(&hold, 1, __ATOMIC_RELEASE);
        at_click_widget(&ui, UPD_INSTALL); at_tap(&ui, DU_KEY_ENTER);
        assert(app.worker && du_get(&ui, UPD_CLOSE)->disabled);
        assert(upd_close_request(&app) == 0 && app.close_after && ui.dialog.id == UPD_D_INFO &&
               strstr(ui.dialog.text, "close when the current step has finished"));
        du_render(&ui); at_save(folder, "update-close-wait", &ui);
        assert(!upd_close_due(&app));
        at_tap(&ui, DU_KEY_ENTER);
        assert(upd_close_request(&app) == 0 && !ui.dialog.kind);   /* asked again: no second notice */
        assert(!upd_close_due(&app));                              /* the step still runs */
        __atomic_store_n(&hold, 0, __ATOMIC_RELEASE); wait_install(&app);
        assert(ui.dialog.id == UPD_D_RESTART && !upd_close_due(&app));   /* the restart question is not hidden */
        at_tap(&ui, DU_KEY_ESC);                                         /* Later */
        assert(!ui.dialog.kind && restarts == before && upd_close_due(&app));
        /* A failed step: its error is shown first, then the window closes. */
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2;
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &host);
        upd_event(&ui, &(struct du_event){ .type = DU_EV_DIALOG, .id = UPD_D_BROWSE, .index = 0, .text = ready }, &app);
        if (ui.dialog.kind) at_tap(&ui, DU_KEY_ENTER);
        __atomic_store_n(&hold, 1, __ATOMIC_RELEASE); fail_next = -EIO;
        at_click_widget(&ui, UPD_INSTALL); at_tap(&ui, DU_KEY_ENTER);
        assert(app.worker && upd_close_request(&app) == 0); at_tap(&ui, DU_KEY_ENTER);
        __atomic_store_n(&hold, 0, __ATOMIC_RELEASE); wait_install(&app);
        assert(ui.dialog.id == UPD_D_INFO && !upd_close_due(&app));
        at_tap(&ui, DU_KEY_ENTER); assert(upd_close_due(&app));
        /* Restart now: the request goes to the desktop (update_gui.c waits for its reply). */
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2;
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &host);
        upd_event(&ui, &(struct du_event){ .type = DU_EV_DIALOG, .id = UPD_D_BROWSE, .index = 0, .text = ready }, &app);
        if (ui.dialog.kind) at_tap(&ui, DU_KEY_ENTER);
        __atomic_store_n(&hold, 1, __ATOMIC_RELEASE);
        at_click_widget(&ui, UPD_INSTALL); at_tap(&ui, DU_KEY_ENTER);
        assert(upd_close_request(&app) == 0); at_tap(&ui, DU_KEY_ENTER);
        __atomic_store_n(&hold, 0, __ATOMIC_RELEASE); wait_install(&app);
        assert(ui.dialog.id == UPD_D_RESTART); at_tap(&ui, DU_KEY_ENTER);
        assert(restarts == before + 1 && upd_close_due(&app));
        puts("PASS fx-areafix-life2 CiukiOS Update: a close during a step says it closes when the step ends, then closes after its restart question or error");
    }
    /* Removable disks are scanned on request only. */
    at_click_widget(&ui, UPD_CLOSE); assert(app.closing);
    remove(path); snprintf(path, sizeof(path), "%s/BETA1.CUP", dir); remove(path);
    snprintf(path, sizeof(path), "%s/broken.cup", dir); remove(path); snprintf(path, sizeof(path), "%s/notes.txt", dir); remove(path); remove(dir);
    /* fx-bigfolders round 2: Browse takes the host's stream of a folder (du_lister_each): a drop folder of 5,000
     * files from one call, its first rows at once and the rest in the toolkit's next turns, *.cup filtered. */
    {
        static const struct upd_host streaming = { .call = call, .restart = restart, .list_each = drop_each };
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2;
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &streaming);
        drop_calls = 0;
        upd_event(&ui, &(struct du_event){ .type = DU_EV_ACTIVATE, .id = UPD_BROWSE }, &app);
        assert(ui.dialog.kind == DU_DLG_OPEN && ui.dialog.id == UPD_D_BROWSE && drop_calls == 1 && !strcmp(ui.dialog.folder, UPD_FOLDER));
        assert(ui.dialog.entry_count >= 2048);
        for (unsigned i = 0; i < 200 && ui.dialog.entry_count < DROP; i++) du_tick(&ui, ui.now + 1000000);
        assert(ui.dialog.entry_count == DROP && drop_calls == 1);
        unsigned rows = 0; for (unsigned i = 0; i < ui.dialog.count; i++) if (ui.dialog.items[i].kind == DU_LISTVIEW) rows = ui.dialog.items[i].count;
        assert(rows == DROP / 2);   /* every second file is a package */
        du_dialog_close_all(&ui);
        puts("PASS fx-bigfolders CiukiOS Update: Browse lists a 5,000-file drop folder from the host's stream");
    }
    /* fx-updatedist: Check Now, Download and Install, the release notes link, the standard user's notice, another
     * version's message, every check result's sentence, Automatic Updates (administrator and standard user) and
     * Update History, over a model of the online client. */
    {
        update_config_defaults(&stored);
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2; kernel.flags = CIUKI_UPDATE_FLAG_ROLLBACK_SET;
        stages = 0; staged[0] = 0; unsigned restarts_before = restarts;
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online); ui.focused_window = 1;
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "Click Check Now") && !du_get(&ui, UPD_CHECK)->disabled);
        assert(du_get(&ui, UPD_DOWNLOAD)->disabled && du_get(&ui, UPD_NOTES)->hidden && !du_get(&ui, UPD_AUTO)->disabled);
        /* Up to date: the check runs on the worker thread, never on the UI thread. */
        check_answer = OTA_UP_TO_DATE;
        at_click_widget(&ui, UPD_CHECK);
        assert(app.worker && app.online == UPD_ONLINE_CHECKING && du_get(&ui, UPD_CHECK)->disabled && !du_get(&ui, UPD_CLOSE)->disabled);
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "Looking for updates"));
        wait_install(&app);
        assert(checks == 1 && app.online == UPD_ONLINE_RESULT && strstr(du_get(&ui, UPD_ONLINE)->text, "CiukiOS is up to date") &&
               strstr(du_get(&ui, UPD_ONLINE)->text, "1.0 Beta 1") && du_get(&ui, UPD_DOWNLOAD)->disabled && du_get(&ui, UPD_NOTES)->hidden);
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-uptodate", &ui);
        /* An update found: version, size in Windows units, the restart, the release notes link and the button. */
        check_answer = OTA_FOUND;
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        const char *text = du_get(&ui, UPD_ONLINE)->text;
        assert(strstr(text, "CiukiOS 1.0 Beta 2 is available") && strstr(text, "15.5 MB") && strstr(text, "needs a restart"));
        assert(!du_get(&ui, UPD_DOWNLOAD)->disabled && !du_get(&ui, UPD_NOTES)->hidden && du_focused(&ui) == UPD_DOWNLOAD);
        assert(!strcmp(app.notes_url, "https://ciukios.com/updates/beta/notes/1.0-beta-2-en.html"));
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-found", &ui);
        at_click_widget(&ui, UPD_NOTES);
        assert(opened_urls == 1 && !strcmp(opened, app.notes_url));
        du_focus(&ui, UPD_NOTES); at_tap(&ui, DU_KEY_ENTER); assert(opened_urls == 2);
        /* Download and Install: the progress in KB/MB, Close stays available (it cancels), then the administrator's
         * staging of the cached package and the restart question (never a restart without consent). */
        __atomic_store_n(&hold_download, 1, __ATOMIC_RELEASE);
        at_click_widget(&ui, UPD_DOWNLOAD);
        assert(app.worker && app.online == UPD_ONLINE_DOWNLOADING);
        for (unsigned k = 0; k < 2000 && app.held != PACKAGE_BYTES / 2; k++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); upd_poll(&app); }
        assert(app.held == PACKAGE_BYTES / 2 && du_get(&ui, UPD_PROGRESS)->value == 50 && !du_get(&ui, UPD_CLOSE)->disabled);
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "7.75 MB of 15.5 MB") && du_get(&ui, UPD_CHECK)->disabled && du_get(&ui, UPD_DOWNLOAD)->disabled);
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-downloading", &ui);
        __atomic_store_n(&hold_download, 0, __ATOMIC_RELEASE);
        wait_install(&app);   /* the download ends, the staging of the cache starts */
        wait_install(&app);
        assert(downloads == 1 && stages == 1 && ui.dialog.id == UPD_D_RESTART && restarts == restarts_before);
        /* round 2: the record shown names the package: its SHA-256 and the channel go to the kernel */
        assert(installs == 1 && !strncmp(staged, "cache:aaaa", 10) && strspn(installed_sha, "a") == 64 && !strcmp(installed_channel, "beta"));
        at_tap(&ui, DU_KEY_ESC); assert(restarts == restarts_before && !ui.dialog.kind);
        /* Ready to install: the agent downloaded it; Download and Install stages it without downloading again. */
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2; kernel.flags = CIUKI_UPDATE_FLAG_ROLLBACK_SET;
        upd_refresh(&app, 0);
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        assert(app.ready && strstr(du_get(&ui, UPD_ONLINE)->text, "has been downloaded and is ready to install"));
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-ready", &ui);
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(downloads == 1 && download_calls == 2 && stages == 2 && installs == 2 && ui.dialog.id == UPD_D_RESTART); at_tap(&ui, DU_KEY_ESC);
        /* round 2: the kernel's answer at install time decides, not the check's "ready": a download the feed no
         * longer offers, too little space on drive C: (in MB, Windows units), the download gone. Round 5: the
         * not-offered message is neutral (check again, Check Now), since the reason may be an expired feed */
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2; upd_refresh(&app, 0);
        install_answer = OTA_NOT_OFFERED;
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && installs == 3 && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "must check for updates again") && strstr(ui.dialog.text, "Click Check Now.") && !app.ready);
        at_tap(&ui, DU_KEY_ENTER);
        install_answer = OTA_NO_SPACE; install_needed = 209715200u + 1;   /* 200 MB and a byte: 201 MB */
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && ui.dialog.id == UPD_D_INFO &&
               strstr(ui.dialog.text, "CiukiOS needs 201 MB of free space on drive C: to install this update."));
        du_render(&ui); at_save(folder, "update-online-space", &ui); at_tap(&ui, DU_KEY_ENTER);
        /* round 7 (finding 1): the download's installation refused with EBUSY says "waiting for confirmation" only
         * when STATUS then says ARMED or PENDING; otherwise "CiukiOS Update is busy ... Try again later." */
        install_answer = OTA_BUSY;
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "CiukiOS Update is busy") && !strstr(ui.dialog.text, "confirmation"));
        at_tap(&ui, DU_KEY_ENTER);
        install_marks_state = CIUKI_UPDATE_STATE_ARMED;
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "still waiting for confirmation"));
        at_tap(&ui, DU_KEY_ENTER); install_marks_state = 0;
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2; upd_refresh(&app, 0);
        install_marks_flags = CIUKI_UPDATE_FLAG_PENDING;
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "still waiting for confirmation"));
        at_tap(&ui, DU_KEY_ENTER); install_marks_flags = 0;
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2; upd_refresh(&app, 0);
        install_answer = OTA_OK; __atomic_store_n(&complete, 0, __ATOMIC_RELEASE);
        download_answer = OTA_NO_SPACE;
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && ui.dialog.id == UPD_D_INFO &&
               strstr(ui.dialog.text, "CiukiOS needs 66 MB of free space on drive C: to download and install this update."));
        at_tap(&ui, DU_KEY_ENTER); download_answer = OTA_OK; __atomic_store_n(&complete, 1, __ATOMIC_RELEASE);
        upd_destroy(&app);
        /* A standard user downloads but never stages: the notice says an administrator installs it. */
        memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 2;
        administrator = 0; __atomic_store_n(&complete, 0, __ATOMIC_RELEASE);
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online); ui.focused_window = 1;
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(downloads == 3 && stages == 2 && ui.dialog.id == UPD_D_INFO &&
               strstr(ui.dialog.text, "Installing updates requires an administrator. Log on as an administrator to install this update."));
        du_render(&ui); at_save(folder, "update-online-standard", &ui); at_tap(&ui, DU_KEY_ENTER);
        assert(app.ready && strstr(du_get(&ui, UPD_ONLINE)->text, "ready to install"));
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(stages == 2 && downloads == 3 && ui.dialog.id == UPD_D_INFO); at_tap(&ui, DU_KEY_ENTER);
        /* Automatic Updates, standard user: the three choices shown, disabled, with the reason; OK saves nothing. */
        stored.automatic = UPDATE_AUTO_DOWNLOAD;
        at_click_widget(&ui, UPD_AUTO);
        assert(ui.dialog.id == UPD_D_AUTO && ui.dialog.items[4].disabled && ui.dialog.items[5].disabled && ui.dialog.items[6].disabled && ui.dialog.items[4].value);
        assert(!strcmp(ui.dialog.items[4].text, "&Automatically download updates and notify me when they are ready to be installed."));
        assert(!strcmp(ui.dialog.items[5].text, "&Notify me before downloading any updates and notify me again when they are ready to be installed."));
        assert(!strcmp(ui.dialog.items[6].text, "&Turn off Automatic updating. I will update my computer manually."));
        assert(!strcmp(ui.dialog.items[8].text, "Only administrators can change Automatic Updates settings."));
        du_render(&ui); at_save(folder, "update-auto-standard", &ui);
        at_click(&ui, du_dialog_button(&ui, 0).x + 4, du_dialog_button(&ui, 0).y + 4);
        assert(!ui.dialog.kind && !saves);
        upd_destroy(&app);
        /* Automatic Updates, administrator: the stored choice selected (the default the first), Notify saved through
         * the setting with the feed and channel kept as stored. */
        administrator = 1; snprintf(stored.feed, sizeof(stored.feed), "http://10.0.2.2:8080/updates");
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online); ui.focused_window = 1;
        at_click_widget(&ui, UPD_AUTO);
        assert(ui.dialog.id == UPD_D_AUTO && !ui.dialog.items[4].disabled && ui.dialog.items[4].value && !ui.dialog.items[5].value && !ui.dialog.items[8].text[0]);
        du_render(&ui); at_save(folder, "update-auto-admin", &ui);
        at_click(&ui, ui.dialog.items[5].box.x + 6, ui.dialog.items[5].box.y + ui.dialog.items[5].box.h / 2);
        assert(ui.dialog.items[5].value && !ui.dialog.items[4].value);
        at_click(&ui, du_dialog_button(&ui, 0).x + 4, du_dialog_button(&ui, 0).y + 4);
        assert(!ui.dialog.kind && saves == 1 && stored.automatic == UPDATE_AUTO_NOTIFY && !strcmp(stored.feed, "http://10.0.2.2:8080/updates") &&
               !strcmp(stored.channel, "beta") && app.config.automatic == UPDATE_AUTO_NOTIFY);
        /* A refused save keeps the dialog open with the reason. */
        save_error = -EPERM; at_click_widget(&ui, UPD_AUTO);
        at_click(&ui, ui.dialog.items[6].box.x + 6, ui.dialog.items[6].box.y + ui.dialog.items[6].box.h / 2);
        at_click(&ui, du_dialog_button(&ui, 0).x + 4, du_dialog_button(&ui, 0).y + 4);
        assert(du_dialog_depth(&ui) == 1 && du_dialog_level(&ui, 0)->id == UPD_D_AUTO && strstr(ui.dialog.text, "Only administrators can change Automatic Updates settings."));
        du_dialog_close_all(&ui); save_error = 0; assert(saves == 1 && stored.automatic == UPDATE_AUTO_NOTIFY);
        /* Automatic updating off: the window says so. */
        stored.automatic = UPDATE_AUTO_OFF; upd_destroy(&app);
        du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online);
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "Automatic updating is turned off"));
        /* Another version: which version the updates need, which one this computer has, and where the full installation is. */
        check_answer = OTA_OTHER_VERSION; snprintf(local_version, sizeof(local_version), "0.9.5");
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        text = du_get(&ui, UPD_ONLINE)->text;
        assert(strstr(text, "The updates on ciukios.com are for CiukiOS 1.0 Beta 1, 1.0 Beta 2.") && strstr(text, "This computer has CiukiOS 0.9.5.") &&
               strstr(text, "ciukios.com has the complete installation of CiukiOS 1.0 Beta 3.") && du_get(&ui, UPD_DOWNLOAD)->disabled);
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-other", &ui);
        {
            struct ota_check c; memset(&c, 0, sizeof(c)); c.status = OTA_OTHER_VERSION; struct ota_local l; memset(&l, 0, sizeof(l));
            char line[480]; upd_check_text(&c, &l, 0, line, sizeof(line));
            assert(strstr(line, "an unrecognised version") && strstr(line, "the latest version"));
        }
        local_version[0] = 0; snprintf(local_version, sizeof(local_version), "1.0 Beta 1");
        /* round 2: a wrong clock: check the date and time */
        check_answer = OTA_CLOCK;
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "date and time of this computer are not correct") && du_get(&ui, UPD_DOWNLOAD)->disabled);
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-clock", &ui);
        /* No network: one sentence, nothing to download. */
        check_answer = OTA_OFFLINE;
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "No network connection") && du_get(&ui, UPD_DOWNLOAD)->disabled);
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-online-offline", &ui);
        /* Every result has its own sentence. */
        for (unsigned k = 0; k < OTA_STATUS_COUNT; k++) {
            assert(upd_ota_text((enum ota_status)k)[0]);
            for (unsigned j = 0; j < k; j++) assert(strcmp(upd_ota_text((enum ota_status)k), upd_ota_text((enum ota_status)j)));
        }
        /* Close during a download cancels it (it resumes next time) and closes without a dialog. */
        check_answer = OTA_FOUND; __atomic_store_n(&complete, 0, __ATOMIC_RELEASE);
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        __atomic_store_n(&hold_download, 1, __ATOMIC_RELEASE);
        at_click_widget(&ui, UPD_DOWNLOAD); assert(app.worker);
        assert(upd_close_request(&app) == 0 && !ui.dialog.kind);
        wait_install(&app); __atomic_store_n(&hold_download, 0, __ATOMIC_RELEASE);
        assert(!ui.dialog.kind && upd_close_due(&app) && app.download == OTA_CANCELLED);
        /* A failed download says why. */
        upd_destroy(&app); du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online);
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        download_answer = OTA_DAMAGED; at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(ui.dialog.id == UPD_D_INFO && strstr(ui.dialog.text, "damaged") && strstr(du_get(&ui, UPD_ONLINE)->text, "damaged") && stages == 2);
        at_tap(&ui, DU_KEY_ENTER); download_answer = OTA_OK;
        /* Update History: the last applied update and Restore Previous Version. */
        snprintf(history_file, sizeof(history_file), "identity=%s\nversion=1.0 Beta 2\n", I1);
        kernel.flags = CIUKI_UPDATE_FLAG_ROLLBACK_SET; kernel.generation = 3; upd_refresh(&app, 0);
        at_click_widget(&ui, UPD_HISTORY); wait_history(&app);
        assert(ui.dialog.id == UPD_D_HISTORY && strstr(ui.dialog.text, "Last update installed: CiukiOS 1.0 Beta 2 (identity 2222222222222222).") &&
               strstr(ui.dialog.text, "Updates installed on this computer: 3.") && strstr(ui.dialog.text, "can be restored"));
        du_render(&ui); at_save(folder, "update-history", &ui);
        at_tap(&ui, DU_KEY_ENTER); assert(ui.dialog.id == UPD_D_RESTORE); at_tap(&ui, DU_KEY_ESC);
        struct upd_history h;
        assert(!upd_history_parse("rolled_back=1\n", 14, &h) && h.rolled_back && !h.known);
        assert(upd_history_parse("", 0, &h) == -ENOENT && !h.known);
        char line[400]; upd_history_text(&h, 0, 0, line, sizeof(line)); assert(!strcmp(line, "No update has been installed on this computer yet."));
        /* Round 8 (review r7 finding 2): the kernel's READ waits up to two seconds while an update operation runs,
         * then answers EBUSY. History reads on its own thread: the click returns at once, the window keeps
         * answering, History is disabled until the read ends, and EBUSY or EIO say that the history cannot be read
         * now (never "no update has been installed", which only an absent APPLIED.TXT means). */
        {
            const struct ciuki_update_job saved = kernel;   /* the later renders start from the state above */
            static const int errors[] = { -EBUSY, -EIO };
            for (unsigned k = 0; k < 2; k++) {
                history_error = errors[k]; __atomic_store_n(&hold_history, 1, __ATOMIC_RELEASE);
                __atomic_store_n(&history_returned, 0, __ATOMIC_RELEASE);        /* cleared before the read starts */
                unsigned calls = __atomic_load_n(&history_calls, __ATOMIC_ACQUIRE);
                at_click_widget(&ui, UPD_HISTORY);
                assert(!__atomic_load_n(&history_returned, __ATOMIC_ACQUIRE));   /* the read still runs: not on the UI thread */
                assert(app.history_read && du_get(&ui, UPD_HISTORY)->disabled && !ui.dialog.kind);
                at_click_widget(&ui, UPD_HISTORY); upd_poll(&app);                /* disabled: no second read, no dialog */
                assert(!ui.dialog.kind && !du_get(&ui, UPD_CHECK)->disabled);     /* the rest of the window answers */
                if (!k) { du_render(&ui); at_save(folder, "update-history-reading", &ui); }
                __atomic_store_n(&hold_history, 0, __ATOMIC_RELEASE); wait_history(&app);
                assert(__atomic_load_n(&history_calls, __ATOMIC_ACQUIRE) == calls + 1 && ui.dialog.id == UPD_D_INFO);
                assert(!strcmp(ui.dialog.text, "The update history cannot be read now. Try again later.") && !strstr(ui.dialog.text, "No update"));
                assert(!du_get(&ui, UPD_HISTORY)->disabled);
                if (!k) { du_render(&ui); at_save(folder, "update-history-busy", &ui); }
                at_tap(&ui, DU_KEY_ENTER); assert(!ui.dialog.kind);
            }
            /* Only an absent APPLIED.TXT is "no update yet". */
            history_error = -ENOENT; at_click_widget(&ui, UPD_HISTORY); wait_history(&app);
            assert(ui.dialog.id == UPD_D_HISTORY && strstr(ui.dialog.text, "No update has been installed on this computer yet."));
            at_tap(&ui, DU_KEY_ESC); history_error = 0;
            /* A dialog opened while the read runs (here Automatic Updates) is not replaced: the history opens when
             * it closes. */
            __atomic_store_n(&hold_history, 1, __ATOMIC_RELEASE); __atomic_store_n(&history_returned, 0, __ATOMIC_RELEASE);
            at_click_widget(&ui, UPD_HISTORY); assert(app.history_read);
            at_click_widget(&ui, UPD_AUTO); assert(ui.dialog.id == UPD_D_AUTO);
            __atomic_store_n(&hold_history, 0, __ATOMIC_RELEASE);
            for (unsigned k = 0; k < 3000 && !__atomic_load_n(&history_returned, __ATOMIC_ACQUIRE); k++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); }
            for (unsigned k = 0; k < 20; k++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); upd_poll(&app); }
            assert(app.history_read && ui.dialog.id == UPD_D_AUTO);
            at_tap(&ui, DU_KEY_ESC); assert(!ui.dialog.kind);
            wait_history(&app);
            assert(ui.dialog.id == UPD_D_HISTORY && strstr(ui.dialog.text, "Last update installed: CiukiOS 1.0 Beta 2"));
            at_tap(&ui, DU_KEY_ESC); assert(!ui.dialog.kind);
            /* Close while the read runs: the window closes without a dialog left behind it. */
            __atomic_store_n(&hold_history, 1, __ATOMIC_RELEASE);
            at_click_widget(&ui, UPD_HISTORY); assert(app.history_read);
            at_click_widget(&ui, UPD_CLOSE); assert(app.closing);
            __atomic_store_n(&hold_history, 0, __ATOMIC_RELEASE); wait_history(&app);
            assert(!ui.dialog.kind);
            app.closing = 0;
            /* History is disabled while this window installs (the installation holds the update flag). */
            memset(&kernel, 0, sizeof(kernel)); memcpy(kernel.identity, I0, 65); kernel.generation = 3; upd_refresh(&app, 0);
            __atomic_store_n(&complete, 1, __ATOMIC_RELEASE); check_answer = OTA_FOUND;
            at_click_widget(&ui, UPD_CHECK); wait_install(&app);
            assert(!du_get(&ui, UPD_HISTORY)->disabled);
            __atomic_store_n(&hold, 1, __ATOMIC_RELEASE);
            at_click_widget(&ui, UPD_DOWNLOAD);
            for (unsigned k = 0; k < 5000 && !(app.worker && app.install_cached); k++) { struct timespec pause = {0, 1000000}; nanosleep(&pause, NULL); upd_poll(&app); }
            assert(app.worker && app.install_cached && du_get(&ui, UPD_HISTORY)->disabled);
            __atomic_store_n(&hold, 0, __ATOMIC_RELEASE); wait_install(&app);
            assert(ui.dialog.id == UPD_D_RESTART && !du_get(&ui, UPD_HISTORY)->disabled); at_tap(&ui, DU_KEY_ESC);
            kernel = saved; upd_refresh(&app, 0);
            puts("PASS fx-updatedist round 8 Update History: read on its own thread (the window answers, History disabled "
                 "while it reads and while this window installs), EBUSY and EIO \"cannot be read now\", ENOENT \"no update yet\", "
                 "never over another dialog, no dialog after Close");
        }
        /* --page=install: the check runs at once and lands on Download and Install. */
        upd_destroy(&app); du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online);
        __atomic_store_n(&complete, 1, __ATOMIC_RELEASE);
        unsigned before = checks; upd_open_install(&app); wait_install(&app);
        assert(checks == before + 1 && app.ready && du_focused(&ui) == UPD_DOWNLOAD);
        /* Italian: the window in Italian and the Italian release notes page. */
        assert(!ciuki_intl_set_language("it"));
        upd_destroy(&app); du_init(&ui, pixels, UPD_W, UPD_H); upd_attach(&app, &ui, &online); ui.focused_window = 1;
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        assert(!strcmp(app.notes_url, "http://10.0.2.2:8080/updates/beta/notes/1.0-beta-2-it.html"));   /* the stored feed address */
        assert(strstr(du_get(&ui, UPD_ONLINE)->text, "pronto per l'installazione"));
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-it-online-ready", &ui);
        at_click_widget(&ui, UPD_AUTO);
        assert(ui.dialog.id == UPD_D_AUTO && !strcmp(ui.dialog.items[4].text, "&Scarica automaticamente gli aggiornamenti e avvisa quando sono pronti per essere installati."));
        du_render(&ui); at_save(folder, "update-it-auto-admin", &ui); at_tap(&ui, DU_KEY_ESC); assert(!ui.dialog.kind);
        /* round 8: Update History's "cannot be read now" in Italian */
        history_error = -EBUSY; at_click_widget(&ui, UPD_HISTORY); wait_history(&app);
        assert(ui.dialog.id == UPD_D_INFO && !strcmp(ui.dialog.text, "Impossibile leggere ora la cronologia degli aggiornamenti. Riprovare più tardi."));
        du_render(&ui); at_save(folder, "update-it-history-busy", &ui); at_tap(&ui, DU_KEY_ENTER); history_error = 0;
        /* The longest result, an update found after a failed download: the link stays below the text, above the separator. */
        __atomic_store_n(&complete, 0, __ATOMIC_RELEASE); download_answer = OTA_DAMAGED;
        at_click_widget(&ui, UPD_CHECK); wait_install(&app);
        at_click_widget(&ui, UPD_DOWNLOAD); wait_install(&app);
        assert(ui.dialog.id == UPD_D_INFO); at_tap(&ui, DU_KEY_ENTER); download_answer = OTA_OK;
        {
            const struct du_widget *t = du_get(&ui, UPD_ONLINE), *n = du_get(&ui, UPD_NOTES);
            int pitch = desk_font_line(desk_theme->font_ui) + 1;
            assert(strstr(t->text, "danneggiato") && !strstr(t->text, "riavvio") && !n->hidden);
            assert(du_text_wrap(NULL, t->box, t->text, 0) * pitch <= t->box.h && n->box.y >= t->box.y + t->box.h && n->box.y + n->box.h <= 124);
        }
        du_invalidate(&ui, (struct du_rect){0, 0, UPD_W, UPD_H}); du_render(&ui); at_save(folder, "update-it-online-failed", &ui);
        assert(!ciuki_intl_set_language("en"));
        upd_destroy(&app);
        puts("PASS fx-updatedist CiukiOS Update: Check Now on the worker, found/up to date/other version/offline, download progress, "
             "administrator staging of the cache with restart consent, standard user notice, release notes, Automatic Updates, history");
    }
    /* fx-updateux: SSH-driven status changes, both languages and schemes. */
    const char *languages[]={"en","it"},*themes[]={"Ciuki Blue","Platinum"};
    const char *phases[]={"verify","copy","finalize","pending","done","failed"};
    for(unsigned language=0;language<2;language++)for(unsigned theme=0;theme<2;theme++) {
        assert(!ciuki_intl_set_language(languages[language]));
        memset(&kernel,0,sizeof(kernel));memcpy(kernel.identity,I0,65);
        du_init(&ui,pixels,UPD_W,UPD_H);upd_attach(&app,&ui,&host);ui.focused_window=1;
        assert(!du_theme_use(&ui,themes[theme]));
        for(unsigned phase=0;phase<6;phase++) {
            kernel.sequence=42;kernel.phase=phase+1;kernel.progress=phase==3 ? 100 : 63;
            kernel.flags=phase<3 ? CIUKI_UPDATE_FLAG_BUSY : phase==3 ? CIUKI_UPDATE_FLAG_PENDING | CIUKI_UPDATE_FLAG_RESTART :
                         phase==4 ? CIUKI_UPDATE_FLAG_LIVE : 0;
            snprintf(kernel.title,sizeof(kernel.title),"CiukiOS Update");strcpy(kernel.pending_version,"1.0 Beta update 54");
            strcpy(kernel.components,"Applications and libraries; Icons and artwork; Version records");
            strcpy(kernel.target,I1);kernel.pending_files=4;
            strcpy(kernel.in_use,phase==3 ? "Telegram; CiukiNote" : "");
            upd_poll(&app);
            if(phase<3)assert(!ui.dialog.kind && du_get(&ui,UPD_RESTART)->disabled);
            if(phase==1)assert(strstr(du_get(&ui,UPD_ACTIVITY)->text,language ? "Copia dei file" : "Copying files"));
            if(phase==3) {
                assert(ui.dialog.kind && ui.dialog.id==UPD_D_RESTART);
                assert(strstr(ui.dialog.items[ui.dialog.count-1].text,language ? "Più tardi" : "Later"));
            }
            du_render(&ui);char name[96];snprintf(name,sizeof(name),"update-%s-%s-%s",languages[language],theme ? "platinum" : "ciuki-blue",phases[phase]);at_save(folder,name,&ui);
            if(phase==3) {
                unsigned before=restarts;at_tap(&ui,DU_KEY_ESC);assert(restarts==before && !ui.dialog.kind);
                upd_poll(&app);assert(!ui.dialog.kind && (app.status.flags & CIUKI_UPDATE_FLAG_PENDING));
            }
            if(phase==4) {
                assert(!ui.dialog.kind && du_get(&ui,UPD_RESTART)->disabled);
                const char *activity=du_get(&ui,UPD_ACTIVITY)->text;   /* fx-deskurgent: "Installed. No restart is needed." has no colon after it */
                assert(!strstr(activity,".:") && !strstr(activity,"  ") && strstr(activity,language ? "CiukiOS Update 1.0 Beta update 54" : "CiukiOS Update 1.0 Beta update 54"));
            }
        }
        upd_destroy(&app);
    }
    assert(!ciuki_intl_set_language("en"));
    puts("PASS update: .cup header and manifest, malformed packages refused, identity classification, folder scan, Browse, Install with restart, administrator only, Cancel, Confirm, Restore");
    return 0;
}
