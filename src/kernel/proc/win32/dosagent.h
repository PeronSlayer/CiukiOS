/* fx-dosfromwin: the common spawn admission's MS-DOS step. Included by
 * personality.c after is5boot.h (is5_kernel_string).
 *
 * Every caller reaches w32_spawn for an MZ image or a DOS name (.COM, .PIF,
 * .BAT): Win32 CreateProcess and everything built on it (WinExec,
 * ShellExecute, LoadModule, the C runtime's system()), the Win16 host's
 * KERNEL.WinExec/LoadModule (sdk/win16/host/run.c hands DOS images to
 * CreateProcess) and native spawns. An MS-DOS program is started as the DOS
 * agent instead, the way Wine 10.0 starts winevdm (dlls/kernelbase/process.c
 * create_vdm_process: image = the agent, command line = "agent --app-name
 * \"program\" original-command-line") and Windows 98 lets WINOLDAP stand for
 * the VM ("When the MS-DOS-based application terminates, WINOLDAP retrieves
 * the application's exit code. Then WINOLDAP itself terminates, using the
 * retrieved exit code as its own exit code", Microsoft KB Q83301). The
 * caller's process handle is the agent's: WaitForSingleObject returns when
 * the DOS window's program ends and GetExitCodeProcess returns its exit
 * code. Environment, current directory, startup information and standard
 * descriptors are the agent's own, inherited from the caller by the normal
 * spawn. SPDX-License-Identifier: GPL-2.0-only */
static int dos_redirect(struct process *p, const struct ciuki_file *file,
                        const struct proc_strings *s, uint64_t mask)
{
    char *buffer = w32_alloc(FS_PATH_BYTES + 32768 * 2);
    if (!buffer) return -ENOMEM;
    char *source = buffer, *original = source + FS_PATH_BYTES, *command = original + 32768;
    int err = is5_kernel_string(s, s->argv[0], source, FS_PATH_BYTES);
    int kind = err ? W32_DOS_NONE : w32_dos_kind(file, source);
    if (err || kind == W32_DOS_NONE) { w32_free(buffer, FS_PATH_BYTES + 32768 * 2); return err ? err : 1; }
    original[0] = 0;
    if (s->argc == 2) err = is5_kernel_string(s, s->argv[1], original, 32768);
    if (!err) err = w32_dos_command(command, 32768, false, source, original);
    if (err) {
        klog("[win32] dos agent pid=%u kind=%u check=command-line errno=%u", p->pid, (unsigned)kind, (unsigned)-err);
        w32_free(buffer, FS_PATH_BYTES + 32768 * 2); return err;
    }
    struct proc_strings *next = proc_strings_new();
    if (!next) { w32_free(buffer, FS_PATH_BYTES + 32768 * 2); return -ENOMEM; }
    static const char agent[] = W32_DOS_AGENT;
    err = proc_strings_add(next, agent, sizeof(agent), false);
    if (!err) err = proc_strings_add(next, command, (uint32_t)strlen(command) + 1, false);
    for (unsigned i = 0; !err && i < s->envc; i++) {
        err = is5_kernel_string(s, s->envp[i], original, 32768);
        if (!err) err = proc_strings_add(next, original, (uint32_t)strlen(original) + 1, true);
    }
    struct ciuki_file replacement = {0};
    if (!err) err = w32_loader_exec_open(p, agent, &replacement); /* fx-dllcache2: image cache */
    if (err == -ENOENT) klog("[win32] load check=dos-agent-missing error=2 image=%s", agent);
    /* The agent is a PE: the recursion ends there. */
    if (!err && w32_dos_kind(&replacement, agent) != W32_DOS_NONE) err = -ENOEXEC;
    if (!err) {
        klog("[win32] dos agent pid=%u kind=%u", p->pid, (unsigned)kind);
        err = w32_spawn(p, &replacement, next, mask);
    }
    if (replacement.close) replacement.close(replacement.cookie);
    proc_strings_free(next);
    w32_free(buffer, FS_PATH_BYTES + 32768 * 2);
    return err;
}
