; fx-biomquit: the EMS page frame after its handle is released, unmapped
; windows, and the EMS/A20 state a program leaves at INT 21h 4Ch.
; Independent probe, no game bytes. Bio Menace 1.1's Quit (id/Apogee Keen
; engine: ShutdownId, then movedata(finscreen, 7, 0xB800, 0, 4000)) reads its
; order screen from a cache block in the EMS page frame after MM_Shutdown
; released the handle (INT 67h AH=45h); its faulting read was E378:0007,
; linear E3780h. LIM EMS 4.0 Function 6 leaves the frame unspecified; MS
; EMM386 and Jemm keep the released pages mapped (Jemm EMS32.INC
; EMS_DEALLOCATE_PAGES), DOSBox too (ems.cpp EMM_ReleaseMemory); Function 5
; unmaps with logical page FFFFh, which EMM386-class managers implement by
; mapping the memory behind the window (Jemm EMS_MAP_ABS_PAGE_EX, DOSBox
; EMM_MapPage). Neither may fault.
;
; Command tail:
;   (none)  EMSQUIT  allocate, map, fill, release, then copy out of the frame
;                    as movedata does and compare; unmap with FFFFh and touch
;                    the window; no handle left
;   X       EMSHOLD  allocate and map two pages, fill, enable A20 locally
;                    (XMS 05h) and exit with both still held
;   C       EMSAFTER the next program: the leaked handle is still allocated
;                    and mapped (LIM 4.0 Function 6 note), A20 is still on,
;                    the HMA reads without a fault in either A20 state;
;                    release everything
; Verdicts on port E9h: "<NAME> PASS" or "<NAME> FAIL stage=<n>".
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 100h

COPY_OFF equ 3780h      ; E378:0007 in Bio Menace; crosses window 0 into 1
COPY_BYTES equ 4000     ; the 80x25 text screen movedata copies

%macro REQUIRE 1
    %1 %%ok
    jmp failed
%%ok:
%endmacro
%macro STAGE 1
    mov byte [stage], %1
%endmacro

start:
    cld
    mov sp, stack_top
    mov bx, (image_end-$$+100h+15)>>4
    mov ah, 4ah
    int 21h
    REQUIRE jnc
    mov si, 81h
.skip:
    lodsb
    cmp al, ' '
    je .skip
    and al, 0dfh
    mov [mode], al
    cmp al, 'X'
    jne .not_hold
    mov word [name], hold_name
.not_hold:
    cmp al, 'C'
    jne .not_after
    mov word [name], after_name
.not_after:
    STAGE '1'
    mov ah, 40h
    int 67h
    test ah, ah
    REQUIRE jz
    mov ah, 41h
    int 67h
    test ah, ah
    REQUIRE jz
    mov [frame], bx
    cmp byte [mode], 'X'
    je hold
    cmp byte [mode], 'C'
    je after

; ---- EMSQUIT: read the frame after AH=45h ----
    STAGE '2'
    mov ah, 43h
    mov bx, 4
    int 67h
    test ah, ah
    REQUIRE jz
    mov [handle], dx
    STAGE '3'
    call map_all
    call fill
    STAGE '4'
    mov ah, 45h
    mov dx, [handle]
    int 67h
    test ah, ah
    REQUIRE jz
    STAGE '5'                   ; the access that stopped the VM
    push ds
    mov ax, [frame]
    mov ds, ax
    mov si, COPY_OFF
    push cs
    pop es
    mov di, buffer
    mov cx, COPY_BYTES/2
    rep movsw
    pop ds
    STAGE '6'                   ; the released pages' bytes stay visible
    call compare
    STAGE '7'                   ; FFFFh unmaps a window: it reads and writes
    mov ah, 43h
    mov bx, 1
    int 67h
    test ah, ah
    REQUIRE jz
    mov [handle], dx
    mov ax, 4400h
    xor bx, bx
    int 67h
    test ah, ah
    REQUIRE jz
    mov es, [frame]
    mov byte [es:0], 'U'
    mov ax, 4400h
    mov bx, 0ffffh
    mov dx, [handle]
    int 67h
    test ah, ah
    REQUIRE jz
    mov es, [frame]
    mov al, [es:0]
    mov [es:0], al
    mov al, [es:0ffffh]         ; the fourth window, still unaliased too
    mov [es:0ffffh], al
    mov ah, 45h
    mov dx, [handle]
    int 67h
    test ah, ah
    REQUIRE jz
    STAGE '8'
    call user_handles
    test cx, cx
    REQUIRE jz
    jmp passed

