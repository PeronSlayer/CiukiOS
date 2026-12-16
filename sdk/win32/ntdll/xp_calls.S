/* XP SP2/SP3 x86 native service entries. Link this object first in the
 * fixed builtin. Both Ki entries dispatch in user mode. Only the CiukiOS
 * implementation makes the usual copied-record kernel calls.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
.text
.globl _KiFastSystemCall, _KiFastSystemCallRet, _KiIntSystemCall
_KiFastSystemCall:                      /* KUSER.SystemCall, RVA 1000 */
    jmp _KiIntSystemCall
.p2align 4
_KiFastSystemCallRet:                   /* KUSER.SystemCallReturn, RVA 1010 */
    ret
_KiIntSystemCall:
    cmpl $284, %eax
    jae 3f
    movl services(,%eax,8), %ecx
    testl %ecx, %ecx
    jz 3f
    movl services+4(,%eax,8), %eax
    /* Stack on entry: thunk continuation, caller return, arguments.
     * Give stdcall a copy. Its ret pops that copy and the thunk's ret
     * pops the original. No nonvolatile register is touched. */
    movl %esp, %edx
    testl %eax, %eax
    jz 2f
1:  pushl 4(%edx,%eax)
    subl $4, %eax
    jnz 1b
2:  call *%ecx
    jmp _KiFastSystemCallRet
3:  movl $0xc000001c, %eax             /* STATUS_INVALID_SYSTEM_SERVICE */
    ret

.section .rdata,"dr"
.p2align 3
services:
.macro service id, name, bytes
    .org services + 8 * \id
    .long "_xp_Nt\name@\bytes", \bytes
    .text
    .p2align 4
    .globl "_Nt\name@\bytes", "_Zw\name@\bytes"
"_Nt\name@\bytes":
"_Zw\name@\bytes":
    movl $\id, %eax
    movl $0x7ffe0300, %edx
    call *(%edx)
    ret $\bytes
    .section .rdata,"dr"
.endm
/* IDs from j00ru x86 nt-per-system.json. The decorated C references
 * also make a stack-byte mismatch a link error. */
service 17, AllocateVirtualMemory, 24
service 24, ClearEvent, 4
service 25, Close, 4
service 41, CreateKey, 28
service 59, DelayExecution, 8
service 63, DeleteKey, 4
service 78, FlushInstructionCache, 12
service 81, FlushWriteBuffer, 0
service 83, FreeVirtualMemory, 16
service 119, OpenKey, 12
service 137, ProtectVirtualMemory, 20
service 138, PulseEvent, 8
service 144, QueryDefaultUILanguage, 4
service 151, QueryInformationFile, 20
service 154, QueryInformationProcess, 20
service 157, QueryInstallUILanguage, 4
service 165, QueryPerformanceCounter, 8
service 173, QuerySystemInformation, 16
service 174, QuerySystemTime, 4
service 178, QueryVirtualMemory, 24
service 188, ReleaseMutant, 8
service 189, ReleaseSemaphore, 12
service 202, ResetEvent, 8
service 219, SetEvent, 8
service 229, SetInformationThread, 16
service 250, SignalAndWaitForSingleObject, 16
service 270, WaitForMultipleObjects, 20
service 271, WaitForSingleObject, 12
service 278, YieldExecution, 0
.org services + 8 * 284

/* lld puts the export directory after .text contributions when merging
 * .rdata into .text. End on a page boundary so the first export page
 * never shares a page with the last instruction. */
.section .text$zz,"xr"
.p2align 12
.fill 4096, 1, 0xcc
