; ACPI 32-bit UP reset wake context. The copied blob uses physical 18000h,
; which is checked against E820/BDA and excluded from PMM. No BIOS stack.
; SPDX-License-Identifier: GPL-2.0-only
bits 32
%define LOW 0x18000
%define HIGH 0xC0018000
%define D(x) (HIGH + x - acpi_wake_blob)
%define P(x) (LOW + x - acpi_wake_blob)
section .text
global acpi_arch_checkpoint
extern acpi_arch_did_reset
acpi_arch_checkpoint:
    pushfd
    pushad
    mov [D(saved_sp)], esp
    sgdt [D(saved_gdt)]
    sidt [D(saved_idt)]
    str [D(saved_tr)]
    sldt [D(saved_ldt)]
    mov [D(saved_fs)], fs
    mov [D(saved_gs)], gs
    mov eax, cr0
    mov [D(saved_cr0)], eax
    mov eax, cr2
    mov [D(saved_cr2)], eax
    mov eax, cr3
    mov [D(saved_cr3)], eax
    mov eax, cr4
    mov [D(saved_cr4)], eax
    mov eax, [esp+40]              ; int (*enter)(void *)
    push dword [esp+44]
    call eax
    add esp, 4
    mov [esp+28], eax
    popad
    popfd
    ret
acpi_arch_woke:
    mov eax, D(saved_gdt)
    lgdt [eax]
    jmp 0x08:.cs
.cs:
    mov dword [acpi_arch_did_reset], 1
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov fs, ax
    mov gs, ax
    mov eax, [D(saved_cr3)]
    mov cr3, eax
    lidt [D(saved_idt)]
    ; LTR requires an available TSS. Clear only the saved descriptor's busy
    ; bit; no new descriptor and no task switch is introduced.
    movzx eax, word [D(saved_tr)]
    mov edx, [D(saved_gdt)+2]
    and byte [edx+eax+5], 0xfd
    ltr ax
    lldt [D(saved_ldt)]
    mov fs, [D(saved_fs)]
    mov gs, [D(saved_gs)]
    mov eax, [D(saved_cr2)]
    mov cr2, eax
    mov esp, [D(saved_sp)]
    mov dword [esp+28], 0
    popad
    popfd
    ret

section .rodata
align 16
global acpi_wake_blob, acpi_wake_blob_end, acpi_wake_pd_offset
acpi_wake_blob:
bits 16
    cli
    cld
    ; Firmware can enter with an arbitrary equivalent CS:IP pair.
    jmp 0x1800:(.real-acpi_wake_blob)
.real:
    mov ax, cs
    mov ds, ax
    mov es, ax
    lgdt [wake_gdt-acpi_wake_blob]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:P(.protected)
bits 32
.protected:
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov ss, ax
    ; The temporary directory identity-maps the blob and shares the kernel
    ; high mappings. Restore CR4 before loading this non-PAE directory.
    mov eax, [P(saved_cr4)]
    mov cr4, eax
    mov eax, [P(wake_pd)]
    mov cr3, eax
    mov eax, [P(saved_cr0)]
    mov cr0, eax
    jmp 0x08:acpi_arch_woke
align 8
wake_gdt:
    dw .end-.entries-1
    dd P(.entries)
.entries:
    dq 0, 0x00cf9a000000ffff, 0x00cf92000000ffff
.end:
saved_sp: dd 0
saved_cr0: dd 0
saved_cr2: dd 0
saved_cr3: dd 0
saved_cr4: dd 0
saved_gdt: dw 0
    dd 0
saved_idt: dw 0
    dd 0
saved_tr: dw 0
saved_ldt: dw 0
saved_fs: dw 0
saved_gs: dw 0
wake_pd: dd 0
acpi_wake_blob_end:
acpi_wake_pd_offset: dd wake_pd-acpi_wake_blob
section .note.GNU-stack noalloc noexec nowrite progbits
