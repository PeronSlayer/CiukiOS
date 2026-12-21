; fx-tdfxfin Part 11: isolated x87 evaluation of the memory-source forms
; (loads, arithmetic with a memory operand, FLDCW/FLDENV/FRSTOR) for the
; trapped user windows of vm/user_trap.c, beside the store evaluator
; (x87_store.asm) and in its form: the caller's 108-byte FNSAVE image is
; loaded, one fixed instruction reads the staged operand at SRC, and the
; result is saved again with FNSAVE. No waiting instruction follows the
; operation: an unmasked exception stays pending in the returned image and
; is delivered to the thread at its next waiting x87 instruction, as the
; processor delivers it (Intel SDM Vol. 1 8.6, 8.7). No executable memory
; is generated. The ELF64 entry supports native host tests.
; SPDX-License-Identifier: GPL-2.0-only
%ifidn __OUTPUT_FORMAT__,elf64
bits 64
%define SP rsp
%define IN rdi
%define AFTER rsi
%define SRC rdx
%else
bits 32
%define SP esp
%define IN ecx
%define AFTER edi
%define SRC edx
%endif
section .text
global fpu_x87_load_eval
fpu_x87_load_eval:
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
%rep 44
    cmp eax, n
    je .op%+n
%assign n n+1
%endrep
    jmp .done                     ; selector validated by the C caller
.op0: fadd dword [SRC]
    jmp .done
.op1: fmul dword [SRC]
    jmp .done
.op2: fcom dword [SRC]
    jmp .done
.op3: fcomp dword [SRC]
    jmp .done
.op4: fsub dword [SRC]
    jmp .done
.op5: fsubr dword [SRC]
    jmp .done
.op6: fdiv dword [SRC]
    jmp .done
.op7: fdivr dword [SRC]
    jmp .done
.op8: fadd qword [SRC]
    jmp .done
.op9: fmul qword [SRC]
    jmp .done
.op10: fcom qword [SRC]
    jmp .done
.op11: fcomp qword [SRC]
    jmp .done
.op12: fsub qword [SRC]
    jmp .done
.op13: fsubr qword [SRC]
    jmp .done
.op14: fdiv qword [SRC]
    jmp .done
.op15: fdivr qword [SRC]
    jmp .done
.op16: fiadd dword [SRC]
    jmp .done
.op17: fimul dword [SRC]
    jmp .done
.op18: ficom dword [SRC]
    jmp .done
.op19: ficomp dword [SRC]
    jmp .done
.op20: fisub dword [SRC]
    jmp .done
.op21: fisubr dword [SRC]
    jmp .done
.op22: fidiv dword [SRC]
    jmp .done
.op23: fidivr dword [SRC]
    jmp .done
.op24: fiadd word [SRC]
    jmp .done
.op25: fimul word [SRC]
    jmp .done
.op26: ficom word [SRC]
    jmp .done
.op27: ficomp word [SRC]
    jmp .done
.op28: fisub word [SRC]
    jmp .done
.op29: fisubr word [SRC]
    jmp .done
.op30: fidiv word [SRC]
    jmp .done
.op31: fidivr word [SRC]
    jmp .done
.op32: fld dword [SRC]
    jmp .done
.op33: fld qword [SRC]
    jmp .done
.op34: fld tword [SRC]
    jmp .done
.op35: fild dword [SRC]
    jmp .done
.op36: fild word [SRC]
    jmp .done
.op37: fild qword [SRC]
    jmp .done
.op38: fbld [SRC]
    jmp .done
.op39: fldcw [SRC]
    jmp .done
.op40: fldenv [SRC]
    jmp .done
.op41: o16 fldenv [SRC]
    jmp .done
.op42: frstor [SRC]
    jmp .done
.op43: o16 frstor [SRC]
.done:
    fnsave [AFTER]
    frstor [SP]
    add SP, 112
%ifnidn __OUTPUT_FORMAT__,elf64
    pop edi
%endif
    ret
section .note.GNU-stack noalloc noexec nowrite progbits
