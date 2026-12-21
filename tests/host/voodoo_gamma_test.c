/* SPDX-License-Identifier: GPL-2.0-only
 * Actual client init adapters -> copied request -> original kernel gamma.
 * Native fixture: no x86 adapter or direct hardware pointer is executed. */
#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "voodoo_model.h"
#include "voodoo_native_window.h"
#include "../../src/kernel/drivers/video/voodoo/voodoo_owner.h"
#include "../../sdk/voodoo/glide/glue_internal.h"

#ifdef CIUKI_GLIDE_SST1
extern void initGamma(double);
extern int initGammaRGB(double, double, double);
#define CVG 0
#define PREFIX "SST"
#else
extern int sst1InitGamma(uint32_t *, double);
extern int sst1InitGammaRGB(uint32_t *, double, double, double);
#define CVG 1
#define PREFIX "SSTV2"
#endif
static struct vm model;
static struct voodoo_owner owner;
static unsigned scalar_calls, table_calls;
static int acquire(void *p) { (void)p; return 0; }
static void release(void *p) { (void)p; }
static int exchange(unsigned cmd, void *p, uint32_t bytes)
{
    if (cmd == CM_VOODOO_GAMMA_VALUE) scalar_calls++;
    if (cmd == CM_VOODOO_GAMMA) table_calls++;
    return voodoo_owner_control(&owner, 7, cmd, p, bytes);
}
static unsigned registry(const char *path, const char *name, char *out, unsigned bytes)
{
    (void)path;
    if (!strcmp(name, "SSTV2_RGAMMA") || !strcmp(name, "SSTV2_GGAMMA") || !strcmp(name, "SSTV2_BGAMMA")) {
        /* Three distinct values catch retaining the shared registry buffer. */
        const char *value = name[6] == 'R' ? "1.7" : name[6] == 'G' ? "2.1" : "0.8";
        assert(bytes > strlen(value));
        strcpy(out, value);
        return (unsigned)strlen(value);
    }
    return 0;
}
static void rgb(double r, double g, double b)
{
#ifdef CIUKI_GLIDE_SST1
    assert(initGammaRGB(r, g, b));
#else
    assert(sst1InitGammaRGB((void *)cm_voodoo_glide_window(), r, g, b));
#endif
}
static void scalar(double gamma)
{
#ifdef CIUKI_GLIDE_SST1
    initGamma(gamma);
#else
    assert(sst1InitGamma((void *)cm_voodoo_glide_window(), gamma));
#endif
    assert(!cm_voodoo_glide_error());
}
static void curve(const double values[3])
{
    for (unsigned i = 0; i < 32; i++) {
        uint32_t want = 0;
        for (unsigned c = 0; c < 3; c++) {
            double input = (float)(i*8u) / 255.0f;
            want |= (unsigned)(pow(input, 1.0 / values[c]) * 255.0 + 0.5) << (16u - c*8u);
        }
        assert(model.clut[i] == want);
    }
    assert(model.clut[32] == 0xffffffu);
}
static void malformed(void)
{
    union { max_align_t alignment; unsigned char data[sizeof(struct cm_voodoo_gamma_value)+8]; } store;
    memset(&store, 0, sizeof(store));
    struct cm_voodoo_gamma_value *g = (void *)store.data;
    double values[3] = {1, 1, 1};
    memcpy(g->value_bits, values, sizeof(values));
    uint64_t reads = model.reads, writes = model.writes;
    unsigned cfg = model.init_enable_writes + model.vclk_enable_writes;
    assert(voodoo_owner_control(&owner, 8, CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)) == -13);
    assert(voodoo_owner_control(&owner, 7, CM_VOODOO_GAMMA_VALUE, NULL, sizeof(*g)) == -22);
    assert(voodoo_owner_control(&owner, 7, CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)-1) == -22);
    g->kind = 2;
    assert(exchange(CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)) == -22);
    g->kind = CM_VOODOO_GAMMA_RGB;
    for (unsigned i = 0; i < 3; i++) {
        uint32_t saved = g->value_bits[i][1];
        const uint32_t bad[] = {0x7ff00000u, 0xfff00000u, 0x7ff80000u, 0xbff00000u};
        for (unsigned j = 0; j < sizeof(bad)/sizeof(*bad); j++) {
            g->value_bits[i][1] = bad[j];
            assert(exchange(CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)) == -22);
        }
        g->value_bits[i][1] = saved;
    }
    g->setting_bytes[0] = UINT32_MAX;
    assert(exchange(CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)) == -22);
    g->setting_bytes[0] = 4;
    memcpy(g->settings, "2.0x", 4);
    assert(exchange(CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)+4) == -22);
    memcpy(g->settings, "2\0x\0", 4);
    assert(exchange(CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)+4) == -22);
    g->setting_bytes[0] = 0;
    assert(exchange(CM_VOODOO_GAMMA_VALUE, g, sizeof(*g)+1) == -22);
    assert(model.reads == reads && model.writes == writes);
    assert(model.init_enable_writes + model.vclk_enable_writes == cfg);
    assert(owner.state == VOODOO_SESSION && !owner.board.fault);
}
int main(void)
{
    unsetenv(PREFIX "_GAMMA"); unsetenv(PREFIX "_RGAMMA");
    unsetenv(PREFIX "_GGAMMA"); unsetenv(PREFIX "_BGAMMA");
    setenv("VOODOO_FILE", "/nonexistent/ciuki-gamma.ini", 1);
    setenv("VOODOO2_FILE", "/nonexistent/ciuki-gamma.ini", 1);
    vm_init(&model, CVG, DAC_ICS, 4, 2, 2, 2);
    struct voodoo_io io = {&model, vm_cfg_read, vm_cfg_write, vm_read, vm_write, vm_write16, vm_now, vm_delay, vm_lfb};
    struct voodoo_display display = {NULL, acquire, release};
    assert(!voodoo_owner_claim(&owner, &io, CVG ? 2 : 1, 2, &display));
    unsigned char *window = voodoo_native_window(CM_VOODOO_GLIDE_WINDOW_BYTES);
    assert(window);
    struct cm_voodoo_glide_io client = {exchange, window, 0, registry};
    cm_voodoo_glide_bind(&client);
    assert(!cm_voodoo_glide_open(640, 480, 60, 2, 1));
    malformed();
    scalar_calls = 0;
#if CVG
    rgb(1.3, 1.3, 1.3);
    curve((double[]){1.7, 2.1, 0.8});
#else
    /* RGB must not initialize scalar's environment cache. */
    rgb(1.7, 2.1, 0.8);
    curve((double[]){1.7, 2.1, 0.8});
    setenv("SST_RGAMMA", "2.1", 1);
    scalar(1.7);
    curve((double[]){2.1, 1.7, 1.7});
    setenv("SST_RGAMMA", "0.8", 1);
    scalar(1.0);
    curve((double[]){2.1, 1.0, 1.0});
    rgb(1.7, 2.1, 0.8); /* original RGB ignores the scalar override */
    curve((double[]){1.7, 2.1, 0.8});
#endif
    assert(scalar_calls && !table_calls);
    uint32_t old = model.clut[16], r = 17, g = 31, b = 63;
    assert(!cm_voodoo_glide_gamma_entries(1, &r, &g, &b));
    assert(model.clut[0] == 0x111f3fu && model.clut[16] == old && table_calls == 1);
    unsigned calls = scalar_calls;
    assert(cm_voodoo_glide_gamma_rgb(NAN, 1, 1) == -22 && scalar_calls == calls);
    assert(cm_voodoo_glide_gamma_rgb(INFINITY, 1, 1) == -22 && scalar_calls == calls);
    assert(!cm_voodoo_glide_close());
    setenv(PREFIX "_GAMMA", "0.8", 1); /* process cache survives session reopen */
    assert(!cm_voodoo_glide_open(640, 480, 60, 2, 1));
#if CVG
    rgb(1.3, 1.3, 1.3);
    curve((double[]){1.7, 2.1, 0.8});
#else
    scalar(1.0);
    curve((double[]){2.1, 1.0, 1.0});
#endif
    assert(!cm_voodoo_glide_close());
    cm_voodoo_glide_bind(NULL);
    /* A fresh binding takes the new global override, after R/G/B. */
    cm_voodoo_glide_bind(&client);
    assert(!cm_voodoo_glide_open(640, 480, 60, 2, 1));
    scalar(CVG ? 1.3 : 1.0);
    curve((double[]){0.8, 0.8, 0.8});
    assert(!cm_voodoo_glide_close());
    cm_voodoo_glide_bind(NULL);
    unsetenv(PREFIX "_GAMMA");
    cm_voodoo_glide_bind(&client);
    assert(!cm_voodoo_glide_open(640, 480, 60, 2, 1));
    rgb(0, 0, 0); /* original zero-gamma endpoint is supported */
    for (unsigned i = 0; i < 32; i++) assert(!model.clut[i]);
    assert(model.clut[32] == 0xffffffu);
    assert(!cm_voodoo_glide_close());
    cm_voodoo_glide_bind(NULL);
    munmap(window, CM_VOODOO_GLIDE_WINDOW_BYTES);
    vm_free(&model);
    puts("original gamma client: copied scalar/RGB, settings precedence/cache, partial table, malformed requests before I/O PASS");
    return 0;
}
