/* fx-hlperf2: kernel calls per Win32 wait through the production
 * kernel32 core.c, counted the way the T23's "[3d] ops" record keys them
 * (operation.action) plus the demand-zero faults the calls cause.
 *
 * Half-Life on the T23 (boot 197) made 546-580 W32_VM_ALLOC (3.0) and as
 * many W32_VM_FREE (4.0) calls per 3.5 s window, all of the runtime class
 * (MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN at no address) and of at most 1 KiB
 * each (alloc_kib equal to the count), beside 764 waits (257.0) and up to
 * 219 faults. kernel32's wait() took the handle array from k32_alloc, the
 * services page allocator: services/ciuki.c map() makes one W32_VM_ALLOC
 * with exactly those flags, release() one W32_VM_FREE (MEM_RELEASE), and
 * the fresh page faults when wait() writes the first handle. The services
 * model below makes the same two calls; a region is demand-zero memory, so
 * each of its pages the caller wrote cost one fault (proc ua_fault): the
 * model counts the pages it finds written when the region is released.
 *
 * Equivalent operations on Windows: WaitForSingleObject(Ex) and
 * WaitForMultipleObjects(Ex) are one kernel call each (NT
 * NtWaitForSingleObject / NtWaitForMultipleObjects; Windows 98 one VWIN32
 * service); Sleep(0) is one (NtDelayExecution with a zero interval). The
 * DirectSound mixer worker (audio/runtime.c mixer_thread) waits once per
 * pass with WaitForSingleObject(changed, wait).
 *
 * Runs on a MAP_32BIT stack so the records' 32-bit pointers to stack
 * arrays stay meaningful on the x86-64 host.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
// clang-format off
#include <w32/kernel32.h>
#include <w32/shims.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
// clang-format on
#define CHECK(c)                                                               \
  do {                                                                         \
    if (!(c)) {                                                                \
      fprintf(stderr, "FAIL hlperf2 wait line %u: %s\n", __LINE__, #c);        \
      abort();                                                                 \
    }                                                                          \
  } while (0)
static struct w32_teb teb;
_Thread_local struct w32_teb *w32_model_teb;
void w32_diag(const char *a, const char *b, const char *c) {
  (void)a;
  (void)b;
  (void)c;
}
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { return s ? 317 : 0; }
static struct ciuki_w32_compat compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &compat; }
/* The APC registration of an alertable wait (apc.c): its kernel call is
 * counted as the real one makes it. */
