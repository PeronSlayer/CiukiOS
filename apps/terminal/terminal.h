/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_TERMINAL_H
#define CIUKI_TERMINAL_H
#include "../libdeskui/deskui.h"
#include "../files/model.h"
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
    int (*label_get)(void *, unsigned drive, char out[33]);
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
};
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
int term_attach(struct terminal *, struct du_ui *, const struct term_host *);
void term_detach(struct terminal *);
void term_write(struct terminal *, const char *);
void term_printf(struct terminal *, const char *, ...);
const char *term_strerror(int); /* strerror text through the terminal catalog */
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
void term_event(struct du_ui *, const struct du_event *, void *);
int term_foreground_begin(struct terminal *, enum term_foreground);
void term_foreground_end(struct terminal *);
int term_pause(struct terminal *);
int term_history_load(struct terminal *);
int term_history_save(struct terminal *);
int term_lua(struct terminal *, const char *, int, char **);
int term_lua_line(struct terminal *, const char *);
void term_lua_close(struct terminal *);
#endif
