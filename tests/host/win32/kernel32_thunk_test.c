/* fx-bc-w16c rounds 2 and 3: KERNEL32 flat-thunk entry points.
 *
 * Round 2: ThunkConnect32 forwards a flat-thunk connection to the Win16
 * runtime of the process (the provider the Win16 host registers) and fails
 * without one, as a process with no 16-bit side.
 * Round 3: the 32->16 direction. ThunkConnect32 LS01 writes Wine's QT_Thunk
 * and FT_Prolog relay stubs; MapLS/UnMapLS/MapSL/MapSLFix and UTRegister
 * (Windows NT behaviour, lead decision) in C. Built with -m32 (Linux i386,
 * no W32_HOST_MODEL), the register entry points run for real: QT_Thunk,
 * FT_Prolog + FT_Thunk + FT_Exit12, SMapLS/SUnMapLS and their _IP_EBP_n
 * forms and UnMapSLFixArray, against a provider that stands for the Win16
 * host (tests/host/win16 runs the host side with real 16-bit code).
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/win16_thunk.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
unsigned int W32API ThunkConnect32(void *, const char *, const char *, const char *, HANDLE, DWORD);
uint32_t W32API MapLS(void *);
void W32API UnMapLS(uint32_t);
void *W32API MapSL(uint32_t);
void *W32API MapSLFix(uint32_t);
BOOL W32API UTRegister(HANDLE, const char *, const char *, const char *, void **, void *, void *);
void W32API UTUnRegister(HANDLE);
/* ABI rows of the provider record shared by kernel32.dll and win16host.exe
 * (i686: 4-byte pointers), one field per line. */
#define OFF(type, field, value) _Static_assert(offsetof(struct type, field) == (value), #type "." #field)
#define P(n) (sizeof(void *) == 4 ? 4 + 4 * (n) : 8 + 8 * (n))
OFF(ciuki_win16_call, target, 0);
OFF(ciuki_win16_call, args, 4);
OFF(ciuki_win16_call, bytes, 8);
OFF(ciuki_win16_call, map, 12);
OFF(ciuki_win16_call, eax, 16);
OFF(ciuki_win16_call, ebx, 20);
OFF(ciuki_win16_call, ecx, 24);
OFF(ciuki_win16_call, edx, 28);
OFF(ciuki_win16_call, esi, 32);
OFF(ciuki_win16_call, edi, 36);
OFF(ciuki_win16_call, popped, 40);
OFF(ciuki_win16_call, copy_back, 44);
OFF(ciuki_win16_call, esp, 48);
OFF(ciuki_win16_call, flags, 52);
_Static_assert(sizeof(struct ciuki_win16_call) == 56, "ciuki_win16_call size");
_Static_assert(CIUKI_WIN16_CALL_LONG_RETURN == 1u, "CIUKI_WIN16_CALL_LONG_RETURN");
OFF(ciuki_win16_thunk_provider, size, 0);
OFF(ciuki_win16_thunk_provider, connect, P(0));
OFF(ciuki_win16_thunk_provider, call16, P(1));
OFF(ciuki_win16_thunk_provider, map_ls, P(2));
OFF(ciuki_win16_thunk_provider, unmap_ls, P(3));
OFF(ciuki_win16_thunk_provider, map_sl, P(4));
_Static_assert(sizeof(struct ciuki_win16_thunk_provider) == P(5), "ciuki_win16_thunk_provider size");
static DWORD last;
void W32API SetLastError(DWORD e) { last = e; }
static const void *seen_data;
static const char *seen_name;
static DWORD seen_reason;
static uint32_t ls_table = 0x00c0ffeeu, unmapped, unmaps;
static unsigned int W32API connect(void *data, const char *name, const char *m16, const char *m32, HANDLE module, DWORD reason) {
  assert(!strcmp(m16, "X16.DLL") && !strcmp(m32, "X32.DLL") && module == (HANDLE)0x10000000);
  seen_data = data; seen_name = name; seen_reason = reason;
  if (((char *)data)[0] == 'L' && reason == 1) memcpy((char *)data + 8, &ls_table, 4); /* the host's MapSL */
  return 1;
}
static uint32_t W32API map_ls(uint32_t linear) { return 0x00170000u | (linear & 0xfffu); }
static void W32API unmap_ls(uint32_t segptr) { unmapped = segptr; unmaps++; }
static uint32_t W32API map_sl(uint32_t segptr) { return segptr == 0x00170123u ? 0x00400123u : 0; }
#if defined(__i386__) && !defined(W32_HOST_MODEL)
static struct ciuki_win16_call seen_call;
static uint8_t seen_block[128];
static uint32_t W32API call16(struct ciuki_win16_call *c) {
  seen_call = *c;
  assert(c->bytes <= sizeof(seen_block));
  memcpy(seen_block, (void *)(uintptr_t)c->args, c->bytes);
  if (c->target == 0x12340000u) { /* QT: a Pascal target taking one DWORD */
    c->eax = 0x1234; c->edx = 0x5678; c->ecx = 0x99; c->popped = 4;
    return 0;
  }
  if (c->target == 0x56780000u) { /* FT: f(struct far *, DWORD), writes the structure */
    uint32_t *block = (uint32_t *)(uintptr_t)c->args;
    assert(c->map == 1 && c->bytes == 16 && block[0] == c->args + 8 && c->copy_back);
    uint32_t x = block[2], y = block[3], z = block[1];
    block[2] = x + 1; block[3] = y + 1; /* what the 16-bit target wrote, copied back */
    c->eax = x + y + z; c->edx = 0; c->ecx = 0; c->popped = 8;
    return 0;
  }
  return 1;
}
uint32_t qt_caller(void);
uint32_t W32API ft_thunk(uint32_t, uint32_t, uint32_t);
uint32_t smap(uint32_t);
uint32_t ebp_forms(uint32_t *);
uint32_t fix_array(void);
uint32_t qt_esp, qt_expected, qt_ebx, qt_esi, qt_edi, qt_ecx, qt_edx, ft_esp, ft_ebp, ft_struct[2];
__asm__(".text\n"
        ".globl qt_caller\nqt_caller:\n"
        "pushl %ebp\nmovl %esp,%ebp\npushl %ebx\npushl %esi\npushl %edi\nsubl $52,%esp\n"
        "leal -64(%ebp),%eax\nmovl %eax,qt_expected\n"
        "movl $0x11111111,%ebx\nmovl $0x22222222,%esi\nmovl $0x33333333,%edi\n"
        "pushl $0xaaaa0007\nmovl $0x12340000,%edx\ncall QT_Thunk\n"
        "movl %esp,qt_esp\nmovl %ebx,qt_ebx\nmovl %esi,qt_esi\nmovl %edi,qt_edi\nmovl %ecx,qt_ecx\nmovl %edx,qt_edx\n"
        "leal -12(%ebp),%esp\npopl %edi\npopl %esi\npopl %ebx\npopl %ebp\nret\n"
        /* A thunk-compiler FT thunk: stdcall, 12 argument bytes. */
        ".globl ft_thunk\nft_thunk:\n"
        "movl $0x56780000,%edx\nmovl $0x0c01,%ecx\ncall FT_Prolog\n"
        "subl $8,%esp\nmovl 8(%ebp),%eax\nmovl %eax,(%esp)\nmovl 12(%ebp),%eax\nmovl %eax,4(%esp)\n"
        "movl %esp,%eax\npushl 16(%ebp)\npushl %eax\nmovl $1,-20(%ebp)\ncall FT_Thunk\n"
        "movl %esp,ft_esp\nmovl %ebp,ft_ebp\n"
        "movl -72(%ebp),%ecx\nmovl %ecx,ft_struct\nmovl -68(%ebp),%ecx\nmovl %ecx,ft_struct+4\n"
        "movl %eax,%ebx\njmp FT_Exit12\n"
        ".globl smap\nsmap:\nmovl 4(%esp),%eax\ncall SMapLS\nmovl %edx,%eax\nret\n"
        ".globl ebp_forms\nebp_forms:\n"
        "pushl %ebp\nmovl 8(%esp),%ebp\ncall SMapLS_IP_EBP_8\ncall SMapLS_IP_EBP_40\n"
        "movl $0x4242,%eax\ncall SUnMapLS_IP_EBP_12\npopl %ebp\nret\n"
        ".globl fix_array\nfix_array:\nmovl $77,%eax\npushl $0\npushl $2\ncall UnMapSLFixArray\nret\n");
