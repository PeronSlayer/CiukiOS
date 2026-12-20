/* SPDX-License-Identifier: MIT
 * Original v3.3 object/property/EDID/page-flip core and private IRQ/event
 * services, linked from the production objects. No hardware output claim. */
#include "acpi_video.h" /* the CONFIG_ACPI declarations of the LVDS services */
#include "port.h"
#include "nouveau_drv.h"
#include "nouveau_crtc.h"
#include "nouveau_connector.h"
#include <acpi/button.h>
#include "drm_crtc_helper.h"
#include "drm_edid.h"
#include "../../src/kernel/drivers/video/linuxdrm/linuxdrm.h"
extern void *malloc(size_t);
extern void free(void *);
extern int printf(const char *, ...);
extern void abort(void);
extern int fflush(void *);
#define CHECK(c) do { if (!(c)) { printf("FAIL line %u: %s\n", __LINE__, #c); fflush(NULL); abort(); } } while (0)
static unsigned live, calls, fail_at, enables, disables, refuse_enable;
static struct ciuki_nv_port port;
static struct drm_device dev;
static struct nouveau_channel channel;
static u64 now = 12345678900ULL;
static void *alloc(void *ctx, size_t bytes)
{ (void)ctx; if (++calls == fail_at) return NULL; void *p = malloc(bytes); if (p) live++; return p; }
static void release(void *ctx, void *p) { (void)ctx; if (p) { CHECK(live); live--; free(p); } }
static u64 clock_ns(void *ctx) { (void)ctx; return now; }
/* fx-gpunv A9: a wait step is where a CRTC interrupt is serviced. step_mode
 * 1 delivers one vblank a refresh later at each step, 2 only lets a refresh
 * pass (an interrupt that never arrives). */
static unsigned step_mode, steps;
static void step(void *ctx)
{
    (void)ctx; steps++;
    if (!step_mode) return;
    now += 16683000ULL;
    if (step_mode == 1) (void)drm_handle_vblank(&dev, 0);
}
static int enable(struct drm_device *d, int crtc)
{ CHECK(d == &dev && crtc >= 0 && crtc < 2); enables++; return refuse_enable ? -EIO : 0; }
static void disable(struct drm_device *d, int crtc)
{ CHECK(d == &dev && crtc >= 0 && crtc < 2); disables++; }
static struct drm_driver driver = {.driver_features = DRIVER_MODESET, .enable_vblank = enable, .disable_vblank = disable};
/* Cached ACPI facts of the bound owner (nouveau_acpi_edid, acpi_lid_open). */
static int panel_result = -ENODEV, environment_error;
static unsigned panel_calls;
static u8 panel_block[2 * EDID_LENGTH];
static uint32_t lid_state = UINT32_MAX;
static int panel_edid(void *ctx, uint8_t *out, unsigned bytes)
{
    (void)ctx; panel_calls++;
    CHECK(out && bytes == EDID_LENGTH);
    if (panel_result < 0) return panel_result;
    unsigned copied = (unsigned)panel_result < bytes ? (unsigned)panel_result : bytes;
    memcpy(out, panel_block, copied);
    return (int)copied;
}
static int environment(void *ctx, struct nv_mesa_environment *out)
{
    (void)ctx;
    if (environment_error) return environment_error;
    *out = (struct nv_mesa_environment){.power_provider = 1, .ac = UINT32_MAX, .lid = lid_state};
    return 0;
}
static const struct nv_mesa_io io = {.alloc = alloc, .free = release, .now_ns = clock_ns, .step = step,
    .acpi_panel_edid = panel_edid, .environment = environment};
