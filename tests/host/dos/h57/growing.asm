; One open file: real INT 21h -> FreeDOS fork -> 1109h -> DFV2 IFS.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
    mov dx, critical
    mov ax, 0x2524
    int 0x21
    mov cx, CHUNK / 2
    mov di, buffer
    mov ax, 0x5a5a
    rep stosw
%ifdef REPLACE
    ; Replace an existing destination through the LFN entry, then use the
    ; ordinary seek/write/close path as FreeCOM COPY does.
    mov ax, 0x716c
    mov bx, 0x42
    xor cx, cx
    mov dx, 0x12
    mov si, name
    xor di, di
    int 0x21
    jc failed
    cmp cx, 3
    jne failed
    mov bx, ax
    mov ax, 0x4202
    xor cx, cx
    xor dx, dx
    int 0x21
    jc failed
    or ax, dx
    jnz failed
%else
    mov dx, name
    xor cx, cx
    mov ah, 0x3c
    int 0x21
    jc failed
    mov bx, ax
%endif
%ifdef PREALLOC
    ; FreeCOM COPY first seeks to source length and writes zero bytes.
    mov ax, 0x4200
    mov cx, TOTAL >> 16
    mov dx, TOTAL & 0xffff
    int 0x21
    jc failed
    mov ah, 0x40
    xor cx, cx
    int 0x21
    jc failed
    mov ax, 0x4200
    xor cx, cx
    xor dx, dx
    int 0x21
    jc failed
%endif
    mov cx, CHUNK
    mov dx, buffer
    mov ah, 0x40
    int 0x21
    jc failed
    ; Force PIT due -> new write postpones it -> supervisor dispatch.
    mov al, 0x30
    out 0xeb, al
    mov si, TOTAL / CHUNK - 1
.loop:
    mov cx, CHUNK
    mov dx, buffer
    mov ah, 0x40
    int 0x21
    jc failed
    cmp ax, CHUNK
    jne failed
    dec si
    jnz .loop
%ifdef PREALLOC
    ; FreeCOM also truncates to the final copied position on success.
    mov ah, 0x40
    xor cx, cx
    int 0x21
    jc failed
%endif
    mov ah, 0x3e
    int 0x21
    jc failed
    xor al, al
    out 0xea, al
halt: jmp halt
failed:
    mov al, 1
    out 0xea, al
    jmp halt
critical:
    mov al, 3
    iret
name db 'C:\GROW.DAT', 0
align 2
buffer times CHUNK db 0
