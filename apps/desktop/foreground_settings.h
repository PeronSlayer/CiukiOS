/* SPDX-License-Identifier: MIT
 * fx-xprocwin round 3: the foreground lock settings where Windows keeps them.
 *
 * SystemParametersInfo SPI_SETFOREGROUNDLOCKTIMEOUT (0x2001) and
 * SPI_SETFOREGROUNDFLASHCOUNT (0x2005) with SPIF_UPDATEINIFILE store the
 * values in the user's hive, HKCU\Control Panel\Desktop (Windows 2000
 * Registry Reference: ForegroundLockTimeout, REG_DWORD, milliseconds,
 * default 200000; ForegroundFlashCount, REG_DWORD, default 3), and Windows
 * reads them from there when the user logs on. The desktop owns the lock
 * (apps/desktop/client.c desk_fg_allowed) and keeps the values in
 * desktop.cfg too (foreground_lock_timeout, foreground_flash_count); this
 * header mirrors them to the registry and reads them back at logon, so a
 * program or a .reg file that writes the registry values directly (as
 * tweaking tools do on Windows) is honoured at the next logon.
 *
 * Header-only, on the w32srv registry records through the caller's exchange
 * function (explorer_settings.h desk_explorer_call): the desktop passes
 * desk_w32_exchange from its registry job (desktop.c fg_registry_service),
 * never from the frame thread. */
#ifndef CIUKI_DESKTOP_FOREGROUND_SETTINGS_H
#define CIUKI_DESKTOP_FOREGROUND_SETTINGS_H
#include "explorer_settings.h"

#define DESK_FG_REGISTRY_KEY "Control Panel\\Desktop"                   /* l10n-ignore: registry key */
#define DESK_FG_REGISTRY_TIMEOUT "ForegroundLockTimeout"
#define DESK_FG_REGISTRY_FLASH "ForegroundFlashCount"
#define DESK_FG_REGISTRY_TIMEOUT_MAX 0x7fffffffu   /* the desktop's clamp (client.c DESK_FG_SET_TIMEOUT) */
#define DESK_FG_REGISTRY_FLASH_MAX 1000u
#define DESK_FG_REGISTRY_HAS_TIMEOUT 1u           /* the bits of struct desk_fg_registry.present and a write mask */
#define DESK_FG_REGISTRY_HAS_FLASH 2u

struct desk_fg_registry {
    uint32_t timeout_ms;    /* ForegroundLockTimeout, milliseconds */
    uint32_t flash_count;   /* ForegroundFlashCount */
    unsigned present;       /* DESK_FG_REGISTRY_HAS_*: the values the store holds (read) */
};

/* Reads the values the user's hive holds into v (present marks them, clamped
 * to the desktop's ranges; a value of another shape is not one). 0 read
 * (possibly none present), -EPIPE/-ENOSYS the registry cannot be reached,
 * other -errno it refused. */
static inline int desk_fg_registry_read(desk_explorer_exchange x, struct desk_fg_registry *v)
{
    v->present = 0;
    uint32_t key = 0, value = 0;
    int e = desk_explorer_key(x, W32R_OPEN, DESK_FG_REGISTRY_KEY, &key);
    if (e == -ENOENT) return 0;
    if (e) return e;
    int t = desk_explorer_dword(x, key, DESK_FG_REGISTRY_TIMEOUT, &value);
    if (!t) {
        v->timeout_ms = value > DESK_FG_REGISTRY_TIMEOUT_MAX ? DESK_FG_REGISTRY_TIMEOUT_MAX : value;
        v->present |= DESK_FG_REGISTRY_HAS_TIMEOUT;
    }
    int f = t < 0 ? t : desk_explorer_dword(x, key, DESK_FG_REGISTRY_FLASH, &value);
    if (!f) {
        v->flash_count = value > DESK_FG_REGISTRY_FLASH_MAX ? DESK_FG_REGISTRY_FLASH_MAX : value;
        v->present |= DESK_FG_REGISTRY_HAS_FLASH;
    }
    desk_explorer_close(x, key);
    return t < 0 ? t : f < 0 ? f : 0;
}
/* Writes the values mask selects (DESK_FG_REGISTRY_HAS_*) as REG_DWORD,
 * creating the key. 0 or the first -errno. */
static inline int desk_fg_registry_write(desk_explorer_exchange x, const struct desk_fg_registry *v, unsigned mask)
{
    if (!(mask & (DESK_FG_REGISTRY_HAS_TIMEOUT | DESK_FG_REGISTRY_HAS_FLASH))) return 0;
    uint32_t key = 0;
    int e = desk_explorer_key(x, W32R_CREATE, DESK_FG_REGISTRY_KEY, &key);
    if (e) return e;
    if (mask & DESK_FG_REGISTRY_HAS_TIMEOUT) e = desk_explorer_set_dword(x, key, DESK_FG_REGISTRY_TIMEOUT, v->timeout_ms);
    if (!e && (mask & DESK_FG_REGISTRY_HAS_FLASH)) e = desk_explorer_set_dword(x, key, DESK_FG_REGISTRY_FLASH, v->flash_count);
    desk_explorer_close(x, key);
    return e;
}
#endif
