; Independent Borland RTM-style startup, no Borland or game bytes.
; DPMI 0.9 entry and Microsoft MS-DOS API Extensions sections 2-3.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 100h

%macro REQUIRE 1
    %1 %%ok
    jmp failed
%%ok:
%endmacro

start:
    cld
    mov sp, stack_top
    mov bx, (image_end-$$+100h+15)>>4
    mov ah, 4ah
    int 21h
    REQUIRE jnc
    mov ax, 1686h
    int 2fh
    test ax, ax
    REQUIRE jnz
    mov ax, 1687h
    int 2fh
    test ax, ax
    REQUIRE jz
    test bx, 1
    REQUIRE jnz
    cmp cl, 6                   ; host Pentium III profile
    REQUIRE je
    cmp dx, 005ah
    REQUIRE je
    test si, si                 ; this host needs no private area
    REQUIRE jz
    mov [entry], di
    mov [entry+2], es
    mov [real_cs], cs
    mov [real_ds], ds
    mov [real_ss], ss
    xor ax, ax                 ; RTM is a 16-bit client
    stc
    call far [entry]
    REQUIRE jnc
    mov byte [stage], '2'
    mov [pm_es], es
    mov [pm_ss], ss
    mov [pm_ds], ds
    mov [saved_sp], sp
    mov ax, 1686h
    int 2fh
    test ax, ax
    REQUIRE jz
    mov ax, fs
    mov bx, gs
    or ax, bx
    REQUIRE jz
    ; Initial selectors must map the old segments, with 64 KiB limits.
    mov bx, cs
    mov di, real_cs
    call initial_selector
    mov bx, ds
    mov di, real_ds
    call initial_selector
    mov bx, ss
    mov di, real_ss
    call initial_selector
    mov bx, [pm_es]
    lsl ax, bx
    REQUIRE jz
    cmp ax, 00ffh
    REQUIRE je
    mov ax, 0306h
    int 31h
    REQUIRE jnc
    mov ax, 0305h
    int 31h
    REQUIRE jnc
    mov bx, cs
    mov ax, 000ah
    int 31h
    REQUIRE jnc
    mov bx, ax
    mov ax, 0001h
    int 31h
    REQUIRE jnc
    mov ax, 0400h
    int 31h
    REQUIRE jnc
    cmp ax, 005ah
    REQUIRE je
    test bx, 1
    REQUIRE jnz
    cmp cl, 6
    REQUIRE je

    mov byte [stage], '3'
    mov si, vendor
    mov ax, 168ah
    int 2fh
    test al, al
    REQUIRE jz                 ; RTM's failing MS-DOS extension check
    mov [api], di
    mov [api+2], es
    mov bx, 55aah
    xor ax, ax
    stc
    call far [api]
    REQUIRE jnc
    cmp ax, 0100h
    REQUIRE je
    cmp bx, 55aah
    REQUIRE je
    cmp sp, [saved_sp]
    REQUIRE je
    mov ax, ss
    cmp ax, [pm_ss]
    REQUIRE je
    mov ax, ds
    cmp ax, [pm_ds]
    REQUIRE je
    mov ax, 0100h             ; kernel LDT is never exposed
    clc
    call far [api]
    REQUIRE jc
    cmp ax, 0100h
    REQUIRE je
    mov ax, 0ffffh
    clc
    call far [api]
    REQUIRE jc
    cmp ax, 0ffffh
    REQUIRE je
    mov si, wrong_vendor
    mov ax, 168ah
    int 2fh
    cmp al, 8ah
    REQUIRE je
    mov si, passed
    xor bx, bx
    jmp report

initial_selector:
    mov ax, 0006h
    int 31h
    REQUIRE jnc
    movzx eax, word [di]
    shl eax, 4
    shl ecx, 16
    mov cx, dx
    cmp eax, ecx
    REQUIRE je
    lsl ax, bx
    REQUIRE jz
    cmp ax, 0ffffh
    REQUIRE je
    ret

failed:
    mov si, failure
    mov bx, 1
report:
    lodsb
    test al, al
    jz .done
    out 0e9h, al
    jmp report
.done:
    mov ax, 4c00h
    mov al, bl
    int 21h

entry dd 0
api dd 0
real_cs dw 0
real_ds dw 0
real_ss dw 0
pm_ds dw 0
pm_es dw 0
pm_ss dw 0
saved_sp dw 0
vendor db 'MS-DOS',0
wrong_vendor db 'ms-dos',0
passed db 'DP16RTM PASS',10,0
failure db 'DP16RTM FAIL stage='
stage db '1',10,0
align 16
times 1024 db 0
stack_top:
image_end:
