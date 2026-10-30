; Launch the unmodified optional installer from protected D:, as INSTALL.BAT
; does (empty command tail). EC arms the harness keyboard after CONFIG.SYS.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 0x100
%ifndef H57_INSTALLER
%define H57_INSTALLER 'D:\MEDIA\INSTALL\DEICE.EXE'
%endif
    mov sp, stack_top
    mov bx, (image_end-$$+0x100+15)>>4
    mov ah, 0x4a
    int 0x21
    jc failed
    mov dx, directory
    mov ah, 0x3b
    int 0x21
    jc failed
    mov dl, 3
    mov ah, 0x0e
    int 0x21
    mov [block+4], cs
    mov [block+8], cs
    mov [block+12], cs
    mov [saved_sp], sp
    mov al, 1
    out 0xec, al
    mov dx, executable
    mov bx, block
    mov ax, 0x4b00
    int 0x21
    cli
    mov ax, cs
    mov ss, ax
    mov sp, [cs:saved_sp]
    sti
    jc failed
    push cs
    pop ds
    mov ah, 0x4d
    int 0x21
    mov [status], al
    mov si, returned
.print:
    lodsb
    test al, al
    jz .stop
    out 0xe9, al
    jmp .print
.stop:
    mov al, [status]
    out 0xea, al
    hlt
failed:
    mov al, 0xfe
    out 0xea, al
    hlt
directory db 'D:\MEDIA\INSTALL',0
executable db H57_INSTALLER,0
tail db 0,13
block dw 0,tail,0,0x5c,0,0x6c,0
saved_sp dw 0
status db 0
returned db 'H57 deice-original-return',10,0
times 512 db 0
stack_top:
image_end:
