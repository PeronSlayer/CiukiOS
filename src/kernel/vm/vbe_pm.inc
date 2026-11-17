; Relocatable VBE 2.0 Function 0Ah table. The byte array in dosvm_vga_vbe.c
; is checked against this source by the focused host suite.
;
; fx-dosvesa2: a real VBE ROM's 32-bit entries program the adapter directly
; (VBE Core 3.0, Function 0Ah, pp. 56-58); they never re-enter INT 10h. An
; INT 10h here reached the DPMI client's own protected-mode INT 10h vector
; first: DOS/4GW hooks it and passes VESA functions to real mode untranslated
; (Open Watcom Programmer's Guide, DOS/4GW, "6d. VESA support"), so Duke
; Nukem 3D's 4F07h display starts became an unknown real-mode AX=C14Fh and
; never moved the scanout. Each entry now far-calls a HLT stub in the VM's
; host code segment (dpmi_internal.h DPMI_PM_VBE_*), the same unforgeable
; entry the host uses for its other protected-mode services: no client
; vector, no real-mode reflection. The far call is absolute, so the code
; stays relocatable; the monitor pops the 32-bit far return and the entry
; ends with the near RET the specification requires.
; SPDX-License-Identifier: GPL-2.0-only
bits 32
HOST_CS equ 1FFFh                 ; DPMI_SEL(DPMI_IDX_CODE): LDT 1023, RPL 3
table:
    dw window-table, start-table, palette-table, ports-table
window:
    push eax
    call HOST_CS:127h             ; DPMI_PM_VBE_WINDOW: BH/BL, DX bank
    pop eax
    ret
start:
    push eax
    call HOST_CS:128h             ; DPMI_PM_VBE_START: BL, DX:CX dword offset
    pop eax
    ret
palette:
    push eax
    call HOST_CS:129h             ; DPMI_PM_VBE_PALETTE: ES:EDI selector, CX, DX
    pop eax
    ret
ports:
    dw 0FFFFh,0FFFFh              ; no raw I/O or memory-mapped registers
