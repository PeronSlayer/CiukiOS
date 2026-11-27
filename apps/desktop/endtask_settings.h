/* SPDX-License-Identifier: MIT
 * fx-endsession round 2: the end-of-session values where Windows keeps them.
 *
 * HKCU\Control Panel\Desktop (Windows 2000 Registry Reference; the same
 * three names in Microsoft KB Q123058 for Windows NT 3.5; no Microsoft text
 * for Windows 95/98 was found, docs/validation/fx-endsession.md):
 *
 *   AutoEndTasks          REG_SZ "0"|"1", default 0. 0: "Processes do not end
 *                         automatically. The system waits until the process
 *                         ends, and, if the process takes more time than the
 *                         value of the HungAppTimeout entry, the End Task
 *                         dialog box appears". 1: "Processes end
 *                         automatically." KB Q123058: "Any non-zero value
 *                         causes End Task to automatically be selected; the
 *                         dialog box is not displayed."
 *   HungAppTimeout        REG_SZ, milliseconds in decimal, default 5000.
 *   WaitToKillAppTimeout  REG_SZ, milliseconds in decimal, default 20000:
 *                         "When the time specified in this entry expires, the
 *                         End Task dialog box appears ... If the value of
 *                         AutoEndTasks is 1, the system ends the process
 *                         automatically."
 *
 * A REG_DWORD of the same name is taken too (ReactOS win32ss/user/winsrv/
 * init.c GetRegIntFromID reads REG_SZ as decimal text and REG_DWORD as is,
 * with these defaults). A value of another shape, or text that does not
 * begin with a decimal number, is not a value: the default stands. Nothing
 * is clamped (Windows does not).
 *
 * Header-only, on the w32srv registry records through the caller's exchange
 * function (explorer_settings.h): the desktop passes desk_w32_exchange from
 * a worker (endtask_registry.inc), never from the frame thread. */
#ifndef CIUKI_DESKTOP_ENDTASK_SETTINGS_H
#define CIUKI_DESKTOP_ENDTASK_SETTINGS_H
#include "explorer_settings.h"
#include "endtask_values.h"

#define DESK_ENDTASK_REGISTRY_KEY "Control Panel\\Desktop"   /* l10n-ignore: registry key */
#define DESK_ENDTASK_AUTO "AutoEndTasks"                     /* l10n-ignore: registry value */
#define DESK_ENDTASK_HUNG "HungAppTimeout"                   /* l10n-ignore: registry value */
#define DESK_ENDTASK_WAIT "WaitToKillAppTimeout"             /* l10n-ignore: registry value */
#define DESK_ENDTASK_HAS_AUTO 1u   /* the bits of struct desk_endtask_registry.present */
#define DESK_ENDTASK_HAS_HUNG 2u
#define DESK_ENDTASK_HAS_WAIT 4u

struct desk_endtask_registry {
    uint32_t auto_end;          /* AutoEndTasks: 0 or 1 */
    uint32_t hung_ms;           /* HungAppTimeout */
    uint32_t wait_to_kill_ms;   /* WaitToKillAppTimeout */
    unsigned present;           /* DESK_ENDTASK_HAS_*: the values the hive holds */
};
#define DESK_ENDTASK_DEFAULTS {0, DESK_ENDTASK_HUNG_DEFAULT_MS, DESK_ENDTASK_WAIT_DEFAULT_MS, 0}

/* One value of handle as a number: 0 and *v, 1 absent or not a number,
 * -errno the registry could not be asked. REG_SZ (type 1): optional blanks,
 * then decimal digits (what follows them is ignored, as
 * RtlUnicodeStringToInteger stops at the first other character); a number
 * too large for 32 bits is UINT32_MAX. REG_DWORD (type 4): its four bytes. */
static inline int desk_endtask_number(desk_explorer_exchange x, uint32_t handle, const char *name, uint32_t *v)
{
    uint8_t bytes[24]; unsigned got = 0; uint32_t type = 0;
    int e = desk_explorer_value(x, handle, name, bytes, sizeof(bytes), &got, &type);
    if (e) return e;
    if (type == 4) {
        if (got != 4) return 1;
        *v = desk_explorer_le32(bytes);
        return 0;
    }
    if (type != 1) return 1;
    unsigned k = 0, digits = 0;
    uint64_t value = 0;
    while (k < got && (bytes[k] == ' ' || bytes[k] == '\t')) k++;
    for (; k < got && bytes[k] >= '0' && bytes[k] <= '9'; k++, digits++)
        if (value <= UINT32_MAX) value = value * 10 + (unsigned)(bytes[k] - '0');
    if (!digits) return 1;
    *v = value > UINT32_MAX ? UINT32_MAX : (uint32_t)value;
    return 0;
}
/* Reads the three values of the user's hive into v, which arrives holding
 * the defaults (DESK_ENDTASK_DEFAULTS) and keeps them for every value the
 * hive does not hold. 0 read (present marks what was found), -EPIPE/-ENOSYS
 * the registry cannot be reached, other -errno it refused; on an error v
 * holds the defaults. */
static inline int desk_endtask_registry_read(desk_explorer_exchange x, struct desk_endtask_registry *v)
{
    *v = (struct desk_endtask_registry)DESK_ENDTASK_DEFAULTS;
    uint32_t key = 0, number = 0;
    int e = desk_explorer_key(x, W32R_OPEN, DESK_ENDTASK_REGISTRY_KEY, &key);
    if (e == -ENOENT) return 0;
    if (e) return e;
    struct desk_endtask_registry found = *v;
    int a = desk_endtask_number(x, key, DESK_ENDTASK_AUTO, &number);
    if (!a) { found.auto_end = number != 0; found.present |= DESK_ENDTASK_HAS_AUTO; }
    int h = a < 0 ? a : desk_endtask_number(x, key, DESK_ENDTASK_HUNG, &number);
    if (!h) { found.hung_ms = number; found.present |= DESK_ENDTASK_HAS_HUNG; }
    int w = h < 0 ? h : desk_endtask_number(x, key, DESK_ENDTASK_WAIT, &number);
    if (!w) { found.wait_to_kill_ms = number; found.present |= DESK_ENDTASK_HAS_WAIT; }
    desk_explorer_close(x, key);
    if (w < 0) return w;
    *v = found;
    return 0;
}
#endif
