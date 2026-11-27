; fx-batchpause acceptance: P marks the PAUSE boundary and exits; C marks
; a CHOICE-style DOS key wait, accepts Y/N, then marks its answer and exits.
; Markers use the existing diagnostic port; no guest CIUKI_TEST envelope.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
    mov si, pause_marker
    cmp byte [0x82], 'C'
    jne .mark
    mov si, choice_marker
    call record
    mov dx, prompt
    mov ah, 9
    int 0x21
.key:
    mov ah, 8
    int 0x21
    and al, 0xdf
    cmp al, 'Y'
    je .answered
    cmp al, 'N'
    jne .key
.answered:
    mov si, answer_marker
.mark:
    call record
    mov ax, 0x4c00
    int 0x21
record:
    lodsb
    test al, al
    jz .done
    out 0xe9, al
    jmp record
.done:
    ret
pause_marker db 'BPAUSE PASS', 10, 0
choice_marker db 'BPCHOICE PASS', 10, 0
answer_marker db 'BPANSWER PASS', 10, 0
prompt db 'Choose Y or N: $'
