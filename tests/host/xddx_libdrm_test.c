/* Shared runtime and original libdrm-intel caller, no host personality.
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdint.h>
#include <setjmp.h>
#include "xddx_libdrm.h"
#include "../../src/kernel/drivers/video/intelddx/bufmgr.h"

static struct xddx owner;
static unsigned live, ordinal, fail_at;
static jmp_buf failed;
static unsigned char *stream_data;
static size_t stream_size, stream_capacity, short_write;
static unsigned flushes, closes;
static int write_error, close_error, flush_error;
static char logged[2048];
static void *allocate(void *ctx, size_t size)
{
    assert(ctx == &owner);
    if (++ordinal == fail_at) return NULL;
    void *p = calloc(1, size); if (p) live++; return p;
}
static void release(void *ctx, void *p, size_t size)
{ (void)size; assert(ctx == &owner && live); live--; free(p); }
static uint64_t now(void *ctx) { assert(ctx == &owner); return 1234567890123ull; }
static void __attribute__((noreturn)) fatal(void *ctx, int error)
{ assert(ctx == &owner && error == -5); longjmp(failed, 1); }
static int open_stream(void *ctx, const char *path, const char *mode, void **handle)
{ assert(ctx == &owner && path && *path && mode && *mode); *handle = &stream_size; stream_size = 0; return 0; }
static long write_stream(void *ctx, void *handle, const void *data, size_t size)
{
    assert(ctx == &owner && handle == &stream_size);
    if (write_error) return write_error;
    if (short_write && size > short_write) size = short_write;
    if (stream_size + size > stream_capacity) {
        stream_capacity = (stream_size + size) * 2;
        stream_data = realloc(stream_data, stream_capacity); assert(stream_data);
    }
    memcpy(stream_data + stream_size, data, size); stream_size += size; return (long)size;
}
static int close_stream(void *ctx, void *handle)
{ assert(ctx == &owner && handle == &stream_size); closes++; return close_error; }
static int flush_stream(void *ctx, void *handle)
{ assert(ctx == &owner && handle == &stream_size); flushes++; return flush_error; }
static void log_message(void *ctx, const char *format, va_list args)
{ assert(ctx == &owner); vsnprintf(logged, sizeof(logged), format, args); }
static const char *environment(void *ctx, const char *name)
{ assert(ctx == &owner); return !strcmp(name, "INTEL_DEVID_OVERRIDE") ? "0x2582" : NULL; }
static const struct xddx_drm_ops drm = { .fatal = fatal };
static const struct xddx_services services = {
    .ctx = &owner, .alloc = allocate, .free = release, .now_us = now,
    .drm = &drm, .drm_ctx = &owner, .log = log_message, .environment = environment,
    .stream_open = open_stream, .stream_write = write_stream, .stream_flush = flush_stream,
    .file_close = close_stream
};
static uint64_t bits(double d) { uint64_t b; memcpy(&b, &d, 8); return b; }
static int format(char *out, size_t size, const char *fmt, ...)
{ va_list a; va_start(a, fmt); int n = xddx_vsnprintf(out, size, fmt, a); va_end(a); return n; }
static void numbers(void)
{
    char a[2048], b[2048], fmt[32];
    uint64_t random = 0x346541ab13407ull;
    for (unsigned i = 0; i < 3000; i++) {
        random ^= random << 13; random ^= random >> 7; random ^= random << 17;
        double d; memcpy(&d, &random, 8);
        if (!isfinite(d)) continue;
        unsigned precision = i % 19;
        snprintf(fmt, sizeof(fmt), "%%.%uf", precision);
        int n = snprintf(a, sizeof(a), fmt, d);
        int got = xddx_format_fixed(b, sizeof(b), d, precision);
        if (got != n || strcmp(a, b)) { fprintf(stderr, "%a %s: %s != %s (%d %d)\n", d, fmt, a, b, n, got); abort(); }
        char *end_a, *end_b;
        double ref = strtod(a, &end_a), value = xddx_strtod(a, &end_b);
        assert(bits(ref) == bits(value) && end_a - a == end_b - a);
    }
    const char *cases[] = { "0x2582", "  -0x1.23p-3tail", "2.5e-324", "4.9406564584124654e-324",
        "1.7976931348623157e308", "1e309", "1e-9999", "-0", "NaN(123)", "-Infinity!", ".5e+4", "word", "0x.1p2" };
    for (unsigned i = 0; i < sizeof(cases)/sizeof(*cases); i++) {
        char *x, *y; double ref = strtod(cases[i], &x), got = xddx_strtod(cases[i], &y);
        assert((isnan(ref) && isnan(got)) || bits(ref) == bits(got)); assert(x == y);
    }
    assert(format(a, sizeof(a), "%08.2f %.0f %.0f %.1f", -1.25, 2.5, 3.5, -0.0) > 0);
    assert(!strcmp(a, "-0001.25 2 4 -0.0"));
    assert(format(a, sizeof(a), "%.500f", -1.25) == snprintf(b, sizeof(b), "%.500f", -1.25));
    assert(!strcmp(a, b));
    assert(xddx_format_fixed(a, 4, 1.25, 6) == 8 && !strcmp(a, "1.2"));
    unsigned baseline = live, start = ordinal;
    assert(xddx_format_fixed(a, sizeof(a), 0.123456789, 35) > 0);
    unsigned count = ordinal - start;
    for (unsigned i = 1; i <= count; i++) {
        fail_at = ordinal + i;
        assert(xddx_format_fixed(a, sizeof(a), 0.123456789, 35) == -12);
        assert(live == baseline); fail_at = 0;
    }
    start = ordinal; (void)xddx_strtod("1.23456789012345678901234567890123456789e-207", NULL);
    count = ordinal - start;
    for (unsigned i = 1; i <= count; i++) {
        fail_at = ordinal + i; *xddx_errno_location() = 0;
        assert(xddx_strtod("1.23456789012345678901234567890123456789e-207", NULL) == 0);
        assert(*xddx_errno_location() == 12 && live == baseline); fail_at = 0;
    }
    assert(!strcmp(xddx_libdrm_getenv("INTEL_DEVID_OVERRIDE"), "0x2582"));
    struct timespec t; assert(!xddx_libdrm_clock_gettime(CLOCK_MONOTONIC, &t));
    assert(t.tv_sec == 1234567 && t.tv_nsec == 890123000);
    puts("PASS Newlib strtod/dtoa: 3000 finite doubles, hex/decimal/subnormal/special/end pointers, nearest-even/fixed formatting, every allocation failure and cleanup");
}
static void streams(void)
{
    struct xddx_file *f = xddx_fopen("intel.aub", "w+"); assert(f);
    short_write = 3;
    uint32_t words[] = { 0xdecafbad, 0x12345678, 0 };
    assert(xddx_fwrite(words, sizeof(words[0]), 3, f) == 3 && stream_size == sizeof(words));
    assert(!memcmp(stream_data, words, sizeof(words)));
    write_error = -28; assert(!xddx_fwrite(words, 1, sizeof(words), f)); write_error = 0;
    assert(xddx_fprintf(f, " %.2f", 1.25) == 5 && !memcmp(stream_data + sizeof(words), " 1.25", 5));
    assert(!xddx_fflush(NULL) && flushes == 1);
    flush_error = -5; assert(xddx_fclose(f) == -1 && closes == 1); flush_error = 0;
    assert(xddx_fclose(f) == -1 && closes == 1);
    assert(xddx_fprintf(XDDX_STDERR, "%.2f %08x", -1.25, 0xbeef) == 14);
    assert(!strcmp(logged, "-1.25 0000beef"));
    f = xddx_fopen("decode", "wb"); assert(f);
    struct drm_intel_decode *decoder = drm_intel_decode_context_alloc(0x2582); assert(decoder);
    uint32_t batch[] = { 0, 0x0au << 23 };
    drm_intel_decode_set_output_file(decoder, f);
    drm_intel_decode_set_batch_pointer(decoder, batch, 0, 2);
    unsigned baseline = live;
    fail_at = ordinal + 1; *xddx_errno_location() = 0;
    drm_intel_decode(decoder);
    assert(*xddx_errno_location() == 12 && live == baseline && !stream_size);
    fail_at = 0;
    drm_intel_decode(decoder);
    assert(stream_size && memmem(stream_data, stream_size, "MI_BATCH_BUFFER_END", 19));
    drm_intel_decode_context_free(decoder); assert(!xddx_fclose(f));
    puts("PASS native streams: short/error writes, fixed diagnostics, consuming close/flush failure, original Intel decoder output");
}
static unsigned fence(void *ctx) { (void)ctx; return 1; }
static void wait_fence(unsigned n, void *ctx) { (void)ctx; assert(n == 1); }
static void fake_manager(void)
{
    unsigned char aperture[8192] = {0}; unsigned dispatch = 1;
    unsigned baseline = live;
    for (unsigned i = 1; i <= 3; i++) {
        fail_at = ordinal + i;
        assert(!drm_intel_bufmgr_fake_init(32, 0, aperture, sizeof(aperture), &dispatch));
        fail_at = 0; assert(live == baseline);
    }
    drm_intel_bufmgr *m = drm_intel_bufmgr_fake_init(32, 0, aperture, sizeof(aperture), &dispatch); assert(m);
    drm_intel_bufmgr_fake_set_fence_callback(m, fence, wait_fence, NULL);
    drm_intel_bo *bo = drm_intel_bo_alloc(m, "test", 4096, 4096); assert(bo);
    assert(!drm_intel_bo_map(bo, 1)); memset(bo->virtual, 0x42, 4096);
    assert(!drm_intel_bo_unmap(bo));
    assert(!drm_intel_bo_map(bo, 0) && ((unsigned char *)bo->virtual)[4095] == 0x42);
    assert(!drm_intel_bo_unmap(bo));
    drm_intel_bo *target = drm_intel_bo_alloc(m, "relocation target", 4096, 4096); assert(target);
    baseline = live; fail_at = ordinal + 1;
    assert(drm_intel_bo_emit_reloc(bo, 0, target, 0, 2, 2) == -12 && live == baseline);
    fail_at = 0; assert(!drm_intel_bo_emit_reloc(bo, 0, target, 0, 2, 2));
    drm_intel_bo_unreference(bo); drm_intel_bo_unreference(target); drm_intel_bufmgr_destroy(m);
    xddx_mutex_t lock; assert(!xddx_mutex_init(&lock, NULL)); assert(!xddx_mutex_lock(&lock));
    if (!setjmp(failed)) { (void)xddx_mutex_lock(&lock); assert(0); }
    assert(owner.fault); owner.fault = NULL;
    assert(!xddx_mutex_unlock(&lock) && !xddx_mutex_destroy(&lock));
    unsigned char *old = xddx_libdrm_malloc(32); assert(old); memset(old, 0x63, 32);
    baseline = live; fail_at = ordinal + 1;
    if (!setjmp(failed)) { (void)xddx_libdrm_realloc(old, 64); assert(0); }
    fail_at = 0; assert(owner.fault && live == baseline);
    for (unsigned i = 0; i < 32; i++) assert(old[i] == 0x63);
    owner.fault = NULL; xddx_free(old);
    struct xddx_services incomplete = services;
    incomplete.now_us = NULL; owner.sv = &incomplete;
    assert(!drm_intel_bufmgr_fake_init(32, 0, aperture, sizeof(aperture), &dispatch));
    assert(!drm_intel_decode_context_alloc(0x2582)); owner.sv = &services;
    puts("PASS original fake BO manager: CPU/backing/refcount/free plus checked serialized mutex and contained recursive-lock failure");
}
int main(void)
{
    owner.sv = &services; xddx_current = &owner;
    numbers(); streams(); fake_manager();
    xddx_free_all(); assert(!live); xddx_current = NULL; free(stream_data);
    return 0;
}
