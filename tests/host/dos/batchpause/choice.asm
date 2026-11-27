; CHOICE.COM (fx-batchpause): a stand-in for the DOS CHOICE command in a
; batch: it prints its argument text and "[Y,N]?", reads keys with the DOS
; character input function 08h (no echo) until Y or N, echoes the letter and
; ends with ERRORLEVEL 1 (Y) or 2 (N), as "CHOICE /C:YN text" does for
; "IF ERRORLEVEL". A key wait of a program, under its own EXEC record.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
    mov si, 0x81
    xor ch, ch
    mov cl, [0x80]
    jcxz .asked
.text:
    lodsb
    mov dl, al
    mov ah, 0x02
    int 0x21
    loop .text
.asked:
    mov dx, prompt
    mov ah, 0x09
    int 0x21
.key:
    mov ah, 0x08
    int 0x21
    and al, 0xDF
    mov bl, 1
    cmp al, 'Y'
    je .answer
    mov bl, 2
    cmp al, 'N'
    jne .key
.answer:
    mov dl, al
    mov ah, 0x02
    int 0x21
    mov dx, newline
    mov ah, 0x09
    int 0x21
    mov al, bl
    mov ah, 0x4C
    int 0x21
prompt db ' [Y,N]?$'
newline db 13, 10, '$'
