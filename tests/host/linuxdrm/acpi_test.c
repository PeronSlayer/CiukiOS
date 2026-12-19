/* SPDX-License-Identifier: GPL-2.0-only
 * fx-intelops final round: the layer's ACPI services (linuxdrm/acpi.c) on
 * the test platform (linuxdrm_test.c): memremap of firmware memory through
 * firmware_map (kernel/iomem.c memremap, v6.1.100 71-160), the ACPI
 * notifier chain fed by linuxdrm_acpi_event (drivers/acpi/event.c 25-50 on
 * kernel/notifier.c 22-94: priority order, NOTIFY_STOP_MASK, -ENOENT), its
 * bounded queue, and video_detect.c's backlight type over the facts. */
#include "port.h"
#define CHECK(c) do { if (!(c)) return -__LINE__; } while (0)

#define NVS_BASE 0x3f000000u
static unsigned char nvs[3 * 4096];
static unsigned fw_maps, fw_unmaps;
static void *fw_last;
static size_t fw_last_bytes;
unsigned ciuki_acpi_facts;
void *ciuki_fw_map(void *ctx, linuxdrm_u64 physical, size_t bytes)
{
    (void)ctx;
    if (physical < NVS_BASE || physical + bytes > NVS_BASE + sizeof(nvs)) return NULL;
    fw_maps++;
    return nvs + (physical - NVS_BASE);
}
void ciuki_fw_unmap(void *ctx, void *mapping, size_t bytes)
{
    (void)ctx;
    fw_unmaps++;
    fw_last = mapping;
    fw_last_bytes = bytes;
}
unsigned ciuki_acpi_video(void *ctx) { (void)ctx; return ciuki_acpi_facts; }

struct sub {
    struct notifier_block nb;
    unsigned calls;
    int answer, order;
    char cls[20], bus[8];
    u32 type, data;
};
static int order_seq;
static int sub_call(struct notifier_block *nb, unsigned long val, void *data)
{
    struct sub *s = container_of(nb, struct sub, nb);
    const struct acpi_bus_event *e = data;
    (void)val;
    s->calls++;
    memcpy(s->cls, e->device_class, sizeof(s->cls));
    memcpy(s->bus, e->bus_id, sizeof(s->bus));
    s->type = e->type;
    s->data = e->data;
    s->order = ++order_seq;
    return s->answer;
}

int ciuki_acpi_tests(void)
{
    /* memremap(MEMREMAP_WB) outside every owner BAR: the platform's
     * firmware_map; refused ranges and no flags give NULL. */
    void *a = memremap(NVS_BASE + 0x10, 0x2000, MEMREMAP_WB);
    CHECK(a == nvs + 0x10 && fw_maps == 1);
    CHECK(!memremap(0x10000000u, 0x1000, MEMREMAP_WB) && fw_maps == 1);
    CHECK(!memremap(NVS_BASE, 0x1000, 0) && !memremap(NVS_BASE, 0, MEMREMAP_WB));
    memunmap(a);
    CHECK(fw_unmaps == 1 && fw_last == a && fw_last_bytes == 0x2000);
    memunmap(NULL);
    CHECK(fw_unmaps == 1);
    /* Eight live firmware mappings; a ninth is refused, nothing mapped. */
    void *m[8];
    for (unsigned i = 0; i < 8; i++) { m[i] = memremap(NVS_BASE + i * 16, 16, MEMREMAP_WB); CHECK(m[i]); }
    CHECK(!memremap(NVS_BASE + 0x200, 16, MEMREMAP_WB) && fw_maps == 9);
    for (unsigned i = 0; i < 7; i++) memunmap(m[i]);
    CHECK(fw_unmaps == 8);
    /* What a module leaves mapped is given back at its unbind. */
    ldrm_acpi_release();
    CHECK(fw_unmaps == 9 && fw_last == m[7]);

    /* The notifier chain. */
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENODEV);   /* no notifier */
    struct sub hi = { .nb = { .notifier_call = sub_call, .priority = 1 }, .answer = NOTIFY_OK };
    struct sub lo = { .nb = { .notifier_call = sub_call }, .answer = NOTIFY_DONE };
    CHECK(!register_acpi_notifier(&lo.nb) && !register_acpi_notifier(&hi.nb));
    CHECK(linuxdrm_acpi_event(NULL, "x", 1, 0) == -EINVAL && linuxdrm_acpi_event("", "x", 1, 0) == -EINVAL);
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x80, 7));
    CHECK(!hi.calls && !lo.calls);                                   /* queued until the owner's next point */
    ldrm_run_deferred();
    CHECK(hi.calls == 1 && lo.calls == 1 && hi.order < lo.order);   /* higher priority first */
    CHECK(!strcmp(lo.cls, "video") && !strcmp(lo.bus, "VID_") && lo.type == 0x80 && lo.data == 7);
    hi.answer = NOTIFY_BAD;                                          /* NOTIFY_STOP_MASK ends the walk */
    CHECK(!linuxdrm_acpi_event("video", "LCD0", 0x86, 0));
    ldrm_run_deferred();
    CHECK(hi.calls == 2 && lo.calls == 1 && hi.type == 0x86);
    hi.answer = NOTIFY_OK;
    /* The queue keeps LINUXDRM_ACPI_EVENTS; the next is dropped. Names are
     * cut to the record's fields (acpi_device_class 20, acpi_bus_id 8). */
    for (unsigned i = 0; i < LINUXDRM_ACPI_EVENTS; i++)
        CHECK(!linuxdrm_acpi_event("a-class-name-longer-than-twenty", "LONGBUSID", 0x81 + i, i));
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENOSPC);
    ldrm_run_deferred();
    CHECK(hi.calls == 2 + LINUXDRM_ACPI_EVENTS && lo.calls == 1 + LINUXDRM_ACPI_EVENTS);
    CHECK(!strcmp(lo.cls, "a-class-name-longer") && !strcmp(lo.bus, "LONGBUS") &&
          lo.type == 0x81 + LINUXDRM_ACPI_EVENTS - 1);
    unsigned queued, delivered, dropped, vetoed;
    ldrm_acpi_stats(&queued, &delivered, &dropped, &vetoed);
    CHECK(queued == 2 + LINUXDRM_ACPI_EVENTS && delivered == queued && dropped == 1 && vetoed == 1);
    CHECK(!unregister_acpi_notifier(&hi.nb) && unregister_acpi_notifier(&hi.nb) == -ENOENT);
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x80, 0));
    ldrm_run_deferred();
    CHECK(hi.calls == 2 + LINUXDRM_ACPI_EVENTS && lo.calls == 2 + LINUXDRM_ACPI_EVENTS);
    /* A notifier the module left registered is removed at its unbind, and
     * an event still queued for it is dropped, not delivered later. */
    CHECK(!linuxdrm_acpi_event("video", "VID_", 0x81, 0));
    ldrm_acpi_release();
    CHECK(linuxdrm_acpi_event("video", "VID_", 0x80, 0) == -ENODEV);
    ldrm_run_deferred();
    CHECK(lo.calls == 2 + LINUXDRM_ACPI_EVENTS);
    ldrm_acpi_stats(&queued, &delivered, &dropped, &vetoed);
    CHECK(queued == 4 + LINUXDRM_ACPI_EVENTS && delivered == queued - 1 && dropped == 2);

    /* video_detect.c: ACPI video when the firmware has a backlight output
     * (and native is not preferred), native once a native driver asked,
     * vendor otherwise; Windows 8 firmware prefers native. */
    bool autodetect = false;
    ciuki_acpi_facts = 0;
    CHECK(ldrm_acpi_video_get_backlight_type(false, &autodetect) == 2 && autodetect);   /* vendor */
    ciuki_acpi_facts = LINUXDRM_ACPI_VIDEO_BACKLIGHT;
    CHECK(ldrm_acpi_video_get_backlight_type(false, NULL) == 1);                        /* video */
    CHECK(ldrm_acpi_video_get_backlight_type(true, NULL) == 1);                         /* video, native asked */
    ciuki_acpi_facts = LINUXDRM_ACPI_VIDEO_BACKLIGHT | LINUXDRM_ACPI_OSI_WIN8;
    CHECK(ldrm_acpi_video_get_backlight_type(false, NULL) == 3);                        /* native preferred */
    ciuki_acpi_facts = 0;
    CHECK(ldrm_acpi_video_get_backlight_type(false, NULL) == 3);                        /* native */
    return 0;
}
