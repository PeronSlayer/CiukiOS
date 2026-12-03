/* Registry projection dump for the independent Python oracle (pointprint_registry_cases.py).
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libprint/pointprint_registry.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void dump(const struct pp_reg_key *k)
{
    uint8_t digest[32]; assert(!pp_reg_digest(k, digest));
    printf("KEY %s\n", k->path);
    for (uint32_t i = 0; i < k->count; i++) {
        const struct pp_reg_value *v = &k->values[i];
        printf("VALUE %s|%u|", v->name, v->type);
        for (uint32_t b = 0; b < v->bytes; b++) printf("%02x", v->data[b]);
        printf("\n");
    }
    printf("DIGEST ");
    for (unsigned i = 0; i < 32; i++) printf("%02x", digest[i]);
    printf("\n");
}
static struct pp_metadata *metadata(unsigned variant)
{
    struct pp_metadata *m = calloc(1, sizeof(*m)); assert(m);
    m->peer = PP_WIN98; m->revision = 7;
    strcpy(m->model, variant == 2 ? "HP LaserJet 4 Plus" : "HP LaserJet 4");
    strcpy(m->environment, PP_ENVIRONMENT);
    strcpy(m->source, "\\\\server\\PRINTER$");
    strcpy(m->driver, "unidrv.dll"); strcpy(m->data, "hplj4.drv"); strcpy(m->config, "hplj4.drv");
    strcpy(m->datatype, variant == 2 ? "EMF" : "RAW");
    if (variant == 1) {
        /* No help file, no monitor: only ICONLIB.DLL is dependent. */
        const char *files[] = {"unidrv.dll", "hplj4.drv", "iconlib.dll"};
        m->count = 3; for (uint32_t i = 0; i < m->count; i++) strcpy(m->files[i].name, files[i]);
    } else {
        strcpy(m->help, "unidrv.hlp");
        if (variant == 2) strcpy(m->monitor, "hpljmon.dll");
        const char *files[] = {"unidrv.dll", "hplj4.drv", "unidrv.hlp", "iconlib.dll", "ttfonts.dat", "fonts.fot"};
        m->count = 6; for (uint32_t i = 0; i < m->count; i++) strcpy(m->files[i].name, files[i]);
    }
    return m;
}
int main(void)
{
    struct pp_reg_key *k = calloc(1, sizeof(*k)); assert(k);
    struct pp_metadata *m;
    for (unsigned variant = 0; variant < 3; variant++) {
        m = metadata(variant);
        int e = pp_reg_driver(m, m->model, k);
        printf("DRIVER %u %d\n", variant, e);
        if (!e) dump(k);
        free(m);
    }
    /* Refusals: wrong environment, bad key name, bad names. */
    m = metadata(0); strcpy(m->environment, "Windows NT x86");
    assert(pp_reg_driver(m, "x", k) == -EINVAL && !k->count && !k->path[0]);
    strcpy(m->environment, PP_ENVIRONMENT);
    assert(pp_reg_driver(m, "a\\b", k) == -EINVAL && pp_reg_driver(m, "", k) == -EINVAL && pp_reg_driver(NULL, "x", k) == -EINVAL);
    char longname[200]; memset(longname, 'n', sizeof(longname)); longname[128] = 0;
    assert(pp_reg_driver(m, longname, k) == -EINVAL);
    longname[127] = 0; int e = pp_reg_driver(m, longname, k); assert(!e);
    free(m);
    struct pp_reg_printer *p = calloc(1, sizeof(*p)); assert(p);
    strcpy(p->name, "Laser on SERVER"); strcpy(p->share, "LASER"); strcpy(p->port, "\\\\SERVER\\LASER");
    strcpy(p->driver, "HP LaserJet 4"); strcpy(p->comment, "Hallway");
    e = pp_reg_printer(p, k); printf("PRINTER 0 %d\n", e); assert(!e); dump(k);
    /* Explicit values, a default DEVMODE and a custom data type/processor. */
    strcpy(p->datatype, "EMF"); strcpy(p->print_processor, "hpproc"); strcpy(p->location, "Floor 1");
    strcpy(p->parameters, "-x"); strcpy(p->separator, "sep.sep");
    p->attributes = 0x8 | 0x40; p->priority = 5; p->default_priority = 3; p->start_time = 60; p->until_time = 1200; p->status = 1;
    p->devmode_bytes = 8; memcpy(p->devmode, "\x01\x02\x03\x04\x05\x06\x07\x08", 8);
    e = pp_reg_printer(p, k); printf("PRINTER 1 %d\n", e); assert(!e); dump(k);
    assert(pp_reg_find(k, "printer driver") && !pp_reg_find(k, "Nope") && !pp_reg_find(NULL, "x"));
    /* Refusals. */
    struct pp_reg_printer *q = malloc(sizeof(*q)); assert(q);
    *q = *p; q->priority = 100; assert(pp_reg_printer(q, k) == -EINVAL && !k->count);
    *q = *p; q->start_time = 1440; assert(pp_reg_printer(q, k) == -EINVAL);
    *q = *p; q->devmode_bytes = 3; assert(pp_reg_printer(q, k) == -EINVAL);
    *q = *p; q->devmode_bytes = PP_REG_DEVMODE_BYTES + 1; assert(pp_reg_printer(q, k) == -EINVAL);
    *q = *p; strcpy(q->name, "a\\b"); assert(pp_reg_printer(q, k) == -EILSEQ);
    *q = *p; q->port[0] = 0; assert(pp_reg_printer(q, k) == -EINVAL);
    *q = *p; strcpy(q->comment, "bad\ttab"); assert(pp_reg_printer(q, k) == -EILSEQ);
    *q = *p; memset(q->driver, 'd', sizeof(q->driver)); assert(pp_reg_printer(q, k) == -EINVAL);
    /* WIN.INI projection. */
    char devices[PP_PATH], ports[PP_PATH];
    assert(!pp_reg_winini_device(p, "hplj4.drv", devices, ports));
    printf("WININI %s|%s\n", devices, ports);
    assert(pp_reg_winini_device(p, "a/b", devices, ports) == -EILSEQ || pp_reg_winini_device(p, "", devices, ports) == -EINVAL);
    assert(pp_reg_digest(NULL, (uint8_t[32]){0}) == -EINVAL);
    free(q); free(p); free(k);
    return 0;
}
