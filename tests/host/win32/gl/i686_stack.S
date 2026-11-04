/* SPDX-License-Identifier: MIT */
.text
.globl _start
_start:
  call test_alignment
  movl %eax, %ebx
  movl $1, %eax
  int $0x80
.globl call_offset
call_offset:
  pushl %ebp
  movl %esp, %ebp
  andl $-16, %esp
  subl 8(%ebp), %esp
  subl $16, %esp
  movl 12(%ebp), %eax
  movl %eax, (%esp)
  movl 16(%ebp), %eax
  movl %eax, 4(%esp)
  movl 20(%ebp), %eax
  movl %eax, 8(%esp)
  movl 24(%ebp), %eax
  movl %eax, 12(%esp)
  call sw_triangle
  movl %ebp, %esp
  popl %ebp
  ret
.section .note.GNU-stack,"",@progbits
