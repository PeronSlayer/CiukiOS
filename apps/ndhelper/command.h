/* fx-ndis round 13: the command line Device Manager gives ndhelper.exe, the
 * isolated Win32 process that runs an INF's device co-installers (lead
 * decision 1; docs/design/ndis-driver-pack-install.md, "Round 13").
 *
 *   ndhelper.exe install TOKEN INSTANCE INF DLL ENTRY PHASES [DLL ENTRY PHASES]...
 *   ndhelper.exe remove TOKEN INSTANCE DLL ENTRY PHASES [DLL ENTRY PHASES]...
 *
 * TOKEN: the 32 lowercase hex digits of the REGISTRY broker's capture join
 * token. INSTANCE: the device instance ID (dp_instance_id). INF: the
 * Win32 path of the package INF. DLL ENTRY: each CoInstallers32 entry in
 * registration order, the Win32 path of the verified private copy of the
 * DLL and its exported entry point, PHASES the one digit 1-3 of its
 * NDP_HELPER_* bits (round 14, lead decision 8: 1 registered by the
 * DDInstall.CoInstallers section, 2 written by DDInstall's own AddReg, 3
 * both). remove (round 14, lead decision 5): the installed device's
 * co-installers for DIF_REMOVE, from their installed DIRID 11 copies; no
 * INF (the removal selects no driver). Arguments are separated by spaces or
 * tabs; an argument holding a space is enclosed in double quotes. No
 * argument contains a double quote (Windows file names and the entry
 * points exclude it), so no escape is needed or accepted. ANSI (the system
 * code page), as GetCommandLineA returns it. Freestanding: used by the
 * Win32 helper and by Device Manager (apps/control) and host tests.
 *
 * fx-ndis round 31 (lead decision 3): a network component's notify object
 * (Microsoft "Adding Registry Values for a Notify Object": Ndi\ClsID and
 * Ndi\ComponentDll) runs in the same process:
 *
 *   ndhelper.exe notify TOKEN DLL CLSID LIST
 *   ndhelper.exe unnotify TOKEN DLL CLSID LIST
 *
 * DLL: the Win32 path of the notify object's DLL; CLSID: its class
 * ("{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}"); LIST: the Win32 path of the
 * component list (netcfg_list.h). notify runs the installation sequence,
 * unnotify the removal (netcfg.h).
 *
 * fx-ndis round 32: the same object for the Network control panel's
 * Properties and for Device Manager's removal of a component it installed:
 *
 *   ndhelper.exe properties TOKEN DLL CLSID LIST [ADAPTER]
 *   ndhelper.exe deinstall TOKEN DLL CLSID LIST COMPONENT
 *
 * ADAPTER: the instance GUID of the adapter whose LAN connection the pages
 * are shown for (optional); COMPONENT: the instance GUID of the component
 * (a virtual adapter of the list) being removed.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NDHELPER_COMMAND_H
#define CIUKI_NDHELPER_COMMAND_H
#include <stddef.h>
#include <stdint.h>
#define NDH_HELPERS 8u
#define NDH_PATH 260u          /* MAX_PATH, terminator included */
#define NDH_ENTRY 64u
#define NDH_INSTANCE 96u
#define NDH_TOKEN 16u
#define NDH_COMMAND 4096u      /* the longest command line built or accepted */
struct ndh_command {
    uint8_t token[NDH_TOKEN];
    char instance[NDH_INSTANCE], inf[NDH_PATH];   /* inf empty for remove */
    unsigned count, removal;
    char dll[NDH_HELPERS][NDH_PATH], entry[NDH_HELPERS][NDH_ENTRY];
    uint32_t phase[NDH_HELPERS];                  /* NDP_HELPER_* bits, 1-3 */
    /* Round 31: 1 notify, 2 unnotify (dll[0], count 1); 0 a co-installer run.
     * Round 32: 3 properties (target: the adapter GUID or empty), 4
     * deinstall (target: the component GUID). */
    unsigned notify;
    char clsid[40], list[NDH_PATH], target[40];
};
/* Parse a whole command line (its first argument is the program). 0, or a
 * nonzero NDH_BAD_* reason; the record is complete only on 0. */
enum { NDH_OK = 0, NDH_BAD_SYNTAX, NDH_BAD_VERB, NDH_BAD_TOKEN, NDH_BAD_ARGUMENT, NDH_BAD_COUNT };
int ndh_parse(const char *line, struct ndh_command *out);
/* Build the command line for program (the helper's Win32 path). Returns
 * its length, or 0 when an argument is malformed or out is too small. */
size_t ndh_format(const char *program, const struct ndh_command *c, char *out, size_t cap);
#endif
