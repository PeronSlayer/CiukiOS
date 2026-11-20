/* fx-gap61 w32r4: the Windows 9x KERNEL32 internals ported from Wine 10.0
 * krnl386.exe16 (sdk/win32/kernel32/w9xint.c, FT_PrologPrime/QT_ThunkPrime
 * helpers in thunk.c). Built with -m32 (Linux i386, no W32_HOST_MODEL): the
 * register entry points (CommonUnimpStub, VxDCall0-8, LogApiThk*, MapHInst*,
 * AllocMappedBuffer/FreeMappedBuffer, W32S_BackTo32) and the WINAPIV SSCall
 * run as real i386 code; each check states the Wine behaviour it ports. Before
 * this pass all of them were nonreturning W21 stubs (STATUS_NOT_IMPLEMENTED).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/win16_thunk.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
typedef uint16_t WORD;

/* ---- KERNEL32/USER32 services the file imports ---- */
static DWORD last_error, closed[8], nclosed, terminated[2], globals_live;
void W32API SetLastError(DWORD e) { last_error = e; }
BOOL W32API CloseHandle(HANDLE h) { closed[nclosed++ % 8] = (DWORD)(uintptr_t)h; return 1; }
void W32API Sleep(DWORD ms) { (void)ms; }
BOOL W32API TerminateThread(HANDLE h, DWORD code) { terminated[0] = (DWORD)(uintptr_t)h; terminated[1] = code; return 1; }
HANDLE W32API GlobalAlloc(DWORD flags, DWORD n) { (void)flags; globals_live++; return calloc(1, n); }
void *W32API GlobalLock(HANDLE h) { return h; }
BOOL W32API GlobalUnlock(HANDLE h) { (void)h; return 1; }
HANDLE W32API GlobalFree(HANDLE h) { globals_live--; free(h); return 0; }
ULONG W32API RtlNtStatusToDosError(NTSTATUS s) { return (DWORD)s == 0xc0000034u ? 2 : 317; }
static int W32API fake_wvsprintf(char *out, const char *fmt, va_list args) { return vsprintf(out, fmt, args); }
static int W32API fake_loadstring(HANDLE h, DWORD id, char *out, int n) {
  (void)h;
  return snprintf(out, (size_t)n, "string %u", (unsigned)id);
}
HANDLE W32API GetModuleHandleA(const char *name) { return strcmp(name, "user32.dll") ? 0 : (HANDLE)0x4000; }
HANDLE W32API LoadLibraryA(const char *name) { (void)name; return 0; }
void *W32API GetProcAddress(HANDLE h, const char *name) {
  CHECK(h == (HANDLE)0x4000);
  return !strcmp(name, "wvsprintfA") ? (void *)fake_wvsprintf : !strcmp(name, "LoadStringA") ? (void *)fake_loadstring : 0;
}
/* ---- the functions under test ---- */
void W32API CiukiSetWin16ThunkProvider(const struct ciuki_win16_thunk_provider *);
int W32API k32LoadStringA(HANDLE, DWORD, char *, int);
int k32wsprintfA(char *, const char *, ...);
void W32API DisposeLZ32Handle(HANDLE);
BOOL W32API TerminateThreadEx(HANDLE, DWORD, DWORD);
DWORD W32API RefreshDaylightInformation(DWORD);
DWORD W32API K32_RtlNtStatusToDosError(DWORD);
DWORD W32API K32_NtCreateFile(void *, DWORD, void *, void *, void *, DWORD, DWORD, DWORD, DWORD, void *, DWORD);
int _DebugOut(DWORD, const char *, ...);
int dprintf(const char *, ...);
WORD W32API GlobalFree16(WORD);
WORD W32API K32WOWGlobalFree16(WORD);
WORD W32API K32WOWGlobalUnlockFree16(DWORD);
BOOL W32API K32WOWGetDescriptor(DWORD, void *);
WORD W32API MapHModuleLS(HANDLE);
BOOL W32API K32WOWCallback16Ex(DWORD, DWORD, DWORD, void *, DWORD *);
DWORD W32API K32WOWCallback16(DWORD, DWORD);
DWORD W32API AllocSLCallback(void *, void *);
void W32API PK16FNF(char *);
void k32_prime_qtthunk(uint8_t *relay, uint32_t offset);
void k32_prime_ftprolog(uint8_t *relay, uint32_t offset);
DWORD SSCall(DWORD, DWORD, void *, ...);

/* Register-ABI drivers: each returns EAX and checks ESP and the preserved
 * registers itself (the stub must remove exactly the stated DWORDs). */
struct regs { uint32_t eax, ecx, edx, edi, esp_delta; };
struct regs r; /* read and written by the assembly drivers */
/* CommonUnimpStub with ECX = (kind << 4) | 2 and two arguments pushed. */
extern void drive_unimp(uint32_t ecx);
/* VxDCall3 with service pushed; EAX, ECX, EDX after the call. */
extern void drive_vxd(uint32_t service);
/* MapHInstLS / MapHInstLS_PN with EAX in. */
extern void drive_maphinst(uint32_t eax, int pn);
/* AllocMappedBuffer EDI = size; FreeMappedBuffer EDI = buffer. */
extern void drive_alloc_mapped(uint32_t size);
extern void drive_free_mapped(uint32_t buffer);
/* LogApiThkLSF with one pushed argument; all registers kept. */
extern void drive_logapi(void);
/* W32S_BackTo32: the return address is the procedure (here backto_proc). */
extern void drive_backto(void);
__asm__(".text\n"
  ".globl drive_unimp\ndrive_unimp:\n"
  "pushl %ebx\nmovl 8(%esp),%ecx\nmovl %esp,%ebx\npushl $0x11\npushl $0x22\nmovl $0,%eax\ncall CommonUnimpStub\n"
  "movl %eax,r\nsubl %esp,%ebx\nmovl %ebx,r+16\npopl %ebx\nret\n"
  ".globl drive_vxd\ndrive_vxd:\n"
  "pushl %ebx\nmovl 8(%esp),%eax\nmovl %esp,%ebx\nmovl $0x1111,%ecx\nmovl $0x2222,%edx\npushl %eax\ncall VxDCall3\n"
  "movl %eax,r\nmovl %ecx,r+4\nmovl %edx,r+8\nsubl %esp,%ebx\nmovl %ebx,r+16\npopl %ebx\nret\n"
  ".globl drive_maphinst\ndrive_maphinst:\n"
  "movl 4(%esp),%eax\ncmpl $0,8(%esp)\njne 1f\ncall MapHInstLS\njmp 2f\n1:\ncall MapHInstLS_PN\n2:\nmovl %eax,r\nret\n"
  ".globl drive_alloc_mapped\ndrive_alloc_mapped:\n"
  "pushl %edi\nmovl 8(%esp),%edi\ncall AllocMappedBuffer\nmovl %eax,r\nmovl %edi,r+12\npopl %edi\nret\n"
  ".globl drive_free_mapped\ndrive_free_mapped:\n"
  "pushl %edi\nmovl 8(%esp),%edi\nmovl $0x5a5a,%eax\ncall FreeMappedBuffer\nmovl %eax,r\nmovl %edi,r+12\npopl %edi\nret\n"
  ".globl drive_logapi\ndrive_logapi:\n"
  "pushl %ebx\nmovl %esp,%ebx\nmovl $7,%eax\nmovl $8,%ecx\nmovl $9,%edx\npushl $0\ncall LogApiThkLSF\n"
  "movl %eax,r\nmovl %ecx,r+4\nmovl %edx,r+8\nsubl %esp,%ebx\nmovl %ebx,r+16\npopl %ebx\nret\n"
  ".globl drive_backto\ndrive_backto:\n"
  "pushl %ebx\nmovl %esp,%ebx\nmovl $0x33,%ecx\n"
  "pushl $10\npushl $9\npushl $8\npushl $7\npushl $6\npushl $5\npushl $4\npushl $3\npushl $2\npushl $1\n"
  "pushl $3f\npushl $backto_proc\njmp W32S_BackTo32\n"
  "3:\nmovl %eax,r\nmovl %ecx,r+4\naddl $40,%esp\nsubl %esp,%ebx\nmovl %ebx,r+16\npopl %ebx\nret\n");
/* The ten-argument procedure W32S_BackTo32 calls: sum of a*index. */
__attribute__((stdcall, used)) uint32_t backto_proc(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f,
                                                    uint32_t g, uint32_t h, uint32_t i, uint32_t j) {
  return a * 1 + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9 + j * 10;
}
static __attribute__((stdcall)) uint32_t minus(uint32_t a, uint32_t b) { return a - b; }
static uint32_t plus3(uint32_t a, uint32_t b, uint32_t c) { return a + b + c; }

/* Win16 provider model: MapLS aliases, one 16-bit call. */
static struct ciuki_win16_call seen;
static uint8_t seen_args[16];
static uint32_t W32API p_call16(struct ciuki_win16_call *c) {
  seen = *c;
  memcpy(seen_args, (void *)(uintptr_t)c->args, c->bytes);
  c->eax = 0x12345678;
  c->edx = 0x9abc;
  return 0;
}
static uint32_t W32API p_map_ls(uint32_t linear) { return linear ? 0x00170000u | (linear & 0xffff) : 0; }
static unsigned unmapped;
static void W32API p_unmap_ls(uint32_t s) { (void)s; unmapped++; }
static uint32_t W32API p_map_sl(uint32_t s) { return s; }
static const struct ciuki_win16_thunk_provider provider = {sizeof(provider), 0, p_call16, p_map_ls, p_unmap_ls, p_map_sl};

int main(void) {
  /* CommonUnimpStub (Wine thunk.c): kind 15 -1, 14 120, 13 50, 1 1, else 0;
   * the low nibble of ECX is the argument count removed. */
  static const uint32_t kinds[][2] = {{15, 0xffffffffu}, {14, 120}, {13, 50}, {1, 1}, {7, 0}};
  for (unsigned i = 0; i < 5; i++) {
    drive_unimp(kinds[i][0] << 4 | 2);
    CHECK(r.eax == kinds[i][1] && r.esp_delta == 0);
  }
  /* VxDCall (Wine vxd.c): no VxD module serves the service: EAX -1, only the
   * service DWORD removed, ECX/EDX preserved. */
  drive_vxd(0x002a0010);
  CHECK(r.eax == 0xffffffffu && r.ecx == 0x1111 && r.edx == 0x2222 && r.esp_delta == 0);
  /* LogApiThk*: ret 4, every register kept. */
  drive_logapi();
  CHECK(r.eax == 7 && r.ecx == 8 && r.edx == 9 && r.esp_delta == 0);
  /* MapHInstLS/MapHInstLS_PN (Wine ne_module.c): a 16-bit handle maps to
   * itself, a Win32 module without a 16-bit alias to 0, and _PN keeps 0. */
  drive_maphinst(0x1234, 0);
  CHECK(r.eax == 0x1234);
  last_error = 0;
  drive_maphinst(0x10000000, 0);
  CHECK(r.eax == 0 && last_error == 120);
  drive_maphinst(0, 1);
  CHECK(r.eax == 0);
  /* SSCall (WINAPIV): FUN gets NR/4 DWORDs, stdcall or cdecl. */
  CHECK(SSCall(8, 0, (void *)minus, 50, 8) == 42);
  CHECK(SSCall(12, 0, (void *)plus3, 1, 2, 3) == 6);
  /* W32S_BackTo32: the return address is the procedure, ten arguments. */
  drive_backto();
  CHECK(r.eax == 385 && r.ecx == 0x33 && r.esp_delta == 0);
  /* AllocMappedBuffer/FreeMappedBuffer (Wine thunk.c): without the Win16
   * side MapLS of a flat block fails: EAX = EDI = 0 and nothing leaks. */
  drive_alloc_mapped(32);
  CHECK(r.eax == 0 && r.edi == 0 && globals_live == 0);
  CiukiSetWin16ThunkProvider(&provider);
  drive_alloc_mapped(32);
  CHECK(r.edi && (r.eax >> 16) == 0x17 && globals_live == 1);
  uint32_t buffer = r.edi;
  CHECK(((uint32_t *)(uintptr_t)buffer)[-1] == r.eax);
  memset((void *)(uintptr_t)buffer, 0xcc, 32);
  drive_free_mapped(buffer);
  CHECK(r.eax == 0x5a5a && r.edi == buffer && globals_live == 0 && unmapped == 1);
  /* K32WOWCallback16Ex (Wine wowthunk.c): the caller-ordered block goes to
   * the 16-bit stack, the result is DX:AX; over 16 bytes or a private flag
   * is ERROR_INVALID_PARAMETER. */
  uint16_t words[3] = {1, 2, 3};
  DWORD result = 0;
  CHECK(K32WOWCallback16Ex(0x01230045, 1, 6, words, &result) && result == 0x9abc5678u);
  CHECK(seen.target == 0x01230045 && seen.bytes == 6 && !memcmp(seen_args, words, 6));
  CHECK(!K32WOWCallback16Ex(0x01230045, 0, 18, words, &result) && last_error == 87);
  CHECK(!K32WOWCallback16Ex(0x01230045, 2, 4, words, &result) && last_error == 87);
  CHECK(K32WOWCallback16(0x01230046, 0xdeadbeef) == 0x9abc5678u && seen.bytes == 4 &&
        *(uint32_t *)seen_args == 0xdeadbeef);
  CiukiSetWin16ThunkProvider(0);
  last_error = 0;
  CHECK(!K32WOWCallback16Ex(0x01230045, 0, 2, words, &result) && last_error == 120);
  CHECK(K32WOWCallback16(0x01230046, 1) == 0);
  /* FT_PrologPrime/QT_ThunkPrime write Wine's relay stubs with the table
   * whose pointer is stored at relay+offset. */
  uint8_t relay[64] = {0};
  *(uint32_t *)(relay + 40) = 0x00445566;
  k32_prime_qtthunk(relay, 40);
  static const uint8_t qt[] = {0x33, 0xc9, 0x8a, 0x4d, 0xfc, 0x8b, 0x14, 0x8d, 0x66, 0x55, 0x44, 0x00, 0xb8};
  CHECK(!memcmp(relay, qt, sizeof(qt)) && relay[17] == 0xff && relay[18] == 0xe0);
  k32_prime_ftprolog(relay, 40);
  static const uint8_t ft[] = {0x0f, 0xb6, 0xd1, 0x8b, 0x14, 0x95, 0x66, 0x55, 0x44, 0x00, 0x68};
  CHECK(!memcmp(relay, ft, sizeof(ft)) && relay[15] == 0xc3);
  /* 16-bit heap and modules: Wine's invalid-handle paths. */
  CHECK(GlobalFree16(0x1235) == 0x1235 && last_error == 120 && GlobalFree16(0) == 0);
  CHECK(K32WOWGlobalFree16(0x77) == 0x77 && K32WOWGlobalUnlockFree16(0x00770000) == 0);
  uint8_t ldt[8];
  CHECK(!K32WOWGetDescriptor(0x00170000, ldt) && last_error == 120);
  CHECK(MapHModuleLS((HANDLE)0x2a) == 0x2a && AllocSLCallback((void *)1, 0) == 0);
  char name[16] = "x";
  PK16FNF(name);
  CHECK(!name[0]);
  /* USER helpers through USER32 (Wine thunk.c k32LoadStringA/k32wsprintfA). */
  char text[64];
  CHECK(k32wsprintfA(text, "%d-%s", 42, "ok") == 5 && !strcmp(text, "42-ok"));
  CHECK(k32LoadStringA(0, 7, text, sizeof(text)) == 8 && !strcmp(text, "string 7"));
  /* Handles and process. */
  DisposeLZ32Handle((HANDLE)2);
  DisposeLZ32Handle((HANDLE)(intptr_t)-1);
  DisposeLZ32Handle((HANDLE)0x80);
  CHECK(nclosed == 1 && closed[0] == 0x80);
  CHECK(TerminateThreadEx((HANDLE)0x44, 9, 0) && terminated[0] == 0x44 && terminated[1] == 9);
  CHECK(RefreshDaylightInformation(0) == 1);
  CHECK(K32_RtlNtStatusToDosError(0xc0000034u) == 2);
  HANDLE file = (HANDLE)5;
  DWORD io[2] = {1, 1};
  CHECK(K32_NtCreateFile(&file, 0, 0, io, 0, 0, 0, 0, 0, 0, 0) == 0xc0000002u && !file && io[0] == 0xc0000002u);
  CHECK(_DebugOut(1, "%s", "x") == 0 && dprintf("%d", 1) == 0);
  puts("PASS kernel32 w32r4 Windows 9x internals: CommonUnimpStub VxDCall LogApiThk MapHInst SSCall W32S_BackTo32 "
       "AllocMappedBuffer WOWCallback16 thunk primes 16-bit handles USER helpers");
  return 0;
}
