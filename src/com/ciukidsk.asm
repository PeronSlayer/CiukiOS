; CIUKIDSK.SYS - the user's CiukiDOS drive in CiukiDOS mode (fx-gap61 DOS-9).
;
; Windows 98 runs an MS-DOS mode session on the C: its MS-DOS Prompts used.
; A CiukiOS DOS Box C: is a private drive the VMM keeps; before Restart in
; CiukiDOS mode the native system writes it to DOSM<n>.IMG on the physical
; C: (src/kernel/vm/dosvm_saves.c, "the private DOS drive in CiukiDOS
; mode") and names the file's whole-disk sectors in its header. This block
; device driver serves that drive to the same unified CiukiDOS kernel in
; real mode; after the session the native system reads the changed sectors
; back into the drive's journal.
;
; Interface: the MS-DOS installable block device driver (Microsoft MS-DOS
; Programmer's Reference, "Device Drivers": header, strategy/interrupt,
; INIT, MEDIA CHECK, BUILD BPB, INPUT, OUTPUT, OUTPUT WITH VERIFY; the DOS 4
; 32-bit start sector at 1Ah when 14h is FFFFh), as the FreeDOS kernel
; calls it (hdr/device.h request layout, kernel/main.c init_device,
; kernel/fatfs.c media_check/bpb_to_dpb, kernel/blockio.c HUGECOUNT).
; Disk access: BIOS Enhanced Disk Drive services (Phoenix/T13 EDD 3.0:
; INT 13h AH=41h installation check, AH=42h extended read and AH=43h
; extended write with a 16-byte disk address packet, at most 127 sectors
; per call).
;
; CONFIG.SYS: DEVICE=C:\SYSTEM\DOS\CIUKIDSK.SYS <header LBA hex> <nonce hex>
; The header (8 sectors at that LBA; same layout as dosvm_saves.c):
;   0 "CDOSDRV1"  8 nonce (8 bytes)  16 header sectors (8)  20 drive sectors
;  24 volume start  28 volume sectors  32 runs  112 checksum (sum of every
;  other dword of the 8 sectors)  128 runs {lba, lba_high=0, sectors}: 32
;  in sector 0, 42 from offset 0 of each later sector, in file order.
; The drive number DOS gives the unit is kept at header+18 (0FFh: none) for
; REALDOS.COM, which passes its letter to AUTOEXEC.BAT.
; SPDX-License-Identifier: MIT
bits 16
org 0

HEADER_SECTORS equ 8
RUNS_FIRST equ 32
RUNS_NEXT equ 42
RUNS_MAX equ RUNS_FIRST+(HEADER_SECTORS-1)*RUNS_NEXT

header:
    dd -1
    dw 0x0002                   ; block device, 32-bit sector numbers
    dw strategy
    dw interrupt
    db 1, 'CIUKDSK'             ; units (DOS rewrites byte 0), signature
unit_drive db 0xff              ; header+18: drive number of the unit

request dd 0
bios_drive db 0
volume_start dd 0
volume_sectors dd 0
run_count dw 0
bpb_array dw bpb
bpb times 53 db 0               ; FreeDOS struct bpb (FAT32 fields zero)
dap:
    db 16, 0
dap_count dw 0
dap_offset dw 0
dap_segment dw 0
dap_lba dd 0, 0
saved_ss dw 0
saved_sp dw 0
    align 2
    times 1024 db 0               ; BIOS disk services (and a V86 monitor's reflection) run on it
stack_top:

strategy:
    mov [cs:request], bx
    mov [cs:request+2], es
    retf

interrupt:
    pushf
    cli
    mov [cs:saved_ss], ss
    mov [cs:saved_sp], sp
    push cs
    pop ss
    mov sp, stack_top
    sti
    push ax
    push bx
    push cx
    push dx
    push si
    push di
    push bp
    push ds
    push es
    push cs
    pop ds
    les bx, [request]
    mov al, [es:bx+2]
    mov word [es:bx+3], 0x0100  ; done
    cmp al, 0
    je .init
    cmp al, 1
    je .media
    cmp al, 2
    je .bpb
    cmp al, 4
    je .read
    cmp al, 8
    je .write
    cmp al, 9
    je .write
    mov word [es:bx+3], 0x8103  ; unknown command
    jmp .out
.init:
    call init
    jmp .out
.media:
    mov byte [es:bx+14], 1      ; not changed: a fixed disk
    jmp .out
.bpb:
    mov word [es:bx+18], bpb
    mov [es:bx+20], cs
    jmp .out
.read:
    mov bp, 0x4200
    call transfer
    jmp .out
.write:
    mov bp, 0x4300
    call transfer
.out:
    pop es
    pop ds
    pop bp
    pop di
    pop si
    pop dx
    pop cx
    pop bx
    pop ax
    cli
    mov ss, [cs:saved_ss]
    mov sp, [cs:saved_sp]
    popf
    retf

; Request at ES:BX, BP = 4200h read / 4300h write. Sector count at 12h,
; start sector at 14h (FFFFh: the dword at 1Ah), transfer address at 0Eh.
; The count at 12h returns the sectors moved.
transfer:
    mov [func], bp
    mov cx, [es:bx+18]
    mov [left], cx
    mov word [es:bx+18], 0
    mov ax, [es:bx+20]
    xor dx, dx
    cmp ax, 0xffff
    jne .start
    mov ax, [es:bx+26]
    mov dx, [es:bx+28]
.start:
    ; start + count must stay inside the volume.
    mov si, ax
    mov di, dx
    add si, cx
    adc di, 0
    jc .outside
    cmp di, [volume_sectors+2]
    jb .inside
    ja .outside
    cmp si, [volume_sectors]
    jbe .inside
.outside:
    mov word [es:bx+3], 0x8108  ; sector not found
    ret
.inside:
    ; File sector = header + volume start + sector.
    add ax, [volume_start]
    adc dx, [volume_start+2]
    add ax, HEADER_SECTORS
    adc dx, 0
    mov [current], ax
    mov [current+2], dx
    ; Normalized transfer address: offset below 16, so 127 sectors fit.
    mov ax, [es:bx+14]
    mov dx, ax
    shr dx, 4
    add dx, [es:bx+16]
    and ax, 15
    mov [address], ax
    mov [address+2], dx
.chunk:
    cmp word [left], 0
    je .done
    mov ax, [current]
    mov dx, [current+2]
    call locate                 ; dap_lba, run_left
    jc .fault
    mov cx, [left]
    cmp cx, 127
    jbe .max
    mov cx, 127
.max:
    cmp word [run_left+2], 0
    jne .fits
    cmp cx, [run_left]
    jbe .fits
    mov cx, [run_left]
.fits:
    mov [moved], cx
    mov ax, [address]
    mov [dap_offset], ax
    mov ax, [address+2]
    mov [dap_segment], ax
    mov byte [tries], 3
.retry:
    mov ax, [moved]             ; EDD returns the count moved: set it again
    mov [dap_count], ax
    mov ax, [func]
    mov dl, [bios_drive]
    mov si, dap
    int 0x13
    jnc .moved
    xor ah, ah                  ; reset the disk system before another try
    mov dl, [bios_drive]
    int 0x13
    dec byte [tries]
    jnz .retry
    jmp .fault
.moved:
    les bx, [request]
    mov cx, [moved]
    add [es:bx+18], cx
    add [current], cx
    adc word [current+2], 0
    sub [left], cx
    shl cx, 5                   ; 32 paragraphs a sector
    add [address+2], cx
    jmp .chunk
.fault:
    les bx, [request]
    mov word [es:bx+3], 0x810b  ; read fault
    cmp word [func], 0x4300
    jne .done
    mov word [es:bx+3], 0x810a  ; write fault
.done:
    ret

func dw 0
left dw 0
moved dw 0
tries db 0
current dd 0
address dd 0

; File sector DX:AX -> dap_lba (physical) and run_left. CF on a sector past
; the runs. Preserves AX, DX, SI, DI.
locate:
    push ax
    push dx
    push si
    push di
    mov si, runs
    mov cx, [run_count]
.next:
    jcxz .missing
    ; Each run: dd lba, dd sectors. Inside when DX:AX < sectors.
    mov di, [si+6]
    cmp dx, di
    jb .found
    ja .skip
    cmp ax, [si+4]
    jb .found
.skip:
    sub ax, [si+4]
    sbb dx, [si+6]
    add si, 8
    dec cx
    jmp .next
.found:
    ; run_left = sectors - offset; lba = run lba + offset
    mov di, [si+4]
    mov [run_left], di
    mov di, [si+6]
    mov [run_left+2], di
    sub [run_left], ax
    sbb [run_left+2], dx
    mov di, [si]
    add di, ax
    mov [dap_lba], di
    mov di, [si+2]
    adc di, dx
    mov [dap_lba+2], di
    clc
    jmp .back
.missing:
    stc
.back:
    pop di
    pop si
    pop dx
    pop ax
    ret

run_left dd 0
    align 4
; The run table, dd lba and dd sectors per run. The resident part ends
; after the runs the header has; INIT code and its buffer lie beyond the
; largest table, so DOS releases them and copying never overwrites code.
runs:
    times RUNS_MAX*8 db 0
; ---- everything below is released after INIT ----
init_code:

; INIT: request at ES:BX. Command line at the dword 12h: the driver's
; path, the header LBA (1-8 hex digits) and the nonce (16 hex digits, the
; header's 8 nonce bytes in order). Drive number of the unit at 16h.
init:
    mov byte [es:bx+13], 0      ; no units unless everything checks
    mov word [es:bx+14], 0
    mov [es:bx+16], cs
    push es
    push bx
    lds si, [es:bx+18]
    call skip_word              ; the driver's own path
    call parse_hex32
    jc .fail_ds
    mov [cs:want_lba], ax
    mov [cs:want_lba+2], dx
    call parse_nonce
    jc .fail_ds
    push cs
    pop ds
    call find_drive
    jc .fail
    call load_header
    jc .fail
    call load_bpb
    jc .fail
    pop bx
    pop es
    mov byte [es:bx+13], 1
    mov al, [es:bx+22]
    mov [unit_drive], al
    mov word [es:bx+18], bpb_array
    mov [es:bx+20], cs
    ; End of the resident part: the runs this header has.
    mov ax, [run_count]
    shl ax, 3
    add ax, runs
    mov [es:bx+14], ax
    mov [es:bx+16], cs
    ret
.fail_ds:
    push cs
    pop ds
.fail:
    pop bx
    pop es
    mov word [es:bx+14], 0      ; nothing stays resident
    mov [es:bx+16], cs
    ret

; DS:SI past the first blank-separated word.
skip_word:
.lead:
    lodsb
    cmp al, ' '
    je .lead
    cmp al, 9
    je .lead
    dec si
.body:
    lodsb
    cmp al, ' '
    je .done
    cmp al, 9
    je .done
    cmp al, 13
    je .end
    cmp al, 10
    je .end
    or al, al
    jnz .body
.end:
    dec si
.done:
    ret

; DS:SI: skip blanks. ZF set at a blank or the end of the line.
skip_blanks:
    mov al, [si]
    cmp al, ' '
    je .one
    cmp al, 9
    jne .done
.one:
    inc si
    jmp skip_blanks
.done:
    ret
at_end:
    mov al, [si]
    cmp al, ' '
    je .yes
    cmp al, 9
    je .yes
    cmp al, 13
    je .yes
    cmp al, 10
    je .yes
    or al, al
.yes:
    ret

; One hex digit at DS:SI into AL (0-15) and SI+1; CF when it is none.
hex_digit:
    mov al, [si]
    sub al, '0'
    cmp al, 9
    jbe .ok
    sub al, 'A'-'0'-10
    cmp al, 10
    jb .bad
    cmp al, 15
    ja .bad
.ok:
    inc si
    clc
    ret
.bad:
    stc
    ret

; 1-8 hex digits -> DX:AX. CF on anything else.
parse_hex32:
    call skip_blanks
    xor dx, dx
    xor bx, bx
    xor cx, cx                  ; digits
.digit:
    push ax
    call hex_digit
    mov ah, 0
    mov di, ax
    pop ax
    jc .end
    cmp cx, 8
    jae .bad
    inc cx
    ; BX:DX holds the value while AX is the scratch digit
    push cx
    mov cx, 4
.shift:
    shl dx, 1
    rcl bx, 1
    loop .shift
    pop cx
    or dx, di
    jmp .digit
.end:
    jcxz .bad
    call at_end
    jne .bad
    mov ax, dx
    mov dx, bx
    clc
    ret
.bad:
    stc
    ret

; Exactly 16 hex digits -> want_nonce, two digits a byte. CF otherwise.
parse_nonce:
    call skip_blanks
    mov di, want_nonce
    mov cx, 8
.byte:
    call hex_digit
    jc .bad
    shl al, 4
    mov ah, al
    call hex_digit
    jc .bad
    or al, ah
    mov [cs:di], al
    inc di
    loop .byte
    call at_end
    jne .bad
    clc
    ret
.bad:
    stc
    ret

; The first BIOS fixed disk with EDD packet access whose sector want_lba
; carries this image's magic and nonce. CF when none does.
find_drive:
    mov byte [bios_drive], 0x80
.try:
    mov ah, 0x41
    mov bx, 0x55aa
    mov dl, [bios_drive]
    int 0x13
    jc .next
    cmp bx, 0xaa55
    jne .next
    test cl, 1                  ; packet (42h/43h) access
    jz .next
    mov ax, [want_lba]
    mov dx, [want_lba+2]
    mov cx, HEADER_SECTORS
    call read_init
    jc .next
    mov si, buffer
    mov di, magic
    mov cx, 8
    push es
    push ds
    pop es
    repe cmpsb
    pop es
    jne .next
    mov di, want_nonce
    mov cx, 8
    push es
    push ds
    pop es
    repe cmpsb
    pop es
    jne .next
    clc
    ret
.next:
    inc byte [bios_drive]
    cmp byte [bios_drive], 0x90
    jb .try
    stc
    ret

; CX sectors at physical DX:AX into buffer.
read_init:
    mov [dap_count], cx
    mov word [dap_offset], buffer
    mov [dap_segment], ds
    mov [dap_lba], ax
    mov [dap_lba+2], dx
    mov word [dap_lba+4], 0
    mov word [dap_lba+6], 0
    mov ah, 0x42
    mov dl, [bios_drive]
    mov si, dap
    int 0x13
    ret

; Check the header in buffer, then keep its runs as {lba, sectors}.
load_header:
    ; checksum
    xor ax, ax
    xor dx, dx
    mov si, buffer
    mov cx, HEADER_SECTORS*512/4
.sum:
    cmp si, buffer+112
    je .skipsum
    add ax, [si]
    adc dx, [si+2]
.skipsum:
    add si, 4
    loop .sum
    cmp ax, [buffer+112]
    jne .bad
    cmp dx, [buffer+114]
    jne .bad
    cmp word [buffer+16], HEADER_SECTORS
    jne .bad
    cmp word [buffer+18], 0
    jne .bad
    ; drive sectors == volume start + volume sectors, all nonzero
    mov ax, [buffer+24]
    mov dx, [buffer+26]
    mov [volume_start], ax
    mov [volume_start+2], dx
    mov ax, [buffer+28]
    mov dx, [buffer+30]
    mov [volume_sectors], ax
    mov [volume_sectors+2], dx
    mov cx, ax
    or cx, dx
    jz .bad
    add ax, [volume_start]
    adc dx, [volume_start+2]
    jc .bad
    cmp ax, [buffer+20]
    jne .bad
    cmp dx, [buffer+22]
    jne .bad
    ; total file sectors = drive + header, compared with the runs' sum
    add ax, HEADER_SECTORS
    adc dx, 0
    mov [want_total], ax
    mov [want_total+2], dx
    mov cx, [buffer+32]
    cmp word [buffer+34], 0
    jne .bad
    or cx, cx
    jz .bad
    cmp cx, RUNS_MAX
    ja .bad
    mov [run_count], cx
    xor bp, bp                  ; run index
    mov di, runs
    xor ax, ax
    mov [have_total], ax
    mov [have_total+2], ax
.copy:
    ; source slot of run BP
    mov ax, bp
    cmp ax, RUNS_FIRST
    jae .later
    mov si, 12
    mul si
    add ax, buffer+128
    mov si, ax
    jmp .slot
.later:
    sub ax, RUNS_FIRST
    xor dx, dx
    mov si, RUNS_NEXT
    div si                      ; AX = sector-1, DX = index in it
    inc ax
    shl ax, 9
    push ax
    mov ax, dx
    mov si, 12
    mul si
    pop si
    add si, ax
    add si, buffer
.slot:
    mov ax, [si+4]              ; lba high dword must be zero
    or ax, [si+6]
    jnz .bad
    mov ax, [si+8]
    or ax, [si+10]
    jz .bad
    mov ax, [si]
    mov [di], ax
    mov ax, [si+2]
    mov [di+2], ax
    mov ax, [si+8]
    mov [di+4], ax
    add [have_total], ax
    mov ax, [si+10]
    mov [di+6], ax
    adc [have_total+2], ax
    jc .bad
    add di, 8
    inc bp
    cmp bp, [run_count]
    jb .copy
    mov ax, [have_total]
    cmp ax, [want_total]
    jne .bad
    mov ax, [have_total+2]
    cmp ax, [want_total+2]
    jne .bad
    clc
    ret
.bad:
    stc
    ret

; The volume's boot sector (file sector header + volume start) gives the
; BPB: 512-byte sectors, the 55AAh signature, the header's size.
load_bpb:
    ; The run table now occupies the area after "runs"; buffer follows
    ; the largest table, so locate can map through it.
    mov ax, [volume_start]
    mov dx, [volume_start+2]
    add ax, HEADER_SECTORS
    adc dx, 0
    call locate
    jc .bad
    mov ax, [dap_lba]
    mov dx, [dap_lba+2]
    mov cx, 1
    call read_init
    jc .bad
    cmp word [buffer+510], 0xaa55
    jne .bad
    cmp word [buffer+11], 512
    jne .bad
    mov ax, [buffer+19]         ; small total, else the huge total at 20h
    xor dx, dx
    or ax, ax
    jnz .total
    mov ax, [buffer+32]
    mov dx, [buffer+34]
.total:
    cmp ax, [volume_sectors]
    jne .bad
    cmp dx, [volume_sectors+2]
    jne .bad
    cmp word [buffer+22], 0     ; FAT16/FAT12 BPB: sectors per FAT here
    je .bad
    mov si, buffer+11
    mov di, bpb
    mov cx, 25
    push es
    push ds
    pop es
    rep movsb
    pop es
    clc
    ret
.bad:
    stc
    ret

magic db 'CDOSDRV1'
want_lba dd 0
want_nonce times 8 db 0
want_total dd 0
have_total dd 0
    align 16
buffer:
    times HEADER_SECTORS*512 db 0
