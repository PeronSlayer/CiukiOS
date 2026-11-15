; Italian session through the real CiukiDOS dispatcher and DFV2 IFS.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 0x100
%macro EXPECT 1
    %1 %%ok
    mov word [cs:line], __LINE__
    jmp fail
%%ok:
%endmacro
start:
    mov sp, stack_top
    mov ax, 0x6601
    int 0x21
    EXPECT jnc
    cmp bx, 850
    EXPECT je
    cmp dx, 850
    EXPECT je
    mov ax, 0x3800
    mov dx, info
    int 0x21
    EXPECT jnc
    cmp bx, 39
    EXPECT je
    cmp word [info], 1
    EXPECT je
    mov ax, 0x6501
    mov bx, 850
    mov dx, 39
    mov cx, 41
    mov di, info
    int 0x21
    EXPECT jnc
    cmp word [info+3], 39
    EXPECT je
    cmp word [info+5], 850
    EXPECT je
    mov ax, 0x6520
    mov dx, 0x5a85
    int 0x21
    cmp dx, 0x5ab7
    EXPECT je
    mov ax, 0x6523
    mov dx, 's'
    int 0x21
    cmp ax, 1
    EXPECT je
    mov ax, 0x6503
    mov bx, 850
    mov dx, 39
    mov cx, 5
    mov di, info
    int 0x21
    EXPECT jnc
    push ds
    lds si, [info+1]
    cmp byte [si+2+0xd4], 0x8a
    pop ds
    EXPECT je
    ; Create via the ordinary API; DOS uppercases a-grave in CP850.
    mov dx, filename
    xor cx, cx
    mov ah, 0x3c
    int 0x21
    EXPECT jnc
    mov bx, ax
    mov dx, payload
    mov cx, 3
    mov ah, 0x40
    int 0x21
    EXPECT jnc
    mov ah, 0x3e
    int 0x21
    EXPECT jnc
    mov ax, 0x714e
    mov dx, filename
    mov di, find
    mov si, 1
    xor cx, cx
    int 0x21
    EXPECT jnc
    cmp byte [find+0x2c], 0xb7
    EXPECT je
    mov bx, ax
    mov ax, 0x71a1
    int 0x21
    EXPECT jnc
    ; This COM is the SHELL: end the run through the harness stop port
    ; like every other H57 probe (4Ch would return to the kernel's
    ; missing-interpreter prompt and run into the instruction cap).
    mov si, passed
    call emit
    xor al, al
    out 0xea, al
    jmp $
fail:
    push cs
    pop ds
    mov si, failed
    call emit
    mov ax, [line]
    mov cx, 4
.digit:
    rol ax, 4
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .out
    add al, 7
.out:
    out 0xe9, al
    pop ax
    loop .digit
    mov si, newline
    call emit
    mov al, 1
    out 0xea, al
    jmp $
emit:
    lodsb
    test al, al
    jz .done
    out 0xe9, al
    jmp emit
.done:
    ret
filename db 0x85,'.TXT',0
payload db 'DOS'
passed db 'H57 cp850 PASS',13,10,0
failed db 'H57 cp850 FAIL line=',0
newline db 13,10,0
line dw 0
info times 41 db 0
find times 318 db 0
times 1024 db 0
stack_top:
