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
%define RZ_HDR cluster
%define RZ_REC cluster+512
%define RZ_DAT cluster+1024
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
    mov dword [rz_crc], -1
    xor ebp, ebp
.crc:
    cmp ebp, [RZ_HDR+104]
    jae .crc_end
    mov eax, ebp
    mov bx, RZ_DAT
    call rz_journal
    jc .done
    mov eax, [rz_crc]
    mov si, RZ_DAT
    mov cx, 512
    call rz_crc_step
    mov [rz_crc], eax
    inc ebp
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
    mov edx, [RZ_REC+bx]
    mov ecx, [RZ_REC+bx+4]
    mov ebp, [RZ_REC+bx+8]
.copy:
    test ecx, ecx
    jz .next
    mov eax, ebp
    mov bx, RZ_DAT
    call rz_journal
    jc .done
    mov eax, edx
    call rz_write
    jc .done
    inc ebp
    inc edx
    dec ecx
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

; EAX=journal sector, ES:BX=buffer; CF when outside the runs.
rz_journal:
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
    add eax, [si]
    call disk_read
    pop si
    pop ecx
    clc
    ret
.outside:
    pop si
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
rz_message db 'Completing an interrupted disk resize...',13,10,0
