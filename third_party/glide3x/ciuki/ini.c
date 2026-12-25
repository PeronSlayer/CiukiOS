/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** Parsing code for grabbing information from "voodoo2.ini" initialization file
**
*/
/* MODIFIED by CiukiOS on 2026-12-03, license section 3.2(d).
 * Memory-input, lifetime and checked platform glue for the complete original
 * non-Linux INI parser/interpreter, including the original section dispatch
 * and key-selection loops. Not installed or exported in the SDK.
 * See ciuki/PATCHES.md for every adaptation. */
#include "ini.h"
#ifdef CIUKI_INI_KERNEL
#include <ciuki/kernel.h>
/* Kernel modules import the kernel's bounded string primitives. These
 * local CRT spellings are private to the original compilation view. */
static const char *ini_strchr(const char *text, int ch)
{
    do { if (*text == ch) return text; } while (*text++);
    return NULL;
}
static int ini_strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static char *ini_strcpy(char *to, const char *from)
{
    memcpy(to, from, strlen(from) + 1);
    return to;
}
#define strchr ini_strchr
#define strcmp ini_strcmp
#define strcpy ini_strcpy
#else
#include <string.h>
#endif
typedef uint32_t FxU32;
typedef int FxBool;
/* The SST-1 parser's only semantic differences are its [CFG] name and
 * uppercase setting keys; both complete original variants are compiled
 * by the respective Glide recipe. The kernel can select either variant. */
#ifdef CIUKI_GLIDE_SST1
#include "gen/ini_sst1_upstream.h"
#else
#include "gen/ini_cvg_upstream.h"
#endif

static uint32_t ini_hw_read(struct cg_ini *c, unsigned offset)
{
    uint32_t value = 0;
    if (offset) c->status_run = 0;
    else if (!c->error && c->hardware.now) {
        /* Supervise the original consecutive settling reads at the access
         * seam. Other accesses/idle start a new interval. Frozen time still
         * terminates at the original 200000-read bound. */
        if (!c->status_run) {
            c->status_run = 1;
            c->status_count = 0;
        }
        /* Match the replaced wrapper's 1024-read clock cadence, avoiding
         * a clock-source access for every PCI read in the settling delay. */
        if (!(c->status_count++ & 1023u)) {
            uint64_t tick = c->hardware.now(c->hardware.ctx);
            if (c->status_count == 1) c->status_since = tick;
            else if (tick < c->status_last || tick - c->status_since > 500000u) c->error = -110;
            c->status_last = tick;
        }
    }
    if (!c->error) c->error = c->hardware.read(c->hardware.ctx, offset, &value);
    return value;
}
static void ini_hw_write(struct cg_ini *c, unsigned offset, uint32_t value)
{
    c->status_run = 0;
    if (!c->error) c->error = c->hardware.write(c->hardware.ctx, offset, value);
}
static uint32_t ini_hw_config_read(struct cg_ini *c, unsigned offset)
{
    c->status_run = 0;
    uint32_t value = 0;
    if (!c->error) c->error = c->hardware.config_read(c->hardware.ctx, offset, &value);
    return value;
}
static void ini_hw_config_write(struct cg_ini *c, unsigned offset, uint32_t value)
{
    c->status_run = 0;
    if (!c->error) c->error = c->hardware.config_write(c->hardware.ctx, offset, value);
}
static void ini_hw_idle(struct cg_ini *c)
{
    c->status_run = 0;
    if (!c->error) c->error = c->hardware.idle(c->hardware.ctx);
}
/* Integer clock parameters, already computed by the original host search.
 * The original register-programming bodies perform no floating point. */
struct ini_hw_clock { unsigned freq, clkTiming_M, clkTiming_N, clkTiming_P, clkTiming_L, clkTiming_IB; };
#include "gen/ini_sst1_hardware.h"
#include "gen/ini_cvg_hardware.h"

