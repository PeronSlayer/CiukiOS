/* SPDX-License-Identifier: MIT
 * fx-sshcmd: the console front-end of the command interpreter (console.h).
 * Remote command lines on Windows run the same interpreter as the local
 * prompt: Telnet Server starts Cmd.exe in each session and OpenSSH for
 * Windows uses cmd.exe as its default shell, `ssh host command` running the
 * command through it (docs/design/ssh-admin.md, section 1). This file is that
 * console for the CiukiOS engine; it reads and writes descriptors only, so
 * the host tests drive it through pipes. */
#include "console.h"
#include "settings.h"
#include "l10n.h"
#include "../desktop/profile.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static void put(struct term_console *c, const char *p, size_t n)
{
    while (n && !c->write_failed) {
        long w = term_io_write(c->out, p, n);
        if (w < 0) {
            if (errno == EINTR || errno == EAGAIN) { (void)term_io_wait(c->out, 1, 100); continue; }
            /* The client went away: end the command and the session. */
            c->write_failed = 1; c->t.quit = 1; c->t.interrupted = 1; return;
        }
        p += w; n -= (size_t)w;
    }
}
static void puts_raw(struct term_console *c, const char *s) { put(c, s, strlen(s)); }
/* The engine's text: "\n" becomes CR LF on the client's raw terminal. */
static void output(void *ctx, const char *s, size_t n)
{
    struct term_console *c = ctx;
    if (!c->pty) { put(c, s, n); return; }
    size_t start = 0;
    for (size_t i = 0; i < n; i++)
        if (s[i] == '\n') { put(c, s + start, i - start); put(c, "\r\n", 2); start = i + 1; }
    put(c, s + start, n - start);
}

/* ---- input while a command runs ---- */
static void child_echo(struct term_console *c, const char *s, size_t n)
{
    if (!c->pty) return;
    if (!c->t.input_secret) { put(c, s, n); return; }
    for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xc0) != 0x80) put(c, "*", 1);
}
/* Hands a finished line to the running program when its queue has room. */
static void child_flush(struct term_console *c)
{
    struct terminal *t = &c->t;
    if (!c->child_ready) return;
    size_t bytes = c->child_length + 1;
    if (bytes > sizeof(t->child_input) - t->child_length) return;
    memcpy(t->child_input + t->child_length, c->child, c->child_length);
    t->child_length += c->child_length; t->child_input[t->child_length++] = '\n';
    c->child_length = 0; c->child_ready = 0;
}
/* One byte for the running program; 1 when it completed a line (pty): the
 * bytes after it wait as type-ahead, so what the program does not read is the
 * prompt's again when it ends, as in a Windows console's input buffer. */
static int child_byte(struct term_console *c, unsigned char b)
{
    struct terminal *t = &c->t;
    if (!c->pty) {   /* the stream is the program's input as it is */
        if (t->child_length < sizeof(t->child_input)) t->child_input[t->child_length++] = (char)b;
        return 0;
    }
    if (b == '\r' || b == '\n') {
        if (b == '\n' && c->last_cr) { c->last_cr = 0; return 0; }
        c->last_cr = b == '\r'; put(c, "\r\n", 2); c->child_ready = 1; child_flush(c); return 1;
    }
    c->last_cr = 0;
    if ((b == 0x04 || b == 0x1a) && !c->child_length) { put(c, b == 0x1a ? "^Z\r\n" : "\r\n", b == 0x1a ? 4 : 2); t->child_eof = 1; return 1; }
    if (b == 0x08 || b == 0x7f) {
        if (!c->child_length) return 0;
        do c->child_length--; while (c->child_length && ((unsigned char)c->child[c->child_length] & 0xc0) == 0x80);
        put(c, "\b \b", 3); return 0;
    }
    if (b < 0x20 || c->child_length + 1 >= sizeof(c->child)) return 0;
    c->child[c->child_length++] = (char)b; child_echo(c, (const char *)&b, 1);
    return 0;
}
static int takes_child_input(const struct term_console *c)
{
    return c->t.foreground == TERM_FOREGROUND_CHILD && !c->t.child_eof && !c->child_ready && !c->t.interrupted;
}
static void interrupt(struct term_console *c) { put(c, "^C\r\n", 4); c->t.interrupted = 1; c->child_length = 0; }
static void ahead(struct term_console *c, unsigned char b) { if (c->ahead_length < sizeof(c->ahead)) c->ahead[c->ahead_length++] = b; }
static void pump(void *ctx)
{
    struct term_console *c = ctx; struct terminal *t = &c->t;
    child_flush(c);
    /* A command already interrupted reads nothing more (until it returns). */
    int line_done = 0, cancelled = t->interrupted;
    /* Type-ahead first: the running program reads it before newer input. */
    if (takes_child_input(c) && c->ahead_length) {
        size_t used = 0;
        while (used < c->ahead_length && takes_child_input(c) && !line_done) {
            unsigned char b = c->ahead[used++];
            /* Ctrl+C ends the read: what follows is the prompt's type-ahead
             * again, as a Windows console keeps the input after a cancelled
             * ReadConsole in its buffer. */
            if (c->pty && b == 0x03) { interrupt(c); line_done = cancelled = 1; } else line_done = child_byte(c, b);
        }
        memmove(c->ahead, c->ahead + used, c->ahead_length - used); c->ahead_length -= used;
    }
    /* PAUSE and one-key answers (term_ask) also read the type-ahead first, as
     * a Windows console reads its input buffer. */
    if (t->foreground == TERM_FOREGROUND_PAUSE && !t->pause_key && c->ahead_length) {
        unsigned char b = c->ahead[0]; memmove(c->ahead, c->ahead + 1, --c->ahead_length);
        if (c->pty && b == 0x03) { interrupt(c); cancelled = 1; } else t->pause_key = b > 1 && b < 0x80 ? b : 1;
    }
    for (unsigned rounds = 0; rounds < 16 && !c->eof; rounds++) {
        if (term_io_wait(c->in, 0, 0) <= 0) break;
        unsigned char buffer[256]; size_t want = sizeof(buffer);
        /* A program's queue full: leave the bytes in the pipe until it reads. */
        if (t->foreground == TERM_FOREGROUND_CHILD && !c->pty) {
            size_t room = sizeof(t->child_input) - t->child_length;
            if (!room) break;
            if (room < want) want = room;
        }
        long got = term_io_read(c->in, buffer, want);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) break;
        if (got <= 0) { c->eof = 1; break; }
        for (long i = 0; i < got; i++) {
            unsigned char b = buffer[i];
            if (c->pty && b == 0x03) { interrupt(c); cancelled = 1; }
            else if (cancelled) ahead(c, b);   /* after Ctrl+C: the prompt's type-ahead */
            else if (t->foreground == TERM_FOREGROUND_PAUSE && !t->pause_key) t->pause_key = b > 1 && b < 0x80 ? b : 1;   /* the key is consumed (term_ask reads it), later bytes are type-ahead */
            else if (takes_child_input(c) && !line_done) line_done = child_byte(c, b);
            else ahead(c, b);
        }
    }
    if (c->eof) {
        if (t->foreground == TERM_FOREGROUND_PAUSE && !t->pause_key && !c->ahead_length) t->pause_key = 1;   /* PAUSE with an ended input returns */
        if (t->foreground == TERM_FOREGROUND_CHILD && !c->child_ready && !c->ahead_length) t->child_eof = 1;
    }
}

/* ---- the prompt's line editor ---- */
static int next_byte(struct term_console *c, unsigned char *b)
{
    if (c->ahead_length) { *b = c->ahead[0]; memmove(c->ahead, c->ahead + 1, --c->ahead_length); return 1; }
    if (c->eof) return 0;
    for (;;) {
        long r = term_io_read(c->in, b, 1);
        if (r == 1) return 1;
        if (r < 0 && (errno == EINTR || errno == EAGAIN)) { (void)term_io_wait(c->in, 0, 100); continue; }
        c->eof = 1; return 0;
    }
}
static size_t cells(const char *s, size_t n)
{
    size_t k = 0;
    for (size_t i = 0; i < n; i++) if (((unsigned char)s[i] & 0xc0) != 0x80) k++;
    return k;
}
static void make_prompt(struct term_console *c)
{
    struct terminal *t = &c->t;
    if (t->lua_mode) { snprintf(c->prompt, sizeof(c->prompt), "%s", t->chunk_length ? ">> " : "lua> "); return; }   /* l10n-ignore */
    char cwd[FM_PATH];
    if (fm_display_path(cwd, t->cwd)) snprintf(cwd, sizeof(cwd), "%s", t->cwd[0] ? t->cwd : "Computer");   /* l10n-ignore */
    snprintf(c->prompt, sizeof(c->prompt), "%s> ", cwd);
}
static void redraw(struct term_console *c)
{
    if (!c->pty) return;
    char move[24];
    puts_raw(c, "\r"); puts_raw(c, c->prompt); put(c, c->line, c->length); puts_raw(c, "\x1b[K");
    size_t back = cells(c->line + c->cursor, c->length - c->cursor);
    if (back) { snprintf(move, sizeof(move), "\x1b[%zuD", back); puts_raw(c, move); }
}
static void set_line(struct term_console *c, const char *s)
{
    snprintf(c->line, sizeof(c->line), "%s", s); c->length = c->cursor = strlen(c->line); redraw(c);
}
static void left(struct term_console *c) { if (!c->cursor) return; do c->cursor--; while (c->cursor && ((unsigned char)c->line[c->cursor] & 0xc0) == 0x80); }
static void right(struct term_console *c) { if (c->cursor >= c->length) return; do c->cursor++; while (c->cursor < c->length && ((unsigned char)c->line[c->cursor] & 0xc0) == 0x80); }
static void erase(struct term_console *c, size_t from, size_t to)
{
    memmove(c->line + from, c->line + to, c->length - to + 1); c->length -= to - from; c->cursor = from;
}
static void history(struct term_console *c, int up)
{
    struct terminal *t = &c->t;
    if (t->history_at == t->history_count) snprintf(c->draft, sizeof(c->draft), "%s", c->line);
    if (up && t->history_at) t->history_at--;
    else if (!up && t->history_at < t->history_count) t->history_at++;
    else return;
    set_line(c, t->history_at < t->history_count ? t->history[t->history_at] : c->draft);
}
/* fx-sshchk item 7: Tab shows the next match, Shift+Tab (ESC [ Z) the previous one, as cmd. */
static void complete(struct term_console *c, int backward)
{
    struct terminal *t = &c->t;
    snprintf(t->input, sizeof(t->input), "%s", c->line); t->cursor = t->anchor = c->cursor;
    term_complete_cycle(t, backward);
    snprintf(c->line, sizeof(c->line), "%s", t->input); c->length = strlen(c->line); c->cursor = t->cursor <= c->length ? t->cursor : c->length;
    t->input[0] = 0; t->cursor = t->anchor = 0;
    redraw(c);
}
/* ESC [ ... or ESC O ...: arrows, Home, End, Delete. */
static void escape(struct term_console *c)
{
    unsigned char b, kind;
    if (!next_byte(c, &kind)) return;
    if (kind != '[' && kind != 'O') return;
    unsigned number = 0;
    for (;;) {
        if (!next_byte(c, &b)) return;
        if (b >= '0' && b <= '9') { number = number * 10 + (unsigned)(b - '0'); continue; }
        if (b == ';') { number = 0; continue; }
        break;
    }
    switch (b) {
    case 'Z': complete(c, 1); return;   /* back-tab: Shift+Tab */
    case 'A': history(c, 1); return;
    case 'B': history(c, 0); return;
    case 'C': right(c); break;
    case 'D': left(c); break;
    case 'H': c->cursor = 0; break;
    case 'F': c->cursor = c->length; break;
    case '~':
        if (number == 1 || number == 7) c->cursor = 0;
        else if (number == 4 || number == 8) c->cursor = c->length;
        else if (number == 3 && c->cursor < c->length) { size_t at = c->cursor; right(c); erase(c, at, c->cursor); }
        break;
    default: return;
    }
    redraw(c);
}
int term_console_read_line(struct term_console *c)
{
    struct terminal *t = &c->t;
    c->line[0] = 0; c->length = c->cursor = 0; t->history_at = t->history_count; c->draft[0] = 0;
    unsigned char b;
    while (next_byte(c, &b)) {
        if (b == '\n' && c->last_cr) { c->last_cr = 0; continue; }   /* CR LF from a paste */
        c->last_cr = b == '\r';
        if (b == '\r' || b == '\n') { if (c->pty) put(c, "\r\n", 2); return (int)c->length; }
        if (!c->pty) {   /* a stream: the line as it is */
            if (b >= 0x20 && b != 0x7f && c->length + 1 < sizeof(c->line)) { c->line[c->length++] = (char)b; c->line[c->length] = 0; }
            else if (b == '\t' && c->length + 1 < sizeof(c->line)) { c->line[c->length++] = ' '; c->line[c->length] = 0; }
            continue;
        }
        switch (b) {
        case 0x03: put(c, "^C\r\n", 4); c->line[0] = 0; c->length = c->cursor = 0; return -2;
        case 0x04: case 0x1a:   /* Ctrl+D (Unix) or Ctrl+Z (Windows) on an empty line ends the session */
            if (!c->length) { put(c, "\r\n", 2); return -1; }
            break;
        case 0x01: c->cursor = 0; redraw(c); break;
        case 0x05: c->cursor = c->length; redraw(c); break;
        case 0x02: left(c); redraw(c); break;
        case 0x06: right(c); redraw(c); break;
        case 0x08: case 0x7f:
            if (c->cursor) { size_t at = c->cursor; left(c); erase(c, c->cursor, at); redraw(c); }
            break;
        case 0x0b: c->line[c->cursor] = 0; c->length = c->cursor; redraw(c); break;
        case 0x15: erase(c, 0, c->cursor); redraw(c); break;
        case 0x0c: puts_raw(c, "\x1b[2J\x1b[H"); redraw(c); break;
        case 0x09: complete(c, 0); break;
        case 0x0e: history(c, 0); break;
        case 0x10: history(c, 1); break;
        case 0x1b: escape(c); break;
        default:
            if (b < 0x20 || c->length + 1 >= sizeof(c->line)) break;
            memmove(c->line + c->cursor + 1, c->line + c->cursor, c->length - c->cursor + 1);
            c->line[c->cursor++] = (char)b; c->length++;
            if (c->cursor == c->length) put(c, (const char *)&b, 1);   /* typing at the end: plain echo */
            else redraw(c);
            break;
        }
    }
    if (c->length) return (int)c->length;   /* a last line without its end */
    return -1;
}

/* ---- running commands ---- */
int term_console_status(int r)
{
    if (r == TERM_NOT_RECOGNIZED) return 127;
    if (r > 0) return r <= 255 ? r : 1;
    if (!r) return 0;
    if (r == -EACCES || r == -EPERM) return 126;
    if (r == -EINVAL) return 2;
    return 1;
}
int term_console_line(struct term_console *c, const char *line)
{
    struct terminal *t = &c->t;
    t->busy = 1; t->interrupted = 0;
    int r;
    if (t->lua_mode) {
        r = term_lua_line(t, line);
        if (r && r != -EINVAL && r != -EINTR) term_printf(t, _("Lua: %s (error %d)\n"), term_strerror(-r), -r);
    } else r = term_execute(t, line);
    if (t->host.audit && (r == -EACCES || r == -EPERM)) {
        char text[DU_TEXT_MAX + 48]; snprintf(text, sizeof(text), "refused (error %d) %s", -r, line);   /* l10n-ignore */
        t->host.audit(t->host.ctx, text);
    }
    t->busy = 0;
    return r;
}
static void remember(struct term_console *c, const char *line)
{
    struct terminal *t = &c->t;
    term_history_add(t, line); t->history_at = t->history_count;
    int e = term_history_save(t);
    if (e && !c->quiet_history) { term_printf(t, _("History: %s (error %d)\n"), term_strerror(-e), -e); c->quiet_history = 1; }
}
static int interactive(struct term_console *c)
{
    struct terminal *t = &c->t;
    int status = 0;
    while (!t->quit && !c->write_failed) {
        make_prompt(c); puts_raw(c, c->prompt);
        int n = term_console_read_line(c);
        if (n == -1) break;
        if (n == -2) continue;
        if (!n && !t->lua_mode) continue;
        char *line = malloc((size_t)n + 1);
        if (!line) return 1;
        memcpy(line, c->line, (size_t)n + 1);
        remember(c, line);
        if (t->host.audit) {
            char text[DU_TEXT_MAX + 8]; snprintf(text, sizeof(text), "cmd %s", line);   /* l10n-ignore */
            t->host.audit(t->host.ctx, text);
        }
        int r = term_console_line(c, line);
        free(line);
        if (t->quit) status = r > 0 ? term_console_status(r) : 0;   /* EXIT [code] */
    }
    return status;
}
int term_console_open(struct term_console *c, const struct term_host *h, int in, int out, int pty)
{
    void *owner = c->owner;
    memset(c, 0, sizeof(*c)); c->owner = owner;
    struct terminal *t = &c->t;
    t->host = *h; t->host.ctx = c; t->host.output = output; t->host.pump = pump;
    c->in = in; c->out = out; c->pty = pty; t->console = 1; t->columns = 80; t->rows = 25; t->follow = 1;
    if (t->host.cwd && h->fs.stat_path) {
        char home[FM_PATH]; snprintf(home, sizeof(home), "%s", profile_home());
        struct fm_meta meta;
        if (!h->fs.stat_path(h->fs.ctx, home, &meta) && meta.type == FM_DIR && !t->host.cwd(c, home)) snprintf(t->cwd, sizeof(t->cwd), "%s", home);
        else if (!t->host.cwd(c, "/")) snprintf(t->cwd, sizeof(t->cwd), "/");
    } else snprintf(t->cwd, sizeof(t->cwd), "%s", profile_home());
    /* cmd.exe searches PATH for a program typed without a folder: the command
     * tools (C:\WINDOWS\COMMAND) and the programs of the Start menu. */
    t->search_path = "C:\\WINDOWS\\COMMAND;C:\\Programs";
    int e = term_history_load(t);
    t->history_at = t->history_count;
    (void)e;
    return 0;
}
void term_console_close(struct term_console *c)
{
    struct terminal *t = &c->t;
    term_lua_close(t);
    for (unsigned i = 0; i < t->history_count; i++) free(t->history[i]);
    t->history_count = 0;
    free(t->chunk); t->chunk = NULL; term_env_free(t);
}
static char *joined(int argc, char **argv, int from)
{
    size_t n = 1;
    for (int i = from; i < argc; i++) n += strlen(argv[i]) + 1;
    char *s = malloc(n);
    if (!s) return NULL;
    s[0] = 0;
    for (int i = from; i < argc; i++) { if (i > from) strcat(s, " "); strcat(s, argv[i]); }
    return s;
}
int term_console_main(struct term_console *c, int argc, char **argv)
{
    struct terminal *t = &c->t;
    /* Internal ciuki-run adapter: retain the argv boundaries supplied by
     * spawn. Never join these words into cmd /C (metacharacters are data). */
    if (argc >= 2 && !strcmp(argv[1], "--console-launch")) {
        if (argc < 3) return 2;
        int r = term_console_launch_args(t, argv[2], (const char *const *)(argv + 3), (unsigned)(argc - 3));
        if (r < 0) term_printf(t, "%s: %s\n", argv[2], term_strerror(-r));
        return term_console_status(r < 0 ? r : 0);
    }
    int keep = 0, at = 1;
    const char *mode = NULL;
    while (at < argc && (!strcasecmp(argv[at], "/D") || !strcasecmp(argv[at], "/Q") || !strcasecmp(argv[at], "/A") || !strcasecmp(argv[at], "/U"))) {
        if (!strcasecmp(argv[at], "/Q")) t->echo_off = 1;
        at++;
    }
    if (at < argc) {
        mode = argv[at];
        if (!strcasecmp(mode, "/C") || !strcmp(mode, "-c")) keep = 0;
        else if (!strcasecmp(mode, "/K")) keep = 1;
        else if (!strcmp(mode, "/?")) { term_write(t, _("Starts the CiukiOS command interpreter.\n\nCMD [/Q] [/C | /K] command\n  /C  runs the command and then ends\n  /K  runs the command and then stays\n  /Q  turns echo off\n")); return 0; }
        else { term_printf(t, _("CMD: unknown option %s. CMD /? lists the options.\n"), mode); return 2; }
    }
    int status = 0;
    if (mode) {
        char *line = joined(argc, argv, at + 1);
        if (!line) return 1;
        /* cmd /C strips one pair of quotes around the whole command (/S rule). */
        size_t n = strlen(line);
        if (n >= 2 && line[0] == '"' && line[n - 1] == '"' && !strchr(line + 1, '"')[1]) { memmove(line, line + 1, n - 2); line[n - 2] = 0; }   /* l10n-ignore */
        int r = term_console_line(c, line);
        free(line);
        status = term_console_status(r);
        if (!keep || t->quit) return status;
    }
    if (c->banner) term_write(t, _("CiukiOS command prompt. Type HELP for the commands, EXIT to end.\n"));
    int r = interactive(c);
    return mode ? (t->quit ? r : status) : r;
}
