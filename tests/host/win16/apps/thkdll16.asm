; fx-bc-w16c round 2: the 16-bit side of a Windows 95 flat thunk (16->32),
; in the form the thunk compiler's 16-bit output takes as Wine 10.0
; krnl386.exe16/thunk.c documents it: an exported ThunkDataSL16 ("SL01",
; checksum, fpData at 10h, flags2 at 20h, apiDatabase at 28h), a
; DllEntryPoint that calls ThunkConnect16, and one entry per target that
; loads CX = target * 4, EAX = its stub (nonzero), EDX = the thunk data
; and jumps to C16ThkSL01. Authored for the CiukiOS host tests.
; fx-bc-w16c round 3: the 32->16 side of the same pair: an exported
; ThunkDataLS16 ("LS01", checksum, targetTable at 08h) whose target table
; holds the 16-bit functions KERNEL32 QT_Thunk/FT_Thunk call, a second
; ThunkConnect16 call for it, and a third SL target (ThkLs) whose 32-bit
; body connects the LS01 data and calls those functions back.
; SPDX-License-Identifier: MIT
.386
DGROUP group _DATA
_DATA segment word public use16 'DATA'
public THK_THUNKDATA16
THK_THUNKDATA16 db 'SL01'
            dd 1234ABCDh        ; 04 checksum (equal to the 32-bit side's)
            dd 0                ; 08 flags1
            dd 0                ; 0C reserved1
            dd 0                ; 10 fpData (written by ThunkConnect16)
            dd 0                ; 14 spData
            dd 0                ; 18 reserved2
            db 'LATE'           ; 1C lateBinding
            dd 0                ; 20 flags2 (bit 31 clear: load on first call)
            dd 0                ; 24 reserved3
            dd 0                ; 28 apiDatabase (set in DllEntryPoint)
api_db      dd 6, 0FFFF0000h    ; ThkAdd: 6 argument bytes, error value
            dd 2, 0000FFFFh     ; ThkNeg: 2 argument bytes, error value
            dd 0, 0             ; ThkLs: no arguments, error value 0
public THK_THUNKDATA16LS
THK_THUNKDATA16LS db 'LS01'
            dd 5678EF01h        ; 04 checksum (equal to the 32-bit side's)
            dd 0                ; 08 targetTable (16:16, set in DllEntryPoint)
            dd 0                ; 0C firstTime
ls_table    dd 7 dup (0)        ; Ls16Mul, Ls16Fill, Ls16Rect, Ls16Sub, Ls16Regs, Ls16Common, Ls16Ot
data32ls    db 'THK_THUNKDATA32LS', 0
connected_ls dw 0
name16      db 'THKDLL16.DLL', 0
name32      db 'THUNK32.DLL', 0
data32      db 'THK_THUNKDATA32', 0
connected   dw 0
_DATA ends
_TEXT segment word public use16 'CODE'
assume cs:_TEXT, ds:DGROUP
extrn ThunkConnect16:far
extrn C16ThkSL01:far
public DllEntryPoint, ThkAdd, ThkNeg, ThkConnected, ThkLs
public Ls16Mul, Ls16Fill, Ls16Rect, Ls16Sub, Ls16Regs, Ls16Common, Ls16Ot
; BOOL FAR PASCAL DllEntryPoint(DWORD dwReason, WORD hInst, WORD wDS,
;                               WORD wHeapSize, DWORD dwReserved1, WORD wReserved2)
DllEntryPoint proc far
            push bp
            mov bp, sp
            push ds
            mov ax, [bp+14]         ; wDS
            mov ds, ax
            mov word ptr THK_THUNKDATA16+28h, offset api_db
            mov word ptr THK_THUNKDATA16+2Ah, ds
            push ds
            push offset name16
            push ds
            push offset name32
            push word ptr [bp+16]   ; hInst
            push word ptr [bp+20]   ; dwReason
            push word ptr [bp+18]
            push ds
            push offset THK_THUNKDATA16
            push ds
            push offset data32
            push cs
            call ThunkConnect16
            mov connected, ax
            mov word ptr THK_THUNKDATA16LS+8, offset ls_table
            mov word ptr THK_THUNKDATA16LS+0Ah, ds
            mov word ptr ls_table, offset Ls16Mul
            mov word ptr ls_table+2, cs
            mov word ptr ls_table+4, offset Ls16Fill
            mov word ptr ls_table+6, cs
            mov word ptr ls_table+8, offset Ls16Rect
            mov word ptr ls_table+0Ah, cs
            mov word ptr ls_table+0Ch, offset Ls16Sub
            mov word ptr ls_table+0Eh, cs
            mov word ptr ls_table+10h, offset Ls16Regs
            mov word ptr ls_table+12h, cs
            mov word ptr ls_table+14h, offset Ls16Common
            mov word ptr ls_table+16h, cs
            mov word ptr ls_table+18h, offset Ls16Ot
            mov word ptr ls_table+1Ah, cs
            push ds
            push offset name16
            push ds
            push offset name32
            push word ptr [bp+16]   ; hInst
            push word ptr [bp+20]   ; dwReason
            push word ptr [bp+18]
            push ds
            push offset THK_THUNKDATA16LS
            push ds
            push offset data32ls
            push cs
            call ThunkConnect16
            mov connected_ls, ax
            pop ds
            pop bp
            mov ax, 1
            ret 16
DllEntryPoint endp
; WORD FAR PASCAL ThkConnected(void): what ThunkConnect16 returned
ThkConnected proc far
            push ds
            mov ax, DGROUP
            mov ds, ax
            mov ax, connected_ls
            shl ax, 1
            or ax, connected
            pop ds
            ret
ThkConnected endp
; DWORD FAR PASCAL ThkAdd(WORD a, DWORD b), target 0
ThkAdd proc far
            mov cx, 0
            mov eax, 1
            mov dx, DGROUP
            shl edx, 16
            mov dx, offset THK_THUNKDATA16
            jmp C16ThkSL01
ThkAdd endp
; WORD FAR PASCAL ThkNeg(WORD x), target 1
ThkNeg proc far
            mov cx, 4
            mov eax, 1
            mov dx, DGROUP
            shl edx, 16
            mov dx, offset THK_THUNKDATA16
            jmp C16ThkSL01
ThkNeg endp
; DWORD FAR PASCAL ThkLs(void), target 2: the 32-bit body calls back below
ThkLs proc far
            mov cx, 8
            mov eax, 1
            mov dx, DGROUP
            shl edx, 16
            mov dx, offset THK_THUNKDATA16
            jmp C16ThkSL01
ThkLs endp
; 32->16 targets (LS01 table). DWORD FAR PASCAL Ls16Mul(WORD a, WORD b)
Ls16Mul proc far
            push bp
            mov bp, sp
            mov ax, [bp+8]          ; a
            mul word ptr [bp+6]     ; b: DX:AX = a * b
            pop bp
            ret 4
Ls16Mul endp
; WORD FAR PASCAL Ls16Fill(LPSTR p, WORD n, WORD ch): p[0..n-1] = ch
Ls16Fill proc far
            push bp
            mov bp, sp
            push di
            push es
            les di, [bp+10]
            mov cx, [bp+8]
            mov al, [bp+6]
            cld
            rep stosb
            mov ax, [bp+8]
            pop es
            pop di
            pop bp
            ret 8
Ls16Fill endp
; WORD FAR PASCAL Ls16Rect(RECT FAR *r): right = left + 100, bottom = top + 50
Ls16Rect proc far
            push bp
            mov bp, sp
            push es
            push bx
            les bx, [bp+6]
            mov ax, es:[bx]
            add ax, 100
            mov es:[bx+4], ax
            mov dx, es:[bx+2]
            add dx, 50
            mov es:[bx+6], dx
            pop bx
            pop es
            pop bp
            ret 4
Ls16Rect endp
; WORD FAR CDECL Ls16Sub(WORD a, WORD b): a - b, the caller pops
Ls16Sub proc far
            push bp
            mov bp, sp
            mov ax, [bp+6]
            sub ax, [bp+8]
            pop bp
            retf
Ls16Sub endp
; Ls16Regs: AX = SI + DI, CX = 77h (registers in and out, no arguments)
Ls16Regs proc far
            mov ax, si
            add ax, di
            mov cx, 77h
            retf
Ls16Regs endp
; fx-followups1: Windows 9x Common32ThkLS target. Entered by a 0x66 far
; return frame (8 bytes) at SS:SP, then 32 bytes of scratch space, then the
; 32-bit arguments (Wine 10.0 krnl386.exe16/thunk.c Common32ThkLS): DI is
; the target number * 4, the stub returns AX = a + b, DX = DI, BL = 8 (the
; bytes the 32-bit caller loses) and returns with a 0x66 lret. It writes the
; scratch space to prove it exists.
Ls16Common proc far
            mov bp, sp
            mov word ptr [bp+8], 0BEEFh
            mov word ptr [bp+38], 0CAFEh
            mov ax, [bp+40]
            add ax, [bp+44]
            mov dx, di
            mov bx, 8
            db 66h, 0CBh            ; retfd: pop EIP and the 4-byte CS slot
Ls16Common endp
; fx-followups1: Windows 9x OT_32ThkLSF relay (Wine krnl386.exe16 OT_32ThkLSF):
; a 16-bit far return, then {count, a, b}. It returns AX = a + b, DX = 55h,
; writes 0AAAAh over `a` (the 32-bit side reads it back) and pops the 6
; argument bytes with RETF 6.
Ls16Ot proc far
            push bp
            mov bp, sp
            mov ax, [bp+8]
            add ax, [bp+10]
            mov dx, 55h
            mov word ptr [bp+8], 0AAAAh
            pop bp
            retf 6
Ls16Ot endp
_TEXT ends
end
