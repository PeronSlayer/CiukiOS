/* fx-brightset: the IBM ThinkPad \CMOS brightness command, copied from the
 * T23/T30 DSDT and Linux v6.12 thinkpad_acpi.c (sources and the AML in
 * ciuki/thinkpad_cmos.h). Pure: no kernel state, all I/O through
 * struct tp_cmos_io; host tests link it alone.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/thinkpad_cmos.h>
#include <ciuki/backlight.h>
#include <ciuki/abi.h>
#include <stddef.h>

/* AML byte strings of the T23 (TP-1A) and T30 (TP-1I) DSDTs. Opcodes:
 * ACPI 2.0c 17.2 (OpRegionOp 5B 80, FieldOp 5B 81, MethodOp 14, AcquireOp
 * 5B 23, ReleaseOp 5B 27, SleepOp 5B 22, StoreOp 70, WhileOp A2, LEqualOp
 * 93, ReturnOp A4, Arg0-4 68-6C, Local0 60, BytePrefix 0A, DWordPrefix
 * 0C, WordPrefix 0B, RootChar 5C). */
static const uint8_t sig_smi0[] = {
    0x5b, 0x80, 'S', 'M', 'I', '0', 0x01, 0x0a, 0xb2, 0x0a, 0x01,       /* OperationRegion (SMI0, SystemIO, 0xB2, 1) */
    0x5b, 0x81, 0x0b, 'S', 'M', 'I', '0', 0x01, 'A', 'P', 'M', 'C', 0x08 /* Field (SMI0, ByteAcc...) { APMC, 8 } */
};
static const uint8_t sig_mnvs_field[] = {
    0x5b, 0x81, 0x28, 'M', 'N', 'V', 'S', 0x00,  /* Field (MNVS, AnyAcc, NoLock, Preserve) */
    0x00, 0x80, 0xe0, 0x07,                      /* Offset (0xFC0): 0x7E00 reserved bits */
    'C', 'M', 'D', '_', 0x08, 'E', 'R', 'R', '_', 0x20,
    'P', 'A', 'R', '0', 0x20, 'P', 'A', 'R', '1', 0x20, 'P', 'A', 'R', '2', 0x20, 'P', 'A', 'R', '3', 0x20
};
static const uint8_t sig_smi[] = {
    0x14, 0x46, 0x05, 'S', 'M', 'I', '_', 0x05,                     /* Method (SMI, 5) */
    0x5b, 0x23, 'M', 'S', 'M', 'I', 0xff, 0xff,                     /* Acquire (MSMI, 0xFFFF) */
    0x70, 0x68, 'C', 'M', 'D', '_', 0x70, 0x69, 'P', 'A', 'R', '0', /* CMD = Arg0, PAR0 = Arg1 */
    0x70, 0x6a, 'P', 'A', 'R', '1', 0x70, 0x6b, 'P', 'A', 'R', '2', /* PAR1 = Arg2, PAR2 = Arg3 */
    0x70, 0x6c, 'P', 'A', 'R', '3',                                 /* PAR3 = Arg4 */
    0x70, 0x0a, 0xf5, 'A', 'P', 'M', 'C',                           /* APMC = 0xF5 */
    0xa2, 0x13, 0x93, 'E', 'R', 'R', '_', 0x0a, 0x01,               /* While (ERR == 1) */
    0x5b, 0x22, 0x0a, 0x64, 0x70, 0x0a, 0xf5, 'A', 'P', 'M', 'C',   /* { Sleep (100); APMC = 0xF5 } */
    0x70, 'P', 'A', 'R', '0', 0x60,                                 /* Local0 = PAR0 */
    0x5b, 0x27, 'M', 'S', 'M', 'I', 0xa4, 0x60                      /* Release (MSMI); Return (Local0) */
};
static const uint8_t sig_cmos[] = {
    0x14, 0x14, 'C', 'M', 'O', 'S', 0x01,                           /* Method (CMOS, 1) */
    0xa4, 'S', 'M', 'I', '_', 0x0a, 0x02, 0x68, 0x0a, 0x00, 0x0a, 0x00, 0x0a, 0x00 /* Return (SMI (2, Arg0, 0, 0, 0)) */
};
static const uint8_t sig_q14[] = {0x14, 0x0d, '_', 'Q', '1', '4', 0x00, 0x5c, 'C', 'M', 'O', 'S', 0x0a, 0x04};
static const uint8_t sig_q15[] = {0x14, 0x0d, '_', 'Q', '1', '5', 0x00, 0x5c, 'C', 'M', 'O', 'S', 0x0a, 0x05};
/* OperationRegion (MNVS, SystemMemory, DWord base, Word 0x1000). */
static const uint8_t sig_mnvs_head[] = {0x5b, 0x80, 'M', 'N', 'V', 'S', 0x00, 0x0c};
static const uint8_t sig_mnvs_tail[] = {0x0b, 0x00, 0x10};

