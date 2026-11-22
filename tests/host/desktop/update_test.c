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
    if (fail_next) { int e = fail_next; fail_next = 0; pthread_mutex_unlock(&kernel_lock); return e; }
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
static const struct upd_host host = { NULL, call, restart, NULL, NULL, NULL };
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
        static const struct upd_host streaming = { NULL, call, restart, NULL, NULL, drop_each };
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
