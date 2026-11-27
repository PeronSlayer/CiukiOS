; fx-inst-win16: segment 1 of an authored self-loading Windows program
; (NE flag 0800h). The self-loading protocol follows Wine 10.0
; dlls/krnl386.exe16/ne_segment.c (SELFLOADHEADER, NE_LoadAllSegments,
; NE_LoadSegment, MyAlloc16) and the Windows module database of
; ne_module.c build_module:
;   - KERNEL writes MyAlloc (10h), EntryAddrProc (14h) and SetOwner (24h);
;   - BootApp(hModule, hFile) runs on the 0xFF00-byte loader stack and
;     checks the database: segment table (22h) of 10-byte entries, the
;     module reference table (28h) holding KERNEL's handle, whose
;     EntryAddrProc(102) (DOS3Call) must be a far pointer;
;   - LoadAppSeg(hModule, hFile, segnum) allocates the segment with MyAlloc
;     from the database entry (a code selector unless the flags say DATA),
;     gives it to the module with SetOwner, reads its bytes from the file
;     through a data alias (KERNEL.170 AllocCStoDSAlias, KERNEL.176
;     FreeSelector, both found with EntryAddrProc as the KERNEL import of
;     the database) with INT 21h 42h/3Fh, and returns the handle.
; tests/host/win16/test_apps.py assembles it (nasm -f bin) and builds the
; NE around it; the program in segment 2 exits with the marker byte of the
; DGROUP (segment 3) that LoadAppSeg read from the file.
; SPDX-License-Identifier: MIT
bits 16
org 0
header:
        db 'A0'                 ; 00 version 3041h
        dw 0                    ; 02
        dw bootapp, 0           ; 04 BootApp (segment fixed up: selector of segment 1)
        dw loadappseg, 0        ; 08 LoadAppSeg (fixed up)
        dd 0                    ; 0C
        dd 0                    ; 10 MyAlloc       (KERNEL writes it)
        dd 0                    ; 14 EntryAddrProc (KERNEL writes it)
        dd 0                    ; 18 ExitProc
        dw 0, 0, 0, 0           ; 1C reserved
        dd 0                    ; 24 SetOwner      (KERNEL writes it)
        times 0x30-($-$$) db 0

; BOOL FAR PASCAL BootApp(HANDLE hModule, HANDLE hFile)
bootapp:
        push bp
        mov bp, sp
        push ds
        push si
        mov ds, [bp+8]          ; hModule: the database
        cmp word [0], 'NE'
        jne .bad
        mov si, [0x28]          ; module reference table: KERNEL's handle
        push word [si]
        push word 102           ; DOS3Call
        call far [cs:0x14]      ; EntryAddrProc
        or dx, dx
        jz .bad
.done:
        pop si
        pop ds
        pop bp
        retf 4
.bad:
        int3
        jmp .done

; HANDLE FAR PASCAL LoadAppSeg(HANDLE hModule, HANDLE hFile, WORD segnum)
; locals: [bp-2] selector, [bp-6] far procedure, [bp-8] data alias
loadappseg:
        push bp
        mov bp, sp
        sub sp, 8
        push ds
        push si
        push di
        push bx
        mov ds, [bp+10]         ; hModule
        mov si, [bp+6]          ; segnum
        dec si
        mov ax, 10
        mul si
        mov si, ax
        add si, [0x22]          ; the segment's database entry
        push word [si+4]        ; flags
        push word [si+6]        ; minimum size
        push word 0             ; size shift
        call far [cs:0x10]      ; MyAlloc: AX handle, DX selector
        or dx, dx
        jz .fail
        mov di, ax              ; handle
        mov [bp-2], dx
        push di
        push word [bp+10]
        call far [cs:0x24]      ; SetOwner(handle, hModule)
        mov ax, 170             ; AllocCStoDSAlias
        call kernel_proc
        push word [bp-2]
        call far [bp-6]
        or ax, ax
        jz .fail
        mov [bp-8], ax
        mov cx, [0x32]          ; alignment shift
        mov ax, [si]            ; sector
        xor bx, bx
.shift: jcxz .seek
        shl ax, 1
        rcl bx, 1
        dec cx
        jmp .shift
.seek:  mov cx, bx
        mov dx, ax
        mov bx, [bp+8]          ; hFile
        mov ax, 0x4200
        int 0x21
        jc .fail
        mov cx, [si+2]          ; bytes in the file
        mov bx, [bp+8]
        push ds
        mov ds, [bp-8]
        xor dx, dx
        mov ah, 0x3f
        int 0x21
        pop ds
        jc .fail
        mov ax, 176             ; FreeSelector(alias)
        call kernel_proc
        push word [bp-8]
        call far [bp-6]
        mov ax, di
        jmp .out
.fail:
        xor ax, ax
.out:
        pop bx
        pop di
        pop si
        pop ds
        mov sp, bp
        pop bp
        retf 6

; [bp-6] = EntryAddrProc(KERNEL, AX); DS = the module database
kernel_proc:
        mov bx, [0x28]          ; module reference table: KERNEL's handle
        push word [bx]
        push ax
        call far [cs:0x14]      ; EntryAddrProc
        mov [bp-6], ax
        mov [bp-4], dx
        ret
