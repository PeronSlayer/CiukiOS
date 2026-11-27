video_select:
    mov dword [B(display)+ciuki_boot_display.tag], CBI_DISPLAY_TAG
    mov dword [B(display)+ciuki_boot_display.size], ciuki_boot_display_size
    mov dword [B(vbe_ctrl)], 'VBE2'
    mov di, B(vbe_ctrl)
    mov ax, 0x4f00
    int 0x10
    cmp ax, 0x004f
    jne .text
    cmp dword [B(vbe_ctrl)], 'VESA'
    jne .text
    cmp word [B(vbe_ctrl)+4], 0x0200
    jb .text
    or dword [B(flags)], CBI_F_VBE_CTRL_VALID
    call display_controller_copy
    call display_ddc_read
    call display_panel_read
    mov ax, [B(vbe_ctrl)+16]
    mov fs, ax
    mov si, [B(vbe_ctrl)+14]
    xor bx, bx
.list:
    call progress_check
    jc .text
    cmp si, 65534
    ja .text
    mov ax, [fs:si]
    cmp ax, 0xffff
    je .inventory
    cmp bx, 1024
    jae .text
    mov [mode_list+bx], ax
    add si, 2
    add bx, 2
    jmp .list
.inventory:
    mov [mode_bytes], bx
    mov byte [desktop_linear], 0
    mov byte [validate_windowed], 0
    xor bp, bp
.mode:
    call progress_check
    jc .text
    cmp bp, [mode_bytes]
    jae .windowed
    mov cx, [ds:mode_list+bp]
    mov [candidate_mode], cx
    mov word [ds:mode_scores+bp], 0xffff
    push bp
    call mode_query
    jc .reject
    ; DOS inventory is independent of desktop LFB admission/ranking.
    xor dx, dx
    call display_mode_copy
    call mode_validate
    jc .reject
    mov byte [desktop_linear], 1
    call mode_rank
    pop bp
    mov [ds:mode_scores+bp], ax
    jmp .next
.reject:
    mov si, video_reject
    call print
.skip:
    pop bp
.next:
    add bp, 2
    jmp .mode
.windowed:
    ; fx-vesaddx: a VBE 2.0+ adapter without any linear mode.
    ; Export its packed windowed modes with
    ; linear=0 and stay in text mode: the kernel's VESA driver sets one and
    ; presents through the bank window. With a linear mode nothing changes.
    cmp byte [desktop_linear], 0
    jne .pick
    mov byte [validate_windowed], 1
    xor bp, bp
.wmode:
    call progress_check
    jc .text
    cmp bp, [mode_bytes]
    jae .text
    mov cx, [ds:mode_list+bp]
    mov [candidate_mode], cx
    push bp
    call mode_query
    jc .wskip
    call mode_validate
    jc .wskip
    xor dx, dx
    call display_mode_copy
.wskip:
    pop bp
    add bp, 2
    jmp .wmode
.pick:
    xor bx, bx
    mov dx, 0xffff
    mov bp, 0xffff
.best:
    call progress_check
    jc .text
    cmp bx, [mode_bytes]
    jae .try
    cmp [mode_scores+bx], dx
    jae .not_best
    mov dx, [mode_scores+bx]
    mov bp, bx
.not_best:
    add bx, 2
    jmp .best
