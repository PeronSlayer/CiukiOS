/* fx-bc-dospipe (AX-17): the DOS Box's pipe mode (desktop DOS_PIPE). The
 * Terminal's pipes are the DOS Box's descriptors 0 and 1, which the VM binds
 * at CREATE (CIUKI_DOSVM_BOOT_STDIO) to the redirector names C:\CIUKI$\IN and
 * C:\CIUKI$\OUT; the typed command redirects to them, as Windows 98
 * COMMAND.COM runs "PROG args <in >out". The DOS Box ends with the command
 * and reports the program's INT 21h/4Dh word. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DOSBOX_PIPE_H
#define CIUKI_DOSBOX_PIPE_H
#include <ciuki/abi.h>
#include <errno.h>
#include <stdint.h>
#define DOSBOX_PIPE_REDIRECT " <C:\\CIUKI$\\IN >C:\\CIUKI$\\OUT"
/* FreeCOM reads a typed line of at most MAX_INTERNAL_COMMAND_SIZE (256). */
#define DOSBOX_PIPE_LINE_MAX 254u
/* The errno of a failed EXEC (CIUKI_DOSVM_LAUNCH_FAILED: STATUS.reason is the
 * DOS error of INT 21h/4B00h). */
static inline int32_t dosbox_pipe_errno(uint32_t dos_error)
{
    switch (dos_error) {
    case 2: case 3: case 15: return -ENOENT;
    case 5: return -EACCES;
    case 8: return -ENOMEM;
    case 10: case 11: case 193: return -ENOEXEC;
    default: return -EIO;
    }
}
/* After a STATUS: 1 when the typed command has ended, with *status the
 * program's INT 21h/4Dh word (AL exit code, AH termination type) or -errno;
 * 0 while it runs. launch_sent: the command's final Enter went in. A shell
 * back at its prompt without the armed EXEC returning never ran the program
 * (FreeCOM's "Bad command or file name"). */
static inline int dosbox_pipe_outcome(int launch_sent,uint32_t state,uint32_t changed,uint32_t exit_status,
                                      uint32_t reason,int32_t *status)
{
    if (state==CIUKI_DOSVM_STOPPED) { *status=-EIO; return 1; }
    if (!launch_sent) return 0;
    if (changed&CIUKI_DOSVM_LAUNCH_FAILED) { *status=dosbox_pipe_errno(reason); return 1; }
    if (!(changed&CIUKI_DOSVM_SHELL_READY)) return 0;
    if (changed&CIUKI_DOSVM_PROGRAM_RETURNED)
        *status=exit_status&CIUKI_DOSVM_EXIT_VALID ? (int32_t)(exit_status&0xffffu) : -EIO;
    else *status=-ENOENT;
    return 1;
}
#endif