static int configure(struct drm_mode_set *set) { set->crtc->fb = set->fb; return 0; }
static int flip_error;
static int flip(struct drm_crtc *crtc, struct drm_framebuffer *fb, struct drm_pending_vblank_event *event)
{
    if (flip_error) return -EBUSY;
    struct nouveau_page_flip_state *s = kzalloc(sizeof(*s), GFP_KERNEL);
    if (!s) return -ENOMEM;
    s->event = event;
    list_add_tail(&s->head, &channel.nvsw.flip);
    crtc->fb = fb;
    return 0;
}
static void crtc_destroy(struct drm_crtc *crtc) { drm_crtc_cleanup(crtc); }
static const struct drm_crtc_funcs crtc_funcs = {.set_config = configure, .page_flip = flip, .destroy = crtc_destroy};
static void connector_destroy(struct drm_connector *c)
{ drm_sysfs_connector_remove(c); drm_connector_cleanup(c); }
static enum drm_connector_status detect(struct drm_connector *c, bool force)
{ (void)c; (void)force; return connector_status_connected; }
static int modes_from_ddc(struct drm_connector *);
static int mode_valid(struct drm_connector *c, struct drm_display_mode *mode)
{ (void)c; (void)mode; return MODE_OK; }
static const struct drm_connector_funcs connector_funcs = {.destroy = connector_destroy, .detect = detect,
    .fill_modes = drm_helper_probe_single_connector_modes};
static const struct drm_connector_helper_funcs connector_helpers = {.get_modes = modes_from_ddc, .mode_valid = mode_valid};
static void encoder_destroy(struct drm_encoder *e) { drm_encoder_cleanup(e); }
static const struct drm_encoder_funcs encoder_funcs = {.destroy = encoder_destroy};
static void fb_destroy(struct drm_framebuffer *fb) { drm_framebuffer_cleanup(fb); }
static const struct drm_framebuffer_funcs fb_funcs = {.destroy = fb_destroy};
static unsigned ddc_reads;
static u8 edid_bytes[EDID_LENGTH];
static int ddc_xfer(struct i2c_adapter *a, struct i2c_msg *msg, int count)
{
    (void)a;
    CHECK(count == 2 && msg[0].addr == 0x50 && msg[1].addr == 0x50 && msg[0].len == 1);
    CHECK(msg[0].buf[0] == 0 && msg[1].len <= EDID_LENGTH && msg[1].flags == I2C_M_RD);
    memcpy(msg[1].buf, edid_bytes, msg[1].len); ddc_reads++; return 2;
}
static const struct i2c_algorithm ddc_algo = {.master_xfer = ddc_xfer};
static int modes_from_ddc(struct drm_connector *c)
{
    struct i2c_adapter ddc = {.algo = &ddc_algo, .registered = true};
    struct edid *edid = drm_get_edid(c, &ddc);
    if (!edid) return 0;
    int count = drm_add_edid_modes(c, edid);
    drm_mode_connector_update_edid_property(c, edid);
    kfree(edid);
    return count;
}
/* nouveau_connector.c:336-371 (LVDS): nouveau_acpi_edid keeps EDID_LENGTH
 * bytes of the LCD _DDC copy, refuses other connector types and devices;
 * acpi_lid_open reports _LID as drivers/acpi/button.c does. */
static void acpi_services(void)
{
    static struct nouveau_connector c;
    static struct drm_device other;
    c.base.connector_type = DRM_MODE_CONNECTOR_VGA;
    CHECK(nouveau_acpi_edid(&dev, &c.base) == -EINVAL && !panel_calls);
    c.base.connector_type = DRM_MODE_CONNECTOR_LVDS;
    CHECK(nouveau_acpi_edid(&other, &c.base) == -ENODEV && !panel_calls);
    panel_result = -ENODEV;
    CHECK(nouveau_acpi_edid(&dev, &c.base) == -ENODEV && panel_calls == 1 && !c.edid);
    panel_result = 64;
    CHECK(nouveau_acpi_edid(&dev, &c.base) == -ENODEV && panel_calls == 2 && !c.edid);
    for (unsigned i = 0; i < sizeof(panel_block); i++) panel_block[i] = (u8)(i * 7 + 1);
    unsigned before = live;
    panel_result = 2 * EDID_LENGTH;
    CHECK(!nouveau_acpi_edid(&dev, &c.base) && c.edid && live == before + 1);
    CHECK(!memcmp(c.edid, panel_block, EDID_LENGTH));
    kfree(c.edid); c.edid = NULL;
    c.base.connector_type = DRM_MODE_CONNECTOR_eDP;
    CHECK(!nouveau_acpi_edid(&dev, &c.base) && c.edid && !memcmp(c.edid, panel_block, EDID_LENGTH));
    kfree(c.edid); c.edid = NULL;
    /* Upstream reports the panel even when kmemdup fails; the connector
     * then falls back to the VBIOS native mode (nouveau_connector_get_modes). */
    fail_at = calls + 1;
    CHECK(!nouveau_acpi_edid(&dev, &c.base) && !c.edid && live == before); fail_at = 0;
    CHECK(acpi_lid_open() == -ENODEV);
    lid_state = 0; CHECK(acpi_lid_open() == 0);
    lid_state = 1; CHECK(acpi_lid_open() == 1);
    lid_state = 2; CHECK(acpi_lid_open() == -ENODEV);
    environment_error = -ENODEV; lid_state = 1; CHECK(acpi_lid_open() == -ENODEV); environment_error = 0;
    lid_state = UINT32_MAX; panel_result = -ENODEV;
    printf("v3.3 LVDS ACPI services: LCD/eDP-only cached _DDC copy, bound device, short/absent refusal, "
           "upstream OOM result, lid open/closed/unknown PASS\n");
}
/* fx-gpunv A9: DRM_IOCTL_WAIT_VBLANK and DRM_IOCTL_MODESET_CTL of Linux v3.3
 * drm_irq.c 1030-1238 on the production port, then the clock and the file
 * are as the flip checks expect them. */
