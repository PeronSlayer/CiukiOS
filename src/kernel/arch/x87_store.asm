; Isolated x87 store evaluation. No waiting instruction follows the foreign
; operation: an unmasked exception stays pending in the returned FNSAVE
; image, never delivered in the kernel. No executable memory is generated.
; The ELF64 entry supports native host tests of the exact same opcodes.
; SPDX-License-Identifier: GPL-2.0-only
%ifidn __OUTPUT_FORMAT__,elf64
bits 64
%define SP rsp
%define IN rdi
%define AFTER rsi
%define DEST rdx
%else
bits 32
%define SP esp
%define IN ecx
%define AFTER edi
%define DEST edx
%endif
section .text
global fpu_x87_store_eval
fpu_x87_store_eval:
%ifidn __OUTPUT_FORMAT__,elf64
    mov eax, ecx
%else
    push edi
    mov ecx, [esp+8]
    mov edi, [esp+12]
    mov edx, [esp+16]
    mov eax, [esp+20]
%endif
    sub SP, 112
    fnsave [SP]
    frstor [IN]
%assign n 0
%rep 20
    cmp eax, n
    je .op%+n
%assign n n+1
%endrep
    jmp .done                     ; selector validated by the C caller
.op0: fst dword [DEST]
    jmp .done
.op1: fstp dword [DEST]
    jmp .done
.op2: fst qword [DEST]
    jmp .done
.op3: fstp qword [DEST]
    jmp .done
.op4: fstp tword [DEST]
    jmp .done
.op5: fist word [DEST]
    jmp .done
.op6: fistp word [DEST]
    jmp .done
.op7: fist dword [DEST]
    jmp .done
.op8: fistp dword [DEST]
    jmp .done
.op9: fistp qword [DEST]
    jmp .done
.op10: fbstp [DEST]
    jmp .done
.op11: fnstcw [DEST]
    jmp .done
.op12: fnstsw [DEST]
    jmp .done
.op13: fnstenv [DEST]
    jmp .done
.op14: fnsave [DEST]
    jmp .done
.op15: o16 fnstenv [DEST]
    jmp .done
.op16: o16 fnsave [DEST]
    jmp .done
.op17: fisttp word [DEST]
    jmp .done
.op18: fisttp dword [DEST]
    jmp .done
.op19: fisttp qword [DEST]
.done:
    fnsave [AFTER]
    frstor [SP]
    add SP, 112
%ifnidn __OUTPUT_FORMAT__,elf64
    pop edi
%endif
    ret
section .note.GNU-stack noalloc noexec nowrite progbits