.try:
    call progress_check
    jc .text
    cmp bp, 0xffff
    je .text
    mov word [ds:mode_scores+bp], 0xffff
    mov cx, [ds:mode_list+bp]
    mov [candidate_mode], cx
    call mode_query
    jc .set_reject
    call mode_validate
    jc .set_reject
    ; Preserve the validated pre-set info to detect changed geometry/masks.
    mov si, mode_buffer
    mov di, B(vbe_mode_info)
    mov cx, 256
    rep movsb
    mov bx, [candidate_mode]
    or bx, 0x4000
    mov ax, 0x4f02
    int 0x10
    cmp ax, 0x004f
    jne .set_reject
    mov ax, 0x4f03
    int 0x10
    cmp ax, 0x004f
    jne .set_reject
    test bx, 0x4000
    jz .set_reject
    and bx, 0x3fff
    cmp bx, [candidate_mode]
    jne .set_reject
    call mode_query
    jc .set_reject
    call mode_validate
    jc .set_reject
    ; Geometry, bpp, pitch, masks and base must agree with the selected mode.
    mov si, mode_buffer+16
    mov di, B(vbe_mode_info)+16
    mov cx, 49
    repe cmpsb
    jne .set_reject
    mov eax, [mode_buffer+40]
    mov [B(fb_phys)], eax
    mov eax, [valid_pitch]
    mov [B(fb_pitch)], eax
    mov eax, [mode_buffer+18]
    mov [B(fb_width)], eax
    mov al, [mode_buffer+25]
    mov [B(fb_bpp)], al
    mov si, [mask_offset]
    add si, mode_buffer
    mov di, B(fb_red_size)
    mov cx, 7
    rep movsb
    cmp byte [B(fb_bpp)], 8
    jne .active
    mov di, B(fb_red_size)
    mov cx, 7
    xor al, al
    rep stosb
    call display_palette_set
    jc .set_reject
.active:
    mov dx, 1 ; keep the boot mode even if the table was full
    call display_mode_copy
    mov ax, [candidate_mode]
    mov [B(vbe_mode)], ax
    jmp .edid
.set_reject:
    mov si, video_reject
    call print
    jmp .pick
.text:
    mov ax, 3
    int 0x10
    or dword [B(flags)], CBI_F_TEXT_MODE
    mov di, B(fb_phys)
    mov cx, 22
    xor ax, ax
    rep stosb
    mov di, B(vbe_mode_info)
    mov cx, 256
    rep stosb
.edid:
    ret

; VBE/DDC has no controller-count field. Try primary and three secondary
; units; three attempts per block. Bad capability replies do not hide a
; working EDID read (firmware compatibility). Preserve our segment state.
display_ddc_read:
    mov word [ddc_port], 0
.port:
    call progress_check
    jc .none
    push ds
    push es
    push fs
    push gs
    push bp
    xor ax, ax
    mov es, ax
    xor di, di
    mov ax, 0x4f15
    xor bx, bx
    mov cx, [ddc_port]
    int 0x10
    pop bp
    pop gs
    pop fs
    pop es
    pop ds
    mov word [ddc_block], 0
    mov word [ddc_target], B(edid)
    call .read
    jc .next_port
    cmp dword [B(edid)], 0xffffff00
    jne .next_port
    cmp dword [B(edid)+4], 0x00ffffff
    jne .next_port
    cmp byte [B(edid)+18], 1
    jne .next_port
    cmp byte [B(edid)+19], 4
    ja .next_port
    or dword [B(flags)], CBI_F_EDID_VALID
    mov dword [B(edid_blocks)], 1
    movzx eax, word [ddc_port]
    mov [B(edid_port)], eax
.extension:
    mov ax, [ddc_block]
    inc ax
    movzx dx, byte [B(edid)+126]
    cmp ax, dx
    ja .done
    cmp ax, CBI_EDID_BLOCKS
    jae .done
    mov [ddc_block], ax
    dec ax
    shl ax, 7
    add ax, B(edid_extensions)
    mov [ddc_target], ax
    call .read
    jc .done
    inc dword [B(edid_blocks)]
    jmp .extension
.next_port:
    inc word [ddc_port]
    cmp word [ddc_port], 4
    jb .port
.none:
    and dword [B(flags)], ~CBI_F_EDID_VALID
    mov di, B(edid)
    mov cx, 128
    xor ax, ax
    rep stosb
.done:
    ret
.read:
    mov word [ddc_attempts], 3
.retry:
    call progress_check
    jc .failed
    mov di, [ddc_target]
    mov cx, 128
    xor ax, ax
    rep stosb
    push ds
    push es
    push fs
    push gs
    push bp
    mov ax, 0x4f15
    mov bx, 1
    mov cx, [ddc_port]
    mov dx, [ddc_block]
    mov di, [ddc_target]
    int 0x10
    pop bp
    pop gs
    pop fs
    pop es
    pop ds
    cld
    cmp ax, 0x004f
    jne .again
    mov si, [ddc_target]
    mov cx, 128
    xor al, al
.checksum:
    add al, [si]
    inc si
    loop .checksum
    test al, al
    jnz .again
    cmp word [ddc_block], 0
    jne .valid
    cmp dword [B(edid)], 0xffffff00
    jne .again
    cmp dword [B(edid)+4], 0x00ffffff
    jne .again
    cmp byte [B(edid)+18], 1
    jne .again
    cmp byte [B(edid)+19], 4
    jbe .valid
.again:
    dec word [ddc_attempts]
    jnz .retry
.failed:
    ; Clear partially returned data: an extension with a corrupt checksum
    ; must not later be mistaken for a copied block.
    mov di, [ddc_target]
    mov cx, 128
    xor ax, ax
    rep stosb
    stc
    ret
.valid:
    clc
    ret
ddc_port dw 0
ddc_block dw 0
ddc_target dw 0
ddc_attempts dw 0

; X.Org VBEReadPanelID: optional VBE/FP 4F11/01, first two words are
; panel dimensions. The kernel determines active routing from chip state.
display_panel_read:
    call progress_check
    jc .done
    mov di, mode_buffer
    mov cx, 32
    xor ax, ax
    rep stosb
    push ds
    push es
    push fs
    push gs
    push bp
    mov ax, 0x4f11
    mov bx, 1
    xor cx, cx
    xor dx, dx
    mov di, mode_buffer
    int 0x10
    pop bp
    pop gs
    pop fs
    pop es
    pop ds
    cld
    cmp ax, 0x004f
    jne .done
    mov ax, [mode_buffer]
    mov dx, [mode_buffer+2]
    cmp ax, 320
    jb .done
    cmp ax, 4096
    ja .done
    cmp dx, 200
    jb .done
    cmp dx, 4096
    ja .done
    mov [B(panel_width)], ax
    mov [B(panel_height)], dx
    mov dword [B(panel_source)], 1 ; CBI_PANEL_VBE, active state unknown
.done:
    ret

mode_query:
    mov di, mode_buffer
    mov cx, 256
    xor ax, ax
    rep stosb
    mov cx, [candidate_mode]
    mov di, mode_buffer
    mov ax, 0x4f01
    int 0x10
    cmp ax, 0x004f
    jne .bad
    clc
    ret
.bad:
    stc
    ret

mode_validate:
    cmp byte [mode_buffer+24], 1
    jne .bad
    mov ax, [mode_buffer]
    cmp byte [validate_windowed], 0
    jne .window
    and ax, 0x91
    cmp ax, 0x91
    jne .bad
    jmp .attributes_ok
.window:
    ; Supported, graphics, VGA-compatible window (D6 clear); window A
    ; relocatable, readable and writable at A000h (VBE 3.0, function 01h).
    and ax, 0x51
    cmp ax, 0x11
    jne .bad
    mov al, [mode_buffer+2]
    and al, 7
    cmp al, 7
    jne .bad
    cmp word [mode_buffer+8], 0xa000
    jne .bad
    mov ax, [mode_buffer+4]
    test ax, ax
    jz .bad
    cmp [mode_buffer+6], ax
    jb .bad
    cmp word [mode_buffer+6], 64
    ja .bad
.attributes_ok:
    mov al, [mode_buffer+25]
    cmp al, 32
    je .direct
    cmp al, 24
    je .direct
    cmp al, 16
    je .direct
    cmp al, 15
    je .direct
    cmp al, 8
    jne .bad
    cmp byte [mode_buffer+27], 4
    jne .bad
    jmp .pitch
.direct:
    cmp byte [mode_buffer+27], 6
    jne .bad
.pitch:
    mov bx, 16
    mov word [mask_offset], 31
    cmp byte [validate_windowed], 0
    jne .vbe2 ; the windowed pitch and masks, also on VBE 3.0
    cmp word [B(vbe_ctrl)+4], 0x0300
    jb .vbe2
    mov bx, 50
    mov word [mask_offset], 54
.vbe2:
    movzx eax, word [mode_buffer+bx]
    test eax, eax
    jz .bad
    mov [valid_pitch], eax
    movzx ecx, word [mode_buffer+18]
    test ecx, ecx
    jz .bad
    movzx edx, byte [mode_buffer+25]
    add edx, 7
    shr edx, 3
    imul ecx, edx
    cmp eax, ecx
    jb .bad
    movzx ecx, word [mode_buffer+20]
    test ecx, ecx
    jz .bad
    mul ecx
    test edx, edx
    jnz .bad
    movzx ecx, word [B(vbe_ctrl)+18]
    shl ecx, 16
    cmp eax, ecx
    ja .bad
    cmp byte [validate_windowed], 0
    jne .no_base
    mov edx, [mode_buffer+40]
    test edx, edx
    jz .bad
    add edx, eax
    jc .bad
.no_base:
    cmp byte [mode_buffer+25], 8
    je .palette
    mov si, [mask_offset]
    add si, mode_buffer
    xor ebx, ebx ; Accumulated masks.
    mov bp, 4
.mask:
    movzx eax, byte [si]
    mov cl, [si+1]
    test eax, eax
    jnz .nonzero
    cmp bp, 1 ; Reserved component may have zero width.
    jne .bad
    jmp .mask_next
.nonzero:
    cmp eax, 8 ; integer presenter supports components up to eight bits
    ja .bad
    movzx edx, cl
    add edx, eax
    movzx edi, byte [mode_buffer+25]
    cmp edi, 15
    jne .mask_bits
    inc edi
.mask_bits:
    cmp edx, edi
    ja .bad
    push cx
    mov cl, al
    mov eax, -1
    cmp cl, 32
    je .full
    mov eax, 1
    shl eax, cl
    dec eax
.full:
    pop cx
    shl eax, cl
    test ebx, eax
    jnz .bad
    or ebx, eax
.mask_next:
    add si, 2
    dec bp
    jnz .mask
    clc
    ret
.palette:
    clc
    ret
.bad:
    stc
    ret

mode_rank:
    cmp byte [mode_buffer+25], 15 ; DOS-only format
    je .none
    test dword [B(flags)], CBI_F_SAFE_MODE
    jnz .resolution
    mov ax, [candidate_mode]
    cmp ax, [preferred_mode]
    je .preferred
.resolution:
    mov ax, [mode_buffer+18]
    mov dx, [mode_buffer+20]
    xor bx, bx
    cmp ax, 1024
    jne .r800
    cmp dx, 768
    jne .none
    mov bx, 1
    test dword [B(flags)], CBI_F_SAFE_MODE
    jz .bpp
    mov bx, 5
    jmp .bpp
.r800:
    cmp ax, 800
    jne .r640
    cmp dx, 600
    jne .none
    mov bx, 3
    jmp .bpp
.r640:
    cmp ax, 640
    jne .none
    cmp dx, 480
    jne .none
    mov bx, 5
    test dword [B(flags)], CBI_F_SAFE_MODE
    jz .bpp
    mov bx, 1
.bpp:
    mov al, [mode_buffer+25]
    cmp al, 32
    je .rank
    cmp al, 24
    je .second
    add bx, 20
    cmp al, 16
    je .rank
    add bx, 10
    jmp .rank
.second:
    inc bx
.rank:
    mov ax, bx
    ret
.none:
    mov ax, 0xffff
    ret
.preferred:
    xor ax, ax
    ret
video_reject db 'L:VBE_SKIP',13,10,0
candidate_mode dw 0
mode_bytes dw 0
valid_pitch dd 0
mask_offset dw 0
validate_windowed db 0
desktop_linear db 0

; RGB332, matching ciuki/indexed_palette.h. Six-bit DAC B/G/R/unused.
display_palette_set:
    pusha
    mov di, mode_palette
    xor bx, bx
.entry:
    mov ax, bx
    and al, 3
    mov cl, 21
    mul cl
    stosb
    mov ax, bx
    shr ax, 2
    and al, 7
    mov cl, 9
    mul cl
    stosb
    mov ax, bx
    shr ax, 5
    mul cl
    stosb
    xor al, al
    stosb
    inc bx
    cmp bx, 256
    jb .entry
    push ds
    push es
    push fs
    push gs
    mov ax, 0x4f09
    xor bx, bx
    mov cx, 256
    xor dx, dx
    mov di, mode_palette
    int 0x10
    pop gs
    pop fs
    pop es
    pop ds
    cld
    cmp ax, 0x004f
    jne .bad
    popa
    clc
    ret
.bad:
    popa
    stc
    ret

; DOS packed/indexed inventory includes banked-only modes. Desktop ranking
; still runs mode_validate independently and accepts only its validated LFBs.
; DX=1 keeps the actual boot mode in a full table (last slot replacement).
display_mode_copy:
    pusha
    mov [dos_inventory_keep], dx
    cmp byte [mode_buffer+24], 1
    jne .done
    mov ax, [mode_buffer]
    and ax, 0x19 ; supported colour graphics; LFB is optional for DOS
    cmp ax, 0x19
    jne .done
    mov al, [mode_buffer+25]
    cmp al, 8
    je .indexed
    cmp al, 15
    je .direct
    cmp al, 16
    je .direct
    cmp al, 24
    je .direct
    cmp al, 32
    jne .done
.direct:
    cmp byte [mode_buffer+27], 6
    jne .done
    jmp .layout
.indexed:
    cmp byte [mode_buffer+27], 4
    jne .done
.layout:
    mov bx, 16
    test word [mode_buffer], 0x80
    jz .pitch
    cmp dword [mode_buffer+40], 0
    je .done
    cmp word [B(vbe_ctrl)+4], 0x300
    jb .pitch
    mov bx, 50
.pitch:
    movzx eax, word [mode_buffer+bx]
    mov [dos_inventory_pitch], ax
    movzx ecx, byte [mode_buffer+25]
    add ecx, 7
    shr ecx, 3
    movzx ebx, word [mode_buffer+18]
    imul ecx, ebx
    cmp eax, ecx
    jb .done
    movzx ecx, word [mode_buffer+20]
    mul ecx
    test edx, edx
    jnz .done
    movzx ecx, word [B(vbe_ctrl)+18]
    shl ecx, 16
    cmp eax, ecx
    ja .done
    cmp word [candidate_mode], 0x100
    jb .done
    cmp word [candidate_mode], 0x200
    jae .done
    cmp word [mode_buffer+18], 320
    jb .done
    cmp word [mode_buffer+18], 2048
    ja .done
    cmp word [mode_buffer+20], 200
    jb .done
    cmp word [mode_buffer+20], 2048
    ja .done
    mov bx, [B(display)+ciuki_boot_display.mode_count]
    mov di, B(display)+ciuki_boot_display.modes
    mov cx, bx
    mov ax, [candidate_mode]
.find:
    jcxz .new
    cmp [di], ax
    je .write
    add di, 12
    loop .find
.new:
    cmp bx, CBI_DISPLAY_MAX
    jb .append
    cmp word [dos_inventory_keep], 0
    je .done
    sub di, 12
    jmp .write
.append:
    inc dword [B(display)+ciuki_boot_display.mode_count]
.write:
    mov [di], ax
    ; fx-vbefull: the firmware's complete ModeInfoBlock of this table entry,
    ; at VBE_CAPTURE_SEG:(entry index * 256). The kernel copies the blocks
    ; before it reclaims the loader extent (core/vbe_firmware.c) and the DOS
    ; VM answers VBE 4F01h from them. Every entry below mode_count is
    ; written here together with its 12-byte record, so the scratch needs no
    ; initial fill.
    push di
    mov ax, di
    sub ax, B(display)+ciuki_boot_display.modes
    mov bl, 12
    div bl
    mov ah, al
    xor al, al
    mov di, ax
    push es
    push word VBE_CAPTURE_SEG
    pop es
    mov si, mode_buffer
    mov cx, 128
    rep movsw
    pop es
    pop di
    mov eax, [mode_buffer+18]
    mov [di+2], eax
    movzx ax, byte [mode_buffer+25]
    mov [di+6], ax
    mov ax, [dos_inventory_pitch]
    mov [di+8], ax
    xor ax, ax
    test word [mode_buffer], 0x80
    jz .banked
    inc ax
.banked:
    mov [di+10], ax ; linear=0/1, green_size=0
    ; fx-hlplay round 5: green_size is the green mask size of a direct-colour
    ; mode (VBE ModeInfoBlock GreenMaskSize, offset 33; LinGreenMaskSize,
    ; offset 56, for a linear mode of VBE 3.0+: the fields fbdev_mode_decode
    ; reads). It tells a 1:5:5:5 16-bit mode from a 5:6:5 one before it is set.
    cmp byte [mode_buffer+27], 6
    jne .done
    mov bx, 33
    test al, al
    jz .green
    cmp word [B(vbe_ctrl)+4], 0x300
    jb .green
    mov bx, 56
.green:
    mov al, [mode_buffer+bx]
    mov [di+11], al
.done:
    popa
    ret
dos_inventory_pitch dw 0
dos_inventory_keep dw 0

display_controller_copy:
    movzx eax, word [B(vbe_ctrl)+4]
    mov [B(display)+ciuki_boot_display.vbe_version], eax
    movzx eax, word [B(vbe_ctrl)+18]
    shl eax, 16
    mov [B(display)+ciuki_boot_display.vram_bytes], eax
    mov eax, [B(vbe_ctrl)+6]
    mov di, B(display)+ciuki_boot_display.oem
    call display_string_copy
    mov eax, [B(vbe_ctrl)+22]
    mov di, B(display)+ciuki_boot_display.vendor
    call display_string_copy
    mov eax, [B(vbe_ctrl)+26]
    mov di, B(display)+ciuki_boot_display.product
    call display_string_copy
    ; fx-vbefull: OemProductRevPtr (VbeInfoBlock offset 30), the one string
    ; boot_info has no field for, beside the captured mode blocks.
    push es
    push word VBE_CAPTURE_SEG
    pop es
    mov eax, [B(vbe_ctrl)+30]
    mov di, VBE_CAPTURE_REVISION
    call display_string_copy
    xor al, al ; DI is unchanged for a null pointer: an empty string
    stosb
    pop es
    ret

; Convert a far pointer, bound it to real-mode memory and copy printable ASCII.
; Buffers were zeroed at entry, so truncation at 63 bytes remains terminated.
display_string_copy:
    push fs
    movzx edx, ax
    shr eax, 16
    shl eax, 4
    add eax, edx
    test eax, eax
    jz .done
    cmp eax, 0x100000
    jae .done
    mov edx, eax
    and dx, 15
    mov si, dx
    shr eax, 4
    mov fs, ax
    mov cx, 63
.copy:
    cmp byte [fs:si], 0
    je .done
    mov al, [fs:si]
    cmp al, 32
    jb .sanitize
    cmp al, 126
    jbe .store
.sanitize:
    mov al, '?'
.store:
    stosb
    inc si
    ; Check the actual normalized segment + offset against the 1 MiB end.
    mov ax, fs
    movzx eax, ax
    shl eax, 4
    movzx ebx, si
    add eax, ebx
    cmp eax, 0x100000
    jae .done
    loop .copy
.done:
    pop fs
    ret
