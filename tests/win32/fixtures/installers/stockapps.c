/* SPDX-License-Identifier: MIT -- H1 ShellExecute App Paths and Read Me probe. */
#include <w32/shell.h>
extern HANDLE W32API LoadLibraryA(const char *);
extern void W32API ExitProcess(unsigned int) __attribute__((noreturn));
typedef HANDLE (W32API *execute_fn)(HANDLE, const char *, const char *, const char *, const char *, int);
void W32API entry(void)
{
    HANDLE module = LoadLibraryA("ciukishell.dll");
    if (!module) ExitProcess(1);
    execute_fn execute = (execute_fn)GetProcAddress(module, "ShellExecuteA");
    if (!execute) ExitProcess(2);
    static const char *const names[] = {"wordpad.exe", "mspaint.exe", "notepad.exe", "C:\\WINDOWS\\write.exe"};
    for (unsigned i = 0; i < sizeof(names) / sizeof(*names); i++) {
        const char *args = i == 3 ? "\"c:\\Team17\\Worms Armageddon\\readme.rtf\"" : 0;
        if ((uintptr_t)execute(0, "open", names[i], args, 0, 1) <= 32) ExitProcess(3 + i);
    }
    FreeLibrary(module);
    ExitProcess(0);
}