void W32API QT_Thunk(void);
void W32API FT_Prolog(void);
static void register_entries(void) {
  assert(qt_caller() == 0x1234);
  assert(seen_call.target == 0x12340000u && seen_call.bytes == 64 && seen_call.map == 0 && !seen_call.copy_back);
  assert(seen_call.ebx == 0x11111111u && seen_call.esi == 0x22222222u && seen_call.edi == 0x33333333u);
  assert(!memcmp(seen_block, "\x07\x00\xaa\xaa", 4));
  assert(qt_esp == qt_expected && qt_ebx == 0x11111111u && qt_esi == 0x22222222u && qt_edi == 0x33333333u);
  assert(qt_ecx == 0x99 && qt_edx == 0x5678);
  assert(ft_thunk(10, 20, 3) == 33);
  assert(ft_esp == ft_ebp - 72 && ft_struct[0] == 11 && ft_struct[1] == 21);
  assert(seen_call.ecx == 0x0c01 && seen_call.edx == 0x56780000u);
  assert(smap(0x1234) == 0 && smap(0x00401234u) == 0x00170234u);
  uint32_t slots[11] = {0};
  slots[2] = 0x00500010u; slots[10] = 0x00600020u; slots[3] = 0x00170abcu;
  assert(ebp_forms(slots) == 0x4242);
  assert(slots[2] == 0x00170010u && slots[10] == 0x00170020u && slots[3] == 0 && unmapped == 0x00170abcu);
  assert(fix_array() == 77);
}
#endif
int main(void) {
  char sl[0x24] = "SL01", bad[0x24] = "XX01";
  uint8_t ls[0x80] = "LS01";
  assert(!ThunkConnect32(sl, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) && last == 120);
  /* No Win16 runtime: MapLS passes a low pointer through, maps nothing else. */
  assert(MapLS((void *)0x1234) == 0x1234 && !MapLS((void *)0x00401234u) && MapSL(0x2345) == (void *)0x2345 && !MapSL(0x00170123u));
  void *thunk = (void *)1;
  last = 0;
  assert(!UTRegister((HANDLE)0x10000000, "X16.DLL", "UTInit", "UTProc", &thunk, 0, 0) && !thunk && last == 120);
  UTUnRegister((HANDLE)0x10000000);
  static const struct ciuki_win16_thunk_provider provider = {sizeof(provider), connect,
#if defined(__i386__) && !defined(W32_HOST_MODEL)
                                                             call16,
#else
                                                             0,
#endif
                                                             map_ls, unmap_ls, map_sl};
  CiukiSetWin16ThunkProvider(&provider);
  assert(!ThunkConnect32(bad, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) && last == 87);
  assert(!ThunkConnect32(0, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) && last == 87);
  assert(ThunkConnect32(sl, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) == 1);
  assert(seen_data == sl && !strcmp(seen_name, "X_THUNKDATA16") && seen_reason == 1);
  /* LS01: offsetQTThunk 1Ch = 40h, offsetFTProlog 20h = 60h. */
  ls[0x1c] = 0x40; ls[0x20] = 0x60;
  assert(ThunkConnect32(ls, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 1) == 1);
  static const uint8_t qt[] = {0x33, 0xc9, 0x8a, 0x4d, 0xfc, 0x8b, 0x14, 0x8d, 0xee, 0xff, 0xc0, 0x00, 0xb8};
  static const uint8_t ft[] = {0x0f, 0xb6, 0xd1, 0x8b, 0x14, 0x95, 0xee, 0xff, 0xc0, 0x00, 0x68};
  assert(!memcmp(ls + 0x40, qt, sizeof(qt)) && ls[0x51] == 0xff && ls[0x52] == 0xe0);
  assert(!memcmp(ls + 0x60, ft, sizeof(ft)) && ls[0x6f] == 0xc3);
  uint32_t qt_target, ft_target;
  memcpy(&qt_target, ls + 0x4d, 4);
  memcpy(&ft_target, ls + 0x6b, 4);
#if defined(__i386__) && !defined(W32_HOST_MODEL)
  assert(qt_target == (uint32_t)(uintptr_t)QT_Thunk && ft_target == (uint32_t)(uintptr_t)FT_Prolog);
#else
  assert(!qt_target && !ft_target);
#endif
  memset(ls + 0x40, 0, 0x40);
  assert(ThunkConnect32(ls, "X_THUNKDATA16", "X16.DLL", "X32.DLL", (HANDLE)0x10000000, 0) == 1 && seen_data == ls && !seen_reason);
  assert(!ls[0x40] && !ls[0x60]); /* detach writes nothing */
  assert(MapLS((void *)0x00401123u) == 0x00170123u && MapSL(0x00170123u) == (void *)0x00400123u &&
         MapSLFix(0x00170123u) == (void *)0x00400123u);
  UnMapLS(0x00170123u);
  UnMapLS(0x1234); /* no selector: nothing to release */
  assert(unmapped == 0x00170123u && unmaps == 1);
#if defined(__i386__) && !defined(W32_HOST_MODEL)
  register_entries();
  puts("PASS kernel32 i386 QT_Thunk FT_Prolog FT_Thunk FT_Exit SMapLS SUnMapLS IP_EBP UnMapSLFixArray");
#endif
  puts("PASS kernel32 ThunkConnect32 provider, magic and no-runtime refusal");
  puts("PASS kernel32 LS01 relay stubs MapLS MapSL UTRegister");
  return 0;
}
