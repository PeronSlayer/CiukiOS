/* SPDX-License-Identifier: MIT
 * fx-glcost (directive item 3): host nanoseconds of one Wine debug message
 * through ntdll's debug boundary (sdk/win32/ntdll/wine_debug.c), as a Wine
 * DLL issues it. The sequence is Wine 10.0 include/wine/debug.h's (the same
 * in Wine 9.0): __WINE_DPRINTF tests (dbch)->flags & (1 << class) inline and
 * only then evaluates the arguments and calls wine_dbg_log, which calls
 * __wine_dbg_header and, unless it answers -1, formats the text with
 * vsnprintf into a 1 KiB buffer and hands it to __wine_dbg_output
 * (wine_dbg_vlog, wine_dbg_vprintf). A debugstr-style argument is formatted
 * with wine_dbg_sprintf (vsnprintf into 200 bytes, __wine_dbg_strdup).
 * Built once against the boundary of this tree and once against an earlier
 * one (wine_debug_bench.py --before); not a gate. */
#include <w32/ntdll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
_Thread_local struct w32_teb *w32_model_teb;
uint32_t w32_strlen(const char *s) { return (uint32_t)strlen(s); }
static unsigned long diag_records;
void w32_diag(const char *event, const char *module, const char *detail) {
    (void)event; (void)module; (void)detail;
    diag_records++;
}
struct channel { unsigned char flags; char name[15]; };
extern unsigned char __wine_dbg_get_channel_flags(struct channel *);
extern int __wine_dbg_header(int, struct channel *, const char *);
extern int __wine_dbg_output(const char *);
extern const char *__wine_dbg_strdup(const char *);
enum { FIXME, ERR, WARN, TRACE };
__attribute__((noinline)) static int wine_dbg_log(int cls, struct channel *channel, const char *function,
                                                  const char *format, ...) {
    va_list args;
    int ret;
    if (*format == '\1') {
        format++;
        function = NULL;
    }
    if ((ret = __wine_dbg_header(cls, channel, function)) != -1) {
        char buffer[1024];
        va_start(args, format);
        vsnprintf(buffer, sizeof(buffer), format, args);
        va_end(args);
        ret += __wine_dbg_output(buffer);
    }
    return ret;
}
__attribute__((noinline)) static const char *wine_dbg_sprintf(const char *format, ...) {
    char buffer[200];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    return __wine_dbg_strdup(buffer);
}
#define DPRINTF(cls, ch, ...)                                                                                     \
    do {                                                                                                          \
        if ((ch)->flags & (1 << (cls)))                                                                           \
            wine_dbg_log(cls, ch, __func__, __VA_ARGS__);                                                         \
    } while (0)
/* Static channels as WINE_DEFAULT_DEBUG_CHANNEL declares them. */
static struct channel d3d_perf = {0xff, "d3d_perf"}, d3d8 = {0xff, "d3d8"}, d3d = {0xff, "d3d"},
                      quartz = {0xff, "quartz"};
struct box { unsigned left, top, right, bottom; };
static const char *debug_box(const struct box *b) {
    return wine_dbg_sprintf("(%u, %u, %u)-(%u, %u, %u)", b->left, b->top, 0u, b->right, b->bottom, 1u);
}
static volatile unsigned sink;
/* WineD3D's context_gl.c draw fallback, once per draw. */
__attribute__((noinline)) static void wined3d_context_gl_draw_shader(void) {
    DPRINTF(WARN, &d3d_perf, "Drawing using immediate mode.\n");
}
/* A d3d8 entry point's WARN with pointer and integer arguments. */
__attribute__((noinline)) static void d3d8_device_SetVertexShaderConstant(unsigned start, const void *data, unsigned n) {
    DPRINTF(WARN, &d3d8, "iface %p, start_register %u, data %p, count %u.\n", (void *)&sink, start, data, n);
}
/* A d3d-channel WARN outside adapter creation with a debugstr argument. */
__attribute__((noinline)) static void wined3d_texture_upload_data(const struct box *b, unsigned flags) {
    DPRINTF(WARN, &d3d, "Invalid box %s, flags %#x.\n", debug_box(b), flags);
}
/* An enabled class: FIXME (on in upstream and CiukiOS). */
__attribute__((noinline)) static void media_seeking_SetRate(double rate) {
    DPRINTF(FIXME, &quartz, "rate %.16e, semi-stub.\n", rate);
}
static uint64_t now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}
static double measure(int which, unsigned n) {
    struct box b = {0, 0, 64, 64};
    double best = 1e30;
    for (unsigned round = 0; round < 5; round++) {
        uint64_t start = now_ns();
        for (unsigned i = 0; i < n; i++) {
            switch (which) {
            case 0: wined3d_context_gl_draw_shader(); break;
            case 1: d3d8_device_SetVertexShaderConstant(i & 255, &b, 4); break;
            case 2: wined3d_texture_upload_data(&b, i & 7); break;
            default: media_seeking_SetRate(1.0 + (i & 3)); break;
            }
        }
        double ns = (double)(now_ns() - start) / n;
        if (ns < best)
            best = ns;
    }
    return best;
}
int main(int argc, char **argv) {
    static struct w32_teb teb;
    w32_model_teb = &teb;
    unsigned n = argc > 1 ? (unsigned)atoi(argv[1]) : 200000;
    if (!n || n > 10000000)
        n = 200000;
    static const char *const names[] = {"warn_d3d_perf_no_args", "warn_d3d8_four_args", "warn_d3d_debugstr",
                                        "fixme_quartz_float"};
    for (int which = 0; which < 4; which++)
        printf("WINE_DEBUG_BENCH message=%s host_ns=%.1f\n", names[which], measure(which, n));
    printf("WINE_DEBUG_BENCH flags d3d_perf=%u d3d8=%u d3d=%u quartz=%u diag_records=%lu\n", d3d_perf.flags, d3d8.flags,
           d3d.flags, quartz.flags, diag_records);
    return 0;
}
