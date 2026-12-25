/* SPDX-License-Identifier: MIT
 * Production v3.3 encoder objects and their device-scoped I2C services. */
#include "port.h"
#include "drm_encoder_slave.h"
#include "drm_crtc_helper.h"
#include "drm_edid.h"
extern void *malloc(size_t);
extern void free(void *);
extern int printf(const char *, ...);
extern void abort(void);
extern int fflush(void *);
#define CHECK(c) do { if (!(c)) { printf("FAIL line %u: %s\n", __LINE__, #c); fflush(NULL); abort(); } } while (0)
static unsigned live, calls, fail_at, transfers, writes;
static u64 now;
static struct ciuki_nv_port port;
static struct drm_device dev;
static struct drm_driver driver;
static u8 registers[128][256], selected[128];
static int bus_error;
static bool slave_present;
static void *alloc(void *ctx, size_t bytes)
{ (void)ctx; if (++calls == fail_at) return NULL; void *p = malloc(bytes); if (p) live++; return p; }
static void release(void *ctx, void *p) { (void)ctx; if (p) { CHECK(live); live--; free(p); } }
static u64 clock_ns(void *ctx) { (void)ctx; return now += 1000000; }
static const struct nv_mesa_io io = {.alloc = alloc, .free = release, .now_ns = clock_ns};
static int xfer(struct i2c_adapter *a, struct i2c_msg *msgs, int count)
{
    (void)a; transfers++;
    if (bus_error) return bus_error;
    for (int i = 0; i < count; i++) {
        struct i2c_msg *m = &msgs[i];
        if (m->addr != 0x75 && m->addr != 0x38 && !(slave_present && m->addr == 0x39)) return -ENXIO;
        CHECK(m->len <= 2);
        if (m->flags & I2C_M_RD) {
            CHECK(m->len == 1); m->buf[0] = registers[m->addr][selected[m->addr]];
        } else if (m->len) {
            selected[m->addr] = m->buf[0];
            if (m->len == 2) { registers[m->addr][m->buf[0]] = m->buf[1]; writes++; }
        }
    }
    return count;
}
static const struct i2c_algorithm algo = {.master_xfer = xfer};
static void init(void)
{
    CHECK(!live && !port.allocations);
    memset(&port, 0, sizeof(port)); memset(&dev, 0, sizeof(dev));
    port.io = &io; port.dev = &dev; dev.driver = &driver;
    INIT_LIST_HEAD(&port.works); ciuki_nv_enter(&port);
}
static void connector_destroy(struct drm_connector *c) { drm_connector_cleanup(c); }
static const struct drm_connector_funcs connector_funcs = {.destroy = connector_destroy};
static void id_failures(void)
{
    for (unsigned kind = 0; kind < 9; kind++) {
        init(); drm_mode_config_init(&dev); CHECK(!dev.kms_init_error);
        struct drm_connector connector = {0};
        drm_connector_init(&dev, &connector, &connector_funcs, DRM_MODE_CONNECTOR_VGA);
        struct edid edid = {0};
        if (kind == 8) CHECK(!drm_mode_connector_update_edid_property(&connector, &edid));
        struct idr *ids = &dev.mode_config.crtc_idr;
        for (int id = 1; id < ids->size; id++)
            if (!ids->slot[id]) { int inserted; CHECK(!idr_get_new_above(ids, &port, id, &inserted) && inserted == id); }
        unsigned before = live;
        fail_at = calls + (kind == 0 || kind == 7 ? 2 : kind == 1 ? 3 : 1);
        if (kind == 0) CHECK(!drm_mode_create(&dev));
        if (kind == 1) CHECK(!drm_property_create(&dev, DRM_MODE_PROP_RANGE, "id refusal", 2));
        if (kind == 2) { struct drm_framebuffer fb = {0}; CHECK(drm_framebuffer_init(&dev, &fb, NULL) == -ENOMEM); }
        if (kind == 3) { struct drm_plane plane = {0}; CHECK(drm_plane_init(&dev, &plane, 1, NULL, NULL, 0, false) == -ENOMEM); }
        if (kind == 4) {
            struct drm_crtc crtc = {0}; drm_crtc_init(&dev, &crtc, NULL);
            CHECK(dev.kms_init_error == -ENOMEM && !crtc.base.id); drm_crtc_cleanup(&crtc);
        }
        if (kind == 5) {
            struct drm_encoder enc = {0}; drm_encoder_init(&dev, &enc, NULL, DRM_MODE_ENCODER_DAC);
            CHECK(dev.kms_init_error == -ENOMEM && !enc.base.id); drm_encoder_cleanup(&enc);
        }
        if (kind == 6) {
            struct drm_connector extra = {0}; drm_connector_init(&dev, &extra, &connector_funcs, DRM_MODE_CONNECTOR_VGA);
            CHECK(dev.kms_init_error == -ENOMEM && !extra.base.id); drm_connector_cleanup(&extra);
        }
        if (kind >= 7) {
            CHECK(drm_mode_connector_update_edid_property(&connector, &edid) == -ENOMEM);
            u64 value = 1;
            CHECK(!connector.edid_blob_ptr && !drm_connector_property_get_value(&connector, dev.mode_config.edid_property, &value) && !value);
        }
        fail_at = 0;
        CHECK(live == before - (kind == 8 ? 1u : 0u));
        for (int id = 1; id < ids->size; id++) if (ids->slot[id] == &port) idr_remove(ids, id);
        drm_mode_config_cleanup(&dev); CHECK(!live && !port.allocations);
    }
    printf("v3.3 KMS: mode/property/framebuffer/plane/CRTC/encoder/connector/blob ID refusals and EDID allocation refusal unwind PASS\n");
}
static void properties(void)
{
    unsigned stops = 0;
    for (unsigned point = 1; point < 300; point++) {
        init(); calls = 0; fail_at = point;
        drm_mode_config_init(&dev);
        int ret = dev.kms_init_error;
        if (!ret) ret = drm_mode_create_scaling_mode_property(&dev);
        if (!ret) ret = drm_mode_create_dvi_i_properties(&dev);
        char *norms[] = {"PAL", "NTSC"};
        if (!ret) ret = drm_mode_create_tv_properties(&dev, 2, norms);
        if (!ret) ret = drm_mode_create_dithering_property(&dev);
        if (!ret) ret = drm_mode_create_dirty_info_property(&dev);
        bool injected = calls >= point;
        CHECK(!injected || ret == -ENOMEM);
        fail_at = 0; drm_mode_config_cleanup(&dev);
        CHECK(!live && !port.allocations);
        if (!injected) { CHECK(!ret); break; }
        stops++;
    }
    CHECK(stops > 60);
    printf("v3.3 KMS: %u property allocation/ID/enum refusal points unwind without leaks PASS\n", stops);
}
static void encoder(const char *name, u16 address, bool dual)
{
    init(); CHECK(!ciuki_nv_i2c_init(&port));
    struct i2c_adapter adapter = {.algo = &algo};
    CHECK(!i2c_add_adapter(&adapter) && i2c_add_adapter(&adapter) == -EBUSY);
    drm_mode_config_init(&dev); CHECK(!dev.kms_init_error);
    struct drm_connector connector = {0};
    drm_connector_init(&dev, &connector, &connector_funcs, DRM_MODE_CONNECTOR_TV);
    CHECK(!dev.kms_init_error);
    struct drm_crtc crtc = {.mode = {.clock = dual ? 200000 : 65000}};
    struct drm_encoder_slave enc = {0}; enc.base.dev = &dev; enc.base.crtc = &crtc;
    struct i2c_board_info info = {.addr = address}; strncpy(info.type, name, sizeof(info.type));
    slave_present = dual;
    CHECK(!request_module("%s%s", "i2c:", name));
    CHECK(request_module("i2c:missing") == -ENODEV);
    CHECK(!drm_i2c_encoder_init(&dev, &enc, &adapter, &info));
    CHECK(enc.slave_funcs && enc.bus_priv && enc.slave_priv);
    CHECK(!i2c_new_device(&adapter, &info)); /* address already claimed */
    CHECK(!enc.slave_funcs->create_resources(&enc.base, &connector));
    enc.slave_funcs->save(&enc.base);
    enc.slave_funcs->dpms(&enc.base, DRM_MODE_DPMS_OFF);
    enc.slave_funcs->restore(&enc.base);
    int modes = enc.slave_funcs->get_modes(&enc.base, &connector);
    if (address == 0x75) {
        CHECK(modes > 0);
        struct drm_display_mode *mode = list_first_entry(&connector.probed_modes, struct drm_display_mode, head);
        struct drm_display_mode adjusted = *mode;
        CHECK(enc.slave_funcs->mode_fixup(&enc.base, mode, &adjusted));
        enc.slave_funcs->mode_set(&enc.base, mode, &adjusted);
    } else {
        struct drm_display_mode mode = {.clock = dual ? 200000 : 65000};
        CHECK(enc.slave_funcs->mode_valid(&enc.base, &mode) == MODE_OK);
        enc.slave_funcs->mode_set(&enc.base, &mode, &mode);
    }
    enc.slave_funcs->dpms(&enc.base, DRM_MODE_DPMS_ON);
    CHECK(writes && transfers);
    enc.slave_funcs->destroy(&enc.base); CHECK(!enc.bus_priv);
    CHECK(list_empty(&adapter.clients));
    i2c_del_adapter(&adapter); i2c_del_adapter(&adapter);
    CHECK(!i2c_new_device(&adapter, &info));
    drm_mode_config_cleanup(&dev); ciuki_nv_i2c_fini(&port);
    CHECK(!live && !port.allocations);
}
static void failures(void)
{
    for (unsigned point = 1; point < 8; point++) {
        init(); CHECK(!ciuki_nv_i2c_init(&port));
        struct i2c_adapter adapter = {.algo = &algo}; CHECK(!i2c_add_adapter(&adapter));
        struct drm_encoder_slave enc = {0}; enc.base.dev = &dev;
        struct i2c_board_info info = {I2C_BOARD_INFO("sil164", 0x38)};
        calls = 0; fail_at = point;
        int ret = drm_i2c_encoder_init(&dev, &enc, &adapter, &info);
        fail_at = 0;
        if (!ret) enc.slave_funcs->destroy(&enc.base);
        else CHECK(ret == -ENOMEM && !enc.bus_priv && !enc.slave_priv && !enc.slave_funcs);
        ciuki_nv_i2c_fini(&port); CHECK(!live && !port.allocations);
    }
    init(); CHECK(!ciuki_nv_i2c_init(&port));
    struct i2c_adapter adapter = {.algo = &algo}; CHECK(!i2c_add_adapter(&adapter));
    struct i2c_board_info explicit = {I2C_BOARD_INFO("unbound", 0x03), .platform_data = &dev};
    struct i2c_client *reserved = i2c_new_device(&adapter, &explicit);
    CHECK(reserved && !reserved->driver && reserved->dev.platform_data == &dev);
    i2c_unregister_device(reserved);
    explicit.addr = 0; CHECK(!i2c_new_device(&adapter, &explicit));
    explicit.addr = 0x80; CHECK(!i2c_new_device(&adapter, &explicit));
    struct i2c_board_info info = {I2C_BOARD_INFO("sil164", 0x38)};
    bus_error = -ENXIO;
    struct i2c_client *c = i2c_new_device(&adapter, &info); CHECK(c && !c->driver);
    bus_error = 0; i2c_unregister_device(c);
    c = i2c_new_device(&adapter, &info); CHECK(c && c->driver);
    struct i2c_driver *bound = c->driver;
    i2c_del_driver(bound); CHECK(!c->driver);
    CHECK(!i2c_register_driver(NULL, bound) && c->driver == bound);
    ciuki_nv_i2c_fini(&port); CHECK(!live && !port.allocations);
}
static void resource_failures(void)
{
    unsigned stops = 0;
    for (unsigned point = 1; point < 200; point++) {
        init(); CHECK(!ciuki_nv_i2c_init(&port));
        struct i2c_adapter adapter = {.algo = &algo}; CHECK(!i2c_add_adapter(&adapter));
        drm_mode_config_init(&dev); CHECK(!dev.kms_init_error);
        struct drm_connector connector = {0};
        drm_connector_init(&dev, &connector, &connector_funcs, DRM_MODE_CONNECTOR_TV);
        struct drm_encoder_slave enc = {0}; enc.base.dev = &dev;
        struct i2c_board_info info = {I2C_BOARD_INFO("ch7006", 0x75)};
        CHECK(!drm_i2c_encoder_init(&dev, &enc, &adapter, &info));
        calls = 0; fail_at = point;
        int ret = enc.slave_funcs->create_resources(&enc.base, &connector);
        if (!ret) ret = enc.slave_funcs->get_modes(&enc.base, &connector);
        bool injected = calls >= point;
        CHECK(injected ? ret == -ENOMEM : ret > 0);
        fail_at = 0;
        enc.slave_funcs->destroy(&enc.base);
        drm_mode_config_cleanup(&dev); ciuki_nv_i2c_fini(&port);
        CHECK(!live && !port.allocations);
        if (!injected) break;
        stops++;
    }
    CHECK(stops > 40);
    printf("v3.3 CH7006: %u resource/property/mode allocation failures unwind without leaks PASS\n", stops);
}
int main(void)
{
    registers[0x75][0x25] = 0x20;
    for (unsigned a = 0x38; a <= 0x39; a++) { registers[a][0] = 1; registers[a][2] = 6; }
    properties(); id_failures(); encoder("ch7006", 0x75, false);
    encoder("sil164", 0x38, false); encoder("sil164", 0x38, true); failures(); resource_failures();
    printf("v3.3 I2C: original CH7006/SIL164 probes, resources/modes/power/save/restore, dual link, refusal, rebind, clean lifetime PASS\n");
    return 0;
}
