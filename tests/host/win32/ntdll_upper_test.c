/* f5-20A NTDLL native services for the reused Wine DLLs: NT registry over a
 * w32srv protocol model, virtual memory/handle/time/file queries over a
 * copied-record model, bitmaps, random, image RVAs, string services.
 * Production ntdll sources; runs on a low-address stack because the file
 * query hands 32-bit buffer addresses to the transport. ASan/UBSan.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#define _GNU_SOURCE
// clang-format off
#include <w32/ldr.h>
#include <w32/server.h>
#include <ciuki/w32_core.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
// clang-format on
typedef uint32_t DWORD;
#define CHECK(c)                                                               \
  do {                                                                         \
    checks++;                                                                  \
    if (!(c)) {                                                                \
      fprintf(stderr, "ntdll upper line %u: %s\n", __LINE__, #c);              \
      abort();                                                                 \
    }                                                                          \
  } while (0)
static unsigned checks;
/* fx-w32user: the process the PROCESS_BASIC/QUERY_PRIORITY fixture answers. */
static uint32_t basic_priority=8,priority_win32=0x20,priority_error;
static struct w32_teb teb;
static struct w32_peb peb;
static char process_note[96];
void w32_diag(const char *event, const char *module, const char *detail) {
  CHECK(!strcmp(event,"protect") && !strcmp(module,"ntdll.dll"));
  snprintf(process_note,sizeof(process_note),"%s",detail);
  teb.LastErrorValue=0xdead;
}
_Thread_local struct w32_teb *w32_model_teb;
const struct w32_services *w32_get_services(void) { return 0; }
/* Synthetic host fault delivery through the production SEH guard/unwind. */
W32_NORETURN void w32_terminate(uint32_t status){(void)status;abort();}
void W32API RtlRaiseException(struct w32_exception *r){(void)r;abort();}
/* A readable address can fail only on a store, including a store on the
 * second page. Count every request, even one that would fail anyway. */
static void *write_denied, *revoke_on_success;
static unsigned requests;
void *w32_copy(void *d,const void *s,uint32_t n){
    if(d==(void *)0x10000 || s==(void *)0x10000 ||
       (write_denied && (uintptr_t)write_denied-(uintptr_t)d<n)){
        struct w32_exception r={.ExceptionCode=0xc0000005};struct w32_context c={0};
        struct w32_seh *frame=NtCurrentTeb()->Tib.ExceptionList,*dispatch=0;
        frame->Handler(&r,frame,&c,&dispatch);abort();
    }
    return memmove(d,s,n);
}
void *w32_fill(void *d, uint8_t v, uint32_t n) { return memset(d, v, n); }
uint32_t w32_strlen(const char *s) { return s ? (uint32_t)strlen(s) : 0; }
uint16_t w32_u16(const void *p) {
  uint16_t v;
  memcpy(&v, p, 2);
  return v;
}
uint32_t w32_u32(const void *p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}
void w32_put32(void *p, uint32_t v) { memcpy(p, &v, 4); }
static int heap_blocks;
void *W32API RtlAllocateHeap(void *h, ULONG f, uint32_t n) {
  CHECK(h == (void *)&peb && !f);
  heap_blocks++;
  return malloc(n);
}
BOOLEAN W32API RtlFreeHeap(void *h, ULONG f, void *p) {
  CHECK(h == (void *)&peb && !f);
  heap_blocks--;
  free(p);
  return 1;
}
/* Copied-record transport model. */
static int32_t transport_status;
static DWORD injected, closed, vm_flags;
static DWORD wait_result = 258, wait_error, wait_calls, wait_ms, wait_count, wait_alert, wait_handle;
static int64_t wait_clock = 0x01dc000012345678ll;
static DWORD apc_registered;
static DWORD wait_all, signaled;
int32_t w32_ciuki_call(void *record, uint32_t n) {
  requests++;
  struct ciuki_w32_header *h = record;
  if (transport_status)
    return transport_status;
  if (h->operation == W32_COUNTER) {
    struct ciuki_w32_counter *a = record;
    CHECK(n == sizeof(*a));
    a->value_lo = 3; a->value_hi = 7; a->frequency_lo = 1193182;
    return 0;
  }
  if (h->operation == W32_VM_QUERY) {
    struct ciuki_w32_query *a = record;
    CHECK(n == sizeof(*a));
    a->info.base = a->address & ~4095u;
    a->info.region_size = 4096;
    a->info.protect = 4;
    return 0;
  }
  if (h->operation == W32_VM_PROTECT || h->operation == W32_VM_FREE) {
    struct ciuki_w32_vm *a = record;
    CHECK(n == sizeof(*a));
    if (h->operation == W32_VM_PROTECT) {
      CHECK(a->address == 0x600123 && a->bytes == 4096 && a->protect == 2);
      write_denied = revoke_on_success;
      a->old_protect = 4;
    } else if (a->flags == W32_MEM_DECOMMIT) {
      CHECK(a->address == 0x600123 && a->bytes == 4096);
    } else CHECK(a->flags == W32_MEM_RELEASE && !a->bytes);
    return 0;
  }
  if (h->operation == W32_VM_ALLOC) {
    struct ciuki_w32_vm *a = record;
    CHECK(n == sizeof(*a));
    vm_flags = a->flags;
    a->address = a->address ? a->address & ~0xfffu : 0x500000;
    return 0;
  }
  if (h->operation == W32_OBJECT) {
    struct ciuki_w32_object_args *a = record;
    if (a->type) {
      static ULONG event;
      CHECK(n==sizeof(*a) && a->handle==0x40);
      if (a->type==W32_OBJ_EVENT) {
        a->result=event;
        CHECK(a->action==W32_OBJ_SET || a->action==W32_OBJ_RESET || a->action==W32_OBJ_PULSE);
        event=a->action==W32_OBJ_SET;
      } else {
        CHECK(a->action==W32_OBJ_RELEASE);
        if (a->type==W32_OBJ_MUTEX) a->error=W32_ERROR_NOT_OWNER;
        else {
          CHECK(a->type==W32_OBJ_SEMAPHORE && a->value);
          if (a->value>2) a->error=W32_ERROR_TOO_MANY_POSTS;
          else a->result=3;
        }
      }
      return 0;
    }
    CHECK(a->action == W32_OBJ_CLOSE);
    if (a->handle != 0x40)
      a->error = 6;
    else
      closed++;
    return 0;
  }
  if (h->operation == W32_SYSTEM) {
    struct ciuki_w32_system_args *a = record;
    if (a->action == W32_S_PROCESS_BASIC) {
      CHECK(n==sizeof(*a) && !a->value && !a->low && !a->high && !a->extra);
      a->error=a->handle==0x99?6:a->handle==0x88?5:0;
      a->value=35;a->low=34;a->high=0x7ffdf000;a->extra=259;a->result=basic_priority;
      return 0;
    }
    if (a->action == W32_S_QUERY_PRIORITY) {   /* GetPriorityClass's call */
      CHECK(n==sizeof(*a) && a->handle==0x40 && a->value==2 && !a->low && !a->high && !a->extra);
      a->error=priority_error;a->result=priority_win32;
      return 0;
    }
    if (a->action == W32_S_PROCESS_INFO) {
      CHECK(n==sizeof(*a) && a->extra==sizeof(struct ciuki_w32_process_info));
      struct ciuki_w32_process_info info={.creation_time=0x01dc000012345678ULL,
          .exit_time=0,.kernel_time=70000,.user_time=90000,.handles=37};
      const char *path="\\Device\\HarddiskVolume1\\Games\\fixture.exe";
      for(unsigned i=0;i<=strlen(path);i++)info.image[i]=(uint8_t)path[i];
      memcpy((void *)(uintptr_t)a->low,&info,sizeof(info));return 0;
    }
    if (a->action == W32_S_THREAD_HIDE) {
      a->error=a->handle==0x99?6:a->handle==0x88?5:0;return 0;
    }
    if (a->action == W32_S_YIELD) return 0;
    CHECK(a->action == W32_S_TIME);
    a->low = (DWORD)wait_clock;
    a->high = (DWORD)((uint64_t)wait_clock >> 32);
    return 0;
  }
  if (h->operation == W32_WAIT) {
    struct ciuki_w32_wait_args *a = record;
    CHECK(n == sizeof(*a));
    wait_calls++; wait_ms = a->timeout; wait_count = a->count; wait_alert = a->alertable;
    wait_all = a->all;
    if (a->signal) { CHECK(a->signal == 0x80); signaled++; }
    wait_handle = a->count ? *(const DWORD *)(uintptr_t)a->handles : 0;
    wait_clock += (int64_t)a->timeout * 10000;
    a->result = wait_result; a->error = wait_error;
    return 0;
  }
  if (h->operation == W32_APC) {
    struct ciuki_w32_apc_args *a = record;
    CHECK(n == sizeof(*a) && a->action == W32_APC_REGISTER && a->routine);
    apc_registered++;
    return 0;
  }
  CHECK(h->operation == W32_FILE);
  struct ciuki_w32_file_args *a = record;
  if (injected) {
    a->error = injected;
    return 0;
  }
  if (a->action == W32_F_SEEK) {
    CHECK(a->flags == 1 && !a->low && !a->high);
    a->low = 0x1234;
    a->high = 2;
    return 0;
  }
  CHECK(a->action == W32_F_STAT && !a->path && a->bytes == sizeof(struct ciuki_w32_file_info));
  struct ciuki_w32_file_info *f = (void *)(uintptr_t)a->buffer;
  memset(f, 0, sizeof(*f));
  f->attributes = 0x11;
  f->size_low = 0x100;
  f->size_high = 1;
  f->create_date = 0x21;
  f->create_tenths = 150;
  f->access_date = 0x21;
  f->write_date = 0x21;
  f->write_time = (1 << 11) | (2 << 5) | 3;
  return 0;
}
/* w32srv registry model: UTF-8 paths under HKLM, ids from 1. */
static char keys[16][128];
static DWORD key_root[16], last_access, closes, deletes;
static int standard_user; /* sec-user-05: the sec-k06 policy refuses a Standard user's write mask */
static uint32_t lookup_key(DWORD id, char *out) {
  if (id == W32R_HKLM) {
    out[0] = 0;
    return 0;
  }
  if (id >= 1 && id <= 16 && keys[id - 1][0]) {
    strcpy(out, keys[id - 1]);
    return 0;
  }
  return 6;
}
static const char *existing[] = {"Software", "Software\\Classes", "Software\\Classes\\CLSID"};
static char created[8][128];
static int known(const char *path) {
  for (unsigned i = 0; i < 3; i++)
    if (!strcasecmp(path, existing[i]))
      return 1;
  for (unsigned i = 0; i < 8; i++)
    if (created[i][0] && !strcasecmp(path, created[i]))
      return 1;
  return 0;
}
uint32_t w32_server_exchange(const void *in, uint32_t n, void *out, uint32_t cap, uint32_t *used) {
  requests++;
  struct w32r_request r;
  memcpy(&r, in, sizeof(r));
  CHECK(n == sizeof(r) + r.path_bytes + r.name_bytes && cap >= sizeof(struct w32r_reply));
  const char *path = (const char *)in + sizeof(r);
  struct w32r_reply reply = {.version = 1};
  char base[128], full[300];
  *used = sizeof(reply);
  if (r.op == W32R_CLOSE) {
    closes++;
    if (r.key < 1 || r.key > 16 || !keys[r.key - 1][0])
      reply.error = 6;
    else
      keys[r.key - 1][0] = 0;
  } else if (r.op == W32R_DELETE_KEY) {
    /* f5-20B: as w32srv, an empty name deletes an open handle's key;
     * a predefined root is refused. */
    reply.error = !*path && (r.key & 0x80000000u) ? 5 : 0;
    deletes++;
  } else {
    CHECK(r.op == W32R_OPEN || r.op == W32R_CREATE);
    last_access = r.access;
    if ((reply.error = lookup_key(r.key, base)))
      goto done;
    if (r.access & ~0xf003fu) {
      reply.error = 87;
      goto done;
    }
    if (standard_user && (r.access & ~0x20019u)) {
      reply.error = 5;
      goto done;
    }
    if (r.op == W32R_OPEN && !*path && (r.key & 0x80000000u)) {
      reply.key = r.key; /* as w32srv: an empty open names the root itself */
      goto done;
    }
    snprintf(full, sizeof(full), "%s%s%s", base, *base && *path ? "\\" : "", path);
    if (!known(full)) {
      if (r.op == W32R_OPEN) {
        reply.error = 2;
        goto done;
      }
      for (unsigned i = 0; i < 8; i++)
        if (!created[i][0]) {
          strcpy(created[i], full);
          break;
        }
      reply.disposition = 1;
    } else
      reply.disposition = 2;
    for (unsigned i = 0; i < 16; i++)
      if (!keys[i][0]) {
        strcpy(keys[i], full);
        key_root[i] = r.key;
        reply.key = i + 1;
        write_denied = revoke_on_success;
        break;
      }
  }
done:
  memcpy(out, &reply, sizeof(reply));
  return 0;
}
struct object_attributes {
  ULONG length;
  void *root;
  const UNICODE_STRING *name;
  ULONG attributes;
  void *sd, *qos;
};
#define DECL(ret, name, args) extern ret W32API name args
DECL(NTSTATUS, NtOpenKey, (void **, ULONG, const struct object_attributes *));
DECL(NTSTATUS, NtCreateKey, (void **, ULONG, const struct object_attributes *, ULONG,
                             const UNICODE_STRING *, ULONG, ULONG *));
