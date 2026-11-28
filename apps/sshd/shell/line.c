/* fx-ota ssh: the shell's line discipline. The SSH client sends raw bytes
 * (its terminal is in raw mode for a pty session); the shell echoes printable
 * characters, handles Backspace/DEL, Ctrl-U (kill line), Ctrl-C (cancel),
 * Ctrl-D (end on an empty line) and CR/LF, and swallows ESC sequences
 * (arrow keys). Without a pty (scp, `ssh host cmd`) a line is read as is.
 * SPDX-License-Identifier: MIT */
#include "shell.h"
#include "remote_commands.h"
#include "../../files/launch_arguments.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void put(const char *bytes, size_t n)
{
    while (n) {
        ssize_t w = write(1, bytes, n);
        if (w < 0) { if (errno == EINTR || errno == EAGAIN) continue; return; }
        bytes += (size_t)w; n -= (size_t)w;
    }
}

void shell_write(const struct shell *s, const char *text)
{
    if (!s->pty) { put(text, strlen(text)); return; }
    const char *start = text;
    for (const char *p = text; ; p++) {
        if (*p == '\n' || !*p) {
            put(start, (size_t)(p - start));
            if (!*p) break;
            put("\r\n", 2);
            start = p + 1;
        }
    }
}

void shell_printf(const struct shell *s, const char *format, ...)
{
    char text[2048];
    va_list ap;
    va_start(ap, format);
    vsnprintf(text, sizeof(text), format, ap);
    va_end(ap);
    shell_write(s, text);
}

static int read_byte(unsigned char *c)
{
    for (;;) {
        ssize_t r = read(0, c, 1);
        if (r == 1) return 1;
        if (r == 0) return 0;
        if (errno != EINTR && errno != EAGAIN) return 0;
    }
}

int shell_read_line(struct shell *s, char *line, size_t capacity)
{
    size_t n = 0;
    unsigned char c;
    int escape = 0;
    while (read_byte(&c)) {
        if (escape) { /* ESC [ ... final byte in 0x40-0x7e */
            if (escape == 1 && c == '[') { escape = 2; continue; }
            if (escape == 2 && c >= 0x40 && c <= 0x7e) { escape = 0; continue; }
            if (escape == 2) continue;
            escape = 0; /* a lone ESC: ignore it and the byte */
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (s->pty) put("\r\n", 2);
            line[n] = 0;
            return (int)n;
        }
        if (!s->pty) {
            if (n + 1 < capacity) line[n++] = (char)c;
            continue;
        }
        switch (c) {
        case 0x03: /* Ctrl-C */
            put("^C\r\n", 4);
            line[0] = 0;
            return -2;
        case 0x04: /* Ctrl-D */
            if (!n) { put("\r\n", 2); return -1; }
            break;
        case 0x08: case 0x7f: /* Backspace, DEL */
            if (n) { n--; put("\b \b", 3); }
            break;
        case 0x15: /* Ctrl-U */
            while (n) { n--; put("\b \b", 3); }
            break;
        case 0x1b:
            escape = 1;
            break;
        default:
            if (c >= 0x20 && n + 1 < capacity) { line[n++] = (char)c; put((const char *)&c, 1); }
            break;
        }
    }
    line[n] = 0;
    return n ? (int)n : -1;
}

int shell_split(char *line, char *argv[], int capacity)
{
    /* ciuki-run is a Windows/Run command line, not a POSIX shell line.
     * Parse it once; the launch adapter transports words without rejoining. */
    char first[64];
    if (capacity < 1) return -1;
    if (ssh_remote_first_word(line, first, sizeof(first)) && ssh_remote_same(first, "ciuki-run")) {
        int n = fm_command_arguments(line, argv, (unsigned)capacity - 1);
        if (n < 0) return -1;
        argv[n] = NULL;
        return n;
    }
    int argc = 0;
    char *out = line, *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        if (argc >= capacity - 1) return -1;
        argv[argc++] = out;
        char quote = 0;
        while (*p && (quote || (*p != ' ' && *p != '\t'))) {
            if (*p == '\\' && p[1] && !quote) { p++; *out++ = *p++; continue; }
            if ((*p == '"' || *p == '\'') && (!quote || quote == *p)) { quote = quote ? 0 : *p; p++; continue; }
            *out++ = *p++;
        }
        if (*p) p++;
        *out++ = 0;
    }
    argv[argc] = NULL;
    return argc;
}
