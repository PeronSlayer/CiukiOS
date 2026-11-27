/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the console front-end of the command interpreter
 * (/WINDOWS/COMMAND/cmd). It runs the same engine as the Terminal window
 * (commands.c, script.c, core.c, ...) on a byte stream instead of a window:
 * the SSH session's pipes (with CIUKI_PTY=1 the stream is the client's raw
 * terminal: this front-end echoes, edits the line and ends lines with CR LF,
 * as the remote shell did) or any pair of descriptors.
 *
 *   cmd                interactive: prompt, line editing, history, Tab completion
 *   cmd /C command     runs one command line and exits with its status
 *   cmd /K command     runs it, then stays interactive
 *
 * Exit status (term_console_status): the command's ERRORLEVEL when 1..255,
 * 127 for a name that is not recognized (ERRORLEVEL 9009), 126 for a refusal
 * (EACCES, EPERM), 2 for a syntax error (EINVAL), 1 for any other failure or
 * an ERRORLEVEL above 255, 0 for success; ciuki-shell's codes for the same
 * outcomes, so `ssh host command` scripts keep their meaning. */
#ifndef CIUKI_TERMINAL_CONSOLE_H
#define CIUKI_TERMINAL_CONSOLE_H
#include "terminal.h"
#define TERM_CONSOLE_AHEAD 1024
struct term_console {
    struct terminal t;
    void *owner;                 /* the caller's own context (console_main.c) */
    int in, out, pty, eof, write_failed, banner, quiet_history;
    unsigned char ahead[TERM_CONSOLE_AHEAD]; size_t ahead_length;   /* type-ahead read while a command ran */
    char line[DU_TEXT_MAX]; size_t length, cursor;                  /* the prompt's line editor */
    char draft[DU_TEXT_MAX];
    char child[DU_TEXT_MAX]; size_t child_length; int child_ready;  /* the line a running program reads (pty) */
    int last_cr;
    char prompt[FM_PATH + 16];
};
/* host: the providers (ctx is replaced by the console; output and pump are the
 * console's own). Returns 0 or -errno. */
int term_console_open(struct term_console *, const struct term_host *, int in, int out, int pty);
void term_console_close(struct term_console *);
/* argv as given to cmd; returns the process exit status. */
int term_console_main(struct term_console *, int argc, char **argv);
/* One line through the engine (pipes, redirection, batch control); returns
 * the engine's result (term_execute). */
int term_console_line(struct term_console *, const char *line);
int term_console_status(int result);
/* Reads one edited line into c->line: its length, -1 at the end of input,
 * -2 when Ctrl+C cancelled it. */
int term_console_read_line(struct term_console *);
/* console_io.c: read/write (bytes, 0 at the end, -1 with errno), a wait for
 * readiness (1 ready, 0 timeout, -1 error) and isatty. */
long term_io_read(int fd, void *p, unsigned long n);
long term_io_write(int fd, const void *p, unsigned long n);
int term_io_wait(int fd, int out, int timeout_ms);
int term_io_terminal(int fd);
#endif
