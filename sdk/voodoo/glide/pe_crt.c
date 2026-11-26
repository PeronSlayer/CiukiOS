/* SPDX-License-Identifier: MIT
 * fx-voodoo12 round 3: the two C-runtime entry points the Glide game DLLs
 * (dll.py) need beyond the existing msvcrt.dll exports, as the Mesa PE
 * modules supply them (sdk/mesa/pe_runtime.c, sdk/gallium/platform/
 * pe_runtime.c):
 *   - __acrt_iob_func(n): the Wine CRT headers reach stdin/stdout/stderr
 *     through the UCRT name; msvcrt.dll has __iob_func;
 *   - __chkstk (i386 MSVC ABI): EAX = bytes of a frame above one page; the
 *     pages are touched downwards from the current one, then ESP is lowered
 *     by EAX and the return address moved to the new top, so the caller
 *     returns with its frame allocated (the contract clang's
 *     i686-pc-windows-msvc code generation calls). */
#include <stdio.h>
__declspec(dllimport) FILE *__cdecl __iob_func(void);
static FILE *iob(unsigned n) { return __iob_func() + n; }
FILE *(*const cg_iob_import)(unsigned) __asm__("__imp____acrt_iob_func") = iob;
__asm__(".text\n"
        ".globl __chkstk\n"
        "__chkstk:\n"
        " pushl %ecx\n"
        " leal 4(%esp), %ecx\n"          /* the return address slot: ESP at entry */
        " subl %eax, %ecx\n"             /* the new top */
        " movl %esp, %eax\n"
        " andl $-4096, %eax\n"
        "1: cmpl %eax, %ecx\n"
        " jae 2f\n"
        " subl $4096, %eax\n"
        " testl %eax, (%eax)\n"
        " jmp 1b\n"
        "2: movl %ecx, %eax\n"
        " popl %ecx\n"
        " xchgl %eax, %esp\n"
        " movl (%eax), %eax\n"
        " movl %eax, (%esp)\n"
        " retl\n");
