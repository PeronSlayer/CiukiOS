; READPAT.COM (fx-t34-dos): the handle read/seek pattern of a game loading
; its data, from a real-mode program at the DOS Box prompt. BUILD's kread
; (Duke Nukem 3D, cache1d.c) seeks the group file only when the position
; changed and reads each item with one 3Fh call: tile headers of a few
; bytes, palettes of 768, tiles and sounds of several KiB; kdfread reads
; 2-byte chunk lengths. Every byte read is checked against the file's
; formula b(o) = (7o + (o >> 8)) mod 256 (tests/host/dos/dos_fileio.py
; writes C:\READPAT.DAT, 262144 bytes). The record is
;   READPAT calls=NNNN (hex, the 3Fh/42h calls made), then READPAT PASS,
; or READPAT FAIL step=SS. Both lines also reach the screen.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
BUF equ 0x5000                          ; 40 KiB buffer below the COM stack
start:
    cld
    ; Passes over the table: the first digit of the command tail (1-9), else 8.
    mov byte [passes_arg], 8
    mov si, 0x81
    mov cl, [0x80]
.tail:
    test cl, cl
    jz .open
    lodsb
    dec cl
    cmp al, '1'
    jb .tail
    cmp al, '9'
    ja .tail
    sub al, '0'
    mov [passes_arg], al
.open:
    mov dx, name
    mov ax, 0x3D00
    int 0x21
    mov byte [step], 1
    jc fail
    mov [handle], ax
    ; Phase 1: passes over the table, lseek (42h AL=0) + read (3Fh).
    mov al, [passes_arg]
    mov [passes], al
    ; IRQ 0 masked while the table runs: the harness compares runs of 1 and
    ; 9 passes, and the clock's own exits would grow with the run's length.
    in al, 0x21
    mov [imr], al
    or al, 1
    out 0x21, al
.pass:
    mov si, table
.entry:
    cmp word [si + 4], 0
    je .next_pass
    mov byte [step], 2
    mov ax, 0x4200
    mov bx, [handle]
    mov dx, [si]
    mov cx, [si + 2]
    call dos
    jc fail
    cmp ax, [si]
    jne fail
    cmp dx, [si + 2]
    jne fail
    mov byte [step], 3
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, [si + 4]
    mov dx, BUF
    call dos
    jc fail
    cmp ax, [si + 6]
    jne fail
    mov ebp, [si]
    mov cx, ax
    mov byte [step], 4
    call verify
    jc fail
    add si, 8
    jmp .entry
.next_pass:
    dec byte [passes]
    jnz .pass
    mov al, [imr]
    out 0x21, al
    ; Phase 2: 512 sequential 2-byte reads from 1000h (kdfread lengths).
    mov byte [step], 5
    mov ax, 0x4200
    mov bx, [handle]
    xor cx, cx
    mov dx, 0x1000
    call dos
    jc fail
    mov ebp, 0x1000
    mov word [left], 512
