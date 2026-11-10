; READPM.COM (fx-t34-dos): the read/seek pattern of READPAT.COM from a
; 32-bit DPMI client that issues INT 21h in protected mode itself, with no
; extender of its own: the host's default handler takes 42h (register-only
; reflection) and 3Fh (MS-DOS API extensions translation, the buffer above
; 1 MiB in DPMI memory, counts above 64 KiB). Every byte read is checked
; against b(o) = (7o + (o >> 8)) mod 256 of C:\READPAT.DAT (40000h bytes).
; The first digit of the command tail is the number of passes over the
; table (default 8). Record on port E9h: READPM PASS or READPM FAIL nn.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 0x100

%macro REQUIRE 1
    %1 %%ok
    jmp fail
%%ok:
%endmacro

start:
    cld
    mov sp, stack_top
    mov bx, (image_end - $$ + 0x100 + 15) >> 4
    mov ah, 0x4A
    int 0x21
    REQUIRE jnc
    mov byte [passes_arg], 8
    mov si, 0x81
    mov cl, [0x80]
.tail:
    test cl, cl
    jz .dpmi
    lodsb
    dec cl
    cmp al, '1'
    jb .tail
    cmp al, '9'
    ja .tail
    sub al, '0'
    mov [passes_arg], al
.dpmi:
    mov ax, 0x1687
    int 0x2F
    test ax, ax
    REQUIRE jz
    mov [entry], di
    mov [entry + 2], es
    push ds
    pop es
    mov ax, 1                           ; 32-bit client
    call far [entry]
    REQUIRE jnc
    ; 256 KiB of DPMI memory and a data selector for it.
    mov byte [stage], 1
    mov ax, 0x0501
    mov bx, 4
    xor cx, cx
    int 0x31
    REQUIRE jnc
    mov [linear], cx
    mov [linear + 2], bx
    xor ax, ax
    mov cx, 1
    int 0x31
    REQUIRE jnc
    mov [buffer_sel], ax
    mov bx, ax
    mov ax, 0x0007
    mov cx, [linear + 2]
    mov dx, [linear]
    int 0x31
    REQUIRE jnc
    mov ax, 0x0008
    mov bx, [buffer_sel]
    mov cx, 3
    mov dx, 0xFFFF
    int 0x31
    REQUIRE jnc
    mov byte [stage], 2
    mov ax, 0x3D00
    mov edx, name
    int 0x21
    REQUIRE jnc
    mov [handle], ax
    in al, 0x21                         ; IRQ 0 masked for the table (READPAT.COM)
    mov [imr], al
    or al, 1
    out 0x21, al
    mov al, [passes_arg]
    mov [passes], al
.pass:
    mov si, table
.entry:
    cmp dword [si + 4], 0
    je .next_pass
    mov byte [stage], 3
    mov ax, 0x4200
    mov bx, [handle]
    mov dx, [si]
    mov cx, [si + 2]
    int 0x21
    REQUIRE jnc
    cmp ax, [si]
    REQUIRE je
    cmp dx, [si + 2]
    REQUIRE je
    mov byte [stage], 4
    mov ecx, [si + 4]
    call read
    REQUIRE jnc
    cmp eax, [si + 8]
    REQUIRE je
    mov ebp, [si]
    mov ecx, eax
    mov byte [stage], 5
    call verify
    REQUIRE jnc
    add si, 12
    jmp .entry
.next_pass:
    dec byte [passes]
    jnz .pass
    mov al, [imr]
    out 0x21, al
    ; 512 sequential 2-byte reads, SEEK_CUR back, SEEK_END, EOF.
    mov byte [stage], 6
    mov ax, 0x4200
    mov bx, [handle]
    xor cx, cx
    mov dx, 0x1000
    int 0x21
    REQUIRE jnc
    mov ebp, 0x1000
    mov word [left], 512
.small:
    mov ecx, 2
    call read
    REQUIRE jnc
    cmp eax, 2
    REQUIRE je
    mov ecx, eax
    call verify
    REQUIRE jnc
    dec word [left]
    jnz .small
    mov byte [stage], 7
    mov ax, 0x4201
    mov bx, [handle]
    mov cx, 0xFFFF
    mov dx, 0xFF00
    int 0x21
    REQUIRE jnc
    cmp ax, 0x1300
    REQUIRE je
    test dx, dx
    REQUIRE jz
    mov byte [stage], 8
    mov ax, 0x4202
    mov bx, [handle]
    mov cx, 0xFFFF
    mov dx, 0xFFF0
    int 0x21
    REQUIRE jnc
    cmp ax, 0xFFF0
    REQUIRE je
    cmp dx, 3
    REQUIRE je
    mov ecx, 0x20
    call read
    REQUIRE jnc
    cmp eax, 0x10
    REQUIRE je
    mov ebp, 0x3FFF0
    mov ecx, eax
    call verify
    REQUIRE jnc
    mov byte [stage], 9
    mov ecx, 0x20
    call read
    REQUIRE jnc
    test eax, eax
    REQUIRE jz
    ; Errors stay the kernel's: a closed handle is error 6.
    mov byte [stage], 10
    mov ah, 0x3E
    mov bx, [handle]
    int 0x21
    REQUIRE jnc
    mov ecx, 1
    call read
    REQUIRE jc
    cmp ax, 6
    REQUIRE je
    mov ax, 0x4200
    mov bx, [handle]
    xor cx, cx
    xor dx, dx
    int 0x21
    REQUIRE jc
    cmp ax, 6
    REQUIRE je
    mov si, success
    call print
    mov ax, 0x4C00
    int 0x21

; 3Fh into the DPMI buffer at offset 0: ECX bytes; EAX = count, CF.
read:
    push ds
    mov bx, [handle]
    mov ds, [buffer_sel]
    mov ah, 0x3F
    xor edx, edx
    int 0x21
    pop ds
    ret

; EBP = file offset of the buffer's first byte, ECX = bytes; CF on mismatch.
verify:
    push es
    push esi
    push ecx
    mov es, [buffer_sel]
    xor esi, esi
.byte:
    jecxz .ok
    mov eax, ebp
    imul eax, eax, 7
    mov edx, ebp
    shr edx, 8
    add eax, edx
    cmp al, [es:esi]
    jne .bad
    inc esi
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
    pop esi
    pop es
    ret

fail:
    mov si, failure
    call print
    mov al, [stage]
    aam
    add ax, 0x3030
    xchg al, ah
    out 0xE9, al
    xchg al, ah
    out 0xE9, al
    mov al, 10
    out 0xE9, al
    mov ax, 0x4C01
    int 0x21
print:
    lodsb
    test al, al
    jz .done
    out 0xE9, al
    jmp print
.done:
    ret

name db 'C:\READPAT.DAT', 0
success db 'READPM PASS', 10, 0
failure db 'READPM FAIL ', 0
entry dw 0, 0
linear dw 0, 0
buffer_sel dw 0
handle dw 0
left dw 0
stage db 0
passes db 0
passes_arg db 0
imr db 0
align 4
; offset, count, expected count (dwords): reads above the 15.5 KiB
; translation buffer and the whole 256 KiB file in one call.
table:
    dd 0, 16, 16
    dd 16, 768, 768
    dd 0x1000, 4096, 4096
    dd 10000, 40000, 40000
    dd 65530, 12, 12
    dd 65536, 100000, 100000
    dd 131071, 1, 1
    dd 100000, 2, 2
    dd 150000, 20000, 20000
    dd 33333, 4444, 4444
    dd 0, 0x40000, 0x40000
    dd 250000, 12144, 12144
    dd 0x3FFF0, 64, 16
    dd 7, 3, 3
    dd 0, 0, 0
align 16
stack times 1024 db 0
stack_top:
image_end:
