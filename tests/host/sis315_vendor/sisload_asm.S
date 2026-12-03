    .text
    .globl asm_CIpow
asm_CIpow:
    sub $16, %esp
    fstpl 8(%esp)
    fstpl (%esp)
    call pow
    add $16, %esp
    ret
    .globl asm_CIexp
asm_CIexp:
    sub $8, %esp
    fstpl (%esp)
    call exp
    add $8, %esp
    ret
    .globl asm_ftol
asm_ftol:
    sub $12, %esp
    fnstcw (%esp)
    movw (%esp), %ax
    orw $0x0c00, %ax
    movw %ax, 2(%esp)
    fldcw 2(%esp)
    fistpll 4(%esp)
    fldcw (%esp)
    movl 4(%esp), %eax
    movl 8(%esp), %edx
    add $12, %esp
    ret
    .section .note.GNU-stack,"",@progbits
