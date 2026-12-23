/* Additive copied F5-16 records. SPDX-License-Identifier: MIT */
#ifndef CIUKI_W32_DIAGNOSTICS_H
#define CIUKI_W32_DIAGNOSTICS_H
#include <ciuki/abi.h>
#define W32_COMPAT 0x10du
#define W32_REPORT 0x10eu
#define W32_SHIM_COUNT 14u
enum w32_shim_id {
    W32_SH_VERSION, W32_SH_DDRAW_555, W32_SH_DDRAW_SCALE,
    W32_SH_DDRAW_WINDOWED, W32_SH_HEAP_ZERO, W32_SH_HEAP_PAD,
    W32_SH_MEMSTATUS_CAP, W32_SH_IO_PIT, W32_SH_IO_GAMEPORT,
    W32_SH_DLL_NATIVE, W32_SH_FPU_CW, W32_SH_W_STUBS,
    W32_SH_DDRAW_WINED3D, /* fx-d3dinteg: ddraw.dll is the Wine 9 DirectDraw/Direct3D 1-7 */
    W32_SH_SECDRV /* fx-safedisc round 4: the \\.\Secdrv service and the SCM's Secdrv answers (path B) */
};
#define W32_SHIM_BIT(id) (1u << (id))
struct ciuki_w32_compat {
    uint32_t mask, version, heap_pad, memory_mib, fpu_cw, scale, width, height;
    char native_dlls[256], w_exports[512];
    /* fx-d3dinteg: ddraw-wined3d importers ("hw.dll|..."); empty: the whole
     * process uses Wine's DirectDraw. */
    char ddraw_importers[128];
    /* fx-safedisc round 8: the shims of `mask` the process took from its
     * parent's compatibility layers (__COMPAT_LAYER in the environment, as
     * Windows XP passes a layer to the processes a program starts, KB
     * 286705), a subset of W32_SHIM_LAYERS; the start record names them. */
    uint32_t inherited;
};
/* fx-safedisc round 8: the shims that are compatibility layers. */
#define W32_SHIM_LAYERS (W32_SHIM_BIT(W32_SH_VERSION) | W32_SHIM_BIT(W32_SH_SECDRV))
struct ciuki_w32_compat_args {
    struct ciuki_w32_header header;
    uint32_t action, settings, bytes, timestamp, image_size, file_size;
    uint32_t source, source_bytes;
};
/* fx-peimage round 2: W32_COMPAT action 3 (W32_COMPAT_ATTRIBUTES) fills a
 * struct ciuki_w32_compat_attributes at `settings` (bytes = its size) with
 * the attributes Windows' application compatibility matching identifies a
 * program by (apphelp SdbGetFileAttributes: SIZE, LINK_DATE, PE_CHECKSUM and
 * the version resource fields), read from the PE headers and the version
 * resource only, never the whole file. Its source is action 1's: the
 * retained spawn entry, the spawn snapshot, or `source`/`source_bytes`.
 * version: the first version_bytes bytes (at most W32_COMPAT_VERSION_BYTES)
 * of the RT_VERSION resource data (VS_VERSIONINFO) the image's resource
 * directory names (ID 1, else the first name; language neutral, else
 * English (US), else the first). Action 1's SHA-256 is empty for a
 * demand-paged image (its view is never read whole). */
#define W32_COMPAT_ATTRIBUTES 3u
#define W32_COMPAT_VERSION_BYTES 2048u
#define W32_COMPAT_HAS_VERSION 1u
#define W32_COMPAT_VERSION_TRUNCATED 2u
/* fx-safedisc round 4: the section table names both "stxt774" and "stxt371",
 * the SafeDisc 2 wrapper's sections (the loader's copy-protection-safedisc2
 * diagnostic, fx-gta3); read from the section headers only. A shim database
 * entry keys on it with protection=safedisc2. */
#define W32_COMPAT_SAFEDISC2 4u
struct ciuki_w32_compat_attributes {
    uint32_t flags;
    uint32_t file_size;
    uint32_t link_date;
    uint32_t image_size;
    uint32_t pe_checksum;
    uint32_t version_bytes;
    uint8_t version[W32_COMPAT_VERSION_BYTES];
};
/* W32_REPORT_NATIVE_FAULT (G13) is only ever the `kind` of a W32_REPORT_NEXT
 * record, never an action: a native (ELF) program was shut down by a
 * processor fault. */
enum w32_report_action { W32_REPORT_CRASH=1, W32_REPORT_REFUSE,
    W32_REPORT_NEXT, W32_REPORT_CLOSE, W32_REPORT_REASON, W32_REPORT_NATIVE_FAULT,
    W32_REPORT_WIN16_FAULT, W32_REPORT_HARD_ERROR, W32_REPORT_ANSWER };