.small:
    mov byte [step], 6
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, 2
    mov dx, BUF
    call dos
    jc fail
    cmp ax, 2
    jne fail
    mov cx, 2
    mov byte [step], 7
    call verify
    jc fail
    dec word [left]
    jnz .small
    ; Phase 3: 42h AL=1 back 100h bytes (DX:AX = new position), then read.
    mov byte [step], 8
    mov ax, 0x4201
    mov bx, [handle]
    mov cx, 0xFFFF
    mov dx, 0xFF00
    call dos
    jc fail
    cmp ax, 0x1300
    jne fail
    test dx, dx
    jnz fail
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, 0x100
    mov dx, BUF
    call dos
    jc fail
    cmp ax, 0x100
    jne fail
    mov ebp, 0x1300
    mov cx, ax
    mov byte [step], 9
    call verify
    jc fail
    ; Phase 4: 42h AL=2 at -10h (40000h - 10h), read 20h: 10h bytes, then 0.
    mov byte [step], 10
    mov ax, 0x4202
    mov bx, [handle]
    mov cx, 0xFFFF
    mov dx, 0xFFF0
    call dos
    jc fail
    cmp ax, 0xFFF0
    jne fail
    cmp dx, 3
    jne fail
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, 0x20
    mov dx, BUF
    call dos
    jc fail
    cmp ax, 0x10
    jne fail
    mov ebp, 0x3FFF0
    mov cx, ax
    mov byte [step], 11
    call verify
    jc fail
    mov byte [step], 12
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, 0x20
    mov dx, BUF
    call dos
    jc fail
    test ax, ax
    jnz fail
    ; Phase 5 (sharing): a DUP handle and a child PSP's inherited handle
    ; share the SFT and its position; a region this process locked stays
    ; readable through its own handles; a read past the end moves nothing.
    mov byte [step], 20
    mov ah, 0x45
    mov bx, [handle]
    int 0x21
    jc fail
    mov [dup], ax
    mov ax, 0x4200
    mov bx, [handle]
    xor cx, cx
    mov dx, 0x2000
    call dos
    jc fail
    mov byte [step], 21
    mov ah, 0x3F
    mov bx, [dup]
    mov cx, 16
    mov dx, BUF
    call dos
    jc fail
    cmp ax, 16
    jne fail
    mov ebp, 0x2000
    mov cx, ax
    call verify
    jc fail
    mov byte [step], 22
    call tell                           ; the original handle moved too
    cmp eax, 0x2010
    jne fail
    ; Child PSP inside this segment (CS+F00h, below the stack's page).
    mov byte [step], 23
    mov ax, cs
    add ax, 0x0F00
    mov [child], ax
    mov dx, ax
    mov si, cs
    add si, 0x1000
    mov ah, 0x55
    int 0x21
    mov ah, 0x50
    mov bx, [child]
    int 0x21
    mov byte [step], 24
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, 16
    mov dx, BUF
    call dos
    jc .child_fail
    cmp ax, 16
    jne .child_fail
    mov ebp, 0x2010
    mov cx, ax
    call verify
    jc .child_fail
    mov ah, 0x3E                        ; the child's reference only
    mov bx, [handle]
    int 0x21
    jc .child_fail
    mov ah, 0x50
    mov bx, cs
    int 0x21
    mov byte [step], 25
    call tell
    cmp eax, 0x2020
    jne fail
    ; SHARE lock owned by this process: its handles still read it.
    mov byte [step], 26
    mov ax, 0x5C00
    mov bx, [handle]
    xor cx, cx
    mov dx, 0x3000
    xor si, si
    mov di, 16
    int 0x21
    jc fail
    mov ax, 0x4200
    mov bx, [dup]
    xor cx, cx
    mov dx, 0x3000
    call dos
    jc fail
    mov ah, 0x3F
    mov bx, [dup]
    mov cx, 16
    mov dx, BUF
    call dos
    jc fail
    cmp ax, 16
    jne fail
    mov ebp, 0x3000
    mov cx, ax
    call verify
    jc fail
    mov ax, 0x5C01
    mov bx, [handle]
    xor cx, cx
    mov dx, 0x3000
    xor si, si
    mov di, 16
    int 0x21
    jc fail
    ; Past the end: seek to 50000h, read 16: AX=0, CF clear, no move.
    mov byte [step], 27
    mov ax, 0x4200
    mov bx, [handle]
    mov cx, 5
    xor dx, dx
    call dos
    jc fail
    mov ah, 0x3F
    mov bx, [dup]
    mov cx, 16
    mov dx, BUF
    call dos
    jc fail
    test ax, ax
    jnz fail
    call tell
    cmp eax, 0x50000
    jne fail
    mov ah, 0x3E
    mov bx, [dup]
    int 0x21
    jc fail
    jmp .phase5
.child_fail:
    mov ah, 0x50
    mov bx, cs
    int 0x21
    jmp fail
.phase5:
    ; Phase 5: errors stay the kernel's: a closed handle is error 6.
    mov byte [step], 13
    mov ah, 0x3E
    mov bx, [handle]
    int 0x21
    jc fail
    mov ah, 0x3F
    mov bx, [handle]
    mov cx, 1
    mov dx, BUF
    call dos
    jnc fail
    cmp ax, 6
    jne fail
    mov ax, 0x4200
    mov bx, [handle]
    xor cx, cx
    xor dx, dx
    call dos
    jnc fail
    cmp ax, 6
    jne fail
    mov ax, [calls]
    mov di, pass_count
    call hex_word
    mov dx, count_message
    call record_dollar
    mov dx, pass_message
    call record_dollar
    mov ax, 0x4C00
    int 0x21
fail:
    mov al, [imr]
    out 0x21, al
    mov al, [step]
    mov di, fail_step
    call hex_byte
    mov dx, fail_message
    call record_dollar
    mov ax, 0x4C01
    int 0x21

; INT 21h with the call counted (the harness divides exits by it).
dos:
    inc word [calls]
    int 0x21
    ret

; EAX = the original handle's position (42h AL=1, offset 0).
tell:
    mov ax, 0x4201
    mov bx, [handle]
    xor cx, cx
    xor dx, dx
    call dos
    jc .bad
    shl edx, 16
    movzx eax, ax
    or eax, edx
    ret
.bad:
    mov eax, 0xFFFFFFFF
    ret

; EBP = file offset of BUF[0], CX = bytes; CF set on the first mismatch.
verify:
    push si
    push eax
    push edx
    push ecx
    mov si, BUF
    movzx ecx, cx
.byte:
    jecxz .ok
    mov eax, ebp
    imul eax, eax, 7
    mov edx, ebp
    shr edx, 8
    add eax, edx
    cmp al, [si]
    jne .bad
    inc si
    inc ebp
    dec ecx
    jmp .byte
.ok:
    clc
    jmp .out
.bad:
    stc
.out:
    pop ecx
    pop edx
    pop eax
    pop si
    ret

hex_word:
    push ax
    mov al, ah
    call hex_byte
    pop ax
hex_byte:
    push ax
    push cx
    mov ah, al
    mov cl, 4
    shr al, cl
    call .digit
    mov al, ah
    and al, 15
    call .digit
    pop cx
    pop ax
    ret
.digit:
    add al, '0'
    cmp al, '9'
    jbe .store
    add al, 7
.store:
    stosb
    ret

%include "src/probes/doscompat/record.inc"

name db 'C:\READPAT.DAT', 0
count_message db 'READPAT calls='
pass_count db '0000', 13, 10, '$'
pass_message db 'READPAT PASS', 13, 10, '$'
fail_message db 'READPAT FAIL step='
fail_step db '00', 13, 10, '$'
handle dw 0
dup dw 0
child dw 0
calls dw 0
left dw 0
step db 0
passes db 0
passes_arg db 0
imr db 0
align 4
; offset (dword), count, expected count. The file is 40000h bytes: the last
; entry is a short read at the end. Offsets cross 64 KiB and cluster edges.
table:
    dd 0
    dw 16, 16
    dd 16
    dw 768, 768
    dd 0x1000
    dw 4096, 4096
    dd 10000
    dw 40000, 40000
    dd 65530
    dw 12, 12
    dd 65536
    dw 30000, 30000
    dd 131071
    dw 1, 1
    dd 100000
    dw 2, 2
    dd 150000
    dw 20000, 20000
    dd 33333
    dw 4444, 4444
    dd 200000
    dw 40000, 40000
    dd 250000
    dw 12144, 12144
    dd 0x3FFF0
    dw 64, 16
    dd 7
    dw 3, 3
    dd 0
    dw 0, 0
