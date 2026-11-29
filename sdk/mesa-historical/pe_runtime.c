/* SPDX-License-Identifier: MIT
 * CiukiOS PE runtime of the ViRGE module (fx-gpuhist round 20): the two Microsoft i386 compiler contracts the
 * object code needs (the same two as sdk/utah-historical/pe_runtime.c), and nothing else. The Windows 98 CRT
 * adapters (math, iob, static constructors) are sdk/mesa/pe_runtime.c's. */

/* clang's i686-pc-windows-msvc code calls _chkstk for frames above 4 KiB with
 * the byte count in EAX and expects the callee to touch every page and move
 * ESP (the MSVC x86 contract; the same sequence as sdk/gallium/platform/
 * pe_runtime.c, whose GNU alias is ___chkstk). */
__asm__(".text\n"
        ".globl __chkstk\n"
        "__chkstk:\n"
        "    pushl %ecx\n"
        "    leal 8(%esp), %ecx\n"
        "1:  cmpl $0x1000, %eax\n"
        "    jb 2f\n"
        "    subl $0x1000, %ecx\n"
        "    orl $0, (%ecx)\n"
        "    subl $0x1000, %eax\n"
        "    jmp 1b\n"
        "2:  subl %eax, %ecx\n"
        "    orl $0, (%ecx)\n"
        "    movl %esp, %eax\n"
        "    movl %ecx, %esp\n"
        "    movl (%eax), %ecx\n"
        "    movl 4(%eax), %eax\n"
        "    pushl %eax\n"
        "    ret\n");

/* The MSVC marker that floating-point code was compiled (decorated __fltused). */
int _fltused = 1;
