; fx-inst-win16: the x87 primitives of WIN87EM.DLL _fpMath (Wine 10.0
; dlls/win87em.dll16/win87em.c WIN87_Init, WIN87_SetCtrlWord,
; WIN87_ClearCtrlWord, cases 6 and 8), run as guest code so that they act on
; the task's own coprocessor state. The host (run.c) keeps Wine's emulator
; variables and calls one routine per step with a far call; each ends RETF.
; Assembled with nasm -f bin into win87em.inc (tests/host/win16 checks it).
; SPDX-License-Identifier: LGPL-2.1-or-later
bits 16
org 0
init:                   ; 00h  WIN87_Init: FNINIT twice
        fninit
        fninit
        retf
setcw:                  ; 05h  WIN87_SetCtrlWord: FLDCW of CX
        push bp
        mov bp, sp
        push cx
        fldcw [ss:bp-2]
        mov sp, bp
        pop bp
        retf
clear:                  ; WIN87_ClearCtrlWord: FCLEX
        fnclex
        retf
status:                 ; case 8: FSTSW AX
        fnstsw ax
        retf
round:                  ; case 6: FRNDINT with rounding control 11b, the control word kept
        push bp
        mov bp, sp
        sub sp, 4
        fnstcw [ss:bp-2]
        fnstcw [ss:bp-4]
        or word [ss:bp-4], 0x0c00
        fldcw [ss:bp-4]
        frndint
        fldcw [ss:bp-2]
        mov sp, bp
        pop bp
        retf
