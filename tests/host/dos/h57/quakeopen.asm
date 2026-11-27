; Independent EXEC/DJGPP file-call regression; no game or libc bytes.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 100h
%ifndef CALL_KIND
%define CALL_KIND 0300h
%endif
%ifndef PATH_KIND
%define PATH_KIND 0
%endif
%macro REQUIRE 1
    %1 %%ok
    jmp fail
%%ok:
%endmacro
start:
    cld
    mov sp, stack_top
    mov [rseg], cs
    mov bx, (image_end-$$+100h+15)>>4
    mov ah, 4ah
    int 21h
    REQUIRE jnc
%ifdef LAUNCHER
    mov [exec_block+4], cs
    mov [exec_block+8], cs
    mov [exec_block+12], cs
    mov dx, child
    mov bx, exec_block
    mov ax, 4b00h
    int 21h
    cli
    mov ax, cs
    mov ss, ax
    mov sp, stack_top
    sti
    REQUIRE jnc
    push cs
    pop ds
    push cs
    pop es
    mov ah, 4dh
    int 21h
    test ax, ax
    REQUIRE jz
    jmp passed
%else
    ; Prove the probe is an EXEC'd child, with its own inherited PSP/JFT.
    mov ah, 62h
    int 21h
    mov ax, cs
    cmp bx, ax
    REQUIRE je
    cmp [16h], ax
    REQUIRE jne
    mov ax, 3521h
    int 21h
    mov [vector21], bx
    mov [vector21+2], es
    mov ax, 352fh
    int 21h
    mov [vector2f], bx
    mov [vector2f+2], es
    push ds
    pop es
%ifndef V86
    mov ax, 1687h
    int 2fh
    test ax, ax
    REQUIRE jz
    mov [entry], di
    mov [entry+2], es
    push ds
    pop es
    mov ax, 1
    call far [entry]
    REQUIRE jnc
    push ds
    pop es
%endif
    mov byte [stage], 1
    mov ax, 3b00h
    mov dx, directory
    call dos
    REQUIRE jnc
%ifndef OPEN_ONLY
    ; DJGPP's startup isatty/fstat on all three inherited console handles.
    mov byte [stage], 2
    xor bx, bx
.ioctl:
    push bx
    mov ax, 4400h
%ifdef REFLECT
    int 21h                         ; no pointer-bearing segment registers
%else
    call dos
%endif
%ifdef CASCADE
    jnc .device
    mov byte [ioctl_error], 1
    jmp .next
.device:
%endif
    REQUIRE jnc
    test dx, 80h
    REQUIRE jnz
.next:
    pop bx
    inc bx
    cmp bx, 3
    jb .ioctl
%endif
%ifndef IOCTL_ONLY
    mov byte [stage], 3
    mov dx, path
    mov ax, 3d00h
    call dos
    REQUIRE jnc
    mov [handle], ax
    call contents
    ; All pathname spellings in one real startup sequence too.
%if PATH_KIND = 0
    mov dx, absolute_upper
    mov ax, 3d00h
    call dos
    REQUIRE jnc
    mov [handle], ax
    call contents
    mov dx, absolute_lower
    mov ax, 3d00h
    call dos
    REQUIRE jnc
    mov [handle], ax
    call contents
%endif
%ifndef OPEN_ONLY
    call file_api
%endif
%endif
%endif
passed:
    mov byte [stage], 2
    cmp byte [ioctl_error], 0
    REQUIRE je
    mov si, success
    call print
    mov ax, 4c00h
    int 21h

contents:
    mov byte [stage], 4
    mov bx, [handle]
    mov dx, buffer
    mov cx, 12
    mov ax, 3f00h
    call dos
    REQUIRE jnc
    cmp ax, 12
    REQUIRE je
    cmp dword [buffer], 'PACK'
    REQUIRE je
    ; The fixture uses Quake shareware's actual directory offset/length.
    cmp dword [buffer+4], 18254423
    REQUIRE je
    cmp dword [buffer+8], 21696
    REQUIRE je
    mov bx, [handle]
    mov cx, 18254423 >> 16
    mov dx, 18254423 & 0ffffh
    mov ax, 4200h
    call dos
    REQUIRE jnc
    cmp dx, 18254423 >> 16
    REQUIRE je
    cmp ax, 18254423 & 0ffffh
    REQUIRE je
    mov bx, [handle]
    mov dx, buffer
    mov cx, 64
    mov ax, 3f00h
    call dos
    REQUIRE jnc
    cmp ax, 64
    REQUIRE je
    cmp dword [buffer], 'gfx/'
    REQUIRE je
    cmp dword [buffer+4], 'pop.'
    REQUIRE je
    mov bx, [handle]
    mov ax, 3e00h
    call dos
    REQUIRE jnc
    ret

file_api:
    mov byte [stage], 5
    mov dx, temporary
    xor cx, cx
    mov ax, 3c00h
    call dos
    REQUIRE jnc
    mov [handle], ax
    ; Public INT 2Fh file-table queries share the child's PSP/JFT. Cover
    ; both success and the invalid-handle return through each call mode.
    push es
    mov bx, ax
    mov ax, 1220h
    call multiplex
    REQUIRE jnc
    mov bx, 0ffffh
    mov ax, 1220h
    call multiplex
    REQUIRE jc
    cmp al, 6
    REQUIRE je
    pop es
    mov bx, [handle]
    mov dx, payload
    mov cx, 4
    mov ax, 4000h
    call dos
    REQUIRE jnc
    cmp ax, 4
    REQUIRE je
    mov bx, [handle]
    mov cx, 6000h                  ; 12:00:00, 2026-10-30
    mov dx, 5d5eh
    mov ax, 5701h
    call dos
    REQUIRE jnc
    mov bx, [handle]
    mov ax, 5700h
    call dos
    REQUIRE jnc
    cmp cx, 6000h
    REQUIRE je
    cmp dx, 5d5eh
    REQUIRE je
    ; Audit the complete 4400h-4407h range on a regular file. The runner
    ; compares the register/CF results against the V86 control.
    xor bp, bp
.controls:
    mov bx, [handle]
    mov ax, 4400h
    add ax, bp
    mov dx, buffer
    xor cx, cx
    call dos
    call control_record
    inc bp
    cmp bp, 8
    jb .controls
    mov bx, [handle]
    mov ax, 3e00h
    call dos
    REQUIRE jnc
    mov byte [stage], 6
    mov dx, temporary
    xor cx, cx
    mov ax, 4301h
    call dos
    REQUIRE jnc
    mov dx, temporary
    mov ax, 4300h
    call dos
    REQUIRE jnc
    test cx, 1
    REQUIRE jz
    mov dx, temporary
    mov ax, 5b00h
    xor cx, cx
    call dos
    REQUIRE jc
    cmp ax, 80
    REQUIRE je
    mov dx, renamed
    mov ax, 5b00h
    xor cx, cx
    call dos
    REQUIRE jnc
    mov bx, ax
    mov ax, 3e00h
    call dos
    REQUIRE jnc
    mov dx, renamed
    mov ax, 4100h
    call dos
    REQUIRE jnc
    mov dx, temporary
    mov di, renamed
    mov ax, 5600h
    call dos
    REQUIRE jnc
    mov byte [stage], 7
    mov si, renamed
    xor bx, bx
    xor cx, cx
    mov dx, 1
    mov ax, 6c00h
    call dos
    REQUIRE jnc
    cmp cx, 1
    REQUIRE je
    mov bx, ax
    mov ax, 3e00h
    call dos
    REQUIRE jnc
    mov si, buffer
    mov dx, 3
    mov ax, 4700h
    call dos
    REQUIRE jnc
    cmp dword [buffer], 'GAME'
    REQUIRE je
    mov dx, dta
    mov ax, 1a00h
    call dos
    mov dx, renamed
    xor cx, cx
    mov ax, 4e00h
    call dos
    REQUIRE jnc
    mov ax, 4f00h
    call dos
    REQUIRE jc
    cmp ax, 18
    REQUIRE je
    mov dx, renamed
    mov ax, 4100h
    call dos
    REQUIRE jnc
    ret

dos:
%ifdef V86
    int 21h
    ret
%else
    mov byte [interrupt_number], 21h
simulate:
    push bp
    mov [regs+1ch], eax
    mov [regs+10h], ebx
    mov [regs+18h], ecx
    mov [regs+14h], edx
    mov [regs+04h], esi
    mov [regs+00h], edi
    mov ax, [rseg]
    mov [regs+22h], ax
    mov [regs+24h], ax
    mov word [regs+20h], 203h
