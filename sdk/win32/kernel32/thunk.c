/* Windows 95 flat thunks, KERNEL32 side (fx-bc-w16c rounds 2 and 3).
 *
 * A thunk-compiler 32-bit DLL calls ThunkConnect32 from DllMain with its
 * ThunkData32 ("SL01" for 16->32 targets, "LS01" for 32->16 calls), the name
 * of the 16-bit DLL's thunk data, the two module names, its HMODULE and the
 * reason. Windows 9x connects it to the 16-bit DLL loaded in the Win16
 * context; CiukiOS loads such a DLL into the Win16 host process (contract
 * D02 amendment, docs/design/win16-subsystem-contract.md), which registers
 * a provider here when it starts (w32/win16_thunk.h). A process without a
 * Win16 runtime in its address space fails the connection, so the DLL's
 * DllMain fails as on a system without the 16-bit side.
 *
 * 32->16 (LS01): ThunkConnect32 writes the QT_Thunk and FT_Prolog relay
 * stubs into the ThunkDataLS32 record exactly as Wine's _write_qtthunk and
 * _write_ftprolog do; QT_Thunk, FT_Prolog, FT_Thunk and FT_Exit0..56 are
 * the register entry points of Wine 10.0 krnl386.exe16/thunk.c, and SMapLS,
 * SUnMapLS, their _IP_EBP_n forms, MapLS, UnMapLS, MapSL, MapSLFix and
 * UnMapSLFixArray those of Wine 10.0 krnl386.exe16/selector.c. QT_Thunk and
 * FT_Thunk hand the call to the provider, which runs the 16-bit target as a
 * nested call of the Win16 task whose thread holds the Win16 lock.
 *
 * Universal Thunks (UTRegister/UTUnRegister) behave as on Windows NT (lead
 * decision 2026-11-11): Win32 processes do not share the Win16 address
 * space, so UTRegister fails with ERROR_CALL_NOT_IMPLEMENTED.
 *
 * K32Thk1632Prolog/Epilog bracket the 32-bit body of a 16->32 thunk: on
 * Windows 95 they release and restore the Win16Mutex (Wine 10.0
 * krnl386.exe16/thunk.c). The CiukiOS host releases its task token before
 * entering the entire native body, and restores it after return, including
 * bodies that wait in KERNEL32. Both entries therefore preserve every
 * register and return; provider reentry acquires the calling task's token.
 *
 * Sources: Microsoft KB Q154093 (flat thunk DLL pairs), M. Pietrek, DDJ 1996
 * "Thunking in Windows 95", Wine 10.0 krnl386.exe16/thunk.c and selector.c.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include <w32/win16_thunk.h>
#define K32_ERROR_INVALID_PARAMETER 87
#define K32_ERROR_CALL_NOT_IMPLEMENTED 120
static const struct ciuki_win16_thunk_provider *k32_thunk_provider;
void W32API CiukiSetWin16ThunkProvider(const struct ciuki_win16_thunk_provider *provider) {
  k32_thunk_provider = provider && provider->size >= sizeof(*provider) ? provider : 0;
}
#if defined(__i386__) && !defined(W32_HOST_MODEL)
void W32API QT_Thunk(void);
void W32API FT_Prolog(void);
static uint32_t k32_entry(void (W32API *entry)(void)) { return (uint32_t)(uintptr_t)entry; }
#define K32_QT_THUNK k32_entry(QT_Thunk)
#define K32_FT_PROLOG k32_entry(FT_Prolog)
#else
#define K32_QT_THUNK 0u
#define K32_FT_PROLOG 0u
#endif
static void k32_put32(uint8_t *at, uint32_t value) {
  for (unsigned n = 0; n < 4; n++) at[n] = (uint8_t)(value >> (8 * n));
}
static uint32_t k32_get32(const uint8_t *at) {
  return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}
/* Wine _write_qtthunk: xor ecx,ecx; mov cl,[ebp-4]; mov edx,[4*ecx+table];
 * mov eax,QT_Thunk; jmp eax. */
static void k32_write_qtthunk(uint8_t *x, uint32_t table) {
  static const uint8_t head[] = {0x33, 0xc9, 0x8a, 0x4d, 0xfc, 0x8b, 0x14, 0x8d};
  for (unsigned n = 0; n < sizeof(head); n++) x[n] = head[n];
  k32_put32(x + 8, table);
  x[12] = 0xb8;
  k32_put32(x + 13, K32_QT_THUNK);
  x[17] = 0xff;
  x[18] = 0xe0;
}
/* Wine _write_ftprolog: movzx edx,cl; mov edx,[4*edx+table]; push FT_Prolog; ret. */
static void k32_write_ftprolog(uint8_t *x, uint32_t table) {
  static const uint8_t head[] = {0x0f, 0xb6, 0xd1, 0x8b, 0x14, 0x95};
  for (unsigned n = 0; n < sizeof(head); n++) x[n] = head[n];
  k32_put32(x + 6, table);
  x[10] = 0x68;
  k32_put32(x + 11, K32_FT_PROLOG);
  x[15] = 0xc3;
}
/* fx-gap61 w32r4: the provider for the WOW callbacks of w9xint.c. */
const struct ciuki_win16_thunk_provider *k32_win16_provider(void);
const struct ciuki_win16_thunk_provider *k32_win16_provider(void) { return k32_thunk_provider; }
/* FT_PrologPrime/QT_ThunkPrime (Wine 10.0 krnl386.exe16/thunk.c): the first
 * call through a thunk-compiler relay writes the FT_Prolog/QT_Thunk stub at
 * the relay code, with the target table whose pointer is stored at
 * relay+offset, and jumps to it. */
void k32_prime_ftprolog(uint8_t *relay, uint32_t offset);
void k32_prime_ftprolog(uint8_t *relay, uint32_t offset) { k32_write_ftprolog(relay, k32_get32(relay + offset)); }
void k32_prime_qtthunk(uint8_t *relay, uint32_t offset);
void k32_prime_qtthunk(uint8_t *relay, uint32_t offset) { k32_write_qtthunk(relay, k32_get32(relay + offset)); }
unsigned int W32API ThunkConnect32(void *data, const char *thunk16, const char *module16, const char *module32,
                                   HANDLE module, DWORD reason) {
  uint8_t *magic = data;
  if (!magic || magic[2] != '0' || magic[3] != '1' ||
      !((magic[0] == 'S' && magic[1] == 'L') || (magic[0] == 'L' && magic[1] == 'S'))) {
    SetLastError(K32_ERROR_INVALID_PARAMETER);
    return 0;
  }
  if (!k32_thunk_provider || !k32_thunk_provider->connect) {
    SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED); /* no Win16 runtime here */
    return 0;
  }
  unsigned int connected = k32_thunk_provider->connect(data, thunk16, module16, module32, module, reason);
  if (connected && magic[0] == 'L' && reason == 1) {
    /* ThunkDataLS32: targetTable 08h (set by the provider), offsetQTThunk
     * 1Ch, offsetFTProlog 20h, both relative to the record. */
    uint32_t table = k32_get32(magic + 8);
    k32_write_qtthunk(magic + k32_get32(magic + 0x1c), table);
    k32_write_ftprolog(magic + k32_get32(magic + 0x20), table);
  }
  return connected;
}
/* The register frame QT_Thunk/FT_Thunk build on the 32-bit stack before
 * calling k32_thunk_dispatch; the argument block follows the return
 * address (the caller's ESP before its CALL). */
struct k32_thunk_frame {
  uint32_t eax, ebx, ecx, edx, esi, edi, ebp, kind, ret;
};
uint32_t k32_thunk_dispatch(struct k32_thunk_frame *f);
/* fx-followups1: Common32ThkLS and OT_32ThkLSF (Wine 10.0
 * dlls/krnl386.exe16/thunk.c __regs_Common32ThkLS and __regs_OT_32ThkLSF,
 * which clean the caller's frame from the 16-bit EBX and ESP).
 * Common32ThkLS (kind 2): EAX the SEGPTR of the common 16-bit entry, CX the
 * target number * 4 (moved to DI), EDX.HI the number of argument DWORDs. The
 * 16-bit stub sees a stack of {8-byte return address for its 0x66 lret, 32
 * bytes of scratch, the arguments}, returns EAX and the number of bytes the
 * caller's frame loses in BL. Wine copies 32 bytes of whatever lies below
 * the caller's ESP as the scratch; the same bytes of zeros here (the contents
 * are never read: "just garbage ... in order to reserve the space"). The
 * block is a local copy: the stub may write the scratch and the arguments.
 * Wine's hack for USER32's CallbackGlueLS: EDX equal to the return address
 * (the glue passes its own address) means 6 DWORDs.
 * OT_32ThkLSF (kind 3): EDX the SEGPTR of the 16-bit relay, the first word
 * after the return address the number of argument words; 2 * words + 2 bytes
 * are copied to the 16-bit stack and back (some SYSTHUNK.DLL relays read the
 * caller's own arguments), EAX and EDX come back and ESP loses what the
 * relay popped. Failure (no Win16 runtime, block over the host's limit, a
 * target the host refuses): EAX = EDX = 0, no bytes removed, as QT_Thunk. */