DECL(NTSTATUS, NtDeleteKey, (void *));
DECL(NTSTATUS, NtClose, (void *));
DECL(NTSTATUS, NtSetEvent, (void *, LONG *));
DECL(NTSTATUS, NtResetEvent, (void *, LONG *));
DECL(NTSTATUS, NtClearEvent, (void *));
DECL(NTSTATUS, NtPulseEvent, (void *, LONG *));
DECL(NTSTATUS, NtReleaseSemaphore, (void *, LONG, LONG *));
DECL(NTSTATUS, NtReleaseMutant, (void *, LONG *));
DECL(NTSTATUS, NtAllocateVirtualMemory, (void *, void **, ULONG, ULONG *, ULONG, ULONG));
DECL(NTSTATUS, NtQuerySystemTime, (int64_t *));
DECL(NTSTATUS, NtQueryPerformanceCounter, (int64_t *, int64_t *));
DECL(NTSTATUS, NtProtectVirtualMemory, (void *, void **, ULONG *, ULONG, ULONG *));
DECL(NTSTATUS, NtQueryVirtualMemory, (void *, const void *, ULONG, void *, ULONG, ULONG *));
DECL(NTSTATUS, NtFreeVirtualMemory, (void *, void **, ULONG *, ULONG));
DECL(NTSTATUS, NtFlushInstructionCache, (void *, const void *, ULONG));
DECL(NTSTATUS, NtFlushWriteBuffer, (void));
DECL(NTSTATUS, NtYieldExecution, (void));
DECL(NTSTATUS, NtSignalAndWaitForSingleObject, (void *, void *, BOOLEAN, const int64_t *));
DECL(NTSTATUS, NtWaitForMultipleObjects, (ULONG, const ULONG *, ULONG, BOOLEAN, const int64_t *));
DECL(NTSTATUS, NtDelayExecution, (BOOLEAN, const int64_t *));
DECL(NTSTATUS, NtWaitForSingleObject, (void *, BOOLEAN, const int64_t *));
DECL(BOOLEAN, RtlTimeToSecondsSince1970, (const int64_t *, ULONG *));
DECL(BOOLEAN, RtlTimeToSecondsSince1980, (const int64_t *, ULONG *));
DECL(void, RtlSecondsSince1970ToTime, (ULONG, int64_t *));
DECL(void, RtlSecondsSince1980ToTime, (ULONG, int64_t *));
DECL(ULONG, RtlUniform, (ULONG *));
DECL(NTSTATUS, NtQueryInformationFile, (void *, void *, void *, ULONG, ULONG));
struct bitmap {
  ULONG size;
  ULONG *buffer;
};
DECL(void, RtlInitializeBitMap, (struct bitmap *, ULONG *, ULONG));
DECL(void, RtlSetBits, (struct bitmap *, ULONG, ULONG));
DECL(BOOLEAN, RtlAreBitsSet, (const struct bitmap *, ULONG, ULONG));
DECL(BOOLEAN, RtlAreBitsClear, (const struct bitmap *, ULONG, ULONG));
DECL(ULONG, RtlRandom, (ULONG *));
DECL(void *, RtlImageRvaToVa, (const void *, void *, ULONG, const void **));
DECL(const void *, RtlImageRvaToSection, (const void *, void *, ULONG));
DECL(void, RtlSetAllBits, (struct bitmap *));
DECL(void, RtlClearAllBits, (struct bitmap *));
DECL(void, RtlClearBits, (struct bitmap *, ULONG, ULONG));
DECL(ULONG, RtlFindSetBits, (struct bitmap *, ULONG, ULONG));
DECL(ULONG, RtlFindClearBits, (struct bitmap *, ULONG, ULONG));
DECL(ULONG, RtlFindSetBitsAndClear, (struct bitmap *, ULONG, ULONG));
DECL(ULONG, RtlFindClearBitsAndSet, (struct bitmap *, ULONG, ULONG));
DECL(int8_t, RtlFindLeastSignificantBit, (uint64_t));
DECL(int8_t, RtlFindMostSignificantBit, (uint64_t));
DECL(NTSTATUS, RtlInitUnicodeStringEx, (UNICODE_STRING *, const WCHAR *));
DECL(BOOLEAN, RtlCreateUnicodeString, (UNICODE_STRING *, const WCHAR *));
DECL(void, RtlEraseUnicodeString, (UNICODE_STRING *));
DECL(NTSTATUS, RtlAppendUnicodeToString, (UNICODE_STRING *, const WCHAR *));
DECL(NTSTATUS, RtlAppendAsciizToString, (ANSI_STRING *, const char *));
DECL(void, RtlUpperString, (ANSI_STRING *, const ANSI_STRING *));
DECL(BOOLEAN, RtlEqualString, (const ANSI_STRING *, const ANSI_STRING *, BOOLEAN));
DECL(BOOLEAN, RtlPrefixString, (const ANSI_STRING *, const ANSI_STRING *, BOOLEAN));
DECL(BOOLEAN, RtlPrefixUnicodeString, (const UNICODE_STRING *, const UNICODE_STRING *, BOOLEAN));
DECL(NTSTATUS, RtlHashUnicodeString, (const UNICODE_STRING *, BOOLEAN, ULONG, ULONG *));
DECL(ULONG, RtlAnsiStringToUnicodeSize, (const ANSI_STRING *));
DECL(ULONG, RtlUnicodeStringToAnsiSize, (const UNICODE_STRING *));
DECL(WCHAR, RtlAnsiCharToUnicodeChar, (const char **));
DECL(NTSTATUS, RtlMultiByteToUnicodeN, (WCHAR *,ULONG,ULONG *,const char *,ULONG));
DECL(NTSTATUS, RtlMultiByteToUnicodeSize, (ULONG *,const char *,ULONG));
DECL(NTSTATUS, RtlUpcaseUnicodeToMultiByteN, (char *,ULONG,ULONG *,const WCHAR *,ULONG));
DECL(ULONG, RtlNumberOfSetBits, (const struct bitmap *));
DECL(ULONG, RtlNumberOfClearBits, (const struct bitmap *));
DECL(ULONG, RtlCompareMemory, (const void *, const void *, ULONG));
DECL(ULONG, RtlCompareMemoryUlong, (const ULONG *, ULONG, ULONG));
DECL(void, RtlFillMemoryUlong, (ULONG *, ULONG, ULONG));
DECL(struct w32_peb *, RtlGetCurrentPeb, (void));
DECL(ULONG, RtlGetNtGlobalFlags, (void));
DECL(ULONG, RtlGetLastWin32Error, (void));
DECL(void, RtlSetLastWin32Error, (ULONG));
DECL(void, RtlCopyString, (ANSI_STRING *, const ANSI_STRING *));
DECL(void, RtlCopyUnicodeString, (UNICODE_STRING *, const UNICODE_STRING *));
DECL(BOOLEAN, RtlCreateUnicodeStringFromAsciiz, (UNICODE_STRING *, const char *));
DECL(NTSTATUS, RtlUnicodeToMultiByteN, (char *, ULONG, ULONG *, const WCHAR *, ULONG));
DECL(NTSTATUS, RtlUnicodeToMultiByteSize, (ULONG *, const WCHAR *, ULONG));
DECL(NTSTATUS, RtlGUIDFromString, (const UNICODE_STRING *, void *));
DECL(BOOLEAN, RtlIsTextUnicode, (const void *, int, int *));
void w32_registry_forget(ULONG);
static UNICODE_STRING us(const char *s) {
  static WCHAR buffers[8][128];
  static unsigned next;
  WCHAR *w = buffers[next++ % 8];
  unsigned i = 0;
  for (; s[i]; i++)
    w[i] = (uint8_t)s[i];
  w[i] = 0;
  return (UNICODE_STRING){(uint16_t)(i * 2), (uint16_t)(i * 2 + 2), w};
}
static void parameter_probes(void) {
  const NTSTATUS av = (NTSTATUS)0xc0000005;
  unsigned before = requests;
  struct w32_seh *outer = teb.Tib.ExceptionList;
  void *self = (void *)(intptr_t)-1, *region = (void *)0x600123;
  ULONG size = 4096, old = 0xdead, written = 0xfeed;
  void *destinations[] = {&region, &size, &old};
  for (unsigned i = 0; i < 3; i++) {
    write_denied = destinations[i];
    CHECK(NtProtectVirtualMemory(self,&region,&size,2,&old)==av);
    if (i < 2) {
      CHECK(NtAllocateVirtualMemory(self,&region,0,&size,0x1000,4)==av);
      CHECK(NtFreeVirtualMemory(self,&region,&size,W32_MEM_DECOMMIT)==av);
      size=0;
      CHECK(NtFreeVirtualMemory(self,&region,&size,W32_MEM_RELEASE)==av);
      size=4096;
    }
    CHECK(requests==before && region==(void *)0x600123 && size==4096 && old==0xdead);
  }
  /* The output spans two pages and only the second rejects writes. */
  _Alignas(4096) uint8_t pages[8192]={0};
  write_denied=pages+4096;
  CHECK(NtProtectVirtualMemory(self,&region,&size,2,(ULONG *)(pages+4094))==av);
  CHECK(region==(void *)0x600123 && size==4096);
  struct ciuki_w32_memory_info info={.base=0xabcd};
  int64_t ticks=41, frequency=42;
  struct {NTSTATUS status; ULONG bytes;} io={3,4};
  uint8_t file[40]={5};
  for (unsigned i=0;i<2;i++) {
    write_denied=i?(void *)&written:(void *)&info;
    CHECK(NtQueryVirtualMemory(self,region,0,&info,sizeof(info),&written)==av);
    CHECK(written==0xfeed && info.base==0xabcd);
    write_denied=i?&frequency:&ticks;
    CHECK(NtQueryPerformanceCounter(&ticks,&frequency)==av && ticks==41 && frequency==42);
    write_denied=i?(void *)&io:(void *)file;
    CHECK(NtQueryInformationFile((void *)4,&io,file,sizeof(file),4)==av);
    CHECK(io.status==3 && io.bytes==4 && file[0]==5);
  }
  write_denied=&ticks;
  CHECK(NtQuerySystemTime(&ticks)==av && ticks==41);
  uint16_t language=7;
  write_denied=&language;
  CHECK(NtQueryDefaultUILanguage(&language)==av && NtQueryInstallUILanguage(&language)==av && language==7);
  LONG previous=42;
  void *obj=(void *)0x40;
  write_denied=&previous;
  CHECK(NtSetEvent(obj,&previous)==av && NtResetEvent(obj,&previous)==av);
  CHECK(NtPulseEvent(obj,&previous)==av && NtReleaseMutant(obj,&previous)==av);
  CHECK(NtReleaseSemaphore(obj,1,&previous)==av && previous==42);
  UNICODE_STRING name=us("\\Registry\\Machine\\Software");
  struct object_attributes attr={sizeof(attr),0,&name,0,0,0};
  void *key=(void *)1;
  ULONG disposition=99;
  write_denied=&key;
  CHECK(NtOpenKey(&key,1,&attr)==av);
  CHECK(NtCreateKey(&key,1,&attr,0,0,0,&disposition)==av);
  write_denied=&disposition;
  CHECK(NtCreateKey(&key,1,&attr,0,0,0,&disposition)==av);
  write_denied=0;
  name.Buffer=(void *)0x10000;
  CHECK(NtOpenKey(&key,1,&attr)==av && !heap_blocks);
  CHECK(key==(void *)1 && disposition==99);
  CHECK(NtWaitForMultipleObjects(2,(void *)0x10000,0,1,0)==av);
  CHECK(NtSignalAndWaitForSingleObject((void *)0x80,obj,1,(void *)0x10000)==av);
  CHECK(NtWaitForSingleObject(obj,1,(void *)0x10000)==av);
  CHECK(NtDelayExecution(1,(void *)0x10000)==av);
  CHECK(requests==before && !apc_registered && !signaled && teb.Tib.ExceptionList==outer);
  /* Probe success cannot guarantee later access. The final store must
   * still deliver the native status and unwind its own frame. */
  revoke_on_success=&region;
  CHECK(NtProtectVirtualMemory(self,&region,&size,2,&old)==av && requests==before+1);
  CHECK(teb.Tib.ExceptionList==outer && region==(void *)0x600123 && size==4096 && old==0xdead);
  name=us("\\Registry\\Machine\\Software");
  write_denied=0;
  revoke_on_success=&disposition;
  CHECK(NtCreateKey(&key,1,&attr,0,0,0,&disposition)==av && !key && disposition==99);
  CHECK(requests==before+3 && closes==1 && !keys[0][0] && !heap_blocks && teb.Tib.ExceptionList==outer);
  revoke_on_success=write_denied=0;
  puts("PASS XP native parameter probes before transport, split page and guarded copy-out");
}
static void registry(void) {
  UNICODE_STRING classes = us("\\REGISTRY\\Machine\\Software\\Classes");
  struct object_attributes attr = {sizeof(attr), 0, &classes, 0x40, 0, 0};
  void *root = 0;
  CHECK(!NtOpenKey(&root, 0x02000000, &attr) && root && last_access == 0xf003f);
  UNICODE_STRING sub = us("CLSID\\{0000}");
  struct object_attributes rel = {sizeof(rel), root, &sub, 0, 0, 0};
  void *key = 0;
  ULONG disposition = 0;
  CHECK(!NtCreateKey(&key, 0x80000000u | 0x100, &rel, 0, 0, 1, &disposition) && key &&
        disposition == 1 && last_access == 0x20019);
  void *again = 0;
  CHECK(!NtCreateKey(&again, 0x20019, &rel, 0, 0, 0, &disposition) && disposition == 2);
  CHECK(NtCreateKey(&again, 0x20019, &rel, 0, 0, 2, &disposition) == STATUS_INVALID_PARAMETER);
  UNICODE_STRING missing = us("Missing");
  struct object_attributes absent = {sizeof(absent), root, &missing, 0, 0, 0};
  void *none = (void *)1;
  CHECK(NtOpenKey(&none, 1, &absent) == (NTSTATUS)0xc0000034 && !none);
  UNICODE_STRING bad_root = us("\\Registry\\Foo\\x");
  struct object_attributes foreign = {sizeof(foreign), 0, &bad_root, 0, 0, 0};
  CHECK(NtOpenKey(&none, 1, &foreign) == (NTSTATUS)0xc0000034);
  UNICODE_STRING leading = us("\\x");
  struct object_attributes syntax = {sizeof(syntax), root, &leading, 0, 0, 0};
  CHECK(NtOpenKey(&none, 1, &syntax) == (NTSTATUS)0xc000003b);
  CHECK(NtOpenKey(&none, 1, 0) == (NTSTATUS)0xc0000005);
  CHECK(NtOpenKey(&none, 0x01000000, &rel) == STATUS_INVALID_PARAMETER);
  UNICODE_STRING odd = {3, 4, sub.Buffer};
  struct object_attributes odd_attr = {sizeof(odd_attr), root, &odd, 0, 0, 0};
  CHECK(NtOpenKey(&none, 1, &odd_attr) == (NTSTATUS)0xc0000033);
  UNICODE_STRING machine = us("\\Registry\\Machine");
  struct object_attributes top = {sizeof(top), 0, &machine, 0, 0, 0};
  void *hklm = 0;
  CHECK(!NtOpenKey(&hklm, 1, &top) && hklm == (void *)(uintptr_t)W32R_HKLM);
  DWORD deleted = deletes;
  CHECK(NtDeleteKey(key) == 0 && deletes == deleted + 1);
  CHECK(NtDeleteKey(hklm) == (NTSTATUS)0xc0000022);
  CHECK(NtDeleteKey(0) == (NTSTATUS)0xc0000008);
  DWORD before = closes;
  CHECK(!NtClose(key) && closes == before + 1);
  CHECK(NtClose(key) == (NTSTATUS)0xc0000008 && closes == before + 1);
  w32_registry_forget((ULONG)(uintptr_t)again);
  CHECK(NtClose(again) == (NTSTATUS)0xc0000008 && closes == before + 1);
  CHECK(!NtClose((void *)0x40) && closed == 1);
  CHECK(!NtClose(root) && closes == before + 2);
  /* sec-user-05 (Windows XP): MAXIMUM_ALLOWED is the largest admitted mask;
   * explicit write rights and new keys stay refused for a Standard user. */
  standard_user = 1;
  void *read_only = 0;
  CHECK(!NtOpenKey(&read_only, 0x02000000, &attr) && read_only && last_access == 0x20019);
  CHECK(NtOpenKey(&none, 0x20006, &attr) == (NTSTATUS)0xc0000022);
  CHECK(NtOpenKey(&none, 0x02000000 | 2, &attr) == (NTSTATUS)0xc0000022);
  void *existing = 0;
  disposition = 0;
  CHECK(!NtCreateKey(&existing, 0x02000000, &attr, 0, 0, 0, &disposition) && existing && disposition == 2);
  UNICODE_STRING fresh = us("\\Registry\\Machine\\Software\\Fresh");
  struct object_attributes fresh_attr = {sizeof(fresh_attr), 0, &fresh, 0, 0, 0};
  CHECK(NtCreateKey(&none, 0x02000000, &fresh_attr, 0, 0, 0, &disposition) == (NTSTATUS)0xc0000022);
  standard_user = 0;
  CHECK(!NtClose(read_only) && !NtClose(existing));
  CHECK(!heap_blocks);
  puts("PASS ntdll upper NT registry paths access rights dispositions close routing, XP MAXIMUM_ALLOWED");
}
static void native(void) {
  extern NTSTATUS W32API NtQueryInformationProcess(void *,ULONG,void *,ULONG,ULONG *);
  struct {NTSTATUS exit;void *peb;uintptr_t affinity;LONG priority;uintptr_t pid,parent;} basic;
  ULONG returned=0;teb.LastErrorValue=0x1234;
  teb.Tib.StackLimit=0;teb.Tib.StackBase=(void *)~(uintptr_t)0;
  CHECK(!NtQueryInformationProcess((void *)(intptr_t)-1,0,&basic,sizeof(basic),&returned));
  CHECK(returned==sizeof(basic) && basic.exit==259 && basic.peb==(void *)0x7ffdf000 && basic.affinity==1 &&
    basic.priority==8 && basic.pid==35 && basic.parent==34 && teb.LastErrorValue==0x1234);
  CHECK(!strcmp(process_note,"NtQueryInformationProcess:class-00000000:status-00000000"));
  CHECK(NtQueryInformationProcess((void *)0x99,0,&basic,sizeof(basic),0)==(NTSTATUS)0xc0000008);
  CHECK(NtQueryInformationProcess((void *)0x88,0,&basic,sizeof(basic),0)==(NTSTATUS)0xc0000022);
  CHECK(NtQueryInformationProcess((void *)0x40,0,0,sizeof(basic),0)==(NTSTATUS)0xc0000005);
  returned=0xfeed;
  CHECK(NtQueryInformationProcess((void *)0x40,0,&basic,sizeof(basic)-1,&returned)==(NTSTATUS)0xc0000004 && returned==0xfeed);
  uint8_t oversized[sizeof(basic)+8];memset(oversized,0xa5,sizeof(oversized));
  CHECK(NtQueryInformationProcess((void *)0x40,0,oversized,sizeof(oversized),&returned)==(NTSTATUS)0xc0000004 && returned==0xfeed);
  for(unsigned i=0;i<sizeof(oversized);i++)CHECK(oversized[i]==0xa5);
  CHECK(NtQueryInformationProcess((void *)0x40,99,&basic,sizeof(basic),0)==(NTSTATUS)0xc0000003);
  CHECK(teb.LastErrorValue==0x1234);
  puts("PASS fx-safedisc round 11 native process basic information, denied handles, class and size checks, records");
  /* XP's scalar queries: exact native sizes; no ReturnLength/output mutation
   * on bad handles, denied access, null outputs or either wrong length. */
  const ULONG kinds[]={7,30,31,20,4};
  union {uintptr_t pointer;ULONG scalar;uint64_t time[4];uint8_t raw[40];} result;
  for(unsigned k=0;k<sizeof(kinds)/sizeof(kinds[0]);k++) {
    ULONG kind=kinds[k],length=kind==4?32:kind==7||kind==30?sizeof(uintptr_t):4;
    for(int delta=-1;delta<=1;delta+=2) {
      returned=0xfeed;memset(&result,0xa5,sizeof(result));
      CHECK(NtQueryInformationProcess((void *)0x40,kind,&result,length+delta,&returned)==(NTSTATUS)0xc0000004);
      CHECK(returned==0xfeed && result.raw[0]==0xa5);
    }
    returned=0xfeed;
    CHECK(NtQueryInformationProcess((void *)0x99,kind,&result,length,&returned)==(NTSTATUS)0xc0000008 && returned==0xfeed);
    CHECK(NtQueryInformationProcess((void *)0x88,kind,&result,length,&returned)==(NTSTATUS)0xc0000022 && returned==0xfeed);
    CHECK(NtQueryInformationProcess((void *)0x40,kind,0,length,&returned)==(NTSTATUS)0xc0000005 && returned==0xfeed);
    CHECK(NtQueryInformationProcess((void *)0x40,kind,(void *)0x10000,length,&returned)==(NTSTATUS)0xc0000005);
    CHECK(NtQueryInformationProcess((void *)0x40,kind,result.raw+1,length,&returned)==(NTSTATUS)0x80000002);
    memset(&result,0xa5,sizeof(result));
    CHECK(NtQueryInformationProcess((void *)0x40,kind,&result,length,&returned)==(kind==30?(NTSTATUS)0xc0000353:0));
    CHECK(returned==length);
    if(kind==7||kind==30)CHECK(!result.pointer);
    if(kind==31)CHECK(result.scalar==1);
    if(kind==20)CHECK(result.scalar==37);
    if(kind==4)CHECK(result.time[0]==0x01dc000012345678ULL && !result.time[1] && result.time[2]==70000 && result.time[3]==90000);
    for(unsigned n=length;n<sizeof(result);n++)CHECK(result.raw[n]==0xa5);
  }
  /* fx-w32user (Wine 10.0 dlls/ntdll/unix/process.c): IoCounters 2,
   * PriorityClass 18, SessionInformation 24, Wow64Information 26. Exact
   * sizes, the same statuses and untouched ReturnLength as above; 18 is
   * CHAR aligned. */
  const ULONG added[]={2,18,24,26};
  uint8_t record[64] __attribute__((aligned(8)));
  for(unsigned k=0;k<sizeof(added)/sizeof(added[0]);k++) {
    ULONG kind=added[k],length=kind==2?48:kind==18?2:kind==24?4:sizeof(uintptr_t);
    for(int delta=-1;delta<=1;delta+=2) {
      returned=0xfeed;memset(record,0xa5,sizeof(record));
      CHECK(NtQueryInformationProcess((void *)0x40,kind,record,length+delta,&returned)==(NTSTATUS)0xc0000004);
      CHECK(returned==0xfeed && record[0]==0xa5);
    }
    returned=0xfeed;
    CHECK(NtQueryInformationProcess((void *)0x99,kind,record,length,&returned)==(NTSTATUS)0xc0000008 && returned==0xfeed);
    CHECK(NtQueryInformationProcess((void *)0x88,kind,record,length,&returned)==(NTSTATUS)0xc0000022 && returned==0xfeed);
    CHECK(NtQueryInformationProcess((void *)0x40,kind,0,length,&returned)==(NTSTATUS)0xc0000005 && returned==0xfeed);
    CHECK(NtQueryInformationProcess((void *)0x40,kind,(void *)0x10000,length,&returned)==(NTSTATUS)0xc0000005);
    memset(record,0xa5,sizeof(record));
    if(kind==18) CHECK(!NtQueryInformationProcess((void *)0x40,kind,record+1,length,&returned) && returned==2 &&
                       record[1]==0 && record[2]==2 && record[0]==0xa5 && record[3]==0xa5);
    else CHECK(NtQueryInformationProcess((void *)0x40,kind,record+1,length,&returned)==(NTSTATUS)0x80000002);
    memset(record,0xa5,sizeof(record));returned=0xfeed;
    CHECK(!NtQueryInformationProcess((void *)0x40,kind,record,length,&returned) && returned==length);
    for(unsigned n=0;n<length;n++)CHECK(record[n]==(kind==18&&n==1?2:0));
    for(unsigned n=length;n<sizeof(record);n++)CHECK(record[n]==0xa5);
  }
  /* PriorityClass: PROCESS_PRIOCLASS_* of GetPriorityClass's class; of the
   * base priority once the process has ended; refusals pass through. */
  const uint32_t win32[]={0x40,0x20,0x80,0x100,0x4000,0x8000},prioclass[]={1,2,3,4,5,6};
  for(unsigned i=0;i<6;i++) {
    priority_win32=win32[i];memset(record,0xa5,4);
    CHECK(!NtQueryInformationProcess((void *)0x40,18,record,2,&returned) && !record[0] && record[1]==prioclass[i] && record[2]==0xa5);
  }
  priority_win32=0x20;priority_error=6;
  const uint32_t bases[]={4,6,8,10,13,24},from_base[]={1,5,2,6,3,4};
  for(unsigned i=0;i<6;i++) {
    basic_priority=bases[i];
    CHECK(!NtQueryInformationProcess((void *)0x40,18,record,2,&returned) && !record[0] && record[1]==from_base[i]);
  }
  basic_priority=8;priority_error=5;returned=0xfeed;memset(record,0xa5,4);
  CHECK(NtQueryInformationProcess((void *)0x40,18,record,2,&returned)==(NTSTATUS)0xc0000022 && returned==0xfeed && record[0]==0xa5);
  priority_error=0;
  CHECK(teb.LastErrorValue==0x1234);
  puts("PASS fx-w32user NtQueryInformationProcess classes 2 18 24 26: exact sizes, statuses, untouched ReturnLength, PROCESS_PRIOCLASS, zero I/O, session 0, no WOW64");
  uint8_t image[640];returned=0;
  CHECK(NtQueryInformationProcess((void *)0x40,27,0,0,&returned)==(NTSTATUS)0xc0000004);
  ULONG needed=returned;CHECK(needed>sizeof(UNICODE_STRING)&&needed<sizeof(image));
  memset(image,0xa5,sizeof(image));
  CHECK(NtQueryInformationProcess((void *)0x40,27,image,needed-1,&returned)==(NTSTATUS)0xc0000004 && returned==needed && image[0]==0xa5);
  CHECK(NtQueryInformationProcess((void *)0x40,27,0,needed,0)==(NTSTATUS)0xc0000005);
  CHECK(!NtQueryInformationProcess((void *)0x40,27,image,needed,&returned));
  UNICODE_STRING *name=(void *)image;
  CHECK(name->Buffer==(WCHAR *)(name+1) && name->MaximumLength==name->Length+2 && !name->Buffer[name->Length/2]);
  CHECK(name->Buffer[0]=='\\' && name->Buffer[1]=='D' && name->Buffer[7]=='\\' && name->Buffer[8]=='H');
  for(unsigned n=needed;n<sizeof(image);n++)CHECK(image[n]==0xa5);
  extern NTSTATUS W32API NtSetInformationThread(void *,ULONG,const void *,ULONG);
  CHECK(!NtSetInformationThread((void *)(intptr_t)-2,17,0,0));
  CHECK(!NtSetInformationThread((void *)0x40,17,(void *)1,0)); /* zero length never reads input */
  CHECK(NtSetInformationThread((void *)0x99,17,0,0)==(NTSTATUS)0xc0000008);
  CHECK(NtSetInformationThread((void *)0x88,17,0,0)==(NTSTATUS)0xc0000022);
  CHECK(NtSetInformationThread((void *)0x40,17,0,1)==(NTSTATUS)0xc0000004);
  CHECK(NtSetInformationThread((void *)0x40,99,0,0)==(NTSTATUS)0xc0000003);
  extern NTSTATUS W32API NtQuerySystemInformation(ULONG,void *,ULONG,ULONG *);
  uint8_t debug[4]={0xa5,0xa5,0xa5,0xa5};returned=0;
  CHECK(NtQuerySystemInformation(35,debug,1,&returned)==(NTSTATUS)0xc0000004 && returned==2 && debug[0]==0xa5);
  CHECK(NtQuerySystemInformation(35,0,2,&returned)==(NTSTATUS)0xc0000005);
  CHECK(!NtQuerySystemInformation(35,debug,4,&returned) && returned==2 && !debug[0] && debug[1]==1 && debug[2]==0xa5);
  CHECK(NtQuerySystemInformation(99,debug,2,0)==(NTSTATUS)0xc0000003 && teb.LastErrorValue==0x1234);
  CHECK(!strcmp(process_note,"NtQuerySystemInformation:class-00000023:status-00000000") || strstr(process_note,"c0000003"));
  puts("PASS R14 XP native queries: debug port/object/flags, measured metadata, image string, thread hide and kernel debugger; errors/lengths/last error");
  void *base = 0;
  ULONG size = 5000;
  CHECK(!NtAllocateVirtualMemory((void *)(intptr_t)-1, &base, 0, &size, 0x3000, 4) &&
        base == (void *)0x500000 && size == 8192 && vm_flags == 0x3000);
  base = (void *)0x600123;
  size = 5000;
  CHECK(!NtAllocateVirtualMemory((void *)(intptr_t)-1, &base, 0, &size, 0x1000, 4) &&
        base == (void *)0x600000 && size == 8192);
  CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-2, &base, 0, &size, 0x1000, 4) ==
        (NTSTATUS)0xc0000008);
  CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-1, &base, 1, &size, 0x1000, 4) ==
        (NTSTATUS)0xc00000f1);
  size = 0;
  CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-1, &base, 0, &size, 0x1000, 4) ==
        (NTSTATUS)0xc00000f2);
  CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-1, 0, 0, &size, 0x1000, 4) ==
        (NTSTATUS)0xc0000005);
  size = 1;
  transport_status = -12;
  CHECK(NtAllocateVirtualMemory((void *)(intptr_t)-1, &base, 0, &size, 0x1000, 4) == STATUS_NO_MEMORY);
  transport_status = 0;
  int64_t now = 0;
  CHECK(!NtQuerySystemTime(&now) && now == 0x01dc000012345678ll);
  CHECK(NtQuerySystemTime(0) == (NTSTATUS)0xc0000005);
  {
    void *self=(void *)(intptr_t)-1, *region=(void *)0x600123;
    ULONG len=4096, old=0, written=0;
    struct ciuki_w32_memory_info info;
    CHECK(!NtQueryVirtualMemory(self,region,0,&info,sizeof(info),&written));
    CHECK(info.base==0x600000 && info.protect==4 && written==28);
    CHECK(NtQueryVirtualMemory(self,region,1,&info,28,0)==(NTSTATUS)0xc0000003);
    CHECK(NtQueryVirtualMemory(self,region,0,&info,27,0)==(NTSTATUS)0xc0000004);
    CHECK(NtProtectVirtualMemory(self,&region,&len,2,(void *)0x10000)==(NTSTATUS)0xc0000005);
    CHECK(!NtProtectVirtualMemory(self,&region,&len,2,&old) && old==4 && len==8192 && region==(void *)0x600000);
    CHECK(!NtFlushInstructionCache(self,region,len) && !NtFlushWriteBuffer());
    region=(void *)0x600123;len=4096;
    CHECK(!NtFreeVirtualMemory(self,&region,&len,W32_MEM_DECOMMIT) && region==(void *)0x600000 && len==8192);
    len=0; CHECK(!NtFreeVirtualMemory(self,&region,&len,W32_MEM_RELEASE));
    int64_t ticks, freq;
    CHECK(!NtQueryPerformanceCounter(&ticks,&freq) && ticks==0x700000003ll && freq==1193182);
    CHECK(!NtQueryPerformanceCounter(&ticks,0) && NtQueryPerformanceCounter(0,&freq)==(NTSTATUS)0xc0000005);
    CHECK(!NtYieldExecution());
    LONG previous=42;
    void *obj=(void *)0x40;
    CHECK(NtSetEvent(obj,(void *)0x10000)==(NTSTATUS)0xc0000005);
    CHECK(!NtSetEvent(obj,&previous) && previous==0);
    CHECK(!NtResetEvent(obj,&previous) && previous==1);
    CHECK(!NtSetEvent(obj,0) && !NtClearEvent(obj));
    CHECK(!NtPulseEvent(obj,&previous) && previous==0);
    CHECK(NtReleaseMutant(obj,&previous)==(NTSTATUS)0xc0000046 && !previous);
    CHECK(NtReleaseSemaphore(obj,-1,0)==STATUS_INVALID_PARAMETER);
    CHECK(NtReleaseSemaphore(obj,3,0)==(NTSTATUS)0xc0000047);
    CHECK(!NtReleaseSemaphore(obj,2,&previous) && previous==3);
    CHECK(NtDelayExecution(0,(void *)0x10000)==(NTSTATUS)0xc0000005);
    ULONG handles[]={0x40,0x44}; int64_t end=0;
    CHECK(NtWaitForMultipleObjects(2,handles,0,0,&end)==258 && wait_count==2 && wait_all);
    CHECK(NtWaitForMultipleObjects(2,handles,1,0,&end)==258 && !wait_all);
    CHECK(NtWaitForMultipleObjects(65,handles,1,0,&end)==(NTSTATUS)0xc00000ef);
    end=wait_clock+20000001;
    CHECK(NtSignalAndWaitForSingleObject((void *)0x80,(void *)0x40,0,&end)==258 && signaled==1);
    CHECK(wait_handle==0x40 && wait_ms==1 && teb.LastErrorValue==0x1234);
  }
  {
    int64_t timeout = -1;
    CHECK(!NtDelayExecution(0, &timeout) && wait_ms == 1 && !wait_count);
    timeout = -10001;
    CHECK(NtWaitForSingleObject((void *)0x40, 0, &timeout) == 258 && wait_ms == 2 &&
          wait_count == 1 && wait_handle == 0x40);
    wait_result = 0;
    CHECK(!NtWaitForSingleObject((void *)0x40, 1, 0) && wait_ms == 0xffffffffu && wait_alert);
    wait_result = 192;
    CHECK(NtDelayExecution(1, &timeout) == 192 && wait_alert && !wait_count);
    CHECK(apc_registered == 2);
    wait_error = 6;
    CHECK(NtWaitForSingleObject((void *)0x40, 0, &timeout) == (NTSTATUS)0xc0000008);
    wait_error = 0; wait_result = 258;
    timeout = 0;
    CHECK(!NtDelayExecution(0, &timeout) && wait_ms == 0);
    CHECK(NtDelayExecution(0, 0) == (NTSTATUS)0xc0000005);
    timeout = wait_clock + 25000001;
    DWORD calls = wait_calls;
    CHECK(!NtDelayExecution(0, &timeout) && wait_calls == calls + 3 && wait_ms == 501);
    timeout = -(int64_t)(0xffffffffull * 10000 + 1);
    calls = wait_calls;
    CHECK(!NtDelayExecution(0, &timeout) && wait_calls == calls + 2 && wait_ms == 2);
    timeout = INT64_MIN;
    wait_result = 0;
    CHECK(!NtWaitForSingleObject((void *)0x40, 0, &timeout) && wait_ms == 0xfffffffeu);
    wait_result = 258;
    puts("PASS D3D NT waits: relative/absolute rounding long waits APC errors and zero");
  }
  ULONG seconds = 7;
  int64_t epoch = 116444736000000000ll, later = epoch + 17608500000000000ll;
  CHECK(RtlTimeToSecondsSince1970(&epoch, &seconds) && seconds == 0);
  CHECK(RtlTimeToSecondsSince1970(&later, &seconds) && seconds == 1760850000u);
  int64_t early = epoch - 1, far = epoch + 0x100000000ll * 10000000;
  seconds = 7;
  CHECK(!RtlTimeToSecondsSince1970(&early, &seconds) && seconds == 7);
  CHECK(!RtlTimeToSecondsSince1970(&far, &seconds) && seconds == 7);
  RtlSecondsSince1970ToTime(315532800,&now);
  CHECK(now==119600064000000000ll && !RtlTimeToSecondsSince1980(&epoch,&seconds));
  RtlSecondsSince1980ToTime(UINT32_MAX,&now);
  CHECK(RtlTimeToSecondsSince1980(&now,&seconds) && seconds==UINT32_MAX);
  struct {
    NTSTATUS status;
    ULONG information;
  } io = {1, 1};
  uint8_t info[48];
  CHECK(!NtQueryInformationFile((void *)4, &io, info, 40, 4) && !io.status && io.information == 40);
  int64_t times[4];
  memcpy(times, info, 32);
  CHECK(times[0] == 119600064000000000ll + 150 * 100000 && times[1] == 119600064000000000ll &&
        times[2] == 119600064000000000ll + (3600 + 120 + 6) * 10000000ll && times[3] == times[2] &&
        w32_u32(info + 32) == 0x11);
  CHECK(!NtQueryInformationFile((void *)4, &io, info, 24, 5) && io.information == 24);
  int64_t end, allocation;
  memcpy(&allocation, info, 8);
  memcpy(&end, info + 8, 8);
  CHECK(end == 0x100000100ll && allocation == 0x100001000ll && w32_u32(info + 16) == 1 &&
        !info[20] && info[21] == 1);
  CHECK(!NtQueryInformationFile((void *)4, &io, info, 8, 14) && w32_u32(info) == 0x1234 &&
        w32_u32(info + 4) == 2);
  CHECK(NtQueryInformationFile((void *)4, &io, info, 39, 4) == (NTSTATUS)0xc0000004);
  CHECK(NtQueryInformationFile((void *)4, &io, info, 40, 9) == (NTSTATUS)0xc0000003);
  injected = 6;
  memset(info, 0xa5, sizeof(info));
  CHECK(NtQueryInformationFile((void *)99, &io, info, 40, 4) == (NTSTATUS)0xc0000008 &&
        io.status == (NTSTATUS)0xc0000008 && !io.information && info[0] == 0xa5);
  injected = 0;
  struct bitmap map;
  ULONG bits[2] = {0, 0};
  RtlInitializeBitMap(&map, bits, 64);
  CHECK(map.size == 64 && map.buffer == bits);
  RtlSetBits(&map, 30, 5);
  CHECK(bits[0] == 0xc0000000u && bits[1] == 7);
  CHECK(RtlAreBitsSet(&map, 30, 5) && !RtlAreBitsSet(&map, 29, 2) && RtlAreBitsClear(&map, 0, 30) &&
        !RtlAreBitsClear(&map, 0, 31) && RtlAreBitsClear(&map, 35, 29));
  RtlSetBits(&map, 60, 5);
  CHECK(bits[1] == 7 && !RtlAreBitsSet(&map, 63, 2) && !RtlAreBitsClear(&map, 64, 1) &&
        !RtlAreBitsSet(&map, 0, 0));
  map.size=37;RtlSetAllBits(&map);CHECK(RtlNumberOfSetBits(&map)==37);
  RtlClearBits(&map,30,6);CHECK(RtlNumberOfClearBits(&map)==6 && bits[1]==0xfffffff0);
  CHECK(RtlFindClearBits(&map,6,32)==30 && RtlFindClearBits(&map,7,32)==UINT32_MAX);
  CHECK(RtlFindSetBits(&map,0,23)==16 && RtlFindSetBits(&map,2,36)==0);
  CHECK(RtlFindClearBitsAndSet(&map,6,UINT32_MAX)==30 && RtlNumberOfSetBits(&map)==37);
  CHECK(RtlFindSetBitsAndClear(&map,3,31)==31 && RtlNumberOfClearBits(&map)==3);
  CHECK(RtlFindLeastSignificantBit(0)==-1 && RtlFindMostSignificantBit(0)==-1);
  CHECK(RtlFindLeastSignificantBit(0x8000000000ull)==39 && RtlFindMostSignificantBit(UINT64_MAX)==63);
  RtlClearAllBits(&map);CHECK(!bits[0]&&!bits[1]);
  RtlFillMemoryUlong(bits,7,0xababababu);
  CHECK(RtlCompareMemoryUlong(bits,8,0xababababu)==4 && RtlCompareMemory(bits,"\xab\xab\xab\xab!",5)==4);
  CHECK(RtlGetCurrentPeb()==&peb && RtlGetNtGlobalFlags()==peb.NtGlobalFlag);
  RtlSetLastWin32Error(0x1234);CHECK(RtlGetLastWin32Error()==0x1234);
  ULONG seed = 1;
  CHECK(RtlUniform(&seed)==0x7fffffb1u && seed==0x7fffffb1u);
  seed=1;
  CHECK(RtlRandom(&seed) == 16807 && seed == 16807 && RtlRandom(&seed) == 282475249);
  seed = 0;
  CHECK(RtlRandom(&seed) == 16807 && !RtlRandom(0));
  ULONG value = 0x7ffffffe;
  for (unsigned i = 0; i < 1000; i++) {
    ULONG r = RtlRandom(&value);
    CHECK(r && r < 0x7fffffff);
  }
  /* PE header: two sections, raw data offset differs from the RVA. */
  uint8_t headers[24 + 224 + 80] = {0};
  memcpy(headers, "PE\0\0", 4);
  headers[6] = 2;
  headers[20] = 224;
  uint8_t *section = headers + 24 + 224;
  w32_put32(section + 12, 0x1000);
  w32_put32(section + 16, 0x200);
  w32_put32(section + 20, 0x400);
  w32_put32(section + 40 + 12, 0x2000);
  w32_put32(section + 40 + 16, 0x100);
  w32_put32(section + 40 + 20, 0x600);
  uint8_t file[0x800];
  const void *last = 0;
  CHECK(RtlImageRvaToSection(headers,file,0x20ff)==section+40 && !RtlImageRvaToSection(headers,file,0x2100));
  CHECK(RtlImageRvaToVa(headers, file, 0x2010, &last) == file + 0x610 && last == section + 40);
  CHECK(RtlImageRvaToVa(headers, file, 0x20ff, &last) == file + 0x6ff);
  CHECK(RtlImageRvaToVa(headers, file, 0x1004, &last) == file + 0x404 && last == section);
  CHECK(!RtlImageRvaToVa(headers, file, 0x2100, &last) && last == section);
  CHECK(RtlImageRvaToVa(headers, file, 0x1000, 0) == file + 0x400 && !RtlImageRvaToVa(0, file, 1, 0));
  puts("PASS ntdll upper virtual memory handles time file queries bitmaps random image RVAs");
}
static void strings(void) {
  {
    char copy[3] = {0,0,'!'};
    ANSI_STRING a={3,4,"abc"}, b={0,2,copy};
    RtlCopyString(&b,&a);CHECK(b.Length==2 && !memcmp(copy,"ab!",3));
    WCHAR x[]={'a','b'}, y[]={1,1,1};
    UNICODE_STRING u={4,4,x}, v={0,6,y};
    RtlCopyUnicodeString(&v,&u);CHECK(v.Length==4 && !y[2] && y[1]=='b');
    RtlCopyUnicodeString(&v,0);CHECK(!v.Length);
    RtlUpperString(&b,&a);
    CHECK(!memcmp(copy,"AB!",3) && RtlPrefixString(&b,&a,1) && !RtlPrefixString(&b,&a,0));
    CHECK(RtlAppendAsciizToString(&b,"c")==STATUS_BUFFER_TOO_SMALL);
    b.MaximumLength=3;
    CHECK(!RtlAppendAsciizToString(&b,"c") && RtlEqualString(&a,&b,1) && !RtlEqualString(&a,&b,0));
    const WCHAR word[]={'A','b',0};
    CHECK(!RtlInitUnicodeStringEx(&v,0) && !v.Buffer && !v.MaximumLength);
    CHECK(RtlCreateUnicodeString(&v,word) && v.MaximumLength==6 && v.Buffer!=word);
    CHECK(RtlPrefixUnicodeString(&u,&v,1) && !RtlPrefixUnicodeString(&u,&v,0));
    ULONG hash;
    CHECK(!RtlHashUnicodeString(&u,1,1,&hash) && hash==65599u*'A'+'B');
    CHECK(RtlHashUnicodeString(&u,0,2,&hash)==STATUS_INVALID_PARAMETER);
    RtlEraseUnicodeString(&v);
    CHECK(!v.Length && !v.Buffer[0] && !v.Buffer[1] && !RtlAppendUnicodeToString(&v,word));
    CHECK(RtlAppendUnicodeToString(&v,word)==STATUS_BUFFER_TOO_SMALL);
    CHECK(RtlAnsiStringToUnicodeSize(&a)==8 && RtlUnicodeStringToAnsiSize(&v)==3);
    RtlFreeUnicodeString(&v);
    const char *cursor="\x80x";
    CHECK(RtlAnsiCharToUnicodeChar(&cursor)==0x20ac && *cursor=='x');
    CHECK(!RtlMultiByteToUnicodeSize(&hash,cursor,1) && hash==2);
    CHECK(!RtlMultiByteToUnicodeN(y,3,&hash,cursor-1,2) && hash==2 && y[0]==0x20ac);
    CHECK(!RtlUpcaseUnicodeToMultiByteN(copy,2,&hash,word,4) && hash==2 && !memcmp(copy,"AB",2));
  }
  UNICODE_STRING u = {0};
  CHECK(RtlCreateUnicodeStringFromAsciiz(&u, "Caf\xe9\x80") && u.Length == 10 && u.MaximumLength == 12 &&
        u.Buffer[3] == 0xe9 && u.Buffer[4] == 0x20ac && !u.Buffer[5] && heap_blocks == 1);
  RtlFreeHeap(&peb, 0, u.Buffer);
  CHECK(!RtlCreateUnicodeStringFromAsciiz(&u, 0) && !RtlCreateUnicodeStringFromAsciiz(0, "x"));
  const WCHAR text[] = {0x20ac, 'x', 0x4e00, 'y'};
  char out[8] = {0};
  ULONG done = 0;
  CHECK(!RtlUnicodeToMultiByteN(out, 8, &done, text, 8) && done == 4 && (uint8_t)out[0] == 0x80 &&
        out[1] == 'x' && out[2] == '?' && out[3] == 'y');
  CHECK(!RtlUnicodeToMultiByteN(out, 2, &done, text, 8) && done == 2);
  CHECK(!RtlUnicodeToMultiByteN(out, 8, 0, text, 3) && RtlUnicodeToMultiByteN(0, 8, &done, text, 8));
  ULONG size = 0;
  CHECK(!RtlUnicodeToMultiByteSize(&size, text, 8) && size == 4 && RtlUnicodeToMultiByteSize(0, text, 2));
  UNICODE_STRING g = us("{6B29FC40-CA47-1067-b31d-00DD010662DA}");
  uint8_t guid[16];
  static const uint8_t expected[16] = {0x40, 0xfc, 0x29, 0x6b, 0x47, 0xca, 0x67, 0x10,
                                       0xb3, 0x1d, 0x00, 0xdd, 0x01, 0x06, 0x62, 0xda};
  CHECK(!RtlGUIDFromString(&g, guid) && !memcmp(guid, expected, 16));
  memset(guid, 0x5a, 16);
  const char *bad[] = {"6B29FC40-CA47-1067-B31D-00DD010662DA}", "{6B29FC40-CA47-1067-B31D-00DD010662DA",
                       "{6B29FC40-CA47-1067-B31D-00DD010662DX}", "{6B29FC40CCA47-1067-B31D-00DD010662DA}",
                       "{6B29FC40-CA47-1067-B31D-00DD010662DA}x"};
  for (unsigned i = 0; i < 5; i++) {
    UNICODE_STRING b = us(bad[i]);
    CHECK(RtlGUIDFromString(&b, guid) == STATUS_INVALID_PARAMETER && guid[0] == 0x5a);
  }
  const WCHAR hello[] = {'H', 'e', 'l', 'l', 'o', ' ', 'W', 'o', 'r', 'l', 'd', '\r', '\n'};
  int flags = -1;
  CHECK(RtlIsTextUnicode(hello, sizeof(hello), &flags) && (flags & 0x1) && (flags & 0x2) &&
        (flags & 0x4) && (flags & 0x1000) && !(flags & 0x0ff0));
  CHECK(RtlIsTextUnicode(hello, sizeof(hello), 0));
  const char ansi[] = "Hello World, ANSI!\r\n";
  CHECK(!RtlIsTextUnicode(ansi, (int)strlen(ansi), 0));
  flags = -1;
  CHECK(!RtlIsTextUnicode(ansi, (int)strlen(ansi), &flags) && (flags & 0x100));
  const WCHAR bom[] = {0xfeff, 0x4e00, 0x4e01};
  flags = 0x8;
  CHECK(RtlIsTextUnicode(bom, sizeof(bom), &flags) && flags == 0x8);
  const WCHAR reverse[] = {0xfffe, 0x4100, 0x4200};
  flags = -1;
  CHECK(!RtlIsTextUnicode(reverse, sizeof(reverse), &flags) && (flags & 0x80));
  flags = -1;
  CHECK(!RtlIsTextUnicode(hello, 7, &flags) && (flags & 0x200));
  flags = 9;
  CHECK(!RtlIsTextUnicode(hello, 1, &flags) && !flags && !RtlIsTextUnicode(0, 4, 0));
  puts("PASS ntdll upper ACP strings multibyte sizes GUID parsing text detection");
}
/* fx-w32user (fx-regcase review r1): ntdll upcases every UTF-16 unit with
 * Windows XP's table (sdk/libreg/upcase.h, the registry's), not Latin-1
 * only. Expected values are XP's, independently of upcase.h: the scripts
 * the Latin-1 code left alone, and the units XP keeps (no expansion, no
 * U+017F or U+0131 to ASCII, titlecase and surrogates unchanged). The
 * whole table is dumped for test_kernel32.py, which checks the MD5 ntfs-3g
 * records for XP's $UpCase. */
extern BOOLEAN W32API RtlPrefixUnicodeString(const UNICODE_STRING *, const UNICODE_STRING *, BOOLEAN);
extern NTSTATUS W32API RtlHashUnicodeString(const UNICODE_STRING *, BOOLEAN, ULONG, ULONG *);
static UNICODE_STRING wide(WCHAR *text) {
  uint16_t n = 0;
  while (text[n]) n++;
  return (UNICODE_STRING){(uint16_t)(2 * n), (uint16_t)(2 * n + 2), text};
}
static void upcase(void) {
  static const WCHAR rows[][2] = {
    {'a','A'}, {'z','Z'}, {0xe0,0xc0}, {0xfe,0xde}, {0xff,0x178}, {0x153,0x152}, {0x17e,0x17d},
    {0x101,0x100}, {0x192,0x191}, {0x1c6,0x1c4}, {0x3b1,0x391}, {0x3c2,0x3a3}, {0x3c3,0x3a3},
    {0x430,0x410}, {0x44f,0x42f}, {0x451,0x401}, {0x561,0x531}, {0x1e01,0x1e00}, {0x1f00,0x1f08},
    {0x2170,0x2160}, {0x24d0,0x24b6}, {0xff41,0xff21}, {0xff5a,0xff3a},
  };
  static const WCHAR kept[] = {'A', '@', '[', 0xb5, 0xdf, 0xf7, 0x131, 0x149, 0x17f, 0x1c5, 0x10d0,
                               0x2d00, 0xa641, 0xd800, 0xdbff, 0xdc00, 0xdfff, 0xffff, 0};
  for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++)
    CHECK(RtlUpcaseUnicodeChar(rows[i][0]) == rows[i][1] && RtlUpcaseUnicodeChar(rows[i][1]) == rows[i][1]);
  for (unsigned i = 0; i < sizeof(kept) / sizeof(kept[0]); i++) CHECK(RtlUpcaseUnicodeChar(kept[i]) == kept[i]);
  unsigned changed = 0;
  const char *dump = getenv("CIUKI_UPCASE_DUMP");
  FILE *f = dump ? fopen(dump, "wb") : 0;
  CHECK(!dump || f);
  for (unsigned c = 0; c < 65536; c++) {
    WCHAR u = RtlUpcaseUnicodeChar((WCHAR)c);
    if (u != c) changed++;
    CHECK(c < 0x80 ? u == (c >= 'a' && c <= 'z' ? c - 32 : c) : u >= 0x80);
    uint8_t le[2] = {(uint8_t)u, (uint8_t)(u >> 8)};
    if (f) CHECK(fwrite(le, 1, 2, f) == 2);
  }
  if (f) CHECK(!fclose(f));
  CHECK(changed == 636);
  /* RtlUpcaseUnicodeString; a short destination is STATUS_BUFFER_OVERFLOW
   * (Wine 10.0 dlls/ntdll/locale.c) and nothing is written. */
  WCHAR greek[] = {0x3b1, 0x3b2, 0x3b3, 0x3c2, 'x', 0x430, 0x451, 0xff41, 0xdf, 0}, out[10];
  WCHAR upper[] = {0x391, 0x392, 0x393, 0x3a3, 'X', 0x410, 0x401, 0xff21, 0xdf, 0};
  UNICODE_STRING g = wide(greek), ug = wide(upper), d = {0, sizeof(out), out};
  CHECK(!RtlUpcaseUnicodeString(&d, &g, 0) && d.Length == g.Length && !memcmp(out, upper, g.Length));
  memset(out, 0xa5, sizeof(out));
  d = (UNICODE_STRING){0, (uint16_t)(g.Length - 2), out};
  CHECK(RtlUpcaseUnicodeString(&d, &g, 0) == (NTSTATUS)0x80000005 && !d.Length && out[0] == 0xa5a5);
  /* Compare, Equal, Prefix and Hash fold through the same table. */
  WCHAR cyr[] = {0x43f, 0x440, 0x438, 0x432, 0x435, 0x442, 0}, CYR[] = {0x41f, 0x420, 0x418, 0x412, 0x415, 0x422, 0};
  UNICODE_STRING c1 = wide(cyr), c2 = wide(CYR);
  CHECK(!RtlCompareUnicodeString(&c1, &c2, 1) && RtlCompareUnicodeString(&c1, &c2, 0) > 0);
  CHECK(RtlEqualUnicodeString(&c1, &c2, 1) && !RtlEqualUnicodeString(&c1, &c2, 0));
  CHECK(RtlEqualUnicodeString(&g, &ug, 1) && !RtlEqualUnicodeString(&g, &ug, 0));
  UNICODE_STRING head = {6, 6, cyr};
  CHECK(RtlPrefixUnicodeString(&head, &c2, 1) && !RtlPrefixUnicodeString(&head, &c2, 0));
  ULONG h1, h2;
  CHECK(!RtlHashUnicodeString(&c1, 1, 0, &h1) && !RtlHashUnicodeString(&c2, 1, 0, &h2) && h1 == h2);
  CHECK(!RtlHashUnicodeString(&c1, 0, 0, &h1) && h1 != h2);
  /* No expansion and no Turkish/long-s folding: ß, ı, ſ stay apart from SS, I, S. */
  WCHAR sharp[] = {0xdf, 0}, ss[] = {'S', 'S', 0}, dotless[] = {0x131, 0}, I[] = {'I', 0}, longs[] = {0x17f, 0}, S[] = {'S', 0};
  UNICODE_STRING a1 = wide(sharp), a2 = wide(ss), b1 = wide(dotless), b2 = wide(I), e1 = wide(longs), e2 = wide(S);
  CHECK(!RtlEqualUnicodeString(&a1, &a2, 1) && !RtlEqualUnicodeString(&b1, &b2, 1) && !RtlEqualUnicodeString(&e1, &e2, 1));
  CHECK(RtlCompareUnicodeString(&e1, &e2, 1) > 0);
  puts("PASS fx-w32user ntdll upcase: XP's table for every UTF-16 unit (636 mappings), RtlUpcaseUnicodeString with STATUS_BUFFER_OVERFLOW, Compare/Equal/Prefix/Hash fold through it");
}
static void *run(void *unused) {
  (void)unused;
  w32_model_teb = &teb;
  teb.ProcessEnvironmentBlock = &peb;
  peb.ProcessHeap = &peb;
  teb.Tib.StackBase = (void *)~(uintptr_t)0;
  parameter_probes();
  registry();
  native();
  strings();
  upcase();
  return 0;
}
int main(void) {
  const size_t bytes = 1024 * 1024;
  void *stack = mmap(0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT,
                     -1, 0);
  CHECK(stack != MAP_FAILED);
  pthread_attr_t attr;
  pthread_t thread;
  CHECK(!pthread_attr_init(&attr) && !pthread_attr_setstack(&attr, stack, bytes));
  CHECK(!pthread_create(&thread, &attr, run, 0) && !pthread_join(thread, 0));
  printf("PASS ntdll upper checks=%u\n", checks);
  return 0;
}
