; FDAUTO.BAT -> FreeCOM -> DOSREADY.COM -> EXEC child: private TEMP/TMP.
; SPDX-License-Identifier: GPL-2.0-only
bits 16
org 100h
start:
    push cs
    pop ds
    mov si,temp_env
    call environment
    jc fail
    mov si,tmp_env
    call environment
    jc fail
    cmp byte [80h],0
    jne child
    mov sp,program_end
    mov bx,(program_end-$$+100h+15)/16
    mov ah,4ah
    int 21h
    jc fail
    mov dx,temporary
    mov ah,41h
    int 21h
    mov ax,cs
    mov es,ax
    mov [params+4],ax
    mov [params+8],ax
    mov [params+12],ax
    mov bx,params
    mov dx,self
    mov ax,4b00h
    int 21h
    jc fail
    mov ah,4dh
    int 21h
    or ax,ax
    jnz fail
    mov dx,temporary
    mov ax,3d00h
    int 21h
    jc fail
    mov bx,ax
    mov dx,buffer
    mov cx,7
    mov ah,3fh
    int 21h
    jc fail
    cmp ax,7
    jne fail
    mov ah,3eh
    int 21h
    jc fail
    push ds
    pop es
    mov si,payload
    mov di,buffer
    mov cx,7
    repe cmpsb
    jne fail
    mov dx,temporary
    mov ah,41h
    int 21h
    jc fail
    mov si,passed
    call report
    mov ax,4c00h
    int 21h
child:
    mov dx,temporary
    xor cx,cx
    mov ah,3ch
    int 21h
    jc fail
    mov bx,ax
    mov dx,payload
    mov cx,7
    mov ah,40h
    int 21h
    jc fail
    cmp ax,7
    jne fail
    mov ah,3eh
    int 21h
    jc fail
    mov ax,4c00h
    int 21h
; SI names an exact terminated environment entry. Bound the scan even when
; the child environment is corrupt; retain DS/ES for EXEC and file calls.
environment:
    push es
    push si
    push di
    push bx
    push cx
    mov ax,[2ch]
    or ax,ax
    jz .bad
    mov es,ax
    xor bx,bx
.next:
    cmp bx,4096
    jae .bad
    cmp byte [es:bx],0
    je .bad
    mov di,bx
    push si
.compare:
    lodsb
    cmp di,4096
    jae .miss
    cmp al,[es:di]
    jne .miss
    inc di
    or al,al
    jnz .compare
    pop si
    pop cx
    pop bx
    pop di
    pop si
    pop es
    clc
    ret
.miss:
    pop si
.skip:
    cmp bx,4096
    jae .bad
    cmp byte [es:bx],0
    lea bx,[bx+1]
    jne .skip
    jmp .next
.bad:
    pop cx
    pop bx
    pop di
    pop si
    pop es
    stc
    ret
fail:
    mov si,failed
    call report
    mov dx,0eah
    mov al,1
    out dx,al
    mov ax,4c01h
    int 21h
report:
    mov dx,0e9h
.loop:
    lodsb
    or al,al
    jz .done
    out dx,al
    jmp .loop
.done:
    ret
temp_env db 'TEMP=C:\TEMP',0
tmp_env db 'TMP=C:\TEMP',0
self db 'C:\DOSREADY.COM',0
temporary db 'C:\TEMP\CHILD.TMP',0
payload db 'private'
buffer times 7 db 0
params dw 0,tail,0,5ch,0,6ch,0
tail db 2,' C',13
passed db 'H57 temporary PASS',10,0
failed db 'H57 temporary FAIL',10,0
times 1024 db 0
program_end:
