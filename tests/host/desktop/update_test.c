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
static int call(void *ctx, struct ciuki_update_job *j)
{
    (void)ctx; assert(j->version == CIUKI_UPDATE_VERSION && j->size == sizeof(*j));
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
static const struct upd_host host = { NULL, call, restart, NULL, NULL };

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
    snprintf(path, sizeof(path), "%s/beta2.cup", dir);
    upd_event(&ui, &(struct du_event){ .type = DU_EV_DIALOG, .id = UPD_D_BROWSE, .index = 0, .text = path }, &app);
    assert(app.count == 2 && app.selected == 1 && app.packages[1].state == UPD_READY && !du_get(&ui, UPD_INSTALL)->disabled);
    assert(strstr(app.details, "3 files") && strstr(app.details, "12 KB"));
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
    /* Removable disks are scanned on request only. */
    at_click_widget(&ui, UPD_CLOSE); assert(app.closing);
    remove(path); snprintf(path, sizeof(path), "%s/BETA1.CUP", dir); remove(path);
    snprintf(path, sizeof(path), "%s/broken.cup", dir); remove(path); snprintf(path, sizeof(path), "%s/notes.txt", dir); remove(path); remove(dir);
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
            if(phase==4)assert(!ui.dialog.kind && du_get(&ui,UPD_RESTART)->disabled);
        }
        upd_destroy(&app);
    }
    assert(!ciuki_intl_set_language("en"));
    puts("PASS update: .cup header and manifest, malformed packages refused, identity classification, folder scan, Browse, Install with restart, administrator only, Cancel, Confirm, Restore");
    return 0;
}