static bool same(const uint8_t *a, const uint8_t *b, size_t n)
{
    for (size_t i = 0; i < n; i++) if (a[i] != b[i]) return false;
    return true;
}
/* Occurrences of `sig` in the table (0, 1 or 2 = "more than one"). */
static unsigned count(const uint8_t *t, uint32_t len, const uint8_t *sig, size_t n, uint32_t *at)
{
    unsigned found = 0;
    for (uint32_t i = 0; n <= len && i <= len - n && found < 2; i++)
        if (t[i] == sig[0] && same(t + i, sig, n)) { if (!found && at) *at = i; found++; }
    return found;
}

int tp_cmos_dsdt_match(const uint8_t *t, uint32_t len, struct tp_cmos_mailbox *out, const char **why)
{
    static const struct { const uint8_t *sig; size_t n; const char *name; } parts[] = {
        {sig_smi0, sizeof(sig_smi0), "apmc"}, {sig_mnvs_field, sizeof(sig_mnvs_field), "mailbox"},
        {sig_smi, sizeof(sig_smi), "smi"}, {sig_cmos, sizeof(sig_cmos), "cmos"},
        {sig_q14, sizeof(sig_q14), "q14"}, {sig_q15, sizeof(sig_q15), "q15"},
    };
    const char *dummy;
    if (!why) why = &dummy;
    *why = "table";
    if (!t || !out || len < 36 || !same(t, (const uint8_t *)"DSDT", 4)) return -ENOENT;
    for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++)
        if (count(t, len, parts[i].sig, parts[i].n, NULL) != 1) { *why = parts[i].name; return -ENOENT; }
    /* The MNVS region: one OperationRegion named MNVS, with the exact shape. */
    *why = "mnvs";
    uint32_t at = 0;
    if (count(t, len, sig_mnvs_head, sizeof(sig_mnvs_head), &at) != 1) return -ENOENT;
    at += sizeof(sig_mnvs_head);
    if (len - at < 4 + sizeof(sig_mnvs_tail) || !same(t + at + 4, sig_mnvs_tail, sizeof(sig_mnvs_tail))) return -ENOENT;
    uint32_t base = t[at] | (uint32_t)t[at + 1] << 8 | (uint32_t)t[at + 2] << 16 | (uint32_t)t[at + 3] << 24;
    if (!base || base > UINT32_MAX - TP_CMOS_MNVS_LENGTH + 1u) return -ENOENT;
    out->mnvs = base;
    out->phys = base + TP_CMOS_MAILBOX;
    *why = "ok";
    return 0;
}

static void put32(volatile uint8_t *p, uint32_t v)
{ for (unsigned i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t get32(const volatile uint8_t *p)
{ return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* One trigger under the exclusive hook. `first` stores the request. */
struct trigger { const struct tp_cmos_io *io; uint8_t cmd; bool first; uint32_t err, par0; };
static int trigger_step(void *arg)
{
    struct trigger *t = arg;
    volatile uint8_t *m = t->io->mailbox;
    if (t->first) {
        /* SMI (0x02, cmd, 0, 0, 0), stores in the AML's order. */
        m[TP_CMOS_OFF_CMD] = TP_CMOS_SMI_FUNCTION;
        put32(m + TP_CMOS_OFF_PAR0, t->cmd);
        put32(m + TP_CMOS_OFF_PAR1, 0);
        put32(m + TP_CMOS_OFF_PAR2, 0);
        put32(m + TP_CMOS_OFF_PAR3, 0);
    }
    t->io->apmc(t->io->ctx, TP_CMOS_APMC_VALUE);
    t->err = get32(m + TP_CMOS_OFF_ERR);
    t->par0 = get32(m + TP_CMOS_OFF_PAR0);
    return 0;
}
static int trigger(struct trigger *t)
{
    return t->io->exclusive ? t->io->exclusive(t->io->ctx, trigger_step, t) : trigger_step(t);
}

int tp_cmos_command(const struct tp_cmos_io *io, uint8_t cmd, struct tp_cmos_result *r)
{
    struct tp_cmos_result local;
    if (!r) r = &local;
    *r = (struct tp_cmos_result){0};
    struct trigger t = {io, cmd, true, 0, 0};
    int e = trigger(&t);
    if (e) return e;
    t.first = false;
    while ((r->err = t.err) == TP_CMOS_BUSY_ERR) {
        if (r->retries == TP_CMOS_BUSY_RETRIES) return -EBUSY;
        io->sleep_ms(io->ctx, TP_CMOS_BUSY_SLEEP_MS);
        r->retries++;
        if (trigger(&t)) return -EBUSY;
    }
    r->par0 = t.par0;
    return 0;
}

unsigned tp_cmos_level(const struct tp_cmos_io *io) { return backlight_thinkpad_level(io->nvram(io->ctx)); }

/* The NVRAM level, re-read until it equals `want` (bounded). */
static unsigned settle(const struct tp_cmos_io *io, unsigned want)
{
    unsigned level = tp_cmos_level(io);
    for (unsigned i = 0; level != want && i < TP_CMOS_SETTLE_READS; i++) {
        io->sleep_ms(io->ctx, TP_CMOS_SETTLE_MS);
        level = tp_cmos_level(io);
    }
    return level;
}

int tp_cmos_probe(const struct tp_cmos_io *io, struct tp_cmos_probe *p)
{
    *p = (struct tp_cmos_probe){0};
    p->before = tp_cmos_level(io);
    bool up = p->before < BACKLIGHT_TP_MAXLVL;
    unsigned want = up ? p->before + 1 : p->before - 1;
    p->first = (uint8_t)(up ? TP_CMOS_BRIGHTNESS_UP : TP_CMOS_BRIGHTNESS_DOWN);
    int e = tp_cmos_command(io, p->first, &p->r1);
    if (e) {
        /* -EAGAIN: the exclusive hook refused, nothing was triggered. */
        p->stepped = p->restored = tp_cmos_level(io);
        p->verdict = TP_CMOS_BUSY;
        if (e == -EAGAIN) p->first = 0;
        return e;
    }
    p->stepped = settle(io, want);
    /* The reverse is issued whenever the first command completed: if the
     * firmware moved the backlight without recording it, this undoes it. */
    p->second = (uint8_t)(up ? TP_CMOS_BRIGHTNESS_DOWN : TP_CMOS_BRIGHTNESS_UP);
    e = tp_cmos_command(io, p->second, &p->r2);
    p->restored = settle(io, p->before);
    if (e) p->verdict = TP_CMOS_BUSY;
    else if (p->stepped == p->before) p->verdict = TP_CMOS_NO_CHANGE;
    else if (p->stepped != want) p->verdict = TP_CMOS_WRONG_STEP;
    else if (p->restored != p->before) p->verdict = TP_CMOS_NOT_RESTORED;
    else p->verdict = TP_CMOS_PROVEN;
    return p->verdict == TP_CMOS_PROVEN ? 0 : e ? e : -EIO;
}

const char *tp_cmos_verdict_name(enum tp_cmos_verdict v)
{
    switch (v) {
    case TP_CMOS_PROVEN: return "proven";
    case TP_CMOS_BUSY: return "busy";
    case TP_CMOS_NO_CHANGE: return "no-change";
    case TP_CMOS_WRONG_STEP: return "wrong-step";
    case TP_CMOS_NOT_RESTORED: return "not-restored";
    }
    return "unknown";
}

uint8_t tp_hbrv_value(uint8_t raw, unsigned level)
{
    /* thinkpad_acpi tpacpi_brightness_set_ec: (lec & CMDMSK) | (value & LVLMSK). */
    return (uint8_t)((raw & TP_EC_BACKLIGHT_CMDMSK) | (level & TP_EC_BACKLIGHT_LVLMSK & ~TP_EC_BACKLIGHT_MBZ));
}
unsigned tp_hbrv_level(uint8_t raw) { return raw & TP_EC_BACKLIGHT_LVLMSK & BACKLIGHT_TP_MAXLVL; }

static bool ec_mode(const struct tp_cmos_io *io)
{ return io->mode == TP_BRIGHT_UCMS_EC && io->ec_read && io->ec_write; }
/* Register 31h to `level`; counts the write, keeps the first error. */
static void hbrv_write(const struct tp_cmos_io *io, struct tp_bright_set *o, unsigned level)
{
    if (!o->ec_valid || o->ec_error) return;
    uint8_t v = tp_hbrv_value(o->ec_after, level);
    int e = io->ec_write(io->ctx, TP_EC_BACKLIGHT, v);
    o->ec_writes++;
    if (e) { o->ec_error = e; return; }
    o->ec_after = v;   /* what was written; the final read-back checks it */
}

int tp_bright_set_level(const struct tp_cmos_io *io, unsigned target, struct tp_bright_set *out)
{
    struct tp_bright_set local;
    struct tp_bright_set *o = out ? out : &local;
    unsigned current = tp_cmos_level(io);
    *o = (struct tp_bright_set){.from = current, .target = target, .final = current,
                                .mode = ec_mode(io) ? TP_BRIGHT_UCMS_EC : TP_BRIGHT_UCMS};
    if (target > BACKLIGHT_TP_MAXLVL) return o->error = -EINVAL;
    if (o->mode == TP_BRIGHT_UCMS_EC) {
        o->ec_error = io->ec_read(io->ctx, TP_EC_BACKLIGHT, &o->ec_before);
        o->ec_valid = !o->ec_error;
        o->ec_after = o->ec_before;
    }
    int e = 0;
    if (target != current) {
        /* thinkpad_acpi tpacpi_brightness_set_ucmsstep; ibm-acpi
         * brightness_write adds the register write of each step. */
        uint8_t cmd = (uint8_t)(target > current ? TP_CMOS_BRIGHTNESS_UP : TP_CMOS_BRIGHTNESS_DOWN);
        int inc = target > current ? 1 : -1;
        for (unsigned i = current; i != target; i = (unsigned)((int)i + inc)) {
            e = tp_cmos_command(io, cmd, &o->last);
            o->steps++;
            if (e) break;
            if (o->mode == TP_BRIGHT_UCMS_EC) hbrv_write(io, o, (unsigned)((int)i + inc));
        }
        o->final = e ? tp_cmos_level(io) : settle(io, target);
    }
    if (o->mode == TP_BRIGHT_UCMS_EC && o->ec_valid) {
        /* The panel follows the firmware's record, whatever the loop did. */
        if (!o->ec_error && tp_hbrv_level(o->ec_after) != o->final) hbrv_write(io, o, o->final);
        if (o->ec_writes && !o->ec_error) {
            uint8_t back = 0, wrote = o->ec_after;
            int r = io->ec_read(io->ctx, TP_EC_BACKLIGHT, &back);
            if (r) o->ec_error = r;
            else {
                o->ec_after = back;
                if (tp_hbrv_level(back) != tp_hbrv_level(wrote)) o->ec_error = -EIO;
            }
        }
    }
    if (e) return o->error = e;
    if (o->final != target) return o->error = -EIO;
    return o->error = o->mode == TP_BRIGHT_UCMS_EC ? (o->ec_error ? o->ec_error : 0) : 0;
}

int tp_cmos_set_level(const struct tp_cmos_io *io, unsigned target, unsigned *final, unsigned *steps,
                      struct tp_cmos_result *last)
{
    struct tp_cmos_io ucms = *io;
    ucms.mode = TP_BRIGHT_UCMS;
    struct tp_bright_set o;
    int e = tp_bright_set_level(&ucms, target, &o);
    if (final) *final = o.final;
    if (steps) *steps = o.steps;
    if (last) *last = o.last;
    return e;
}

enum tp_hbrv_verdict tp_hbrv_qualify(const struct tp_cmos_io *io, unsigned nvram_level, uint8_t *raw, int *error)
{
    uint8_t v = 0;
    int e = 0;
    enum tp_hbrv_verdict verdict;
    if (!io->ec_read || !io->ec_write) verdict = TP_HBRV_NO_EC;
    else if ((e = io->ec_read(io->ctx, TP_EC_BACKLIGHT, &v)) != 0) verdict = TP_HBRV_READ_ERROR;
    else if (v & TP_EC_BACKLIGHT_MBZ) verdict = TP_HBRV_RESERVED_BIT;
    else if (tp_hbrv_level(v) != nvram_level) verdict = TP_HBRV_MISMATCH;
    else verdict = TP_HBRV_MATCH;
    if (raw) *raw = v;
    if (error) *error = e;
    return verdict;
}

const char *tp_hbrv_verdict_name(enum tp_hbrv_verdict v)
{
    switch (v) {
    case TP_HBRV_MATCH: return "match";
    case TP_HBRV_MISMATCH: return "mismatch";
    case TP_HBRV_RESERVED_BIT: return "bit4-set";
    case TP_HBRV_READ_ERROR: return "read-error";
    case TP_HBRV_NO_EC: return "no-ec";
    }
    return "unknown";
}

enum tp_bright_mode tp_bright_select(enum tp_bright_option opt, enum tp_hbrv_verdict v, const char **reason)
{
    const char *dummy;
    if (!reason) reason = &dummy;
    if (opt == TP_BRIGHT_OPT_UCMS) { *reason = "tpbright=ucms"; return TP_BRIGHT_UCMS; }
    if (v == TP_HBRV_NO_EC) { *reason = "no-ec"; return TP_BRIGHT_UCMS; }
    if (v == TP_HBRV_READ_ERROR) { *reason = "read-error"; return TP_BRIGHT_UCMS; }
    if (opt == TP_BRIGHT_OPT_EC) { *reason = "tpbright=ec"; return TP_BRIGHT_UCMS_EC; }
    if (v == TP_HBRV_MATCH) { *reason = "qualified"; return TP_BRIGHT_UCMS_EC; }
    *reason = tp_hbrv_verdict_name(v);
    return TP_BRIGHT_UCMS;
}

const char *tp_bright_mode_name(enum tp_bright_mode m)
{ return m == TP_BRIGHT_UCMS_EC ? "ucms+ec" : "ucms"; }

/* Exact token over the bounded options (ecpoll= rules). */
static bool has_token(const char *s, unsigned size, const char *token, unsigned n)
{
    unsigned i = 0;
    while (s && i < size && s[i]) {
        while (i < size && s[i] && (unsigned char)s[i] <= 32) i++;
        unsigned start = i;
        while (i < size && s[i] && (unsigned char)s[i] > 32) i++;
        if (i - start == n && same((const uint8_t *)s + start, (const uint8_t *)token, n)) return true;
    }
    return false;
}
enum tp_bright_option tp_bright_option(const char *s, unsigned size)
{
    if (has_token(s, size, "tpbright=0", 10)) return TP_BRIGHT_OPT_OFF;
    if (has_token(s, size, "tpbright=ucms", 13)) return TP_BRIGHT_OPT_UCMS;
    if (has_token(s, size, "tpbright=ec", 11)) return TP_BRIGHT_OPT_EC;
    return TP_BRIGHT_OPT_AUTO;
}
bool tp_cmos_option_off(const char *s, unsigned size) { return tp_bright_option(s, size) == TP_BRIGHT_OPT_OFF; }
