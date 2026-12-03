; fx-bc DOS-9. One physical-DOS boot, after the previous VMM shut down.
; DOSBOOT.CFG is a dedicated 512-byte loader configuration file, never a
; sector of a mounted native filesystem here. Consume and read back BEFORE
; exposing the disk to DOS. A failed consume cannot enter DOS.
dosboot_select:
    mov byte [dosboot_selected], 0
    ; A moving/native generation must enter the primary bridge's mount
    ; recovery before any direct real-mode access or one-shot consume write.
    cmp byte [layout_no_fallback], 0
    jne .done
    cmp byte [fat_type], 32
    jne .done
    cmp byte [cv_active], 0
    jne .done
    mov eax, [system_cluster]
    mov si, dosboot_name
    call directory_find
    jc .done
    test byte [found_attr], 0x18
    jnz .done
    cmp dword [found_size], 512
    jne .done
    push eax
    call cluster_read
    mov si, cluster
    mov di, dosboot_armed
    mov cx, 16
    repe cmpsb
    pop eax
    jne .done
    sub eax, 2
    movzx ecx, byte [cluster_sectors]
    mul ecx
    add eax, [data_lba]
    mov [dosboot_lba], eax
    mov byte [cluster+8], '0'
    mov bx, cluster
    mov byte [disk_op], 1
    call disk_read
    mov byte [disk_op], 0
    cmp byte [disk_status], 0
    jne .done
    call disk_read
    mov si, cluster
    mov di, dosboot_consumed
    mov cx, 16
    repe cmpsb
    jne .done
    ; A reset after an incomplete native shutdown must return through the
    ; GUI's existing ScanDisk path, never give a dirty C: to real-mode DOS.
    mov eax, [fat_lba]
    mov bx, sector
    call disk_read
    mov eax, [sector+4]
    and eax, 0x0c000000         ; FAT32 clean shutdown + no hard I/O error
    cmp eax, 0x0c000000
    jne .done
    mov byte [dosboot_selected], 1
.done:
    ret

dosboot_enter:
    ; ESC cancels an already-consumed one-shot; next boot is always GUI.
    mov ah, 1
    int 0x16
    jz .load
    xor ah, ah
    int 0x16
    cmp al, 27
    je .cancel
.load:
    mov eax, [system_cluster]
    mov si, dosboot_directory
    call directory_find
    jc .error
    test byte [found_attr], 0x10
    jz .error
    mov si, dosboot_kernel
    call directory_find
    jc .error
    test byte [found_attr], 0x18
    jnz .error
    cmp dword [found_size], 1024
    jb .error
    cmp dword [found_size], 0x1fa00 ; final extent 00600h..20000h
    ja .error
    push eax
    ; Above the loader scratch this path uses (it ends at 3E000h). The VBE
    ; capture of the kernel path (3E000h..46040h, video_select) is never
    ; written on this path: dosboot_enter runs before it and does not return.
    mov eax, 0x40000
    mov edx, 0x61000            ; staging plus a separate 4 KiB initial stack
    call extent_ram
    jc .error
    mov eax, 0x600
    mov edx, [found_size]
    add edx, eax
    call extent_ram
    jc .error
    pop eax
    call file_open
    mov ecx, [file_size]
    mov [dosboot_size], ecx
    mov ax, 0x4000
    mov fs, ax
    xor di, di
.byte:
    push ecx
    call file_getc
    pop ecx
    jc .error
    mov [fs:di], al
    inc di
    jnz .next
    mov ax, fs
    add ax, 0x1000
    mov fs, ax
.next:
    dec ecx
    jnz .byte
    xor ax, ax
    mov fs, ax
    mov ax, 3                  ; normal BIOS text, no protected-mode driver
    int 0x10
    mov si, dosboot_trampoline
    mov di, 0x500
    mov cx, dosboot_trampoline_end-dosboot_trampoline
    xor ax, ax
    mov es, ax
    rep movsb
    mov ecx, [dosboot_size]
    mov bl, [B(boot_drive)]
    mov bh, 0xc7               ; unified kernel's physical startup selector
    cli
    jmp 0:0x500
.cancel:
    ret
.error:
    mov si, dosboot_error
    jmp fatal
dosboot_trampoline:
    mov ax, 0x4000
    mov ds, ax
    mov ax, 0x60
    mov es, ax
    xor si, si
    xor di, di
    cld
.copy:
    movsb
    test si, si
    jnz .count
    mov ax, ds
    add ax, 0x1000
    mov ds, ax
    mov ax, es
    add ax, 0x1000
    mov es, ax
.count:
    dec ecx
    jnz .copy
    ; K2043 pushes registers and invokes INT 10h before installing its own
    ; stack. The original 0000:7C00 stack is inside the loaded kernel!
    ; Use a verified 4 KiB stack beyond the maximum 5FA00h file end.
    mov ax, 0x6000
    mov ss, ax
    mov sp, 0x1000
    xor ax, ax
    mov ds, ax
    mov es, ax
    ; Not an UPX CONFIG record. The fork requires this cookie AND BH=C7h,
    ; then consumes it; ordinary DOS bootloaders leave BH unspecified.
    mov dword [0x5e2], 'CDOS'
    mov dword [0x5e6], 'REAL'
    sti
    jmp 0x60:0
dosboot_trampoline_end:
%if dosboot_trampoline_end-dosboot_trampoline > 0xe0
%error DOS boot relocator overlaps the FreeDOS boot configuration buffer
%endif
dosboot_name db 'DOSBOOT CFG'
dosboot_directory db 'DOS        '
dosboot_kernel db 'KERNEL  SYS'
dosboot_armed db 'CDOSB0011DOSBOOT'
dosboot_consumed db 'CDOSB0010DOSBOOT'
dosboot_error db 'L:DOSBOOT',0
dosboot_selected db 0
dosboot_size dd 0
dosboot_lba dd 0
