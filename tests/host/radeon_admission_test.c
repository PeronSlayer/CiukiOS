/* Production KMS/AGP admission on a native host boundary (no i386 syscall).
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/kernel.h>
#include <ciuki/system_settings.h>
#include "../../src/kernel/drivers/video/radeon2d/kms_owner.h"
#include "../../src/kernel/drivers/video/radeon_kms/owner.h"
static struct {
    struct radeon_kms_backend_host host;
    struct radeon_kms_params params;
    struct radeon_kms_vram_grant vram;
    struct { struct linuxdrm_device *device; } owner;
    bool selected,lost,loaded,vram_held,agp_armed;
    unsigned loads,load_failures;
    int last_error;
    const char *reason;
    enum { MARK_NONE,MARK_ARMED,MARK_DONE,MARK_KEPT,MARK_FAILED } mark;
} g;
static int marker_error,agp_error,load_error,prepare_error;
static bool previous,agp_previous;
static unsigned prepares,loads,records,gives,agp_fallbacks;
static enum radeon_kms_owner_state state;
static struct linuxdrm_device *const device=(void *)&device;
void klog(const char *fmt,...) { (void)fmt;records++; }
static int marker(void *ctx,bool clear,bool *old)
{ (void)ctx;(void)clear;if (old) *old=previous;return marker_error; }
static int agp_marker(void *ctx,bool clear,bool *old)
{ (void)ctx;(void)clear;if (old) *old=agp_previous;return agp_error; }
static int agp_fallback(void *ctx) { (void)ctx;agp_fallbacks++;return 0; }
void radeon_kms_default_params(struct radeon_kms_params *p)
{ memset(p,0,sizeof(*p)); }
static bool agp_capable(void) { return true; }
static int linuxdrm_kernel_init(void) { return 0; }
static struct radeon_kms_owner_host owner_host(const struct radeon_kms_vram_grant *v)
{ (void)v;return (struct radeon_kms_owner_host){0}; }
int radeon_kms_owner_prepare(const struct radeon_kms_owner_host *host)
{ (void)host;prepares++;return prepare_error; }
int radeon_kms_owner_load(void) { loads++;return load_error; }
enum radeon_kms_owner_state radeon_kms_owner_state(void) { return state; }
const char *radeon_kms_owner_reason(void) { return "functional_failure"; }
struct linuxdrm_device *radeon_kms_layer_device(void) { return state==RADEON_KMS_IDLE ? NULL : device; }
static void vram_give(void) { g.vram_held=false;gives++; }
static void lose(const char *why) { g.lost=true;g.selected=false;g.reason=why; }
#include "radeon_marker_end.inc"
#include "radeon_admission.inc"
static void reset(void)
{
    memset(&g,0,sizeof(g));g.selected=true;
    g.host.marker=marker;g.host.agp_marker=agp_marker;g.host.agp_fallback=agp_fallback;
    g.host.agp_mode=SYSTEM_AGP_AUTO;
    marker_error=agp_error=load_error=prepare_error=0;
    previous=agp_previous=false;state=RADEON_KMS_LOADED;
}
int main(void)
{
    reset();assert(!module_load() && g.loaded && !g.lost);
    reset();previous=agp_previous=true;
    assert(!module_load() && g.loaded && !g.lost && g.params.agpmode!=-1 && !agp_fallbacks && records);
    reset();marker_error=agp_error=-EIO;
    assert(!module_load() && g.loaded && !g.lost && g.mark==MARK_FAILED && g.params.agpmode!=-1);
    reset();g.host.agp_mode=SYSTEM_AGP_OFF;
    assert(!module_load() && g.params.agpmode==-1 && !agp_fallbacks);
    reset();prepare_error=-ENODEV;state=RADEON_KMS_IDLE;
    unsigned before=loads;
    assert(module_load()==-ENODEV && !g.selected && !g.loaded && !g.lost && loads==before && gives);
    reset();load_error=-ETIMEDOUT;state=RADEON_KMS_LOST;g.vram_held=true;
    before=gives;
    assert(module_load()==-ETIMEDOUT && g.lost && !g.selected && g.vram_held && gives==before && g.mark==MARK_KEPT);
    reset();marker_error=-ECANCELED;before=prepares;
    assert(module_load()==-ECANCELED && prepares==before);
    reset();agp_error=-ECANCELED;
    assert(module_load()==-ECANCELED && prepares==before);
    puts("PASS Radeon KMS/AGP admission: history/store errors diagnostic; explicit off, live refusal, hang/resource retention and shutdown preserved");
    return 0;
}
