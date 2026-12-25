/* f5-20A named kernel objects through the production core.c/wide.c records
 * (OpenSemaphoreA/W, OpenEventW, CreateSemaphoreW, CreateFileMappingW) on a
 * low-address stack so the copied 32-bit name pointers stay meaningful.
 * Mock object transport; the kernel side is covered by the object suite.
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
      fprintf(stderr, "core upper line %u: %s\n", __LINE__, #c);               \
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
static struct {
  WCHAR name[261];
  DWORD type;
} objects[8];
static DWORD last_maximum, last_value, last_access, sections;
static int same(const WCHAR *a, const WCHAR *b) {
  for (;; a++, b++) {
    if (*a != *b)
      return 0;
    if (!*a)
      return 1;
  }
}
static void copy(WCHAR *d, const WCHAR *s) {
  unsigned i = 0;
  for (; s[i] && i < 260; i++)
    d[i] = s[i];
  d[i] = 0;
}
static WCHAR section_name[261];
static DWORD section_protect, section_kind;
/* fx-safedisc round 6: the kernel's answer to a protection record. The
 * default build models every ordinary process (UNTRACED: one record, then
 * none); -DK32_PROTECT_TRACED models the SafeDisc process. */
#ifdef K32_PROTECT_TRACED
#define PROTECT_ANSWER CIUKI_W32_DIAG_PROTECT_TRACED
#else
#define PROTECT_ANSWER CIUKI_W32_DIAG_PROTECT_UNTRACED
#endif
static unsigned protect_calls;
static char protect_payload[209];
/* fx-safedisc round 7: the version shim's answer, kernel32's allocator, and
 * one image (or private) region 0x401000-0x404000 whose protection the
 * VirtualQuery/VirtualProtect records and the write record model. */
static struct ciuki_w32_compat compat;
const struct ciuki_w32_compat *w32_shim_current(void) { return &compat; }
static void *model_alloc(void *o, uint32_t n) {
  (void)o;
  return malloc(n);
}
static void model_free(void *o, void *p, uint32_t n) {
  (void)o;
  (void)n;
  free(p);
}
static const struct w32_services model_services = {.alloc = model_alloc, .free = model_free};
const struct w32_services *w32_get_services(void) { return &model_services; }
#define REGION_BASE 0x401000u
#define REGION_END 0x404000u
static uint32_t page_protect = W32_PAGE_EXECUTE_READ, page_type = 0x1000000u /* MEM_IMAGE */;
static uint32_t protect_count, protect_log[2], protect_base, protect_bytes, memory_writes;
static int exec_refused; /* round 8: the kernel refuses an execute page (shared view, guard page) */
static int writable(uint32_t p) {
  p &= 0xffu;
  return p == 0x04 || p == 0x08 || p == W32_PAGE_EXECUTE_READWRITE || p == W32_PAGE_EXECUTE_WRITECOPY;
}
int32_t w32_ciuki_call(void *record, uint32_t n) {
  struct ciuki_w32_header *h = record;
  if (h->operation == W32_DIAGNOSTIC) {
    struct ciuki_w32_diagnostic *a = record;
    CHECK(n == sizeof(*a) && a->kind == 1 && !a->status && !a->pid && !a->tid);
    memcpy(protect_payload, a->payload, sizeof(a->payload));
    protect_payload[208] = 0;
    /* The record the kernel accepts: printable, terminated, one
     * "protect check=TOKEN module=kernel32.dll" line (records.c, diag_token). */
    CHECK(strlen(protect_payload) < 208 && !strncmp(protect_payload, "protect check=", 14));
    const char *module = strstr(protect_payload, " module=kernel32.dll");
    CHECK(module && !module[20] && module - protect_payload - 14 <= 127);
    for (const char *p = protect_payload + 14; p < module; p++)
      CHECK((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || strchr("._-@?$:#", *p));
    protect_calls++;
    SetLastError(0xdead);   /* the facade preserves the caller's error */
    a->status = PROTECT_ANSWER;
    return 0;
  }
  if (h->operation == W32_CONTEXT) {
    struct ciuki_w32_context_args *a = record;
    CHECK(n == sizeof(*a) && a->action == W32_CTX_GET && a->flags == 0x10010u);
    ((struct w32_context *)(uintptr_t)a->context)->Dr7 = 0x400;
    return 0;
  }
  if (h->operation == W32_SYSTEM) {
    struct ciuki_w32_system_args *a = record;
    CHECK(n == sizeof(*a));
    if(a->action==W32_S_PROCESS_BASIC){
      a->error=a->handle==0x99?6:a->handle==0x88?5:0;return 0;
    }
    CHECK(a->action == W32_S_READ_MEMORY || a->action == W32_S_WRITE_MEMORY);
    if (a->handle != K32_PTR(K32_INVALID)) { /* only the caller's own process */
      a->error = 5;
      return 0;
    }
    CHECK(a->action == W32_S_WRITE_MEMORY && !a->error && !a->result);
    memory_writes++;
    CHECK(a->high >= REGION_BASE && a->high < REGION_END);
    /* fx-safedisc round 8 (system.c nt_exec_span): an NT-version process's
     * own execute pages are written by the kernel, protection unchanged. */
    uint32_t kind = page_protect & ~0x200u /* PAGE_NOCACHE */;
    int nt = (compat.mask & W32_SHIM_BIT(W32_SH_VERSION)) && compat.version >= 3;
    if (writable(page_protect) || (nt && !exec_refused && (kind == W32_PAGE_EXECUTE || kind == W32_PAGE_EXECUTE_READ)))
      a->result = a->extra;
    else a->error = 299; /* system.c: a destination ua_pin cannot write */
    return 0;
  }
  if (h->operation == W32_VM_QUERY) {
    struct ciuki_w32_query *a = record;
    CHECK(n == sizeof(*a) && a->address >= REGION_BASE && a->address < REGION_END);
    uint32_t base = a->address & ~0xfffu;
    a->info = (struct ciuki_w32_memory_info){.base = base, .allocation_base = REGION_BASE,
        .allocation_protect = W32_PAGE_EXECUTE_WRITECOPY, .region_size = REGION_END - base,
        .state = 0x1000, .protect = page_protect, .type = page_type};
    return 0;
  }
  if (h->operation == W32_VM_PROTECT) {
    struct ciuki_w32_vm *a = record;
    CHECK(n == sizeof(*a) && !a->flags);
    protect_log[protect_count++ & 1] = a->protect;
    if (protect_count == 1) {
      protect_base = a->address;
      protect_bytes = a->bytes;
    } else
      CHECK(a->address == protect_base && a->bytes == protect_bytes);
    a->old_protect = page_protect;
    page_protect = a->protect;
    return 0;
  }
  if (h->operation == W32_SECTION) {
    struct ciuki_w32_section_args *a = record;
    CHECK(n == sizeof(*a) && a->name);
    copy(section_name, (const WCHAR *)(uintptr_t)a->name);
    section_protect = a->protect;
    section_kind = a->kind;
    a->result = 0x40 + 4 * sections++;
    for (unsigned i = 0; i < 8; i++) /* fx-hlrun: OpenFileMapping finds it */
      if (!objects[i].type) {
        objects[i].type = W32_OBJ_SECTION;
        copy(objects[i].name, section_name);
        break;
      }
    return 0;
  }
  CHECK(h->operation == W32_OBJECT && n == sizeof(struct ciuki_w32_object_args));
  struct ciuki_w32_object_args *a = record;
  const WCHAR *name = (const WCHAR *)(uintptr_t)a->name;
  last_maximum = a->maximum;
  last_value = a->value;
  last_access = a->access;
  if (a->action == W32_OBJ_CLOSE) {
    a->error = 6;
    return 0;
  }
  CHECK(a->action == W32_OBJ_CREATE || a->action == W32_OBJ_OPEN);
  if (a->type == W32_OBJ_SEMAPHORE && (!a->maximum || a->value > a->maximum)) {
    a->error = 87;
    return 0;
  }
  for (unsigned i = 0; i < 8; i++)
    if (name && objects[i].type && same(objects[i].name, name)) {
      if (objects[i].type != a->type)
        a->error = 6;
      else {
        a->result = 0x100 + 4 * i;
        a->error = a->action == W32_OBJ_CREATE ? 183 : 0;
      }
      return 0;
    }
  if (a->action == W32_OBJ_OPEN) {
    a->error = 2;
    return 0;
  }
  for (unsigned i = 0; i < 8; i++)
    if (!objects[i].type) {
      objects[i].type = a->type;
      if (name)
        copy(objects[i].name, name);
      a->result = 0x100 + 4 * i;
      return 0;
    }
  a->error = 8;
  return 0;
}
extern HANDLE W32API CreateSemaphoreA(SECURITY_ATTRIBUTES *, LONG, LONG, const char *);
extern HANDLE W32API OpenSemaphoreA(DWORD, BOOL, const char *);
extern HANDLE W32API OpenSemaphoreW(DWORD, BOOL, const WCHAR *);
extern HANDLE W32API CreateSemaphoreW(SECURITY_ATTRIBUTES *, LONG, LONG, const WCHAR *);
extern HANDLE W32API OpenEventW(DWORD, BOOL, const WCHAR *);
extern HANDLE W32API CreateEventA(SECURITY_ATTRIBUTES *, BOOL, BOOL, const char *);
extern HANDLE W32API CreateFileMappingW(HANDLE, SECURITY_ATTRIBUTES *, DWORD, DWORD, DWORD,
                                        const WCHAR *);
/* fx-safedisc round 6: the protection records of the APIs a check uses. */
extern BOOL W32API ReadProcessMemory(HANDLE, const void *, void *, DWORD, DWORD *);
extern BOOL W32API GetThreadContext(HANDLE, struct w32_context *);
extern HANDLE W32API OpenProcess(DWORD, BOOL, DWORD);
extern DWORD W32API GetCurrentProcessId(void);
extern void W32API OutputDebugStringA(const char *);
extern HANDLE W32API OpenFileMappingA(DWORD, BOOL, const char *);
extern BOOL W32API CheckRemoteDebuggerPresent(HANDLE,BOOL *);
static void debugger_queries(void){
  BOOL present=1;SetLastError(0x1234);
  CHECK(CheckRemoteDebuggerPresent((HANDLE)(intptr_t)-1,&present)&&!present&&GetLastError()==0x1234);
  present=1;CHECK(!CheckRemoteDebuggerPresent((HANDLE)0x99,&present)&&present&&GetLastError()==6);
  CHECK(!CheckRemoteDebuggerPresent((HANDLE)0x88,&present)&&present&&GetLastError()==5);
  CHECK(!CheckRemoteDebuggerPresent(0,&present)&&present&&GetLastError()==87);
  CHECK(!CheckRemoteDebuggerPresent((HANDLE)0x40,0)&&GetLastError()==87);
  CHECK(!CloseHandle((HANDLE)0x99)&&GetLastError()==6); /* no debug exception */
  puts("PASS R14 CheckRemoteDebuggerPresent: self/invalid/denied/null, last error, invalid CloseHandle without debugger");
}
static void protect_checks(void) {
#ifdef K32_PROTECT_TRACED
  teb.ClientId.UniqueProcess=(void *)35;
  SetLastError(0x1234);
  CHECK(GetCurrentProcessId()==35 && GetLastError()==0x1234);
  CHECK(!strcmp(protect_payload,"protect check=GetCurrentProcessId:pid_hex-23 module=kernel32.dll"));
  unsigned before = protect_calls;
  SetLastError(0x1234);
  CHECK(!OpenFileMappingA(4, 0, "SAFEDISC_ERROR_0000000F") && GetLastError() == 2);
  CHECK(!strcmp(protect_payload, "protect check=OpenFileMapping:ok-0:error-00000002:name-SAFEDISC_ERROR_0000000F module=kernel32.dll"));
  CHECK(!OpenFileMappingA(4, 0, "a b/c\xe9") && GetLastError() == 2);
  CHECK(!strcmp(protect_payload, "protect check=OpenFileMapping:ok-0:error-00000002:name-a_b_c_ module=kernel32.dll"));
  char long_name[300];
  memset(long_name, 'n', 299);
  long_name[299] = 0;
  OpenFileMappingA(4, 0, long_name);   /* bounded: the record's check stays one 127-character token */
  /* OutputDebugString: the length and the caller's last error, never the text. */
  SetLastError(0x1234);
  OutputDebugStringA("secret text");
  CHECK(GetLastError() == 0x1234);
  CHECK(!strcmp(protect_payload, "protect check=OutputDebugString:length-b:lasterror-1234 module=kernel32.dll"));
  SetLastError(7);
  CHECK(!OpenProcess(0x400, 0, 77) && GetLastError() == 2);
  CHECK(!strcmp(protect_payload, "protect check=OpenProcess:pid_hex-4d:access-400:self-0:error-2 module=kernel32.dll"));
  CHECK(!OpenProcess(0x1f0fff, 0, 34) && GetLastError() == 2);
  CHECK(!strcmp(protect_payload, "protect check=OpenProcess:pid_hex-22:access-1f0fff:self-0:error-2 module=kernel32.dll"));
  uint8_t buffer[16];
  DWORD done = 99;
  CHECK(!ReadProcessMemory((HANDLE)0x88, (void *)0x401000, buffer, sizeof(buffer), &done) && GetLastError() == 5 && !done);
  CHECK(!strcmp(protect_payload, "protect check=ReadProcessMemory:handle-88:address-401000:size-10:error-5:done-0 module=kernel32.dll"));
  struct w32_context context = {.ContextFlags = 0x10010};
  SetLastError(3);
  CHECK(GetThreadContext((HANDLE)(intptr_t)-2, &context) && context.Dr7 == 0x400 && GetLastError() == 3);
  CHECK(!strcmp(protect_payload, "protect check=GetThreadContext:flags-10010:thread-fffffffe:error-0:dr7-400 module=kernel32.dll"));
  CHECK(!CloseHandle((HANDLE)0xbaadf00d) && GetLastError() == 6);
  CHECK(!strcmp(protect_payload, "protect check=CloseHandle:handle-baadf00d:error-6 module=kernel32.dll"));
  CHECK(protect_calls - before == 9);
  printf("PASS fx-safedisc round 6 KERNEL32 protection records (traced): mapping names, debug output, process, memory, "
         "context, invalid handle; records=%u\n", protect_calls);
#else
  /* An ordinary process: the first record is answered UNTRACED and no
   * other is sent; every result and last error is the same. */
  CHECK(protect_calls == 1);
  CHECK(!OpenProcess(0x400, 0, 77) && GetLastError() == 2);
  OutputDebugStringA("x");
  CHECK(!CloseHandle((HANDLE)0xbaadf00d) && GetLastError() == 6);
  CHECK(protect_calls == 1);
  puts("PASS fx-safedisc round 6 KERNEL32 protection records (untraced): one record, then none");
#endif
}
/* fx-safedisc round 7: a process given the Windows NT version answer
 * (version@1 nt4, 2000 or xp) gets NT's OutputDebugString last error and
 * NT's WriteProcessMemory on its own execute and execute-read pages; a
 * Windows 98 process (no version answer, or 95/ME) keeps both answers.
 * Round 8 (M1): the kernel writes those pages (system.c nt_exec_span), so
 * KERNEL32 sends one write and never queries or changes a protection. */
extern BOOL W32API WriteProcessMemory(HANDLE, void *, const void *, DWORD, DWORD *);
extern void W32API OutputDebugStringW(const WCHAR *);
static int nt_write(uint32_t address, uint32_t protect, uint32_t type) {
  const uint8_t code[4] = {0x90, 0x90, 0x90, 0xc3};
  DWORD done = 99;
  page_protect = protect;
  page_type = type;
  protect_count = protect_log[0] = protect_log[1] = protect_base = protect_bytes = 0;
  unsigned writes = memory_writes;
  SetLastError(0x1234);
  BOOL ok = WriteProcessMemory(K32_INVALID, (void *)(uintptr_t)address, code, sizeof(code), &done);
  CHECK(page_protect == protect && !protect_count); /* no protection call */
  CHECK(memory_writes - writes == 1);
  if (ok) CHECK(done == 4 && GetLastError() == 0x1234);
  else CHECK(!done && GetLastError() == 299);
  return ok;
}
static void nt_version_checks(void) {
  const WCHAR text[] = {'x', 0x20ac, 0};
  for (uint32_t v = 0; v <= 5; v++)
    for (uint32_t bit = 0; bit < 2; bit++) {
      compat.mask = bit ? W32_SHIM_BIT(W32_SH_VERSION) : 0;
      compat.version = v;
      int nt = bit && v >= 3;
      SetLastError(0x1234);
      OutputDebugStringA("x");
      CHECK(GetLastError() == (nt ? 2u : 0x1234u));
      SetLastError(0x1234);
      OutputDebugStringW(text);
      CHECK(GetLastError() == (nt ? 2u : 0x1234u));
      CHECK(nt_write(0x401010, W32_PAGE_EXECUTE_READ, 0x1000000u) == nt);
    }
  /* XP: image and private execute pages, across a page boundary. */
  compat.mask = W32_SHIM_BIT(W32_SH_VERSION);
  compat.version = 5;
  CHECK(nt_write(0x401ffe, W32_PAGE_EXECUTE, 0x1000000u));
  CHECK(nt_write(0x403ffe, W32_PAGE_EXECUTE_READ, 0x1000000u));
  CHECK(nt_write(0x402000, W32_PAGE_EXECUTE_READ, W32_MEM_PRIVATE));
  /* Writable pages are written; read-only and no-access pages keep 299. */
  CHECK(nt_write(0x402000, W32_PAGE_EXECUTE_READWRITE, W32_MEM_PRIVATE));
  CHECK(!nt_write(0x402000, 0x02 /* PAGE_READONLY */, 0x1000000u));
  CHECK(!nt_write(0x402000, 0x01 /* PAGE_NOACCESS */, W32_MEM_PRIVATE));
  /* Round 8: the kernel's refusal of an execute page (a shared, non-COW
   * view; a guard page) is final: no VirtualProtect pair and second write
   * around it (round 7's, which wrote a shared view's bytes: review L3). */
  exec_refused = 1;
  CHECK(!nt_write(0x401010, W32_PAGE_EXECUTE_READ, 0x40000u /* MEM_MAPPED */));
  CHECK(!nt_write(0x401010, W32_PAGE_EXECUTE | 0x100u /* PAGE_GUARD */, 0x1000000u));
  exec_refused = 0;
  /* Another process: the kernel's 5, never a protection change. */
  DWORD done = 99;
  const uint8_t one = 0xcc;
  CHECK(!WriteProcessMemory((HANDLE)0x88, (void *)0x401000, &one, 1, &done) && GetLastError() == 5 && !done);
  memset(&compat, 0, sizeof(compat));
  page_protect = W32_PAGE_EXECUTE_READ;
  page_type = 0x1000000u;
  puts("PASS fx-safedisc round 7 KERNEL32 NT version: OutputDebugString last error 2, WriteProcessMemory "
       "on own execute pages; Windows 98 answers kept");
  puts("PASS fx-safedisc round 8 KERNEL32 WriteProcessMemory: one kernel write, no protection query or change");
}
static void *run(void *unused) {
  (void)unused;
  w32_model_teb = &teb;
  HANDLE sem = CreateSemaphoreA(0, 1, 4, "f520");
  CHECK(sem == (HANDLE)0x100);
  CHECK(OpenSemaphoreA(0x1f0003, 0, "f520") == sem && last_access == 0x1f0003 &&
        last_maximum == 1 && last_value == 0 && GetLastError() == 0);
  CHECK(!OpenSemaphoreA(0x1f0003, 0, "none") && GetLastError() == 2);
  CHECK(!OpenSemaphoreA(2, 0, 0) && GetLastError() == 87);
  HANDLE event = CreateEventA(0, 1, 0, "evt\xe9");
  CHECK(event == (HANDLE)0x104);
  CHECK(!OpenSemaphoreA(2, 0, "evt\xe9") && GetLastError() == 6);
  char long_name[300];
  memset(long_name, 'n', 299);
  long_name[299] = 0;
  CHECK(!OpenSemaphoreA(2, 0, long_name));
  const WCHAR wide_sem[] = {'f', '5', '2', '0', 0}, event_name[] = {'e', 'v', 't', 0xe9, 0},
              han[] = {0x4e00, 0};
  CHECK(OpenSemaphoreW(3, 0, wide_sem) == sem && last_access == 3);
  CHECK(!OpenSemaphoreW(3, 0, han) && GetLastError() == 123);
  CHECK(OpenEventW(2, 0, event_name) == event && last_access == 2);
  CHECK(!OpenEventW(2, 0, wide_sem) && GetLastError() == 6);
  HANDLE second = CreateSemaphoreW(0, 0, 2, event_name);
  CHECK(!second && GetLastError() == 6);
  const WCHAR fresh[] = {'w', 0x20ac, 0};
  second = CreateSemaphoreW(0, 0, 2, fresh);
  CHECK(second == (HANDLE)0x108 && last_maximum == 2 && objects[2].name[1] == 0x20ac);
  CHECK(CreateSemaphoreW(0, 0, 2, fresh) == second && GetLastError() == 183);
  CHECK(!CreateSemaphoreW(0, 3, 2, 0) && GetLastError() == 87);
  CHECK(CreateFileMappingW(K32_INVALID, 0, 4, 0, 4096, fresh) == (HANDLE)0x40 &&
        section_name[1] == 0x20ac && !section_name[2]);
  CHECK(!CreateFileMappingW(K32_INVALID, 0, 4, 0, 4096, han) && GetLastError() == 123);
  /* fx-hlrun: OpenFileMappingA/W open the named section with full access
   * (Windows 9x does not check section access); no name is 87 without a
   * record, an unknown name 2, another object type 6. */
  extern HANDLE W32API OpenFileMappingA(DWORD, BOOL, const char *);
  extern HANDLE W32API OpenFileMappingW(DWORD, BOOL, const WCHAR *);
  const WCHAR mapping[] = {'H', 'L', 'm', 'a', 'p', 0};
  CHECK(CreateFileMappingW(K32_INVALID, 0, 4, 0, 4096, mapping) == (HANDLE)0x44);
  HANDLE opened = OpenFileMappingA(4 /* FILE_MAP_READ */, 0, "HLmap");
  CHECK(opened && last_access == ~0u && GetLastError() == 0);
  CHECK(OpenFileMappingW(2, 0, mapping) == opened && last_access == ~0u);
  last_access = 0;
  CHECK(!OpenFileMappingA(4, 0, 0) && GetLastError() == 87 && last_access == 0);
  CHECK(!OpenFileMappingW(4, 0, 0) && GetLastError() == 87);
  CHECK(!OpenFileMappingA(4, 0, "nothing") && GetLastError() == 2);
  CHECK(!OpenFileMappingA(4, 0, "evt\xe9") && GetLastError() == 6);
  /* fx-inst-engines round 3: the section attributes are split off flProtect before the record (Wine 10.0
   * kernelbase CreateFileMappingW, server get_mapping_flags); Wine's DPLAYX passes PAGE_READWRITE | SEC_COMMIT. */
  const WCHAR dplayx[] = {'W', 'I', 'N', 'E', '_', 'D', 'P', 'L', 'A', 'Y', 'X', '_', 'F', 'M', 0};
  CHECK(CreateFileMappingW(K32_INVALID, 0, 4 | 0x08000000u, 0, 0x24000, dplayx) && GetLastError() == 0 &&
        section_protect == 4 && section_kind == W32_SEC_PAGEFILE);
  CHECK(CreateFileMappingW(K32_INVALID, 0, 4 | 0x04000000u, 0, 4096, dplayx) && section_protect == 4);   /* SEC_RESERVE */
  CHECK(CreateFileMappingW(K32_INVALID, 0, 2 | 0x10000000u, 0, 4096, dplayx) && section_protect == (2 | 0x200u));
  CHECK(CreateFileMappingW(K32_INVALID, 0, 4 | 0x40000000u, 0, 4096, dplayx) && section_protect == 4);   /* write-combine */
  CHECK(CreateFileMappingW(K32_INVALID, 0, 0, 0, 4096, dplayx) && section_protect == 2);   /* 9x: PAGE_READONLY */
  unsigned before = sections;
  CHECK(!CreateFileMappingW(K32_INVALID, 0, 2 | 0x01000000u, 0, 4096, dplayx) && GetLastError() == 87);  /* SEC_IMAGE */
  CHECK(!CreateFileMappingW(K32_INVALID, 0, 4 | 0x0c000000u, 0, 4096, dplayx) && GetLastError() == 87);  /* both */
  CHECK(!CreateFileMappingW(K32_INVALID, 0, 4 | 0x88000000u, 0, 4096, dplayx) && GetLastError() == 87);  /* large */
  CHECK(!CreateFileMappingW(K32_INVALID, 0, 4 | 0x00800000u, 0, 4096, dplayx) && GetLastError() == 87);  /* SEC_FILE */
  CHECK(sections == before);
  puts("PASS fx-inst-engines CreateFileMapping: SEC_COMMIT/RESERVE/NOCACHE/WRITECOMBINE split off, SEC_IMAGE/LARGE_PAGES refused");
  protect_checks();
  debugger_queries();
  nt_version_checks();
  return 0;
}
int main(void) {
  const size_t bytes = 1024 * 1024;
  void *stack = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT,
                     -1, 0);
  CHECK(stack != MAP_FAILED && (uintptr_t)stack + bytes <= UINT32_MAX);
  pthread_attr_t attr;
  pthread_t thread;
  CHECK(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, bytes));
  CHECK(!pthread_create(&thread, &attr, run, 0) && !pthread_join(thread, 0));
  puts("PASS kernel32 core f5-20A named semaphore event mapping records");
  return 0;
}
