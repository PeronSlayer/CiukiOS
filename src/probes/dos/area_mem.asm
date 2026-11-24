; fx-cxrtw32dos: unattended EMS, XMS, UMB and DPMI allocation round trips.
; No files, media, persistent settings or controller. Each allocation is
; released before the next phase; DOS/VM teardown owns a failed allocation.
; Sources: LIM EMS 4.0 functions 41h/43h/44h/45h; XMS 3.0 09h/0Ah/0Bh/10h/11h;
; DPMI 0.9 INT 2Fh/1687h, INT 31h 0100h/0101h/0002h.
; PASS is emitted only after every phase, on the existing E9h record port.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 100h
start:
    cld
    push cs
    pop ds
    push cs
    pop es
    mov sp, stack_top
    mov bx, (image_end - $$ + 100h + 15) / 16
    mov ah, 4Ah
    int 21h
    jc fail

    ; EMS: map an allocated page, write/read it, unmap and release.
    mov ah, 41h
    int 67h
    test ah, ah
    jnz fail
    mov es, bx
    mov bx, 1
    mov ah, 43h
    int 67h
    test ah, ah
    jnz fail
    mov [ems], dx
    xor bx, bx
    mov ax, 4400h
    int 67h
    test ah, ah
    jnz fail
    mov word [es:0], 05AA5h
    cmp word [es:0], 05AA5h
    jne fail
    mov bx, 0FFFFh
    mov dx, [ems]
    mov ax, 4400h
    int 67h
    test ah, ah
    jnz fail
    mov dx, [ems]
    mov ah, 45h
    int 67h
    test ah, ah
    jnz fail

    ; XMS discovery, 1 KiB allocation and release; a 16-paragraph UMB.
    mov ax, 4300h
    int 2Fh
    cmp al, 80h
    jne fail
    mov ax, 4310h
    int 2Fh
    mov [xms], bx
    mov [xms+2], es
    mov dx, 1
    mov ah, 09h
    call far [xms]
    cmp ax, 1
    jne fail
    mov [xms_handle], dx
    mov [to_handle], dx
    mov [from_handle], dx
    mov ax, cs
    mov [to_segment], ax
    mov [from_segment], ax
    mov si, move_to
    mov ah, 0Bh
    call far [xms]
    cmp ax, 1
    jne fail
    mov si, move_from
    mov ah, 0Bh
    call far [xms]
    cmp ax, 1
    jne fail
    cmp dword [destination], 12345AA5h
    jne fail
    mov dx, [xms_handle]
    mov ah, 0Ah
    call far [xms]
    cmp ax, 1
    jne fail
    mov dx, 16
    mov ah, 10h
    call far [xms]
    cmp ax, 1
    jne fail
    mov es, bx
    mov word [es:0], 0A55Ah
    cmp word [es:0], 0A55Ah
    jne fail
    mov dx, bx
    mov ah, 11h
    call far [xms]
    cmp ax, 1
    jne fail

    ; Enter a 16-bit DPMI client; allocate conventional memory and obtain
    ; a second selector for it. Data must agree through both selectors.
    mov ax, 1687h
    int 2Fh
    test ax, ax
    jnz fail
    mov [dpmi], di
    mov [dpmi+2], es
    test si, si
    jz .entry
    mov bx, si
    mov ah, 48h
    int 21h
    jc fail
    mov es, ax
.entry:
    xor ax, ax
    call far [dpmi]
    jc fail
    mov bx, 16
    mov ax, 0100h
    int 31h
    jc fail
    mov [real_segment], ax
    mov [selector], dx
    mov es, dx
    mov word [es:0], 01234h
    mov ax, 0002h
    mov bx, [real_segment]
    int 31h
    jc fail
    mov es, ax
    cmp word [es:0], 01234h
    jne fail
    ; 0002h descriptors belong to the host and must not be freed by the
    ; client (DPMI 0.9 section 8.3); they disappear with this client.
    push ds
    pop es
    mov dx, [selector]
    mov ax, 0101h
    int 31h
    jc fail
    mov si, passed
    xor bl, bl
    jmp finish
fail:
    mov si, failed
    mov bl, 1
finish:
    mov dx, 0E9h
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
    mov ah, 4Ch
    int 21h
    hlt
ems dw 0
xms_handle dw 0
xms dd 0
dpmi dd 0
selector dw 0
real_segment dw 0
source dd 12345AA5h
destination dd 0
move_to:
    dd 4
    dw 0
    dw source
to_segment dw 0
to_handle dw 0
    dd 0
move_from:
    dd 4
from_handle dw 0
    dd 0
    dw 0
    dw destination
from_segment dw 0
passed db 'AREAMEM PASS',0
failed db 'AREAMEM FAIL',0
times 512 db 0
stack_top:
image_end:
