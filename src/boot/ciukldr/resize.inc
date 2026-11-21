; fx-diskresize: Disk Management's resize journal (src/kernel/fs/fatresize.c,
; header at disk LBA 2047). A committed resize interrupted by a power loss is
; completed here, before any sector of C: is read, so the loader never mixes
; the old and the new layout of the volume it loads the kernel from. The
; header CRC and the journal CRC (CRC-32/IEEE, as cv_crc) are checked first;
; anything else is left for the kernel's own replay (fatresize_boot).
; Header: magic 0, version 4, state 8 (2 = committed), crc 12, table LBA 24,
; slot 28, new entry 48, records 96, journal sectors 104, journal crc 108,
; run count 112, runs 120 (LBA u32, count u32). Journal record (16 bytes,
; 32 per sector, first sectors of the journal): target, count, offset.
; fx-accextend: the journal is read for its CRC and copied to the targets in
; chunks of up to RZ_BATCH sectors, each one INT 13h extended read (AH=42h)
; or write (AH=43h, AL=0): IBM/MS INT 13 Extensions with the Phoenix EDD
; limit of 7Fh blocks per packet (RZ_BATCH is below it and fits the 62
; sectors left in the cluster buffer after the header and record sectors).
; A chunk never crosses the end of a journal run. A packet the BIOS refuses
; halves the chunk size and is repeated; at one sector, and without EDD, the
; former path (disk_read: 3 tries, then L:DISK on a read, a failed write
; leaves the committed journal for the next start) takes over. The header
; is cleared only after every chunk, so the redo journal keeps its meaning
; however the replay is cut: a torn chunk is rewritten whole by the next one.
%define RZ_HDR cluster
%define RZ_REC cluster+512
%define RZ_DAT cluster+1024
%define RZ_BATCH 62
%if RZ_BATCH * 512 > 32768 - 1024      ; the cluster buffer less RZ_HDR and RZ_REC
%error resize replay chunk exceeds the cluster buffer
%endif
%if RZ_BATCH > 0x7f
%error resize replay chunk exceeds the Phoenix EDD packet limit
%endif
resize_replay:
    mov eax, 2047
    mov bx, RZ_HDR
    call disk_read
    cmp dword [RZ_HDR], 0x5a535243
    jne .done
    cmp dword [RZ_HDR+4], 1
    jne .done
    cmp dword [RZ_HDR+8], 2
    jne .done
    cmp dword [RZ_HDR+112], 46
    ja .done
    cmp dword [RZ_HDR+28], 3
    ja .done
    mov eax, [RZ_HDR+12]
    mov [rz_crc], eax
    mov dword [RZ_HDR+12], 0
    mov si, RZ_HDR
    mov cx, 512
    call cv_crc
    cmp eax, [rz_crc]
    jne .done
    mov word [rz_batch], 1
    cmp byte [disk_edd], 0
    je .batch
    mov word [rz_batch], RZ_BATCH
.batch:
    mov dword [rz_crc], -1
    xor ebp, ebp
.crc:
    mov ecx, [RZ_HDR+104]
    sub ecx, ebp
    jbe .crc_end
    mov eax, ebp
    call rz_map
    jc .done
    call rz_clamp
    mov bx, RZ_DAT
    call rz_read_n
    movzx ecx, cx
    add ebp, ecx
    shl cx, 9
    mov eax, [rz_crc]
    mov si, RZ_DAT
    call rz_crc_step
    mov [rz_crc], eax
    jmp .crc
.crc_end:
    mov eax, [rz_crc]
    not eax
    cmp eax, [RZ_HDR+108]
    jne .done
    mov si, rz_message
    call print
    xor edi, edi
.record:
    cmp edi, [RZ_HDR+96]
    jae .entry
    mov eax, edi
    shr eax, 5
    mov bx, RZ_REC
    call rz_journal
    jc .done
    mov bx, di
    and bx, 31
    shl bx, 4
    mov eax, [RZ_REC+bx]
    mov [rz_target], eax
    mov eax, [RZ_REC+bx+4]
    mov [rz_left], eax
    mov ebp, [RZ_REC+bx+8]
.copy:
    mov ecx, [rz_left]
    test ecx, ecx
    jz .next
    mov eax, ebp
    call rz_map
    jc .done
    call rz_clamp
    mov bx, RZ_DAT
    call rz_read_n
    movzx ecx, cx
    push ecx
    mov eax, [rz_target]
    mov bx, RZ_DAT
    call rz_put
    pop ecx
    jc .done
    add ebp, ecx
    mov eax, [rz_target]
    add eax, ecx
    mov [rz_target], eax
    mov eax, [rz_left]
    sub eax, ecx
    mov [rz_left], eax
    jmp .copy
.next:
    inc edi
    jmp .record
