/* fx-pointprint continuation 19: per-user printer connections (Windows XP's HKCU\Printers\Connections) merged with the machine
 * printer list, over the production libprint. The machine folder is CP_ROOT (compiled in), the profiles are CP_PROFILES
 * (compiled in); a Standard user is modelled by a machine folder this process may not write (skipped as root).
 * SPDX-License-Identifier: MIT */
#include "../../apps/libprint/print.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char alice[200], bob[200], aqueue[260], machine_printers[260], user_file[300];
static int standard;   /* the machine folder refuses this process */
static void profile(const char *p) { assert(!setenv("USERPROFILE", p, 1)); }
static long file_size(const char *path) { struct stat st; return stat(path, &st) ? -1 : (long)st.st_size; }
static void read_all(const char *path, void *out, size_t n) { FILE *f = fopen(path, "rb"); assert(f && fread(out, 1, n, f) == n); fclose(f); }
static int same_file(const char *path, const unsigned char *copy, size_t n)
{
    unsigned char *now = malloc(n); read_all(path, now, n); int same = !memcmp(now, copy, n); free(now); return same;
}
static void denied(int rc) { assert(rc == -1 && (errno == EACCES || errno == EPERM || errno == EROFS)); }
static void drain(void) { for (unsigned i = 0; i < 40 && cp_service_step(NULL) > 0; i++) {} }
int main(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    snprintf(alice, sizeof(alice), CP_PROFILES "alice"); snprintf(bob, sizeof(bob), CP_PROFILES "bob");
    snprintf(aqueue, sizeof(aqueue), "%s/Settings/Spool", alice);
    snprintf(machine_printers, sizeof(machine_printers), "%s/printers", CP_ROOT);
    snprintf(user_file, sizeof(user_file), "%s/connections", aqueue);
    profile(alice);
    /* The administrator installs the machine printers. */
    assert(!cp_init(NULL));
    unsigned office = CP_PRINTERS; assert(!cp_add_printer(NULL, "Office Laser", "/dev/lpt0", CP_PCL, &office) && office == 1);
    struct cp_config *c = malloc(sizeof(*c)), *d = malloc(sizeof(*c));
    assert(!cp_config_load(NULL, c) && c->default_printer == 0 && c->printers[1].present && !c->printers[8].present);
    /* An earlier version's machine record (the layout is unchanged) loads as it was. */
    struct cp_config_file old; read_all(machine_printers, &old, sizeof(old));
    assert(old.magic == CP_CONFIG_MAGIC && old.version == 1 && old.default_printer == 0 && old.printers[1].present);
    long msize = file_size(machine_printers); assert(msize == (long)sizeof(old));
    unsigned char *machine_copy = malloc((size_t)msize); read_all(machine_printers, machine_copy, (size_t)msize);

    standard = geteuid() != 0;
    if (standard) assert(!chmod(CP_ROOT, 0555));
    /* A Standard user: a connection needs no right on the machine folder; a local printer does. */
    unsigned hp = CP_PRINTERS; assert(!cp_add_connection(NULL, "\\\\SRV\\HP", "\\\\SRV\\HP", CP_TEXT, &hp) && hp == CP_MACHINE_PRINTERS);
    if (standard) denied(cp_add_printer(NULL, "Local by a user", "/dev/lpt1", CP_TEXT, NULL));
    assert(file_size(user_file) == (long)sizeof(struct cp_config_file));
    assert(!cp_config_load(NULL, c) && c->printers[hp].present && !strcmp(c->printers[hp].name, "\\\\SRV\\HP") && c->printers[hp].driver == CP_TEXT);
    assert(c->default_printer == 0 && c->machine_default == 0 && c->user_default == CP_NO_SLOT);   /* the machine default stands */
    assert(cp_add_connection(NULL, "Office Laser", "\\\\SRV\\X", CP_TEXT, NULL) == -1 && errno == EEXIST);   /* names are unique across both lists */
    if (standard) denied(cp_add_printer(NULL, "\\\\SRV\\HP", "/dev/lpt1", CP_TEXT, NULL));   /* the machine lock comes first */
    else assert(cp_add_printer(NULL, "\\\\SRV\\HP", "/dev/lpt1", CP_TEXT, NULL) == -1 && errno == EEXIST);
    assert(same_file(machine_printers, machine_copy, (size_t)msize));
    puts("PASS connection: the user's own list, no right on the machine folder, names unique across both lists");

    /* The default printer is the user's own choice. */
    assert(!cp_set_default(NULL, hp) && !cp_config_load(NULL, c) && c->default_printer == hp);
    assert(!cp_set_default(NULL, office) && !cp_config_load(NULL, c) && c->default_printer == office && c->user_default == office);
    assert(!cp_set_default(NULL, hp) && cp_set_default(NULL, CP_PRINTERS) == -1 && errno == EINVAL && cp_set_default(NULL, 5) == -1 && errno == EINVAL);
    assert(same_file(machine_printers, machine_copy, (size_t)msize));
    profile(bob); assert(!cp_init(NULL) && !cp_config_load(NULL, d) && d->default_printer == 0 && d->printers[1].present && !d->printers[hp].present);
    profile(alice); assert(!cp_config_load(NULL, d) && d->default_printer == hp);
    puts("PASS default: the user's choice, kept in the user's list; another user sees the machine's default and none of these connections");

    /* Per-slot state lives on the slot's side: binding, extension record, offline flag, pause, update. */
    uint8_t digest[32]; memset(digest, 0x5a, 32); struct cp_binding g;
    assert(!cp_binding_set(NULL, hp, "\\\\SRV\\HP", digest, "Authored Laser Printer") && !cp_binding_get(NULL, hp, "\\\\SRV\\HP", &g) && !memcmp(g.digest, digest, 32));
    char path[400]; snprintf(path, sizeof(path), "%s/pointprint.bind", aqueue); assert(file_size(path) > 0);
    snprintf(path, sizeof(path), "%s/pointprint.bind", CP_ROOT); assert(file_size(path) < 0);
    if (standard) denied(cp_binding_set(NULL, office, "Office Laser", digest, "m"));
    { /* fx-pointprint c29: a bound printer gets the text as EMF for its driver (no native text rendering); cancelled here. */
      int t = cp_submit_text(NULL, hp, "t", "x", 1, NULL, NULL); assert(t > 0);
      struct cp_job job; assert(!cp_job_read(NULL, (unsigned)t, &job) && job.printer == hp);
      assert(!cp_job_control(NULL, (unsigned)t, CP_CANCEL));
      for (unsigned i = 0; i < 50 && !cp_job_read(NULL, (unsigned)t, &job); i++) assert(cp_service_step(NULL) >= 0);
      assert(cp_job_read(NULL, (unsigned)t, &job) < 0); }
    assert(!cp_binding_clear(NULL, hp) && cp_binding_get(NULL, hp, "\\\\SRV\\HP", &g) == -1 && errno == ENOENT);
    assert(!cp_ext_set(NULL, hp, "\\\\SRV\\HP", "From the server", CP_SOURCE_LOWER));
    struct cp_ext *x = malloc(sizeof(*x)); assert(!cp_ext_load(NULL, x) && !cp_config_load(NULL, c));
    const struct cp_ext_entry *e = cp_ext_for(x, c, hp); assert(e && !strcmp(e->comment, "From the server") && e->source == CP_SOURCE_LOWER && !cp_ext_for(x, c, office));
    if (standard) denied(cp_ext_set(NULL, office, "Office Laser", "no", CP_SOURCE_AUTO));
    assert(!cp_printer_offline(NULL, hp, 1) && cp_printer_is_offline(NULL, hp) == 1 && cp_printer_is_offline(NULL, office) == 0);
    snprintf(path, sizeof(path), "%s/offline%u", aqueue, hp); assert(file_size(path) == 1);
    if (standard) denied(cp_printer_offline(NULL, office, 1));
    assert(!cp_printer_offline(NULL, hp, 0) && cp_printer_is_offline(NULL, hp) == 0);
    assert(!cp_printer_pause(NULL, hp, 1) && !cp_config_load(NULL, c) && c->printers[hp].paused && !c->printers[office].paused);
    if (standard) denied(cp_printer_pause(NULL, office, 1));
    assert(!cp_printer_pause(NULL, hp, 0));
    struct cp_printer edit = c->printers[hp]; snprintf(edit.name, sizeof(edit.name), "HP on SRV");
    assert(!cp_printer_update(NULL, hp, &edit) && !cp_config_load(NULL, c) && !strcmp(c->printers[hp].name, "HP on SRV"));
    snprintf(edit.name, sizeof(edit.name), "Office Laser"); assert(cp_printer_update(NULL, hp, &edit) == -1 && errno == EEXIST);
    snprintf(edit.name, sizeof(edit.name), "\\\\SRV\\HP"); assert(!cp_printer_update(NULL, hp, &edit));
    if (standard) { struct cp_printer other = c->printers[office]; denied(cp_printer_update(NULL, office, &other)); }
    assert(same_file(machine_printers, machine_copy, (size_t)msize));
    puts("PASS per-slot state: binding, comment, offline, pause and update go to the slot's own side; the machine side refuses a Standard user");

    /* Capture Printer Port: a connection can be captured, NET USE creates a connection, earlier records still read. */
    unsigned who = 0;
    assert(!cp_capture_set(NULL, 0, hp) && !cp_capture_get(NULL, 0, &who) && who == hp);
    snprintf(path, sizeof(path), "%s/capture", aqueue); struct cp_capture cap; read_all(path, &cap, sizeof(cap)); assert(cap.magic == CP_CAPTURE_MAGIC && cap.printer[0] == hp && cap.printer[1] == CP_PRINTERS);
    cap = (struct cp_capture){CP_CAPTURE_MAGIC_V1, {3, 8, 5}};   /* an earlier record: 8 meant "no printer" */
    { FILE *f = fopen(path, "wb"); assert(f && fwrite(&cap, 1, sizeof(cap), f) == sizeof(cap) && !fclose(f)); }
    assert(!cp_capture_get(NULL, 0, &who) && who == 3 && !cp_capture_get(NULL, 1, &who) && who == CP_PRINTERS && !cp_capture_get(NULL, 2, &who) && who == 5);
    assert(!cp_capture_connect(NULL, 1, "\\\\SRV\\HP") && !cp_capture_get(NULL, 1, &who) && who == hp);
    assert(!cp_capture_connect(NULL, 2, "\\\\SRV\\OTHER") && !cp_capture_get(NULL, 2, &who) && who == hp + 1);
    assert(!cp_config_load(NULL, c) && !strcmp(c->printers[hp + 1].name, "OTHER") && !strcmp(c->printers[hp + 1].port, "\\\\SRV\\OTHER"));
    assert(same_file(machine_printers, machine_copy, (size_t)msize));
    assert(!cp_capture_set(NULL, 0, CP_PRINTERS) && !cp_capture_set(NULL, 1, CP_PRINTERS) && !cp_capture_set(NULL, 2, CP_PRINTERS));
    puts("PASS capture: a connection is captured, NET USE adds a connection of the user, the earlier record reads with its 'none' of 8");

    /* A document for a connection is queued in the user's queue and delivered by the user's worker. */
    snprintf(path, sizeof(path), "%s/file-connection.prn", alice);
    unsigned fc = CP_PRINTERS; assert(!cp_add_connection(NULL, "File connection", path, CP_TEXT, &fc) && fc == hp + 2);
    int id = cp_submit_raw(NULL, fc, "raw", "abc", 3, NULL, NULL); assert(id > 0);
    drain(); snprintf(path, sizeof(path), "%s/file-connection.prn", alice); assert(file_size(path) == 3);
    assert(!cp_set_default(NULL, fc) && (id = cp_submit_raw(NULL, CP_PRINTERS, "to the default", "xy", 2, NULL, NULL)) > 0); drain();
    assert(file_size(path) == 2);   // a file port holds the last document
    puts("PASS print: the user's worker delivers a document queued for a connection, to the connection's port and as the default");

    /* A damaged user list is an error, an interrupted replacement is not. */
    {
        char backup[320]; snprintf(backup, sizeof(backup), "%s.bak", user_file);
        unsigned char *whole = malloc(sizeof(struct cp_config_file)); read_all(user_file, whole, sizeof(struct cp_config_file));
        assert(!rename(user_file, backup) && !cp_config_load(NULL, c) && c->printers[hp].present);   /* mid-replacement: the backup serves */
        assert(!rename(backup, user_file));
        { FILE *f = fopen(user_file, "wb"); assert(f && fwrite(whole, 1, 100, f) == 100 && !fclose(f)); }
        assert(cp_config_load(NULL, c) == -1);                                                      /* short record: damaged, not empty */
        { FILE *f = fopen(user_file, "wb"); assert(f && fwrite(whole, 1, sizeof(struct cp_config_file), f) == sizeof(struct cp_config_file) && !fclose(f)); }
        whole[0] ^= 0xff; { FILE *f = fopen(user_file, "wb"); assert(f && fwrite(whole, 1, sizeof(struct cp_config_file), f) == sizeof(struct cp_config_file) && !fclose(f)); }
        assert(cp_config_load(NULL, c) == -1 && errno == EINVAL);                                   /* wrong magic */
        whole[0] ^= 0xff; { FILE *f = fopen(user_file, "wb"); assert(f && fwrite(whole, 1, sizeof(struct cp_config_file), f) == sizeof(struct cp_config_file) && !fclose(f)); }
        free(whole);
    }
    assert(!cp_config_load(NULL, c));
    puts("PASS integrity: the backup serves during a replacement; a short or foreign user record is an error, never an empty list");

    /* Deleting: a user deletes the user's own connections, not the machine's. */
    assert(!cp_set_default(NULL, hp));
    for (unsigned k = hp + 2; k >= hp; k--) assert(!cp_remove_printer(NULL, k));
    assert(!cp_config_load(NULL, c) && c->default_printer == 0 && c->printers[0].present && !c->printers[hp].present);   /* the machine default again */
    if (standard) { denied(cp_remove_printer(NULL, office)); denied(cp_remove_printer(NULL, 0)); }
    assert(same_file(machine_printers, machine_copy, (size_t)msize));
    assert(cp_remove_printer(NULL, hp) == -1 && errno == EINVAL);
    puts("PASS delete: a user removes the user's own connections (default falls back to the machine's); machine printers need the machine folder");

    /* fx-pointprint c30: a Standard user's Setup of a machine printer is the user's own preference (Windows XP DevModePerUser):
     * kept in the user's folder, read before the machine default, invisible to other users; an administrator's default goes
     * to the machine folder. */
    {
        unsigned char dm[72] = {0}, got[128]; size_t n = 0; int per_user = -1; char mfile[300], ufile[300];
        strcpy((char *)dm, "Model"); dm[32] = 0x0a; dm[33] = 3; dm[36] = 68; dm[38] = 4; dm[70] = 5;
        snprintf(mfile, sizeof(mfile), "%s/devmode%u", CP_ROOT, office); snprintf(ufile, sizeof(ufile), "%s/devmode-m%u", aqueue, office);
        if (standard) {
            assert(!cp_devmode_set(NULL, office, "Office Laser", dm, sizeof(dm), &per_user) && per_user == 1);
            assert(file_size(ufile) > 0 && file_size(mfile) < 0);
            assert(!cp_devmode_get(NULL, office, "Office Laser", got, sizeof(got), &n) && n == 72 && got[70] == 5);
            profile(bob); assert(cp_devmode_get(NULL, office, "Office Laser", got, sizeof(got), &n) == -1 && errno == ENOENT); profile(alice);
            assert(!chmod(CP_ROOT, 0755));
        }
        dm[70] = 6; per_user = -1;
        assert(!cp_devmode_set(NULL, office, "Office Laser", dm, sizeof(dm), &per_user) && per_user == 0 && file_size(mfile) > 0);
        assert(file_size(ufile) < 0);                                     /* the administrator's own earlier preference is replaced */
        profile(bob); assert(!cp_devmode_get(NULL, office, "Office Laser", got, sizeof(got), &n) && got[70] == 6); profile(alice);
        if (standard) assert(!chmod(CP_ROOT, 0555));
        puts("PASS default DEVMODE: a Standard user's Setup is the user's own preference; an administrator's is the machine default");
    }
    /* fx-pointprint c32 (decision 2): the drivers' PrinterDriverData follow the same rules (prndata<slot> / prndata-m<slot>). */
    {
        unsigned char pd[42] = {'W', '1', '6', 'P', 'D', '1', 0, 0, 1, 0, 0, 0, 16, 0}, got[128]; size_t n = 0; int per_user = -1; char mfile[300], ufile[300];
        memcpy(pd + 14, "Installed Memory", 16); pd[30] = 4; pd[34] = 4; pd[38] = 5;
        snprintf(mfile, sizeof(mfile), "%s/prndata%u", CP_ROOT, office); snprintf(ufile, sizeof(ufile), "%s/prndata-m%u", aqueue, office);
        if (standard) {
            assert(!cp_prndata_set(NULL, office, "Office Laser", pd, sizeof(pd), &per_user) && per_user == 1);
            assert(file_size(ufile) > 0 && file_size(mfile) < 0);
            assert(!cp_prndata_get(NULL, office, "Office Laser", got, sizeof(got), &n) && n == 42 && got[38] == 5);
            profile(bob); assert(cp_prndata_get(NULL, office, "Office Laser", got, sizeof(got), &n) == -1 && errno == ENOENT); profile(alice);
            assert(!chmod(CP_ROOT, 0755));
        }
        pd[38] = 6; per_user = -1;
        assert(!cp_prndata_set(NULL, office, "Office Laser", pd, sizeof(pd), &per_user) && per_user == 0 && file_size(mfile) > 0);
        assert(file_size(ufile) < 0);
        profile(bob); assert(!cp_prndata_get(NULL, office, "Office Laser", got, sizeof(got), &n) && got[38] == 6); profile(alice);
        assert(cp_prndata_set(NULL, office, "Office Laser", "W16PDX", 7, NULL) == -1 && errno == EINVAL);
        if (standard) assert(!chmod(CP_ROOT, 0555));
        puts("PASS c32 PrinterDriverData: a Standard user's driver settings are the user's own; an administrator's are the machine's");
    }

    /* Every printer deleted: the readers and the print path live with an empty list. */
    if (standard) assert(!chmod(CP_ROOT, 0755));
    assert(!cp_remove_printer(NULL, office) && !cp_remove_printer(NULL, 0) && !cp_config_load(NULL, c));
    for (unsigned k = 0; k < CP_PRINTERS; k++) assert(!c->printers[k].present);
    assert(!cp_config_has_default(c) && c->default_printer == 0 && !cp_ext_load(NULL, x) && !cp_ext_for(x, c, 0));
    assert(cp_submit_raw(NULL, CP_PRINTERS, "none", "x", 1, NULL, NULL) == -1 && errno == ENODEV);
    assert(cp_submit_emf(NULL, CP_PRINTERS, "none", "\1\0\0\0", 4, NULL, NULL) == -1 && errno == ENODEV);
    assert(cp_submit_text(NULL, CP_PRINTERS, "none", "x", 1, NULL, NULL) == -1 && errno == ENODEV);
    assert(cp_capture_set(NULL, 0, 0) == -1 && errno == EINVAL && cp_printer_pause(NULL, 0, 1) == -1 && errno == EINVAL && cp_printer_offline(NULL, 0, 1) == -1 && errno == EINVAL);
    assert(cp_service_step(NULL) == 0);
    {char mfile[300]; snprintf(mfile, sizeof(mfile), "%s/devmode%u", CP_ROOT, office); assert(file_size(mfile) < 0);}   /* c30: gone with the printer */
    unsigned back = CP_PRINTERS; assert(!cp_add_printer(NULL, "Installed again", "/dev/lpt0", CP_TEXT, &back) && back == 0 && !cp_config_load(NULL, c) && c->default_printer == 0);
    puts("PASS empty list: no printer and no default are a state; every reader refuses with ENODEV/EINVAL; the first new printer is the default");

    /* A session without a profile keeps both sides in the machine folder (the interim bootstrap session). */
    assert(!unsetenv("USERPROFILE") && !cp_config_load(NULL, c) && c->printers[0].present);
    unsigned boot = CP_PRINTERS; assert(!cp_add_connection(NULL, "Bootstrap connection", "\\\\SRV\\B", CP_TEXT, &boot) && boot == hp && !cp_remove_printer(NULL, boot));
    snprintf(path, sizeof(path), "%s/connections", CP_ROOT); unlink(path);
    free(c); free(d); free(x); free(machine_copy);
    puts("print connections: PASS");
    return 0;
}