; ---- EMSHOLD: exit with EMS allocated and mapped and A20 enabled ----
hold:
    STAGE '2'
    mov ah, 43h
    mov bx, 2
    int 67h
    test ah, ah
    REQUIRE jz
    mov [handle], dx
    mov ax, 4400h
    xor bx, bx
    int 67h
    test ah, ah
    REQUIRE jz
    mov ax, 4401h
    mov bx, 1
    mov dx, [handle]
    int 67h
    test ah, ah
    REQUIRE jz
    call fill
    STAGE '3'
    call xms_entry
    mov ah, 05h                 ; local enable A20
    call far [xms]
    cmp ax, 1
    REQUIRE je
    jmp passed

; ---- EMSAFTER: the next program finds that state, then releases it ----
after:
    STAGE '2'                   ; one handle left by EMSHOLD, two pages
    call user_handles
    cmp cx, 1
    REQUIRE je
    cmp ax, 2
    REQUIRE je
    mov [handle], dx
    STAGE '3'                   ; still mapped: the previous program's bytes
    push ds
    mov ax, [frame]
    mov ds, ax
    mov si, COPY_OFF
    push cs
    pop es
    mov di, buffer
    mov cx, COPY_BYTES/2
    rep movsw
    pop ds
    call compare
    STAGE '4'
    call xms_entry
    mov ah, 07h                 ; A20 still enabled after the exit
    call far [xms]
    cmp ax, 1
    REQUIRE je
    mov ax, 0ffffh
    mov es, ax
    mov al, [es:10h]            ; HMA, linear 100000h
    mov ah, 06h                 ; local disable: the HMA wraps to 0000h
    call far [xms]
    cmp ax, 1
    REQUIRE je
    mov ah, 07h
    call far [xms]
    test ax, ax
    REQUIRE jz
    mov ax, 0ffffh
    mov es, ax
    mov al, [es:10h]
    STAGE '5'                   ; release the leaked handle
    mov ah, 45h
    mov dx, [handle]
    int 67h
    test ah, ah
    REQUIRE jz
    call user_handles
    test cx, cx
    REQUIRE jz
    jmp passed

user_handles:                   ; AH=4Dh: CX handles other than the OS
    push cs                     ; handle 0, DX the last one, AX its pages
    pop es
    mov di, handles
    mov ah, 4dh
    int 67h
    test ah, ah
    jnz .bad
    mov si, handles
    xor cx, cx
.next:
    test bx, bx
    jz .done
    dec bx
    lodsw
    mov di, ax
    lodsw
    test di, di
    jz .next
    inc cx
    mov dx, di
    mov [pages], ax
    jmp .next
.done:
    mov ax, [pages]
    ret
.bad:
    add sp, 2
    jmp failed

map_all:                        ; logical page n at physical page n
    xor bx, bx
.next:
    mov ax, 4400h
    or al, bl
    mov dx, [handle]
    push bx
    int 67h
    pop bx
    test ah, ah
    jnz .bad
    inc bx
    cmp bx, 4
    jb .next
    ret
.bad:
    add sp, 2
    jmp failed

fill:                           ; byte i = 3 + 7i at frame:COPY_OFF
    mov es, [frame]
    mov di, COPY_OFF
    mov cx, COPY_BYTES
    mov al, 3
.next:
    stosb
    add al, 7
    loop .next
    ret

compare:                        ; buffer against the same sequence
    mov si, buffer
    mov cx, COPY_BYTES
    mov ah, 3
.next:
    lodsb
    cmp al, ah
    jne .bad
    add ah, 7
    loop .next
    ret
.bad:
    add sp, 2
    jmp failed

xms_entry:
    mov ax, 4300h
    int 2fh
    cmp al, 80h
    jne .bad
    mov ax, 4310h
    int 2fh
    mov [xms], bx
    mov [xms+2], es
    ret
.bad:
    add sp, 2
    jmp failed

passed:
    mov si, [name]
    call print
    mov si, pass_text
    xor bx, bx
    jmp report
failed:
    mov si, [name]
    call print
    mov si, fail_text
    mov bx, 1
report:
    call print
    mov ax, 4c00h
    mov al, bl
    int 21h
print:
    lodsb
    test al, al
    jz .done
    out 0e9h, al
    jmp print
.done:
    ret

mode db 0
frame dw 0
handle dw 0
pages dw 0
xms dd 0
name dw quit_name
quit_name db 'EMSQUIT',0
hold_name db 'EMSHOLD',0
after_name db 'EMSAFTER',0
pass_text db ' PASS',10,0
fail_text db ' FAIL stage='
stage db '1',10,0
handles times 2*255 dw 0
buffer times COPY_BYTES db 0
align 16
times 1024 db 0
stack_top:
image_end:
