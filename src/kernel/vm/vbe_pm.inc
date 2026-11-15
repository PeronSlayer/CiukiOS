; Relocatable VBE 2.0 Function 0Ah table. The byte array in dosvm_vga_vbe.c
; is checked against this source by the focused host suite.
; SPDX-License-Identifier: GPL-2.0-only
bits 32
table:
    dw window-table, start-table, palette-table, ports-table
window:
    push eax
    mov ax,4F05h
    int 10h
    pop eax
    ret
start:
    push eax
    mov ax,0C14Fh                 ; private DPMI gateway, DX:CX dword offset
    int 10h
    pop eax
    ret
palette:
    push eax
    mov ax,0C24Fh                 ; ES:EDI is a DPMI selector, CX entries
    int 10h
    pop eax
    ret
ports:
    dw 0FFFFh,0FFFFh              ; no raw I/O or memory-mapped registers
