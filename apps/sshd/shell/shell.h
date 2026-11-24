/* fx-ota ssh: /WINDOWS/COMMAND/ciuki-shell, the remote command shell of the SSH
 * service (docs/design/ciukios-update.md, SSH lane, section 12.5).
 *
 * The shell is started by the SSH session (Dropbear, apps/sshd/port) over
 * pipes as fds 0-2, with the session facts in its environment:
 *   CIUKI_SSH_USER   the authenticated CiukiOS account (stored spelling)
 *   CIUKI_SSH_ADMIN  1 when the account is an administrator
 *   CIUKI_SSH_PEER   the client address, for the log
 *   CIUKI_PTY        1 for an interactive terminal: the shell echoes, edits
 *                    the line, ends lines with CR LF (there is no tty layer)
 *   COLUMNS, LINES   the client's window
 * `ciuki-shell -c "<command>"` runs one command line (ssh host cmd, scp).
 * The process runs with the service's SYSTEM credential (design D2), so the
 * shell itself enforces the administrator rule: a standard account gets the
 * read-only built-ins only; programs, updates, power and the screen are
 * administrator actions. Every command is logged (SSH.LOG + kernel log).
 * SPDX-License-Identifier: MIT */
#ifndef CIUKI_SSH_SHELL_H
#define CIUKI_SSH_SHELL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define SHELL_LINE_MAX 1024
#define SHELL_ARGS_MAX 32

struct shell {
    const char *user;
    const char *peer;
    bool admin;
    bool pty;
    unsigned columns, lines;
    bool quit;
    int status; /* last command's exit status */
};

/* line.c: one line from fd 0 with the pty line discipline when s->pty.
 * Returns the line length, -1 at end of input (EOF or Ctrl-D on an empty
 * line), -2 when the line was cancelled with Ctrl-C. */
int shell_read_line(struct shell *s, char *line, size_t capacity);
/* Output helpers: "\n" becomes "\r\n" on a pty. */
void shell_write(const struct shell *s, const char *text);
void shell_printf(const struct shell *s, const char *format, ...) __attribute__((format(printf, 2, 3)));
/* Split a command line into argv (quotes and backslashes honoured). */
int shell_split(char *line, char *argv[], int capacity);

/* builtins.c: dispatch; returns the exit status (0 ok, 1 error, 2 usage,
 * 126 refused for a non-administrator, 127 unknown command). */
int shell_execute(struct shell *s, int argc, char *argv[]);
/* run.c */
int shell_run_program(struct shell *s, const char *name, int argc, char *argv[], bool relay);
int shell_stop(struct shell *s, const char *what);
int shell_list_processes(struct shell *s);
int shell_task_dump(struct shell *s, const char *option);   /* fx-hungdump: ciuki-ps --wait|--blocked */
/* screenshot.c */
int shell_screenshot(struct shell *s, const char *path);
/* The panel snapshot (DISPLAY_GET_CAPTURE) and the 24-bit BMP of a rectangle of it,
 * shared by ciuki-screenshot and the area self-test's shot server (fx-areashots).
 * shell_capture_panel prints its own error (prefixed by `who`) and returns -1 with
 * errno; the caller frees `pixels`. */
struct at_shot_rect;
struct shell_capture { uint8_t *pixels; uint32_t width, height, pitch; };
int shell_capture_panel(struct shell *s, const char *who, struct shell_capture *out);
int shell_capture_write_bmp(const struct shell_capture *c, const struct at_shot_rect *rect, const char *path);
/* areatest.c: ciuki-areatest (fx-area-selftest) */
int shell_areatest(struct shell *s, int argc, char *argv[]);
/* fx-t23logs D2: the segments of a boot log ("BOOT.LOG": BOOT.Lnn, ...) in
 * their sequence order; at most SHELL_BOOT_SEGMENTS_MAX names. */
#define SHELL_BOOT_SEGMENTS_MAX 16u
#define SHELL_LOG_NAME_MAX 48u   /* CIUKI_SYSTEM_LOG_NAME_MAX (logs.c asserts it) */
unsigned shell_boot_segments(const char *log, char names[][SHELL_LOG_NAME_MAX], unsigned capacity);
/* logs.c */
int shell_status(struct shell *s);
int shell_logs(struct shell *s, const char *name);
/* paths.c: the path rule (review item 2) */
int shell_path_normalize(const char *in, char *out, size_t capacity);
int shell_path_protected(const char *path);
int shell_path_readable(const char *path);
int shell_path_writable(const char *path);
/* fx-sshchk round 3: scp uploads and screenshots, anywhere not protected. */
int shell_path_uploadable(const char *path);
int shell_scp_allowed(int argc, char *argv[], const char **path, const char **why);
/* fx-sshchk item 8: scp's command line (the path is the rest of the line,
 * spaces included) and its path namespace (drive letters, '\\', ~, home). */
int shell_scp_split(char *line, char *argv[], int capacity);
int shell_scp_path(const char *in, char *out, size_t capacity);
int shell_scp_command(struct shell *s, int argc, char *argv[]);
int shell_name_equal(const char *a, const char *b);
/* Where the command-line tools live (C:\WINDOWS\COMMAND, the image's spelling). */
#define SHELL_COMMAND_DIR "/WINDOWS/COMMAND"
int shell_argument_clean(const char *arg);
/* log line for the audit trail (port/ciuki_log.c) */
void ciuki_ssh_log_line(int priority, const char *text);
void shell_audit(const struct shell *s, const char *format, ...) __attribute__((format(printf, 2, 3)));

#endif
