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

/* Round 21 (lead decision 5): the system random source for the Expat inside this module. Expat's high quality provider is
 * getentropy() (HAVE_GETENTROPY, lib/random_getentropy.c); Windows 98's msvcrt has none, but the msvcrt of the image has
 * `rand_s` (Wine 10.0 dlls/msvcrt/rand.c: RtlGenRandom, i.e. advapi32 SystemFunction036), which reads the kernel's strong
 * entropy service CIUKI_SYS_GETENTROPY (sdk/win32/advapi32/security.c): the same bytes the CryptoAPI provider and the HTTPS
 * stack get, never a clock or a process id. getentropy's contract (POSIX 2024; Linux getentropy(3)): at most 256 bytes,
 * 0 on success, -1 with errno set otherwise. A failing rand_s fails the call, so Expat falls back exactly as it would
 * for any provider that fails (random_getentropy.c: the caller then uses its own time-based salt). */
extern int __cdecl rand_s(unsigned int *);
extern int *__cdecl _errno(void);
int getentropy(void *buffer, unsigned int count)
{
    unsigned char *p = buffer;
    if (!buffer || count > 256u) { *_errno() = 22; return -1; }   /* EINVAL */
    while (count) {
        unsigned int word = 0, n = count < 4u ? count : 4u;
        if (rand_s(&word)) { *_errno() = 5; return -1; }          /* EIO */
        for (unsigned int i = 0; i < n; ++i) p[i] = (unsigned char)(word >> (8u * i));
        p += n;
        count -= n;
    }
    return 0;
}