/* fx-peimage round 2: W32_REPORT_HARD_ERROR (8) is only the `kind` of a
 * W32_REPORT_NEXT record, never an action: the system's "insert the disk"
 * prompt (Windows 9x volume tracking, Windows NT's {No Disk} / {Wrong
 * Volume} hard errors), raised when a page of a running program's image must
 * be read again from a removable medium that was removed or changed. code =
 * the NTSTATUS (W32_HARD_ERROR_NO_DISK 0xC0000013 STATUS_NO_MEDIA_IN_DEVICE:
 * the drive is empty; W32_HARD_ERROR_WRONG_VOLUME 0xC0000012
 * STATUS_WRONG_VOLUME: another disk is in it), eip = the prompt's id,
 * offset = the drive (0 = A:), valid = the volume serial number of the disk
 * wanted, registers[0] = 1 when that serial is known, exe = the program,
 * module = the disk's volume label (may be empty). The faulting thread waits
 * for the desktop's W32_REPORT_ANSWER (desktop only: code = the prompt's id,
 * base = W32_HARD_ERROR_RETRY or W32_HARD_ERROR_CANCEL): Retry reads the
 * page from the reinserted disk (the prompt returns while it is still the
 * wrong one), Cancel raises STATUS_IN_PAGE_ERROR in the program. No prompt
 * while the process's error mode has SEM_FAILCRITICALERRORS
 * (w32_core.h W32_S_ERROR_MODE) or without a desktop: Cancel. */
#define W32_HARD_ERROR_NO_DISK 0xC0000013u
#define W32_HARD_ERROR_WRONG_VOLUME 0xC0000012u
#define W32_HARD_ERROR_RETRY 1u
#define W32_HARD_ERROR_CANCEL 2u
/* W32_REPORT_WIN16_FAULT (f5-19b P6/f5-16) is both an action and a kind.
 * As an action, the Win16 host reports a 16-bit fault it decided to end the
 * group for (buffer = struct ciuki_w32_win16_fault, context = the 16-bit
 * registers); the kernel fills group and generation. As the `kind` of a
 * W32_REPORT_NEXT record (kernel-named faults and host reports alike):
 * code = vector | error code << 8, eip = (E)IP, offset = fault address,
 * registers = EAX EBX ECX EDX ESI EDI EBP ESP EFLAGS (full width: USE32
 * frames, f5-19e), stack = dwords at
 * SS:SP, exe = program name, and `module` carries the 64-byte struct
 * ciuki_w32_win16_fault of <ciuki/w32_win16.h> (CS, IP, SS, SP, DS, ES, NE
 * module, segment, last thunk, group id and generation) byte for byte. */
/* W32_REFUSE_WIN16 (fx-autorun) is queued only by the kernel's spawn
 * admission, for a 16-bit Windows (NE) program whose Win16 group cannot be
 * created (fx-win16beta: offset = 8 when the group table or the arena is
 * exhausted, 193 when the host image is missing, 31 for any other failure
 * to create the group: win16.c w32_win16_prepare_error, review r1 F8);
 * user-mode W32_REPORT_REFUSE stays limited to codes 1..7. */
enum w32_refusal { W32_REFUSE_MSI=1, W32_REFUSE_DRIVER, W32_REFUSE_RUNTIME,
    W32_REFUSE_MISSING_DLL, W32_REFUSE_EXPORT, W32_REFUSE_IMAGE, W32_REFUSE_SERVER,
    W32_REFUSE_WIN16 };
enum w32_exit_reason { W32_EXIT_NORMAL, W32_EXIT_CRASH, W32_EXIT_KILLED, W32_EXIT_RESTART };
struct ciuki_w32_report_args {
    struct ciuki_w32_header header;
    uint32_t action, code, context, module, base, buffer, bytes, result;
};
/* No pointers, strings, file contents or general memory dump on the wire.
 * registers: eax ebx ecx edx esi edi ebp esp eflags. Unreadable stack words
 * are zero with their valid-mask bit clear; display them as ????????.
 * Kind W32_REPORT_NATIVE_FAULT: code = vector | error code << 8 (low 24 bits
 * of the error code), eip = faulting instruction, offset = faulting address
 * (CR2 for a page fault, else eip), exe = program name, module empty. */
struct ciuki_w32_fault {
    uint32_t kind, pid, tid, code, eip, offset, valid;
    uint32_t registers[9], stack[8];
    char exe[64], module[64];
};
_Static_assert(sizeof(struct ciuki_w32_fault)==224,"fault wire");
_Static_assert(sizeof(struct ciuki_w32_report_args)==48,"report wire");
_Static_assert(sizeof(struct ciuki_w32_compat)==932,"compat wire");
_Static_assert(sizeof(struct ciuki_w32_compat_attributes)==2072,"compat attributes wire");
#endif
