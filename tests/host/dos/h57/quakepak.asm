; Independent DJGPP-style open sequence. No Quake or libc bytes.
; A 32-bit DPMI client uses 0300h with real paragraph addresses, exactly
; as __dpmi_int does. The initial code descriptor remains 16-bit.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 100h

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

    mov byte [stage], 1
    mov ax, 3b00h
    mov dx, directory
    call dos
    test byte [regs+20h], 1
    REQUIRE jz

    ; DJGPP probes the drive root: the Windows 98 volume information call
    ; (fx-lfn) reports LFN support with the FAT name and 255/260 limits.
    mov byte [stage], 2
    mov ax, 71a0h
    mov dx, root
    mov di, buffer
    mov cx, 32
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    test word [regs+10h], 4000h
    REQUIRE jnz
    cmp word [regs+18h], 255
    REQUIRE je
    ; Then DJGPP opens through 716Ch: the LFN open of the pak (relative to
    ; the cwd) reaches the local IFS through the same translation and reads.
    mov byte [stage], 3
    mov ax, 716ch
    mov si, path
    mov bx, 0
    mov cx, 0
    mov dx, 1
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    call read_close

    ; The fallback open must reach the local IFS with the cwd intact.
    mov byte [stage], 4
    mov ax, 3d00h
    mov dx, path
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    call read_close

    mov byte [stage], 5
    mov ax, 6000h
    mov si, path
    mov di, canonical
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    mov si, canonical
    mov di, expected
    mov cx, expected_end-expected
    repe cmpsb
    REQUIRE je

    mov byte [stage], 6
    mov ax, 6c00h
    mov si, path
    xor bx, bx
    xor cx, cx
    mov dx, 1
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    cmp word [regs+18h], 1
    REQUIRE je
    call read_close

    mov byte [stage], 7
    mov ax, 3d00h
    mov dx, missing
    call dos
    test byte [regs+20h], 1
    REQUIRE jnz
    cmp word [regs+1ch], 2
    REQUIRE je

    ; Invalid extended-open action is rejected before the redirector.
    mov byte [stage], 8
    mov ax, 6c00h
    mov si, path
    mov dx, 3
    xor bx, bx
    call dos
    test byte [regs+20h], 1
    REQUIRE jnz
    cmp word [regs+1ch], 1
    REQUIRE je

    mov si, success
    call print
    mov ax, 4c00h
    int 21h
read_close:
    mov bx, [regs+1ch]
    push bx
    mov dx, buffer
    mov cx, 4
    mov ax, 3f00h
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    cmp word [regs+1ch], 4
    REQUIRE je
    cmp dword [buffer], 'PACK'
    REQUIRE je
    pop bx
    mov ax, 3e00h
    call dos
    test byte [regs+20h], 1
    REQUIRE jz
    ret
dos:
    mov [regs+1ch], eax
    mov [regs+10h], ebx
    mov [regs+18h], ecx
    mov [regs+14h], edx
    mov [regs+04h], esi
    mov [regs+00h], edi
    mov ax, [rseg]
    mov [regs+22h], ax
    mov [regs+24h], ax
    mov word [regs+20h], 1  ; unsupported LFN preserves caller carry
%ifdef CLIENT_STACK
    mov word [regs+2eh], rmstack_top
    mov [regs+30h], ax
%else
    mov word [regs+2eh], 0
    mov word [regs+30h], 0
%endif
    mov ax, 0300h
    mov bx, 21h
    xor cx, cx
    mov edi, regs
    int 31h
    REQUIRE jnc
    ret
fail:
    push cs
    pop ds
    mov si, failure
    call print
    mov al, [stage]
    aam
    add ax, 3030h
    xchg al, ah
    out 0e9h, al
    xchg al, ah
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
root db 'C:\',0
path db './id1/pak0.pak',0
missing db './id1/missing.pak',0
expected db 'C:\GAME\QUAKE\ID1\PAK0.PAK',0
expected_end:
success db 'QUAKEPAK PASS',10,0
failure db 'QUAKEPAK FAIL stage=',0
stage db 0
rseg dw 0
entry dd 0
regs times 32h db 0
buffer times 32 db 0
canonical times 128 db 0
times 1024 db 0
rmstack_top:
times 1024 db 0
stack_top:
image_end:
