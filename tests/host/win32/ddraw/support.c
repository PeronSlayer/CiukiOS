/* Host allocation and recorded transport only; COM/GDI execute production code.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include <w32/ddraw.h>
#include <w32/services.h>

long host_allocations, host_bytes, host_fail_after = -1;
struct allocation {
  struct allocation *next;
  void *data;
  DWORD bytes;
};
static struct allocation *allocations;
static void *allocate(void *opaque, DWORD bytes) {
  (void)opaque;
  if (host_fail_after == 0)
    return 0;
  if (host_fail_after > 0)
    host_fail_after--;
  uint8_t *p = malloc(bytes + 64);
  struct allocation *a = malloc(sizeof(*a));
  assert(p && a);
  memset(p, 0xa5, bytes + 64);
  a->data = p + 32;
  a->bytes = bytes;
  a->next = allocations;
  allocations = a;
  host_allocations++;
  host_bytes += bytes;
  return a->data;
}
void host_canaries(void) {
  for (struct allocation *a = allocations; a; a = a->next)
    for (unsigned i = 0; i < 32; i++) {
      assert(((uint8_t *)a->data)[(int)i - 32] == 0xa5);
      assert(((uint8_t *)a->data)[a->bytes + i] == 0xa5);
    }
}
static void release(void *opaque, void *p, DWORD bytes) {
  (void)opaque;
  host_canaries();
  struct allocation **at = &allocations;
  while (*at && (*at)->data != p)
    at = &(*at)->next;
  assert(*at && (*at)->bytes == bytes);
  struct allocation *a = *at;
  *at = a->next;
  free((uint8_t *)p - 32);
  free(a);
  host_allocations--;
  host_bytes -= bytes;
}
static DWORD tid(void *p) {
  (void)p;
  return (DWORD)syscall(SYS_gettid);
}
static void wait_word(void *p, volatile DWORD *at, DWORD value) {
  (void)p;
  syscall(SYS_futex, at, 128, value, 0, 0, 0);
}
unsigned host_wakes; /* fx-wormsmatch round 2: wake_word calls (engine.c worker) */
static void wake_word(void *p, volatile DWORD *at) {
  (void)p;
  __atomic_add_fetch(&host_wakes, 1, __ATOMIC_SEQ_CST);
  syscall(SYS_futex, at, 129, 0x7fffffff, 0, 0, 0);
}
/* fx-exitq3: nonzero models ExitProcess's exit thread after the kernel
 * terminated the other threads (w32_exit_takeover). */
int host_process_exiting;
/* fx-exitq3b: one page standing for a terminated thread's stack, made
 * inaccessible as the kernel reclaims it. */
void *host_page(void) {
  void *p = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  assert(p != MAP_FAILED);
  return p;
}
void host_page_access(void *p, int on) {
  assert(!mprotect(p, 4096, on ? PROT_READ | PROT_WRITE : PROT_NONE));
}
void host_page_free(void *p) { assert(!munmap(p, 4096)); }
static int process_exit(void *p) {
  (void)p;
  return host_process_exiting;
}
static const struct w32_services services = {.alloc = allocate,
                                             .free = release,
                                             .thread_id = tid,
                                             .wait_word = wait_word,
                                             .wake_word = wake_word,
                                             .process_exit = process_exit};
const struct w32_services *w32_get_services(void) { return &services; }
unsigned host_play_frames;
/* fx-wormsdd: "load" records as "module/detail;" for engine.c. */
char host_load_records[2048];
void w32_diag(const char *event,const char *module,const char *detail)
{
  if (!strcmp(event,"load")) {
    size_t n=strlen(host_load_records),m=strlen(module),k=strlen(detail);
    if (n+m+k+3<sizeof(host_load_records)) {
      memcpy(host_load_records+n,module,m);host_load_records[n+m]='/';
      memcpy(host_load_records+n+m+1,detail,k);
      host_load_records[n+m+1+k]=';';host_load_records[n+m+2+k]=0;
    }
    return;
  }
  if (strcmp(event,"play") || strcmp(module,"ddraw.dll")) return;
  if (!strcmp(detail,"frame")) host_play_frames++;
  else assert(0);
}
extern uint64_t host_resident_clock(void);
extern void host_resident_wait(uint64_t);
const struct dd_backend dd_native_backend = {.clock_ns=host_resident_clock,.wait_ns=host_resident_wait};
void dd_native_start(void) {}
void dd_native_stop(void) {}
DDRESULT dd_native_exclusive_window(uintptr_t h, BOOL changes, BOOL band) { (void)h; (void)band; (void)changes; return 0; }
BOOL dd_native_window_live(uintptr_t h) { return !!h; }
DDRESULT dd_native_fullscreen_window(uintptr_t h, DWORD w, DWORD y) { (void)h; (void)w; (void)y; return 0; }
void dd_native_exclusive_end(uintptr_t o, uintptr_t h, BOOL c) { (void)o; (void)h; (void)c; }
void dd_native_exclusive_primary(uintptr_t h) { (void)h; }
DDRESULT dd_native_exclusive_show(uintptr_t h, BOOL mode) { (void)h; (void)mode; return 0; }
void dd_native_exclusive_shown(uintptr_t h) { (void)h; } /* fx-hlreturn round 7 */
void dd_native_record_modes(DWORD g, DWORD f, DWORD w, DWORD h, DWORD b, DWORD n, DWORD s) {
  (void)g; (void)f; (void)w; (void)h; (void)b; (void)n; (void)s;
}
DDRESULT dd_native_window_mode(uintptr_t h, DWORD w, DWORD y) {
  (void)h;
  (void)w;
  (void)y;
  return 0;
}
void *W32API MapViewOfFile(void *h, DWORD access, DWORD high, DWORD offset,
                           DWORD bytes) {
  (void)access;
  (void)high;
  (void)bytes;
  return (uint8_t *)h + offset;
}
BOOL W32API UnmapViewOfFile(const void *p) {
  (void)p;
  return 1;
}
int w32_stricmp(const char *a, const char *b) {
  while (*a && *b) {
    unsigned x = (unsigned char)*a++, y = (unsigned char)*b++;
    if (x >= 'a' && x <= 'z')
      x -= 32;
    if (y >= 'a' && y <= 'z')
      y -= 32;
    if (x != y)
      return x < y ? -1 : 1;
  }
  return (unsigned char)*a - (unsigned char)*b;
}
/* f5-10C selection layer imports. The engine tests install their own
 * providers; the font store is exercised by tests/host/win32/dialogs. */
void *W32API CreateFileA(const char *n, DWORD a, DWORD s, void *sa, DWORD c,
                         DWORD f, void *t) {
  (void)n, (void)a, (void)s, (void)sa, (void)c, (void)f, (void)t;
  return (void *)(intptr_t)-1;
}
BOOL W32API ReadFile(void *h, void *d, DWORD n, DWORD *got, void *o) {
  (void)h, (void)d, (void)n, (void)got, (void)o;
  return 0;
}
BOOL W32API WriteFile(void *h, const void *d, DWORD n, DWORD *put, void *o) {
  (void)h, (void)d, (void)n, (void)put, (void)o;
  return 0;
}
DWORD W32API GetFileSize(void *h, DWORD *high) {
  (void)h, (void)high;
  return 0xffffffffu;
}
DWORD W32API SetFilePointer(void *h, LONG at, LONG *high, DWORD how) {
  (void)h, (void)at, (void)high, (void)how;
  return 0xffffffffu;
}
BOOL W32API CloseHandle(void *h) {
  (void)h;
  return 1;
}
BOOL W32API CopyFileA(const char *a, const char *b, BOOL f) {
  (void)a, (void)b, (void)f;
  return 0;
}
BOOL W32API DeleteFileA(const char *a) {
  (void)a;
  return 0;
}
void *W32API LoadLibraryA(const char *a) {
  (void)a;
  return 0;
}
void *W32API GetProcAddress(void *m, const char *a) {
  extern BOOL host_resident_gdi;
  extern BOOL W32API w32_gdi_resident_surface(const void *,int (W32API *)(void *,unsigned,const RECT *,const void *,const POINT *,DWORD),void *);
  if (host_resident_gdi && !strcmp(a,"w32_gdi_resident_surface")) return (void *)w32_gdi_resident_surface;
  (void)m, (void)a;
  return 0;
}
/* fx-d3dsav round 14 (ddraw/glcaps.c): no module is loaded in this fixture;
 * the window-caps case replaces the resolvers. */
void *W32API GetModuleHandleA(const char *a) {
  extern BOOL host_resident_gdi;
  if (host_resident_gdi && !strcmp(a,"gdi32.dll")) return (void *)1;
  (void)a;
  return 0;
}
BOOL W32API FreeLibrary(void *m) {
  (void)m;
  return 1;
}
void W32API SetLastError(DWORD e) { (void)e; }
/* Printing is outside this surface fixture; its file service refuses I/O. */
DWORD W32API GetLastError(void) { return 2; }
DWORD W32API GetCurrentProcessId(void) { return (DWORD)getpid(); }
DWORD W32API GetTickCount(void) {
  struct timespec now;
  assert(!clock_gettime(CLOCK_MONOTONIC, &now));
  return (DWORD)((uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000);
}
BOOL W32API CreateDirectoryA(const char *p, void *sa) { (void)p; (void)sa; return 0; }
BOOL W32API RemoveDirectoryA(const char *p) { (void)p; return 0; }
BOOL W32API MoveFileA(const char *a, const char *b) { (void)a; (void)b; return 0; }
DWORD W32API GetFullPathNameA(const char *s, DWORD n, char *p, char **f) {
  (void)s; (void)n; (void)p; (void)f; return 0;
}
BOOL W32API FlushFileBuffers(void *h) { (void)h; return 0; }
