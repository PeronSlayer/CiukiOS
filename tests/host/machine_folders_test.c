/* fx-folderids round 2: the user-mode folder-ID helper
 * (sdk/private/machine_folders.h) on a layout-0 session, a native session,
 * a profile-less process and malformed profile roots.
 * SPDX-License-Identifier: GPL-2.0-only */
#define _POSIX_C_SOURCE 200809L
#include "../../sdk/private/machine_folders.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void session(const char *root)
{
    if (root) assert(!setenv("USERPROFILE", root, 1));
    else assert(!unsetenv("USERPROFILE"));
}

static void layout_zero(void)
{
    char out[96];
    static const char *const roots[] = {NULL, "/Windows/Profiles/Alice", "/CiukiOS/Users/../Bob", "/CiukiOS/Users/",
                                        "/CiukiOS/Users/CON", "/CiukiOS/Users/Al/ice", "/ciukios/users/alice"};
    for (unsigned i = 0; i < sizeof(roots) / sizeof(*roots); i++) {
        session(roots[i]);
        assert(!ciuki_session_native());
        /* The caller's own literal comes back unchanged (same pointer). */
        const char *legacy = "/system/settings/desktop.cfg";
        assert(ciuki_settings_path(legacy, out, sizeof(out)) == legacy);
        legacy = "/System/Logs/SSH.LOG";
        assert(ciuki_logs_path(legacy, out, sizeof(out)) == legacy);
        assert(!strcmp(ciuki_machine_folder(CIUKI_FOLDER_SETTINGS, "/system/settings"), "/system/settings"));
        char path[64] = "/system/settings/dos-game-3.cfg";
        assert(!ciuki_settings_respell(path, sizeof(path)) && !strcmp(path, "/system/settings/dos-game-3.cfg"));
    }
}

static void native(void)
{
    char out[96];
    session("/CiukiOS/Users/Alice Smith");
    assert(ciuki_session_native());
    /* Leaves keep their spelling; the folder is the ID's, any case of the
     * compatibility folder (FAT is case-insensitive). */
    assert(!strcmp(ciuki_settings_path("/system/settings/desktop.cfg", out, sizeof(out)), "/CiukiOS/System/Settings/desktop.cfg"));
    assert(!strcmp(ciuki_settings_path("/System/Settings/SSH/u000003e8/authorized_keys", out, sizeof(out)),
                   "/CiukiOS/System/Settings/SSH/u000003e8/authorized_keys"));
    assert(!strcmp(ciuki_logs_path("/system/logs/BOOT.LOG", out, sizeof(out)), "/CiukiOS/System/Logs/BOOT.LOG"));
    assert(!strcmp(ciuki_logs_path("/System/LOGS/BOOT1.L07", out, sizeof(out)), "/CiukiOS/System/Logs/BOOT1.L07"));
    assert(!strcmp(ciuki_machine_path(CIUKI_FOLDER_SECURITY, "/System/Security/SSH", out, sizeof(out)), "/CiukiOS/System/Security/SSH"));
    /* The folder itself. */
    assert(!strcmp(ciuki_settings_path("/system/settings", out, sizeof(out)), "/CiukiOS/System/Settings"));
    assert(!strcmp(ciuki_machine_folder(CIUKI_FOLDER_LOGS, "/System/Logs"), "/CiukiOS/System/Logs"));
    /* Not inside the folder: unchanged (another folder, a longer name, a
     * personal path, a redirected host folder, the native spelling itself,
     * so a second application is a no-op). */
    static const char *const outside[] = {"/system/settingsX/a.cfg", "/system/settings/", "/system/hwprof.cfg",
                                          "/Windows/Profiles/Alice/Settings/desktop.cfg", "/tmp/fixture/system/settings/a",
                                          "/CiukiOS/System/Settings/desktop.cfg", "system/settings/a", ""};
    for (unsigned i = 0; i < sizeof(outside) / sizeof(*outside); i++)
        assert(ciuki_settings_path(outside[i], out, sizeof(out)) == outside[i]);
    assert(ciuki_settings_path(NULL, out, sizeof(out)) == NULL);
    /* Another folder's ID does not claim a settings path. */
    const char *legacy = "/system/settings/a.cfg";
    assert(ciuki_logs_path(legacy, out, sizeof(out)) == legacy);
    /* Too small an output: the literal, which the layout view still resolves. */
    char small[12];
    assert(ciuki_settings_path(legacy, small, sizeof(small)) == legacy);
    assert(ciuki_settings_path(legacy, NULL, 0) == legacy);
    /* In place. */
    char path[64] = "/system/settings/dos-mode-0123456789abcdef.cfg";
    assert(!ciuki_settings_respell(path, sizeof(path)) && !strcmp(path, "/CiukiOS/System/Settings/dos-mode-0123456789abcdef.cfg"));
    assert(!ciuki_settings_respell(path, sizeof(path)) && !strcmp(path, "/CiukiOS/System/Settings/dos-mode-0123456789abcdef.cfg"));
    char tight[34] = "/system/settings/dos-game-12.cfg";
    assert(ciuki_settings_respell(tight, sizeof(tight)) == -1 && !strcmp(tight, "/system/settings/dos-game-12.cfg"));
    char exact[sizeof("/CiukiOS/System/Settings/x.cfg")] = "/system/settings/x.cfg";
    assert(!ciuki_settings_respell(exact, sizeof(exact)) && !strcmp(exact, "/CiukiOS/System/Settings/x.cfg"));
    /* The leaf of a layout-0 path. */
    assert(!strcmp(ciuki_machine_leaf(CIUKI_FOLDER_SETTINGS, "/SYSTEM/SETTINGS/HOSTS"), "HOSTS"));
    assert(!strcmp(ciuki_machine_leaf(CIUKI_FOLDER_SETTINGS, "/System/Settings"), ""));
    assert(!ciuki_machine_leaf(CIUKI_FOLDER_SETTINGS, "/System/Settings/"));
    assert(!ciuki_machine_leaf(999u, "/System/Settings/a"));
    assert(ciuki_machine_folder(999u, "/x") && !strcmp(ciuki_machine_folder(999u, "/x"), "/x"));
}

int main(void)
{
    layout_zero(); native(); layout_zero();
    puts("PASS machine folders (user mode): layout-0 and profile-less literal unchanged, malformed native roots refused, "
         "native SETTINGS/LOGS/SECURITY spelling, folder itself, outside paths and idempotence, bounds, in-place respell");
    return 0;
}
