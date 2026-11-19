/* fx-inst-acceptance / fx-installcompat: a Windows 3.1 setup that WinExecs a
 * Win32 program. Run from the installer CD (D:\WIN16\WINEXEC.EXE), it starts,
 * by full path as MS Setup does, CHILD16.EXE, an authored PE
 * (tests/win32/fixtures/installers/compatchild.c): the child verifies its own
 * fully qualified module name and writes C:\WINDOWS\TEMP\CC-six.TXT. The setup
 * records "OK winexec-pe" and "DONE <failures>" in C:\WINDOWS\TEMP\W16.LOG.
 * WinExec returns at least 32 on success (Windows 3.1 SDK); a Win32 program is
 * started through the shell's CreateProcess (docs/validation/fx-installcompat.md
 * part 2 item 2).
 *
 * With the argument `bat` (acc-installer-win16-winexec-bat) the setup instead
 * WinExecs the DOS batch SETUPW.BAT beside it, by full path (the Windows 3.1
 * search by bare name is covered by the hosted test
 * tests/host/win16/host_execution_test.c) and then looks for the batch's output, D:\WINDOWS\TEMP\W16BAT.TXT in
 * the DOS session (fx-dosfromwin: the host C: is D: to DOS), which is
 * C:\WINDOWS\TEMP\W16BAT.TXT to the setup, for up to a minute. The log is
 * C:\WINDOWS\TEMP\W16B.LOG: "OK winexec-bat" (WinExec returned at least 32),
 * "OK bat-output" (the file holds "ok"), "DONE <failures>". `bat nowait` skips
 * the wait for the output (the hosted harness has no DOS Box).
 * Open Watcom 1.9, as setup16.c. No commercial bytes. SPDX-License-Identifier: MIT */
#include <windows.h>
#include <string.h>

static HFILE log_file;
static int failures;

static void line(const char *text)
{
    _lwrite(log_file, text, lstrlen(text));
}

static void verdict(const char *name, UINT result)
{
    char text[64];
    if (result >= 32) {
        lstrcpy(text, "OK ");
        lstrcat(text, name);
    } else {
        failures++;
        lstrcpy(text, "FAIL ");
        lstrcat(text, name);
    }
    lstrcat(text, "\r\n");
    line(text);
}

static int output_ok(void)
{
    char text[8];
    HFILE f = _lopen("C:\\WINDOWS\\TEMP\\W16BAT.TXT", OF_READ);
    int n;
    if (f == HFILE_ERROR)
        return 0;
    n = _lread(f, text, 2);
    _lclose(f);
    return n == 2 && text[0] == 'o' && text[1] == 'k';
}

static void bat(const char *folder, int wait)
{
    char command[160];
    DWORD begin = GetTickCount();
    UINT result;
    OFSTRUCT of;
    OpenFile("C:\\WINDOWS\\TEMP\\W16BAT.TXT", &of, OF_DELETE);   /* no output of an earlier run */
    lstrcpy(command, folder);
    lstrcat(command, "\\SETUPW.BAT");
    result = WinExec(command, SW_SHOWNORMAL);
    verdict("winexec-bat", result);
    if (!wait || result < 32)
        return;
    while (!output_ok() && GetTickCount() - begin < 60000L)
        Yield();
    if (output_ok())
        line("OK bat-output\r\n");
    else {
        failures++;
        line("FAIL bat-output\r\n");
    }
}

int PASCAL WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR cmd, int show)
{
    char module[144], folder[144], command[300];
    int n, batch = 0;
    (void)prev; (void)show;
    if (cmd && cmd[0] == 'b' && cmd[1] == 'a' && cmd[2] == 't')
        batch = cmd[3] == ' ' && cmd[4] == 'n' ? 2 : 1;
    log_file = _lcreat(batch ? "C:\\WINDOWS\\TEMP\\W16B.LOG" : "C:\\WINDOWS\\TEMP\\W16.LOG", 0);
    if (log_file == HFILE_ERROR)
        return 3;
    n = GetModuleFileName(inst, module, sizeof module);
    while (n > 0 && module[n - 1] != '\\')
        n--;
    if (n < 4) {
        line("FAIL module\r\n");
        _lclose(log_file);
        return 2;
    }
    _fmemcpy(folder, module, n - 1);
    folder[n - 1] = 0;
    if (batch) {
        bat(folder, batch == 1);
        goto finish;
    }
    /* "<folder>\CHILD16.EXE six \WIN16\CHILD16.EXE *": "*" accepts any current directory. */
    lstrcpy(command, folder);
    lstrcat(command, "\\CHILD16.EXE six \\WIN16\\CHILD16.EXE *");
    verdict("winexec-pe", WinExec(command, SW_SHOWNORMAL));
finish:
    {
        char done[16];
        lstrcpy(done, "DONE 0\r\n");
        done[5] = (char)('0' + failures % 10);
        line(done);
    }
    _lclose(log_file);
    return failures;
}