static int hardware_dac_read(void *opaque, unsigned address, uint32_t *value)
{
    struct cg_ini *c = opaque;
    *value = c->sst1 ? ini_sst1_sst1InitDacRd(c, NULL, address) : ini_cvg_sst1InitDacRd(c, NULL, address);
    return c->error;
}
static int hardware_dac_write(void *opaque, unsigned address, uint32_t value)
{
    struct cg_ini *c = opaque;
    if (c->sst1) ini_sst1_sst1InitDacWr(c, NULL, address, value);
    else ini_cvg_sst1InitDacWr(c, NULL, address, value);
    return c->error;
}
static int hardware_bind(struct cg_ini *c, const struct cg_ini_hardware *hardware)
{
    if (!c || !hardware || !hardware->read || !hardware->write || !hardware->config_read ||
        !hardware->config_write || !hardware->idle) return -22;
    c->hardware = *hardware;
    c->dac = (struct cg_ini_dac){c, hardware_dac_read, hardware_dac_write};
    c->error = 0;
    c->status_run = 0;
    return 0;
}
static int hardware_end(struct cg_ini *c, int ok)
{
    c->hardware = (struct cg_ini_hardware){0};
    c->dac = (struct cg_ini_dac){0};
    return c->error ? c->error : ok ? 0 : -19;
}
int cg_ini_hardware_detect(struct cg_ini *c, const struct cg_ini_hardware *hardware)
{
    if (!cg_ini_has_dac(c)) return -22;
    int e = hardware_bind(c, hardware);
    if (e) return e;
    /* A non-null private token passes the original base validity test. All
     * actual accesses have been replaced with checked offset callbacks. */
    int ok = c->sst1 ? ini_sst1_sst1InitDacDetect(c, c) : ini_cvg_sst1InitDacDetect(c, c);
    return hardware_end(c, ok);
}
int cg_ini_hardware_default_detect(int sst1, const struct cg_ini_hardware *hardware, unsigned *type)
{
    if (!type) return -22;
    struct cg_ini context = {.sst1 = sst1 != 0};
    int e = hardware_bind(&context, hardware);
    if (e) return e;
    int ok = context.sst1 ? ini_sst1_sst1InitDacDetect(&context, &context) :
                           ini_cvg_sst1InitDacDetect(&context, &context);
    e = hardware_end(&context, ok);
    if (!e) *type = context.detected_type;
    return e;
}
int cg_ini_hardware_default_program(int sst1, const struct cg_ini_hardware *hardware, unsigned type,
                                    enum cg_ini_program kind, const struct cg_ini_clock *clock, unsigned video16)
{
    if (type > 2 || video16 > 1 ||
        (kind != CG_INI_VIDEO && kind != CG_INI_MEMCLOCK && kind != CG_INI_VIDEOMODE)) return -22;
    if (kind != CG_INI_VIDEOMODE && (!clock || clock->m > 127 || clock->n > 31 || clock->p > 3 ||
                                    clock->l > 15 || clock->ib > 15)) return -22;
    struct cg_ini context = {.sst1 = sst1 != 0};
    int e = hardware_bind(&context, hardware);
    if (e) return e;
    struct ini_hw_clock timing = {0};
    if (clock) timing = (struct ini_hw_clock){.clkTiming_M = clock->m, .clkTiming_N = clock->n,
        .clkTiming_P = clock->p, .clkTiming_L = clock->l, .clkTiming_IB = clock->ib};
    struct cg_ini *c = &context;
    int ok;
#define INI_BUILTIN(chip) \
    (kind == CG_INI_VIDEO ? (type == 1 ? ini_##chip##_sst1InitSetVidClkICS(c, c, &timing) : \
                                       ini_##chip##_sst1InitSetVidClkATT(c, c, &timing)) : \
     kind == CG_INI_MEMCLOCK ? (type == 1 ? ini_##chip##_sst1InitSetGrxClkICS(c, c, &timing) : \
                                          ini_##chip##_sst1InitSetGrxClkATT(c, c, &timing)) : \
     (type == 1 ? ini_##chip##_sst1InitSetVidModeICS(c, c, video16) : \
                  ini_##chip##_sst1InitSetVidModeATT(c, c, video16)))
    ok = c->sst1 ? INI_BUILTIN(sst1) : INI_BUILTIN(cvg);
#undef INI_BUILTIN
    return hardware_end(c, ok);
}
int cg_ini_hardware_run(struct cg_ini *c, const struct cg_ini_hardware *hardware, enum cg_ini_program kind,
                        unsigned width, unsigned height, unsigned refresh, unsigned video16)
{
    if (kind != CG_INI_VIDEO && kind != CG_INI_MEMCLOCK && kind != CG_INI_VIDEOMODE) return -22;
    if (!cg_ini_has_dac(c)) return -22;
    int e = hardware_bind(c, hardware);
    if (e) return e;
    struct ini_hw_clock clock = {.freq = width};
    int ok;
    if (kind == CG_INI_VIDEO)
        ok = c->sst1 ? ini_sst1_sst1InitSetVidClkINI(c, c, width, height, refresh, video16) :
                       ini_cvg_sst1InitSetVidClkINI(c, c, width, height, refresh, video16);
    else if (kind == CG_INI_MEMCLOCK)
        ok = c->sst1 ? ini_sst1_sst1InitSetGrxClkINI(c, c, &clock) : ini_cvg_sst1InitSetGrxClkINI(c, c, &clock);
    else
        ok = c->sst1 ? ini_sst1_sst1InitSetVidModeINI(c, c, width) : ini_cvg_sst1InitSetVidModeINI(c, c, width);
    return hardware_end(c, ok);
}

void cg_ini_destroy(struct cg_ini *c)
{
    if (!c) return;
    struct cg_ini_memory m = c->memory;
    while (c->allocations) ini_free(c, c->allocations + 1);
    m.free(m.ctx, c);
}
int cg_ini_parse(const struct cg_ini_memory *memory, int sst1, const char *text, size_t bytes, struct cg_ini **out)
{
    if (!out) return -22;
    *out = NULL;
    if (!memory || !memory->alloc || !memory->free || !text || bytes > CG_INI_MAX_TEXT) return -22;
    size_t longest = 0, line = 0;
    for (size_t i = 0; i < bytes; i++) {
        if (!text[i]) return -22;
        if (text[i] == '\n') { if (line > longest) longest = line; line = 0; }
        else line++;
    }
    if (line > longest) longest = line;
    struct cg_ini *c = memory->alloc(memory->ctx, sizeof(*c));
    if (!c) return -12;
    memset(c, 0, sizeof(*c)); c->memory = *memory; c->used = sizeof(*c); c->sst1 = !!sst1;
    c->line_bytes = (int)longest + 3;
    char *buffer = ini_alloc(c, (size_t)c->line_bytes);
    struct ini_file file = {(const unsigned char *)text, bytes, 0};
    int inCfg = 0, inDac = 0, ok = buffer != NULL;
    /* Complete original sst1InitVoodooFile section-dispatch loop. Platform
     * file discovery belongs to the caller; partial last lines are retained. */
    while (ok && sst1InitFgets(c, buffer, &file)) {
        buffer[strlen(buffer)-1] = 0;
        if (!strcmp(buffer, sst1 ? "[CFG]" : "[VOODOO2]")) {
            inCfg = 1; inDac = 0; continue;
        } else if (!strcmp(buffer, "[DAC]")) {
            c->parse_dac = NULL;
            inCfg = 0; inDac = 1; continue;
        } else if (buffer[0] == '[') {
            inCfg = 0; inDac = 0; continue;
        }
        if (inCfg) ok = sst1InitParseFieldCfg(c, buffer);
        else if (inDac) ok = sst1InitParseFieldDac(c, buffer);
    }
    if (!ok || c->error) {
        int error = c->error ? c->error : -22;
        cg_ini_destroy(c); return error;
    }
    ini_free(c, buffer);
    c->source = ini_alloc(c, bytes + 1u);
    if (!c->source) { int error = c->error; cg_ini_destroy(c); return error; }
    memcpy(c->source, text, bytes);
    c->source_bytes = bytes;
    *out = c;
    return 0;
}
const char *cg_ini_get(const struct cg_ini *c, const char *name)
{
    if (!c || !name || strlen(name) >= kMaxEnvVarLen) return NULL;
    char key[kMaxEnvVarLen];
    strcpy(key, name);
    for (char *p = key; *p; p++) {
        if (c->sst1 && *p >= 'a' && *p <= 'z') *p -= 'a' - 'A';
        if (!c->sst1 && *p >= 'A' && *p <= 'Z') *p += 'a' - 'A';
    }
    for (sst1InitEnvVarStruct *v = c->envVarsBase; v; v = v->nextVar)
        if (!strcmp(key, v->envVariable)) return v->envValue;
    return NULL;
}
const char *cg_ini_source(const struct cg_ini *c, size_t *bytes)
{
    if (bytes) *bytes = c ? c->source_bytes : 0;
    return c ? c->source : NULL;
}
int cg_ini_has_dac(const struct cg_ini *c) { return c && c->dacStructBase != NULL; }
static int dac_bind(struct cg_ini *c, const struct cg_ini_dac *dac)
{
    if (!c || !dac || !dac->read || !dac->write) return -22;
    c->dac = *dac; c->error = 0;
    return 0;
}
int cg_ini_detect(struct cg_ini *c, const struct cg_ini_dac *dac)
{
    int e = dac_bind(c, dac);
    if (e) return e;
    int ok = sst1InitDacDetectINI(c, NULL);
    c->dac = (struct cg_ini_dac){0};
    return c->error ? c->error : ok ? 0 : -19;
}
int cg_ini_run(struct cg_ini *c, const struct cg_ini_dac *dac, enum cg_ini_program kind,
               unsigned width, unsigned height, unsigned refresh, unsigned video16)
{
    int e = dac_bind(c, dac);
    if (e) return e;
    int ok = 0;
    if (c->iniDac) {
        if (kind == CG_INI_VIDEO) {
            for (sst1InitDacSetVideoStruct *p = c->iniDac->setVideo; p; p = p->nextSetVideo)
                if (p->width == width && p->height == height && p->refresh == refresh && p->video16BPP == video16) {
                    ok = sst1InitExecuteDacRdWr(c, NULL, p->setVideoRdWr);
                    if (ok || c->error) break;
                }
        } else if (kind == CG_INI_MEMCLOCK) {
            for (sst1InitDacSetMemClkStruct *p = c->iniDac->setMemClk; p; p = p->nextSetMemClk)
                if (p->frequency == width) {
                    ok = sst1InitExecuteDacRdWr(c, NULL, p->setMemClkRdWr);
                    if (ok || c->error) break;
                }
        } else if (kind == CG_INI_VIDEOMODE) {
            for (sst1InitDacSetVideoModeStruct *p = c->iniDac->setVideoMode; p; p = p->nextSetVideoMode)
                if (p->video16BPP == width) {
                    ok = sst1InitExecuteDacRdWr(c, NULL, p->setVideoModeRdWr);
                    if (ok || c->error) break;
                }
        }
    }
    c->dac = (struct cg_ini_dac){0};
    return c->error ? c->error : ok ? 0 : -19;
}
const char *cg_ini_manufacturer(const struct cg_ini *c) { return c && c->iniDac ? c->iniDac->dacManufacturer : NULL; }
const char *cg_ini_device(const struct cg_ini *c) { return c && c->iniDac ? c->iniDac->dacDevice : NULL; }
