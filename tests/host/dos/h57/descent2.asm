; Independent file-copy pattern: lower-case open, 1267-byte short read into
; DS:FC98 with CX=1000h, EOF, seek and multi-chunk reads/writes. No media.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 0x100
%macro EXPECT 2
    %1 %%ok
    mov al,%2
    jmp failed
%%ok:
%endmacro
start:
    cld
    mov sp,stack_top
    mov di,payload
    mov cx,1267
    xor ax,ax
.fill:
    stosb
    inc al
    loop .fill
    mov dx,source
    xor cx,cx
    mov ah,0x3c
    int 0x21
    EXPECT jnc,1
    mov bx,ax
    mov dx,payload
    mov cx,1267
    mov ah,0x40
    int 0x21
    EXPECT jnc,2
    cmp ax,1267
    EXPECT je,3
    mov ah,0x3e
    int 0x21
    EXPECT jnc,4
    mov dx,controls
    mov ah,0x39
    int 0x21
    EXPECT jnc,5
    mov dx,lower
    mov ax,0x3d00
    int 0x21
    EXPECT jnc,6
    mov [input],ax
    mov dx,target
    xor cx,cx
    mov ah,0x3c
    int 0x21
    EXPECT jnc,7
    mov [output],ax
    mov ax,0x5fc9
    mov es,ax
    mov di,8
    mov al,0xcc
    mov cx,4097
    rep stosb
    mov bx,[input]
    mov ax,0x5000
    mov ds,ax
    mov dx,0xfc98
    mov cx,4096
    mov ah,0x3f
    int 0x21
    EXPECT jnc,8
    cmp ax,1267
    EXPECT je,9
    push cs
    pop ds
    mov si,payload
    mov di,8
    mov cx,1267
    repe cmpsb
    EXPECT je,10
    cmp byte [es:8+1267],0xcc
    EXPECT je,11
    mov bx,[output]
    mov ax,0x5000
    mov ds,ax
    mov dx,0xfc98
    mov cx,1267
    mov ah,0x40
    int 0x21
    EXPECT jnc,12
    cmp ax,1267
    EXPECT je,13
    mov bx,[cs:input]
    mov cx,4096
    mov ah,0x3f
    int 0x21
    EXPECT jnc,14
    test ax,ax
    EXPECT jz,15
    ; End-relative negative seek and another short read, same high offset.
    mov ax,0x4202
    mov cx,0xffff
    mov dx,-16
    int 0x21
    EXPECT jnc,16
    cmp ax,1251
    EXPECT je,17
    test dx,dx
    EXPECT jz,18
    mov dx,0xfc98
    mov cx,64
    mov ah,0x3f
    int 0x21
    EXPECT jnc,19
    cmp ax,16
    EXPECT je,20
    push cs
    pop ds
    mov si,payload+1251
    mov di,8
    mov cx,16
    repe cmpsb
    EXPECT je,21
    mov ah,0x3e
    int 0x21
    EXPECT jnc,22
    mov bx,[output]
    mov ah,0x3e
    int 0x21
    EXPECT jnc,23
    ; 9000 bytes force two further IFS chunks after crossing FFFFh.
    mov di,8
    xor ax,ax
    mov cx,9000
.fill_large:
    stosb
    inc al
    loop .fill_large
    mov dx,large
    xor cx,cx
    mov ah,0x3c
    int 0x21
    EXPECT jnc,24
    mov bx,ax
    mov ax,0x5000
    mov ds,ax
    mov dx,0xfc98
    mov cx,9000
    mov ah,0x40
    int 0x21
    EXPECT jnc,25
    cmp ax,9000
    EXPECT je,26
    xor cx,cx
    xor dx,dx
    mov ax,0x4200
    int 0x21
    EXPECT jnc,27
    mov ax,0x6000
    mov ds,ax
    mov dx,0xf801
    mov cx,9000
    mov ah,0x3f
    int 0x21
    EXPECT jnc,28
    cmp ax,9000
    EXPECT je,29
    mov ax,0x5fc9
    mov ds,ax
    mov si,8
    mov ax,0x6f80
    mov es,ax
    mov di,1
    mov cx,9000
    repe cmpsb
    EXPECT je,30
    ; Still reject a range outside the guest arena, without moving position.
    mov ax,0xffff
    mov ds,ax
    mov dx,0xfff0
    mov cx,64
    mov ah,0x3f
    int 0x21
    EXPECT jc,31
    cmp ax,87
    EXPECT je,32
    xor cx,cx
    xor dx,dx
    mov ax,0x4201
    int 0x21
    EXPECT jnc,33
    cmp ax,9000
    EXPECT je,34
    mov ah,0x3e
    int 0x21
    EXPECT jnc,35
    call advanced_buffers
    push cs
    pop ds
    mov si,success
    call print
    xor al,al
    out 0xea,al
    hlt
failed:
    mov [cs:step],al
    push cs
    pop ds
    mov si,failure
    call print
    mov al,[step]
    out 0xea,al
    hlt
print:
    lodsb
    test al,al
    jz .done
    out 0xe9,al
    jmp print
.done:
    ret
source db 'BUFFER.ADV',0
lower db 'buffer.adv',0
controls db 'CONTROLS',0
target db 'CONTROLS\BUFFER.ADV',0
large db 'LARGE.BIN',0
input dw 0
output dw 0
step db 0
success db 'H57 descent2-buffer-sequence PASS',10,0
failure db 'H57 descent2-buffer-sequence FAIL (CPU stop is assertion number)',10,0
payload times 1267 db 0
times 512 db 0
stack_top:

%include "tests/host/dos/h57/linear_buffers.inc"
