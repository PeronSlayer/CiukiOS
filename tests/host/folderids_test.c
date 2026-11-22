/* fx-folderids: the kernel's folder-ID path helper (ciuki/folder_path.h) and
 * its SETTINGS and boot-log shorthands, on a native and a layout-0 volume
 * (folder_fixture.h runs this program once for each layout).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <ciuki/folder_path.h>
#include <ciuki/system_settings.h>
#include <ciuki/bootlog.h>
#include "folder_fixture.h"

static void machine_folders(void)
{
    static const struct { uint32_t id; const char *native, *legacy; } rows[] = {
        {FOLDER_ID_SYSTEM, "/CiukiOS/System", "/System"},
        {FOLDER_ID_COMMANDS, "/CiukiOS/System/Commands", "/Windows/COMMAND"},
        {FOLDER_ID_APPLICATIONS, "/CiukiOS/System/Applications", "/Programs"},
        {FOLDER_ID_SERVICES, "/CiukiOS/System/Services", "/System/Services"},
        {FOLDER_ID_DRIVERS, "/CiukiOS/System/Drivers", "/System/Drivers"},
        {FOLDER_ID_SETTINGS, "/CiukiOS/System/Settings", "/System/Settings"},
        {FOLDER_ID_SECURITY, "/CiukiOS/System/Security", "/System/Security"},
        {FOLDER_ID_REGISTRY, "/CiukiOS/System/Registry", "/System/Registry"},
        {FOLDER_ID_ASSETS, "/CiukiOS/System/Assets", "/System/Assets"},
        {FOLDER_ID_FIRMWARE, "/CiukiOS/System/Firmware", "/System/Firmware"},
        {FOLDER_ID_LOGS, "/CiukiOS/System/Logs", "/System/Logs"},
        {FOLDER_ID_UPDATE, "/CiukiOS/System/Update", "/System/Update"},
        {FOLDER_ID_ROLLBACK, "/CiukiOS/System/Rollback", "/System/Rollback"},
        {FOLDER_ID_DOS, "/CiukiOS/System/DOS", "/System/DOS"},
        {FOLDER_ID_WIN16, "/CiukiOS/System/Win16", "/System/Win16"},
        {FOLDER_ID_WIN32, "/CiukiOS/System/Win32", "/System/Win32"},
    };
    for (unsigned i = 0; i < sizeof(rows) / sizeof(*rows); i++) {
        const char *want = fixture_native() ? rows[i].native : rows[i].legacy;
        assert(!strcmp(folder_machine_path(rows[i].id), want));
        char out[96];
        assert(folder_path(out, sizeof(out), "C:", rows[i].id, "x.cfg"));
        char expected[128];
        snprintf(expected, sizeof(expected), "C:%s/x.cfg", want);
        assert(!strcmp(out, expected));
        assert(folder_dir_path(out, sizeof(out), "C:", rows[i].id));
        snprintf(expected, sizeof(expected), "C:%s", want);
        assert(!strcmp(out, expected));
    }
    /* Unknown IDs and IDs that are not machine folders have no location. */
    assert(!folder_machine_path(0) && !folder_machine_path(999) && !folder_machine_path(5));
    char out[32] = "keep";
    assert(!folder_path(out, sizeof(out), "C:", 999, "x") && !out[0]);
    assert(!folder_dir_path(out, sizeof(out), "C:", 999) && !out[0]);
}

static void bounds(void)
{
    const char *folder = folder_machine_path(FOLDER_ID_SETTINGS);
    size_t full = 2 + strlen(folder) + 1 + strlen("a.cfg");
    char out[160];
    /* Exact fit succeeds; one byte less is refused with an empty result. */
    assert(folder_path(out, full + 1, "C:", FOLDER_ID_SETTINGS, "a.cfg") && strlen(out) == full);
    memset(out, 'x', sizeof(out));
    assert(!folder_path(out, full, "C:", FOLDER_ID_SETTINGS, "a.cfg") && !out[0]);
    assert(!folder_path(out, 1, "C:", FOLDER_ID_SETTINGS, "a.cfg") && !out[0]);
    assert(!folder_path(out, 0, "C:", FOLDER_ID_SETTINGS, "a.cfg"));
    /* A missing, empty or NULL leaf is refused; a NULL drive means none. */
    assert(!folder_path(out, sizeof(out), "C:", FOLDER_ID_SETTINGS, NULL) && !out[0]);
    assert(!folder_path(out, sizeof(out), "C:", FOLDER_ID_SETTINGS, "") && !out[0]);
    assert(folder_path(out, sizeof(out), NULL, FOLDER_ID_SETTINGS, "a.cfg") && out[0] == '/');
    assert(folder_path(out, sizeof(out), "", FOLDER_ID_SETTINGS, "a.cfg") && !strcmp(out, fixture_settings_nodrive("a.cfg")));
    /* folder_dir_path at its boundary. */
    size_t dir = 2 + strlen(folder);
    assert(folder_dir_path(out, dir + 1, "C:", FOLDER_ID_SETTINGS) && strlen(out) == dir);
    assert(!folder_dir_path(out, dir, "C:", FOLDER_ID_SETTINGS) && !out[0]);
    /* Two levels: <folder>/<dir>/<leaf>. */
    assert(folder_path2(out, sizeof(out), "C:", FOLDER_ID_SYSTEM, "Helpdesk", "SFC") &&
           !strcmp(out, fixture_folder(FOLDER_ID_SYSTEM, "Helpdesk/SFC")));
    assert(!folder_path2(out, sizeof(out), "C:", FOLDER_ID_SYSTEM, "", "SFC") && !out[0]);
    assert(!folder_path2(out, sizeof(out), "C:", FOLDER_ID_SYSTEM, "Helpdesk", NULL));
    assert(!folder_path2(out, 8, "C:", FOLDER_ID_SYSTEM, "Helpdesk", "SFC"));
}

static void shorthands(void)
{
    char out[96];
    assert(system_settings_path(out, sizeof(out), "C:", "trial.cfg") && !strcmp(out, fixture_settings("trial.cfg")));
    assert(system_settings_path(out, sizeof(out), "", "ipx.cfg") && !strcmp(out, fixture_settings_nodrive("ipx.cfg")));
    assert(!system_settings_path(out, sizeof(out), "C:", NULL));
    /* The three boot logs are leaves of the LOGS folder. */
    char log[BOOTLOG_PATH_BYTES];
    assert(bootlog_path(log, BOOTLOG_LEAF) && !strcmp(log, fixture_folder(FOLDER_ID_LOGS, "BOOT.LOG")));
    assert(bootlog_path(log, BOOTLOG_PREVIOUS_LEAF) && !strcmp(log, fixture_folder(FOLDER_ID_LOGS, "BOOT1.LOG")));
    assert(bootlog_path(log, BOOTLOG_OLDEST_LEAF) && !strcmp(log, fixture_folder(FOLDER_ID_LOGS, "BOOT2.LOG")));
    /* Round 2: their fx-t23logs segments follow the same rule (one LOGS folder). */
    assert(bootlog_segment_path(log, 0, 1) && !strcmp(log, fixture_folder(FOLDER_ID_LOGS, "BOOT.L01")));
    assert(bootlog_segment_path(log, 1, 7) && !strcmp(log, fixture_folder(FOLDER_ID_LOGS, "BOOT1.L07")));
    assert(bootlog_segment_path(log, 2, BOOTLOG_SEGMENTS) && !strcmp(log, fixture_folder(FOLDER_ID_LOGS, "BOOT2.L12")));
    assert(!bootlog_segment_path(log, 3, 1) && !log[0]);
    assert(!bootlog_segment_path(log, 0, 0) && !log[0]);
    char seg[BOOTLOG_SEGMENT_LEAF_BYTES];
    assert(bootlog_segment_leaf(seg, 2, 99) && !strcmp(seg, "BOOT2.L99") && !bootlog_segment_leaf(seg, 1, 100));
    /* The native spelling is a different folder, never a prefix of the legacy one. */
    assert(system_settings_path(out, sizeof(out), "", "ipx.cfg") && fixture_native() == !strncmp(out, "/CiukiOS/", 9));
}

int main(void)
{
    machine_folders(); bounds(); shorthands();
    printf("folder IDs (%s): 16 machine folders, bounds, SETTINGS, boot-log and segment shorthands PASS\n",
           fixture_native() ? "native layout" : "layout-0 volume");
    return 0;
}
