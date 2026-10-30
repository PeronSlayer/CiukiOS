; Archive-independent Windows 98 LFN regression. Real CiukiDOS dispatcher,
; ordinary JFT/SFT I/O, native VFAT names and colliding aliases. GPL-2.0-only.
bits 16
cpu 386
org 0x100
%macro DOS 1
    mov word [step], __LINE__
    mov ax, %1
    stc
    int 0x21
    mov [result], ax
%endmacro
%macro EXPECT 1
    %1 %%ok
    jmp fail
%%ok:
%endmacro
start:
    mov sp, stack_top
    mov si, nul_name
    mov bx, 0x42
    xor cx, cx
    mov dx, 0x11
    DOS 0x716c
    EXPECT jnc
    mov [handle], ax
    mov bx, ax
    DOS 0x4400
    EXPECT jnc
    test dx, 0x80
    EXPECT jnz
    mov dx, payload
    mov cx, 3
    DOS 0x4000
    EXPECT jnc
    cmp ax, 3
    EXPECT je
    mov bx, [handle]
    DOS 0x3e00
    EXPECT jnc
    mov dx, directory
    DOS 0x7139
    EXPECT jnc
    DOS 0x713b
    EXPECT jnc
    mov dl, 3
    mov si, buffer
    DOS 0x7147
    EXPECT jnc
    mov si, buffer
    mov di, directory+3
    call equal
    EXPECT je
    mov si, buffer
    mov ah, 0x47
    int 0x21
    EXPECT jnc
    mov si, buffer
    mov di, short_dir+3
    call equal
    EXPECT je

    mov si, first
    call create
    mov si, second
    call create
    ; SUBST stores the same short physical path that the existing DOS
    ; dispatcher resolves. Both APIs must see the same file via X:.
    mov bx, 24
    mov dx, directory
    DOS 0x71aa
    EXPECT jnc
    mov bx, 0x218
    mov dx, buffer
    DOS 0x71aa
    EXPECT jnc
    mov si, buffer
    mov di, directory
    call equal
    EXPECT je
    mov dx, subst_short
    DOS 0x3d00
    EXPECT jnc
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    mov si, subst_long
    mov di, buffer
    mov cx, 0x8002
    DOS 0x7160
    EXPECT jnc
    mov si, buffer
    mov di, subst_expected
    call equal
    EXPECT je
    mov bx, 0x118
    DOS 0x71aa
    EXPECT jnc
    mov si, first
    mov di, buffer
    mov cx, 1
    DOS 0x7160
    EXPECT jnc
    mov si, buffer
    mov di, short_first
    call equal
    EXPECT je
    mov si, second
    mov di, buffer
    mov cx, 1
    DOS 0x7160
    EXPECT jnc
    mov si, buffer
    mov di, short_second
    call equal
    EXPECT je
    mov si, buffer
    mov di, buffer2
    mov cx, 2
    DOS 0x7160
    EXPECT jnc
    mov si, buffer2
    mov di, long_second
    call equal
    EXPECT je

    mov dx, pattern
    mov di, buffer
    xor cx, cx
    mov si, 1
    DOS 0x714e
    EXPECT jnc
    mov [search], ax
    cmp dword [buffer+0x20], 3
    EXPECT je
    mov si, buffer+0x2c
    mov di, first
    call equal
    EXPECT je
    mov si, buffer+0x130
    mov di, first_alias
    call equal
    EXPECT je
    mov bx, [search]
    mov si, 0
    mov di, buffer
    DOS 0x714f
    EXPECT jnc
    mov si, buffer+0x2c
    mov di, second
    call equal
    EXPECT je
    mov bx, [search]
    mov si, 1
    mov di, buffer
    DOS 0x714f
    EXPECT jc
    cmp ax, 18
    EXPECT je
    mov bx, [search]
    DOS 0x71a1
    EXPECT jnc
    DOS 0x71a1
    EXPECT jc
    cmp ax, 6
    EXPECT je

    mov dx, first
    mov di, renamed
    DOS 0x7156
    EXPECT jnc
    mov dx, renamed
    xor bx, bx
    DOS 0x7143
    EXPECT jnc
    test cx, 0x20
    EXPECT jnz
    xor si, si
    DOS 0x7141
    EXPECT jnc
    mov dx, second
    DOS 0x7141
    EXPECT jnc
    mov dx, root
    DOS 0x713b
    EXPECT jnc
    mov dx, directory
    DOS 0x713a
    EXPECT jnc

    mov dx, denied
    DOS 0x7139
    EXPECT jc
    cmp ax, 5
    EXPECT je
    mov si, denied
    mov bx, 0x42
    mov cx, 0x20
    mov dx, 0x10
    DOS 0x716c
    EXPECT jc
    cmp ax, 5
    EXPECT je
    mov dx, ro_file
    xor si, si
    DOS 0x7141
    EXPECT jc
    cmp ax, 5
    EXPECT je

    mov dx, root
    mov di, buffer
    mov cx, 4
    DOS 0x71a0
    EXPECT jnc
    cmp cx, 255
    EXPECT je
    cmp dx, 260
    EXPECT je
    cmp dword [buffer], 'FAT'
    EXPECT je
    mov si, first
    mov di, buffer
    mov dx, 0x0111
    DOS 0x71a8
    EXPECT jnc
    mov si, buffer
    mov di, alias_basis
    call equal
    EXPECT je
    mov bx, 0x7b01
    mov cx, 0x645c
    mov dx, 0x5d5e
    mov di, buffer
    DOS 0x71a7
    EXPECT jnc
    xor bx, bx
    mov si, buffer
    DOS 0x71a7
    EXPECT jnc
    cmp bx, 0x7b00
    EXPECT je
    cmp cx, 0x645c
    EXPECT je
    cmp dx, 0x5d5e
    EXPECT je
    mov si, passed
    call puts
    xor al, al
    out 0xea, al
    jmp $

create:
    mov bx, 0x42
    mov cx, 0x20
    mov dx, 0x10
    DOS 0x716c
    EXPECT jnc
    cmp cx, 2
    EXPECT je
    mov [handle], ax
    mov bx, ax
    mov dx, payload
    mov cx, 3
    DOS 0x4000
    EXPECT jnc
    cmp ax, 3
    EXPECT je
    mov bx, [handle]
    DOS 0x4500
    EXPECT jnc
    mov [duplicate], ax
    mov bx, ax
    mov dx, buffer
    DOS 0x71a6
    EXPECT jnc
    cmp dword [buffer+0x24], 3
    EXPECT je
    cmp dword [buffer+0x28], 1
    EXPECT je
    DOS 0x3e00
    EXPECT jnc
    mov bx, [handle]
    DOS 0x3e00
    EXPECT jnc
    ret
equal:
    lodsb
    scasb
    jne .done
    test al, al
    jnz equal
.done:
    ret
puts:
    lodsb
    test al, al
    jz .done
    out 0xe9, al
    jmp puts
.done:
    ret
hex:
    push ax
    mov cx, 4
.digit:
    rol ax, 4
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .emit
    add al, 7
.emit:
    out 0xe9, al
    pop ax
    loop .digit
    pop ax
    ret
fail:
    push cs
    pop ds
    mov si, failed
    call puts
    mov ax, [step]
    call hex
    mov si, ax_text
    call puts
    mov ax, [result]
    call hex
    mov si, newline
    call puts
    mov al, 1
    out 0xea, al
    jmp $
passed db 'H57 lfn PASS',13,10,0
failed db 'H57 lfn FAIL line=',0
ax_text db ' ax=',0
newline db 13,10,0
directory db 'C:\Long Test Folder',0
short_dir db 'C:\LONGTE~1',0
root db 'C:\',0
first db 'Mixed File Alpha.txt',0
second db 'Mixed File Beta.txt',0
pattern db 'Mixed File *',0
renamed db 'Renamed Mixed Name.txt',0
short_first db 'C:\LONGTE~1\MIXEDF~1.TXT',0
short_second db 'C:\LONGTE~1\MIXEDF~2.TXT',0
long_second db 'C:\Long Test Folder\Mixed File Beta.txt',0
first_alias db 'MIXEDF~1.TXT',0
alias_basis db 'MIXEDFIL.TXT',0
denied db 'D:\Denied Long Name',0
ro_file db 'D:\RO.TXT',0
nul_name db 'NUL',0
subst_short db 'X:\MIXEDF~1.TXT',0
subst_long db 'X:\..\Mixed File Beta.txt',0
subst_expected db 'X:\Mixed File Beta.txt',0
payload db 'LFN'
step dw 0
result dw 0
handle dw 0
duplicate dw 0
search dw 0
buffer times 318 db 0
buffer2 times 318 db 0
times 2048 db 0
stack_top:
