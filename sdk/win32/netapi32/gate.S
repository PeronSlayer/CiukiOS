# SPDX-License-Identifier: LGPL-2.1-or-later
.text
.globl _netapi32_syscall
_netapi32_syscall:
 pushl %ebp
 pushl %ebx
 pushl %esi
 pushl %edi
 movl 20(%esp),%eax
 movl 24(%esp),%ebx
 movl 28(%esp),%ecx
 movl 32(%esp),%edx
 movl 36(%esp),%esi
 xorl %edi,%edi
 xorl %ebp,%ebp
 int $0x80
 popl %edi
 popl %esi
 popl %ebx
 popl %ebp
 retl
