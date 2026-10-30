; Independently written De-ICE-like sequence, without any archive bytes.
; Start on protected D:, select/query C:, save cwd, CHDIR/MKDIR/CHDIR,
; restore cwd, and prove a failed nested MKDIR cannot change either drive.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
cpu 386
org 0x100

%macro EXPECT 2
    %1 %%ok
    mov al, %2
    jmp fail
%%ok:
%endmacro

start:
    mov sp, stack_top
    mov dx, media
    mov ah, 0x3b
    int 0x21
    EXPECT jnc, 1
    mov dl, 3
    mov ah, 0x0e
    int 0x21
    cmp al, 26
    EXPECT je, 2
    mov ah, 0x19
    int 0x21
    cmp al, 3
    EXPECT je, 3
    mov dl, 2
    mov ah, 0x0e
    int 0x21
    cmp al, 26
    EXPECT je, 4
    mov dl, 3
    mov ah, 0x36
    int 0x21
    cmp ax, 0xffff
    EXPECT jne, 5
    cmp cx, 512
    EXPECT je, 6
    cmp bx, dx
    EXPECT jbe, 7
    mov ah, 0x19
    int 0x21
    cmp al, 2
    EXPECT je, 8
    add al, 'A'
    mov [saved], al
    xor dl, dl
    mov si, saved+3
    mov ah, 0x47
    int 0x21
    EXPECT jnc, 9
    cmp ax, 0x0100
    EXPECT je, 10
    cmp byte [saved+3], 0
    EXPECT je, 11
    mov dx, game
    mov ah, 0x39
    int 0x21
    EXPECT jnc, 12

    ; Failed input: appending to \DOOMS leaves missing ancestors. DOS
    ; creates just the last component; it must return path-not-found.
    mov dx, appended
    mov ah, 0x39
    int 0x21
    EXPECT jc, 13
    cmp ax, 3
    EXPECT je, 14
    mov dx, target
    mov ah, 0x3b
    int 0x21
    EXPECT jc, 15
    cmp ax, 3
    EXPECT je, 16
    mov dx, saved
    mov ah, 0x3b
    int 0x21
    EXPECT jnc, 17
    mov dx, target
    mov ah, 0x39
    int 0x21
    EXPECT jnc, 18
    mov ah, 0x3b
    int 0x21
    EXPECT jnc, 19
    xor dl, dl
    mov si, current_dir
    mov ah, 0x47
    int 0x21
    EXPECT jnc, 20
    mov si, current_dir
    mov di, expected
    mov cx, 10
    repe cmpsb
    EXPECT je, 21
    mov dx, saved
    mov ah, 0x3b
    int 0x21
    EXPECT jnc, 22

    ; A read-only local view can still be selected and have its own cwd.
    mov dl, 3
    mov ah, 0x0e
    int 0x21
    mov ah, 0x19
    int 0x21
    cmp al, 3
    EXPECT je, 23
    xor dl, dl
    mov si, current_dir
    mov ah, 0x47
    int 0x21
    EXPECT jnc, 24
    mov si, current_dir
    mov di, expected_d
    mov cx, 11
    repe cmpsb
    EXPECT je, 25
    mov dx, denied
    mov ah, 0x39
    int 0x21
    EXPECT jc, 26
    cmp ax, 5
    EXPECT je, 27
    mov si, success
    call print
    xor al, al
    out 0xea, al
    hlt
fail:
    mov [step], al
    mov si, failure
    call print
    mov al, [step]
    out 0xea, al
    hlt
print:
    lodsb
    test al, al
    jz .done
    out 0xe9, al
    jmp print
.done:
    ret

media db 'D:\MEDIA\DOOM',0
saved db '?:\',0
times 64 db 0
game db 'C:\GAME',0
target db '\GAME\DOOM',0
appended db '\DOOMS\GAME\DOOM',0
denied db 'D:\DENIED',0
expected db 'GAME\DOOM',0
expected_d db 'MEDIA\DOOM',0
current_dir times 64 db 0
step db 0
success db 'H57 deice-path-sequence PASS',10,0
failure db 'H57 deice-path-sequence FAIL (CPU stop is the assertion number)',10,0
times 512 db 0
stack_top:
