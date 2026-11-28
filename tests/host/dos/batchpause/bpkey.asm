; BPKEY.COM (fx-batchpause): a program that waits for a key the way games
; and menus do, with the blocking BIOS keyboard read (INT 16h AH=00h), after
; its text. The last line of a batch: the window must stay until the key.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100
    mov dx, asked
    mov ah, 0x09
    int 0x21
    xor ah, ah
    int 0x16
    mov dx, done
    mov ah, 0x09
    int 0x21
    mov ax, 0x4C00
    int 0x21
asked db 'BP KEY?', 13, 10, '$'
done db 'BP KEY OK', 13, 10, '$'
