/* G30 system tools models against synthetic inventories and counters.
 * SPDX-License-Identifier: MIT */
#include "systools.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static struct ciuki_devices_info info;
static struct si_tree tree;
static struct sm_monitor mon;
static struct dc_store store, loaded;
static struct st_store sched, sched2;
static char text[8192];

static struct ciuki_device_record *dev(unsigned i, uint32_t id, unsigned cls, unsigned state, const char *name, const char *driver)
{
    struct ciuki_device_record *d = &info.devices[i];
    memset(d, 0, sizeof(*d));
    d->id = id; d->class_id = cls; d->state = state;
    snprintf(d->name, sizeof(d->name), "%s", name); snprintf(d->driver, sizeof(d->driver), "%s", driver);
    if (i >= info.count) info.count = i + 1;
    return d;
}
static void res(struct ciuki_device_record *d, unsigned type, uint64_t start, uint64_t end)
{ d->resources[d->resource_count++] = (struct ciuki_device_resource){ .type = type, .start = start, .end = end }; }

static void test_sysinfo(void)
{
    memset(&info, 0, sizeof(info));
    info.version = CIUKI_DEVICES_VERSION; info.size = sizeof(info);
    snprintf(info.cpu_brand, sizeof(info.cpu_brand), "Pentium III"); info.cpu_family = 6;
    struct ciuki_device_record *a = dev(0, 1, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_READY, "AC97 audio", "ac97");
    res(a, CIUKI_RESOURCE_IO, 0xd000, 0xd100); res(a, CIUKI_RESOURCE_IRQ, 11, 12);
    struct ciuki_device_record *b = dev(1, 2, CIUKI_DEVICE_NETWORK, CIUKI_DEVICE_QUARANTINED, "NE2000", "");
    snprintf(b->reason, sizeof(b->reason), "no driver"); res(b, CIUKI_RESOURCE_IRQ, 11, 12); res(b, CIUKI_RESOURCE_IO, 0xd0f0, 0xd110);
    dev(2, 3, CIUKI_DEVICE_SYSTEM, CIUKI_DEVICE_READY, "Timer", "pit");
    info.driver_count = 1; snprintf(info.drivers[0].name, sizeof(info.drivers[0].name), "ac97"); snprintf(info.drivers[0].build, sizeof(info.drivers[0].build), "b1");
    struct si_input in = { .devices = &info, .memory_total_kib = 131072, .memory_free_kib = 90000, .processes = 7, .user_free_pct = 80, .gdi_free_pct = 64 };
    si_build(&tree, &in);
    assert(!tree.overflow && tree.conflicts == 1);               /* I/O d0f0-d100 overlaps; IRQ 11 is sharing */
    int c = si_find(&tree, "Conflicts/Sharing"); assert(c >= 0 && si_children(&tree, c) == 3);
    assert(strstr(tree.n[c].value, "1 conflict(s), 1 shared IRQ(s)"));
    assert(si_find(&tree, "Hardware Resources") >= 0 && si_find(&tree, "Components") >= 0 && si_find(&tree, "Software Environment") >= 0);
    int p = si_find(&tree, "Problem Devices"); assert(p >= 0 && si_children(&tree, p) == 1 && strstr(tree.n[p].value, "1 device"));
    int n = si_find(&tree, "NE2000"); assert(n >= 0);
    assert(tree.n[si_find(&tree, "System resources")].value[0] == '6');
    assert(si_export(&tree, text, sizeof(text)) > 100 && strstr(text, "Pentium III"));
    assert(si_export(&tree, text, 20) == 0);
    in.devices = NULL; si_build(&tree, &in); assert(tree.conflicts == 0 && si_find(&tree, "No conflicts") < 0);
    /* disabling the card frees its resources: the conflict disappears */
    dc_init(&store);
    struct dc_result r; dc_apply(&store, b, DC_DISABLE, NULL, &r); assert(!r.error);
    struct ciuki_devices_info live = info;
    for (unsigned i = 0; i < live.count; i++) live.devices[i].resource_count = dc_resource_count(&store, &info.devices[i]);
    in.devices = &live; si_build(&tree, &in); assert(tree.conflicts == 0);
    /* two records of the same PCI function share its resources without being a conflict */
    struct ciuki_devices_info twin = info;
    for (unsigned k = 0; k < 2; k++) { struct ciuki_device_record *t = &twin.devices[k];
        t->vendor = 0x8086; t->device = 0x2415; t->bus = 0; t->slot = 4; t->function = 0; }
    in.devices = &twin; si_build(&tree, &in); assert(tree.conflicts == 0);
    c=si_find(&tree,"Conflicts/Sharing");assert(!si_children(&tree,c) && !strcmp(tree.n[c].value,"No conflicts"));
    res(dev(3,4,CIUKI_DEVICE_NETWORK,CIUKI_DEVICE_READY,"Independent","nic"),CIUKI_RESOURCE_IRQ,11,12);
    twin.devices[3]=info.devices[3];twin.count=4;
    si_build(&tree,&in);c=si_find(&tree,"Conflicts/Sharing");
    assert(si_children(&tree,c)==2 && strstr(tree.n[c].value,"1 shared IRQ(s)"));
    twin.count=3;
    twin.devices[1].function = 1; si_build(&tree, &in); assert(tree.conflicts == 1);
    /* A retained BAR base alone is not proof of overlapping ranges. */
    twin.devices[1].resources[1].flags=CIUKI_RESOURCE_UNKNOWN_SIZE;
    si_build(&tree,&in); assert(!tree.conflicts);
    /* Snapshot identities: three PS/2 views and a channel plus its two
     * drives all carry one controller's leases. Distinct channels still
     * conflict when their known ranges overlap. */
    memset(&info,0,sizeof(info)); in.devices=&info;
    for(unsigned k=0;k<6;k++) {
        unsigned id=k<3 ? 0x30001+k : k==3 ? 0x40000 : 0x40100+k-4;
        struct ciuki_device_record *v=dev(k,id,CIUKI_DEVICE_SYSTEM,CIUKI_DEVICE_READY,"Logical view",k<3 ? "i8042":"ata-pio");
        res(v,CIUKI_RESOURCE_IO,k<3 ? 0x60:0x1f0,k<3 ? 0x61:0x1f8);
        res(v,CIUKI_RESOURCE_IRQ,k<3 ? 1:14,k<3 ? 2:15);
        res(v,CIUKI_RESOURCE_IRQ,k<3 ? 1:14,k<3 ? 2:15); /* repeated lease */
    }
    si_build(&tree,&in); assert(!tree.conflicts && !tree.overflow);
    c=si_find(&tree,"Conflicts/Sharing");assert(!si_children(&tree,c) && !strcmp(tree.n[c].value,"No conflicts"));
    struct ciuki_device_record *independent=dev(6,7,CIUKI_DEVICE_NETWORK,CIUKI_DEVICE_READY,"Independent","nic");
    res(independent,CIUKI_RESOURCE_IRQ,1,2);
    si_build(&tree,&in);c=si_find(&tree,"Conflicts/Sharing");
    assert(si_children(&tree,c)==2 && strstr(tree.n[c].value,"1 shared IRQ(s)"));
    info.count=6;
    info.devices[5].id=0x40102; si_build(&tree,&in); assert(tree.conflicts==2);
    /* Dense IRQ sharing must remain readable and leave the tail categories
     * present. One row per participant, not N*(N-1)/2 pair rows. */
    memset(&info,0,sizeof(info));
    for(unsigned k=0;k<CIUKI_DEVICES_MAX;k++) {
        struct ciuki_device_record *v=dev(k,k+1,CIUKI_DEVICE_NETWORK,CIUKI_DEVICE_READY,"PCI network","nic");
        v->bus_type=CIUKI_BUS_PCI;v->slot=k;v->vendor=0x1234;v->device=0x5678;
        res(v,CIUKI_RESOURCE_IRQ,11,12);
        for(unsigned n=1;n<CIUKI_DEVICE_RESOURCES;n++)res(v,CIUKI_RESOURCE_IO,0x10000+k*0x100+n*16,0x10008+k*0x100+n*16);
    }
    si_build(&tree,&in);
    assert(!tree.conflicts && !tree.overflow && si_find(&tree,"Software Environment")>=0);
    c=si_find(&tree,"Conflicts/Sharing"); assert(si_children(&tree,c)==CIUKI_DEVICES_MAX);
    assert(strstr(tree.n[c].value,"0 conflict(s), 1 shared IRQ(s)"));
    /* Pathological true conflicts still report overflow without indexing
     * a failed category (-1), even at the full public inventory bound. */
    for(unsigned k=0;k<CIUKI_DEVICES_MAX;k++)
        for(unsigned n=1;n<CIUKI_DEVICE_RESOURCES;n++)info.devices[k].resources[n].start=0x100+n*16,info.devices[k].resources[n].end=0x108+n*16;
    si_build(&tree,&in);assert(tree.conflicts && tree.overflow);
    puts("PASS G30 System Information");
}
static void test_meter(void)
{
    struct rm_state s;
    rm_compute(&s, &(struct rm_sample){ 20, 100, 50, 100 });
    assert(s.user_free == 80 && s.gdi_free == 50 && s.system_free == 50 && s.level == RM_OK);
    rm_compute(&s, &(struct rm_sample){ 50, 100, 80, 100 }); assert(s.system_free == 20 && s.level == RM_LOW);
    rm_compute(&s, &(struct rm_sample){ 95, 100, 10, 100 }); assert(s.system_free == 5 && s.level == RM_CRITICAL);
    rm_compute(&s, &(struct rm_sample){ 200, 100, 0, 0 }); assert(s.user_free == 0 && s.gdi_free == 0 && s.level == RM_CRITICAL);
    rm_compute(&s, &(struct rm_sample){ 25, 100, 75, 100 });
    assert(rm_gfsr(&s, 0) == 25 && rm_gfsr(&s, 1) == 25 && rm_gfsr(&s, 2) == 75 && rm_gfsr(&s, 9) == 0);
    char tip[96]; rm_tooltip(tip, sizeof(tip), &s);
    assert(strstr(tip, "System Resources: 25%") && strstr(tip, "GDI Resources: 25%") && strstr(tip, "User Resources: 75%"));
    puts("PASS G30 Resource Meter");
}
static struct sm_raw raw(uint64_t total, uint64_t idle, uint64_t rd, uint64_t rx)
{
    return (struct sm_raw){ .total_ticks = total, .idle_ticks = idle, .disk_read_bytes = rd, .net_rx_packets = rx, .usable_pages = 1000,
        .free_pages = 400, .kheap_bytes = 2048000, .processes = 5, .threads = 9, .tick_hz = 1000,
        .have = (1u << SM_CPU_USAGE) | (1u << SM_MEM_FREE) | (1u << SM_MEM_USED) | (1u << SM_KHEAP) | (1u << SM_PROCESSES) | (1u << SM_THREADS) | (1u << SM_DISK_READ) };
}
static void test_monitor(void)
{
    sm_init(&mon);
    struct sm_raw first = raw(0, 0, 0, 0), second = raw(5000, 3750, 500000, 100);
    assert(mon.count == 1 && mon.items[0].counter == SM_CPU_USAGE && mon.interval_ms == 5000 && mon.chart == SM_LINE);
    assert(sm_add(&mon, SM_MEM_FREE, &first) == 0 && sm_add(&mon, SM_MEM_FREE, &first) == -EEXIST);
    assert(sm_add(&mon, SM_NET_RX, &first) == -ENODEV && sm_add(&mon, 99, &first) == -EINVAL);
    assert(sm_add(&mon, SM_DISK_READ, &first) == 0);
    assert(sm_set_interval(&mon, 0) == -EINVAL && sm_set_interval(&mon, 301) == -EINVAL && sm_set_interval(&mon, 1) == 0 && mon.interval_ms == 1000);
    assert(sm_set_chart(&mon, 3) == -EINVAL && sm_set_chart(&mon, SM_NUMERIC) == 0);
    size_t used = 0; char log[1024];
    assert(sm_log_header(&mon, log, sizeof(log), &used) == 0 && strstr(log, "\"Processor usage\",\"Free memory\",\"Bytes read/second\""));
    assert(sm_sample(&mon, &first, log, sizeof(log), &used) == 0 && mon.log_rows == 0);   /* baseline only */
    assert(sm_sample(&mon, &second, log, sizeof(log), &used) == 0 && mon.log_rows == 1);
    assert(mon.items[0].value == 25);                 /* 1250 busy of 5000 ticks */
    assert(mon.items[1].value == 1600 && mon.items[2].value == 100000);   /* 400 pages, 500000 B over 5 s */
    char f[64]; sm_format(&mon, 0, f, sizeof(f)); assert(!strcmp(f, "Processor usage: 25%"));
    sm_format(&mon, 2, f, sizeof(f)); assert(!strcmp(f, "Bytes read/second: 100000 B/s"));
    assert(mon.items[0].history[0] == 25 && mon.items[0].count == 1);
    assert(mon.items[2].history[0] == 100);           /* auto scale: first value is the peak */
    assert(strstr(log + strlen(log) - 40, "5,25,1600,100000"));
    /* counter wrap or a clock that went backwards never produces a huge rate */
    struct sm_raw back = raw(4000, 3000, 100, 0);
    assert(sm_sample(&mon, &back, log, sizeof(log), &used) == 0 && mon.items[2].value == 0);
    assert(sm_edit(&mon, SM_CPU_USAGE, 0xff00ff, 50) == 0 && mon.items[0].count == 0 && mon.items[0].color == 0xff00ff);
    assert(sm_remove(&mon, SM_MEM_FREE) == 0 && sm_remove(&mon, SM_MEM_FREE) == -ENOENT && mon.count == 2);
    for (int c = SM_MEM_FREE; mon.count < SM_CHART_ITEMS; c++) assert(sm_add(&mon, c, NULL) == 0 || sm_add(&mon, c, NULL) == -EEXIST);
    assert(mon.count == SM_CHART_ITEMS && sm_add(&mon, SM_NET_ERRORS, NULL) == -ENOSPC);
    /* a full log stops logging while the charts continue */
    char tiny[24]; size_t u2 = 0;
    assert(sm_log_header(&mon, tiny, sizeof(tiny), &u2) == -ENOSPC);   /* the header does not fit either */
    mon.logging = 1; u2 = 0;
    struct sm_raw later = raw(9000, 6000, 900, 0);
    assert(sm_sample(&mon, &later, tiny, sizeof(tiny), &u2) == -ENOSPC && !mon.logging && u2 == 0);
    for (unsigned i = 0; i < SM_HISTORY + 5; i++) { later.total_ticks += 1000; later.idle_ticks += 500; assert(sm_sample(&mon, &later, NULL, 0, NULL) == 0); }
    assert(mon.items[0].count == SM_HISTORY);
    assert(strlen(sm_explain(SM_NET_RX)) > 20 && !strcmp(sm_category(SM_DISK_READ), "File System") && !strcmp(sm_name(99), ""));
    puts("PASS G30 System Monitor");
}
static void test_devices(void)
{
    memset(&info, 0, sizeof(info)); info.count = 0;
    struct ciuki_device_record *snd = dev(0, 10, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_READY, "AC97", "ac97");
    struct ciuki_device_record *tim = dev(1, 11, CIUKI_DEVICE_SYSTEM, CIUKI_DEVICE_READY, "Timer", "pit");
    struct ciuki_device_record *hd = dev(2, 12, CIUKI_DEVICE_DISK, CIUKI_DEVICE_READY, "IDE", "ata");
    struct ciuki_device_record *gone = dev(3, 13, CIUKI_DEVICE_PORT, CIUKI_DEVICE_ABSENT, "COM3", "");
    struct ciuki_device_record *nic = dev(4, 14, CIUKI_DEVICE_NETWORK, CIUKI_DEVICE_FIRMWARE_FIRST, "RTL8139", "");
    res(snd, CIUKI_RESOURCE_IRQ, 5, 6);
    dc_init(&store);
    struct dc_result r;
    dc_apply(&store, tim, DC_DISABLE, NULL, &r); assert(r.error == -EPERM && dc_status_of(&store, 11) == DC_ACTIVE);
    dc_apply(&store, hd, DC_REMOVE, NULL, &r); assert(r.error == -EPERM && store.count == 0);
    dc_apply(&store, gone, DC_DISABLE, NULL, &r); assert(r.error == -ENODEV);
    dc_apply(&store, snd, 77, NULL, &r); assert(r.error == -EINVAL);
    dc_apply(&store, snd, DC_DISABLE, NULL, &r);
    assert(!r.error && r.needs_restart && r.warn && store.restart_needed && dc_status_of(&store, 10) == DC_DISABLED && dc_resource_count(&store, snd) == 0);
    dc_apply(&store, snd, DC_DISABLE, NULL, &r); assert(!r.error && !r.needs_restart && strstr(r.message, "already"));
    dc_apply(&store, snd, DC_ENABLE, NULL, &r); assert(!r.error && r.needs_restart && dc_status_of(&store, 10) == DC_ACTIVE && store.count == 0);
    dc_apply(&store, snd, DC_ENABLE, NULL, &r); assert(!r.error && !r.needs_restart && strstr(r.message, "already"));
    dc_apply(&store, nic, DC_DISABLE, NULL, &r); assert(!r.error && !r.needs_restart);       /* nothing running to stop */
    dc_apply(&store, snd, DC_REMOVE, NULL, &r); assert(!r.error && dc_status_of(&store, 10) == DC_REMOVED);
    dc_apply(&store, snd, DC_UPDATE_DRIVER, "bad name", &r); assert(r.error == -EINVAL);
    dc_apply(&store, snd, DC_UPDATE_DRIVER, NULL, &r); assert(r.error == -EINVAL);
    dc_apply(&store, snd, DC_UPDATE_DRIVER, "ac97-new", &r); assert(!r.error && !strcmp(dc_driver_override(&store, 10), "ac97-new"));
    assert(dc_save(&store, text, sizeof(text)) > 0 && dc_save(&store, text + 4000, 12) == -ENOSPC);
    dc_load(&loaded, "garbage\ndevice=zz disabled=1 removed=0 driver=-\ndevice=5 disabled=7 removed=0 driver=-\n");
    assert(loaded.count == 0);
    assert(dc_save(&store, text, sizeof(text)) > 0 && dc_load(&loaded, text) == (int)store.count);
    assert(dc_status_of(&loaded, 10) == DC_REMOVED && dc_status_of(&loaded, 14) == DC_DISABLED && !strcmp(dc_driver_override(&loaded, 10), "ac97-new"));
    dc_restart(&loaded);                                         /* removed device is detected again; disabled stays; override stays */
    assert(dc_status_of(&loaded, 10) == DC_ACTIVE && dc_status_of(&loaded, 14) == DC_DISABLED && !strcmp(dc_driver_override(&loaded, 10), "ac97-new") && !loaded.restart_needed);
    for (unsigned i = 0; i < DC_MAX; i++) { struct ciuki_device_record x = *snd; x.id = 100 + i; dc_apply(&loaded, &x, DC_DISABLE, NULL, &r); }
    assert(r.error == -ENOSPC);
    puts("PASS G30 Device Manager actions");
}
static const struct aw_model catalog[] = {
    { CIUKI_DEVICE_NETWORK, "Realtek RTL8139", "rtl8139" }, { CIUKI_DEVICE_NETWORK, "NE2000 compatible", "ne2k" },
    { CIUKI_DEVICE_SOUND, "Sound Blaster 16", "sb16" },
};
static void test_wizard(void)
{
    memset(&info, 0, sizeof(info));
    struct ciuki_device_record *nic = dev(0, 20, CIUKI_DEVICE_NETWORK, CIUKI_DEVICE_FIRMWARE_FIRST, "PCI network controller", "");
    (void)nic;
    dev(1, 21, CIUKI_DEVICE_SOUND, CIUKI_DEVICE_READY, "AC97", "ac97");
    dc_init(&store);
    struct aw_wizard w; unsigned list[8];
    aw_init(&w, catalog, 3, &store, &info);
    assert(w.page == AW_WELCOME && aw_back(&w) == -EINVAL && aw_next(&w) == 0 && w.page == AW_SEARCH);
    aw_choose_search(&w, 1); assert(aw_next(&w) == 0 && w.page == AW_FOUND && w.found_count == 1 && w.found[0] == 20);
    assert(aw_back(&w) == 0 && w.page == AW_SEARCH && aw_next(&w) == 0 && w.page == AW_FOUND);
    assert(aw_next(&w) == 0 && w.page == AW_MODEL && w.class_id == CIUKI_DEVICE_NETWORK);
    assert(aw_next(&w) == -EINVAL);                                    /* nothing chosen */
    assert(aw_models(&w, list, 8) == 2 && list[0] == 0 && list[1] == 1);
    assert(aw_select_model(&w, 2) == -EINVAL && aw_select_model(&w, 1) == 0 && aw_next(&w) == 0 && w.page == AW_FINISH);
    assert(aw_next(&w) == 0 && w.page == AW_DONE && w.restart && !strcmp(dc_driver_override(&store, 20), "ne2k") && strstr(w.summary, "ne2k"));
    assert(aw_back(&w) == -EINVAL);
    /* nothing new: the manual path through the hardware types */
    aw_init(&w, catalog, 3, &store, &info);
    dev(0, 20, CIUKI_DEVICE_NETWORK, CIUKI_DEVICE_READY, "PCI network controller", "ne2k");
    aw_next(&w); aw_choose_search(&w, 1); aw_next(&w);
    assert(w.page == AW_NONE_FOUND && aw_next(&w) == 0 && w.page == AW_CLASS && aw_next(&w) == -EINVAL);
    assert(aw_select_class(&w, 99) == -EINVAL && aw_select_class(&w, CIUKI_DEVICE_SOUND) == 0 && aw_next(&w) == 0);
    assert(aw_models(&w, list, 8) == 1 && aw_select_model(&w, (int)list[0]) == 0 && aw_next(&w) == 0 && w.page == AW_FINISH);
    assert(aw_next(&w) == -ENODEV && w.page == AW_FINISH);            /* no sound device waits for a driver */
    assert(aw_back(&w) == 0 && aw_back(&w) == 0 && aw_back(&w) == 0 && aw_back(&w) == 0 && w.page == AW_SEARCH);
    aw_choose_search(&w, 0); assert(aw_next(&w) == 0 && w.page == AW_CLASS);
    assert(strlen(aw_title(AW_FOUND)) > 5 && !strcmp(aw_title(99), ""));
    puts("PASS G30 Add New Hardware");
}
static struct st_task task(const char *name, int kind, unsigned minute, struct st_date start, int64_t created)
{
    struct st_task t; memset(&t, 0, sizeof(t));
    snprintf(t.name, sizeof(t.name), "%s", name); snprintf(t.command, sizeof(t.command), "/bin/%s now", name);
    t.kind = kind; t.minute_of_day = minute; t.start = start; t.created = created; t.last_run = -1;
    return t;
}
static void test_scheduler(void)
{
    struct st_date epoch = { 1970, 1, 1 }, d20 = { 2026, 10, 23 };
    assert(st_weekday(epoch) == 4 && st_weekday(d20) == 5 && st_weekday((struct st_date){ 2000, 2, 29 }) == 2);
    assert(st_minutes(epoch, 61) == 61 && st_minutes((struct st_date){ 1969, 12, 31 }, 0) == -1440);
    int64_t t0 = st_minutes(d20, 9 * 60);                              /* Friday 09:00 */
    st_init(&sched);
    struct st_task daily = task("daily", ST_DAILY, 8 * 60, d20, t0);
    assert(st_add(&sched, &daily) == 0 && st_add(&sched, &daily) == -EEXIST);
    assert(st_next(&sched.t[0], t0) == st_minutes((struct st_date){ 2026, 10, 24 }, 480));
    assert(st_next(&sched.t[0], t0 - 600) == st_minutes(d20, 480));
    struct st_task weekly = task("weekly", ST_WEEKLY, 60, d20, t0); weekly.weekday_mask = 1 | 4;  /* Sunday, Tuesday */
    assert(st_add(&sched, &weekly) == 0);
    assert(st_next(&sched.t[1], t0) == st_minutes((struct st_date){ 2026, 10, 25 }, 60));
    assert(st_weekday((struct st_date){ 2026, 10, 25 }) == 0);
    struct st_task monthly = task("monthly", ST_MONTHLY, 0, d20, t0); monthly.day_of_month = 31;
    assert(st_add(&sched, &monthly) == 0);
    assert(st_next(&sched.t[2], t0) == st_minutes((struct st_date){ 2026, 10, 31 }, 0));
    assert(st_next(&sched.t[2], st_minutes((struct st_date){ 2026, 10, 31 }, 0)) == st_minutes((struct st_date){ 2026, 11, 30 }, 0));
    struct st_task feb = monthly; snprintf(feb.name, sizeof(feb.name), "feb"); feb.start = (struct st_date){ 2028, 2, 1 };
    assert(st_add(&sched, &feb) == 0 && st_next(&sched.t[3], 0) == st_minutes((struct st_date){ 2028, 2, 29 }, 0));
    struct st_task once = task("once", ST_ONCE, 600, (struct st_date){ 2026, 10, 24 }, t0);
    assert(st_add(&sched, &once) == 0);
    int64_t when = st_minutes((struct st_date){ 2026, 10, 24 }, 600);
    assert(st_next(&sched.t[4], t0) == when && st_next(&sched.t[4], when) == -1);
    struct st_task boot = task("boot", ST_AT_START, 0, epoch, t0);
    assert(st_add(&sched, &boot) == 0 && st_next(&sched.t[5], 0) == -1);
    /* due rules */
    unsigned due[ST_MAX];
    assert(st_due(&sched, t0, 0, due, ST_MAX) == 0);                  /* created after today's runs */
    assert(st_due(&sched, t0, 1, due, ST_MAX) == 1 && due[0] == 5);   /* only the At Start task */
    int64_t sat = st_minutes((struct st_date){ 2026, 10, 24 }, 500);
    assert(st_due(&sched, sat, 0, due, ST_MAX) == 1 && due[0] == 0);
    int64_t later = st_minutes((struct st_date){ 2026, 10, 31 }, 700);   /* a week off: missed daily runs happen once */
    unsigned n = st_due(&sched, later, 0, due, ST_MAX); assert(n == 4 && due[0] == 0 && due[1] == 1 && due[2] == 2 && due[3] == 4);
    st_mark_run(&sched, 0, later, 0); st_mark_run(&sched, 4, later, 7);
    assert(!sched.t[4].enabled && sched.t[4].last_result == 7 && st_due(&sched, later, 0, due, ST_MAX) == 2);
    sched.t[1].enabled = 0; assert(st_next(&sched.t[1], 0) == -1);
    /* validation */
    struct st_task bad = daily; snprintf(bad.name, sizeof(bad.name), "bad"); bad.minute_of_day = 1440; assert(st_add(&sched, &bad) == -EINVAL);
    bad = weekly; snprintf(bad.name, sizeof(bad.name), "bad"); bad.weekday_mask = 0x80; assert(st_add(&sched, &bad) == -EINVAL);
    bad = monthly; snprintf(bad.name, sizeof(bad.name), "bad"); bad.start.month = 13; assert(st_add(&sched, &bad) == -EINVAL);
    bad = daily; snprintf(bad.name, sizeof(bad.name), "a=b"); assert(st_add(&sched, &bad) == -EINVAL);
    bad = daily; snprintf(bad.name, sizeof(bad.name), "n"); bad.created = -1; assert(st_add(&sched, &bad) == -EINVAL);
    /* persistence */
    int saved = st_save(&sched, text, sizeof(text)); assert(saved > 0 && st_save(&sched, text + 4000, 20) == -ENOSPC);
    assert(st_load(&sched2, text) == (int)sched.count);
    for (unsigned i = 0; i < sched.count; i++) {
        assert(!strcmp(sched.t[i].name, sched2.t[i].name) && !strcmp(sched.t[i].command, sched2.t[i].command));
        assert(sched.t[i].enabled == sched2.t[i].enabled && sched.t[i].last_run == sched2.t[i].last_run && sched.t[i].kind == sched2.t[i].kind);
        assert(st_next(&sched.t[i], 0) == st_next(&sched2.t[i], 0));
    }
    assert(st_remove(&sched2, "daily") == 0 && st_remove(&sched2, "daily") == -ENOENT);
    st_init(&sched2); assert(st_load(&sched2, "task=x|1\ntask=\ngarbage\n") == 0);
    for (unsigned i = 0; i < ST_MAX; i++) { struct st_task f = daily; snprintf(f.name, sizeof(f.name), "f%u", i); st_add(&sched2, &f); }
    snprintf(daily.name, sizeof(daily.name), "over"); assert(st_add(&sched2, &daily) == -ENOSPC);
    puts("PASS G30 Task Scheduler");
}
static void test_maintenance(void)
{
    struct st_date start = { 2026, 10, 24 }; int64_t now = st_minutes(start, 0);
    st_init(&sched);
    assert(mw_apply(&sched, &(struct mw_choice){ .express = 1, .slot = MW_NIGHT }, start, now) == 3 && sched.count == 3);
    assert(!strcmp(sched.t[0].name, "Disk Defragmenter") && sched.t[0].minute_of_day == 0 && sched.t[1].minute_of_day == 30 && sched.t[2].minute_of_day == 60);
    assert(sched.t[0].kind == ST_WEEKLY && sched.t[0].weekday_mask == 1 && !strcmp(mw_tool_name(MW_SCANDISK), "ScanDisk") && !strcmp(mw_tool_name(9), ""));
    /* running the wizard again replaces its schedule */
    assert(mw_apply(&sched, &(struct mw_choice){ .slot = MW_EVENING, .tools = 1u << MW_SCANDISK }, start, now) == 1 && sched.count == 3);
    unsigned found = 0;
    for (unsigned i = 0; i < sched.count; i++) if (!strcmp(sched.t[i].name, "ScanDisk")) { found++; assert(sched.t[i].minute_of_day == 20 * 60); }
    assert(found == 1);
    assert(mw_apply(&sched, &(struct mw_choice){ .slot = 5, .tools = 1 }, start, now) == -EINVAL);
    assert(mw_apply(&sched, &(struct mw_choice){ .slot = MW_DAY, .tools = 0 }, start, now) == -EINVAL);
    assert(mw_apply(&sched, &(struct mw_choice){ .slot = MW_DAY, .tools = 1 }, (struct st_date){ 2026, 2, 30 }, now) == -EINVAL);
    unsigned due[ST_MAX]; assert(st_due(&sched, st_minutes((struct st_date){ 2026, 10, 25 }, 20 * 60 + 5), 0, due, ST_MAX) >= 1);
    puts("PASS G30 Maintenance Wizard");
}

static void test_sources(void)
{
    struct ciuki_proc_system sys = { .version = CIUKI_PROC_VERSION, .size = sizeof(sys), .tick_hz = 1000, .total_ticks = 5000, .idle_ticks = 4000,
        .usable_pages = 1000, .free_pages = 250, .kheap_bytes = 4096, .processes = 6, .disk_read_kib = 0xfffffff0u, .disk_write_kib = 10 };
    struct sm_source src; memset(&src, 0, sizeof(src));
    struct sm_raw a, b;
    sm_raw_from_proc(&a, &src, &sys, 11, 1, 100, 50);
    assert(a.disk_read_bytes == 0 && a.threads == 11 && (a.have & (1u << SM_NET_RX)) && !(a.have & (1u << SM_NET_ERRORS)));
    sys.total_ticks += 2000; sys.disk_read_kib = 0x20;                 /* the 32-bit KiB counter wrapped */
    sys.disk_write_kib = 74;
    sm_raw_from_proc(&b, &src, &sys, 11, 0, 0, 0);
    assert(b.disk_read_bytes == (0x20u + 0x10u) * 1024ull && b.disk_write_bytes == 64 * 1024ull && !(b.have & (1u << SM_NET_RX)));
    sm_raw_from_proc(&a, NULL, &sys, 1, 0, 0, 0); assert(!(a.have & (1u << SM_DISK_READ)));
    struct sm_monitor m; sm_init(&m);
    assert(sm_add(&m, SM_DISK_WRITE, &b) == 0 && sm_add(&m, SM_NET_ERRORS, &b) == -ENODEV);
    struct rm_sample s; struct rm_state r;
    rm_from_desktop(&s, &(struct rm_desktop){ .clients_used = 12, .clients_cap = 16, .free_pages = 100, .usable_pages = 1000 });
    rm_compute(&r, &s); assert(r.user_free == 25 && r.gdi_free == 10 && r.system_free == 10 && r.level == RM_CRITICAL);
    puts("PASS G30 sources");
}
static void test_profiles(void)
{
    struct hp_store h; hp_init(&h);
    assert(h.count == 1 && !strcmp(h.p[0].name, HP_ORIGINAL) && h.wait_seconds == 30);
    assert(hp_delete(&h, 0) == -EPERM && hp_startup(&h, -1, 0) == 0);
    assert(hp_copy(&h, 0, "Docked") == 0 && hp_copy(&h, 0, "docked") == -EEXIST && hp_copy(&h, 5, "x") == -ENOENT);
    assert(hp_copy(&h, 0, "") == -EINVAL && hp_copy(&h, 0, " lead") == -EINVAL && hp_copy(&h, 0, "a=b") == -EINVAL);
    struct ciuki_device_record snd; memset(&snd, 0, sizeof(snd)); snd.id = 77; snd.class_id = CIUKI_DEVICE_SOUND; snd.state = CIUKI_DEVICE_READY;
    struct dc_result r;
    assert(hp_apply(&h, 1, &snd, DC_DISABLE, NULL, &r) == 0 && dc_status_of(&h.p[1].devices, 77) == DC_DISABLED && dc_status_of(&h.p[0].devices, 77) == DC_ACTIVE);
    assert(hp_apply(&h, 3, &snd, DC_DISABLE, NULL, &r) == -ENOENT);
    assert(hp_copy(&h, 1, "Undocked") == 0 && dc_status_of(&h.p[2].devices, 77) == DC_DISABLED);   /* a copy keeps the device settings */
    assert(hp_rename(&h, 2, "Docked") == -EEXIST && hp_rename(&h, 2, "Travel") == 0);
    assert(hp_delete(&h, 0) == -EBUSY);                               /* the profile in use */
    assert(hp_set_wait(&h, 1000) == -EINVAL && hp_set_wait(&h, -2) == -EINVAL && hp_set_wait(&h, 10) == 0);
    assert(hp_set_default(&h, 2) == 0 && hp_startup(&h, -1, 5) == -1 && hp_startup(&h, -1, 10) == 2 && hp_startup(&h, 1, 0) == 1);
    assert(hp_set_wait(&h, -1) == 0 && hp_startup(&h, -1, 100000) == -1 && hp_startup(&h, 9, 0) == -1);
    assert(hp_move(&h, 2, -2) == 0 && !strcmp(h.p[0].name, "Travel") && h.default_index == 0 && h.active == 1);
    assert(hp_move(&h, 0, -1) == -EINVAL && hp_move(&h, 9, 1) == -ENOENT);
    char text[8192];
    assert(hp_save(&h, text, sizeof(text)) > 0 && hp_save(&h, text + 8000, 20) == -ENOSPC);
    assert(hp_save(&h, text, sizeof(text)) > 0);
    struct hp_store g;
    assert(hp_load(&g, text) == 3 && !strcmp(g.p[0].name, "Travel") && g.wait_seconds == -1 && g.default_index == 0 && g.active == 1);
    assert(dc_status_of(&g.p[0].devices, 77) == DC_DISABLED && dc_status_of(&g.p[1].devices, 77) == DC_ACTIVE &&
           dc_status_of(&g.p[2].devices, 77) == DC_DISABLED);
    struct hp_store junk; assert(hp_load(&junk, "garbage") == 1 && !strcmp(junk.p[0].name, HP_ORIGINAL));
    assert(hp_delete(&g, 2) == 0 && g.count == 2 && hp_delete(&g, 1) == -EBUSY);
    assert(hp_delete(&g, 0) == 0 && g.count == 1 && g.active == 0 && !strcmp(g.p[0].name, HP_ORIGINAL) && g.default_index == 0);
    for (unsigned i = 1; i < HP_MAX; i++) { char n[16]; snprintf(n, sizeof(n), "p%u", i); assert(hp_copy(&g, 0, n) == 0); }
    assert(hp_copy(&g, 0, "overflow") == -ENOSPC);
    puts("PASS G30 Hardware Profiles");
}
static void test_performance(void)
{
    struct pf_status s;
    struct pf_input in = { .memory_kib = 65536, .system_free_pct = 82, .pagefile_present = 1, .pagefile_kib = 98304, .pagefile_used_kib = 2048,
        .accel_active = 1, .accel_name = "Legacy native 2D" };
    pf_summarize(&s, &in);
    assert(!strcmp(s.memory, "64.0 MB of RAM") && !strcmp(s.resources, "82% free") && !strcmp(s.file_system, "32-bit"));
    assert(strstr(s.virtual_memory, "swap file 96.0 MB") && strstr(s.virtual_memory, "2048 KB in use"));
    assert(strstr(s.graphics, "Legacy native 2D") && !strcmp(s.disk_compression, "Not installed") && strstr(s.pc_cards, "No PC Card"));
    assert(!s.degraded && !strcmp(s.verdict, "Your system is configured for optimal performance."));
    in.system_free_pct = 10; pf_summarize(&s, &in); assert(s.degraded && strstr(s.verdict, "System resources are low"));
    in.system_free_pct = 80; in.pagefile_present = 0; pf_summarize(&s, &in); assert(s.degraded && strstr(s.verdict, "Virtual memory is turned off"));
    in.memory_kib = 262144; pf_summarize(&s, &in); assert(!s.degraded && !strcmp(s.virtual_memory, "Swap file not in use"));
    in.accel_active = 0; in.compressed_drives = 1; in.pccard_sockets = 2; pf_summarize(&s, &in);
    assert(strstr(s.graphics, "software") && strstr(s.disk_compression, "1 compressed") && strstr(s.pc_cards, "2 PC Card"));
    puts("PASS G30 Performance");
}
struct fake_host {
    int64_t now; char file[SS_TEXT]; int have_file, saves, loads; unsigned pid; char launched[8][96]; unsigned launch_count; int launch_result;
};
static int64_t fh_now(void *c) { return ((struct fake_host *)c)->now; }
static int fh_load(void *c, char *t, size_t cap, size_t *n)
{ struct fake_host *f = c; f->loads++; if (!f->have_file) return -ENOENT; *n = strlen(f->file); assert(*n < cap); memcpy(t, f->file, *n); return 0; }
static int fh_save(void *c, const char *t, size_t n) { struct fake_host *f = c; f->saves++; memcpy(f->file, t, n); f->file[n] = 0; f->have_file = 1; return 0; }
static int fh_launch(void *c, const char *p, const char *a)
{ struct fake_host *f = c; snprintf(f->launched[f->launch_count++ % 8], 96, "%s|%s", p, a); return f->launch_result ? f->launch_result : (int)++f->pid; }
static struct ss_service service;
static void test_service(void)
{
    char program[48], argument[161];
    assert(ss_split("/Programs/files /mnt/c", program, sizeof(program), argument, sizeof(argument)) == 0 && !strcmp(program, "files") && !strcmp(argument, "/mnt/c"));
    assert(ss_split("  hwreport  ", program, sizeof(program), argument, sizeof(argument)) == 0 && !strcmp(program, "hwreport") && !argument[0]);
    assert(ss_split("", program, sizeof(program), argument, sizeof(argument)) == -EINVAL && ss_split("/Programs/", program, sizeof(program), argument, sizeof(argument)) == -EINVAL);
    assert(ss_split("a b", program, sizeof(program), argument, 1) == -EINVAL);
    struct st_date today = { 2026, 10, 24 };
    int64_t base = st_minutes(today, 8 * 60);
    struct st_store s; st_init(&s);
    struct st_task daily = task("backup", ST_DAILY, 9 * 60, today, base);
    snprintf(daily.command, sizeof(daily.command), "/Programs/files /mnt/c");
    struct st_task boot = task("greeter", ST_AT_START, 0, (struct st_date){ 1970, 1, 1 }, base);
    snprintf(boot.command, sizeof(boot.command), "hwreport");
    struct st_task bad = task("missing", ST_DAILY, 8 * 60 + 30, today, base);
    snprintf(bad.command, sizeof(bad.command), "/bin/nothing");
    assert(st_add(&s, &daily) == 0 && st_add(&s, &boot) == 0 && st_add(&s, &bad) == 0);
    struct fake_host f; memset(&f, 0, sizeof(f)); f.now = base + 10;
    assert(st_save(&s, f.file, sizeof(f.file)) > 0); f.have_file = 1;
    struct ss_host h = { &f, fh_now, fh_load, fh_save, fh_launch, NULL, NULL, NULL, NULL };
    assert(ss_poll(&service, &h) == 1 && f.launch_count == 1 && !strcmp(f.launched[0], "hwreport|") && f.saves == 1);   /* At Start only */
    assert(ss_poll(&service, &h) == 0 && f.saves == 1);                 /* unchanged file, nothing due */
    f.now = base + 40;                                                  /* 08:40: "missing" is due */
    f.launch_result = -ENOENT;
    assert(ss_poll(&service, &h) == 0 && service.failed == 1 && f.saves == 2);
    f.launch_result = 0;
    assert(ss_poll(&service, &h) == 0);                                 /* a failure is recorded, not retried */
    f.now = base + 61;                                                  /* 09:01 */
    assert(ss_poll(&service, &h) == 1 && !strcmp(f.launched[2], "files|/mnt/c"));
    assert(ss_poll(&service, &h) == 0);
    struct st_store check; assert(st_load(&check, f.file) == 3);
    assert(check.t[0].last_run == base + 61 && check.t[2].last_result == -ENOENT && check.t[1].last_run == base + 10);
    f.now += 1440;                                                      /* next day, and the file was edited meanwhile */
    check.t[0].enabled = 0; assert(st_save(&check, f.file, sizeof(f.file)) > 0);
    unsigned before = f.launch_count;
    f.launch_result = -ENOENT;
    assert(ss_poll(&service, &h) == 0 && f.launch_count == before + 1 && !strcmp(f.launched[before % 8], "/bin/nothing|"));   /* the edited file disables 'backup'; 'missing' is due again the next day */
    assert(service.store.t[0].enabled == 0);
    /* a busy launcher (-EAGAIN) leaves the task due; nothing is recorded */
    f.launch_result = -EAGAIN; f.now += 1440;
    unsigned deferred = service.deferred;
    assert(ss_poll(&service, &h) == 0 && service.deferred > deferred);
    int saves = f.saves; f.launch_result = 0;
    assert(ss_poll(&service, &h) == 1 && f.saves == saves + 1);
    /* no file at all: an empty schedule, no error */
    struct ss_service empty; memset(&empty, 0, sizeof(empty)); struct fake_host none; memset(&none, 0, sizeof(none)); none.now = base;
    struct ss_host hn = { &none, fh_now, fh_load, fh_save, fh_launch, NULL, NULL, NULL, NULL };
    assert(ss_poll(&empty, &hn) == 0 && empty.store.count == 0 && none.saves == 0);
    puts("PASS G30 scheduler service");
}
/* ---- fx-schtasks: At Logon, At Start (once per boot) and When idle ---- */
struct evfake { int64_t now; char file[SS_TEXT]; int have, load_error, saves; char launched[16][96]; unsigned count; unsigned idle; int ready; char boot[ST_BOOT]; };
static int ef_load(void *c, char *t, size_t cap, size_t *n)
{ struct evfake *f = c; if (f->load_error) return f->load_error; if (!f->have) return -ENOENT; *n = strlen(f->file); assert(*n < cap); memcpy(t, f->file, *n); return 0; }
static int ef_save(void *c, const char *t, size_t n) { struct evfake *f = c; f->saves++; memcpy(f->file, t, n); f->file[n] = 0; f->have = 1; return 0; }
static int ef_launch(void *c, const char *p, const char *a)
{ struct evfake *f = c; snprintf(f->launched[f->count++ % 16], 96, "%s|%s", p, a); return (int)(100 + f->count); }
static int64_t ef_now(void *c) { return ((struct evfake *)c)->now; }
static void ef_conditions(void *c, struct st_conditions *v) { struct evfake *f = c; v->idle_minutes = f->idle; v->ac = 2; }
static int ef_ready(void *c) { return ((struct evfake *)c)->ready; }
static int ef_boot(void *c, char out[ST_BOOT]) { struct evfake *f = c; if (!f->boot[0]) return -ENOENT; strcpy(out, f->boot); return 0; }
static struct st_task event_task(const char *name, int kind, unsigned idle_trigger, int64_t created)
{
    struct st_task t = task(name, kind, 0, (struct st_date){ 1970, 1, 1 }, created);
    t.idle_trigger = idle_trigger; snprintf(t.command, sizeof(t.command), "/Programs/%s", name);
    return t;
}
static void test_event_store(void)
{
    struct st_store s; st_init(&s);
    struct st_date epoch = { 1970, 1, 1 };
    struct st_task logon = event_task("login", ST_AT_LOGON, 0, 100), idle = event_task("away", ST_WHEN_IDLE, 15, 100), boot = event_task("boot", ST_AT_START, 0, 100);
    assert(st_is_event(ST_AT_START) && st_is_event(ST_AT_LOGON) && st_is_event(ST_WHEN_IDLE) && !st_is_event(ST_ONCE) && !st_is_event(ST_DAILY) && !st_is_event(7));
    assert(st_add(&s, &logon) == 0 && st_add(&s, &idle) == 0 && st_add(&s, &boot) == 0);
    struct st_task bad = idle; snprintf(bad.name, sizeof(bad.name), "bad"); bad.idle_trigger = 0; assert(st_add(&s, &bad) == -EINVAL);   /* the idle minutes are required, 1 to 999 */
    bad.idle_trigger = 1000; assert(st_add(&s, &bad) == -EINVAL); bad.idle_trigger = 999; assert(st_add(&s, &bad) == 0 && st_remove(&s, "bad") == 0);
    bad = logon; snprintf(bad.name, sizeof(bad.name), "stray"); bad.idle_trigger = 30; assert(st_add(&s, &bad) == 0 && s.t[s.count - 1].idle_trigger == 0); st_remove(&s, "stray");
    bad = idle; snprintf(bad.name, sizeof(bad.name), "kind"); bad.kind = 7; assert(st_add(&s, &bad) == -EINVAL);
    bad = logon; snprintf(bad.name, sizeof(bad.name), "nodate"); bad.start = (struct st_date){ 0, 0, 0 }; assert(st_add(&s, &bad) == 0); st_remove(&s, "nodate");   /* an event task has no calendar date to keep */
    for (unsigned i = 0; i < s.count; i++) assert(st_next(&s.t[i], 0) == -1 && st_next(&s.t[i], 1000000) == -1);
    unsigned due[ST_MAX];
    assert(st_due(&s, 5000, 0, due, ST_MAX) == 0);                                   /* no session-start event */
    assert(st_due(&s, 5000, 1, due, ST_MAX) == 2 && due[0] == 0 && due[1] == 2);     /* At Logon and At Start; When idle is the service's */
    s.t[0].start = (struct st_date){ 2999, 1, 1 };                                   /* /SD: the trigger is not in force yet */
    assert(!st_in_force(&s.t[0], 5000) && st_in_force(&s.t[0], st_minutes((struct st_date){ 2999, 1, 1 }, 0)) && st_in_force(&s.t[2], 0));
    assert(st_due(&s, 5000, 1, due, ST_MAX) == 1 && due[0] == 2);
    s.t[0].start = epoch; s.t[0].enabled = 0; assert(st_due(&s, 5000, 1, due, ST_MAX) == 1);
    s.t[0].enabled = 1;
    char text[SS_TEXT]; assert(st_save(&s, text, sizeof(text)) > 0);
    assert(strstr(text, "task=login|5|1|0|") && strstr(text, "task=away|6|1|15|") && strstr(text, "task=boot|4|1|0|"));   /* the idle minutes take the time-of-day column */
    struct st_store again; assert(st_load(&again, text) == 3);
    assert(again.t[0].kind == ST_AT_LOGON && again.t[1].kind == ST_WHEN_IDLE && again.t[1].idle_trigger == 15 && again.t[1].minute_of_day == 0 && again.t[2].kind == ST_AT_START);
    assert(st_load(&again, "task=x|6|1|0|0|0|1970-01-01|1|-1|0|/bin/x\n") == 0);   /* a When idle task without minutes is dropped */
    assert(st_load(&again, "task=x|6|1|1000|0|0|1970-01-01|1|-1|0|/bin/x\ntask=y|8|1|0|0|0|1970-01-01|1|-1|0|/bin/y\n") == 0);
    puts("PASS fx-schtasks event kinds: store, validation, file format, due rules");
}
static void test_event_service(void)
{
    struct evfake f; memset(&f, 0, sizeof(f)); f.now = 100000; f.ready = 0;
    struct st_store s; st_init(&s);
    struct st_task a = event_task("login", ST_AT_LOGON, 0, f.now - 500), b = event_task("boot", ST_AT_START, 0, f.now - 500), c = event_task("away", ST_WHEN_IDLE, 10, f.now - 500);
    assert(st_add(&s, &a) == 0 && st_add(&s, &b) == 0 && st_add(&s, &c) == 0 && st_save(&s, f.file, sizeof(f.file)) > 0); f.have = 1;
    struct ss_events ev = { &f, ef_boot, ef_ready };
    struct ss_host h = { &f, ef_now, ef_load, ef_save, ef_launch, ef_conditions, NULL, NULL, NULL };
    struct ss_service svc; memset(&svc, 0, sizeof(svc)); svc.events = &ev;
    /* held until the desktop is ready; the idle task also waits, and needs its minutes */
    f.idle = 30; assert(ss_poll(&svc, &h) == 0 && f.count == 0);
    f.ready = 1; f.idle = 9;
    assert(ss_poll(&svc, &h) == 2 && f.count == 2 && !strcmp(f.launched[0], "login|") && !strcmp(f.launched[1], "boot|"));   /* the session-start event, once */
    assert(ss_poll(&svc, &h) == 0 && f.count == 2);
    f.idle = 10; assert(ss_poll(&svc, &h) == 1 && !strcmp(f.launched[2], "away|"));                                               /* idle for its minutes */
    f.idle = 25; assert(ss_poll(&svc, &h) == 0 && f.count == 3);                                                                  /* once per idle period */
    f.idle = 3; assert(ss_poll(&svc, &h) == 0);                                                                                   /* input: the next period */
    f.idle = 9; assert(ss_poll(&svc, &h) == 0 && f.count == 3);
    f.idle = 12; assert(ss_poll(&svc, &h) == 1 && f.count == 4 && !strcmp(f.launched[3], "away|"));
    struct st_store check; assert(st_load(&check, f.file) == 3 && check.t[0].last_run == f.now && check.t[2].last_run == f.now && check.t[2].idle_trigger == 10);
    /* a disabled When idle task and a not-yet-in-force one stay quiet */
    f.idle = 0; assert(ss_poll(&svc, &h) == 0); f.idle = 30;
    svc.store.t[2].enabled = 0; assert(ss_poll(&svc, &h) == 0 && f.count == 4);
    svc.store.t[2].enabled = 1;
    /* the idle trigger still obeys the task's other start conditions */
    struct st_store cs; st_init(&cs); struct st_task ac = event_task("battery", ST_WHEN_IDLE, 1, 5); ac.conditions = ST_AC_ONLY;
    assert(st_add(&cs, &ac) == 0); struct evfake g; memset(&g, 0, sizeof(g)); g.now = 700; g.ready = 1; g.idle = 5; assert(st_save(&cs, g.file, sizeof(g.file)) > 0); g.have = 1;
    struct ss_host hg = { &g, ef_now, ef_load, ef_save, ef_launch, ef_conditions, NULL, NULL, NULL };
    struct ss_events eg = { &g, ef_boot, ef_ready }; struct ss_service sg; memset(&sg, 0, sizeof(sg)); sg.events = &eg;
    assert(ss_poll(&sg, &hg) == 0 && g.count == 0);                                  /* AC only is not met while the power source is unknown */
    puts("PASS fx-schtasks service: logon and startup events once the desktop is ready, idle period rule");
    /* once per boot: the task carries the identity of the boot it last ran at (or was created in) */
    struct st_store stamped; st_load(&stamped, f.file);
    assert(!stamped.t[1].boot[0] && stamped.t[1].last_run == f.now);                 /* the unknown-boot session stamped nothing */
    snprintf(stamped.t[1].boot, ST_BOOT, "boot-A"); assert(st_save(&stamped, f.file, sizeof(f.file)) > 0);
    strcpy(f.boot, "boot-A");
    struct ss_service second; memset(&second, 0, sizeof(second)); second.events = &ev;
    f.idle = 0; f.count = 0;
    assert(ss_poll(&second, &h) == 1 && f.count == 1 && !strcmp(f.launched[0], "login|"));   /* the second session of boot A: At Start ran in it */
    assert(ss_poll(&second, &h) == 0);
    /* a new boot runs At Start again, and the file records the boot */
    f.now += 1000; strcpy(f.boot, "boot-B"); f.count = 0;
    struct ss_service third; memset(&third, 0, sizeof(third)); third.events = &ev;
    assert(ss_poll(&third, &h) == 2 && f.count == 2 && !strcmp(f.launched[0], "login|") && !strcmp(f.launched[1], "boot|"));
    assert(st_load(&stamped, f.file) == 3 && !strcmp(stamped.t[1].boot, "boot-B") && stamped.t[1].last_run == f.now);
    struct ss_service again; memset(&again, 0, sizeof(again)); again.events = &ev; f.count = 0;
    assert(ss_poll(&again, &h) == 1 && f.count == 1 && !strcmp(f.launched[0], "login|"));   /* a session later in boot B */
    /* a task created in this boot (its stamp is the boot's) waits for the next one, At Logon does not care; the clock plays no part */
    f.now -= 5000; f.count = 0;                                                      /* a clock set back inside the boot */
    st_load(&stamped, f.file); stamped.t[0].last_run = stamped.t[1].last_run = -1; assert(st_save(&stamped, f.file, sizeof(f.file)) > 0);
    struct ss_service fourth; memset(&fourth, 0, sizeof(fourth)); fourth.events = &ev;
    assert(ss_poll(&fourth, &h) == 1 && f.count == 1 && !strcmp(f.launched[0], "login|"));
    /* the exact identity, not a clock: boot A again after B (a counter that went back) is a different boot from the task's */
    strcpy(f.boot, "boot-A"); f.count = 0; struct ss_service fifth; memset(&fifth, 0, sizeof(fifth)); fifth.events = &ev;
    assert(ss_poll(&fifth, &h) == 2 && f.count == 2);
    /* a boot that cannot be identified runs At Start once per session and stamps nothing new */
    f.boot[0] = 0; f.count = 0; struct ss_service unknown; memset(&unknown, 0, sizeof(unknown)); unknown.events = &ev;
    assert(ss_poll(&unknown, &h) == 2 && f.count == 2);      /* login and boot: nothing says boot A already had its run */
    /* a task added during the session waits for the next logon, one whose start date is ahead waits for it */
    struct evfake n; memset(&n, 0, sizeof(n)); n.now = 5000; n.ready = 1;
    struct ss_events en = { &n, ef_boot, ef_ready }; struct ss_host hn = { &n, ef_now, ef_load, ef_save, ef_launch, ef_conditions, NULL, NULL, NULL };
    struct ss_service sn; memset(&sn, 0, sizeof(sn)); sn.events = &en;
    assert(ss_poll(&sn, &hn) == 0);                                                  /* no file: an empty session */
    struct st_store added; st_init(&added); struct st_task fresh = event_task("later", ST_AT_LOGON, 0, 4990);
    assert(st_add(&added, &fresh) == 0 && st_save(&added, n.file, sizeof(n.file)) > 0); n.have = 1; n.now += 1;
    assert(ss_poll(&sn, &hn) == 0 && n.count == 0);
    struct ss_service next_logon; memset(&next_logon, 0, sizeof(next_logon)); next_logon.events = &en;
    assert(ss_poll(&next_logon, &hn) == 1 && n.count == 1);
    struct st_store future; st_init(&future); struct st_task ahead = event_task("ahead", ST_AT_LOGON, 0, 100); ahead.start = (struct st_date){ 2030, 1, 1 };
    struct st_task idle_ahead = event_task("idle-ahead", ST_WHEN_IDLE, 1, 100); idle_ahead.start = ahead.start;
    assert(st_add(&future, &ahead) == 0 && st_add(&future, &idle_ahead) == 0 && st_save(&future, n.file, sizeof(n.file)) > 0);
    n.count = 0; n.idle = 50; memset(&sn, 0, sizeof(sn)); sn.events = &en;
    assert(ss_poll(&sn, &hn) == 0 && n.count == 0);
    n.now = st_minutes((struct st_date){ 2030, 1, 1 }, 60); assert(ss_poll(&sn, &hn) == 2 && n.count == 2);   /* in force from that day */
    /* a read that fails once does not cost the session its event tasks */
    struct evfake r; memset(&r, 0, sizeof(r)); r.now = 5000; r.ready = 1; r.load_error = -EIO;
    struct st_store keep; st_init(&keep); struct st_task once = event_task("once", ST_AT_LOGON, 0, 100); assert(st_add(&keep, &once) == 0 && st_save(&keep, r.file, sizeof(r.file)) > 0); r.have = 1;
    struct ss_events er = { &r, ef_boot, ef_ready }; struct ss_host hr = { &r, ef_now, ef_load, ef_save, ef_launch, ef_conditions, NULL, NULL, NULL };
    struct ss_service sr; memset(&sr, 0, sizeof(sr)); sr.events = &er;
    assert(ss_poll(&sr, &hr) == 0 && r.count == 0 && r.saves == 0);                  /* nothing written over an unreadable list */
    r.load_error = 0; assert(ss_poll(&sr, &hr) == 1 && r.count == 1);
    puts("PASS fx-schtasks service: At Start once per boot, At Logon each session, session snapshot, start date, retried read");
}
static struct st_task ktask(const char *name, int kind, unsigned minute, struct st_date start, int64_t created)
{ struct st_task t = task(name, kind, minute, start, created); t.enabled = 1; return t; }
static int valid_check(const struct st_task *t) { struct st_store s; st_init(&s); return st_add(&s, t); }
static int fake_boot(char out[ST_BOOT]) { strcpy(out, "boot-test"); return 0; }
static int ks_load(void *c, char *t, size_t cap, size_t *n) { return fh_load(c, t, cap, n); }
static int ks_save(void *c, const char *t, size_t n) { return fh_save(c, t, n); }
static int64_t ks_now(void *c) { return fh_now(c); }
static int ks_launch(void *c, const char *p, const char *a) { return fh_launch(c, p, a); }
struct ksvc { struct fake_host f; int stopped, finished; };
static int ks_result(void *c, int token, int *r) { (void)token; *r = 0; return ((struct ksvc *)c)->finished; }
static void ks_stop(void *c, int token) { (void)token; ((struct ksvc *)c)->stopped++; }
/* ---- fx-schtasks round 2: the Windows 98 schedule options (every N, nth weekday, repeat, end date), boot identity ---- */
static int64_t at(int y, int m, int d, unsigned hh, unsigned mm) { return st_minutes((struct st_date){ y, m, d }, hh * 60 + mm); }
static void test_schedule_options(void)
{
    struct st_date d23 = { 2026, 10, 23 }, oct1 = { 2026, 10, 1 };       /* a Friday and a Thursday */
    int64_t t0 = at(2026, 10, 23, 9, 0);
    /* every N days, counted from the start date */
    struct st_task three = ktask("three", ST_DAILY, 8 * 60, d23, t0); three.interval = 3;
    assert(valid_check(&three) == 0 && st_next(&three, t0) == at(2026, 10, 26, 8, 0) && st_next(&three, at(2026, 10, 26, 8, 0)) == at(2026, 10, 29, 8, 0));
    assert(st_next(&three, t0 - 600) == at(2026, 10, 23, 8, 0));
    /* every N weeks on chosen days: weeks start on Sunday and count from the start date's week */
    struct st_task fortnight = ktask("fortnight", ST_WEEKLY, 8 * 60, d23, t0); fortnight.interval = 2; fortnight.weekday_mask = 2 | 32;   /* Monday, Friday */
    assert(st_next(&fortnight, t0) == at(2026, 11, 2, 8, 0));                                        /* Oct 26 is next week: skipped */
    assert(st_next(&fortnight, at(2026, 11, 2, 8, 0)) == at(2026, 11, 6, 8, 0));
    assert(st_next(&fortnight, t0 - 600) == at(2026, 10, 23, 8, 0));                                  /* the start day itself, Friday of week 0 */
    /* every N months, a day of the month, in the allowed months */
    struct st_task bimonthly = ktask("bimonthly", ST_MONTHLY, 60, d23, t0); bimonthly.interval = 2; bimonthly.day_of_month = 15;
    assert(st_next(&bimonthly, t0) == at(2026, 12, 15, 1, 0) && st_next(&bimonthly, at(2026, 12, 15, 1, 0)) == at(2027, 2, 15, 1, 0));
    struct st_task monthsel = ktask("monthsel", ST_MONTHLY, 0, d23, t0); monthsel.day_of_month = 5; monthsel.month_mask = (1u << 2) | (1u << 8);   /* March, September */
    assert(st_next(&monthsel, t0) == at(2027, 3, 5, 0, 0) && st_next(&monthsel, at(2027, 3, 5, 0, 0)) == at(2027, 9, 5, 0, 0));
    /* the first..fourth and the last weekday of the month, and the last day */
    struct st_task second_sun = ktask("second", ST_MONTHLY, 0, oct1, 0); second_sun.month_week = ST_SECOND; second_sun.weekday_mask = 1;
    assert(st_next(&second_sun, at(2026, 10, 1, 0, 0) - 1) == at(2026, 10, 11, 0, 0) && st_next(&second_sun, at(2026, 10, 11, 0, 0)) == at(2026, 11, 8, 0, 0));
    struct st_task fourth_sun = second_sun; fourth_sun.month_week = ST_FOURTH;
    assert(st_next(&fourth_sun, at(2026, 10, 1, 0, 0) - 1) == at(2026, 10, 25, 0, 0));
    struct st_task last_fri = second_sun; last_fri.month_week = ST_LAST; last_fri.weekday_mask = 32;
    assert(st_next(&last_fri, at(2026, 10, 1, 0, 0) - 1) == at(2026, 10, 30, 0, 0) && st_next(&last_fri, at(2026, 10, 30, 0, 0)) == at(2026, 11, 27, 0, 0));
    struct st_task first_mon = ktask("firstmon", ST_MONTHLY, 0, d23, 0); first_mon.month_week = ST_FIRST; first_mon.weekday_mask = 2; first_mon.month_mask = (1u << 2) | (1u << 8);
    assert(st_next(&first_mon, t0) == at(2027, 3, 1, 0, 0));
    struct st_task last_day = ktask("lastday", ST_MONTHLY, 0, oct1, 0); last_day.month_week = ST_LASTDAY; last_day.month_mask = 1u << 1;   /* February */
    assert(st_next(&last_day, at(2026, 10, 1, 0, 0)) == at(2027, 2, 28, 0, 0) && st_next(&last_day, at(2027, 2, 28, 0, 0)) == at(2028, 2, 29, 0, 0));
    struct st_task every_last = last_day; every_last.month_mask = 0; every_last.interval = 3;     /* every third month from October: Oct, Jan, Apr */
    assert(st_next(&every_last, at(2026, 10, 1, 0, 0)) == at(2026, 10, 31, 0, 0) && st_next(&every_last, at(2026, 10, 31, 0, 0)) == at(2027, 1, 31, 0, 0));
    /* the end date: the last day the schedule is in force */
    struct st_task ending = ktask("ending", ST_DAILY, 8 * 60, d23, t0); ending.end = (struct st_date){ 2026, 10, 25 };
    assert(st_next(&ending, at(2026, 10, 24, 9, 0)) == at(2026, 10, 25, 8, 0) && st_next(&ending, at(2026, 10, 25, 9, 0)) == -1);
    /* a series: 17:00 every 100 minutes for 15 hours (to 08:00, exclusive), each day */
    int64_t s0 = at(2026, 10, 24, 17, 0);
    struct st_task series = ktask("series", ST_DAILY, 17 * 60, (struct st_date){ 2026, 10, 24 }, at(2026, 10, 24, 12, 0)); series.repeat_minutes = 100; series.repeat_duration = 900;
    assert(st_next(&series, at(2026, 10, 24, 12, 0)) == s0 && st_next(&series, s0) == at(2026, 10, 24, 18, 40));
    assert(st_next(&series, at(2026, 10, 24, 23, 40)) == at(2026, 10, 25, 1, 20));                       /* across midnight */
    assert(st_next(&series, at(2026, 10, 25, 6, 20)) == at(2026, 10, 25, 17, 0));                        /* 06:20 is the last slot: 08:00 is excluded */
    assert(st_prev(&series, at(2026, 10, 25, 5, 0)) == at(2026, 10, 25, 4, 40) && st_prev(&series, at(2026, 10, 25, 12, 0)) == at(2026, 10, 25, 6, 20));
    assert(st_prev(&series, at(2026, 10, 24, 16, 59)) == -1 && st_prev(&series, s0) == s0);
    assert(st_series_end(&series, at(2026, 10, 25, 1, 20)) == at(2026, 10, 25, 8, 0) && st_series_end(&series, s0) == at(2026, 10, 25, 8, 0));
    assert(st_series_end(&series, at(2026, 10, 25, 1, 21)) == -1);                                        /* not an occurrence */
    struct st_store ss; st_init(&ss); assert(st_add(&ss, &series) == 0);
    unsigned due[ST_MAX];
    ss.t[0].last_run = s0;
    assert(st_due(&ss, at(2026, 10, 24, 18, 45), 0, due, ST_MAX) == 1);                                    /* the 18:40 slot, 5 minutes late */
    ss.t[0].last_run = at(2026, 10, 24, 18, 45);
    assert(st_due(&ss, at(2026, 10, 24, 18, 50), 0, due, ST_MAX) == 0);                                    /* that slot ran */
    ss.t[0].last_run = at(2026, 10, 24, 23, 40);
    assert(st_due(&ss, at(2026, 10, 25, 10, 0), 0, due, ST_MAX) == 0);                                     /* the window is over: the missed 06:20 slot is not run late */
    assert(st_due(&ss, at(2026, 10, 25, 1, 21), 0, due, ST_MAX) == 1);
    /* repeat on a one-time task, and the start time's own run is not repeated early */
    struct st_task once = ktask("once", ST_ONCE, 600, (struct st_date){ 2026, 10, 24 }, t0); once.repeat_minutes = 30; once.repeat_duration = 90;
    assert(st_next(&once, t0) == at(2026, 10, 24, 10, 0) && st_next(&once, at(2026, 10, 24, 10, 0)) == at(2026, 10, 24, 10, 30) &&
           st_next(&once, at(2026, 10, 24, 10, 30)) == at(2026, 10, 24, 11, 0) && st_next(&once, at(2026, 10, 24, 11, 0)) == -1);   /* 11:30 is the series' end, excluded */
    /* validation */
    struct st_task bad;
    bad = three; snprintf(bad.name, sizeof(bad.name), "b1"); bad.interval = 366; assert(valid_check(&bad) == -EINVAL);
    bad = three; snprintf(bad.name, sizeof(bad.name), "b2"); bad.kind = ST_ONCE; assert(valid_check(&bad) == -EINVAL);                 /* every N days is not a one-time schedule */
    bad = fortnight; snprintf(bad.name, sizeof(bad.name), "b3"); bad.interval = 53; assert(valid_check(&bad) == -EINVAL);
    bad = bimonthly; snprintf(bad.name, sizeof(bad.name), "b4"); bad.interval = 13; assert(valid_check(&bad) == -EINVAL);
    bad = three; snprintf(bad.name, sizeof(bad.name), "b5"); bad.month_mask = 1; assert(valid_check(&bad) == -EINVAL);
    bad = second_sun; snprintf(bad.name, sizeof(bad.name), "b6"); bad.weekday_mask = 3; assert(valid_check(&bad) == -EINVAL);             /* the Nth weekday is one weekday */
    bad = second_sun; snprintf(bad.name, sizeof(bad.name), "b7"); bad.month_week = 7; assert(valid_check(&bad) == -EINVAL);
    bad = second_sun; snprintf(bad.name, sizeof(bad.name), "b8"); bad.month_mask = 0x1000; assert(valid_check(&bad) == -EINVAL);
    bad = series; snprintf(bad.name, sizeof(bad.name), "b9"); bad.repeat_duration = 99; assert(valid_check(&bad) == -EINVAL);              /* the series must be longer than its interval */
    bad = series; snprintf(bad.name, sizeof(bad.name), "b10"); bad.repeat_minutes = 0; assert(valid_check(&bad) == -EINVAL);             /* a duration needs an interval */
    bad = three; snprintf(bad.name, sizeof(bad.name), "b11"); bad.repeat_kill = 1; assert(valid_check(&bad) == -EINVAL);                  /* stop at the end needs a series */
    bad = series; snprintf(bad.name, sizeof(bad.name), "b12"); bad.repeat_minutes = ST_REPEAT_MAX + 1; bad.repeat_duration = ST_REPEAT_MAX + 1; assert(valid_check(&bad) == -EINVAL);
    bad = event_task("e1", ST_AT_LOGON, 0, 100); bad.repeat_minutes = 10; bad.repeat_duration = 20; assert(valid_check(&bad) == -EINVAL);   /* events do not repeat */
    bad = event_task("e2", ST_AT_LOGON, 0, 100); bad.end = (struct st_date){ 2030, 1, 1 }; assert(valid_check(&bad) == -EINVAL);
    bad = event_task("e3", ST_AT_LOGON, 0, 100); snprintf(bad.boot, sizeof(bad.boot), "boot-1"); assert(valid_check(&bad) == -EINVAL);       /* only At Start carries a boot */
    bad = event_task("e4", ST_AT_START, 0, 100); snprintf(bad.boot, sizeof(bad.boot), "a|b"); assert(valid_check(&bad) == -EINVAL);
    bad = event_task("e5", ST_AT_START, 0, 100); snprintf(bad.boot, sizeof(bad.boot), "boot-1"); assert(valid_check(&bad) == 0);
    bad = ending; snprintf(bad.name, sizeof(bad.name), "b13"); bad.end = (struct st_date){ 2026, 10, 22 }; assert(valid_check(&bad) == -EINVAL);   /* ends before it starts */
    bad = once; snprintf(bad.name, sizeof(bad.name), "b14"); bad.end = (struct st_date){ 2026, 10, 30 }; assert(valid_check(&bad) == -EINVAL);
    bad = ending; snprintf(bad.name, sizeof(bad.name), "b15"); bad.end = (struct st_date){ 2026, 2, 30 }; assert(valid_check(&bad) == -EINVAL);
    /* the defaults have one spelling */
    struct st_store norm; st_init(&norm); bad = three; bad.interval = 1; snprintf(bad.name, sizeof(bad.name), "n1"); bad.kind = ST_DAILY; assert(st_add(&norm, &bad) == 0 && norm.t[0].interval == 0);
    bad = second_sun; snprintf(bad.name, sizeof(bad.name), "n2"); bad.month_mask = 0xfff; assert(st_add(&norm, &bad) == 0 && norm.t[1].month_mask == 0);
    /* file format: ext= only for what is not default, round trip, damaged lines ignored */
    struct st_store all; st_init(&all);
    struct st_task plain = ktask("plain", ST_DAILY, 60, d23, t0), stamped = event_task("boot", ST_AT_START, 0, 100); snprintf(stamped.boot, sizeof(stamped.boot), "boot-42");
    ending.repeat_minutes = 15; ending.repeat_duration = 60; ending.repeat_kill = 1; second_sun.month_mask = 1u << 5;
    assert(st_add(&all, &plain) == 0 && st_add(&all, &three) == 0 && st_add(&all, &second_sun) == 0 && st_add(&all, &ending) == 0 && st_add(&all, &stamped) == 0);
    char text2[SS_TEXT]; assert(st_save(&all, text2, sizeof(text2)) > 0);
    assert(!strstr(text2, "ext=plain|") && strstr(text2, "ext=three|3|0|0|0|0|0|-|\n") && strstr(text2, "ext=second|0|2|32|0|0|0|-|\n") &&
           strstr(text2, "ext=ending|0|0|0|15|60|1|2026-10-25|\n") && strstr(text2, "ext=boot|0|0|0|0|0|0|-|boot-42\n"));
    struct st_store back; assert(st_load(&back, text2) == 5);
    for (unsigned i = 0; i < 5; i++) {
        assert(!strcmp(back.t[i].name, all.t[i].name) && back.t[i].interval == all.t[i].interval && back.t[i].month_week == all.t[i].month_week && back.t[i].month_mask == all.t[i].month_mask);
        assert(back.t[i].repeat_minutes == all.t[i].repeat_minutes && back.t[i].repeat_duration == all.t[i].repeat_duration && back.t[i].repeat_kill == all.t[i].repeat_kill);
        assert(back.t[i].end.year == all.t[i].end.year && !strcmp(back.t[i].boot, all.t[i].boot) && st_next(&back.t[i], t0) == st_next(&all.t[i], t0));
    }
    char damaged[SS_TEXT]; snprintf(damaged, sizeof(damaged), "task=three|0|1|480|0|0|2026-10-23|%lld|-1|0|/bin/x\next=three|999|0|0|0|0|0|-|\n", (long long)t0);
    assert(st_load(&back, damaged) == 1 && back.t[0].interval == 0);                                      /* an invalid ext line leaves the task a plain daily one */
    snprintf(damaged, sizeof(damaged), "task=three|0|1|480|0|0|2026-10-23|%lld|-1|0|/bin/x\next=three|3|0|0\next=ghost|3|0|0|0|0|0|-|\next=three|3x|0|0|0|0|0|-|\n", (long long)t0);
    assert(st_load(&back, damaged) == 1 && back.t[0].interval == 0);                                      /* short, orphan and non-numeric lines are skipped */
    /* the Minute / Hourly label (round 3): stored on an ext field after the boot, round trip, dropped when it no longer describes the task */
    {
        struct st_store ser; st_init(&ser);
        struct st_task m = ktask("minute", ST_DAILY, 480, d23, t0); m.repeat_minutes = 7; m.repeat_duration = 1440; m.series = ST_SERIES_MINUTE;
        struct st_task h = ktask("hourly", ST_DAILY, 480, d23, t0); h.repeat_minutes = 120; h.repeat_duration = 1440; h.series = ST_SERIES_HOURLY;
        struct st_task odd = ktask("odd", ST_DAILY, 480, d23, t0); odd.repeat_minutes = 90; odd.repeat_duration = 1440; odd.series = ST_SERIES_HOURLY;   /* not whole hours */
        struct st_task weekly = ktask("wk", ST_WEEKLY, 480, d23, t0); weekly.weekday_mask = 2; weekly.repeat_minutes = 10; weekly.repeat_duration = 60; weekly.series = ST_SERIES_MINUTE;
        struct st_task still = ktask("still", ST_DAILY, 480, d23, t0); still.series = ST_SERIES_MINUTE;                                                    /* no repetition */
        assert(st_add(&ser, &m) == 0 && st_add(&ser, &h) == 0 && st_add(&ser, &odd) == 0 && st_add(&ser, &weekly) == 0 && st_add(&ser, &still) == 0);
        assert(ser.t[0].series == ST_SERIES_MINUTE && ser.t[1].series == ST_SERIES_HOURLY && !ser.t[2].series && !ser.t[3].series && !ser.t[4].series);
        char text3[SS_TEXT]; assert(st_save(&ser, text3, sizeof(text3)) > 0);
        assert(strstr(text3, "ext=minute|0|0|0|7|1440|0|-||1\n") && strstr(text3, "ext=hourly|0|0|0|120|1440|0|-||2\n") && strstr(text3, "ext=odd|0|0|0|90|1440|0|-|\n"));
        struct st_store again; assert(st_load(&again, text3) == 5);
        assert(again.t[0].series == ST_SERIES_MINUTE && again.t[1].series == ST_SERIES_HOURLY && !again.t[2].series && !strcmp(again.t[0].boot, "") && again.t[0].repeat_minutes == 7);
        struct st_task wrong = m; snprintf(wrong.name, sizeof(wrong.name), "w"); wrong.series = 3; assert(valid_check(&wrong) == -EINVAL);   /* unknown label */
        char bad3[SS_TEXT]; snprintf(bad3, sizeof(bad3), "task=minute|0|1|480|0|0|2026-10-23|%lld|-1|0|/bin/x\next=minute|0|0|0|7|1440|0|-||x\n", (long long)t0);
        assert(st_load(&again, bad3) == 1 && !again.t[0].series && !again.t[0].repeat_minutes);                                                       /* a damaged label leaves the plain task */
    }
    /* the boot identity: the test seam, the host's own id */
    char id[ST_BOOT]; int (*saved_source)(char *) = st_boot_source;
    st_boot_source = fake_boot; assert(st_boot_identity(id) == 0 && !strcmp(id, "boot-test") && saved_source == NULL);
    st_boot_source = NULL;
    int e = st_boot_identity(id); assert((e == 0 && id[0] && strlen(id) < ST_BOOT) || (e < 0 && !id[0]));
    puts("PASS fx-schtasks round 2: every N days/weeks/months, nth weekday, last day, months, end date, repeat series, boot identity, file format");
}
static void test_repeat_service(void)
{
    struct st_date day = { 2026, 10, 24 };
    int64_t base = at(2026, 10, 24, 7, 0);
    struct st_store s; st_init(&s);
    struct st_task rep = ktask("every10", ST_DAILY, 8 * 60, day, base); rep.repeat_minutes = 10; rep.repeat_duration = 60; rep.repeat_kill = 1;
    assert(st_add(&s, &rep) == 0);
    struct ksvc k; memset(&k, 0, sizeof(k)); k.f.now = at(2026, 10, 24, 8, 0);
    assert(st_save(&s, k.f.file, sizeof(k.f.file)) > 0); k.f.have_file = 1;
    struct ss_host h = { &k, ks_now, ks_load, ks_save, ks_launch, NULL, ks_result, ks_stop, NULL };
    struct ss_service svc; memset(&svc, 0, sizeof(svc));
    assert(ss_poll(&svc, &h) == 1 && k.f.launch_count == 1);                                              /* 08:00: the series starts */
    k.finished = 1; k.f.now = at(2026, 10, 24, 8, 3); assert(ss_poll(&svc, &h) == 0 && k.f.launch_count == 1);   /* nothing before 08:10 */
    k.finished = 0; k.f.now = at(2026, 10, 24, 8, 10); assert(ss_poll(&svc, &h) == 1 && k.f.launch_count == 2);
    k.f.now = at(2026, 10, 24, 8, 20); assert(ss_poll(&svc, &h) == 0 && k.f.launch_count == 2);          /* still running: no overlap */
    assert(k.stopped == 0);
    k.f.now = at(2026, 10, 24, 8, 59); assert(ss_poll(&svc, &h) == 0 && k.stopped == 0);
    k.f.now = at(2026, 10, 24, 9, 0); assert(ss_poll(&svc, &h) == 0 && k.stopped == 1);                   /* the series' end stops the program */
    k.f.now = at(2026, 10, 24, 9, 1); assert(ss_poll(&svc, &h) == 0 && k.stopped == 1);                   /* once */
    /* a slot missed for longer than its interval is not run late, and no stop is asked without the flag */
    k.finished = 1; k.f.now = at(2026, 10, 24, 12, 0); assert(ss_poll(&svc, &h) == 0 && k.f.launch_count == 2);
    k.f.now = at(2026, 10, 25, 8, 4); assert(ss_poll(&svc, &h) == 1 && k.f.launch_count == 3);          /* the next day's series */
    puts("PASS fx-schtasks round 2 service: repeat slots, no overlap, stop at the end of the series, no late slots");
}
int main(void)
{
    test_sysinfo(); test_meter(); test_monitor(); test_devices(); test_wizard(); test_scheduler(); test_maintenance();
    test_sources(); test_profiles(); test_performance(); test_service(); test_event_store(); test_event_service();
    test_schedule_options(); test_repeat_service();
    puts("PASS G30 system tools");
    return 0;
}
