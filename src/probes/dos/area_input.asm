; fx-cxrtfix3: real INT33 input and WINOLDAP OEM clipboard round trip.
; No files, settings, printing or controller. The runner requires an empty
; clipboard, supplies DosPaste42 through CiukNote and observes both replies.
; Microsoft Q67675: INT2F 1700/01/02/03/04/05/08, CF_OEMTEXT (7).
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 100h
start:
    cld
    push cs
    pop ds
    push cs
    pop es
    xor ax, ax
    int 33h
    cmp ax, 0ffffh
    jne fail
    cmp bx, 2
    jb fail
    mov ax, 1700h
    int 2fh
    cmp ax, 1700h
    je fail
    mov ax, 1701h
    int 2fh
    test ax, ax
    jz fail
    mov byte [opened], 1
    mov ax, 1704h
    mov dx, 7
    int 2fh
    test dx, dx
    jnz fail
    cmp ax, 11
    jne fail
    mov ax, 1705h
    mov dx, 7
    mov bx, buffer
    int 2fh
    test ax, ax
    jz fail
    mov si, buffer
    mov di, expected
    mov cx, 11
    repe cmpsb
    jne fail
    call clip_close
    mov bx, ready
    mov cx, ready_end-ready
    call clip_put

    ; Function 5 counts a press even when the runner already released it.
    ; No synthetic INT33 position write can manufacture this event.
.mouse:
    mov ax, 5
    xor bx, bx
    int 33h
    test bx, bx
    jz .mouse
    mov bx, reply
    mov cx, reply_end-reply
    call clip_put

    ; Keep the fixture alive until the runner has read the reply. Escape is
    ; deliberately not pasted: it must arrive through normal DOS key input.
.key:
    xor ah, ah
    int 16h
    cmp al, 27
    jne .key
    mov si, passed
    xor bl, bl
    jmp finish
clip_put:
    push bx
    push cx
    mov ax, 1701h
    int 2fh
    test ax, ax
    jz fail
    mov byte [opened], 1
    mov ax, 1702h
    int 2fh
    test ax, ax
    jz fail
    pop cx
    pop bx
    xor si, si
    mov dx, 7
    mov ax, 1703h
    int 2fh
    test ax, ax
    jz fail
    call clip_close
    ret
clip_close:
    mov ax, 1708h
    int 2fh
    test ax, ax
    jz fail
    mov byte [opened], 0
    ret
fail:
    cmp byte [opened], 0
    je .record
    mov ax, 1708h
    int 2fh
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
opened db 0
expected db 'DosPaste42',0
ready db 'DosReady42',0
ready_end:
reply db 'DosReply42',0
reply_end:
passed db 'AREAIN PASS',0
failed db 'AREAIN FAIL',0
buffer times 11 db 0
