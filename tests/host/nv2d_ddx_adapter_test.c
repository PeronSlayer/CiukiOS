/* Production adapter selection around the injected DDX owner boundary.
 * The complete driver/channel is independently tested by the NV30 model.
 * SPDX-License-Identifier: GPL-2.0-only */
#define main nv2d_legacy_fixture_main
#include "nv2d_adapter_test.c"
#undef main
static unsigned ddx_attempts, outcome;
static unsigned boot_notifications;
void nv2d_mesa_desktop_presented(uint32_t generation)
{ assert(generation==fb.generation && engine.active && board_port==NV2D_3D_V33);boot_notifications++; }
static bool ddx_ready(void *ctx) { (void)ctx; return outcome!=2; }
static unsigned ddx_capabilities(void *ctx) { return ddx_ready(ctx) ? 1u : 0; }
static const struct accel_ops ddx_fixture_ops={.cpu_ready=ddx_ready,.capabilities=ddx_capabilities};
const struct accel_ops *nv2d_nv61_start(const struct fb_device *f)
{
    assert(f==&fb && engine.active && engine.cpu_safe && probes==1);
    ddx_attempts++;
    if (outcome==1) return NULL; /* real initialization failure before lending */
    assert(!nv2d_mesa_stop()); /* the injected owner borrows only a stopped engine */
    if (outcome==2) { engine.cpu_safe=false; return NULL; }
    if (outcome==3) { nv2d_mesa_unlend(); return NULL; } /* checked teardown, native restart required */
    return &ddx_fixture_ops;
}
const struct accel_ops *nv2d_nv61_fallback(void)
{ return outcome==2 && ddx_attempts ? &ddx_fixture_ops : NULL; }
int main(void)
{
    kfam_load(&ckm_module,metas,1,NULL,0);
    for (outcome=0;outcome<4;outcome++) {
        device_baseline(0x0040); allow_maps=true; exists=false; file_size=0;
        m.regs[0]=0x040000a1u; /* production routing reads PMC_BOOT_0 */
        ddx_attempts=0; ddx_ops=NULL;
        assert(!attempt_begin(&filesystem));
        const struct accel_ops *ops=nv2d_driver.start(&fb,&filesystem);
        assert(ddx_attempts==1 && claims==2 && maps==4);
        if (!outcome) {
            assert(ops==&ddx_fixture_ops && ddx_ops==ops && engine.lent && !engine.active);
            bool ready,used;const char *why;
            assert(summary(&ready,&used,&why) && ready && !strcmp(why,"nouveau_ddx"));
        } else if (outcome!=2) {
            if (ops!=&engine.ops || !engine.active || !engine.cpu_safe || ddx_ops)
                fprintf(stderr,"DDX rollback outcome=%u ops=%p active=%u safe=%u reason=%s lent=%u\n",
                        outcome,(const void *)ops,engine.active,engine.cpu_safe,engine.reason,engine.lent);
            assert(ops==&engine.ops && engine.active && engine.cpu_safe && !ddx_ops);
        } else {
            assert(!ops && engine.lent && !engine.cpu_safe && fallback()==&ddx_fixture_ops);
            assert(!fallback()->cpu_ready(fallback()->ctx));
        }
        vfs_table_close(&marker_table);
    }
    device_baseline(0x0250); allow_maps=true; exists=false; file_size=0; ddx_attempts=0; ddx_ops=NULL;
    m.regs[0]=0x025000a1u;
    assert(!attempt_begin(&filesystem) && nv2d_driver.start(&fb,&filesystem)==&engine.ops && !ddx_attempts);
    desktop_presented(fb.generation+1);assert(!boot_notifications);
    blocked=true;desktop_presented(fb.generation);assert(!boot_notifications);blocked=false;
    persisted=false;desktop_presented(fb.generation);assert(!boot_notifications);persisted=true;
    desktop_presented(fb.generation);assert(boot_notifications==1);
    engine.active=false;desktop_presented(fb.generation);assert(boot_notifications==1);engine.active=true;
    vfs_table_close(&marker_table);
    puts("nv2d adapter DDX selection: NV40 dispatch, one presenter claim, clean fault rollback/restart, retained fault guard, NV25 unchanged PASS");
    return 0;
}
