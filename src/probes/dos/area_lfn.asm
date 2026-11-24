; Read-only Windows 9x LFN and MSCDEX witness. Native C: is guest D:.
; No file creation/deletion, drive locks, tray control or audio playback.
; Microsoft Windows 95 Programmer's Guide, Article 23 (716Ch);
; Microsoft MSCDEX 2.1 specification, INT 2Fh/1500h/150Ch/1510h.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 100h
start:
    cld
    push cs
    pop ds
    push cs
    pop es
    ; The runner waits for the actual DOS window before starting this short
    ; read-only transaction. --waited closes that window on completion.
.start:
    xor ah, ah
    int 16h
    cmp al, 'g'
    jne .start
    mov ax, 716ch
    mov bx, 40h                 ; read-only, deny none
    xor cx, cx
    mov dx, 1                  ; open existing, never create
    xor di, di                 ; no short-name alias hint
    mov si, filename
    stc
    int 21h
    jc fail
    mov [handle], ax
    mov bx, ax
    mov ah, 3fh
    mov cx, 32
    mov dx, buffer
    int 21h
    jc fail
    cmp ax, 10                 ; exact authored text and trailing LF
    jne fail
    mov si, buffer
    mov di, expected
    mov cx, 10
    repe cmpsb
    jne fail
    mov bx, [handle]
    mov ah, 3eh
    int 21h
    jc fail
    mov word [handle], 0ffffh

    mov ax, 1500h
    xor bx, bx
    int 2fh
    test bx, bx
    jz fail
    mov [drive], cx
    mov ax, 150ch
    xor bx, bx
    int 2fh
    cmp bx, 0200h
    jb fail
    mov ax, cs
    mov [request+16], ax
    mov ax, 1510h
    mov cx, [drive]
    mov bx, request
    stc
    int 2fh
    jc fail
    mov ax, [request+3]
    test ax, 8000h             ; device error bit
    jnz fail
    test ax, 0100h             ; completed, not just dispatched
    jz fail
    cmp dword [volume+1], 0    ; IOCTL input 8: nonempty disc size
    je fail
    mov si, passed
    xor bl, bl
    jmp finish
fail:
    cmp word [handle], 0ffffh
    je .record
    mov bx, [handle]
    mov ah, 3eh
    int 21h
.record:
    mov si, failed
    mov bl, 1
finish:
    mov dx, 0e9h
.byte:
    lodsb
    test al, al
    jz .exit
    out dx, al
    jmp .byte
.exit:
    mov al, 10
    out dx, al
    mov al, bl
    mov ah, 4ch
    int 21h
    hlt
handle dw 0ffffh
drive dw 0
filename db 'D:\System\AreaTest\Long name witness.txt',0
expected db 'AreaLFN42',10
passed db 'AREALFN PASS',0
failed db 'AREALFN FAIL',0
request:
    db 26,0,3                   ; length, unit, IOCTL input
    dw 0                        ; device status
    times 8 db 0
    db 0                        ; media descriptor
    dw volume,0                 ; transfer offset, segment
    dw 5                        ; byte count
    times 6 db 0
volume db 8,0,0,0,0
buffer times 32 db 0
