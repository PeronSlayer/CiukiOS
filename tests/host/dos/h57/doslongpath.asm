; fx-doslongpath: DOS programs in deep long-name folders, on the real
; CiukiDOS fork kernel and the live IFS (H57 harness, C: is the IFS drive).
; GPL-2.0-only.
;
; The owner's report (2026-11-28, update upd12w): Duke Nukem 3D in
; C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\DUKE3D
; (here on C:, there on D:). The 8.3 directory is 65 characters, the program
; path 76; DOS/4GW reads its own name from the environment and asks
; INT 21h AX=7160h CL=01h for its short path. Checks, in order:
;   owner     the tree with the owner's names (7139h), CD by the 65-character
;             8.3 path (3Bh), 47h, 7147h (the 77-character long directory),
;             7160h CL=00h/01h/02h on DUKE3D.EXE and on both full paths,
;             EXEC of the 76-character 8.3 path: the child reads its program
;             name after the environment as DOS/4GW does, asks 7160h CL=01h
;             and CL=02h for it and walks the MCB chain.
;   cds       the 67-byte CDS: a 66-character directory is current (47h
;             fills all 64 bytes of its buffer), a 67-character one is not
;             (3Bh and 713Bh fail with error 3).
;   exec      EXEC of 80-, 81- and 127-character 8.3 program paths with an
;             environment that leaves no paragraph slack: every child finds
;             its whole name and an intact MCB chain; a 128-character path
;             is refused with nothing written.
;   lfn260    MAX_PATH: 7160h CL=00h accepts 259 characters and refuses 260
;             with error 3; 7160h CL=01h returns a 259-character short path
;             and refuses a 260-character one (error 3, buffer unchanged);
;             7139h refuses a 260-character path with error 3.
;   cwd255    a current directory whose long name is 255 characters: 7147h
;             returns it whole into a 260-byte buffer.
;   dvol      Addendum 1, on the gated read-only D: host view (the VM's system
;             drive): CD to a 65-character 8.3 directory, D: current, the data
;             file DUKE3D.GRP opened by its relative name through 3Dh (the
;             redirector's 2F/1116h), 6Ch and 716Ch and read; 7160h CL=01h of
;             the relative name; 3Eh of handle FFFFh and of a handle past the
;             JFT is error 6 and leaves an open handle working; EXEC of
;             D:\...\DUKE3D.EXE (76 characters), whose child also opens
;             DUKE3D.GRP from the inherited deep current directory.
;   ocds      round 2: the owner's GAMES folder at the CDS boundaries, as on
;             Windows 95/98 (KB Q154059: the 66-character limit "still
;             applies", "by design"). "Duk e3" (DUKE3~1, 66 characters in
;             8.3 form) becomes current by 713Bh, also relatively from GAMES:
;             47h fills its 64 bytes, 7147h gives the long form. "Duke 3D"
;             (DUKE3D~1, 67), its 128-character "Atomic Edition"/"Ab Cd"
;             subfolder and a 259-character long path (8.3 175) are refused
;             with error 3 by 713Bh and by 3Bh on their 8.3 forms, a
;             260-character path too; the current directory is unchanged.
; Each passed part prints "H57 dlp-<part> PASS"; the end "H57 doslongpath PASS".
; A command tail " N" (SHELL=C:\DLP.COM N) starts at part N (0 owner, 1 cds,
; 2 exec, 3 lfn260, 4 cwd255, 5 dvol, 6 ocds), so each part is evidence on its own.
; " M" only makes the owner's tree and its DUKE3D.EXE on C: and prints
; "DLP TREE READY" (the production-VM shell scenario: FreeCOM's prompt, CD and
; EXEC; tests/host/dos/unified_file.py doslongpath_shell). There the shell
; runs DUKE3D.EXE with the tail "@dlp 0": the child's exit code is 25h.
bits 16
cpu 386
org 0x100
; step = the address of the failing call or check (nasm -l maps it).
%macro DOS 1
    mov word [cs:step], $
    mov ax, %1
    stc
    int 0x21
    mov [cs:result], ax
%endmacro
%macro EXPECT 1
    %1 %%ok
    jmp fail
%%ok:
%endmacro
%macro MARK 0
    mov word [cs:step], $
%endmacro
start:
    mov sp, stack_top
    cld
    cmp byte [0x80], child_tail_end-child_tail-1
    jne .parent
    cmp dword [0x82], '@dlp'
    je child
.parent:
    mov bx, (stack_top - $$ + 0x100 + 15) >> 4
    mov ah, 0x4a
    int 0x21
    EXPECT jnc
    mov byte [first_part], '0'
    cmp byte [0x80], 2
    jne .parts
    cmp byte [0x82], 'M'
    je tree_only
    mov al, [0x82]
    mov [first_part], al
.parts:
    cmp byte [first_part], '0'
    ja .p1
    call owner_case
.p1:
    cmp byte [first_part], '1'
    ja .p2
    call cds_bounds
.p2:
    cmp byte [first_part], '2'
    ja .p3
    jb .exec
    call make_chain             ; exec alone: its directories
.exec:
    call exec_bounds
.p3:
    cmp byte [first_part], '3'
    ja .p4
    call lfn260
.p4:
    cmp byte [first_part], '4'
    ja .p5
    call cwd255
.p5:
    cmp byte [first_part], '5'
    ja .p6
    call dvol
.p6:
    call ocds
    mov si, passed
    call puts
    xor al, al
    out 0xea, al
    jmp $

; ---- M: the tree for the shell scenario -----------------------------------
tree_only:
    call owner_tree
    mov dx, tree_ready
    mov ah, 0x09
    int 0x21
    mov ax, 0x4c00
    int 0x21

; ---- owner: the report's folder ----------------------------------------
owner_case:
    call owner_tree
    jmp owner_checks
owner_tree:
    mov bx, owner_dirs
.mk:
    mov dx, [bx]
    test dx, dx
    jz .made
    push bx
    DOS 0x7139
    pop bx
    EXPECT jnc
    add bx, 2
    jmp .mk
.made:
    mov dx, short_prog          ; the program, written by its 8.3 path
    call write_child
    ret
owner_checks:
    mov dx, short_dir           ; CD D:\CIUKIOS\...\DUKE3D (65 characters)
    DOS 0x3b00
    EXPECT jnc
    mov di, buffer              ; 47h: 62 characters + NUL, of a 64-byte buffer
    mov cx, 64
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x4700
    EXPECT jnc
    mov si, buffer
    mov di, short_dir+3
    call equal
    EXPECT je
    mov di, buffer              ; 7147h: the long directory, 77 characters
    mov cx, 260
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x7147
    EXPECT jnc
    mov si, buffer
    mov di, long_dir+3
    call equal
    EXPECT je
    mov si, long_dir+3
    call strlen
    mov di, buffer+1
    add di, ax                  ; nothing written after the NUL
    mov cx, 260-1
    sub cx, ax
    call guard_check
    EXPECT je
    ; 7160h CL=01h CH=80h on the relative DUKE3D.EXE: the report's call.
    mov si, prog_leaf
    mov cx, 0x8001
    mov bx, short_prog
    call truename_is
    mov si, long_prog           ; the long full path, short form
    mov cx, 0x8001
    mov bx, short_prog
    call truename_is
    mov si, short_prog          ; the short full path, long form
    mov cx, 0x8002
    mov bx, long_prog
    call truename_is
    mov si, prog_leaf           ; canonical (no lookup), uppercase
    mov cx, 0x8000
    mov bx, short_prog
    call truename_is
    mov dx, short_prog          ; EXEC by the 76-character 8.3 path
    mov al, '0'
    call exec_child
    mov dx, root
    DOS 0x3b00
    EXPECT jnc
    call mcb_check
    mov si, owner_pass
    call puts
    ret

; ---- cds: the 67-byte current directory ---------------------------------
cds_bounds:
    call make_chain
    mov dx, cds66
    DOS 0x3900
    EXPECT jnc
    mov dx, cds67
    DOS 0x3900
    EXPECT jnc
    mov dx, cds66               ; 66 characters: the CDS holds it
    DOS 0x3b00
    EXPECT jnc
    mov di, buffer
    mov cx, 66
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x4700
    EXPECT jnc
    mov si, buffer
    mov di, cds66+3
    call equal
    EXPECT je
    cmp byte [buffer+63], 0     ; 63 characters + NUL fill the 64 bytes
    EXPECT je
    mov di, buffer+64
    mov cx, 2
    call guard_check
    EXPECT je
    mov dx, cds67               ; 67 characters: the CDS cannot hold it
    DOS 0x3b00
    EXPECT jc
    cmp word [result], 3
    EXPECT je
    mov dx, cds67
    DOS 0x713b
    EXPECT jc
    cmp word [result], 3
    EXPECT je
    mov di, buffer              ; still the 66-character directory
    mov cx, 66
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x4700
    EXPECT jnc
    mov si, buffer
    mov di, cds66+3
    call equal
    EXPECT je
    mov dx, root
    DOS 0x3b00
    EXPECT jnc
    mov si, cds_pass
    call puts
    ret

make_chain:
    mov bx, chain_dirs          ; DLPDIR01..13 (classic mkdir, 8.3)
.mk:
    mov dx, [bx]
    test dx, dx
    jz .made
    push bx
    DOS 0x3900
    pop bx
    EXPECT jnc
    add bx, 2
    jmp .mk
.made:
    ret

; ---- exec: the environment program name ---------------------------------
exec_bounds:
    mov dx, p80
    call write_child
    mov dx, p81
    call write_child
    mov dx, p127
    call write_child
    mov dx, p80
    mov al, '1'
    call exec_child
    call mcb_check
    mov dx, p81
    mov al, '2'
    call exec_child
    call mcb_check
    mov dx, p127
    mov al, '3'
    call exec_child
    call mcb_check
    ; 128 characters: beyond the kernel's 128-byte truename buffer. The
    ; IFS (MAX_PATH) can create it; DOS refuses to execute it.
    mov si, p128
    mov bx, 0x0001
    xor cx, cx
    mov dx, 0x0012
    DOS 0x716c
    EXPECT jnc
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    mov dx, p128
    mov al, '3'
    call exec_raw
    EXPECT jc
    mov ax, [result]
    cmp ax, 2
    je .refused
    cmp ax, 3
    EXPECT je
.refused:
    call mcb_check
    mov si, exec_pass
    call puts
    ret

; ---- lfn260: MAX_PATH -----------------------------------------------------
lfn260:
    ; 7160h CL=00h: 259 characters are canonicalized, 260 are refused.
    mov di, work
    mov si, drive_root
    call append
    mov cx, 28
.fill:
    push cx
    mov si, abcd_dir
    call append
    pop cx
    loop .fill
    mov si, wxyz
    call append                 ; 3 + 28*9 + 4 = 259 characters
    mov si, work
    call strlen
    cmp ax, 259
    EXPECT je
    mov si, work
    mov cx, 0x0000
    mov bx, work
    call truename_is
    mov si, work
    call strlen
    mov bx, ax
    mov word [work+bx], 'Q'     ; 260 characters
    mov si, work
    mov cx, 0x0000
    call truename_refused
    mov dx, work                ; 7139h: a 260-character path is error 3
    DOS 0x7139
    EXPECT jc
    cmp word [result], 3
    EXPECT je
    ; 7160h CL=01h: 50 levels of "a b" (alias AB~1, one character longer
    ; than the long name: fatgen103 basis-name rules drop the space) and a
    ; file "ABCDEF": the long path is 209 characters, the short one 259;
    ; "ABCDEFG" makes the short one 260.
    mov di, work
    mov si, drive_root
    call append
    mov cx, 50
.levels:
    push cx
    cmp di, work+3
    je .first
    mov al, '\'
    stosb
.first:
    mov si, dotted
    call append
    push di
    mov dx, work
    DOS 0x7139
    pop di
    EXPECT jnc
    pop cx
    loop .levels
    mov [deep_end], di
    mov si, leaf259
    call deep_file
    mov si, work                ; the 259-character short form
    mov di, buffer
    mov cx, 260
    call guard_fill
    mov si, work
    mov di, buffer
    mov cx, 0x8001
    DOS 0x7160
    EXPECT jnc
    mov si, buffer
    call strlen
    cmp ax, 259
    EXPECT je
    mov di, buffer2             ; and back to the long form
    mov cx, 260
    call guard_fill
    mov si, buffer
    mov di, buffer2
    mov cx, 0x8002
    DOS 0x7160
    EXPECT jnc
    mov si, buffer2
    mov di, work
    call equal
    EXPECT je
    mov si, leaf260
    call deep_file
    mov si, work                ; 260 characters: error 3, buffer unchanged
    mov cx, 0x8001
    call truename_refused
    mov si, lfn260_pass
    call puts
    ret
; work = the 50-level directory + "\" + the leaf at SI, created (716Ch).
deep_file:
    mov di, [deep_end]
    mov al, '\'
    stosb
    call append
    mov si, work
    mov bx, 0x0001
    xor cx, cx
    mov dx, 0x0012
    DOS 0x716c
    EXPECT jnc
    mov bx, ax
    DOS 0x3e00
    EXPECT jnc
    ret

; ---- cwd255: a 255-character long current directory ---------------------
cwd255:
    mov di, work
    mov si, drive_root
    call append
    mov al, 'L'
    stosb
    mov al, 'o'
    mov cx, 253
    rep stosb
    mov al, 'g'
    stosb
    xor al, al
    stosb                       ; "C:\Loo...og": 258 characters
    mov dx, work
    DOS 0x7139
    EXPECT jnc
    mov dx, work
    DOS 0x713b
    EXPECT jnc
    mov di, buffer
    mov cx, 260
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x7147
    EXPECT jnc
    mov si, buffer
    mov di, work+3
    call equal
    EXPECT je
    mov di, buffer+256          ; 255 characters + NUL; the rest untouched
    mov cx, 4
    call guard_check
    EXPECT je
    mov dx, root
    DOS 0x3b00
    EXPECT jnc
    mov si, cwd255_pass
    call puts
    ret

; ---- ocds: round 2, the owner's folder at the 67-byte CDS ------------------
ocds:
    mov bx, owner_dirs          ; the owner's tree; folders already made stay
.tree:
    mov dx, [bx]
    test dx, dx
    jz .made
    push bx
    call mkdir_kept
    pop bx
    add bx, 2
    jmp .tree
.made:
    mov dx, o66_l
    call mkdir_kept
    mov dx, o67_l
    call mkdir_kept
    mov di, work                ; Duke 3D\Atomic Edition x6\Ab Cd: 8.3 128
    mov si, o67_l
    call append
    mov cx, 6
.six:
    push cx
    mov si, atomic
    call append_mkdir
    pop cx
    loop .six
    push di
    mov si, abcd_leaf
    call append_mkdir
    mov si, work
    mov di, o128_l
    call equal
    EXPECT je
    pop di
    mov byte [di], 0
    mov cx, 5                   ; Atomic Edition x11\Episode Four: 259 long
.five:
    push cx
    mov si, atomic
    call append_mkdir
    pop cx
    loop .five
    mov si, episode
    call append_mkdir
    mov si, work
    mov di, o259_l
    call equal
    EXPECT je
    ; The 8.3 forms prove each depth (7160h CL=01h).
    mov si, o66_l
    mov cx, 0x8001
    mov bx, o66_s
    call truename_is
    mov si, o67_l
    mov cx, 0x8001
    mov bx, o67_s
    call truename_is
    mov si, o128_l
    mov cx, 0x8001
    mov bx, o128_s
    call truename_is
    mov si, o259_l
    mov cx, 0x8001
    mov bx, o259_s
    call truename_is
    mov dx, o66_l               ; 66: current by its long name
    DOS 0x713b
    EXPECT jnc
    call cwd_is_66
    mov dx, o67_l               ; 67: refused, by either name
    call lcd_refused
    mov dx, o67_s
    call cd_refused
    mov dx, o128_l              ; 128
    call lcd_refused
    mov dx, o128_s
    call cd_refused
    mov dx, o259_l              ; MAX_PATH: 259 characters (8.3 175)
    call lcd_refused
    mov di, work                ; 260 characters
    mov si, o259_l
    call append
    mov ax, 's'
    stosw
    mov si, work
    call strlen
    cmp ax, 260
    EXPECT je
    mov dx, work
    call lcd_refused
    mov dx, up67                ; relative, from the 66-character directory
    call lcd_refused
    call cwd_is_66
    mov dx, owner_d7            ; relative, from GAMES
    DOS 0x713b
    EXPECT jnc
    mov dx, rel67
    call lcd_refused
    mov dx, rel66
    DOS 0x713b
    EXPECT jnc
    call cwd_is_66
    mov dx, root
    DOS 0x3b00
    EXPECT jnc
    mov si, ocds_pass
    call puts
    ret
; 7139h of DS:DX; an existing folder (error 5) is kept.
mkdir_kept:
    push di
    DOS 0x7139
    pop di
    jnc .ok
    cmp word [result], 5
    EXPECT je
.ok:
    ret
; Appends DS:SI to the path at work (DI on its NUL) and makes that folder.
append_mkdir:
    call append
    mov dx, work
    jmp mkdir_kept
; 713Bh / 3Bh of DS:DX must fail with error 3.
lcd_refused:
    DOS 0x713b
    EXPECT jc
    cmp word [result], 3
    EXPECT je
    ret
cd_refused:
    DOS 0x3b00
    EXPECT jc
    cmp word [result], 3
    EXPECT je
    ret
; The current directory is the 66-character one: 47h fills all 64 bytes
; with its 8.3 form, 7147h returns its long form.
cwd_is_66:
    mov di, buffer
    mov cx, 66
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x4700
    EXPECT jnc
    mov si, buffer
    mov di, o66_s+3
    call equal
    EXPECT je
    cmp byte [buffer+63], 0
    EXPECT je
    mov di, buffer+64
    mov cx, 2
    call guard_check
    EXPECT je
    mov di, buffer
    mov cx, 260
    call guard_fill
    xor dl, dl
    mov si, buffer
    DOS 0x7147
    EXPECT jnc
    mov si, buffer
    mov di, o66_l+3
    call equal
    EXPECT je
    ret

; ---- dvol: Addendum 1, relative opens from a deep D: directory ------------
dvol:
    mov dx, d_dir               ; D:'s CDS: the 65-character directory
    DOS 0x3b00
    EXPECT jnc
    mov dl, 3                   ; D: current
    mov ah, 0x0e
    int 0x21
    mov ah, 0x19
    int 0x21
    cmp al, 3
    EXPECT je
    mov di, buffer              ; 47h of D: (DL=4)
    mov cx, 64
    call guard_fill
    mov dl, 4
    mov si, buffer
    DOS 0x4700
    EXPECT jnc
    mov si, buffer
    mov di, d_dir+3
    call equal
    EXPECT je
    mov dx, grp_leaf            ; 3Dh: the redirector's 2F/1116h
    DOS 0x3d00
    EXPECT jnc
    call grp_read_close
    mov si, grp_leaf            ; 6Ch, open existing
    xor bx, bx
    xor cx, cx
    mov dx, 0x0001
    DOS 0x6c00
    EXPECT jnc
    call grp_read_close
    mov si, grp_leaf            ; 716Ch, open existing
    xor bx, bx
    xor cx, cx
    mov dx, 0x0001
    DOS 0x716c
    EXPECT jnc
    call grp_read_close
    mov si, grp_leaf            ; 7160h CL=01h of the relative name
    mov cx, 0x8001
    mov bx, d_grp
    call truename_is
    ; 3Eh of handles never opened: error 6, an open handle unaffected.
    mov dx, grp_leaf
    DOS 0x3d00
    EXPECT jnc
    mov [handle], ax
    mov bx, 0xffff
    DOS 0x3e00
    EXPECT jc
    cmp word [result], 6
    EXPECT je
    mov bx, 0x0123
    DOS 0x3e00
    EXPECT jc
    cmp word [result], 6
    EXPECT je
    mov ax, [handle]
    call grp_read_close
    mov dx, d_prog              ; EXEC D:\...\DUKE3D.EXE (76 characters)
    mov al, '4'
    call exec_child
    call mcb_check
    mov dl, 2                   ; back to C:
    mov ah, 0x0e
    int 0x21
    mov si, dvol_pass
    call puts
    ret
; Reads the data file on handle AX (the H57 volume's DUKE3D.GRP) and closes it.
grp_read_close:
    mov bx, ax
    mov dx, buffer
    mov cx, grp_data_end-grp_data
    DOS 0x3f00
    EXPECT jnc
    cmp ax, grp_data_end-grp_data
    EXPECT je
    mov si, buffer
    mov di, grp_data
    mov cx, grp_data_end-grp_data
    repe cmpsb
    EXPECT je
    DOS 0x3e00
    EXPECT jnc
    ret

; ---- helpers ------------------------------------------------------------
; 7160h with CX on DS:SI must return the string at BX (ES = DS).
truename_is:
    push bx
    push si
    push cx
    mov di, buffer
    mov cx, 260
    call guard_fill
    pop cx
    pop si
    mov di, buffer
    DOS 0x7160
    pop bx
    EXPECT jnc
    mov si, buffer
    mov di, bx
    call equal
    EXPECT je
    ret
; 7160h with CX on DS:SI must fail with error 3 and leave the buffer.
truename_refused:
    push si
    push cx
    mov di, buffer
    mov cx, 260
    call guard_fill
    pop cx
    pop si
    mov di, buffer
    DOS 0x7160
    EXPECT jc
    cmp word [result], 3
    EXPECT je
    mov di, buffer
    mov cx, 260
    call guard_check
    EXPECT je
    ret
; Writes this program's image to DS:DX (3Ch): the child of every EXEC.
write_child:
    xor cx, cx
    DOS 0x3c00
    EXPECT jnc
    mov bx, ax
    mov dx, 0x100
    mov cx, image_end-$$
    DOS 0x4000
    EXPECT jnc
    cmp ax, image_end-$$
    EXPECT je
    DOS 0x3e00
    EXPECT jnc
    ret
; EXEC DS:DX with case digit AL; the child must exit with 25h.
exec_child:
    call exec_raw
    EXPECT jnc
    DOS 0x4d00
    cmp ax, 0x0025
    EXPECT je
    ret
; 4B00h of DS:DX, tail " @dlp <AL>", the slack-free environment env_block.
exec_raw:
    mov [child_case], al
    mov ax, cs
    mov [exec_params+4], ax
    mov [exec_params+8], ax
    mov [exec_params+12], ax
    add ax, (env_block - $$ + 0x100) >> 4
    mov [exec_params], ax
    mov bx, exec_params
    push ds
    push es
    mov ax, cs
    mov es, ax
    mov word [cs:step], $
    mov ax, 0x4b00
    stc
    int 0x21
    mov [cs:result], ax
    pop es
    pop ds
    ret
; The MCB chain from the List of Lists ends in 'Z' through 'M' blocks only.
mcb_check:
    push es
    mov ah, 0x52
    int 0x21
    mov ax, [es:bx-2]
    mov cx, 4096
.walk:
    mov es, ax
    mov dl, [es:0]
    cmp dl, 'Z'
    je .ok
    MARK
    cmp dl, 'M'
    jne .bad
    add ax, [es:3]
    inc ax
    loop .walk
.bad:
    pop es
    jmp fail
.ok:
    pop es
    ret
guard_fill:                     ; CX bytes of AAh at DI (ES = DS)
    push ax
    mov al, 0xaa
    rep stosb
    pop ax
    ret
guard_check:                    ; ZF set when CX bytes at DI are all AAh
    push ax
    mov al, 0xaa
    repe scasb
    pop ax
    ret
append:                         ; DS:SI string to DI, NUL kept, DI on the NUL
    lodsb
    stosb
    test al, al
    jnz append
    dec di
    ret
strlen:                         ; AX = length of DS:SI
    push si
    xor ax, ax
.next:
    cmp byte [si], 0
    je .done
    inc si
    inc ax
    jmp .next
.done:
    pop si
    ret
equal:
    lodsb
    scasb
    jne .done
    test al, al
    jnz equal
.done:
    ret
puts:
    lodsb
    test al, al
    jz .done
    out 0xe9, al
    jmp puts
.done:
    ret
hex:
    push ax
    mov cx, 4
.digit:
    rol ax, 4
    push ax
    and al, 15
    add al, '0'
    cmp al, '9'
    jbe .emit
    add al, 7
.emit:
    out 0xe9, al
    pop ax
    loop .digit
    pop ax
    ret
fail:
    push cs
    pop ds
    mov si, failed
    call puts
    mov ax, [step]
    call hex
    mov si, ax_text
    call puts
    mov ax, [result]
    call hex
    mov si, case_text           ; the last EXEC case (0 owner, 1 80, 2 81, 3 127/128)
    call puts
    mov al, [child_case]
    out 0xe9, al
    mov si, buffer_text         ; the last result buffer, printable bytes
    call puts
    mov si, buffer
    mov cx, 260
.dump:
    lodsb
    test al, al
    jz .dumped
    cmp al, ' '
    jb .dot
    cmp al, '~'
    jbe .out
.dot:
    mov al, '.'
.out:
    out 0xe9, al
    loop .dump
.dumped:
    mov si, newline
    call puts
    mov al, 1
    out 0xea, al
    jmp $

; ---- the child ------------------------------------------------------------
; DOS/4GW's way to find its own executable: the string after the
; environment's double NUL and the count word 1, then 7160h for its short
; (CL=01h, CH=80h) and long (CL=02h) form. Exit 25h, or 60h+check.
child:
    mov al, [0x87]
    sub al, '0'
    cmp al, 4
    ja .bad1
    xor bh, bh
    mov bl, al
    shl bx, 1
    mov si, [expected+bx]       ; the program path the parent executed
    mov es, [0x2c]
    xor di, di
.scan:
    cmp word [es:di], 0
    je .found
    inc di
    cmp di, 0x7ff0
    jb .scan
    jmp .bad1
.found:
    add di, 2
    cmp word [es:di], 1
    jne .bad2
    add di, 2
    push di
    call equal                  ; DS:SI expected, ES:DI environment
    pop di
    jne .bad2
    push ds
    push es
    mov si, di                  ; DS:SI = the environment's program name
    mov ax, es
    mov ds, ax
    mov ax, cs
    mov es, ax
    mov di, buffer
    mov cx, 0x8001
    mov ax, 0x7160
    stc
    int 0x21
    pop es
    pop ds
    jc .bad3
    mov si, [expected+bx]       ; already short: the same path
    mov di, buffer
    push es
    push cs
    pop es
    call equal
    pop es
    jne .bad3
    cmp bx, 8
    je .data
    test bx, bx
    jnz .chain
    mov si, buffer              ; the owner's case: the long form too
    push cs
    pop es
    mov di, buffer2
    mov cx, 0x8002
    mov ax, 0x7160
    stc
    int 0x21
    jc .bad4
    mov si, buffer2
    mov di, long_prog
    call equal
    jne .bad4
.chain:
    mov ah, 0x52
    int 0x21
    mov ax, [es:bx-2]
    mov cx, 4096
.walk:
    mov es, ax
    mov dl, [es:0]
    cmp dl, 'Z'
    je .good
    cmp dl, 'M'
    jne .bad5
    add ax, [es:3]
    inc ax
    loop .walk
    jmp .bad5
.good:
    mov ax, 0x4c25
    int 0x21
.data:                          ; D:: the data file from the deep directory
    push cs
    pop es
    mov dx, grp_leaf
    mov ax, 0x3d00
    int 0x21
    jc .bad6
    call .grp
    mov si, grp_leaf
    xor bx, bx
    xor cx, cx
    mov dx, 0x0001
    mov ax, 0x716c
    stc
    int 0x21
    jc .bad6
    call .grp
    jmp .chain
.grp:                           ; AX = handle: read and compare, close
    mov bx, ax
    mov dx, buffer
    mov cx, grp_data_end-grp_data
    mov ah, 0x3f
    int 0x21
    jc .bad6
    cmp ax, grp_data_end-grp_data
    jne .bad6
    mov si, buffer
    mov di, grp_data
    mov cx, grp_data_end-grp_data
    repe cmpsb
    jne .bad6
    mov ah, 0x3e
    int 0x21
    jc .bad6
    ret
.bad6:
    mov ax, 0x4c66
    int 0x21
.bad1:
    mov ax, 0x4c61
    int 0x21
.bad2:
    mov ax, 0x4c62
    int 0x21
.bad3:
    mov ax, 0x4c63
    int 0x21
.bad4:
    mov ax, 0x4c64
    int 0x21
.bad5:
    mov ax, 0x4c65
    int 0x21

; ---- data -----------------------------------------------------------------
passed db 'H57 doslongpath PASS',13,10,0
tree_ready db 'DLP TREE READY',13,10,'$'
owner_pass db 'H57 dlp-owner PASS',13,10,0
cds_pass db 'H57 dlp-cds PASS',13,10,0
exec_pass db 'H57 dlp-exec PASS',13,10,0
lfn260_pass db 'H57 dlp-lfn260 PASS',13,10,0
cwd255_pass db 'H57 dlp-cwd255 PASS',13,10,0
dvol_pass db 'H57 dlp-dvol PASS',13,10,0
; round 2 (ocds): the owner's GAMES folder (8.3: 58 characters) at the CDS.
o66_l db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\Duk e3',0
o66_s db 'C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3~1',0
o67_l db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\Duke 3D',0
o67_s db 'C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3D~1',0
o128_l db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\Duke 3D\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Ab Cd',0
o128_s db 'C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3D~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ABCD~1',0
o259_l db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\Duke 3D\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Atomic Edition\Episode Four',0
o259_s db 'C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3D~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\ATOMIC~1\EPISOD~1',0
atomic db '\Atomic Edition',0
abcd_leaf db '\Ab Cd',0
episode db '\Episode Four',0
up67 db '..\Duke 3D',0
rel67 db 'Duke 3D',0
rel66 db 'Duk e3',0
ocds_pass db 'H57 dlp-ocds PASS',13,10,0
failed db 'H57 doslongpath FAIL at=',0
buffer_text db ' buffer=',0
case_text db ' exec=',0
ax_text db ' ax=',0
newline db 13,10,0
root db 'C:\',0
drive_root db 'C:\',0
owner_d1 db 'C:\CiukiOS',0
owner_d2 db 'C:\CiukiOS\Users',0
owner_d3 db 'C:\CiukiOS\Users\CiukiUser',0
owner_d4 db 'C:\CiukiOS\Users\CiukiUser\Documents',0
owner_d5 db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki',0
owner_d6 db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki',0
owner_d7 db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES',0
long_dir db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\DUKE3D',0
long_prog db 'C:\CiukiOS\Users\CiukiUser\Documents\RetroRobaCiuki\RetroRoba Ciuki\GAMES\DUKE3D\DUKE3D.EXE',0
owner_dirs dw owner_d1,owner_d2,owner_d3,owner_d4,owner_d5,owner_d6,owner_d7,long_dir,0
short_dir db 'C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3D',0
short_prog db 'C:\CIUKIOS\USERS\CIUKIU~1\DOCUME~1\RETROR~1\RETROR~1\GAMES\DUKE3D\DUKE3D.EXE',0
prog_leaf db 'DUKE3D.EXE',0
chain01 db 'C:\DLPDIR01',0
chain02 db 'C:\DLPDIR01\DLPDIR02',0
chain03 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03',0
chain04 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04',0
chain05 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05',0
chain06 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06',0
chain07 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07',0
chain08 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08',0
chain09 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09',0
chain10 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09\DLPDIR10',0
chain11 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09\DLPDIR10\DLPDIR11',0
chain12 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09\DLPDIR10\DLPDIR11\DLPDIR12',0
chain13 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09\DLPDIR10\DLPDIR11\DLPDIR12\DLPDIR13',0
chain_dirs dw chain01,chain02,chain03,chain04,chain05,chain06,chain07,chain08,chain09,chain10,chain11,chain12,chain13,0
cds66 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\ABCDE.FGH',0
cds67 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\ABCDEF.GHI',0
p80 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\P.COM',0
p81 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\PA.COM',0
p127 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09\DLPDIR10\DLPDIR11\DLPDIR12\DLPDIR13\PAB.COM',0
p128 db 'C:\DLPDIR01\DLPDIR02\DLPDIR03\DLPDIR04\DLPDIR05\DLPDIR06\DLPDIR07\DLPDIR08\DLPDIR09\DLPDIR10\DLPDIR11\DLPDIR12\DLPDIR13\PABC.COM',0
expected dw short_prog,p80,p81,p127,d_prog
; The D: volume (tests/host/dos/unified_file.py DOSLONGPATH_D): the owner's
; depth in 8.3 names its FAT builder accepts (_1 for ~1), 65 + 11 characters.
d_dir db 'D:\CIUKIOS\USERS\CIUKIU_1\DOCUME_1\RETROR_1\RETROR_1\GAMES\DUKE3D',0
d_prog db 'D:\CIUKIOS\USERS\CIUKIU_1\DOCUME_1\RETROR_1\RETROR_1\GAMES\DUKE3D\DUKE3D.EXE',0
d_grp db 'D:\CIUKIOS\USERS\CIUKIU_1\DOCUME_1\RETROR_1\RETROR_1\GAMES\DUKE3D\DUKE3D.GRP',0
grp_leaf db 'DUKE3D.GRP',0
grp_data db 'KenSilverman',0x0d,0x0a,'H57'
grp_data_end:
abcd_dir db 'ABCDEFGH\',0
wxyz db 'WXYZ',0
dotted db 'a b',0
leaf259 db 'ABCDEF',0
leaf260 db 'ABCDEFG',0
exec_params dw 0,child_tail,0,0x5c,0,0x6c,0
child_tail db child_tail_end-child_tail-1
    db ' @dlp '
child_case db '0'
child_tail_end db 13
; K2043 ChildEnv allocates (size + ENV_KEEPFREE + 15) / 16 paragraphs.
; 11 characters + the double NUL make the size 13: with the decimal 83 of
; the release, 13 + 83 = 96 is a whole number of paragraphs and an 81st
; character of the program name lands on the next MCB.
align 16
env_block db 'DLP=0123456',0,0
step dw 0
result dw 0
deep_end dw 0
handle dw 0
first_part db '0'
image_end:
absolute image_end
buffer resb 320
buffer2 resb 320
work resb 320
    resb 2048
stack_top:
