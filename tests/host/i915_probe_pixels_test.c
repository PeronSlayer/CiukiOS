/* The production selftest's real UAPI records, with controllable readback.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <drm/drm.h>
#include <drm/i915_drm.h>
typedef uint32_t u32;
struct linuxdrm_file { int unused; } file;
struct i915_port { void *ldev; bool abandoned; } port={.ldev=&file};
static unsigned handles,closes,files_closed,diagnostics;
static int command_error,wait_error;
static bool raster_difference,guard_corruption;
static uint32_t expected;
static int linuxdrm_open(void *d,uint32_t pid,unsigned flags,struct linuxdrm_file **out)
{ (void)d;(void)pid;(void)flags;*out=&file;return 0; }
static int linuxdrm_close(struct linuxdrm_file *f) { assert(f==&file);files_closed++;return 0; }
static void ciuki_i915_log(const char *fmt,unsigned differences)
{ assert(strstr(fmt,"admission=unchanged") && differences==16);diagnostics++; }
static int blit(struct linuxdrm_file *f,u32 target,u32 code,u32 pixels,u32 color)
{ (void)f;(void)target;(void)code;(void)pixels;(void)color;return command_error; }
static int ioc(struct linuxdrm_file *f,uint32_t cmd,void *arg)
{
    assert(f==&file);
    if (cmd==DRM_IOCTL_I915_GEM_CREATE) { ((struct drm_i915_gem_create *)arg)->handle=++handles;return 0; }
    if (cmd==DRM_IOCTL_GEM_CLOSE) { closes++;return 0; }
    if (cmd==DRM_IOCTL_I915_GEM_WAIT) return wait_error;
    assert(cmd==DRM_IOCTL_I915_GEM_PREAD);
    struct drm_i915_gem_pread *r=arg;
    assert(r->offset==0xfc && r->size==18*4);
    uint32_t *got=(void *)(uintptr_t)r->data_ptr;
    got[0]=guard_corruption;got[17]=0;
    for (unsigned i=0;i<16;i++) got[i+1]=(i<8 ? ~expected : expected) ^ (raster_difference ? 1u : 0u);
    return 0;
}
#include "i915_selftest.inc"
int main(void)
{
    expected=0xc0ffee;
    assert(!i915_port_selftest(&port,7,expected));
    raster_difference=true;
    assert(!i915_port_selftest(&port,7,expected) && diagnostics==1);
    raster_difference=false;guard_corruption=true;
    assert(i915_port_selftest(&port,7,expected)==-EIO);
    guard_corruption=false;wait_error=-ETIMEDOUT;
    assert(i915_port_selftest(&port,7,expected)==-ETIMEDOUT);
    wait_error=0;command_error=-EIO;
    assert(i915_port_selftest(&port,7,expected)==-EIO);
    assert(handles==10 && closes==10 && files_closed==5);
    puts("PASS Intel probe: colour differences diagnostic; guard corruption, command failures and timeouts fail; all client handles closed");
    return 0;
}
