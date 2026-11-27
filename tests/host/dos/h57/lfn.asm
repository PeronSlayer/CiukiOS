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
    cld
    cmp byte [0x80], device_tail_end-device_tail-1
    jne .parent
    cmp byte [0x82], '@'
    je device_exec_child
.parent:
    mov bx, (stack_top - $$ + 0x100 + 15) >> 4
    mov ah, 0x4a
    int 0x21
    EXPECT jnc
    call device_paths
    call amendment4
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

amendment4:
    ; OEM aliases returned by 7160h and stored by 713Bh must work with
    ; FreeCOM's ordinary short-name fallback through the fork redirector.
    mov dx, accent_dir
    DOS 0x7139
    EXPECT jnc
    mov si, accent_file
    call create
    mov si, accent_file
    mov di, buffer
    mov cx, 1
    DOS 0x7160
    EXPECT jnc
    mov dx, buffer
    DOS 0x3d00
    EXPECT jnc
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    mov dx, accent_dir
    DOS 0x713b
    EXPECT jnc
    mov dx, accent_alias
    DOS 0x3d00
    EXPECT jnc
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    mov dx, root
    DOS 0x713b
    EXPECT jnc
    ; Action 12h creates a missing read-only file and reports creation.
    mov si, action12
    mov bx, 0x42
    mov cx, 1
    mov dx, 0x12
    DOS 0x716c
    EXPECT jnc
    cmp cx, 2
    EXPECT je
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    ; AH=59h reads fresh SDA code/class/action/locus after direct failures.
    mov dx, missing_dir
    DOS 0x713a
    EXPECT jc
    cmp ax, 3
    EXPECT je
    call path_error59
    mov dx, missing_dir
    DOS 0x713b
    EXPECT jc
    cmp ax, 3
    EXPECT je
    call path_error59
    ; Driver INT 24h with a nested AH=59h and Retry of the same caller.
    mov si, critical_file
    call create
    DOS 0x3524
    mov [old24], bx
    mov [old24+2], es
    mov dx, critical24
    DOS 0x2524
    mov al, 0x11
    out 0xeb, al
    mov si, critical_file
    mov bx, 0x40
    xor cx, cx
    mov dx, 1
    mov di, 0x1234
    mov bp, 0x5678
    DOS 0x716c
    EXPECT jnc
    cmp cx, 1
    EXPECT je
    cmp si, critical_file
    EXPECT je
    cmp dx, 1
    EXPECT je
    cmp di, 0x1234
    EXPECT je
    cmp bp, 0x5678
    EXPECT je
    cmp byte [critical_count], 1
    EXPECT je
    cmp byte [critical_bad], 0
    EXPECT je
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    ; Bit 13 set: return the storage error without a second INT 24h.
    mov al, 0x1f
    out 0xeb, al
    mov si, critical_file
    mov bx, 0x2040
    xor cx, cx
    mov dx, 1
    DOS 0x716c
    EXPECT jc
    cmp ax, 30
    EXPECT je
    cmp byte [critical_count], 1
    EXPECT je
    xor al, al
    out 0xeb, al
    xor bx, bx
    DOS 0x5900
    EXPECT jnc
    cmp ax, 30
    EXPECT je
    cmp bx, 0x0501
    EXPECT je
    cmp ch, 2
    EXPECT je
    ; Persistent failure with Fail selected also preserves the caller.
    mov byte [critical_reply], 3
    mov al, 0x1f
    out 0xeb, al
    mov si, critical_file
    mov bx, 0x40
    xor cx, cx
    mov dx, 1
    DOS 0x716c
    EXPECT jc
    cmp ax, 83
    EXPECT je
    cmp byte [critical_count], 2
    EXPECT je
    cmp byte [critical_bad], 0
    EXPECT je
    xor al, al
    out 0xeb, al
    push ds
    lds dx, [old24]
    DOS 0x2524
    pop ds
    push cs
    pop es
    ret
path_error59:
    xor bx, bx
    DOS 0x5900
    EXPECT jnc
    cmp ax, 3
    EXPECT je
    cmp bx, 0x0803
    EXPECT je
    cmp ch, 2
    EXPECT je
    ret
critical24:
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push bp
    push ds
    push es
    push cs
    pop ds
    inc byte [critical_count]
    xor bx, bx
    mov ax, 0x5900
    int 0x21
    cmp ax, 30
    jne .bad
    cmp bx, 0x0501
    jne .bad
    cmp ch, 2
    je .done
.bad:
    mov byte [critical_bad], 1
.done:
    pop es
    pop ds
    pop bp
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    mov al, [cs:critical_reply]
    iret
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
%include "tests/host/dos/h57/device_paths.inc"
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
accent_dir db 'C:\',0x90,'cole Folder',0
accent_file db 'C:\',0x90,'cole Folder\Caf',0x82,' File.txt',0
accent_alias db 'CAF',0x90,'FI~1.TXT',0
action12 db 'C:\Read Only Action Twelve.txt',0
missing_dir db 'C:\No Such Directory',0
critical_file db 'C:\Critical File.txt',0
old24 dd 0
critical_count db 0
critical_bad db 0
critical_reply db 1
step dw 0
result dw 0
handle dw 0
duplicate dw 0
search dw 0
buffer times 318 db 0
buffer2 times 318 db 0
times 2048 db 0
stack_top:
