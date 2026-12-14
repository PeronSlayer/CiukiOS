/* Win32 kernel mechanisms. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_WIN32_H
#define CIUKI_WIN32_H
#include <ciuki/process.h>
struct w32_delivery {
    struct w32_delivery *next;
    uint32_t flags;
    bool emergency;
};
struct w32_section { uint32_t rva, bytes, offset, raw, flags; };
struct w32_image {
    uint32_t base, bytes, entry, headers, stack_reserve, stack_commit, count, flags;
    uint32_t timestamp;
    uint32_t subsystem;
    uint32_t directories[32];
    struct w32_section section[96];
    const char *failure;
};
uint32_t w32_status(int error);
uint32_t w32_last_error(uint32_t status);
uint32_t w32_record_size(uint32_t operation);
int w32_record_validate(const void *record, uint32_t bytes, bool win32);
int32_t w32_syscall(struct trap_frame *tf);
bool w32_is_pe(const struct ciuki_file *file);
/* fx-dosfromwin: MS-DOS programs (pe.c, Wine get_image_params and
 * CreateProcessInternalW rules) start as the DOS agent, the CiukiOS
 * counterpart of Windows 98's WINOLDAP and Wine's winevdm: a Win32 process
 * the caller waits on, which runs the program in a desktop DOS window and
 * exits with its exit code. */
#define W32_DOS_AGENT "C:\\System\\Win32\\dosagent.exe"
enum w32_dos_kind { W32_DOS_NONE, W32_DOS_PROGRAM, W32_DOS_BATCH, W32_DOS_PIF };
int w32_dos_kind(const struct ciuki_file *file, const char *name);
bool w32_dos_named(const struct ciuki_file *file, const char *name);
bool w32_dos_shell_name(const char *name);
int w32_dos_command(char *out, unsigned cap, bool shell, const char *source, const char *command);
int w32_pe_validate(const struct ciuki_file *file, struct w32_image *image);
int w32_bootstrap_entry(struct process *, const struct w32_image *, uint32_t *);
int w32_image_map(struct process *p, const struct ciuki_file *file, const struct w32_image *image, bool builtin);
uint32_t w32_loader_call(struct proc_thread *, struct ciuki_w32_loader_args *);
int w32_loader_snapshot(struct process *, const struct ciuki_file *, uint32_t *);
int w32_loader_open(struct process *, const char *, struct ciuki_file *);
int w32_loader_image(struct process *, const struct ciuki_file *, struct w32_image *, uint32_t *, uint32_t);
int w32_spawn(struct process *p, const struct ciuki_file *file, const struct proc_strings *strings, uint64_t mask);
int w32_thread_init(struct proc_thread *t, bool main);
void w32_thread_cleanup(struct proc_thread *t);
uint32_t w32_protection(uint32_t protect, uint32_t *native);
uint32_t w32_vm_alloc(struct uaddr *u, struct ciuki_w32_vm *a);
uint32_t w32_vm_free(struct uaddr *u, struct ciuki_w32_vm *a);
uint32_t w32_vm_protect(struct uaddr *u, struct ciuki_w32_vm *a);
uint32_t w32_vm_query(const struct uaddr *u, uint32_t address, struct ciuki_w32_memory_info *out);
int w32_map_system(struct uaddr *u, uint32_t bytes, uint32_t owner, uint32_t *base);
uint32_t w32_guard_fault(struct proc_thread *t, uint32_t address, bool *retry);
void w32_identity(struct ciuki_w32_identity *out);
static inline uint64_t w32_counter_sample(uint64_t ticks, uint16_t before, bool pending, uint16_t after)
{
    if (!before || before > W32_PIT_DIVISOR) before = W32_PIT_DIVISOR;
    if (!after || after > W32_PIT_DIVISOR) after = W32_PIT_DIVISOR;
    if (pending || after > before) ticks++;
    return ticks * W32_PIT_DIVISOR + W32_PIT_DIVISOR - after;
}
uint64_t arch_w32_counter(void);
void w32_shared_tick(void);
bool w32_fault(struct trap_frame *tf, uint32_t address);
uint32_t w32_exception_code(uint32_t vector, bool privileged, uint16_t control, uint16_t status, uint32_t mxcsr);
bool w32_sysenter(const uint8_t *code, unsigned bytes);
bool w32_privileged(const uint8_t *code, unsigned bytes);
/* fx-safedisc round 7: `int 2Dh` and `int 2Eh` in an NT-version process
 * (context.c). NONE: the #GP stays an access violation; RESUME: tf was
 * updated and the thread resumes there; BREAKPOINT: deliver *exc, whose
 * address is also the context's Eip. */
enum { W32_GATE_NONE, W32_GATE_RESUME, W32_GATE_BREAKPOINT };
#define W32_STATUS_INVALID_SYSTEM_SERVICE 0xC000001Cu
unsigned w32_nt_gate(bool nt, struct trap_frame *tf, const uint8_t *code, unsigned bytes,
                     struct ciuki_w32_exception *exc);
/* fx-cxfpu: merge/apply report a selected caller image with a zero FCW.
 * Diagnostic only: the image is applied, with reserved bits sanitized. */
#define W32_CONTEXT_FP_ZERO_FLOAT 1u
#define W32_CONTEXT_FP_ZERO_EXTENDED 2u
uint32_t w32_context_merge(struct ciuki_w32_context *dst, const struct ciuki_w32_context *src, uint32_t flags);
void w32_float_to_extended(uint8_t *fxsave, const struct ciuki_w32_float *legacy);
void w32_context_sanitize(struct ciuki_w32_context *c, bool extended, uint32_t mxcsr_mask);
uint32_t w32_context_apply(struct ciuki_w32_context *current, const struct ciuki_w32_context *user, bool extended, uint32_t mxcsr_mask);
/* The rate-limited record of a zero caller FCW (diagnostics.c). */
void w32_fpu_context_note(struct proc_thread *t, unsigned op, uint32_t zero_fcw, uint32_t eip);
void w32_context_capture(struct ciuki_w32_context *c, const struct trap_frame *tf);
void w32_context_restore(struct trap_frame *tf, const struct ciuki_w32_context *c);
void w32_deliver(struct proc_thread *t, struct trap_frame *tf, const struct ciuki_w32_exception *exception, const struct ciuki_w32_context *context);
bool w32_continue(struct proc_thread *t, struct trap_frame *tf, struct ciuki_w32_context *context);
void w32_raise(struct proc_thread *t, struct trap_frame *tf, const struct ciuki_w32_exception *exception, const struct ciuki_w32_context *context);
void fpu_w32_export(struct task *t, struct ciuki_w32_context *context);
void fpu_w32_import(struct task *t, const struct ciuki_w32_context *context);
uint32_t fpu_mxcsr_mask(void);
#endif
