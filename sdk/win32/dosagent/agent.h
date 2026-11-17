/* fx-dosfromwin: the DOS agent's pure rules (no Win32 or native calls), shared
 * by the PE (main.c) and its host test (tests/host/win32/dosagent_test.c).
 *
 * The kernel starts this agent for every MS-DOS program a caller starts
 * (src/kernel/proc/win32/dosagent.h), with Wine 10.0's create_vdm_process
 * command line (dlls/kernelbase/process.c): "agent" --app-name "program"
 * original-command-line, or --shell "interpreter" for COMMAND.COM. Like
 * Wine's winevdm (programs/winevdm/winevdm.c: the program's arguments are the
 * original command line without its first token) and Windows 98's WINOLDAP
 * (Microsoft KB Q83301: it ends with the DOS program's exit code), the agent
 * asks the desktop for a DOS window running the program (DESK_DOS_RUN), waits
 * for its end and exits with its exit code.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef CIUKI_DOSAGENT_H
#define CIUKI_DOSAGENT_H
#include <stdint.h>
#include "../../../apps/desktop/protocol.h"
#define DOSAGENT_PATH 261u
#define DOSAGENT_TAIL 125u        /* the DOS command tail (PSP:80h) holds 126 bytes with its CR */
struct dosagent_request {
    char program[DOSAGENT_PATH];
    char arguments[DOSAGENT_TAIL + 1];
    char directory[DOSAGENT_PATH];
    uint32_t flags, show;          /* DESK_DOS_RUN_*, wShowWindow */
};
enum { DOSAGENT_OK = 0, DOSAGENT_SYNTAX = -1, DOSAGENT_TOO_LONG = -2, DOSAGENT_TEXT = -3 };
static inline unsigned dosagent_len(const char *s) { unsigned n = 0; while (s[n]) n++; return n; }
static inline const char *dosagent_skip(const char *p) { while (*p == ' ' || *p == '\t') p++; return p; }
/* One token, quoted or bare (the Windows CRT's first-token rule for argv[0]:
 * a quoted token ends at the next quote). Returns the text after it. */
static inline const char *dosagent_token(const char *p, char *out, unsigned cap, int *error)
{
    unsigned n = 0;
    p = dosagent_skip(p);
    int quoted = *p == '"';
    if (quoted) p++;
    while (*p && (quoted ? *p != '"' : *p != ' ' && *p != '\t')) {
        if (out) { if (n + 1 >= cap) { *error = DOSAGENT_TOO_LONG; return p; } out[n++] = *p; }
        p++;
    }
    if (quoted) { if (*p != '"') { *error = DOSAGENT_SYNTAX; return p; } p++; }
    if (out) out[n] = 0;
    return p;
}
/* The command line the kernel gave the agent: the program (or interpreter),
 * the shell flag and the DOS argument text (the caller's command line after
 * its first token: the PSP command tail, or COMMAND.COM's "/C ..."). Every
 * character must be printable ASCII, as a DOS command line typed at the
 * prompt; the tail fits the PSP. */
static inline int dosagent_parse(const char *line, struct dosagent_request *r)
{
    int error = 0;
    char option[16];
    r->program[0] = r->arguments[0] = r->directory[0] = 0;
    r->flags = 0; r->show = 1;
    const char *p = dosagent_token(line, 0, 0, &error);                 /* the agent itself */
    p = dosagent_token(p, option, sizeof(option), &error);
    if (error) return DOSAGENT_SYNTAX;
    const char app[] = "--app-name", shell[] = "--shell";
    int is_app = 1, is_shell = 1;
    for (unsigned i = 0; i < sizeof(app); i++) if (option[i] != app[i]) { is_app = 0; break; }
    for (unsigned i = 0; i < sizeof(shell); i++) if (option[i] != shell[i]) { is_shell = 0; break; }
    if (!is_app && !is_shell) return DOSAGENT_SYNTAX;
    if (is_shell) r->flags |= DESK_DOS_RUN_SHELL;
    p = dosagent_skip(p);
    if (*p != '"') return DOSAGENT_SYNTAX;
    p = dosagent_token(p, r->program, sizeof(r->program), &error);
    if (error) return error;
    if (!r->program[0]) return DOSAGENT_SYNTAX;
    p = dosagent_token(p, 0, 0, &error);                                /* the caller's own first token */
    if (error) return error;
    p = dosagent_skip(p);
    unsigned n = dosagent_len(p);
    while (n && (p[n - 1] == ' ' || p[n - 1] == '\t')) n--;
    if (n > DOSAGENT_TAIL) return DOSAGENT_TOO_LONG;
    for (unsigned i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (c < 32 || c > 126) return DOSAGENT_TEXT;
        r->arguments[i] = (char)c;
    }
    r->arguments[n] = 0;
    for (const char *q = r->program; *q; q++) if ((unsigned char)*q < 32 || (unsigned char)*q > 126) return DOSAGENT_TEXT;
    return DOSAGENT_OK;
}
static inline void dosagent_put32(uint8_t *p, uint32_t v)
{ p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static inline uint32_t dosagent_get32(const uint8_t *p)
{ return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
/* The v2 HELLO that opens the agent's desktop connection. */
static inline unsigned dosagent_hello(uint8_t data[256])
{
    for (unsigned i = 0; i < 256; i++) data[i] = 0;
    data[0] = DESK_SHELL_VERSION; data[1] = DESK_HELLO;
    return 4;
}
/* DESK_DOS_RUN (apps/desktop/protocol.h); 0 when a field does not fit. */
static inline unsigned dosagent_message(const struct dosagent_request *r, uint32_t serial, uint8_t data[256])
{
    unsigned a = dosagent_len(r->program), b = dosagent_len(r->arguments), c = dosagent_len(r->directory);
    if (!serial || !a || a > DESK_ARG_MAX || b > DESK_DOS_PIPE_ARGS || c > DESK_DOS_PIPE_DIRECTORY || 28 + a + b + c > 256)
        return 0;
    for (unsigned i = 0; i < 256; i++) data[i] = 0;
    data[0] = DESK_SHELL_VERSION; data[1] = DESK_DOS_RUN;
    dosagent_put32(data + 4, serial); dosagent_put32(data + 8, r->flags); dosagent_put32(data + 12, r->show);
    dosagent_put32(data + 16, a); dosagent_put32(data + 20, b); dosagent_put32(data + 24, c);
    uint8_t *t = data + 28;
    for (unsigned i = 0; i < a; i++) *t++ = (uint8_t)r->program[i];
    for (unsigned i = 0; i < b; i++) *t++ = (uint8_t)r->arguments[i];
    for (unsigned i = 0; i < c; i++) *t++ = (uint8_t)r->directory[i];
    return 28 + a + b + c;
}
/* A desktop message. 0: not ours (keep waiting); 1: DOS_RUN answered with
 * *value (the DOS Box pid or -errno); 2: the program ended, *value its
 * INT 21h/4Dh word or -errno; 3: a PING, *value the serial to PONG. */
static inline int dosagent_reply(const uint8_t *data, uint32_t length, uint32_t serial, int32_t *value)
{
    if (length < 4 || data[0] != DESK_SHELL_VERSION) return 0;
    if (data[1] == DESK_PING && length == 8) { *value = (int32_t)dosagent_get32(data + 4); return 3; }
    if (data[1] != DESK_TASK_RESULT || length != 16 || dosagent_get32(data + 4) != serial) return 0;
    uint32_t request = dosagent_get32(data + 8);
    *value = (int32_t)dosagent_get32(data + 12);
    return request == DESK_DOS_RUN ? 1 : request == DESK_DOS_PIPE_EXIT ? 2 : 0;
}
/* The agent's exit code: the program's (AL of its INT 21h/4Dh word, as
 * WINOLDAP returns it); 255 when it did not run, the DOS Box's own pipe
 * mode convention. */
static inline uint32_t dosagent_exit_code(int32_t status) { return status >= 0 ? (uint32_t)status & 255u : 255u; }
/* The window state for the caller's STARTUPINFO: wShowWindow with
 * STARTF_USESHOWWINDOW (1), else SW_SHOWNORMAL. */
static inline uint32_t dosagent_show(uint32_t startup_flags, uint32_t show)
{ return (startup_flags & 1u) && show <= 11 ? show : 1u; }
#endif