%ifdef CLIENT_STACK
    mov word [regs+2eh], rmstack_top
    mov [regs+30h], ax
%else
    mov word [regs+2eh], 0
    mov word [regs+30h], 0
%endif
%if CALL_KIND = 0301h
    mov [regs+2ch], ax
    mov word [regs+2ah], rm_thunk
%elif CALL_KIND = 0302h
    mov eax, [vector21]
    cmp byte [interrupt_number], 2fh
    jne .target
    mov eax, [vector2f]
.target:
    mov [regs+2ah], eax
%endif
    mov ax, CALL_KIND
    movzx bx, byte [interrupt_number]
    xor cx, cx
    mov edi, regs
    int 31h
    REQUIRE jnc
    mov eax, [regs+1ch]
    mov ebx, [regs+10h]
    mov ecx, [regs+18h]
    mov edx, [regs+14h]
    mov esi, [regs+04h]
    mov edi, [regs+00h]
    pop bp
    push word [regs+20h]
    popf
    ret
%endif
multiplex:
%ifdef V86
    int 2fh
    ret
%else
    mov byte [interrupt_number], 2fh
    jmp simulate
%endif
rm_thunk:
    pushf
    cmp byte [cs:interrupt_number], 2fh
    je .mux
    call far [cs:vector21]
    retf
.mux:
    call far [cs:vector2f]
    retf
; Record the eight IOCTL results independently of interrupt-instruction
; tracing: 0301h reaches DOS with PUSHF/CALL rather than INT 21h.
control_record:
    pushf
    pop word [control_flags]
    mov [control_ax], ax
    mov [control_cx], cx
    mov [control_dx], dx
    pushf
    pusha
    mov si, control_text
    call print
    mov ax, bp
    add al, '0'
    out 0e9h, al
    mov al, ' '
    out 0e9h, al
    mov ax, [control_ax]
    call hex
    mov ax, [control_cx]
    call hex
    mov ax, [control_dx]
    call hex
    mov ax, [control_flags]
    and ax, 1
    call hex
    mov al, 10
    out 0e9h, al
    popa
    popf
    ret
hex:
    mov bx, ax
    mov cx, 4
.digit:
    rol bx, 4
    mov al, bl
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .out
    add al, 'A'-'9'-1
.out:
    out 0e9h, al
    loop .digit
    mov al, ' '
    out 0e9h, al
    ret
fail:
    push cs
    pop ds
    mov si, failure
    call print
    mov al, [stage]
    add al, '0'
    out 0e9h, al
    mov al, 10
    out 0e9h, al
    mov ax, 4c01h
    int 21h
print:
    lodsb
    test al, al
    jz .done
    out 0e9h, al
    jmp print
.done:
    ret
directory db 'C:\GAME\QUAKE',0
path:
%if PATH_KIND = 1
    db 'C:\GAME\QUAKE\ID1\PAK0.PAK',0
%elif PATH_KIND = 2
    db 'C:/GAME/QUAKE/ID1/PAK0.PAK',0
%elif PATH_KIND = 3
    db 'C:/game/quake/id1/pak0.pak',0
%elif PATH_KIND = 4
    db 'c:/game/quake/id1/pak0.pak',0
%else
    db './id1/pak0.pak',0
%endif
absolute_upper db 'C:\GAME\QUAKE\ID1\PAK0.PAK',0
absolute_lower db 'c:/game/quake/id1/pak0.pak',0
temporary db 'QOPEN.TMP',0
renamed db 'QOPEN.NEW',0
payload db 'TEST'
control_text db 'QOCTL ',0
control_flags dw 0
control_ax dw 0
control_cx dw 0
control_dx dw 0
child db '\QOPEN.COM',0
tail db 0,13
exec_block dw 0,tail,0,5ch,0,6ch,0
success db 'QOPEN PASS',10,0
failure db 'QOPEN FAIL stage=',0
stage db 0
ioctl_error db 0
rseg dw 0
entry dd 0
vector21 dd 0
vector2f dd 0
interrupt_number db 21h
handle dw 0
regs times 32h db 0
buffer times 128 db 0
dta times 128 db 0
times 1024 db 0
rmstack_top:
times 1024 db 0
stack_top:
image_end:
