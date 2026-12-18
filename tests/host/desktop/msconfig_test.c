/* fx-bc-acc1 SY-9: System Configuration's Signature Verification and Version Conflicts pages through the real
 * toolkit, over a drive fixture: system search, a folder search with a pattern, SIGVERIF.TXT, the VCM list and a
 * restore. Kernel recovery calls are stubs (no boot status record). SPDX-License-Identifier: MIT
 * usage: msconfig_test renders-dir */
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include "msconfig.h"
#include "acc_test.h"
#include <ciuki/recovery.h>
#include <ciuki/sha256.h>

int ciuki_recovery_status(struct ciuki_recovery_status *s) { memset(s, 0, sizeof(*s)); errno = ENOSYS; return -1; }
int ciuki_recovery_configure(uint8_t d, uint8_t r) { (void)d; (void)r; errno = ENOSYS; return -1; }
int ciuki_recovery_enable(uint8_t c) { (void)c; errno = ENOSYS; return -1; }
int rc_list(const char *root, struct rc_backup *out, unsigned max) { (void)root; (void)out; (void)max; return 0; }
int rc_backup(const char *root, const char *comment, int64_t now, bool started, struct rc_backup *made)
{ (void)root; (void)comment; (void)now; (void)started; (void)made; return -EPERM; }

static char drive[512];
static void put(const char *p, const char *text)
{ char f[700]; snprintf(f, sizeof(f), "%s%s", drive, p); FILE *o = fopen(f, "wb"); assert(o); fputs(text, o); fclose(o); }
static void folder(const char *p) { char f[700]; snprintf(f, sizeof(f), "%s%s", drive, p); mkdir(f, 0755); }
static void hex_of(const char *text, char hex[65])
{ struct sha256_ctx c; uint8_t d[32]; sha256_init(&c); sha256_update(&c, text, strlen(text)); sha256_final(&c, d); sha256_hex(d, hex); }

