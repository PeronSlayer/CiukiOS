/* SPDX-License-Identifier: MIT
 * fx-sshrun: production SSH dispatch, cmd adapter, bridge wire validation and
 * desktop launch provider, on fake spawn/session/launcher seams. */
#include "../../../apps/sshd/shell/shell.h"
#include "../../../apps/terminal/console.h"
#include "../../../apps/terminal/settings.h"
#include "../../../apps/desktop/console_bridge.h"
#include "../../../apps/desktop/desktop.h"
#include "../../../apps/desktop/run_model.h"
#include "../../../apps/desktop/win32_adapter.h"
#include "fake_vfs.h"
#include <ciuki/spawn.h>
#include <ciuki/recovery.h>
#include <assert.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <sys/wait.h>

static struct term_console *console;
static struct desktop *desktop;
static struct term_console_state state;
static struct desk_bridge_request last;
static unsigned spawns, launches, exchanges, got_count;
static int child_status, target_result = 123;
static char got_program[64], got_args[6][176], audit_text[1024];

void shell_audit(const struct shell *s, const char *format, ...)
{ (void)s; va_list ap; va_start(ap, format); vsnprintf(audit_text, sizeof(audit_text), format, ap); va_end(ap); }
int shell_status(struct shell *s) { (void)s; abort(); }
int shell_logs(struct shell *s, const char *name) { (void)s; (void)name; abort(); }
int shell_screenshot(struct shell *s, const char *path) { (void)s; (void)path; abort(); }
int shell_areatest(struct shell *s, int n, char **a) { (void)s; (void)n; (void)a; abort(); }
int ciuki_power(uint32_t action) { (void)action; abort(); }
int ciuki_proc_list(void *p, uint32_t n) { (void)p; (void)n; abort(); }
int ciuki_proc_terminate(ciuki_pid_t pid, int sig, int fd) { (void)pid; (void)sig; (void)fd; abort(); }
int ciuki_security_process(uint32_t pid, struct ciuki_credential *c) { (void)pid; (void)c; abort(); }
int ciuki_task_dump(uint32_t flags, char *text, size_t cap, struct ciuki_task_dump *d)
{ (void)flags; (void)text; (void)cap; (void)d; abort(); }
/* ASan retains the other provider's static font-services table. These seams
 * must never be called by a program launch. */
