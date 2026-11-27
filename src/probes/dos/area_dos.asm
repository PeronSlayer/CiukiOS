; fx-area-selftest AREADOS.COM: the DOS program of the area self-test
; (docs/design/area-selftest.md, check dos.video_sb). Unlike the f3/f4 probes
; it needs no kernel controller: it runs to its end by itself, as a game does.
;  1. VGA mode 13h, 60 frames each drawn right after the vertical retrace
;     starts (3DAh bit 3), timed with the BIOS tick count; mode 03h back.
;  2. Sound Blaster from the BLASTER variable: DSP reset (AAh), version (E1h),
;     8 single-cycle 8-bit DMA blocks of 2048 bytes of silence (80h) at
;     11025 Hz (time constant 40h, command 14h), each ended by the DSP IRQ;
;     IRQ count and ticks. Speaker stays off (D3h): nothing is audible.
;  3. One line on standard output and exit code 0 (all frames and IRQs),
;     1 (an IRQ missing) or 2 (no Sound Blaster).
; The kernel's DOS VM records the DSP commands and the IRQ cadence
; ("[vm-audio] vm=<n> play_dma=", "[vm-audio] vm=<n> cadence blocks=") that
; the self-test's log predicates read. DSP, DMA and ISR routines are those of
; vm_play.asm (f4-05) without its mailbox. References: Creative "Sound
; Blaster Series Hardware Programming Guide" (DSP 14h, 40h, D3h, E1h, reset),
; Intel 8237A data sheet (channel mask/mode/flip-flop), IBM VGA Technical
; Reference (input status 1, 3DAh bit 3 vertical retrace).
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 0x100

%define FRAMES   60
%define BLOCKS   8
%define BLOCK    2048
%define TC_11025 165            ; 256 - 1000000/11025
%define TICKS_PER_BLOCK_MAX 9   ; 0.5 s: a block lasts 186 ms

start:
    cld
    xor ax, ax
    mov ds, ax                  ; DS = 0: IVT and the BIOS tick at 0040:006C; data through CS:
    ; ------------------------------------------------ 1. video
    mov ax, 0013h
    int 10h
    mov bx, [0x46C]
    mov [cs:t_video], bx
    mov cx, FRAMES
    xor bl, bl
.frame:
    call wait_retrace
    push cx
    mov ax, 0A000h
    mov es, ax
    xor di, di
    mov al, bl
    mov ah, bl
    mov cx, 32000
    rep stosw
    pop cx
    inc bl
    inc word [cs:frames]
    loop .frame
    mov ax, [0x46C]
    sub ax, [cs:t_video]
    mov [cs:video_ticks], ax
    mov ax, 0003h
    int 10h
    ; ------------------------------------------------ 2. Sound Blaster
    call parse_blaster
    call dsp_reset
    cmp al, 0AAh
    je .found
    mov byte [cs:exit_code], 2
    jmp report
.found:
    mov byte [cs:sb], 1
    mov al, 0E1h
    call dsp_write
    call dsp_read
    mov [cs:dsp_major], al
    call dsp_read
    mov [cs:dsp_minor], al
    call setup_buffer
    call install_isr
    mov al, 0D3h                ; speaker off: the data is silence anyway
    call dsp_write
    mov al, 40h
    call dsp_write
    mov al, TC_11025
    call dsp_write
    mov ax, [0x46C]
    mov [cs:t_sb], ax
    mov cx, BLOCKS
.block:
    push cx
    mov ax, [cs:irqs]
    mov [cs:want], ax
    inc word [cs:want]
    mov si, BLOCK - 1
    call dma_start8
    mov al, 14h                 ; 8-bit single-cycle DMA output
    call dsp_write
    mov ax, BLOCK - 1
    call dsp_write              ; AL = low byte
    mov al, ah
    call dsp_write
    mov bx, [0x46C]
.wait:
    cli
    mov ax, [cs:irqs]
    cmp ax, [cs:want]
    jae .got
    mov ax, [0x46C]
    sub ax, bx
    cmp ax, TICKS_PER_BLOCK_MAX
    jae .late
    sti
    hlt                         ; STI shadow covers HLT: the IRQ wakes it
    jmp .wait
.late:
    sti
    inc word [cs:missed]
.got:
    sti
    pop cx
    loop .block
    mov ax, [0x46C]
    sub ax, [cs:t_sb]
    mov [cs:sb_ticks], ax
    call remove_isr
    call dsp_reset
    cmp word [cs:missed], 0
    je report
    mov byte [cs:exit_code], 1