int32_t w32_ciuki_call(void *, uint32_t);
int k32_apc_register(void) {
  struct ciuki_w32_apc_args a = {.action = W32_APC_REGISTER, .routine = 0x1000};
  a.header = K32_HEADER(W32_APC, a);
  return !w32_ciuki_call(&a, sizeof(a));
}
/* Kernel calls by "[3d] ops" key (operation << 16 | action). */
#define KEYS 16
static struct {
  uint32_t key, count;
} keys[KEYS];
static unsigned calls;
static unsigned faults;
static void count(uint32_t operation, uint32_t action) {
  uint32_t key = operation << 16 | (action & 0xffffu);
  calls++;
  for (unsigned i = 0; i < KEYS; i++)
    if (keys[i].count && keys[i].key == key) {
      keys[i].count++;
      return;
    }
  for (unsigned i = 0; i < KEYS; i++)
    if (!keys[i].count) {
      keys[i].key = key;
      keys[i].count = 1;
      return;
    }
  CHECK(0);
}
static void reset(void) {
  memset(keys, 0, sizeof(keys));
  calls = 0;
  faults = 0;
}
static unsigned key_count(uint32_t operation, uint32_t action) {
  for (unsigned i = 0; i < KEYS; i++)
    if (keys[i].count && keys[i].key == (operation << 16 | action))
      return keys[i].count;
  return 0;
}
/* Live regions of the model (demand-zero pages). */
#define REGIONS 64
static struct {
  uintptr_t base;
  uint32_t bytes;
} regions[REGIONS];
/* The pages of a region its user wrote: each was one demand-zero fault. */
static unsigned written_pages(uintptr_t base, uint32_t bytes) {
  unsigned written = 0;
  for (uint32_t page = 0; page < bytes; page += 4096) {
    const uint8_t *p = (const uint8_t *)(base + page);
    for (unsigned i = 0; i < 4096; i++)
      if (p[i]) {
        written++;
        break;
      }
  }
  return written;
}
/* Handles and their state in the kernel model. */
#define EVENT_A 0x104u
#define EVENT_B 0x108u
#define EVENT_C 0x10cu
static uint32_t last_handles[64], last_count, last_signal;
int32_t w32_ciuki_call(void *record, uint32_t n) {
  struct ciuki_w32_header *h = record;
  CHECK(n >= sizeof(*h) && h->size == n);
  if (h->operation == W32_VM_ALLOC) {
    struct ciuki_w32_vm *a = record;
    count(h->operation, 0);
    CHECK(n == sizeof(*a) && !a->address &&
          a->flags == (W32_MEM_RESERVE | W32_MEM_COMMIT | W32_MEM_TOP_DOWN) &&
          a->protect == W32_PAGE_READWRITE && a->bytes);
    uint32_t bytes = (a->bytes + 4095u) & ~4095u;
    void *p = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
    CHECK(p != MAP_FAILED && (uintptr_t)p + bytes <= UINT32_MAX);
    for (unsigned i = 0; i < REGIONS; i++)
      if (!regions[i].bytes) {
        regions[i].base = (uintptr_t)p;
        regions[i].bytes = bytes;
        a->address = (uint32_t)(uintptr_t)p;
        return 0;
      }
    CHECK(0);
  }
  if (h->operation == W32_VM_FREE) {
    struct ciuki_w32_vm *a = record;
    count(h->operation, 0);
    CHECK(n == sizeof(*a) && a->flags == W32_MEM_RELEASE);
    for (unsigned i = 0; i < REGIONS; i++)
      if (regions[i].bytes && regions[i].base == a->address) {
        faults += written_pages(regions[i].base, regions[i].bytes);
        CHECK(!munmap((void *)regions[i].base, regions[i].bytes));
        regions[i].bytes = 0;
        return 0;
      }
    CHECK(0);
  }
  if (h->operation == W32_APC) {
    struct ciuki_w32_apc_args *a = record;
    count(h->operation, a->action);
    CHECK(a->action == W32_APC_REGISTER);
    return 0;
  }
  if (h->operation == W32_SYSTEM) {
    struct ciuki_w32_system_args *a = record;
    count(h->operation, a->action);
    CHECK(n == sizeof(*a) && a->action == W32_S_YIELD);
    return 0;
  }
  CHECK(h->operation == W32_WAIT);
  struct ciuki_w32_wait_args *a = record;
  count(h->operation, 0);
  CHECK(n == sizeof(*a) && a->count <= 64);
  /* The kernel copies the handles (wait.c copy_from_user) before it blocks. */
  last_count = a->count;
  last_signal = a->signal;
  for (uint32_t i = 0; i < a->count; i++)
    last_handles[i] = ((const uint32_t *)(uintptr_t)a->handles)[i];
  CHECK(a->count ? a->handles != 0 : a->handles == 0);
  a->result = W32_WAIT_TIMEOUT;
  for (uint32_t i = 0; i < a->count; i++)
    if (last_handles[i] == EVENT_A) {
      a->result = i;
      break;
    }
  return 0;
}
static void *services_alloc(void *o, uint32_t n) {
  (void)o;
  /* services/ciuki.c map(o, 0, n, 0): one W32_VM_ALLOC, top down. */
  struct ciuki_w32_vm a = {.header = {1, sizeof(a), W32_VM_ALLOC, 0},
                           .bytes = n,
                           .flags = W32_MEM_RESERVE | W32_MEM_COMMIT | W32_MEM_TOP_DOWN,
                           .protect = W32_PAGE_READWRITE};
  return n && !w32_ciuki_call(&a, sizeof(a)) ? (void *)(uintptr_t)a.address : 0;
}
static void services_alloc_free(void *o, void *p, uint32_t n) {
  (void)o;
  (void)n;
  if (!p)
    return;
  /* services/ciuki.c release(): one W32_VM_FREE, MEM_RELEASE. */
  struct ciuki_w32_vm a = {.header = {1, sizeof(a), W32_VM_FREE, 0},
                           .address = (uint32_t)(uintptr_t)p,
                           .flags = W32_MEM_RELEASE};
  CHECK(!w32_ciuki_call(&a, sizeof(a)));
}
static const struct w32_services model_services = {.alloc = services_alloc, .free = services_alloc_free};
const struct w32_services *w32_get_services(void) { return &model_services; }
extern DWORD W32API SignalObjectAndWait(HANDLE, HANDLE, DWORD, BOOL);
extern DWORD W32API WaitForSingleObjectEx(HANDLE, DWORD, BOOL);
extern DWORD W32API WaitForMultipleObjects(DWORD, const HANDLE *, BOOL, DWORD);
static unsigned regions_live(void) {
  unsigned live = 0;
  for (unsigned i = 0; i < REGIONS; i++)
    live += regions[i].bytes != 0;
  return live;
}
/* One equivalent operation, its kernel calls and faults. */
struct cost {
  const char *name;
  unsigned calls, waits, vm_alloc, vm_free, faults, other;
};
static void line(const struct cost *c, unsigned windows_calls) {
  printf("HLPERF2 op=%s calls=%u waits=%u vm_alloc=%u vm_free=%u faults=%u other=%u windows_calls=%u\n", c->name,
         c->calls, c->waits, c->vm_alloc, c->vm_free, c->faults, c->other, windows_calls);
}
static struct cost measure(const char *name, unsigned repeats) {
  struct cost c = {.name = name,
                   .calls = calls / repeats,
                   .waits = key_count(W32_WAIT, 0) / repeats,
                   .vm_alloc = key_count(W32_VM_ALLOC, 0) / repeats,
                   .vm_free = key_count(W32_VM_FREE, 0) / repeats,
                   .faults = faults / repeats};
  c.other = c.calls - c.waits - c.vm_alloc - c.vm_free;
  CHECK(calls % repeats == 0 && faults % repeats == 0);
  CHECK(!regions_live()); /* every region the operation took was released */
  return c;
}
/* fx-hlperf2 bound: one kernel call per non-alertable wait, no VM call, no
 * fault, as on Windows. --report prints without the bounds (for the base
 * revision's core.c, whose counts the report quotes). */
static int bounded = 1;
static void expect(const struct cost *c, unsigned calls_wanted, unsigned waits_wanted) {
  if (!bounded)
    return;
  CHECK(c->calls == calls_wanted && c->waits == waits_wanted && !c->vm_alloc && !c->vm_free && !c->faults);
}
static void *run(void *unused) {
  (void)unused;
  w32_model_teb = &teb;
  enum { PASSES = 1000 };
  /* The DirectSound mixer worker: one WaitForSingleObject(changed, wait) a
   * pass, the event not signalled (a timeout: the next refill is due). */
  reset();
  for (unsigned i = 0; i < PASSES; i++) {
    CHECK(WaitForSingleObject((HANDLE)(uintptr_t)EVENT_B, 3) == W32_WAIT_TIMEOUT);
    CHECK(last_count == 1 && last_handles[0] == EVENT_B && !last_signal);
  }
  struct cost mixer = measure("mixer-pass(WaitForSingleObject)", PASSES);
  line(&mixer, 1);
  expect(&mixer, 1, 1);
  /* A signalled wait, and the Ex form. */
  reset();
  for (unsigned i = 0; i < PASSES; i++) {
    CHECK(WaitForSingleObjectEx((HANDLE)(uintptr_t)EVENT_A, 0, 0) == 0);
    CHECK(last_count == 1 && last_handles[0] == EVENT_A);
  }
  struct cost single = measure("WaitForSingleObjectEx(signalled)", PASSES);
  line(&single, 1);
  expect(&single, 1, 1);
  /* Three handles, the third signalled; then the 64-handle maximum. */
  reset();
  HANDLE three[3] = {(HANDLE)(uintptr_t)EVENT_B, (HANDLE)(uintptr_t)EVENT_C, (HANDLE)(uintptr_t)EVENT_A};
  for (unsigned i = 0; i < PASSES; i++) {
    CHECK(WaitForMultipleObjects(3, three, 0, 10) == 2);
    CHECK(last_count == 3 && last_handles[0] == EVENT_B && last_handles[1] == EVENT_C && last_handles[2] == EVENT_A);
  }
  struct cost multiple = measure("WaitForMultipleObjects(3)", PASSES);
  line(&multiple, 1);
  expect(&multiple, 1, 1);
  reset();
  HANDLE many[64];
  for (unsigned i = 0; i < 64; i++)
    many[i] = (HANDLE)(uintptr_t)(0x1000u + 4u * i);
  CHECK(WaitForMultipleObjectsEx(64, many, 1, 0, 0) == W32_WAIT_TIMEOUT && last_count == 64);
  for (unsigned i = 0; i < 64; i++)
    CHECK(last_handles[i] == 0x1000u + 4u * i);
  struct cost maximum = measure("WaitForMultipleObjectsEx(64)", 1);
  line(&maximum, 1);
  expect(&maximum, 1, 1);
  /* Refusals are made in user mode, before any kernel call. */
  reset();
  CHECK(WaitForMultipleObjects(0, three, 0, 0) == ~0u && GetLastError() == 87);
  CHECK(WaitForMultipleObjects(65, many, 0, 0) == ~0u && GetLastError() == 87);
  CHECK(WaitForMultipleObjects(2, 0, 0, 0) == ~0u && GetLastError() == 87);
  CHECK(!calls);
  /* SignalObjectAndWait: the signal rides in the same record. */
  reset();
  for (unsigned i = 0; i < PASSES; i++) {
    CHECK(SignalObjectAndWait((HANDLE)(uintptr_t)EVENT_C, (HANDLE)(uintptr_t)EVENT_A, 5, 0) == 0);
    CHECK(last_count == 1 && last_handles[0] == EVENT_A && last_signal == EVENT_C);
  }
  struct cost signal_wait = measure("SignalObjectAndWait", PASSES);
  line(&signal_wait, 1);
  expect(&signal_wait, 1, 1);
  /* Sleep(0): the yield; Sleep(n): one wait with no handle. */
  reset();
  for (unsigned i = 0; i < PASSES; i++)
    Sleep(0);
  struct cost yield = measure("Sleep(0)", PASSES);
  line(&yield, 1);
  if (bounded)
    CHECK(yield.calls == 1 && key_count(W32_SYSTEM, W32_S_YIELD) == PASSES && !yield.waits && !yield.faults);
  reset();
  for (unsigned i = 0; i < PASSES; i++) {
    Sleep(2);
    CHECK(!last_count);
  }
  struct cost sleep = measure("Sleep(2)", PASSES);
  line(&sleep, 1);
  expect(&sleep, 1, 1);
  /* An alertable Sleep(0) still yields, registers the dispatcher and waits
   * for zero time, so a queued APC runs (WAIT_IO_COMPLETION). */
  reset();
  CHECK(SleepEx(0, 1) == 0);
  struct cost alertable = measure("SleepEx(0,TRUE)", 1);
  line(&alertable, 1);
  if (bounded)
    CHECK(alertable.calls == 3 && key_count(W32_SYSTEM, W32_S_YIELD) == 1 && key_count(W32_APC, W32_APC_REGISTER) == 1 &&
          alertable.waits == 1 && !alertable.faults);
  return 0;
}
int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  bounded = !(argc == 2 && !strcmp(argv[1], "--report"));
  const size_t bytes = 1024 * 1024;
  void *stack = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
  CHECK(stack != MAP_FAILED && (uintptr_t)stack + bytes <= UINT32_MAX);
  pthread_attr_t attr;
  pthread_t thread;
  CHECK(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, bytes));
  CHECK(!pthread_create(&thread, &attr, run, 0) && !pthread_join(thread, 0));
  puts(bounded ? "PASS fx-hlperf2 waits: one kernel call per non-alertable wait, no VM call or fault (Windows: one)"
               : "DONE fx-hlperf2 waits report (no bounds)");
  return 0;
}