.entry:
    mov eax, [RZ_HDR+24]
    mov bx, RZ_DAT
    call disk_read
    mov si, RZ_HDR+48
    mov di, [RZ_HDR+28]
    shl di, 4
    add di, RZ_DAT+446
    mov cx, 16
    rep movsb
    mov eax, [RZ_HDR+24]
    call rz_write
    jc .done
    ; The relocated MBR copy (0:0600) is what fat_mount checks the BPB
    ; against: it must describe the completed layout too.
    cmp dword [RZ_HDR+24], 0
    jne .clear
    push es
    xor ax, ax
    mov es, ax
    mov si, RZ_HDR+48
    mov di, [RZ_HDR+28]
    shl di, 4
    add di, 0x7be
    mov cx, 16
    rep movsb
    pop es
.clear:
    mov di, RZ_HDR
    xor al, al
    mov cx, 512
.zero:
    stosb
    loop .zero
    mov eax, 2047
    mov bx, RZ_HDR
    call rz_write
.done:
    ret

; EAX=journal sector -> EAX=LBA, EDX=sectors left in its run (>= 1); CF when
; outside the runs.
rz_map:
    push ecx
    push si
    xor ecx, ecx
    mov si, RZ_HDR+120
.run:
    cmp ecx, [RZ_HDR+112]
    jae .outside
    cmp eax, [si+4]
    jb .found
    sub eax, [si+4]
    add si, 8
    inc ecx
    jmp .run
.found:
    mov edx, [si+4]
    sub edx, eax
    add eax, [si]
    pop si
    pop ecx
    clc
    ret
.outside:
    pop si
    pop ecx
    stc
    ret

; EAX=journal sector, ES:BX=buffer; CF when outside the runs.
rz_journal:
    push edx
    call rz_map
    jc .out
    call disk_read
    clc
.out:
    pop edx
    ret

; ECX=sectors wanted, EDX=sectors left in the run -> CX=min(ECX, EDX, RZ_BATCH).
rz_clamp:
    cmp ecx, edx
    jbe .run
    mov ecx, edx
.run:
    cmp ecx, RZ_BATCH
    jbe .done
    mov ecx, RZ_BATCH
.done:
    ret

rz_read_n:
    mov byte [rz_op], 0
    jmp rz_xfer
rz_write_n:
    mov byte [rz_op], 1
    jmp rz_xfer

; EAX=LBA, ES:BX=buffer, CX=sectors wanted, [rz_op] 0 read / 1 write -> CX=sectors
; done (1..CX), CF on a failed write. One extended packet carries up to
; rz_batch sectors; a refused packet resets the drive, halves rz_batch and
; goes round again. One sector: disk_read / rz_write as before.
rz_xfer:
    cmp cx, [rz_batch]
    jbe .count
    mov cx, [rz_batch]
.count:
    cmp cx, 1
    je .single
    pushad
    mov [rz_dap+2], cx
    mov [rz_dap+4], bx
    mov [rz_dap+6], es
    mov [rz_dap+8], eax
    mov si, rz_dap
    mov dl, [B(boot_drive)]
    mov ax, 0x4200
    cmp byte [rz_op], 0
    je .packet
    mov ax, 0x4300
.packet:
    stc
    int 0x13
    jc .refused
    popad
    clc
    ret
.refused:
    mov dl, [B(boot_drive)]
    xor ah, ah
    int 0x13
    popad
    mov dx, [rz_batch]
    shr dx, 1
    mov [rz_batch], dx
    jmp rz_xfer
.single:
    cmp byte [rz_op], 0
    jne .write
    call disk_read
    clc
    ret
.write:
    call rz_write
    mov cx, 1
    ret

; EAX=LBA, ES:BX=buffer, CX=sectors: writes them all; CF on a failed write.
rz_put:
    push ecx
    push edx
    movzx edx, cx
.more:
    test edx, edx
    jz .ok
    mov cx, dx
    call rz_write_n
    jc .bad
    movzx ecx, cx
    sub edx, ecx
    add eax, ecx
    shl cx, 9
    add bx, cx
    jmp .more
.ok:
    pop edx
    pop ecx
    clc
    ret
.bad:
    pop edx
    pop ecx
    stc
    ret

; EAX=LBA, ES:BX=sector; CF on a failed write (disk_status).
rz_write:
    mov byte [disk_op], 1
    call disk_read
    mov byte [disk_op], 0
    cmp byte [disk_status], 0
    je .ok
    stc
    ret
.ok:
    clc
    ret

; EAX=running CRC-32/IEEE, DS:SI, CX bytes (cv_crc without init/final).
rz_crc_step:
    push edx
.byte:
    xor al, [si]
    inc si
    mov dl, 8
.bit:
    shr eax, 1
    jnc .plain
    xor eax, 0xedb88320
.plain:
    dec dl
    jnz .bit
    loop .byte
    pop edx
    ret

rz_crc dd 0
rz_target dd 0
rz_left dd 0
rz_batch dw 1
rz_op db 0
align 4, db 0
rz_dap db 16,0
    dw 1,0,0
    dq 0
rz_message db 'Completing an interrupted disk resize...',13,10,0
