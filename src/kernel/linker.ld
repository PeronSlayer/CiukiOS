/* Ciuki VMM linker script: virtual 0xC0100000, physical 0x00100000.
 * docs/design/execution-abi.md, docs/design/boot-memory.md.
 * SPDX-License-Identifier: GPL-2.0-only */
OUTPUT_FORMAT("elf32-i386")
OUTPUT_ARCH(i386)
ENTRY(_start)

KERNEL_VBASE = 0xC0000000;

PHDRS
{
    text   PT_LOAD FLAGS(5);   /* R X */
    rodata PT_LOAD FLAGS(4);   /* R   */
    data   PT_LOAD FLAGS(6);   /* R W */
}

SECTIONS
{
    . = 0xC0100000;
    __kernel_start = .;

    .text ALIGN(4096) : AT(ADDR(.text) - KERNEL_VBASE)
    {
        __text_start = .;
        *(.text.entry)
        *(.text .text.*)
        __text_end = .;
    } :text

    .rodata ALIGN(4096) : AT(ADDR(.rodata) - KERNEL_VBASE)
    {
        __rodata_start = .;
        *(.rodata .rodata.*)
        . = ALIGN(4);
        __f1probes_start = .;
        KEEP(*(.f1probes))
        __f1probes_end = .;
        . = ALIGN(4);
        __f2probes_start = .;
        KEEP(*(.f2probes))
        __f2probes_end = .;
        . = ALIGN(4);
        __f3probes_start = .;
        KEEP(*(.f3probes))
        __f3probes_end = .;
        . = ALIGN(4);
        __f4probes_start = .;
        KEEP(*(.f4probes))
        __f4probes_end = .;
        . = ALIGN(4);
        __f5probes_start = .;
        KEEP(*(.f5probes))
        __f5probes_end = .;
        . = ALIGN(4);
        __f6probes_start = .;
        KEEP(*(.f6probes))
        __f6probes_end = .;
    } :rodata

    /* fx-kmod KM7: the module manifest (scripts/kmod_build.py, generated
     * kmod_manifest.c) is its own output section so that tools can read it
     * by name (llvm-objcopy --dump-section .kmod_manifest=<file>, which finds
     * output sections, not linker boundary symbols). It follows .rodata in
     * the same read-only program header; __rodata_end (the end of the range
     * vmm.c maps read-only) moves to its end. */
    .kmod_manifest ALIGN(4) : AT(ADDR(.kmod_manifest) - KERNEL_VBASE)
    {
        __kmod_manifest_start = .;
        KEEP(*(.kmod_manifest))
        __kmod_manifest_end = .;
        __rodata_end = .;
    } :rodata

    .data ALIGN(4096) : AT(ADDR(.data) - KERNEL_VBASE)
    {
        __data_start = .;
        *(.data .data.*)
        __data_end = .;
    } :data

    .bss ALIGN(4096) (NOLOAD) : AT(ADDR(.bss) - KERNEL_VBASE)
    {
        __bss_start = .;
        . = ALIGN(4096);
        __net_start = .;
        *lwip_*.o(.bss .bss.* COMMON)
        *net_*.o(.bss .bss.* COMMON)
        *drivers_net*.o(.bss .bss.* COMMON)
        *vm_dosvm_network.o(.bss .bss.* COMMON)
        . = ALIGN(4096);
        __net_end = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4096);
        __bss_end = .;
    } :data

    __kernel_end = .;

    /DISCARD/ : { *(.eh_frame) *(.comment) *(.note*) }
}