#define K32_COMMON_SCRATCH 32u
#define K32_COMMON_MAX 512u
uint32_t k32_thunk_dispatch(struct k32_thunk_frame *f) {
  uint32_t esp = (uint32_t)(uintptr_t)(f + 1);
  struct ciuki_win16_call call = {.args = esp, .eax = f->eax, .ebx = f->ebx, .ecx = f->ecx,
                                  .edx = f->edx, .esi = f->esi, .edi = f->edi};
  uint8_t block[K32_COMMON_MAX];
  if (f->kind == 2) {
    uint32_t argsize = (f->edx >> 16) * 4;
    if (f->edx == f->ret) argsize = 6 * 4;
    if (argsize > K32_COMMON_MAX - K32_COMMON_SCRATCH) {
      f->eax = f->edx = 0;
      return 0;
    }
    for (unsigned n = 0; n < K32_COMMON_SCRATCH; n++) block[n] = 0;
    for (uint32_t n = 0; n < argsize; n++) block[K32_COMMON_SCRATCH + n] = ((const uint8_t *)(uintptr_t)esp)[n];
    call.target = f->eax;
    call.args = (uint32_t)(uintptr_t)block;
    call.bytes = argsize + K32_COMMON_SCRATCH;
    call.edi = f->ecx & 0xffffu;
    call.flags = CIUKI_WIN16_CALL_LONG_RETURN;
    if (!k32_thunk_provider || !k32_thunk_provider->call16 || k32_thunk_provider->call16(&call)) {
      f->eax = f->edx = 0;
      return 0;
    }
    f->eax = call.eax;
    return call.ebx & 0xffu; /* LOBYTE(context16.Ebx) */
  }
  if (f->kind == 3) {
    uint32_t words = (uint32_t)((const uint8_t *)(uintptr_t)esp)[0] | (uint32_t)((const uint8_t *)(uintptr_t)esp)[1] << 8;
    call.target = f->edx;
    call.bytes = 2 * words + 2;
    call.copy_back = 1;
    if (!k32_thunk_provider || !k32_thunk_provider->call16 || k32_thunk_provider->call16(&call) ||
        call.popped > call.bytes) {
      f->eax = f->edx = 0;
      return 0;
    }
    f->eax = call.eax;
    f->edx = call.edx;
    return call.popped;
  }
  if (!f->kind) {
    /* QT_Thunk: target in EDX; Wine copies the whole EBP-ESP range,
     * at most 64 bytes ("32 WORDs"). */
    call.target = f->edx;
    call.bytes = f->ebp > esp ? f->ebp - esp : 0;
    if (call.bytes > 64) call.bytes = 64;
  } else {
    /* FT_Thunk: target saved by FT_Prolog at EBP-52, conversion map at
     * EBP-20, arguments between ESP and the 64-byte buffer (EBP-64). */
    const uint8_t *frame = (const uint8_t *)(uintptr_t)f->ebp;
    call.target = k32_get32(frame - 52);
    call.map = k32_get32(frame - 20);
    call.bytes = f->ebp >= esp + 64 ? f->ebp - esp - 64 : 0;
    if (call.bytes > 128) call.bytes = 128;
    call.copy_back = 1;
  }
  if (!k32_thunk_provider || !k32_thunk_provider->call16 || k32_thunk_provider->call16(&call) ||
      call.popped > call.bytes) {
    f->eax = f->edx = 0;
    return 0;
  }
  f->eax = call.eax;
  f->ecx = call.ecx;
  f->edx = call.edx;
  return call.popped;
}
uint32_t W32API MapLS(void *pointer) {
  uint32_t linear = (uint32_t)(uintptr_t)pointer;
  if (!(linear >> 16)) return linear & 0xffffu;
  return k32_thunk_provider && k32_thunk_provider->map_ls ? k32_thunk_provider->map_ls(linear) : 0;
}
void W32API UnMapLS(uint32_t segptr) {
  if ((segptr >> 16) && k32_thunk_provider && k32_thunk_provider->unmap_ls) k32_thunk_provider->unmap_ls(segptr);
}
void *W32API MapSL(uint32_t segptr) {
  if (!(segptr >> 16)) return (void *)(uintptr_t)segptr;
  return k32_thunk_provider && k32_thunk_provider->map_sl ? (void *)(uintptr_t)k32_thunk_provider->map_sl(segptr) : 0;
}
/* Wine: MapSLFix is MapSL; UnMapSLFixArray keeps EAX (assembly below).
 * Win16 selectors of this host never move while referenced. */
void *W32API MapSLFix(uint32_t segptr) { return MapSL(segptr); }
BOOL W32API UTRegister(HANDLE module, const char *dll16, const char *init, const char *proc, void **thunk32,
                       void *callback, void *buffer) {
  (void)module; (void)dll16; (void)init; (void)proc; (void)callback; (void)buffer;
  if (thunk32) *thunk32 = 0;
  SetLastError(K32_ERROR_CALL_NOT_IMPLEMENTED);
  return 0;
}
void W32API UTUnRegister(HANDLE module) { (void)module; }
#if defined(__i386__) && !defined(W32_HOST_MODEL)
#if defined(_WIN32)
#define K32_S(name, bytes) "_" #name "@" #bytes
#define K32_C(name) "_" #name
#else
#define K32_S(name, bytes) #name
#define K32_C(name) #name
#endif
#define K32_GLOBAL(name, bytes) ".globl " K32_S(name, bytes) "\n" K32_S(name, bytes) ":\n"
#define K32_FT_EXIT(n) K32_GLOBAL(FT_Exit##n, 0) \
  "movl %ebx,%eax\nmovl -4(%ebp),%ebx\nmovl -8(%ebp),%esi\nmovl -12(%ebp),%edi\nleave\nret $" #n "\n"
#define K32_SMAPLS_EBP(n) K32_GLOBAL(SMapLS_IP_EBP_##n, 0) \
  "movl " #n "(%ebp),%eax\ncall " K32_S(SMapLS, 0) "\nmovl %edx," #n "(%ebp)\nret\n"
#define K32_SUNMAPLS_EBP(n) K32_GLOBAL(SUnMapLS_IP_EBP_##n, 0) \
  "pushl %eax\npushl " #n "(%ebp)\ncall " K32_S(UnMapLS, 4) "\nmovl $0," #n "(%ebp)\npopl %eax\nret\n"
