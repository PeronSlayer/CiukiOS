; Background progress plus empty BIOS keyboard polls. Runner changes focus;
; the kernel's independent dosarea record verifies background and new waits.
; No file, settings, resource-limit or hardware mutation. GPL-2.0-only.
bits 16
org 100h
start:
    cld
    push cs
    pop ds
    mov si, begin
    call record
.start:
    xor ah, ah
    int 16h
    cmp al, 'g'
    jne .start
    xor ah, ah
    int 1ah
    mov bp, dx
.busy:
    xor ah, ah
    int 1ah
    sub dx, bp
    cmp dx, 18
    jb .key
    add bp, dx
    mov si, tick
    call record
.key:
    mov ah, 1
    int 16h
    jz .busy
    xor ah, ah
    int 16h
    cmp al, 'i'
    jne .busy
    mov si, polling
    call record
    mov cx, 256
.poll:
    mov ah, 1
    int 16h
    jnz fail
    loop .poll
    mov si, passed
    xor bl, bl
    jmp finish
fail:
    mov si, failed
    mov bl, 1
finish:
    call record
    mov al, bl
    mov ah, 4ch
    int 21h
    hlt
record:
    mov dx, 0e9h
.byte:
    lodsb
    test al, al
    jz .done
    out dx, al
    jmp .byte
.done:
    mov al, 10
    out dx, al
    ret
begin db 'AREAIDLE BEGIN',0
tick db 'AREAIDLE TICK',0
polling db 'AREAIDLE POLL',0
passed db 'AREAIDLE PASS',0
failed db 'AREAIDLE FAIL',0
