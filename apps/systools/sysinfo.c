/* SY-1 System Information tree and SY-3 Resource Meter. SPDX-License-Identifier: MIT */
#include "systools.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "l10n.h"

static int add(struct si_tree *t, int parent, unsigned kind, const char *label, const char *fmt, ...) __attribute__((format(printf, 5, 6)));
static int add(struct si_tree *t, int parent, unsigned kind, const char *label, const char *fmt, ...)
{
    if (t->count >= SI_NODES) { t->overflow = 1; return -1; }
    struct si_node *n = &t->n[t->count];
    memset(n, 0, sizeof(*n));
    n->parent = parent; n->kind = kind; n->depth = parent < 0 ? 0 : t->n[parent].depth + 1;
    snprintf(n->label, sizeof(n->label), "%s", label);
    if (fmt) { va_list ap; va_start(ap, fmt); vsnprintf(n->value, sizeof(n->value), fmt, ap); va_end(ap); }
    return (int)t->count++;
}
static const char *const class_name[CIUKI_DEVICE_CLASSES] = {
    N_("System devices"), N_("Display"), N_("Keyboard"), N_("Mouse"), N_("Disk drives"), "CD-ROM", N_("Sound"), N_("Network"), N_("Ports"),
    N_("PCMCIA socket") };
static const char *state_text(unsigned s)
{
    return s == CIUKI_DEVICE_READY ? _("Working properly") : s == CIUKI_DEVICE_ABSENT ? _("Not present") :
           s == CIUKI_DEVICE_QUARANTINED ? _("Stopped (problem)") : _("Using firmware settings");
}
static int overlap(const struct ciuki_device_resource *a, const struct ciuki_device_resource *b)
{
    if (a->type != b->type) return 0;
    if (a->type == CIUKI_RESOURCE_IRQ || a->type == CIUKI_RESOURCE_DMA) return a->start == b->start;
    /* A retained BAR base without its extent cannot prove a conflict. */
    if ((a->flags | b->flags) & CIUKI_RESOURCE_UNKNOWN_SIZE) return 0;
    uint64_t ae = a->end > a->start ? a->end : a->start + 1, be = b->end > b->start ? b->end : b->start + 1;
    return a->start < be && b->start < ae;
}
/* core/devices.c publishes the controller's leases on its logical children
 * too. Those are views of one controller, not independent claimants. Use the
 * inventory IDs and driver, never equal names or addresses as identity. */
static unsigned controller(const struct ciuki_device_record *d)
{
    if (d->id >= 0x30001u && d->id <= 0x30003u &&
        (!strcmp(d->driver,"i8042") || !strcmp(d->driver,"firmware-input"))) return 0x30001u;
    if (!strcmp(d->driver,"ata-pio") || !strcmp(d->driver,"sata-libata")) {
        if (d->id >= 0x40000u && d->id < 0x40010u) return d->id;
        if (d->id >= 0x40100u && d->id < 0x40120u) return 0x40000u + (d->id-0x40100u)/2;
    }
    return 0;
}
static int same_owner(const struct ciuki_device_record *x, const struct ciuki_device_record *y)
{
    return (controller(x) && controller(x)==controller(y) && !strcmp(x->driver,y->driver)) ||
        (x->vendor && x->vendor==y->vendor && x->device==y->device && x->bus==y->bus &&
         x->slot==y->slot && x->function==y->function);
}
static const char *res_label(unsigned type)
{ return type == CIUKI_RESOURCE_IO ? "I/O" : type == CIUKI_RESOURCE_IRQ ? "IRQs" : type == CIUKI_RESOURCE_DMA ? "DMA" : _("Memory"); }

void si_build(struct si_tree *t, const struct si_input *in)
{
    memset(t, 0, sizeof(*t));
    const struct ciuki_devices_info *d = in->devices;
    unsigned count = d ? (d->count > CIUKI_DEVICES_MAX ? CIUKI_DEVICES_MAX : d->count) : 0;
    int sys = add(t, -1, SI_CATEGORY, _("System Information"), NULL);
    add(t, sys, SI_ITEM, _("System"), "%s", in->os_build[0] ? in->os_build : "CiukiOS");
    if (d) {
        add(t, sys, SI_ITEM, _("Processor"), "%s", d->cpu_brand[0] ? d->cpu_brand : d->cpu_vendor);
        add(t, sys, SI_ITEM, _("CPU family/model/stepping"), "%u/%u/%u", d->cpu_family, d->cpu_model, d->cpu_stepping);
        /* fx-aboutui: the CPUID identity the kernel exports (call 76 version 3) and the build as users read it. */
        if (d->cpu_signature) add(t, sys, SI_ITEM, _("CPU signature"), _("%08X, brand index %u"), (unsigned)d->cpu_signature, d->cpu_brand_index);
        if (d->cpu_cache_source != CIUKI_CPU_CACHE_NONE) {
            if (d->cpu_cache_l1d_kb || d->cpu_cache_l1i_kb)
                add(t, sys, SI_ITEM, _("L1 cache"), _("%u KB data, %u KB instruction"), d->cpu_cache_l1d_kb, d->cpu_cache_l1i_kb);
            if (d->cpu_cache_l2_kb) add(t, sys, SI_ITEM, _("L2 cache"), _("%u KB"), d->cpu_cache_l2_kb);
            if (d->cpu_cache_l3_kb) add(t, sys, SI_ITEM, _("L3 cache"), _("%u KB"), d->cpu_cache_l3_kb);
        }
        if (d->build_number) add(t, sys, SI_ITEM, _("Build number"), "%u", d->build_number);
    }
    add(t, sys, SI_ITEM, _("Memory"), _("%llu KB RAM, %llu KB free"), (unsigned long long)in->memory_total_kib,
        (unsigned long long)in->memory_free_kib);
    add(t, sys, SI_ITEM, _("System resources"), _("%u%% free"), in->gdi_free_pct < in->user_free_pct ? in->gdi_free_pct : in->user_free_pct);
    int hw = add(t, -1, SI_CATEGORY, _("Hardware Resources"), NULL);
    /* Conflicts/Sharing: overlapping I/O or memory, identical DMA; IRQ sharing is listed, not a conflict. */
    int conflicts = add(t, hw, SI_CATEGORY, "Conflicts/Sharing", NULL);
    unsigned n_conf = 0, n_share = 0;
    for (unsigned i = 0; i < count; i++)
        for (unsigned j = i + 1; j < count; j++) {
            const struct ciuki_device_record *x = &d->devices[i], *y = &d->devices[j];
            if (same_owner(x,y)) continue;
            for (unsigned a = 0; a < d->devices[i].resource_count && a < CIUKI_DEVICE_RESOURCES; a++)
                for (unsigned b = 0; b < d->devices[j].resource_count && b < CIUKI_DEVICE_RESOURCES; b++)
                    if (overlap(&d->devices[i].resources[a], &d->devices[j].resources[b])) {
                        char what[SI_LABEL];
                        snprintf(what, sizeof(what), "%s %llx", res_label(d->devices[i].resources[a].type),
                                 (unsigned long long)d->devices[i].resources[a].start);
                        if (d->devices[i].resources[a].type == CIUKI_RESOURCE_IRQ) {
                            /* Emitted once per participant below, not once
                             * for each pair (49 participants make 1176 pairs). */
                        } else {
                            n_conf++;
                            add(t, conflicts, SI_ITEM, what, _("Conflict: %s / %s"), d->devices[i].name, d->devices[j].name);
                        }
                    }
        }
    for (unsigned i=0;i<count;i++)
        for (unsigned a=0;a<d->devices[i].resource_count && a<CIUKI_DEVICE_RESOURCES;a++) {
            const struct ciuki_device_resource *r=&d->devices[i].resources[a];
            if (r->type!=CIUKI_RESOURCE_IRQ) continue;
            int shared=0,first=1,alias=0;
            for (unsigned j=0;j<count;j++)
                for (unsigned b=0;b<d->devices[j].resource_count && b<CIUKI_DEVICE_RESOURCES;b++) {
                    if (!overlap(r,&d->devices[j].resources[b])) continue;
                    if (j==i || same_owner(&d->devices[i],&d->devices[j])) {
                        if (j<i || (j==i && b<a)) alias=1;
                    } else shared=1;
                    if (j<i) first=0;
                }
            if (!shared || alias) continue;
            char what[SI_LABEL]; snprintf(what,sizeof(what),_("IRQs %llu"),(unsigned long long)r->start);
            add(t,conflicts,SI_ITEM,what,_("IRQ shared: %s"),d->devices[i].name);
            if(first)n_share++;
        }
    t->conflicts = n_conf;
    if (conflicts>=0) {
        if (!n_conf && !n_share) snprintf(t->n[conflicts].value, SI_VALUE, _("No conflicts"));
        else snprintf(t->n[conflicts].value, SI_VALUE, _("%u conflict(s), %u shared IRQ(s)"), n_conf, n_share);
    }
    for (unsigned type = CIUKI_RESOURCE_IO; type <= CIUKI_RESOURCE_MEMORY; type++) {
        static const unsigned order[] = { CIUKI_RESOURCE_DMA, CIUKI_RESOURCE_IO, CIUKI_RESOURCE_IRQ, CIUKI_RESOURCE_MEMORY };
        unsigned ty = order[type];
        int cat = add(t, hw, SI_CATEGORY, ty == CIUKI_RESOURCE_IO ? "I/O" : ty == CIUKI_RESOURCE_IRQ ? "IRQs" :
                      ty == CIUKI_RESOURCE_DMA ? "DMA" : _("Memory"), NULL);
        for (unsigned i = 0; i < count; i++)
            for (unsigned r = 0; r < d->devices[i].resource_count && r < CIUKI_DEVICE_RESOURCES; r++) {
                const struct ciuki_device_resource *x = &d->devices[i].resources[r];
                if (x->type != ty) continue;
                char range[SI_LABEL];
                if (ty == CIUKI_RESOURCE_IRQ || ty == CIUKI_RESOURCE_DMA) snprintf(range, sizeof(range), "%llu", (unsigned long long)x->start);
                else if (x->flags & CIUKI_RESOURCE_UNKNOWN_SIZE) snprintf(range, sizeof(range), "%08llX", (unsigned long long)x->start);
                else snprintf(range, sizeof(range), "%08llX-%08llX", (unsigned long long)x->start, (unsigned long long)(x->end - 1));
                add(t, cat, SI_ITEM, range, "%s", d->devices[i].name);
            }
    }
    int comp = add(t, -1, SI_CATEGORY, _("Components"), NULL);
    for (unsigned c = 0; c < CIUKI_DEVICE_CLASSES; c++) {
        int cat = -1;
        for (unsigned i = 0; i < count; i++) {
            if (d->devices[i].class_id != c) continue;
            if (cat < 0) cat = add(t, comp, SI_CATEGORY, _(class_name[c]), NULL);
            add(t, cat, SI_ITEM, d->devices[i].name, "%s; driver %s", state_text(d->devices[i].state),
                d->devices[i].driver[0] ? d->devices[i].driver : C_("driver", "none"));
        }
    }
    int prob = add(t, comp, SI_CATEGORY, _("Problem Devices"), NULL);
    unsigned problems = 0;
    for (unsigned i = 0; i < count; i++)
        if (d->devices[i].state == CIUKI_DEVICE_QUARANTINED) {
            problems++;
            add(t, prob, SI_ITEM, d->devices[i].name, "%s", d->devices[i].reason[0] ? d->devices[i].reason : state_text(d->devices[i].state));
        }
    if (prob>=0) snprintf(t->n[prob].value, SI_VALUE, problems ? P_("%u device(s)", "%u device(s)", problems) : _("No problems detected"), problems);
    int soft = add(t, -1, SI_CATEGORY, _("Software Environment"), NULL);
    int drv = add(t, soft, SI_CATEGORY, _("System Drivers"), NULL);
    if (d)
        for (unsigned i = 0; i < d->driver_count && i < CIUKI_DRIVERS_MAX; i++)
            add(t, drv, SI_ITEM, d->drivers[i].name, _("build %s; %u device(s)"), d->drivers[i].build, d->drivers[i].bound_devices);
    add(t, soft, SI_ITEM, _("Running Tasks"), "%u", in->processes);
    int tools = add(t, -1, SI_CATEGORY, _("Tools"), NULL);
    add(t, tools, SI_ITEM, _("Device Manager"), _("Control Panel > System"));
    add(t, tools, SI_ITEM, _("System Monitor"), _("Accessories > System Tools"));
    add(t, tools, SI_ITEM, _("Resource Meter"), _("Accessories > System Tools"));
    add(t, tools, SI_ITEM, _("Hardware Report"), _("Accessories > System Tools"));
}
int si_find(const struct si_tree *t, const char *label)
{
    for (unsigned i = 0; i < t->count; i++) if (!strcmp(t->n[i].label, label)) return (int)i;
    return -1;
}
unsigned si_children(const struct si_tree *t, int parent)
{
    unsigned c = 0;
    for (unsigned i = 0; i < t->count; i++) if (t->n[i].parent == parent) c++;
    return c;
}
size_t si_export(const struct si_tree *t, char *out, size_t cap)
{
    size_t at = 0;
    for (unsigned i = 0; i < t->count; i++) {
        const struct si_node *n = &t->n[i];
        int w = snprintf(out + at, cap - at, "%*s%s%s%s\r\n", (int)n->depth * 2, "", n->label, n->value[0] ? "\t" : "", n->value);
        if (w < 0 || (size_t)w >= cap - at) { if (cap) out[0] = 0; return 0; }
        at += (size_t)w;
    }
    return at;
}
