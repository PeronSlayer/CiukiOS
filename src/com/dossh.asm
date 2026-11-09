; CIUKISH.COM - the DOS Box session shell (SHELL= of the unified guest).
; Runs the FreeCOM interpreter non-permanently (/K runs FDAUTO.BAT, then the
; prompt), so EXIT ends that interpreter; the wrapper then asks the VM manager
; for a clean VM exit (control port 0EAh, reason EXIT) and the DOS Box closes
; its window, as an MS-DOS Prompt does in Windows 98 with "Close on exit" on.
; The primary FreeCOM with /P ignores EXIT. The EXEC happens before DOS ready,
; so it is not counted as a user program (dosvm.c, f3-61 exec_pending).
; fx-l10n: the startup query also returns the guest's country in DX; 39
; (an Italian CiukiOS UI language) starts FreeCOM's official Italian build,
; C:\IT\COMMAND.COM (FreeDOS 1.3 freecom.zip, XSWAP\CMD-IT.COM), whose
; first argument makes COMSPEC point at itself. Any other answer, or an
; older monitor, keeps the English C:\COMMAND.COM.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
start:
    cli
    mov ax, cs
    mov ss, ax
    mov sp, stack_top
    sti
    mov ds, ax
    mov es, ax
    cld
    mov [params + 4], ax
    mov [params + 8], ax
    mov [params + 12], ax
    mov bx, (image_end - $$ + 0x100 + 15) >> 4
    mov ah, 0x4A
    int 0x21
    jc fatal
    mov ax, 0xC149
    mov bx, 0x4853
    mov cx, 1
    mov dx, 1
    int 0x2F
    test ax, ax
    jnz .configured               ; an older monitor keeps /E:01024
    cmp bx, 0x4853
    jne .configured
    cmp dx, 39
    jne .size
    mov word [shell], command_it
    mov word [params + 2], tail_it
.size:
    cmp cx, 256
    jb .configured
    cmp cx, 4096
    ja .configured
    mov ax, cx
    mov di, environment + 4
    mov bx, 10
    mov cx, 5
.digit:
    xor dx, dx
    div bx
    add dl, '0'
    mov [di], dl
    mov [di + environment_it - environment], dl
    dec di
    loop .digit
.configured:
    mov dx, [shell]
    mov bx, params
    mov ax, 0x4B00
    int 0x21
    jc fatal
    mov dx, 0xEA
    xor al, al
    out dx, al
    mov ax, 0x4C00
    int 0x21
fatal:
    mov dx, 0xFFFF
    xor al, al
    out dx, al
    hlt
    jmp fatal
command db '\COMMAND.COM',0
command_it db '\IT\COMMAND.COM',0
shell dw command
params dw 0,tail,0,0x5C,0,0x6C,0
tail db tail_end - tail_text
tail_text db ' C:\ /E:'
environment db '01024'
    db ' /K C:\FDAUTO.BAT'
tail_end db 13
tail_it db tail_it_end - tail_it_text
tail_it_text db ' C:\IT\ /E:'
environment_it db '01024'
    db ' /K C:\FDAUTO.BAT'
tail_it_end db 13
align 16
file_end:
; The 256-byte stack follows the file (fx-l10n: the image stays below 512
; bytes); the 4Ah resize above keeps it inside the program's block.
stack_top equ file_end + 256
image_end equ stack_top