__asm__(".text\n"
        K32_GLOBAL(K32Thk1632Prolog, 0) "ret\n"
        K32_GLOBAL(K32Thk1632Epilog, 0) "ret\n"
        /* QT_Thunk/FT_Thunk: frame {eax..ebp, kind, return} below the
         * arguments; the dispatcher returns the bytes the 16-bit target
         * popped, which are removed from the caller's stack; EAX, ECX and
         * EDX come from the target, EBX, ESI, EDI and EBP are preserved. */
        K32_GLOBAL(QT_Thunk, 0) "pushl $0\njmp 9f\n"
        K32_GLOBAL(FT_Thunk, 0) "pushl $1\njmp 9f\n"
        /* Common32ThkLS (kind 2) and OT_32ThkLSF (kind 3): the same frame;
         * the dispatcher returns the bytes removed from the caller's stack
         * (BL of the 16-bit stub; the bytes the relay popped). */
        K32_GLOBAL(Common32ThkLS, 0) "pushl $2\njmp 9f\n"
        K32_GLOBAL(OT_32ThkLSF, 0) "pushl $3\n"
        "9:\n"
        "pushl %ebp\npushl %edi\npushl %esi\npushl %edx\npushl %ecx\npushl %ebx\npushl %eax\n"
        "movl %esp,%eax\ncld\npushl %eax\ncall " K32_C(k32_thunk_dispatch) "\naddl $4,%esp\n"
        "movl 32(%esp),%ecx\nmovl %ecx,32(%esp,%eax)\nleal 32(%esp,%eax),%ecx\nmovl %ecx,28(%esp)\n"
        "popl %eax\npopl %ebx\npopl %ecx\npopl %edx\npopl %esi\npopl %edi\npopl %ebp\npopl %esp\nret\n"
        /* FT_Prolog (Wine __regs_FT_Prolog): push EBP, EBP = ESP, a zeroed
         * 64-byte buffer below it holding EBX, ESI, EDI, ECX (flags) at
         * EBP-4..-16, the conversion map at EBP-20 (0), EAX at EBP-48 and
         * EDX (16:16 target) at EBP-52; returns with ESP = EBP-64. */
        K32_GLOBAL(FT_Prolog, 0)
        "xchgl %ebp,(%esp)\nmovl %ebp,-68(%esp)\nmovl %esp,%ebp\nsubl $68,%esp\n"
        "movl %ebx,-4(%ebp)\nmovl %esi,-8(%ebp)\nmovl %edi,-12(%ebp)\nmovl %ecx,-16(%ebp)\n"
        "movl $0,-20(%ebp)\nmovl $0,-24(%ebp)\nmovl $0,-28(%ebp)\nmovl $0,-32(%ebp)\nmovl $0,-36(%ebp)\n"
        "movl $0,-40(%ebp)\nmovl $0,-44(%ebp)\nmovl %eax,-48(%ebp)\nmovl %edx,-52(%ebp)\n"
        "movl $0,-56(%ebp)\nmovl $0,-60(%ebp)\nmovl $0,-64(%ebp)\nret\n"
        K32_FT_EXIT(0) K32_FT_EXIT(4) K32_FT_EXIT(8) K32_FT_EXIT(12) K32_FT_EXIT(16) K32_FT_EXIT(20)
        K32_FT_EXIT(24) K32_FT_EXIT(28) K32_FT_EXIT(32) K32_FT_EXIT(36) K32_FT_EXIT(40) K32_FT_EXIT(44)
        K32_FT_EXIT(48) K32_FT_EXIT(52) K32_FT_EXIT(56)
        /* SMapLS: EAX = flat pointer -> EDX = 16:16 alias (0 below 64 KiB). */
        K32_GLOBAL(SMapLS, 0)
        "xorl %edx,%edx\ntestl $0xffff0000,%eax\njz 1f\npushl %eax\ncall " K32_S(MapLS, 4) "\nmovl %eax,%edx\n1:\nret\n"
        K32_GLOBAL(SUnMapLS, 0) "pushl %eax\npushl %eax\ncall " K32_S(UnMapLS, 4) "\npopl %eax\nret\n"
        K32_SMAPLS_EBP(8) K32_SMAPLS_EBP(12) K32_SMAPLS_EBP(16) K32_SMAPLS_EBP(20) K32_SMAPLS_EBP(24)
        K32_SMAPLS_EBP(28) K32_SMAPLS_EBP(32) K32_SMAPLS_EBP(36) K32_SMAPLS_EBP(40)
        K32_SUNMAPLS_EBP(8) K32_SUNMAPLS_EBP(12) K32_SUNMAPLS_EBP(16) K32_SUNMAPLS_EBP(20) K32_SUNMAPLS_EBP(24)
        K32_SUNMAPLS_EBP(28) K32_SUNMAPLS_EBP(32) K32_SUNMAPLS_EBP(36) K32_SUNMAPLS_EBP(40)
        K32_GLOBAL(UnMapSLFixArray, 8) "ret $8\n"
        /* FT_PrologPrime is jumped to with [esp] = table-pointer offset and
         * [esp+4] = relay code (both removed); ECX and EAX pass through to
         * FT_Prolog. QT_ThunkPrime: EDX offset, EAX relay, (EBP-4) target. */
        K32_GLOBAL(FT_PrologPrime, 0)
        "pushl %eax\npushl %ecx\npushl 8(%esp)\npushl 16(%esp)\ncall " K32_C(k32_prime_ftprolog) "\naddl $8,%esp\n"
        "popl %ecx\npopl %eax\nmovl 4(%esp),%edx\naddl $8,%esp\njmp *%edx\n"
        K32_GLOBAL(QT_ThunkPrime, 0)
        "pushl %eax\npushl %edx\npushl %eax\ncall " K32_C(k32_prime_qtthunk) "\naddl $8,%esp\npopl %eax\njmp *%eax\n");
#endif
