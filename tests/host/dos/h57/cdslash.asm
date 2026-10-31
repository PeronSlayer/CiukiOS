; fx-cdslash: CHDIR with a trailing separator on the unified CiukiDOS IFS.
; Jazz Jackrabbit's SETUP.EXE calls INT 21h/3Bh with "C:\JAZZ\" just before
; it exits; the unified guest then kept "C:\JAZZ\" in the CDS, the prompt
; read C:\JAZZ\> and a relative JAZZ.EXE resolved to C:\JAZZ\JAZZ\JAZZ.EXE.
; Run from C:\SUB (it holds HELLO.COM). The checks, in order:
;   1  3Bh "C:\SUB\" succeeds            2  47h: "SUB"
;   3  60h "HELLO.COM": C:\SUB\HELLO.COM 4  7160h CL=0 "HELLO.COM": the same
;   5  7147h: "SUB"                      6  3Dh "HELLO.COM" opens (relative)
;   7  3Bh "C:\" succeeds, 47h: ""       8  713Bh "C:\SUB\\" succeeds, 47h: "SUB"
;   9  3Bh "\SUB\\" succeeds, 47h: "SUB" A  3Bh "C:\SUB\" again (as SETUP leaves it)
;   B  the C: CDS (List of Lists +16h, 58h-byte entries) holds "C:\SUB"
; Verdict on the screen: "CDSLASH PASS" or "CDSLASH FAIL <n> got=<text>".
; Independent probe, no game bytes. SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 100h

start:
    cld
    mov byte [step], '1'
    mov dx, sub_slash
    call chdir
    mov byte [step], '2'
    mov di, want_sub
    call cwd
    mov byte [step], '3'
    mov si, hello
    mov di, buf
    mov ah, 60h
    int 21h
    jc fail
    mov si, buf
    mov di, want_path
    call same
    mov byte [step], '4'
    mov si, hello
    mov di, buf
    mov ax, 7160h
    xor cx, cx
    stc
    int 21h
    jc fail
    mov si, buf
    mov di, want_path
    call same
    mov byte [step], '5'
    mov si, buf
    mov ax, 7147h
    xor dl, dl
    stc
    int 21h
    jc fail
    mov si, buf
    mov di, want_sub
    call same
    mov byte [step], '6'
    mov dx, hello
    mov ax, 3d00h
    int 21h
    jc fail
    mov bx, ax
    mov ah, 3eh
    int 21h
    mov byte [step], '7'
    mov dx, root
    call chdir
    mov di, want_root
    call cwd
    mov byte [step], '8'
    mov dx, sub_two
    mov ax, 713bh
    stc
    int 21h
    jc fail
    mov di, want_sub
    call cwd
    mov byte [step], '9'
    mov dx, rel_two
    call chdir
    mov di, want_sub
    call cwd
    mov byte [step], 'A'
    mov dx, sub_slash
    call chdir
    mov byte [step], 'B'
    mov ah, 52h                 ; List of Lists: +16h far pointer to the CDS array
    int 21h
    les si, [es:bx+16h]
    add si, 2*58h               ; drive C, 88-byte entries (DOS 4+)
    mov di, buf
    mov cx, 67
.cds:
    mov al, [es:si]
    mov [di], al
    inc si
    inc di
    loop .cds
    push ds
    pop es
    mov si, buf
    mov di, want_cds
    call same
    mov dx, pass_text
    mov ah, 9
    int 21h
    mov ax, 4c00h
    int 21h

; 3Bh DS:DX, CF fails the step
chdir:
    mov ah, 3bh
    int 21h
    jc fail_pop
    ret
; 47h DL=0 into buf, compared with DI
cwd:
    mov si, buf
    xor dl, dl
    mov ah, 47h
    int 21h
    jc fail_pop
    mov si, buf
; SI equals DI (ASCIIZ), else fail
same:
    push si
.next:
    mov al, [si]
    cmp al, [di]
    jne .differ
    inc si
    inc di
    test al, al
    jnz .next
    pop si
    ret
.differ:
    pop si
    jmp fail_pop
fail_pop:
    add sp, 2
fail:
    mov dx, fail_text
    mov ah, 9
    int 21h
    mov si, buf                 ; the last text read, '$'-safe
    mov cx, 70
.copy:
    lodsb
    test al, al
    jz .end
    cmp al, '$'
    je .end
    mov dl, al
    mov ah, 2
    int 21h
    loop .copy
.end:
    mov dx, crlf
    mov ah, 9
    int 21h
    mov ax, 4c01h
    int 21h

sub_slash db 'C:\SUB\', 0
sub_two   db 'C:\SUB\\', 0
rel_two   db '\SUB\\', 0
root      db 'C:\', 0
hello     db 'HELLO.COM', 0
want_sub  db 'SUB', 0
want_root db 0
want_path db 'C:\SUB\HELLO.COM', 0
want_cds  db 'C:\SUB', 0
pass_text db 'CDSLASH PASS', 13, 10, '$'
fail_text db 'CDSLASH FAIL '
step      db '?', ' got=$'
crlf      db 13, 10, '$'
buf       times 272 db 0
