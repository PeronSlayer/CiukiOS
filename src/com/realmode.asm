; Physical CiukiDOS session shell and WIN.COM. Same unified DOS kernel;
; no VMM port, DFV2 binding or live storage owner. SPDX-License-Identifier: MIT
; fx-l10n: "SHELL=C:\SYSTEM\DOS\REALDOS.COM /IT" (apps/dosbox/realmode.h for an
; Italian UI language) starts FreeCOM's Italian build C:\SYSTEM\DOS\IT\COMMAND.COM,
; whose first argument makes COMSPEC point at itself.
bits 16
org 0x100
%ifndef CIUKI_DOS_RETURN_ONLY
start:
    mov ax, cs
    cli
    mov ss, ax
    mov sp, stack_top
    sti
    mov ds, ax
    mov es, ax
    cld
    mov [params+4], ax
    mov [params+8], ax
    mov [params+12], ax
    mov bx, (image_end-$$+0x100+15)>>4
    mov ah, 0x4a
    int 0x21
    jc return_gui
    mov si, 0x81                ; command tail: look for /IT
    xor ch, ch
    mov cl, [0x80]
.scan:
    cmp cx, 3
    jb .chosen
    cmp byte [si], '/'
    jne .next
    mov ax, [si+1]
    or ax, 0x2020               ; lower case both letters
    cmp ax, 'it'
    jne .next
    mov word [shell], command_it
    mov word [params+2], tail_it
    jmp .chosen
.next:
    inc si
    dec cx
    jmp .scan
.chosen:
    call dos_drive
    mov dx, [shell]
    mov bx, params
    mov ax, 0x4b00
    int 0x21
    ; EXIT, failed shell EXEC or end of the non-permanent interpreter.
%endif
return_gui:
    mov ah, 0x0d               ; DOS disk reset flushes all local FAT buffers
    int 0x21
    xor ax, ax
    mov ds, ax
    mov word [0x472], 0x1234   ; normal BIOS warm restart, selection consumed
    cli
    mov cx, 0xffff
.ready:
    in al, 0x64
    test al, 2
    jz .reset
    loop .ready
    jmp 0xffff:0              ; firmware fallback if there is no 8042
.reset:
    mov al, 0xfe
    out 0x64, al
    mov cx, 0xffff
.wait:
    loop .wait
    jmp 0xffff:0
%ifndef CIUKI_DOS_RETURN_ONLY
; fx-gap61 DOS-9: the letter DOS gave CIUKIDSK.SYS (the user's CiukiDOS
; drive, src/com/ciukidsk.asm) becomes AUTOEXEC.BAT's %1, " D:"; no
; argument when the driver is not loaded. The device chain starts at the
; NUL header, List of Lists + 22h (INT 21h AH=52h, DOS 3.1+); a block
; device header keeps the driver's signature in name bytes 1-7 and its
; drive number (0 = A:) right after the 18-byte header.
dos_drive:
    push es
    mov ah, 0x52
    int 0x21
    lea di, [bx+0x22]
    mov cx, 64                  ; bounded walk
.device:
    test word [es:di+4], 0x8000 ; character device
    jnz .next
    push di
    push cx
    lea di, [di+11]
    mov si, signature
    mov cx, 7
    repe cmpsb
    pop cx
    pop di
    jne .next
    mov al, [es:di+18]
    cmp al, 25
    ja .done
    add al, 'A'
    mov si, [shell]
    mov di, tail
    cmp si, command_it
    jne .append
    mov di, tail_it
.append:
    push ds
    pop es
    xor bx, bx
    mov bl, [di]
    mov byte [di+bx+1], ' '
    mov [di+bx+2], al
    mov byte [di+bx+3], ':'
    mov byte [di+bx+4], 13
    add byte [di], 3
    jmp .done
.next:
    cmp word [es:di], 0xffff
    je .done
    les di, [es:di]
    loop .device
.done:
    pop es
    ret
signature db 'CIUKDSK'
command db 'C:\SYSTEM\DOS\COMMAND.COM',0
command_it db 'C:\SYSTEM\DOS\IT\COMMAND.COM',0
shell dw command
params dw 0,tail,0,0x5c,0,0x6c,0
tail db tail_end-tail_text
tail_text db ' C:\ /E:4096 /K C:\SYSTEM\DOS\AUTOEXEC.BAT'
tail_end db 13, 0, 0, 0         ; room for " D:" and the CR
tail_it db tail_it_end-tail_it_text
tail_it_text db ' C:\SYSTEM\DOS\IT\ /E:4096 /K C:\SYSTEM\DOS\AUTOEXEC.BAT'
tail_it_end db 13, 0, 0, 0
align 16
stack times 256 db 0
stack_top:
image_end:
%endif
