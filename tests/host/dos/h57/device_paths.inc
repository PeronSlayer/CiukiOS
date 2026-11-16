; fx-dosquakeL: genuine CiukiDOS dispatcher, FCB and EXEC checks. GPL-2.0-only.
device_paths:
    mov dx, device_directory
    DOS 0x3900
    EXPECT jnc
    mov word [device_cursor], device_names
.path:
    mov bx, [device_cursor]
    mov dx, [bx]
    test dx, dx
    jz .fcb
    mov [device_path], dx
    DOS 0x3d02
    EXPECT jnc
    call device_close
    mov si, [device_path]
    mov bx, 0x42
    xor cx, cx
    mov dx, 0x11
    DOS 0x6c00
    EXPECT jnc
    ; K2043's local DeviceOpenSft leaves CX unchanged on legacy 6Ch.
    call device_close
    mov si, [device_path]
    mov bx, 0x42
    xor cx, cx
    mov dx, 0x12
    DOS 0x716c
    EXPECT jnc
    cmp cx, 1
    EXPECT je
    call device_close
    mov dx, [device_path]
    DOS 0x4300
    EXPECT jc
    cmp ax, 2
    EXPECT je
    mov dx, [device_path]
    xor bx, bx
    DOS 0x7143
    EXPECT jc
    cmp ax, 2
    EXPECT je
    mov dx, buffer2
    DOS 0x1a00
    mov dx, [device_path]
    xor cx, cx
    DOS 0x4e00
    EXPECT jnc
    cmp byte [buffer2+21], 0x40
    EXPECT je
    cmp dword [buffer2+26], 0
    EXPECT je
    DOS 0x4f00
    EXPECT jc
    cmp ax, 18
    EXPECT je
    mov dx, [device_path]
    xor cx, cx
    mov si, 1
    mov di, buffer2
    DOS 0x714e
    EXPECT jnc
    mov [device_search], ax
    cmp dword [buffer2], 0x40
    EXPECT je
    cmp dword [buffer2+0x20], 0
    EXPECT je
    mov bx, [device_search]
    mov si, 1
    mov di, buffer2
    DOS 0x714f
    EXPECT jc
    cmp ax, 18
    EXPECT je
    mov bx, [device_search]
    DOS 0x71a1
    EXPECT jnc
    add word [device_cursor], 2
    jmp .path
.fcb:
    mov dx, device_directory
    DOS 0x3b00
    EXPECT jnc
    mov dx, buffer2
    DOS 0x1a00
    mov dx, device_fcb
    DOS 0x1100
    cmp al, 0
    EXPECT je
    mov dx, device_fcb
    DOS 0x1200
    cmp al, 0xff
    EXPECT je
    mov ax, 0x1b00             ; allocation query, not redirector 111Bh
    int 0x21
    push cs
    pop ds
    test al, al
    EXPECT jnz
    mov dx, root
    DOS 0x3b00
    EXPECT jnc
    mov dx, device_missing
    xor cx, cx
    DOS 0x4e00
    EXPECT jc
    cmp ax, 3
    EXPECT je
    mov dx, device_missing
    DOS 0x3d02
    EXPECT jnc
    call device_close
    mov si, device_missing
    mov bx, 0x42
    xor cx, cx
    mov dx, 1
    DOS 0x6c00
    EXPECT jnc
    call device_close
    mov si, device_missing
    mov bx, 0x42
    xor cx, cx
    mov dx, 1
    DOS 0x716c
    EXPECT jnc
    call device_close
    ; FreeCOM LOADHIGH deliberately executes this invalid filename. The
    ; subsequent valid EXEC must still receive its own name, tail and env.
    mov dx, device_invalid
    call device_exec
    EXPECT jc
    cmp ax, 2
    EXPECT je
    mov dx, device_program
    call device_exec
    EXPECT jnc
    DOS 0x4d00
    cmp ax, 37
    EXPECT je
    mov dx, 0x80             ; restore the default DTA for the LFN battery
    DOS 0x1a00
    mov si, device_pass
    call puts
    ret
device_close:
    mov bx, ax
    DOS 0x4400
    EXPECT jnc
    test dx, 0x80
    EXPECT jnz
    DOS 0x3e00
    EXPECT jnc
    ret
device_exec:
    mov ax, cs
    mov [device_params+4], ax
    mov [device_params+8], ax
    mov [device_params+12], ax
    add ax, (device_env - $$ + 0x100) >> 4
    mov [device_params], ax
    mov bx, device_params
    push ds
    push es
    mov word [cs:step], __LINE__
    mov ax, 0x4b00
    stc
    int 0x21
    mov [cs:result], ax
    pop es
    pop ds
    ret
device_exec_child:
    cmp byte [0x80], device_tail_end-device_tail-1
    jne .bad
    mov si, 0x81
    mov di, device_tail+1
    mov cx, device_tail_end-device_tail
    repe cmpsb
    jne .bad
    mov ax, [0x2c]
    test ax, ax
    jz .bad
    mov es, ax
    xor di, di
    mov si, device_env
    mov cx, device_env_end-device_env
    repe cmpsb
    jne .bad
    mov ax, 0x4c25
    int 0x21
.bad:
    mov ax, 0x4c63
    int 0x21
device_directory db 'C:\DEVTEST',0
device_root db 'NUL',0
device_nested db 'C:\DEVTEST\NUL.txt',0
device_readonly db 'D:\NUL',0
device_missing db 'C:\NO_PARENT\NUL',0
device_names dw device_root,device_nested,device_readonly,0
device_invalid db ';=/',0
device_program db 'C:\LFN.COM',0
device_path dw 0
device_cursor dw 0
device_search dw 0
device_fcb db 0,'NUL     TXT'
    times 25 db 0
device_params dw 0,device_tail,0,0x5c,0,0x6c,0
device_tail db device_tail_end-device_tail-1
    db ' @quake layout 1'
device_tail_end db 13
align 16
device_env db 'COMSPEC=C:\COMMAND.COM',0,'PATH=C:\;C:\IT',0,'TEMP=C:\TEMP',0,0
device_env_end:
    dw 1
    db 'C:\LFN.COM',0
device_pass db 'H57 device-paths-exec PASS',13,10,0
