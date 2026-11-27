/* SPDX-License-Identifier: MIT
 * fx-gpuplat round 4: a Win32 console program that loads the PE profile's
 * module (ciukigl-softpipe.dll) by name, as opengl32 does (lead decision
 * D1), resolves the cm_* boundary with GetProcAddress, draws one frame with
 * the software family into process memory and checks the pixels. Built by
 * tests/host/test_gallium_profiles.py and run under the host's Wine (Wine's
 * msvcrt.dll and kernel32.dll stand for CiukiOS's, which are Wine-derived);
 * no C runtime: kernel32 only. Output: one line per check, exit code 0.
 * fx-i915 round 7: CIUKIGL_DLL names the module (default the softpipe one);
 * a hardware family's module (ciukigl-i915.dll: softpipe + i915 +
 * libdrm_intel) carries softpipe too, so the same frame runs through it. */
#include <stdint.h>
#include "ciuki_mesa.h"
#ifndef CIUKIGL_DLL
#define CIUKIGL_DLL "ciukigl-softpipe.dll"
#endif

typedef void *HANDLE;
typedef unsigned long DWORD;
__declspec(dllimport) void *__stdcall LoadLibraryA(const char *);
__declspec(dllimport) void *__stdcall GetProcAddress(void *, const char *);
__declspec(dllimport) int __stdcall FreeLibrary(void *);
__declspec(dllimport) HANDLE __stdcall GetStdHandle(DWORD);
__declspec(dllimport) int __stdcall WriteFile(HANDLE, const void *, DWORD, DWORD *, void *);
__declspec(dllimport) void __stdcall ExitProcess(unsigned) __attribute__((noreturn));
/* msvcrt.dll's heap walk: the bytes of live C-runtime blocks (the module's
 * malloc/calloc/realloc; this program allocates nothing itself). */
static void say(const char *s);
struct heapinfo { int *entry; unsigned size; int used; };
__declspec(dllimport) int __cdecl _heapwalk(struct heapinfo *);
static uint32_t heap_bytes(uint32_t *blocks) {
    struct heapinfo h = {0, 0, 0};
    uint32_t bytes = 0, n = 0;
    while (_heapwalk(&h) == -2 /* _HEAPOK */)
        if (h.used == 1 /* _USEDENTRY */) { bytes += h.size; n++; }
    *blocks = n;
    return bytes;
}
static void number(const char *label, uint32_t v) {
    char line[64], digits[12];
    unsigned at = 0, count = 0;
    while (*label) line[at++] = *label++;
    do { digits[count++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (count) line[at++] = digits[--count];
    line[at++] = '\n';
    line[at] = 0;
    say(line);
}

int _fltused = 0x9875; /* the MSVC ABI marker for floating-point use (no CRT here) */
/* No CRT: the compiler's own calls for block zeroing (struct cm_display = {0}
 * grew past clang's inline threshold with fx-legacydrm round 5's ages hook
 * and page_flip; gpuplat round 6 merge). */
void *memset(void *d, int c, size_t n);
void *memset(void *d, int c, size_t n)
{
    volatile unsigned char *p = d;
    while (n--) *p++ = (unsigned char)c;
    return d;
}
#define W 64u
#define H 48u
static uint32_t pixels[W * H];

static void say(const char *s) {
    DWORD n = 0, written;
    while (s[n]) n++;
    WriteFile(GetStdHandle((DWORD)-11), s, n, &written, 0);
}
static void hex(const char *label, uint32_t v) {
    char line[64];
    unsigned at = 0;
    while (*label) line[at++] = *label++;
    for (int i = 7; i >= 0; i--) line[at++] = "0123456789abcdef"[(v >> (i * 4)) & 15];
    line[at++] = '\n';
    line[at] = 0;
    say(line);
}
static void fail(const char *why, unsigned code) {
    say("FAIL ");
    say(why);
    say("\n");
    ExitProcess(code);
}

void __stdcall entry(void) {
    uint32_t blocks;
    number("HEAP before-load bytes=", heap_bytes(&blocks));
    void *module = LoadLibraryA(CIUKIGL_DLL);
    if (!module) fail("LoadLibraryA", 1);
    void (*initialize)(void) = (void (*)(void))GetProcAddress(module, "cm_platform_initialize");
    struct cm_context *(*create)(const struct cm_display *, struct cm_context *) =
        (struct cm_context *(*)(const struct cm_display *, struct cm_context *))GetProcAddress(module, "cm_create");
    int (*make_current)(struct cm_context *) = (int (*)(struct cm_context *))GetProcAddress(module, "cm_make_current");
    void *(*get_proc)(const char *) = (void *(*)(const char *))GetProcAddress(module, "cm_get_proc");
    int (*swap)(struct cm_context *) = (int (*)(struct cm_context *))GetProcAddress(module, "cm_swap");
    void (*destroy)(struct cm_context *) = (void (*)(struct cm_context *))GetProcAddress(module, "cm_destroy");
    if (!initialize || !create || !make_current || !get_proc || !swap || !destroy) fail("GetProcAddress", 2);
    say("PASS module loaded, boundary resolved by name\n");
    number("HEAP after-load bytes=", heap_bytes(&blocks));
    initialize();
    number("HEAP after-initialize bytes=", heap_bytes(&blocks));
    struct cm_display d = {0};
    d.driver = 0x8001u; /* CG_FAMILY_SOFTPIPE */
    d.width = W;
    d.height = H;
    d.color_bits = 32;
    d.depth_bits = 24;
    d.double_buffer = 1;
    d.color_pitch = W * 4u;
    d.framebuffer = (unsigned char *)pixels;
    d.framebuffer_bytes = sizeof(pixels);
    struct cm_context *c = create(&d, 0);
    if (!c || !make_current(c)) fail("cm_create", 3);
    say("PASS softpipe context created\n");
    number("HEAP after-context bytes=", heap_bytes(&blocks));
    void (*clear_color)(float, float, float, float) = (void (*)(float, float, float, float))get_proc("glClearColor");
    void (*clear)(unsigned) = (void (*)(unsigned))get_proc("glClear");
    void (*color)(float, float, float) = (void (*)(float, float, float))get_proc("glColor3f");
    void (*begin)(unsigned) = (void (*)(unsigned))get_proc("glBegin");
    void (*vertex)(float, float) = (void (*)(float, float))get_proc("glVertex2f");
    void (*end)(void) = (void (*)(void))get_proc("glEnd");
    const unsigned char *(*get_string)(unsigned) = (const unsigned char *(*)(unsigned))get_proc("glGetString");
    if (!clear_color || !clear || !color || !begin || !vertex || !end || !get_string) fail("cm_get_proc", 4);
    const unsigned char *renderer = get_string(0x1F01 /* GL_RENDERER */), *version = get_string(0x1F02);
    if (!renderer || !version) fail("glGetString", 5);
    say("PASS GL_RENDERER ");
    say((const char *)renderer);
    say(" GL_VERSION ");
    say((const char *)version);
    say("\n");
    clear_color(0.0f, 0.0f, 1.0f, 1.0f);
    clear(0x4000u);
    color(1.0f, 0.0f, 0.0f);
    begin(4 /* GL_TRIANGLES */);
    vertex(-1.0f, -1.0f);
    vertex(1.0f, -1.0f);
    vertex(-1.0f, 1.0f);
    end();
    if (swap(c)) fail("cm_swap", 6);
    uint32_t inside = pixels[(H - 4) * W + 4], outside = pixels[4 * W + (W - 4)];
    hex("PIXEL inside=", inside);
    hex("PIXEL outside=", outside);
    if ((inside & 0xffffffu) != 0xff0000u) fail("triangle pixel (expected XRGB red)", 7);
    if ((outside & 0xffffffu) != 0x0000ffu) fail("clear pixel (expected XRGB blue)", 8);
    say("PASS softpipe frame: red triangle over blue clear\n");
    number("HEAP after-frame bytes=", heap_bytes(&blocks));
    number("HEAP after-frame blocks=", blocks);
    destroy(c);
    number("HEAP after-destroy bytes=", heap_bytes(&blocks));
    if (!FreeLibrary(module)) fail("FreeLibrary", 9);
    say("PASS module unloaded (DLL_PROCESS_DETACH ran the atexit list)\n");
    ExitProcess(0);
}
