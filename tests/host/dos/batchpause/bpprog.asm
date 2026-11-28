; BPPROG.COM (fx-batchpause): a program of a batch. It prints one line through
; DOS and ends; its first argument letter is its exit code (A=1, B=2...).
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
    mov dx, text
    mov ah, 0x09
    int 0x21
    xor al, al
    cmp byte [0x80], 2
    jb .done
    mov al, [0x82]
    and al, 0x1F
.done:
    mov ah, 0x4C
    int 0x21
text db 'BP PROG', 13, 10, '$'
