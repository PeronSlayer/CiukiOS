/* SPDX-License-Identifier: GPL-2.0-only
 * Host allocation/diagnostics for the complete original shader selftests.
 * No MMIO, IRQ, ring or device-ownership service is provided by this fixture.
 */
#include <ciuki_linuxdrm.h>
#include "chrome9_fragment.h"
#include "chrome9_vertex.h"

extern void *malloc(size_t);
extern void *realloc(void *, size_t);
extern void free(void *);
extern int puts(const char *);
extern int vprintf(const char *, va_list);

static unsigned long allocations;
static unsigned long fail_after = ULONG_MAX;

extern int chrome9_mesa_shader_bridge_test(void);

void *ldrm_kmalloc(size_t size, gfp_t flags)
{
    if (!fail_after || size == (size_t)-1)
        return NULL;
    if (fail_after != ULONG_MAX)
        --fail_after;
    void *ptr = malloc(size);
    if (ptr) {
        ++allocations;
        if (flags & __GFP_ZERO)
            memset(ptr, 0, size);
    }
    return ptr;
}

void *ldrm_krealloc(const void *ptr, size_t size, gfp_t flags)
{
    if (!ptr)
        return ldrm_kmalloc(size, flags);
    if (!fail_after || size == (size_t)-1)
        return NULL;
    if (fail_after != ULONG_MAX)
        --fail_after;
    return realloc((void *)ptr, size);
}

void ldrm_kfree(const void *ptr)
{
    if (ptr) {
        --allocations;
        free((void *)ptr);
    }
}

int ldrm_printk(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int ret = vprintf(fmt, ap);
    va_end(ap);
    return ret;
}

int chrome9_einval(const char *function, int line)
{
    (void)function;
    (void)line;
    return -EINVAL;
}

/* Model the engine's feature configuration for the pure compiler tests.
 * These callbacks provide no device, transport or runtime admission.
 */
u64 chrome9_engine_capabilities2(void)
{
    return DRM_CHROME9_CAP2_COLOR_TARGETS | DRM_CHROME9_CAP2_DEPTH_OUTPUT;
}

bool chrome9_texture_project_enabled(void)
{
    return true;
}

void *ldrm_memchr_inv(const void *start, int value, size_t bytes)
{
    const unsigned char *p = start;
    for (size_t i = 0; i < bytes; ++i)
        if (p[i] != (unsigned char)value)
            return (void *)(p + i);
    return NULL;
}

/* Copy compiler output across the two libraries' independent type worlds. */
int chrome9_test_compile_fragment(const void *instructions, unsigned count,
                                 unsigned constant_count, unsigned result[18])
{
    static const u32 constants[DRM_CHROME9_FRAGMENT_MAX_CONSTANTS * 4];
    struct chrome9_fragment_program *program = kzalloc(sizeof(*program), GFP_KERNEL);
    if (!program)
        return -ENOMEM;
    int ret = chrome9_fragment_compile(instructions, count, constants,
                                      constant_count, 0, 0, program);
    if (!ret && program->alu_count == 1 && !program->tau_count) {
        result[0] = program->alu_count;
        result[1] = program->tau_count;
        memcpy(result + 2, program->controls, 12 * sizeof(u32));
        memcpy(result + 14, program->alu[0], 4 * sizeof(u32));
    } else if (!ret) {
        ret = -E2BIG;
    }
    kfree(program);
    return ret;
}

int main(void)
{
    if (chrome9_fragment_selftest() || allocations)
        return 1;
    if (chrome9_vertex_selftest() || allocations)
        return 2;
    if (chrome9_mesa_shader_bridge_test() || allocations)
        return 5;
    /* Fail each suite's first allocation; failed construction must unwind. */
    fail_after = 0;
    if (chrome9_fragment_selftest() != -ENOMEM || allocations)
        return 3;
    if (chrome9_vertex_selftest() != -ENOMEM || allocations)
        return 4;
    puts("whole upstream fragment/vertex selftests and first-allocation refusal PASS");
    return 0;
}
