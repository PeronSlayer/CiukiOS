; Archive-independent Quake read sequence and high-offset byte oracle.
; Every byte, including bits 24..31 of its file position, is checked.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 100h
%ifndef FILE_SIZE
%define FILE_SIZE (54*1024*1024+123)
%endif
%define DIR_OFFSET 18254423
%define DIR_BYTES 21696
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
    mov dx, directory
    mov ah, 3bh
    int 21h
    REQUIRE jnc
%ifdef CHILD
    ; Other DOS processes read different cache windows and write private data.
    mov ax, 3d00h
    mov dx, path
    int 21h
    REQUIRE jnc
    mov [handle], ax
    mov dword [position], 17*1024*1024+17
    mov word [amount], 512
.evict:
    call read_pattern
    add dword [position], 128*1024
    cmp dword [position], FILE_SIZE-65536
    jb .evict
    mov bx, [handle]
    mov ah, 3eh
    int 21h
    REQUIRE jnc
    mov dx, save_name
    xor cx, cx
    mov ah, 3ch
    int 21h
    REQUIRE jnc
    mov bx, ax
    mov dx, buffer
    mov cx, 512
    mov ah, 40h
    int 21h
    REQUIRE jnc
    cmp ax, 512
    REQUIRE je
    mov ah, 3eh
    int 21h
    REQUIRE jnc
    mov ax, 4c00h
    int 21h
%else
    call sequence
    ; Separate PSPs, real EXEC/exit and persistent saves precede the replay.
    mov byte [stage], 8
    mov word [tail_seg], cs
    mov word [fcb1_seg], cs
    mov word [fcb2_seg], cs
    mov bp, 3
.sessions:
    push bp
    mov dx, child_name
    mov bx, exec_block
    mov ax, 4b00h
    int 21h
    REQUIRE jnc
    push cs
    pop ds
    push cs
    pop es
    mov ah, 4dh
    int 21h
    test ax, ax
    REQUIRE jz
    pop bp
    dec bp
    jnz .sessions
    call sequence
%ifdef DPMI
    ; Same calls through DPMI 0.9's real-mode interrupt simulation.
    mov byte [stage], 9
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
    mov byte [pm], 1
    call sequence
%endif
    mov si, success
    call print
%ifdef DPMI
    mov ax, 4c00h
    int 21h
%else
    xor al, al
    out 0eah, al
    jmp $
%endif
%endif
sequence:
    mov byte [stage], 1
    mov ax, 3d00h
    mov dx, path
    call dos
    REQUIRE jnc
    mov [handle], ax
    call contents
    mov byte [stage], 2
    mov ax, 6c00h
    mov si, path
    xor bx, bx
    xor cx, cx
    mov dx, 1
    call dos
    REQUIRE jnc
    mov [handle], ax
contents:
    mov byte [stage], 3
    mov bx, [handle]
    xor cx, cx
    xor dx, dx
    mov ax, 4202h
    call dos
    REQUIRE jnc
    cmp dx, FILE_SIZE>>16
    REQUIRE je
    cmp ax, FILE_SIZE&0ffffh
    REQUIRE je
    xor cx, cx
    xor dx, dx
    mov ax, 4200h
    call dos
    REQUIRE jnc
    mov dx, buffer
    mov cx, 12
    mov ax, 3f00h
    call dos
    REQUIRE jnc
    cmp ax, 12
    REQUIRE je
    cmp dword [buffer], 'PACK'
    REQUIRE je
    cmp dword [buffer+4], DIR_OFFSET
    REQUIRE je
    cmp dword [buffer+8], DIR_BYTES
    REQUIRE je
    mov byte [stage], 4
    mov dword [position], DIR_OFFSET
    mov word [amount], DIR_BYTES
    call read_pattern
    ; fx-chaincache: Quake visits random lumps after the tail directory.
    ; Exercise every retained SFT through real INT 21h calls, including
    ; backward seeks and tiny reads, with the same byte oracle as above.
    mov byte [stage], 10
    mov al, 0f8h                    ; host counter: random-read window begins
    out 0e9h, al
    mov dword [random_seed], 1996h
    mov word [random_left], 240
.lumps:
    mov eax, [random_seed]
    imul eax, eax, 1664525
    add eax, 1013904223
    mov [random_seed], eax
    xor edx, edx
    mov ecx, FILE_SIZE-16384-12
    div ecx
    add edx, 12                     ; exclude the synthetic PACK header
    mov [position], edx
    mov bx, [random_left]
    and bx, 3
    shl bx, 1
    mov ax, [lump_sizes+bx]
    mov [amount], ax
    call read_pattern
    dec word [random_left]
    jnz .lumps
    mov al, 0f9h
    out 0e9h, al
    mov byte [stage], 5
    mov dword [position], 16*1024*1024-19
    mov word [amount], 8192
    call read_pattern
    mov byte [stage], 6
%if FILE_SIZE > 32*1024*1024
    mov dword [position], 32*1024*1024-19
    call read_pattern
%endif
    mov byte [stage], 7
    mov dword [position], FILE_SIZE-8192
    call read_pattern
    mov bx, [handle]
    mov dx, buffer
    mov cx, 1
    mov ax, 3f00h
    call dos
    REQUIRE jnc
    test ax, ax
    REQUIRE jz
    mov ax, 3e00h
    call dos
    REQUIRE jnc
    ret
read_pattern:
    mov bx, [handle]
    mov dx, [position]
    mov cx, [position+2]
    mov ax, 4200h
    call dos
    REQUIRE jnc
    cmp ax, [position]
    REQUIRE je
    cmp dx, [position+2]
    REQUIRE je
    mov dx, buffer
    mov cx, [amount]
    mov ax, 3f00h
    call dos
    REQUIRE jnc
    cmp ax, [amount]
    REQUIRE je
    mov cx, ax
    mov si, buffer
    mov edi, [position]
.compare:
    mov eax, edi
    mov edx, eax
    shr edx, 8
    xor eax, edx
    shr edx, 8
    xor eax, edx
    shr edx, 8
    xor eax, edx
    xor al, 5ah
    cmp al, [si]
    REQUIRE je
    inc si
    inc edi
    loop .compare
    ret
dos:
%ifdef DPMI
    cmp byte [pm], 0
    jne .simulate
%endif
    int 21h
    ret
%ifdef DPMI
.simulate:
    mov [regs+1ch], eax
    mov [regs+10h], ebx
    mov [regs+18h], ecx
    mov [regs+14h], edx
    mov [regs+04h], esi
    mov [regs+00h], edi
    mov ax, [rseg]
    mov [regs+22h], ax
    mov [regs+24h], ax
    mov word [regs+20h], 1
    mov ax, 0300h
    mov bx, 21h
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
    push word [regs+20h]
    popf
    ret
%endif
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
%ifndef CHILD
%ifndef DPMI
    mov al, 1
    out 0eah, al
    jmp $
%endif
%endif
    mov ax, 4c01h
    int 21h
    mov al, 1
    out 0eah, al
    jmp $
print:
    lodsb
    test al, al
    jz .done
    out 0e9h, al
    jmp print
.done:
    ret
directory db 'C:\QUAKE',0
path db './id1/pak0.pak',0
child_name db 'C:\SESSION.COM',0
save_name db 'C:\QUAKE\SESSION.SAV',0
%ifdef DPMI
success db 'PAKREAD PASS',10,0
failure db 'PAKREAD FAIL stage=',0
%else
success db 'H57 pakread PASS',10,0
failure db 'H57 pakread FAIL stage=',0
%endif
stage db 0
handle dw 0
position dd 0
amount dw 0
random_seed dd 0
random_left dw 0
lump_sizes dw 28,512,4096,16384
rseg dw 0
pm db 0
entry dd 0
regs times 32h db 0
exec_block dw 0, tail
tail_seg dw 0
    dw 5ch
fcb1_seg dw 0
    dw 6ch
fcb2_seg dw 0
tail db 0,13
buffer times DIR_BYTES db 0
    times 2048 db 0
stack_top:
image_end:
