/* fx-dosfromwin: the DOS agent's rules (sdk/win32/dosagent/agent.h) against
 * the kernel's command line form and the desktop's own DESK_DOS_RUN parser
 * (apps/desktop/protocol.c desk_parse). SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../sdk/win32/dosagent/agent.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned checks;
#define CHECK(x) do { checks++; if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); return 1; } } while (0)
static int parse_cases(void)
{
    struct dosagent_request r;
    /* The kernel's line for a program, with the caller's own first token. */
    CHECK(!dosagent_parse("\"C:\\System\\Win32\\dosagent.exe\" --app-name \"C:\\GAMES\\DOOM.EXE\" DOOM.EXE -nosound -warp 1 1", &r));
    CHECK(!strcmp(r.program, "C:\\GAMES\\DOOM.EXE") && !strcmp(r.arguments, "-nosound -warp 1 1") && !r.flags && r.show == 1);
    /* A quoted first token with spaces, trailing blanks dropped. */
    CHECK(!dosagent_parse("\"C:\\System\\Win32\\dosagent.exe\" --app-name \"C:\\My Setup\\INSTALL.BAT\" \"C:\\My Setup\\INSTALL.BAT\" /Q   ", &r));
    CHECK(!strcmp(r.program, "C:\\My Setup\\INSTALL.BAT") && !strcmp(r.arguments, "/Q"));
    /* No arguments at all (CreateProcess with lpCommandLine NULL). */
    CHECK(!dosagent_parse("\"C:\\System\\Win32\\dosagent.exe\" --app-name \"/GAME.COM\" \"/GAME.COM\"", &r));
    CHECK(!strcmp(r.program, "/GAME.COM") && !r.arguments[0]);
    /* The interpreter: its own command line after "command.com", redirection kept. */
    CHECK(!dosagent_parse("\"C:\\System\\Win32\\dosagent.exe\" --shell \"C:\\WINDOWS\\COMMAND.COM\" command.com /c install.bat > log.txt", &r));
    CHECK(r.flags == DESK_DOS_RUN_SHELL && !strcmp(r.program, "C:\\WINDOWS\\COMMAND.COM") && !strcmp(r.arguments, "/c install.bat > log.txt"));
    /* Refusals: no option, unknown option, unquoted program, unterminated quote. */
    CHECK(dosagent_parse("\"C:\\System\\Win32\\dosagent.exe\"", &r) == DOSAGENT_SYNTAX);
    CHECK(dosagent_parse("agent --run \"C:\\X.EXE\" X.EXE", &r) == DOSAGENT_SYNTAX);
    CHECK(dosagent_parse("agent --app-name C:\\X.EXE X.EXE", &r) == DOSAGENT_SYNTAX);
    CHECK(dosagent_parse("agent --app-name \"C:\\X.EXE X.EXE", &r) == DOSAGENT_SYNTAX);
    /* The PSP command tail holds 125 characters; a non-ASCII byte is no DOS text. */
    char line[400], tail[130];
    memset(tail, 'a', 125); tail[125] = 0;
    snprintf(line, sizeof(line), "agent --app-name \"C:\\X.EXE\" X.EXE %s", tail);
    CHECK(!dosagent_parse(line, &r) && strlen(r.arguments) == 125);
    snprintf(line, sizeof(line), "agent --app-name \"C:\\X.EXE\" X.EXE %sb", tail);
    CHECK(dosagent_parse(line, &r) == DOSAGENT_TOO_LONG);
    CHECK(dosagent_parse("agent --app-name \"C:\\X.EXE\" X.EXE caf\xe9", &r) == DOSAGENT_TEXT);
    /* Show: wShowWindow only with STARTF_USESHOWWINDOW. */
    CHECK(dosagent_show(1, 0) == 0 && dosagent_show(0, 0) == 1 && dosagent_show(1, 3) == 3 && dosagent_show(1, 40) == 1);
    /* Exit code: AL of the INT 21h/4Dh word; 255 when the program did not run. */
    CHECK(dosagent_exit_code(0x0003) == 3 && dosagent_exit_code(0x0201) == 1 && dosagent_exit_code(-2) == 255);
    return 0;
}
static int message_cases(void)
{
    struct dosagent_request r = {"C:\\GAMES\\DOOM.EXE", "-nosound", "C:\\GAMES", DESK_DOS_RUN_STDIO, 7};
    struct ciuki_message m; memset(&m, 0, sizeof(m));
    m.length = dosagent_message(&r, 9, m.data); m.fd_count = 3; m.fds[0] = 5; m.fds[1] = 6; m.fds[2] = 6; m.sender_pid = 40;
    CHECK(m.length == 28 + 17 + 8 + 8 && m.data[0] == DESK_SHELL_VERSION && m.data[1] == DESK_DOS_RUN);
    struct desk_packet p; struct ciuki_surface_info s; memset(&s, 0, sizeof(s));
    CHECK(desk_parse(&m, 1, &s, &p) && p.opcode == DESK_DOS_RUN && p.serial == 9 && p.flags == DESK_DOS_RUN_STDIO &&
          p.values[0] == 7 && !strcmp(p.argument, "C:\\GAMES\\DOOM.EXE") && !strcmp(p.tooltip, "-nosound") &&
          !strcmp(p.startup_directory, "C:\\GAMES"));
    /* Without STDIO no descriptor may travel; with it exactly three. */
    m.fd_count = 0; m.fds[0] = m.fds[1] = m.fds[2] = 0; CHECK(!desk_parse(&m, 1, &s, &p));
    r.flags = 0; m.length = dosagent_message(&r, 9, m.data); CHECK(desk_parse(&m, 1, &s, &p));
    m.fd_count = 1; CHECK(!desk_parse(&m, 1, &s, &p)); m.fd_count = 0;
    /* The shell keeps its redirection; a relative program or directory, an
     * unknown flag, a zero serial or a server-sent copy are refused. */
    struct dosagent_request shell = {"C:\\WINDOWS\\COMMAND.COM", "/C SETUP.BAT > LOG.TXT", "C:\\SETUP", DESK_DOS_RUN_SHELL, 1};
    m.length = dosagent_message(&shell, 2, m.data);
    CHECK(desk_parse(&m, 1, &s, &p) && p.flags == DESK_DOS_RUN_SHELL && !strcmp(p.tooltip, "/C SETUP.BAT > LOG.TXT"));
    CHECK(!desk_parse(&m, 0, &s, &p));
    struct dosagent_request relative = {"GAME.EXE", "", "", 0, 1};
    m.length = dosagent_message(&relative, 2, m.data); CHECK(!desk_parse(&m, 1, &s, &p));
    struct dosagent_request native = {"/GAMES/GAME.EXE", "", "/GAMES", 0, 1};
    m.length = dosagent_message(&native, 2, m.data); CHECK(desk_parse(&m, 1, &s, &p));
    m.data[8] = 4; CHECK(!desk_parse(&m, 1, &s, &p));
    CHECK(!dosagent_message(&native, 0, m.data));
    /* Fields that do not fit one message are not sent. */
    struct dosagent_request big; memset(&big, 0, sizeof(big));
    memset(big.program, 'A', 160); big.program[0] = 'C'; big.program[1] = ':'; big.program[2] = '\\';
    memset(big.arguments, 'b', 100); memset(big.directory, 'D', 10);
    CHECK(!dosagent_message(&big, 1, m.data));
    big.program[161] = 0; big.arguments[0] = 0; CHECK(dosagent_message(&big, 1, m.data) == 28 + 160 + 10);
    /* Replies: the DOS Box pid, then the exit word; PINGs; others ignored. */
    uint8_t reply[256] = {DESK_SHELL_VERSION, DESK_TASK_RESULT}; int32_t value = 0;
    dosagent_put32(reply + 4, 9); dosagent_put32(reply + 8, DESK_DOS_RUN); dosagent_put32(reply + 12, 77);
    CHECK(dosagent_reply(reply, 16, 9, &value) == 1 && value == 77);
    CHECK(dosagent_reply(reply, 16, 8, &value) == 0);
    dosagent_put32(reply + 8, DESK_DOS_PIPE_EXIT); dosagent_put32(reply + 12, 0x0005);
    CHECK(dosagent_reply(reply, 16, 9, &value) == 2 && value == 5);
    dosagent_put32(reply + 12, (uint32_t)-2); CHECK(dosagent_reply(reply, 16, 9, &value) == 2 && value == -2);
    uint8_t ping[256] = {DESK_SHELL_VERSION, DESK_PING}; dosagent_put32(ping + 4, 31);
    CHECK(dosagent_reply(ping, 8, 9, &value) == 3 && value == 31);
    dosagent_put32(reply + 8, DESK_LAUNCH); CHECK(dosagent_reply(reply, 16, 9, &value) == 0);
    uint8_t hello[256]; CHECK(dosagent_hello(hello) == 4 && hello[0] == DESK_SHELL_VERSION && hello[1] == DESK_HELLO);
    memset(&m, 0, sizeof(m)); m.length = dosagent_hello(m.data); m.sender_pid = 40;
    CHECK(desk_parse(&m, 1, &s, &p) && p.opcode == DESK_HELLO);
    return 0;
}
int main(void)
{
    if (parse_cases() || message_cases()) return 1;
    printf("PASS fx-dosfromwin agent: kernel command line, PSP tail, shell line, DOS_RUN accepted by desk_parse, replies, exit code (%u checks)\n", checks);
    return 0;
}
