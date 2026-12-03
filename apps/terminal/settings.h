/* SPDX-License-Identifier: MIT
 * fx-sshcmd round 2 (docs/design/ssh-admin.md section 4 and 5.7): SETTINGS,
 * the command over the Control Panel's per-user preferences (the user's own
 * desktop.cfg, written with the desktop's own cfg_parse/cfg_format and the
 * applets' model functions), and the same-user console bridge
 * (apps/desktop/console_bridge.h): when the user of this session is the user
 * of the ACTIVE console session, a change is applied live by the console
 * desktop (its DESK_SETTINGS_RELOAD path, the Windows WM_SETTINGCHANGE
 * broadcast), START and a windowed ciuki-run open in the console session, and
 * the console desktop carries out stand-by, hibernate and log off. Otherwise
 * per-user settings are saved in this user's profile and apply at the next
 * logon; console launches and power actions are refused with the reason. */
#ifndef CIUKI_TERMINAL_SETTINGS_H
#define CIUKI_TERMINAL_SETTINGS_H
#include "terminal.h"
#include <stddef.h>
#include <stdint.h>

/* Who is at the console, as system call 101 REMOTE_SESSION_QUERY reports it. */
struct term_console_state {
    uint32_t self_uid;            /* this process's credential */
    uint32_t console_session_id;  /* 0: nobody logged on at the console */
    uint32_t console_uid;         /* CIUKI_UID_INVALID (0xffffffff) when nobody */
    uint32_t console_state;       /* fx-sshfix L5: CIUKI_SECURITY_CONSOLE_TRUSTED while locked or at the
                                   * logon screen, _USER while the desktop shows, 0 unknown */
    char user[64];                /* this session's account name (USER), for messages */
};
struct sound_scheme;   /* apps/desktop/sounds.h */
struct pp_config;      /* apps/desktop/power_policy.h */
struct pp_machine;     /* apps/desktop/power_policy.h */
/* One bridge request/reply (wire: console_bridge.h). */
struct desk_bridge_request;
struct desk_bridge_reply;
/* Providers of the settings module; term_host.settings. All optional. */
struct term_settings_host {
    void *ctx;
    /* 0 or -errno. */
    int (*console)(void *, struct term_console_state *);
    /* One bridge exchange with the console desktop (connect, send, wait for
     * the reply); 0 with *reply filled (reply->result is the desktop's
     * answer), or a negative transport error. */
    int (*bridge)(void *, uint32_t console_session_id, const struct desk_bridge_request *, struct desk_bridge_reply *);
    /* This user's desktop.cfg path (CIUKI_PROFILE_SETTINGS); NULL: none. */
    const char *(*profile_settings)(void *);
    /* Whole-file read/write of a settings file (cfg_read_at/cfg_write_at
     * on CiukiOS); 0 or -errno; read: -ENOENT when the file does not exist. */
    int (*read_file)(void *, const char *path, char *out, size_t cap, size_t *length);
    int (*write_file)(void *, const char *path, const char *text, size_t length);
    /* The user's sound scheme, the Control Panel's Sounds storage:
     * TERM_SOUNDS_LOAD sound_load_at, TERM_SOUNDS_SAVE sound_save_at,
     * TERM_SOUNDS_SCHEME sound_scheme_in(LOAD, name). 0 or -errno. */
    int (*sounds)(void *, int operation, const char *name, struct sound_scheme *);
};
#define TERM_SOUNDS_LOAD 0
#define TERM_SOUNDS_SAVE 1
#define TERM_SOUNDS_SCHEME 2

/* Sets one key of one applet (SETTINGS applet SET key=value): 0 or -errno.
 * Prints the result line: "The setting is applied." (same user at the
 * console, through the bridge) or "The setting is saved and applies the next
 * time <user> logs on." */
int term_settings_set(struct terminal *, const char *applet, const char *key, const char *value);
/* Reads one key (the stored value, as SETTINGS applet GET key prints it). */
int term_settings_get(struct terminal *, const char *applet, const char *key, char *out, size_t cap);
/* The per-user power schemes (Power Management's power_* lines in the
 * user's desktop.cfg): load = pp_defaults + pp_load, 0 or -errno; store =
 * pp_store, then applied as term_settings_set does but printing nothing:
 * 0 applied live, 1 saved for the next logon, or -errno. */
int term_settings_power_load(struct terminal *, struct pp_config *);
int term_settings_power_store(struct terminal *, const struct pp_config *);
/* fx-sshfix round 3 (lead decision 3): the machine's power settings,
 * C:\SYSTEM\SETTINGS\power.cfg (power buttons, lid and "Enable
 * hibernation"), through the SYSTEM setting service (admin_system.h
 * setting_read/write; administrators write, the kernel refuses everyone else
 * with EPERM). load: 0 (a missing or damaged file gives the defaults, as the
 * desktop reads it) or -errno (-ENOSYS without the service). save: 0 or
 * -errno; a record without power_hibernate first takes this user's own value
 * (pp_machine_migrate: the one-time migration from the administrator who
 * writes it). hibernate: the effective "Enable hibernation" - the machine's
 * once power.cfg has it, else this user's own (before the migration). */
int term_power_machine_load(struct terminal *, struct pp_machine *);
int term_power_machine_save(struct terminal *, struct pp_machine *);
int term_power_hibernate_enabled(struct terminal *);
/* Saves the machine's "Enable hibernation" (POWERCFG /HIBERNATE, SETTINGS
 * power SET hibernate=) and says so; 0, 1 (refused: not an administrator,
 * the reason printed) or -errno. */
int term_power_hibernate_set(struct terminal *, int enabled);
/* A console desktop power action through the bridge (same user only):
 * 0, -ENOENT nobody logged on at the console (reason printed only for
 * LOGOFF: SHUTDOWN uses the kernel path for stand-by then), -EACCES another
 * user is (reason printed), or the desktop's -errno. */
#define TERM_CONSOLE_STANDBY 1
#define TERM_CONSOLE_HIBERNATE 2
#define TERM_CONSOLE_LOGOFF 3
/* fx-sshfix round 3: OR'ed into STANDBY/HIBERNATE (SHUTDOWN /F): programs
 * are not asked (console_bridge.h DESK_BRIDGE_POWER_FORCE). */
#define TERM_CONSOLE_FORCE 0x100
int term_console_power(struct terminal *, unsigned action);
/* START program [file] and a windowed program through the bridge (console
 * session launch, the Start menu's path): the desktop's pid or -errno. */
int term_console_launch(struct terminal *, const char *program, const char *argument);
/* ciuki-run: Run's registered-program argv path; no file/path rewriting. */
int term_console_launch_args(struct terminal *, const char *program, const char *const *args, unsigned count);
/* AUDIO VOLUME/MUTE through the bridge: 0 or -errno. */
int term_console_volume(struct terminal *, uint32_t left, uint32_t right, uint32_t mute);
#endif
