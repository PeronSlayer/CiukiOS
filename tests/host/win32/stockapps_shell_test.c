/* SPDX-License-Identifier: MIT -- production broker/defaults/ShellExecute. */
#include "installers/host.h"
#include "../../../apps/w32srv/stockapps_defaults.inc"
#include <assert.h>
#include <stdio.h>
#include <string.h>
extern LONG RegOpenKeyA(DWORD, const char *, DWORD *);
extern LONG RegQueryValueExA(DWORD, const char *, DWORD *, DWORD *, void *, DWORD *);
extern LONG RegDeleteValueA(DWORD, const char *);
extern LONG RegDeleteKeyA(DWORD, const char *);
extern LONG RegCloseKey(DWORD);
extern HANDLE W32API ShellExecuteA(HANDLE, const char *, const char *, const char *, const char *, int);
extern void host_registry_reboot(void);
extern unsigned host_spawn_failures;
extern DWORD host_spawn_error;
#define HKLM 0x80000002u
static int query(const char *key, char value[260])
{
    DWORD h, type = 0, n = 260;
    LONG e = RegOpenKeyA(HKLM, key, &h);
    if (e) return (int)e;
    e = RegQueryValueExA(h, "", 0, &type, value, &n);
    assert(!RegCloseKey(h));
    if (!e) assert(type == 1 && n && !value[n - 1]);
    return (int)e;
}
static void remove_default(const char *key)
{
    DWORD h; assert(!RegOpenKeyA(HKLM, key, &h));
    assert(!RegDeleteValueA(h, "") && !RegCloseKey(h));
}
int main(int argc, char **argv)
{
    assert(argc == 2); host_init(argv[1]);
    char value[260];
    for (unsigned i = 0; i < sizeof(stockapps_defaults) / sizeof(*stockapps_defaults); i++) {
        const char *key = stockapps_defaults[i].key;
        assert(!query(key, value) && !strcmp(value, stockapps_defaults[i].value));
        const char *name = strrchr(key, '\\') + 1;
        /* Fail ordinary search: the second CreateProcess must come from
         * the real ShellExecute App Paths fallback, not this adapter. */
        host_spawn_failures = 1; host_spawn_error = 2;
        const char *args = "/p \"C:\\Team17\\Worms Armageddon\\readme.rtf\"";
        assert((uintptr_t)ShellExecuteA(0, "open", name, args, 0, 1) > 32);
        assert(!host_spawn_failures && !strcmp(host_last_exe, value));
        char command[1024]; snprintf(command, sizeof(command), "\"%s\" %s", value, args);
        assert(!strcmp(host_last_command, command));
    }
    puts("PASS all stock App Paths defaults and production ShellExecute lookups/quoted arguments");
    const char *first = stockapps_defaults[0].key, *second = stockapps_defaults[1].key;
    /* Simulate an existing pre-component hive, with an installer override. */
    assert(!RegDeleteKeyA(HKLM, "Software\\CiukiOS\\Components\\StockApps"));
    remove_default(first); host_registry(second, "", "C:\\Other\\Editor.exe");
    host_registry_reboot();
    assert(!query(first, value) && !strcmp(value, stockapps_defaults[0].value));
    assert(!query(second, value) && !strcmp(value, "C:\\Other\\Editor.exe"));
    remove_default(first); host_registry_reboot();
    assert(query(first, value) == 2);
    assert(!query(second, value) && !strcmp(value, "C:\\Other\\Editor.exe"));
    host_finish();
    puts("PASS persisted hive installation, existing overrides and intentional deletions");
    return 0;
}
