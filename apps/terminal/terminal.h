/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_TERMINAL_H
#define CIUKI_TERMINAL_H
#include "../libdeskui/deskui.h"
#include "../files/model.h"
/* fx-ntfsbeta round 2: a whole volume label with its NUL (an NTFS label of
 * 32 UTF-16 units is up to 96 UTF-8 bytes; abi.h CIUKI_MEDIA_LABEL_TEXT). */
#define TERM_LABEL 128
#include <time.h>
#define TERM_HISTORY 200
#define TERM_SCROLLBACK 1000
#define TERM_LINE 1024
#define TERM_ARGS 32
#define TERM_CAPTURE (1024u * 1024u)
#define TERM_ENV 64
#define TERM_BATCH_MAX (64u * 1024u)
#define TERM_BATCH_DEPTH 16
#define TERM_STAGES 8
#define TERM_CELL_W 7
#define TERM_CELL_H 16
#define TERM_WIDTH (80 * TERM_CELL_W + 24)
#define TERM_HEIGHT (25 * TERM_CELL_H + 8)
#define TERM_INPUT_QUEUE (4 * DU_TEXT_MAX)
enum term_foreground { TERM_FOREGROUND_NONE, TERM_FOREGROUND_CHILD, TERM_FOREGROUND_PAUSE };
struct lua_State;
struct terminal;
struct ciuki_time_zone;
/* fx-sshcmd round 2: one /? row (admin.c usages[] and each command module's
 * table, terminated by {NULL, NULL}). */
struct term_usage_row { const char *name, *text; };
/* fx-sshcmd round 2: each command module's own providers (its header). */
struct term_users_host;
struct term_system_host;
struct term_settings_host;
/* fx-sshcmd: SYSTEMINFO's facts (term_host.system_info); empty strings and
 * zeros are printed as not available. */
struct term_system_info {
    char host_name[64], os_name[64], os_version[64], build[64], manufacturer[64];
    char cpu_vendor[16], cpu_brand[64], boot_options[128], time_zone[64], user[64];
    uint64_t uptime_ms, boot_time;       /* boot_time: seconds since the epoch, 0 unknown */
    uint64_t total_kb, free_kb;
    uint32_t cpu_family, cpu_model, cpu_stepping;
    char net_driver[17]; uint8_t ipv4[4]; int net_present, net_link;
};
struct ciuki_power_system;
/* Providers return 0 or -errno, except processes (record count). Requests
 * return queue acceptance; desktop results are delivered separately. */
struct term_host {
    struct fm_vfs fs;
    void *ctx;
    int (*net)(void *, struct ciuki_net_state *);
    int (*network_command)(struct terminal *, int, char **);
    int (*mixer)(void *, struct ciuki_mixer_master *);
    int (*volume)(void *, uint32_t, uint32_t, uint32_t);
    int (*processes)(void *, void *, unsigned);
    int (*display)(void *, struct ciuki_display_info *);
    int (*run)(struct terminal *, int, char **);
    int (*registry)(struct terminal *, int, char **);
    int (*format)(void *, int write, struct ciuki_media_format *);
    int (*launch)(void *, const char *, const char *);
    int (*kill)(void *, uint32_t);
    int (*power)(void *, unsigned);
    int (*cwd)(void *, const char *);
    time_t (*now)(void *);
    void (*pump)(void *);
    void (*quit)(void *);
    int (*disktool)(void *, int, char **);
    /* G27 (AX-17), all optional: the DOS attribute bits of a path (R=1 H=2 S=4 A=0x20), the volume
     * label of a drive (0 = A:), and a drive's capacity and free bytes. */
    int (*attributes)(void *, const char *path, uint32_t attributes);
    int (*label_get)(void *, unsigned drive, char out[TERM_LABEL]); /* fx-ntfsbeta round 2: the whole label */
    int (*label_set)(void *, unsigned drive, const char *label);
    int (*space)(void *, unsigned drive, uint64_t *total, uint64_t *free_bytes);
    /* fx-bc-dospipe (AX-17), optional: a DOS program (.EXE/.COM) runs in the
     * desktop's DOS Box with fds[0..2] as its standard input, output and
     * error (desktop DOS_PIPE). dos_run returns a request token (> 0) or
     * -errno; the caller keeps fds open until the request has started.
     * dos_poll returns 0 while the request runs, 1 when it has ended
     * (*status: the INT 21h/4Dh word, or -errno), < 0 for a lost request;
     * *started and *pid tell whether (and which) DOS Box runs it. */
    int (*dos_run)(void *, const int fds[3], const char *program, const char *arguments, const char *directory);
    int (*dos_poll)(void *, int token, int *started, uint32_t *pid, int *status);
    /* fx-sshcmd (console front-end, docs/design/ssh-admin.md), all optional:
     * output is the console stream (NULL in the window: the grid); time_zone
     * is system call 97 as Date/Time Properties uses it (CIUKI_TIME_GET,
     * _SET_ZONE, _SET_LOCAL); system_info fills SYSTEMINFO; remote runs a
     * remote-session command (ciuki-status, ciuki-update, ...) through the
     * SSH session's own shell and returns 1 with *status when it did;
     * audit records an administrative action or a refusal of a remote session. */
    void (*output)(void *, const char *, size_t);
    int (*time_zone)(void *, struct ciuki_time_zone *, uint32_t operation);
    int (*system_info)(void *, struct term_system_info *);
    int (*remote)(struct terminal *, const char *line, int *status);
    void (*audit)(void *, const char *text);
    /* fx-sshcmd round 2: the providers of the command modules (NULL: the
     * module's commands answer that the service is not available). */
    const struct term_users_host *users;       /* admin_users.h */
    const struct term_system_host *system;     /* admin_system.h */
    const struct term_settings_host *settings; /* settings.h */
    /* fx-sshfix round 2 (docs/design/ssh-admin.md 5.9), an administrator's
     * SSH session only (NULL elsewhere): call 73 SYSTEM, the system power
     * manager's Stand by / Hibernate request, valid in every console state
     * (admin_system.c term_power_extra). */
    int (*power_system)(void *, struct ciuki_power_system *);
    /* fx-sshchk round 3 (DIR /X), optional: the 8.3 alias the file system
     * keeps for `path` (ciuki_file_info_get's short_name), 0 or -errno. */
    int (*short_name)(void *, const char *path, char out[16]);
    /* fx-ntfswrite round 3 (COMPACT), optional: compress (nonzero) or
     * uncompress a file or folder in place (ciuki_set_compression; force:
     * compress a file already marked again), 0 or -errno. */
    int (*compression)(void *, const char *path, int compressed, int force);
};
/* fx-sshchk item 7: cmd's completion list between two presses of Tab (core.c). */
struct term_completion_state {
    int active, computer, dirs_only;
    size_t start, end, cursor;
    char parent[FM_PATH], pattern[FM_NAME], folder[FM_PATH], current[FM_NAME], tail[DU_TEXT_MAX], line[DU_TEXT_MAX];
};
struct terminal {
    struct term_host host;
    struct du_ui *ui;
    struct lua_State *lua;
    char cwd[FM_PATH], input[DU_TEXT_MAX], draft[DU_TEXT_MAX];
    char prompt_text[2 * DU_TEXT_MAX + 8], scratch[4][FM_PATH];
    size_t cursor, anchor;
    struct du_selection text_selection;
    char *history[TERM_HISTORY]; unsigned history_count, history_at;
    char *lines[TERM_SCROLLBACK]; unsigned first, count;
    char pending[TERM_LINE + 1]; unsigned used;
    char output_utf8[5]; unsigned output_utf8_used, output_utf8_need;
    unsigned columns, rows, top;
    unsigned view_top, output_serial, updated_serial;
    int follow, busy, interrupted, lua_mode, quit, history_error;
    char *chunk; size_t chunk_length;
    char *capture; size_t captured; int capture_error;
    int selecting, output_focus; size_t selection_a, selection_b;
    unsigned pending_power;
    struct du_menu_item menu_items[5]; struct du_menu menu;
    /* G27: pipes, redirection, environment and batch files (script.c). */
    const char *in_data; size_t in_length;   /* standard input of the command being run */
    int in_finite;                          /* also distinguishes an empty redirected input */
    enum term_foreground foreground;
    char child_input[TERM_INPUT_QUEUE]; size_t child_length;
    int child_eof, child_eof_pending, pause_key;
    int input_secret; /* foreground passwords and remote-echo sessions */
    char saved_input[DU_TEXT_MAX]; size_t saved_cursor, saved_anchor;
    int saved_busy;
    char *env[TERM_ENV]; unsigned env_count;
    int errorlevel, echo_off;
    void *batch; unsigned batch_depth;       /* the running batch file frame, NULL at the prompt */
    /* fx-sshcmd: the window's grid writer and refresh (app.c); NULL in the
     * console front-end. console: no window (cmd, the SSH session). */
    void (*grid_write)(struct terminal *, const char *);
    void (*refresh)(struct terminal *);
    int console;
    struct term_completion_state completion;   /* fx-sshchk item 7 */
    /* The folders searched for a program typed without one when %PATH% is not
     * set in the interpreter (cmd: "C:\\WINDOWS\\COMMAND;C:\\Programs"). Kept
     * out of the environment: children keep the process PATH they inherit. */
    const char *search_path;
};
/* term_command's result for a name that is neither a command nor a program
 * found in the folder or on PATH: the console prints the Windows message
 * and sets ERRORLEVEL 9009 (as cmd.exe); the window keeps its ENOSYS text. */
#define TERM_NOT_RECOGNIZED 9009
int term_run_command(struct terminal *, int, char **);
/* fx-bc-ax8: the Windows command line of a PE started from a native path
 * (quoted as CommandLineToArgvW parses it). 0, -E2BIG or -EINVAL. */
int term_windows_command_line(const char *program, int n, char *const *argv, char *out, size_t cap);
int term_registry_command(struct terminal *, int, char **);
int term_registry_at(struct terminal *, int, char **, const char *directory);
int term_format_command(struct terminal *, int, char **);
int term_network_command(struct terminal *, int, char **);
int term_disktool(struct terminal *, int, char **);
/* fx-sshdisk (diskcmds.c, diskpart.c): DISKPART, CHKDSK, DEFRAG, FSUTIL; 1 when
 * argv[0] is one of them. term_group: "1,234,567" with the catalogued separator. */
int term_diskcmd(struct terminal *, int, char **, int *result);
uint32_t term_disk_serial(unsigned drive);
void term_group(uint64_t value, char *out, size_t cap);
/* fx-sshchk item 7: DIR's date and time column from the regional short-date
 * and time pictures (strftime forms): "21/11/2026  15:16", "11/21/2026  03:16 PM". */
struct tm;
/* fx-sshchk: DIR's date and time column from the Regional Settings pictures
 * (Windows forms: "dd/MM/yyyy", "M/d/yy", "HH:mm:ss", "h:mm:ss tt"). */
size_t term_dir_stamp(const char *date_picture, const char *time_picture, const char *am, const char *pm, const struct tm *, char *out, size_t cap);
/* fx-sshchk round 3 (DIR /Q): a snapshot of the accounts (NULL when the
 * service is unavailable; free() it) and the owner text of uid, as
 * LookupAccountSid names it: "NT AUTHORITY\SYSTEM" for uid 0,
 * "<COMPUTER>\<name>" for an account, "" when unknown. admin_users.c. */
void *term_accounts_snapshot(struct terminal *);
void term_account_owner(struct terminal *, const void *snapshot, uint32_t uid, char *out, size_t cap);
int term_attach(struct terminal *, struct du_ui *, const struct term_host *);
void term_detach(struct terminal *);
void term_write(struct terminal *, const char *);
void term_printf(struct terminal *, const char *, ...);
const char *term_strerror(int); /* strerror text through the terminal catalog */
/* fx-inuse round 2: the new name REN gives `source` (a name, no path) for a
 * template with '?'/'*' (MS-DOS rules per base/extension field, commands.c). */
int term_ren_name(const char *source, const char *mask, char *out, size_t cap);
int term_execute(struct terminal *, const char *);
/* G14 (recovery.c): 1 when the command is SCANREG, SCANDISK, SFC or WIN. */
int term_recovery(struct terminal *, int n, char **argv, int *result);
int term_execute(struct terminal *, const char *);        /* expands %VARIABLES%, then runs pipes, redirection and control commands */
int term_command(struct terminal *, const char *);         /* one command, no pipes or redirection (commands.c) */
int term_parse(char *, char **);                           /* in-place argument split with quotes; count or -errno */
int term_wildcard(const char *pattern, const char *name);
int term_glob(struct terminal *, const char *pattern, char ***names, unsigned *count);   /* matches as typed (basename only without a directory part) */
void term_glob_free(char **names, unsigned count);
int term_extra(struct terminal *, int argc, char **argv, int *result);   /* script.c commands; 1 when argv[0] was one of them */
int term_batch(struct terminal *, const char *path, int argc, char **argv);
const char *term_getenv(const struct terminal *, const char *name);
int term_setenv(struct terminal *, const char *name, const char *value);   /* NULL or empty deletes */
void term_env_free(struct terminal *);
char *term_capture(struct terminal *, const char *, int *);
int term_path(struct terminal *, const char *, char *);
unsigned term_visual_rows(const struct terminal *);
void term_row(const struct terminal *, unsigned, char *, size_t);
void term_submit(struct terminal *);
void term_complete(struct terminal *);
void term_complete_cycle(struct terminal *, int backward);   /* fx-sshchk item 7: Tab / Shift+Tab */
void term_event(struct du_ui *, const struct du_event *, void *);
int term_foreground_begin(struct terminal *, enum term_foreground);
void term_foreground_end(struct terminal *);
int term_pause(struct terminal *);
int term_ask(struct terminal *, const char *prompt, int def);   /* fx-sshcmd: one-key answer (core.c) */
int term_network_password(struct terminal *, char *, size_t);
int term_transfer_file(struct terminal *, int move, const char *source, const char *destination);   /* fx-sshcmd: COPY's path for one file (commands.c) */
/* fx-sshcmd round 2 (admin_system.c): SHUTDOWN /L /H, stand-by and LOGOFF. */
#define TERM_POWER_LOGOFF_SELF 1
#define TERM_POWER_LOGOFF_CONSOLE 2
#define TERM_POWER_STANDBY 3
#define TERM_POWER_HIBERNATE 4
/* fx-sshfix round 3: OR'ed into STANDBY/HIBERNATE by SHUTDOWN /F: programs
 * are not asked first (no PBT_APMQUERYSUSPEND), as Windows' shutdown /f. */
#define TERM_POWER_FORCE 0x100
int term_power_extra(struct terminal *, int action);
int term_history_load(struct terminal *);
void term_history_add(struct terminal *, const char *line);
int term_valid_utf8(const char *);
/* fx-sshcmd (admin.c): the commands added for GUI parity (TASKLIST, TASKKILL,
 * SHUTDOWN switches, SYSTEMINFO, HOSTNAME, TZUTIL, TIME/DATE /T and set,
 * WHOAMI); 1 when argv[0] was one of them. term_usage prints the /? text of
 * any command and returns 1 when it knows the command. */
int term_admin(struct terminal *, int argc, char **argv, int *result);
int term_usage(struct terminal *, const char *name);
/* fx-sshcmd round 2: the command modules (docs/design/ssh-admin.md section 4);
 * each returns 1 when argv[0] (with its subcommand) was one of its commands,
 * and has its /? table. term_admin asks them first.
 *   admin_users.c   NET USER, NET LOCALGROUP, NET SHARE, NET CONFIG, PROGRAMS,
 *                   SETUP (components, startup disk), SC, SCHTASKS
 *   admin_system.c  XCOPY, CLEANMGR, POWERCFG, PRINTERS, STARTUP, DISPLAY3D,
 *                   BOOTCFG, SHUTDOWN /L /H and stand-by
 *   settings.c      SETTINGS (per-user preferences, Regional, Display) and
 *                   the console bridge (START, volume) */
int term_admin_users(struct terminal *, int argc, char **argv, int *result);
int term_admin_system(struct terminal *, int argc, char **argv, int *result);
int term_settings(struct terminal *, int argc, char **argv, int *result);
extern const struct term_usage_row term_users_usage[], term_system_usage[], term_settings_usage[];
/* The modules' native providers (*_native.c, CiukiOS builds only), called by
 * term_native_providers. */
void term_users_providers(struct term_host *);
void term_system_providers(struct term_host *);
void term_settings_providers(struct term_host *);
/* fx-sshcmd (providers.c, CiukiOS only): the providers that need no desktop
 * window, shared by the Terminal window and the console front-end. */
void term_native_providers(struct term_host *);
int term_history_save(struct terminal *);
int term_lua(struct terminal *, const char *, int, char **);
int term_lua_line(struct terminal *, const char *);
void term_lua_close(struct terminal *);
#endif
