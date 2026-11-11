; fx-bc-w16c round 2: the 16-bit side of a Windows 95 flat thunk (16->32),
; in the form the thunk compiler's 16-bit output takes as Wine 10.0
; krnl386.exe16/thunk.c documents it: an exported ThunkDataSL16 ("SL01",
; checksum, fpData at 10h, flags2 at 20h, apiDatabase at 28h), a
; DllEntryPoint that calls ThunkConnect16, and one entry per target that
; loads CX = target * 4, EAX = its stub (nonzero), EDX = the thunk data
; and jumps to C16ThkSL01. Authored for the CiukiOS host tests.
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
name16      db 'THKDLL16.DLL', 0
name32      db 'THUNK32.DLL', 0
data32      db 'THK_THUNKDATA32', 0
connected   dw 0
_DATA ends
_TEXT segment word public use16 'CODE'
assume cs:_TEXT, ds:DGROUP
extrn ThunkConnect16:far
extrn C16ThkSL01:far
public DllEntryPoint, ThkAdd, ThkNeg, ThkConnected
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
            mov ax, connected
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
_TEXT ends
end