int main(int argc, char **argv)
{
    const char *renders = argc > 1 ? argv[1] : NULL;
    const char *tmp = getenv("TMPDIR");
    snprintf(drive, sizeof(drive), "%s/msconfig-drive", tmp ? tmp : ".");
    mkdir(drive, 0755);
    folder("/System"); folder("/Programs"); folder("/WINDOWS"); folder("/WINDOWS/SYSTEM"); folder("/Documents");
    char a[65], b[65], list[300];
    hex_of("kernel", a); hex_of("desktop", b);
    snprintf(list, sizeof(list), "%s 6 /System/VMM.ELF\n%s 7 /Programs/desktop\n", a, b);
    put("/System/SFC.LST", list); put("/System/VMM.ELF", "kernel"); put("/Programs/desktop", "desktop!");
    put("/Programs/tool", "foreign"); put("/Documents/letter.dll", "x"); put("/Documents/notes.txt", "y");
    put("/WINDOWS/SYSTEM/MSVCRT.DLL", "newer");
    assert(!vcm_record(drive, "/WINDOWS/SYSTEM/MSVCRT.DLL", "6.0.8397.0", "5.0.0.7128", 1762880000));
    put("/WINDOWS/SYSTEM/MSVCRT.DLL", "older");

    static uint32_t pixels[MC_W * MC_H]; static struct du_ui ui; static struct msconfig_app app;
    du_init(&ui, pixels, MC_W, MC_H); ui.focused_window = 1;
    app.root = drive;
    msconfig_attach(&app, &ui);
    struct du_widget *tabs = du_get(&ui, MC_TABS);
    assert(tabs->count == 6 && !strcmp(tabs->items[4].text[0], "Signature Verification") && !strcmp(tabs->items[5].text[0], "Version Conflicts"));
    /* every tab label fits the strip */
    du_render(&ui);
    du_post(&ui, DU_EV_SELECT, MC_TABS, 4);
    assert(!du_get(&ui, MC_S_START)->hidden && du_get(&ui, MC_T_SFC_SCAN)->hidden && du_get(&ui, MC_S_SYSTEM)->value && du_get(&ui, MC_S_FOLDER)->disabled);
    at_click_widget(&ui, MC_S_START);
    struct du_widget *results = du_get(&ui, MC_S_LIST);
    assert(app.sv.scanned == 3 && app.sv.signed_files == 1 && results->count == 2);
    assert(strstr(du_get(&ui, MC_STATUS)->text, "3 files scanned: 1 signed, 2 not signed"));
    int modified = !strcmp(results->items[0].text[0], "/Programs/desktop") ? 0 : 1;
    assert(!strcmp(results->items[modified].text[1], "Modified after signing"));
    du_render(&ui); at_save(renders, "msconfig-sigverif", &ui);
    char log[700]; snprintf(log, sizeof(log), "%s%s", drive, SV_LOG); assert(!access(log, R_OK));
    /* Look for other files: a folder and a type */
    at_click_widget(&ui, MC_S_OTHER);
    assert(!app.sv_options.system && !du_get(&ui, MC_S_FOLDER)->disabled);
    struct du_widget *pattern = du_get(&ui, MC_S_PATTERN); snprintf(pattern->text, sizeof(pattern->text), "*.dll");
    at_click_widget(&ui, MC_S_START);
    assert(app.sv.scanned == 1 && results->count == 1 && !strcmp(results->items[0].text[0], "/Documents/letter.dll"));
    struct du_widget *path = du_get(&ui, MC_S_FOLDER); snprintf(path->text, sizeof(path->text), "Documents");
    at_click_widget(&ui, MC_S_START);
    assert(strstr(du_get(&ui, MC_STATUS)->text, "starts with /"));
    /* fx-updatedist round 8 (review r7 finding 2): the update record cannot be read now (here a folder entry in place
     * of APPLIED.TXT: a read error, as the kernel's READ answering EBUSY or EIO on CiukiOS). The catalogue's trust
     * is unknown, not a mismatch: no file is trusted and the status says to try again later. */
    folder("/System/Update"); folder("/System/Update/APPLIED.TXT");
    snprintf(path->text, sizeof(path->text), "/");
    at_click_widget(&ui, MC_S_SYSTEM); at_click_widget(&ui, MC_S_START);
    assert(app.sv_options.system && app.sv.catalog == SV_CATALOG_UNKNOWN && app.sv.scanned == 3 && !app.sv.signed_files);
    assert(strstr(du_get(&ui, MC_STATUS)->text,
                  "3 files scanned. The system catalog could not be checked now: no file is trusted. Try again later."));
    {
        char d[700];
        snprintf(d, sizeof(d), "%s/System/Update/APPLIED.TXT", drive); assert(!rmdir(d));
        snprintf(d, sizeof(d), "%s/System/Update", drive); assert(!rmdir(d));
    }
    /* back to the search above, so the later frames start from the same window */
    at_click_widget(&ui, MC_S_OTHER); snprintf(path->text, sizeof(path->text), "Documents");
    at_click_widget(&ui, MC_S_START);
    assert(!app.sv_options.system && strstr(du_get(&ui, MC_STATUS)->text, "starts with /"));
    puts("PASS fx-updatedist round 8 System Configuration: an unreadable update record says that the system catalog "
         "could not be checked now");
    /* Version Conflicts: the kept newer file is listed and restored */
    du_post(&ui, DU_EV_SELECT, MC_TABS, 5);
    struct du_widget *conflicts = du_get(&ui, MC_V_LIST);
    assert(conflicts->count == 1 && !strcmp(conflicts->items[0].text[0], "/WINDOWS/SYSTEM/MSVCRT.DLL") &&
           !strcmp(conflicts->items[0].text[1], "6.0.8397.0") && !strcmp(conflicts->items[0].text[2], "5.0.0.7128"));
    assert(!du_get(&ui, MC_V_RESTORE)->disabled && du_get(&ui, MC_S_START)->hidden);
    du_render(&ui); at_save(renders, "msconfig-vcm", &ui);
    at_click_widget(&ui, MC_V_RESTORE);
    assert(strstr(du_get(&ui, MC_STATUS)->text, "was restored") && !strcmp(conflicts->items[0].text[1], "5.0.0.7128"));
    char text[16] = {0}; char f[700]; snprintf(f, sizeof(f), "%s/WINDOWS/SYSTEM/MSVCRT.DLL", drive);
    FILE *in = fopen(f, "rb"); assert(in && fread(text, 1, sizeof(text) - 1, in) == 5); fclose(in); assert(!strcmp(text, "newer"));
    msconfig_free(&app);
    puts("PASS fx-bc-acc1 msconfig Signature Verification and Version Conflicts pages");
    return 0;
}