report:
    push cs
    pop ds
    mov dx, msg_frames
    call print
    mov ax, [frames]
    call print_number
    mov dx, msg_vticks
    call print
    mov ax, [video_ticks]
    call print_number
    mov dx, msg_sb
    call print
    xor ah, ah
    mov al, [sb]
    call print_number
    mov dx, msg_dsp
    call print
    xor ah, ah
    mov al, [dsp_major]
    call print_number
    mov dx, msg_dot
    call print
    xor ah, ah
    mov al, [dsp_minor]
    call print_number
    mov dx, msg_irqs
    call print
    mov ax, [irqs]
    call print_number
    mov dx, msg_missed
    call print
    mov ax, [missed]
    call print_number
    mov dx, msg_sticks
    call print
    mov ax, [sb_ticks]
    call print_number
    mov dx, msg_end
    call print
    mov ah, 4Ch
    mov al, [exit_code]
    int 21h

print:                          ; DS:DX '$'-terminated
    mov ah, 09h
    int 21h
    ret
print_number:                   ; AX unsigned decimal
    mov bx, 10
    xor cx, cx
.div:
    xor dx, dx
    div bx
    push dx
    inc cx
    test ax, ax
    jnz .div
.out:
    pop dx
    add dl, '0'
    mov ah, 02h
    int 21h
    loop .out
    ret

wait_retrace:                   ; until the next vertical retrace starts
    push ax
    push dx
    mov dx, 3DAh
.in:
    in al, dx
    test al, 8
    jnz .in                     ; inside a retrace: wait for its end
.out:
    in al, dx
    test al, 8
    jz .out
    pop dx
    pop ax
    ret

; ---------------------------------------------------------------- BLASTER (vm_play.asm)
parse_blaster:
    push es
    mov word [cs:sb_base], 220h
    mov byte [cs:irq], 7
    mov byte [cs:dma8], 1
    mov es, [cs:2Ch]            ; environment segment of this PSP
    xor di, di
.var:
    cmp byte [es:di], 0
    je .store
    mov si, blaster_name
    mov cx, 8
    push di
.cmp:
    mov al, [cs:si]
    cmp al, [es:di]
    jne .skip
    inc si
    inc di
    loop .cmp
    add sp, 2
    jmp .parse
.skip:
    pop di
.skip_var:
    cmp byte [es:di], 0
    je .after
    inc di
    jmp .skip_var
.after:
    inc di
    jmp .var
.parse:
    mov al, [es:di]
    inc di
    test al, al
    jz .store
    and al, 0DFh
    cmp al, 'A'
    je .base
    cmp al, 'I'
    je .irq
    cmp al, 'D'
    je .dma
    jmp .parse
.base:
    call read_number16
    mov [cs:sb_base], ax
    jmp .parse
.irq:
    call read_number10
    mov [cs:irq], al
    jmp .parse
.dma:
    call read_number10
    mov [cs:dma8], al
    jmp .parse
.store:
    pop es
    ret

read_number16:
    xor ax, ax
.digit:
    mov dl, [es:di]
    cmp dl, '0'
    jb .done
    cmp dl, '9'
    jbe .dec
    and dl, 0DFh
    cmp dl, 'A'
    jb .done
    cmp dl, 'F'
    ja .done
    sub dl, 'A' - 10
    jmp .add
.dec:
    sub dl, '0'
.add:
    shl ax, 4
    or al, dl
    inc di
    jmp .digit
.done:
    ret

read_number10:
    xor ax, ax
.digit:
    mov dl, [es:di]
    cmp dl, '0'
    jb .done
    cmp dl, '9'
    ja .done
    sub dl, '0'
    mov dh, 10
    mul dh
    add al, dl
    inc di
    jmp .digit
.done:
    ret

; ---------------------------------------------------------------- buffer (vm_play.asm)
setup_buffer:                   ; BLOCK bytes of 80h inside one 64 KiB DMA page
    mov ax, cs
    mov dx, ax
    mov cl, 12
    shr dx, cl
    mov cl, 4
    shl ax, cl
    add ax, dma_area
    adc dx, 0
    mov bx, ax
    add bx, BLOCK - 1
    mov cx, dx
    adc cx, 0
    cmp cx, dx
    je .ok
    mov dx, cx
    xor ax, ax
.ok:
    mov [cs:buf_lin], ax
    mov [cs:buf_lin + 2], dx
    mov bx, ax                  ; segment:offset of the linear address
    and bx, 15
    mov cl, 4
    shr ax, cl
    mov cl, 12
    shl dx, cl
    or ax, dx
    push es
    mov es, ax
    mov di, bx
    mov cx, BLOCK
    mov al, 80h
    rep stosb
    pop es
    ret

; ---------------------------------------------------------------- DSP, DMA (vm_play.asm)
dsp_write:                      ; AL
    push ax
    push cx
    push dx
    mov ah, al
    mov dx, [cs:sb_base]
    add dx, 0Ch
    mov cx, 0FFFFh
.wait:
    in al, dx
    test al, 80h
    jz .ready
    loop .wait
.ready:
    mov al, ah
    out dx, al
    pop dx
    pop cx
    pop ax
    ret

dsp_read:                       ; -> AL (FFh on timeout)
    push cx
    push dx
    mov dx, [cs:sb_base]
    add dx, 0Eh
    mov cx, 0FFFFh
.wait:
    in al, dx
    test al, 80h
    jnz .ready
    loop .wait
    mov al, 0FFh
    jmp .done
.ready:
    sub dx, 4
    in al, dx
.done:
    pop dx
    pop cx
    ret

dsp_reset:                      ; -> AL: the byte read after reset (AAh)
    push cx
    push dx
    mov dx, [cs:sb_base]
    add dx, 6
    mov al, 1
    out dx, al
    mov cx, 8
.delay:
    in al, dx
    loop .delay
    xor al, al
    out dx, al
    pop dx
    pop cx
    call dsp_read
    ret

dma_start8:                     ; SI = count-1, single transfer, read (48h)
    push ax
    push bx
    push dx
    mov bh, [cs:dma8]
    and bh, 3
    mov al, bh
    or al, 4
    out 0Ah, al                 ; mask the channel
    out 0Ch, al                 ; clear the flip-flop
    xor dx, dx
    mov dl, bh
    shl dl, 1                   ; address port
    mov ax, [cs:buf_lin]
    out dx, al
    mov al, ah
    out dx, al
    inc dx                      ; count port
    mov ax, si
    out dx, al
    mov al, ah
    out dx, al
    mov dl, bh
    xor bx, bx
    mov bl, dl
    mov dl, [cs:page8 + bx]
    mov al, [cs:buf_lin + 2]
    out dx, al                  ; page
    mov al, 48h
    or al, bl
    out 0Bh, al                 ; mode: single transfer, read, channel
    mov al, bl
    out 0Ah, al                 ; unmask
    pop dx
    pop bx
    pop ax
    ret

install_isr:
    cli
    mov al, [cs:irq]
    cmp al, 8
    jb .master
    add al, 70h - 8
    jmp .vector
.master:
    add al, 8
.vector:
    xor bh, bh
    mov bl, al
    shl bx, 1
    shl bx, 1
    mov [cs:vector_at], bx
    mov ax, [bx]
    mov [cs:old_vec], ax
    mov ax, [bx + 2]
    mov [cs:old_vec + 2], ax
    mov word [bx], isr
    mov [bx + 2], cs
    in al, 21h
    mov [cs:old_imr0], al
    in al, 0A1h
    mov [cs:old_imr1], al
    mov cl, [cs:irq]
    cmp cl, 8
    jae .slave
    mov ah, 1
    shl ah, cl
    not ah
    in al, 21h
    and al, ah
    out 21h, al
    jmp .done
.slave:
    sub cl, 8
    mov ah, 1
    shl ah, cl
    not ah
    in al, 0A1h
    and al, ah
    out 0A1h, al
    in al, 21h
    and al, 0FBh
    out 21h, al
.done:
    sti
    ret

remove_isr:
    cli
    mov bx, [cs:vector_at]
    mov ax, [cs:old_vec]
    mov [bx], ax
    mov ax, [cs:old_vec + 2]
    mov [bx + 2], ax
    mov al, [cs:old_imr0]
    out 21h, al
    mov al, [cs:old_imr1]
    out 0A1h, al
    sti
    ret

isr:
    push ax
    push dx
    inc word [cs:irqs]
    mov dx, [cs:sb_base]
    add dx, 0Eh
    in al, dx                   ; 8-bit acknowledge
    mov al, 20h
    cmp byte [cs:irq], 8
    jb .eoi
    out 0A0h, al
.eoi:
    out 20h, al
    pop dx
    pop ax
    iret

; ---------------------------------------------------------------- data
blaster_name db "BLASTER="
page8       db 87h, 83h, 81h, 82h
msg_frames  db "AREADOS frames=$"
msg_vticks  db " video_ticks=$"
msg_sb      db " sb=$"
msg_dsp     db " dsp=$"
msg_dot     db ".$"
msg_irqs    db " irqs=$"
msg_missed  db " missed=$"
msg_sticks  db " sb_ticks=$"
msg_end     db 13, 10, "$"
sb_base     dw 220h
irq         db 7
dma8        db 1
sb          db 0
dsp_major   db 0
dsp_minor   db 0
exit_code   db 0
frames      dw 0
video_ticks dw 0
sb_ticks    dw 0
t_video     dw 0
t_sb        dw 0
irqs        dw 0
want        dw 0
missed      dw 0
vector_at   dw 0
old_vec     dd 0
old_imr0    db 0
old_imr1    db 0
buf_lin     dd 0
dma_area:                       ; 2 x BLOCK: one BLOCK always fits in a 64 KiB page