uint32_t ciuki_syscall(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g)
{ (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; abort(); }
uint32_t desk_w32_exchange(const void *a, uint32_t b, void *c, uint32_t d, uint32_t *e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; abort(); }
int desk_w32_native_path(const char *a, char *b, size_t c) { (void)a; (void)b; (void)c; abort(); }
int desk_w32_windows_path(const char *a, char *b, size_t c) { (void)a; (void)b; (void)c; abort(); }

int __wrap_stat(const char *path, struct stat *st)
{
    if (!strcmp(path, "/Programs/control") || !strcmp(path, "/Programs/netsurf") || !strcmp(path, "/Programs/dosbox")) {
        memset(st, 0, sizeof(*st)); st->st_mode = S_IFREG; return 0;
    }
    errno = ENOENT; return -1;
}
ciuki_pid_t ciuki_spawn(const char *path, char *const argv[], char *const env[], const struct ciuki_spawn_fd *fds, uint32_t n, uint32_t flags)
{
    (void)env;
    assert(!strcmp(path, SHELL_COMMAND_DIR "/cmd") && n == 3 && flags == CIUKI_SPAWN_NEW_GROUP);
    for (unsigned i = 0; i < n; i++) assert(fds[i].source == (int)i && fds[i].target == (int)i);
    assert(!strcmp(argv[0], "cmd") && !strcmp(argv[1], "--console-launch"));
    int argc = 0; while (argv[argc]) argc++;
    spawns++;
    child_status = term_console_main(console, argc, (char **)argv);
    return 456;
}
pid_t __wrap_waitpid(pid_t pid, int *status, int options)
{ assert(pid == 456 && !options); *status = child_status << 8; return pid; }

int desk_task_launch_args(struct desktop *d, const char *name, const char *const *args, unsigned count)
{
    assert(d == desktop && count <= 6);
    launches++; got_count = count; snprintf(got_program, sizeof(got_program), "%s", name);
    for (unsigned i = 0; i < count; i++) snprintf(got_args[i], sizeof(got_args[i]), "%s", args[i]);
    return target_result;
}
int desk_task_launch(struct desktop *d, const char *name, const char *argument)
{ return desk_task_launch_args(d, name, argument ? &argument : NULL, argument ? 1 : 0); }
static int query_console(void *ctx, struct term_console_state *s) { (void)ctx; *s = state; return 0; }
static int exchange(void *ctx, uint32_t session, const struct desk_bridge_request *q, struct desk_bridge_reply *r)
{
    (void)ctx; assert(session == 7 && !desk_bridge_validate(q)); exchanges++; last = *q;
    memset(r, 0, sizeof(*r)); r->magic = q->magic; r->version = q->version; r->op = q->op; r->serial = q->serial;
    r->result = desk_console_bridge_launch(desktop, q); return 0;
}
static void output(void *ctx, const char *s, size_t n) { (void)ctx; (void)s; (void)n; }
static const struct term_settings_host settings = {.console = query_console, .bridge = exchange};

static int run(const char *line)
{
    char text[1024]; strcpy(text, line); char *words[SHELL_ARGS_MAX];
    int n = shell_split(text, words, SHELL_ARGS_MAX);
    if (n < 0) return 2;
    struct shell shell = {.admin = true, .user = "CiukiUser", .peer = "127.0.0.1"};
    return shell_execute(&shell, n, words);
}
static void parity(const char *line, unsigned count, const char *const *expected)
{
    unsigned before = launches;
    assert(!run(line) && launches == before + 1 && got_count == count);
    /* Run's actual argument parser must produce exactly the same words. */
    char target[260], text[DESK_RUN_MAX], *words[6];
    assert(!desk_run_split(line + strlen("ciuki-run "), target, text));
    int n = fm_launch_arguments(text, words, 6);
    assert(n == (int)count && !strcmp(target, got_program));
    for (unsigned i = 0; i < count; i++) assert(!strcmp(got_args[i], expected[i]) && !strcmp(words[i], expected[i]));
}
int main(void)
{
    console = calloc(1, sizeof(*console)); desktop = calloc(1, sizeof(*desktop)); assert(console && desktop);
    console->t.host.output = output; console->t.host.settings = &settings;
    strcpy(console->t.cwd, "/CiukiOS/Users/CiukiUser/Documents");
    state = (struct term_console_state){.self_uid = 1000, .console_session_id = 7, .console_uid = 1000};
    strcpy(state.user, "CiukiUser"); desktop->shell = 1;
    parity("ciuki-run control --panel=display", 1, (const char *const[]){"--panel=display"});
    parity("ciuki-run netsurf https://www.netsurf-browser.org/", 1, (const char *const[]){"https://www.netsurf-browser.org/"});
    parity("ciuki-run dosbox \"--name=DOOM\" \"\\DOOM\\DOOM.EXE -config CIUKI.CFG\"", 2,
           (const char *const[]){"--name=DOOM", "\\DOOM\\DOOM.EXE -config CIUKI.CFG"});
    parity("ciuki-run dosbox C:\\DOOM\\DOOM.EXE \"a b\" \"\" \"a\\\"b\" \"C:\\Games\\\\\"", 5,
           (const char *const[]){"C:\\DOOM\\DOOM.EXE", "a b", "", "a\"b", "C:\\Games\\"});
    parity("ciuki-run control relative.txt ../sibling.txt \"; & | > %HOME%\"", 3,
           (const char *const[]){"relative.txt", "../sibling.txt", "; & | > %HOME%"});
    parity("ciuki-run dosbox C:\\Games\\ next", 2, (const char *const[]){"C:\\Games\\", "next"});
    parity("ciuki-run control", 0, NULL);
    parity("ciuki-run control a b c d e f", 6, (const char *const[]){"a", "b", "c", "d", "e", "f"});
    struct desk_bridge_request old = last; old.version = 1;
    assert(desk_bridge_validate(&old) == -EINVAL);
    /* Run refuses unmatched double quotes too; no child or bridge request. */
    unsigned before = spawns, sent = exchanges;
    assert(run("ciuki-run dosbox \"unfinished") == 2 && spawns == before && exchanges == sent);
    char target[260], text[DESK_RUN_MAX]; assert(desk_run_split("dosbox \"unfinished", target, text) == -EINVAL);
    assert(run("ciuki-run ../control x") == 127 && exchanges == sent);
    assert(run("ciuki-run control a b c d e f g") == 1 && exchanges == sent);
    char huge[256]; memset(huge, 'x', sizeof(huge)); huge[255] = 0;
    assert(term_console_launch_args(&console->t, "control", (const char *const[]){huge}, 1) == -E2BIG && exchanges == sent);
    /* Exact byte bound, empty words and hidden control bytes after a NUL. */
    huge[175] = 0;
    assert(!desk_bridge_pack_args(&last, (const char *const[]){huge}, 1) && !desk_bridge_validate(&last));
    last.values[2]--; assert(desk_bridge_validate(&last) == -EINVAL);
    assert(!desk_bridge_pack_args(&last, (const char *const[]){"", "x"}, 2));
    last.argument[1] = '\n'; assert(desk_bridge_validate(&last) == -EINVAL);
    assert(!desk_bridge_pack_args(&last, NULL, 0)); last.values[0] = 2; assert(desk_bridge_validate(&last) == -EINVAL);
    assert(!desk_bridge_pack_args(&last, NULL, 0)); strcpy(last.program, "shell-open"); assert(desk_bridge_validate(&last) == -EINVAL);
    /* The same-user checks still precede transport; a gate after connect is
     * checked by the actual desktop provider, and target errors propagate. */
    before = launches;
    state.console_uid = 1001; assert(run("ciuki-run control --panel=display") == 126 && exchanges == sent);
    state.console_uid = 1000; state.console_state = CIUKI_SECURITY_CONSOLE_TRUSTED;
    assert(run("ciuki-run control --panel=display") == 126 && exchanges == sent);
    state.console_state = 0; state.console_session_id = 0;
    assert(run("ciuki-run control --panel=display") == 1 && exchanges == sent);
    state.console_session_id = 7; desktop->sh.user_gate = 1;
    assert(run("ciuki-run control --panel=display") == 126 && launches == before);
    desktop->sh.user_gate = 0; target_result = -EACCES;
    assert(run("ciuki-run control --panel=display") == 126);
    target_result = -ENOENT; assert(run("ciuki-run control --panel=display") == 1);
    /* SCP's own restrictions remain, including through ciuki-run. */
    assert(run("ciuki-run scp -f /System/Settings/users.dat") == 126);
    term_env_free(&console->t); free(console); free(desktop);
    puts("sshrun: PASS (SSH -> cmd -> validated bridge -> Run argv, quoting, bounds, refusals)");
    return 0;
}
