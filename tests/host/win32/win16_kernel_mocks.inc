/* f5-19b (fx-bc-w16rt): the kernel endpoints mocked around proc/win32/win16.c,
 * shared by win16_kernel_test.c and win16_ldt_diff_test.c. The includer
 * defines CHECK first. SPDX-License-Identifier: GPL-2.0-only */
/* ---- mocked kernel endpoints ---- */
static char last_log[512], all_logs[16384];
void klog(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    vsnprintf(last_log, sizeof last_log, fmt, ap); va_end(ap);
    if (strlen(all_logs) + strlen(last_log) + 2 < sizeof all_logs) { strcat(all_logs, last_log); strcat(all_logs, "\n"); }
}
/* fx-wormsw16: the production small heap refuses payloads above
 * KHEAP_MAX_REQUEST (2040 bytes, kheap_limits.h); the mock refuses them too,
 * so a kernel table sized for the production capacity fails here as it
 * fails on the real kernel. w32_alloc (objects.c) serves larger requests
 * from PMM runs; the mock counts its live bytes. */
#include <ciuki/kheap_limits.h>
static size_t kheap_refused, w32_live_bytes;
void *(kzalloc)(size_t n) { if (n > KHEAP_MAX_REQUEST) { kheap_refused++; return 0; } void *p = calloc(1, n); CHECK(p); return p; }
void (kfree)(void *p) { free(p); }
void *w32_alloc(uint32_t n) { void *p = calloc(1, n ? n : 1); CHECK(p); w32_live_bytes += n; return p; }
void w32_free(void *p, uint32_t n) { if (!p) return; CHECK(w32_live_bytes >= n); w32_live_bytes -= n; free(p); }
struct task *g_current;
static unsigned ldt_loads; static const void *ldt_loaded; static unsigned ldt_loaded_entries;
void arch_ldt_load(const void *base, unsigned entries) { ldt_loads++; ldt_loaded = base; ldt_loaded_entries = entries; }
/* f5-19b review 1025 #9: a Win16 host's LDT comes without selector 40h. */
static unsigned ldt_plain_loads;
void arch_ldt_load_plain(const void *base, unsigned entries) { ldt_plain_loads++; ldt_loaded = base; ldt_loaded_entries = entries; }

/* Address space model: [map_lo, map_hi) readable; [rw_lo, rw_hi) also writable. */
static uint32_t map_lo = 0x10000, map_hi = 0x70000000, rw_lo = 0x10000, rw_hi = 0x70000000;
static struct uaddr *space = (struct uaddr *)(void *)"space";
bool ua_range(const struct uaddr *u, uint32_t address, uint32_t bytes, uint32_t prot)
{
    CHECK(u == space);
    if (!bytes || address + bytes - 1 < address) return false;
    if (address < map_lo || address + bytes - 1 >= map_hi) return false;
    if ((prot & PROT_WRITE) && (address < rw_lo || address + bytes - 1 >= rw_hi)) return false;
    return true;
}
/* Stack words at SS:SP for the crash record: one readable dword. */
static uint32_t stack_word_va = 0, stack_word = 0;
int ua_read(const struct uaddr *u, void *dst, uint32_t src, uint32_t bytes)
{ CHECK(u == space); if (src != stack_word_va || bytes != 4) return -EFAULT; memcpy(dst, &stack_word, 4); return 0; }
static uint8_t user_record[92]; static uint32_t user_record_va = 0x200000; static bool write_fails;
static unsigned writes;
int ua_write(const struct uaddr *u, uint32_t dst, const void *src, uint32_t bytes)
{
    CHECK(u == space); writes++;
    if (write_fails) return -EFAULT;
    CHECK(dst == user_record_va && bytes == sizeof user_record);
    memcpy(user_record, src, bytes);
    return 0;
}
static int fault_result;
int ua_fault(struct uaddr *u, uint32_t address, uint32_t error) { CHECK(u == space); (void)address; (void)error; return fault_result; }
static unsigned releases;
int ua_w32_release(struct uaddr *u, uint32_t base, bool internal) { CHECK(u == space); (void)base; (void)internal; releases++; return 0; }
static uint32_t vm_alloc_status, vm_alloc_address; static struct ciuki_w32_vm last_vm;
uint32_t w32_vm_alloc(struct uaddr *u, struct ciuki_w32_vm *a)
{ CHECK(u == space); last_vm = *a; if (vm_alloc_address) a->address = vm_alloc_address; return vm_alloc_status; }

#define PROCESSES 8
static struct process processes[PROCESSES];
static struct w32_process records[PROCESSES];
static struct proc_thread threads[PROCESSES];
static struct task tasks[PROCESSES];
struct process *proc_find(uint32_t pid)
{
    for (unsigned i = 0; i < PROCESSES; i++) if (processes[i].pid == pid && processes[i].state == PROC_LIVE) return &processes[i];
    return 0;
}
struct process *proc_at_slot(unsigned slot) { return slot < PROCESSES && processes[slot].pid ? &processes[slot] : 0; }
struct proc_thread *proc_thread_slot(unsigned slot) { return slot < PROCESSES && threads[slot].process ? &threads[slot] : 0; }
struct proc_thread *proc_thread_for(const struct task *t)
{
    for (unsigned i = 0; i < PROCESSES; i++) if (threads[i].task == t && threads[i].process) return &threads[i];
    return 0;
}
static uint32_t stopped[PROCESSES]; static unsigned stops;
void proc_stop(struct process *p, int raw, uint32_t signal) { (void)raw; (void)signal; if (stops < PROCESSES) stopped[stops] = p->pid; stops++; p->state = PROC_STOPPING; }
static jmp_buf exit_jump; static int exit_code;
static int last_exit_code(void) { return exit_code; }
__attribute__((noreturn)) void task_exit(int code) { exit_code = code; longjmp(exit_jump, 1); }
static struct ciuki_w32_context captured; static char crash_name[64]; static unsigned crashes;
/* f5-19b review 1025 #10: the Win16 crash record delivered to the desktop queue. */
static struct ciuki_w32_win16_fault win16_record; static uint32_t win16_regs[9], win16_stack[8], win16_valid, win16_code;
void w32_win16_crash_report(struct proc_thread *t, const void *record, uint32_t bytes, uint32_t code, uint32_t ip,
                            uint32_t address, const uint32_t registers[9], const uint32_t stack[8], uint32_t valid)
{
    (void)t; (void)ip; (void)address; CHECK(bytes == sizeof win16_record);
    memcpy(&win16_record, record, bytes); memcpy(win16_regs, registers, sizeof win16_regs);
    memcpy(win16_stack, stack, sizeof win16_stack); win16_valid = valid; win16_code = code; crashes++;
}
void w32_context_capture(struct ciuki_w32_context *c, const struct trap_frame *tf) { memset(c, 0, sizeof *c); c->eip = tf->eip; c->cs = tf->cs; c->esp = tf->user_esp; c->ss = tf->user_ss; }
void w32_crash_capture(struct proc_thread *t, const struct ciuki_w32_context *c, uint32_t code, const char *module, uint32_t base)
{ (void)t; (void)base; captured = *c; crashes++; (void)code; snprintf(crash_name, sizeof crash_name, "%s", module); }


void w32_win16_dos_cleanup(struct process *p) { CHECK(!p->w32->w16_host->dos); }