static void wait_vblank_cases(struct drm_file *file, struct file *filp, const u64 *restore)
{
    struct pci_dev line = {.irq = 11};
    union drm_wait_vblank w = {.request = {.type = _DRM_VBLANK_RELATIVE}};
    dev.pdev = &line;
    CHECK(drm_wait_vblank(&dev, &w, file) == -EINVAL);           /* no interrupt installed */
    line.irq = 0; dev.irq_enabled = 1;
    CHECK(drm_wait_vblank(&dev, &w, file) == -EINVAL);           /* no interrupt line */
    line.irq = 11;
    w.request.type = _DRM_VBLANK_RELATIVE | _DRM_VBLANK_SIGNAL; CHECK(drm_wait_vblank(&dev, &w, file) == -EINVAL);
    w.request.type = 0x80u; CHECK(drm_wait_vblank(&dev, &w, file) == -EINVAL);   /* unknown type bit */
    w.request.type = _DRM_VBLANK_RELATIVE | (2u << _DRM_VBLANK_HIGH_CRTC_SHIFT);
    CHECK(drm_wait_vblank(&dev, &w, file) == -EINVAL);           /* CRTC 2 of 2 */
    CHECK(!dev.vblank_refs[0] && !dev.vblank_refs[1]);
    /* RELATIVE 0 reads the count and the timestamp of that vblank. */
    u32 base = drm_vblank_count(&dev, 0);
    struct timeval at; CHECK(drm_vblank_count_and_time(&dev, 0, &at) == base);
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE, .sequence = 0}};
    CHECK(!drm_wait_vblank(&dev, &w, file) && w.reply.sequence == base);
    CHECK(w.reply.tval_sec == at.tv_sec && w.reply.tval_usec == at.tv_usec && !dev.vblank_refs[0]);
    CHECK(dev.last_vblank_wait[0] == base);
    /* The WGL seam's check (vblank_poll 1): ahead answers -EAGAIN with the
     * absolute target for the next call; the wait step services the CRTC. */
    port.vblank_poll = 1;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE, .sequence = 1}};
    unsigned before_steps = steps;
    CHECK(drm_wait_vblank(&dev, &w, file) == -EAGAIN && steps == before_steps + 1);
    CHECK(w.request.type == _DRM_VBLANK_ABSOLUTE && w.request.sequence == base + 1 && !dev.vblank_refs[0]);
    step_mode = 1;
    CHECK(!drm_wait_vblank(&dev, &w, file) && w.reply.sequence == base + 1 && drm_vblank_count(&dev, 0) == base + 1);
    CHECK(drm_vblank_count_and_time(&dev, 0, &at) == base + 1 && w.reply.tval_sec == at.tv_sec &&
          w.reply.tval_usec == at.tv_usec);
    step_mode = 0;
    /* NEXTONMISS on a passed target moves it to the next vblank. */
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_NEXTONMISS, .sequence = base}};
    CHECK(drm_wait_vblank(&dev, &w, file) == -EAGAIN && w.request.sequence == base + 2);
    /* The caller's 3 s bound (vblank_poll 2): DRM_WAIT_ON's -EBUSY with the
     * reply filled (drm_irq.c 1226-1234). */
    port.vblank_poll = 2;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_ABSOLUTE, .sequence = base + 5}};
    CHECK(drm_wait_vblank(&dev, &w, file) == -EBUSY && w.reply.sequence == base + 1 && w.reply.tval_sec == at.tv_sec);
    port.vblank_poll = 0;
    /* A blocking wait (DRM_WAIT_ON at the wait steps) until the target ... */
    step_mode = 1;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE, .sequence = 2}};
    CHECK(!drm_wait_vblank(&dev, &w, file));
    CHECK((s32)(w.reply.sequence - (base + 3)) >= 0 && (s32)(w.reply.sequence - (base + 3)) <= 2);
    /* ... and an interrupt that never comes ends at 3 * DRM_HZ with -EBUSY. */
    step_mode = 2;
    u32 stuck = drm_vblank_count(&dev, 0);
    u64 started = now;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE, .sequence = 1}};
    CHECK(drm_wait_vblank(&dev, &w, file) == -EBUSY && w.reply.sequence == stuck && !dev.vblank_refs[0]);
    CHECK(now - started >= 3000000000ULL && now - started < 3100000000ULL);
    step_mode = 0;
    /* SECONDARY and HIGH_CRTC 1 name the second CRTC; its first wait enables it. */
    unsigned before_enables = enables;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE | _DRM_VBLANK_SECONDARY}};
    CHECK(!drm_wait_vblank(&dev, &w, file) && !w.reply.sequence && enables == before_enables + 1 && dev.vblank_enabled[1]);
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE | (1u << _DRM_VBLANK_HIGH_CRTC_SHIFT)}};
    CHECK(!drm_wait_vblank(&dev, &w, file) && !w.reply.sequence && enables == before_enables + 1);
    /* EVENT (drm_queue_vblank_event): a future target holds the reference
     * until the vblank delivers it to the file. */
    u32 seq = drm_vblank_count(&dev, 0);
    unsigned before_live = live;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE | _DRM_VBLANK_EVENT, .sequence = 1,
                                            .signal = 0xabcUL}};
    CHECK(!drm_wait_vblank(&dev, &w, file) && w.reply.sequence == seq + 1 && dev.vblank_refs[0] == 1);
    CHECK(!list_empty(&dev.vblank_event_list) && list_empty(&file->event_list) && live == before_live + 1);
    CHECK(file->event_space == 4096 - (int)sizeof(struct drm_event_vblank) && !drm_poll(filp, NULL));
    now += 16683000ULL; CHECK(drm_handle_vblank(&dev, 0));
    CHECK(list_empty(&dev.vblank_event_list) && drm_poll(filp, NULL) && !dev.vblank_refs[0]);
    struct drm_event_vblank event = {0};
    ciuki_nv_window(&event, sizeof(event), 1);
    CHECK(drm_read(filp, (char *)&event, sizeof(event), NULL) == sizeof(event));
    ciuki_nv_windows_clear();
    CHECK(drm_vblank_count_and_time(&dev, 0, &at) == seq + 1);
    CHECK(event.base.type == DRM_EVENT_VBLANK && event.base.length == sizeof(event) && event.user_data == 0xabc);
    CHECK(event.sequence == seq + 1 && event.tv_sec == at.tv_sec && event.tv_usec == at.tv_usec);
    CHECK(file->event_space == 4096 && live == before_live);
    /* A passed target is delivered at once, NEXTONMISS moves it ahead. */
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_EVENT, .sequence = seq}};
    CHECK(!drm_wait_vblank(&dev, &w, file) && w.reply.sequence == seq + 1 && drm_poll(filp, NULL) && !dev.vblank_refs[0]);
    ciuki_nv_window(&event, sizeof(event), 1);
    CHECK(drm_read(filp, (char *)&event, sizeof(event), NULL) == sizeof(event) && event.sequence == seq + 1);
    ciuki_nv_windows_clear();
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_ABSOLUTE | _DRM_VBLANK_EVENT | _DRM_VBLANK_NEXTONMISS,
                                            .sequence = seq}};
    CHECK(!drm_wait_vblank(&dev, &w, file) && w.reply.sequence == seq + 2 && dev.vblank_refs[0] == 1 && !drm_poll(filp, NULL));
    /* drm_events_release (drm_fops.c 441-447) drops it with its reference. */
    ciuki_nv_events_release(file);
    CHECK(list_empty(&dev.vblank_event_list) && !dev.vblank_refs[0] && live == before_live);
    file->event_space = 4096;
    /* No event space (-EBUSY) and no memory (-ENOMEM) put the reference. */
    file->event_space = (int)sizeof(struct drm_event_vblank) - 1;
    w = (union drm_wait_vblank){.request = {.type = _DRM_VBLANK_RELATIVE | _DRM_VBLANK_EVENT, .sequence = 1}};
    CHECK(drm_wait_vblank(&dev, &w, file) == -EBUSY && !dev.vblank_refs[0] && live == before_live);
    file->event_space = 4096; fail_at = calls + 1;
    CHECK(drm_wait_vblank(&dev, &w, file) == -ENOMEM && !dev.vblank_refs[0] && live == before_live); fail_at = 0;
    /* DRM_IOCTL_MODESET_CTL (drm_irq.c 1030-1061). */
    struct drm_modeset_ctl ctl = {.crtc = 0, .cmd = _DRM_PRE_MODESET};
    CHECK(!drm_modeset_ctl(&dev, &ctl, file) && dev.vblank_refs[0] == 1 && dev.vblank_inmodeset[0] == 3);
    ctl.cmd = _DRM_POST_MODESET; CHECK(!drm_modeset_ctl(&dev, &ctl, file) && !dev.vblank_refs[0] && !dev.vblank_inmodeset[0]);
    ctl.cmd = 7; CHECK(drm_modeset_ctl(&dev, &ctl, file) == -EINVAL);
    ctl = (struct drm_modeset_ctl){.crtc = 2, .cmd = _DRM_PRE_MODESET}; CHECK(drm_modeset_ctl(&dev, &ctl, file) == -EINVAL);
    CHECK(list_empty(&file->event_list) && file->event_space == 4096);
    dev.pdev = NULL; dev.irq_enabled = 0; now = *restore;
    printf("v3.3 vblank: WAIT_VBLANK refusals, RELATIVE/ABSOLUTE/NEXTONMISS, poll seam, 3 s bound, SECONDARY/HIGH_CRTC, "
           "events delivered/released/refused, MODESET_CTL, redundant-IRQ filter PASS\n");
}
int main(void)
{
    port.io = &io; INIT_LIST_HEAD(&port.works); port.start_ns = now;
    ciuki_nv_enter(&port);
    dev.driver = &driver; port.dev = &dev; channel.dev = &dev; INIT_LIST_HEAD(&channel.nvsw.flip);
    u64 rng = 0x9e3779b97f4a7c15ULL;
    for (unsigned i = 0; i < 1024; i++) {
        rng = rng * 6364136223846793005ULL + 1;
        u64 numerator = rng;
        rng = rng * 6364136223846793005ULL + 1;
        u64 denominator = rng | 1;
        CHECK(div64_u64(numerator, denominator) == numerator / denominator);
        CHECK(div64_u64(numerator, 1) == numerator);
    }
    u8 *old = kmalloc(16, GFP_KERNEL); CHECK(old);
    for (unsigned i = 0; i < 16; i++) old[i] = i;
    fail_at = calls + 1; CHECK(!krealloc(old, 64, GFP_KERNEL)); fail_at = 0;
    u8 *grown = krealloc(old, 64, GFP_KERNEL); CHECK(grown);
    for (unsigned i = 0; i < 16; i++) CHECK(grown[i] == i);
    CHECK(krealloc(grown, 8, GFP_KERNEL) == grown); kfree(grown); CHECK(!live);
    struct idr ids; int id = -1; idr_init(&ids);
    fail_at = calls + 1;
    CHECK(idr_get_new_above(&ids, &dev, 1, &id) == -ENOMEM && !ids.slot);
    fail_at = 0; CHECK(!idr_get_new_above(&ids, &dev, 1, &id) && id == 1);
    idr_remove(&ids, id); CHECK(!live);
    drm_mode_config_init(&dev);
    struct drm_crtc crtc = {0}; struct drm_connector connector = {0}; struct drm_encoder encoder = {0};
    struct drm_framebuffer fb[2] = {{0}};
    drm_crtc_init(&dev, &crtc, &crtc_funcs);
    drm_encoder_init(&dev, &encoder, &encoder_funcs, DRM_MODE_ENCODER_DAC);
    drm_connector_init(&dev, &connector, &connector_funcs, DRM_MODE_CONNECTOR_VGA);
    CHECK(!drm_mode_connector_attach_encoder(&connector, &encoder));
    CHECK(!drm_sysfs_connector_add(&connector)); CHECK(drm_sysfs_connector_add(&connector) == -EBUSY);
    u32 generation = dev.hotplug_generation; drm_sysfs_hotplug_event(&dev); CHECK(dev.hotplug_generation != generation);
    CHECK(dev.mode_config.num_crtc == 1 && dev.mode_config.num_encoder == 1 && dev.mode_config.num_connector == 1);
    CHECK(drm_mode_object_find(&dev, crtc.base.id, DRM_MODE_OBJECT_CRTC) == &crtc.base);
    CHECK(!drm_mode_object_find(&dev, crtc.base.id, DRM_MODE_OBJECT_CONNECTOR));
    struct drm_property *p = drm_property_create(&dev, DRM_MODE_PROP_RANGE, "test range", 2);
    CHECK(p); p->values[0] = 1; p->values[1] = 255;
    drm_connector_attach_property(&connector, p, 37);
    u64 value = 0; CHECK(!drm_connector_property_get_value(&connector, p, &value) && value == 37);
    CHECK(!drm_connector_property_set_value(&connector, p, 42));
    CHECK(!drm_connector_property_get_value(&connector, p, &value) && value == 42);
    /* Synthetic freely distributable EDID 1.3 with a standard 640x480 mode. */
    memset(edid_bytes, 0, sizeof(edid_bytes)); memset(edid_bytes + 1, 0xff, 6);
    edid_bytes[8] = 0x4c; edid_bytes[9] = 0x2d; edid_bytes[18] = 1; edid_bytes[19] = 3;
    edid_bytes[35] = 1 << 5;
    for (unsigned i = 38; i < 54; i++) edid_bytes[i] = 1;
    for (unsigned i = 0; i < 127; i++) edid_bytes[127] -= edid_bytes[i];
    struct i2c_adapter ddc = {.algo = &ddc_algo, .registered = true};
    struct edid *edid = drm_get_edid(&connector, &ddc);
    CHECK(edid && ddc_reads && drm_edid_is_valid(edid));
    CHECK(drm_add_edid_modes(&connector, edid) > 0);
    CHECK(!drm_mode_connector_update_edid_property(&connector, edid));
    CHECK(connector.edid_blob_ptr && connector.edid_blob_ptr->length == EDID_LENGTH);
    kfree(edid);
    edid_bytes[12] ^= 1; CHECK(!drm_edid_is_valid((struct edid *)edid_bytes));
    CHECK(!drm_mode_connector_update_edid_property(&connector, NULL));
    CHECK(!connector.edid_blob_ptr);
    edid_bytes[12] ^= 1;
    drm_connector_helper_add(&connector, &connector_helpers);
    dev.mode_config.max_width = dev.mode_config.max_height = 4096;
    struct linuxdrm_kms_output output;
    struct { struct linuxdrm_kms_mode mode; u32 guard; } snapshot = {.guard = 0xa55aa55a};
    CHECK(!ciuki_nv_kms_output(&dev, 0, &output, &snapshot.mode, 1));
    CHECK(output.connector_id == connector.base.id && output.connector_type == DRM_MODE_CONNECTOR_VGA);
    CHECK(output.status == connector_status_connected && output.modes == 1);
    /* v3.3 drm_edid_modes.h's established timing uses 25.2 MHz. */
    CHECK(snapshot.mode.hdisplay == 640 && snapshot.mode.vdisplay == 480 && snapshot.mode.clock == 25200);
    CHECK(snapshot.mode.vrefresh == 60 && snapshot.guard == 0xa55aa55a);
    CHECK(!ciuki_nv_kms_output(&dev, 0, &output, NULL, 0) && output.modes == 1);
    CHECK(ciuki_nv_kms_output(&dev, 1, &output, NULL, 0) == -ENOENT);
    CHECK(ciuki_nv_kms_output(&dev, 0, &output, NULL, 1) == -EINVAL);
    CHECK(drm_vblank_init(&dev, 3) == -EINVAL); CHECK(!drm_vblank_init(&dev, 2));
    CHECK(!drm_handle_vblank(&dev, 0) && !drm_vblank_count(&dev, 0));
    refuse_enable = 1; CHECK(drm_vblank_get(&dev, 0) == -EIO && !dev.vblank_refs[0]);
    refuse_enable = 0; CHECK(!drm_vblank_get(&dev, 0)); CHECK(drm_handle_vblank(&dev, 0));
    CHECK(drm_vblank_count(&dev, 0) == 1 && !drm_vblank_count(&dev, 1));
    drm_vblank_pre_modeset(&dev, 0); drm_vblank_pre_modeset(&dev, 0); CHECK(dev.vblank_refs[0] == 2);
    drm_vblank_post_modeset(&dev, 0); drm_vblank_post_modeset(&dev, 0); CHECK(dev.vblank_refs[0] == 1);
    drm_vblank_put(&dev, 0); CHECK(!dev.vblank_refs[0] && dev.vblank_enabled[0]);
    /* drm_irq.c 1323-1330: an interrupt within 1 ms of the last counted
     * one is redundant (counted once). */
    u64 saved_now = now;
    CHECK(drm_handle_vblank(&dev, 0) && drm_vblank_count(&dev, 0) == 1);
    now += 16683000ULL;
    dev.vblank_sequence[0] = UINT32_MAX; CHECK(drm_handle_vblank(&dev, 0) && !drm_vblank_count(&dev, 0));
    CHECK(!drm_handle_vblank(&dev, -1) && drm_vblank_get(&dev, 2) == -EINVAL);
    crtc.hwmode.clock = 25175; crtc.hwmode.crtc_htotal = 800; crtc.hwmode.crtc_vtotal = 525;
    drm_calc_timestamping_constants(&crtc); CHECK(crtc.pixeldur_ns == 39 && crtc.linedur_ns == 31777 && crtc.framedur_ns == 16682925);
    crtc.hwmode.flags = DRM_MODE_FLAG_INTERLACE; drm_calc_timestamping_constants(&crtc); CHECK(crtc.pixeldur_ns == 19);
    for (unsigned i = 0; i < 2; i++) { CHECK(!drm_framebuffer_init(&dev, &fb[i], &fb_funcs)); fb[i].width = 640; fb[i].height = 480; }
    crtc.fb = &fb[0];
    struct drm_minor minor = {.dev = &dev};
    struct drm_file file = {.minor = &minor, .event_space = 4096}; INIT_LIST_HEAD(&file.event_list); INIT_LIST_HEAD(&file.fbs);
    struct file filp = {.private_data = &file};
    wait_vblank_cases(&file, &filp, &saved_now);
    /* SETCRTC's mode is a temporary passed to set_config, never an owned
     * mode-list entry. Check allocation refusal and both return paths. */
    u32 connector_id = connector.base.id;
    struct drm_mode_crtc modeset = {.crtc_id = crtc.base.id, .fb_id = fb[0].base.id,
        .set_connectors_ptr = (uintptr_t)&connector_id, .count_connectors = 1, .mode_valid = 1,
        .mode = {.clock = 25200, .hdisplay = 640, .hsync_start = 656, .hsync_end = 752, .htotal = 800,
                 .vdisplay = 480, .vsync_start = 490, .vsync_end = 492, .vtotal = 525}};
    unsigned before_modeset = live;
    fail_at = calls + 1;
    CHECK(drm_mode_setcrtc(&dev, &modeset, &file) == -ENOMEM && live == before_modeset);
    fail_at = 0;
    ciuki_nv_window(&connector_id, sizeof(connector_id), 0);
    CHECK(!drm_mode_setcrtc(&dev, &modeset, &file) && live == before_modeset);
    connector_id = UINT32_MAX;
    CHECK(drm_mode_setcrtc(&dev, &modeset, &file) == -EINVAL && live == before_modeset);
    ciuki_nv_windows_clear();
    printf("v3.3 SETCRTC: temporary mode allocation refusal, success/error cleanup, no leaked mode ID PASS\n");
    struct drm_mode_crtc_page_flip req = {.crtc_id = crtc.base.id, .fb_id = fb[1].base.id,
        .flags = DRM_MODE_PAGE_FLIP_EVENT, .user_data = 0x123456789abcdef0ULL};
    CHECK(!drm_mode_page_flip_ioctl(&dev, &req, &file));
    CHECK(!drm_poll(&filp, NULL) && file.event_space == 4096 - sizeof(struct drm_event_vblank));
    struct nouveau_page_flip_state state;
    CHECK(!nouveau_finish_page_flip(&channel, &state)); CHECK(state.event && drm_poll(&filp, NULL));
    struct drm_event_vblank event = {0};
    ciuki_nv_window(&event, sizeof(event), 1);
    CHECK(drm_read(&filp, (char *)&event, sizeof(event) - 1, NULL) == -EAGAIN);
    ciuki_nv_windows_clear(); CHECK(drm_read(&filp, (char *)&event, sizeof(event), NULL) == -EFAULT);
    CHECK(drm_poll(&filp, NULL)); ciuki_nv_window(&event, sizeof(event), 1);
    CHECK(drm_read(&filp, (char *)&event, sizeof(event), NULL) == sizeof(event));
    CHECK(event.base.type == DRM_EVENT_FLIP_COMPLETE && event.user_data == req.user_data && event.tv_sec == 12 && event.tv_usec == 345678);
    CHECK(file.event_space == 4096 && !drm_poll(&filp, NULL));
    CHECK(nouveau_finish_page_flip(&channel, NULL) == -EINVAL);
    flip_error = 1; CHECK(drm_mode_page_flip_ioctl(&dev, &req, &file) == -EBUSY && file.event_space == 4096);
    req.flags = 0; CHECK(drm_mode_page_flip_ioctl(&dev, &req, &file) == -EBUSY && file.event_space == 4096);
    req.flags = DRM_MODE_PAGE_FLIP_EVENT;
    flip_error = 0; fail_at = calls + 1;
    CHECK(drm_mode_page_flip_ioctl(&dev, &req, &file) == -ENOMEM && file.event_space == 4096); fail_at = 0;
    CHECK(!drm_mode_page_flip_ioctl(&dev, &req, &file)); CHECK(!nouveau_finish_page_flip(&channel, NULL));
    ciuki_nv_events_release(&file); CHECK(list_empty(&file.event_list));
    struct drm_nouveau_private priv = {0};
    dev.dev_private = &priv; priv.engine.fifo.channels = 1; priv.channels.ptr[0] = &channel;
    CHECK(!drm_mode_page_flip_ioctl(&dev, &req, &file));
    ciuki_nv_events_release(&file);
    CHECK(!nouveau_finish_page_flip(&channel, &state) && !state.event);
    CHECK(!drm_poll(&filp, NULL)); dev.dev_private = NULL;
    /* drm_vblank_cleanup destroys an event no file took (drm_irq.c). */
    struct pci_dev line = {.irq = 11};
    dev.pdev = &line; dev.irq_enabled = 1;
    union drm_wait_vblank left = {.request = {.type = _DRM_VBLANK_RELATIVE | _DRM_VBLANK_EVENT, .sequence = 9}};
    unsigned before_left = live;
    CHECK(!drm_wait_vblank(&dev, &left, &file) && live == before_left + 1 && !list_empty(&dev.vblank_event_list));
    drm_vblank_cleanup(&dev); CHECK(disables == 2 && !dev.num_crtcs && enables == 3 && live == before_left);
    dev.pdev = NULL; dev.irq_enabled = 0;
    crtc.fb = NULL; for (unsigned i = 0; i < 2; i++) drm_framebuffer_cleanup(&fb[i]);
    drm_mode_config_cleanup(&dev);
    for (unsigned i = 0; i < ARRAY_SIZE(dev.published_connectors); i++) CHECK(!dev.published_connectors[i]);
    acpi_services();
    CHECK(!live && !port.allocations);
    printf("v3.3 KMS: objects/properties, EDID+I2C, vblank/modeset, original flip completion, event read/fault/close, clean lifetime PASS\n");
    return 0;
}
