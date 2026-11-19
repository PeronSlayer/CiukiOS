/* fx-brightset: the ThinkPad \CMOS brightness command (drivers/thinkpad_cmos.c)
 * against a twin of the T23 firmware: the DSDT signature check (synthetic
 * tables built from the T23/T30 AML strings, no firmware bytes copied
 * beyond those method bodies), the SMI (2, cmd, 0, 0, 0) mailbox protocol,
 * the boot read-back proof and Linux's UCMS step loop.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <stdio.h>
#include <string.h>
#include <ciuki/thinkpad_cmos.h>
#include <ciuki/backlight.h>
#include <ciuki/thinkpad_ec.h>
#include <ciuki/abi.h>

static unsigned failures, checks;
#define CHECK(x) do { checks++; if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); failures++; } } while (0)

/* NVRAM offsets are /dev/nvram offsets: CMOS = 14 + offset (Linux nvram.c). */
_Static_assert(BACKLIGHT_TP_CMOS == 0x6c, "brightness CMOS index");
_Static_assert(THINKPAD_EC_NVRAM_MIXER_CMOS == 0x6e, "mixer CMOS index");

/* ---- the twin: SMM handler of APMC F5h, function 2 (\CMOS) ---- */
struct twin {
    uint8_t mailbox[TP_CMOS_MAILBOX_LENGTH];
    uint8_t nvram;            /* CMOS 6Ch: level bits 0-2 (bit 3 unused), upper bits kept */
    unsigned level;           /* the panel's real level 0..7 */
    bool records;             /* the firmware writes the level to NVRAM */
    bool dead;                /* the SMI does nothing */
    bool inverted;            /* 4 dims, 5 brightens (a wrong copy) */
    unsigned busy;            /* SMIs answered with ERR = 1 */
    unsigned smis, bad, sleeps, slept_ms;
    uint8_t last_cmd;
};
static uint32_t rd32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void wr32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static void twin_apmc(void *ctx, uint8_t value)
{
    struct twin *t = ctx;
    t->smis++;
    if (value != TP_CMOS_APMC_VALUE || t->mailbox[TP_CMOS_OFF_CMD] != TP_CMOS_SMI_FUNCTION ||
        rd32(t->mailbox + TP_CMOS_OFF_PAR1) || rd32(t->mailbox + TP_CMOS_OFF_PAR2) || rd32(t->mailbox + TP_CMOS_OFF_PAR3)) {
        t->bad++; return;
    }
    if (t->busy) { t->busy--; wr32(t->mailbox + TP_CMOS_OFF_ERR, 1); return; }
    wr32(t->mailbox + TP_CMOS_OFF_ERR, 0);
    if (t->dead) return;
    uint32_t cmd = rd32(t->mailbox + TP_CMOS_OFF_PAR0);
    t->last_cmd = (uint8_t)cmd;
    bool up = cmd == TP_CMOS_BRIGHTNESS_UP, down = cmd == TP_CMOS_BRIGHTNESS_DOWN;
    if (t->inverted) { bool x = up; up = down; down = x; }
    if (up && t->level < 7) t->level++;
    if (down && t->level > 0) t->level--;
    if (t->records) t->nvram = (uint8_t)((t->nvram & 0xf0) | t->level);
    wr32(t->mailbox + TP_CMOS_OFF_PAR0, 0);   /* the handler's return value */
}
static void twin_sleep(void *ctx, uint32_t ms) { struct twin *t = ctx; t->sleeps++; t->slept_ms += ms; }
static uint8_t twin_nvram(void *ctx) { return ((struct twin *)ctx)->nvram; }
static struct tp_cmos_io io_of(struct twin *t)
{ return (struct tp_cmos_io){t, t->mailbox, twin_apmc, twin_sleep, twin_nvram, NULL}; }
static struct twin t23(unsigned level)
{ struct twin t = {0}; t.level = level; t.records = true; t.nvram = (uint8_t)(0x20 | level); return t; }

/* ---- synthetic DSDTs ---- */
static const uint8_t smi0[] = {0x5b, 0x80, 'S', 'M', 'I', '0', 0x01, 0x0a, 0xb2, 0x0a, 0x01,
    0x5b, 0x81, 0x0b, 'S', 'M', 'I', '0', 0x01, 'A', 'P', 'M', 'C', 0x08};
static const uint8_t field[] = {0x5b, 0x81, 0x28, 'M', 'N', 'V', 'S', 0x00, 0x00, 0x80, 0xe0, 0x07,
    'C', 'M', 'D', '_', 0x08, 'E', 'R', 'R', '_', 0x20, 'P', 'A', 'R', '0', 0x20, 'P', 'A', 'R', '1', 0x20,
    'P', 'A', 'R', '2', 0x20, 'P', 'A', 'R', '3', 0x20};
static const uint8_t smi[] = {0x14, 0x46, 0x05, 'S', 'M', 'I', '_', 0x05, 0x5b, 0x23, 'M', 'S', 'M', 'I', 0xff, 0xff,
    0x70, 0x68, 'C', 'M', 'D', '_', 0x70, 0x69, 'P', 'A', 'R', '0', 0x70, 0x6a, 'P', 'A', 'R', '1',
    0x70, 0x6b, 'P', 'A', 'R', '2', 0x70, 0x6c, 'P', 'A', 'R', '3', 0x70, 0x0a, 0xf5, 'A', 'P', 'M', 'C',
    0xa2, 0x13, 0x93, 'E', 'R', 'R', '_', 0x0a, 0x01, 0x5b, 0x22, 0x0a, 0x64, 0x70, 0x0a, 0xf5, 'A', 'P', 'M', 'C',
    0x70, 'P', 'A', 'R', '0', 0x60, 0x5b, 0x27, 'M', 'S', 'M', 'I', 0xa4, 0x60};
static const uint8_t cmos[] = {0x14, 0x14, 'C', 'M', 'O', 'S', 0x01, 0xa4, 'S', 'M', 'I', '_', 0x0a, 0x02, 0x68,
    0x0a, 0x00, 0x0a, 0x00, 0x0a, 0x00};
static const uint8_t q14[] = {0x14, 0x0d, '_', 'Q', '1', '4', 0x00, 0x5c, 'C', 'M', 'O', 'S', 0x0a, 0x04};
static const uint8_t q15[] = {0x14, 0x0d, '_', 'Q', '1', '5', 0x00, 0x5c, 'C', 'M', 'O', 'S', 0x0a, 0x05};
static const uint8_t filler[] = {0x10, 0x05, 0x5c, 0x5f, 0x53, 0x42, 0x5f};   /* Scope (\_SB_) */

struct table { uint8_t b[1024]; uint32_t n; };
static uint8_t *find(uint8_t *hay, size_t n, const uint8_t *needle, size_t m)
{
    for (size_t i = 0; i + m <= n; i++) if (!memcmp(hay + i, needle, m)) return hay + i;
    return NULL;
}
static void put(struct table *t, const void *p, size_t n) { memcpy(t->b + t->n, p, n); t->n += (uint32_t)n; }
static void mnvs(struct table *t, uint32_t base, uint16_t length)
{
    const uint8_t head[] = {0x5b, 0x80, 'M', 'N', 'V', 'S', 0x00, 0x0c};
    uint8_t v[7] = {(uint8_t)base, (uint8_t)(base >> 8), (uint8_t)(base >> 16), (uint8_t)(base >> 24),
                    0x0b, (uint8_t)length, (uint8_t)(length >> 8)};
    put(t, head, sizeof(head)); put(t, v, sizeof(v));
}
/* skip: index of the part to leave out (-1 none); twice: index to repeat. */
static struct table dsdt(uint32_t base, int skip, int twice)
{
    struct table t = {0};
    put(&t, "DSDT", 4); memset(t.b + 4, 0, 32); t.n = 36;
    const struct { const uint8_t *p; size_t n; } parts[] = {
        {smi0, sizeof(smi0)}, {field, sizeof(field)}, {smi, sizeof(smi)}, {cmos, sizeof(cmos)}, {q14, sizeof(q14)}, {q15, sizeof(q15)}};
    put(&t, filler, sizeof(filler));
    if (skip != 6) mnvs(&t, base, 0x1000);
    if (twice == 6) mnvs(&t, base, 0x1000);
    for (int i = 0; i < 6; i++) {
        if (i != skip) put(&t, parts[i].p, parts[i].n);
        if (i == twice) put(&t, parts[i].p, parts[i].n);
        put(&t, filler, sizeof(filler));
    }
    return t;
}

static void test_match(void)
{
    struct tp_cmos_mailbox box; const char *why = 0;
    struct table t = dsdt(0x3ff7b000u, -1, -1);
    CHECK(!tp_cmos_dsdt_match(t.b, t.n, &box, &why) && box.mnvs == 0x3ff7b000u && box.phys == 0x3ff7bfc0u && !strcmp(why, "ok"));
    t = dsdt(0x0ff7b000u, -1, -1);   /* the T30's base (256 MiB) */
    CHECK(!tp_cmos_dsdt_match(t.b, t.n, &box, &why) && box.mnvs == 0x0ff7b000u);
    static const char *names[] = {"apmc", "mailbox", "smi", "cmos", "q14", "q15", "mnvs"};
    for (int i = 0; i < 7; i++) {
        t = dsdt(0x3ff7b000u, i, -1);
        CHECK(tp_cmos_dsdt_match(t.b, t.n, &box, &why) == -ENOENT && !strcmp(why, names[i]));
        t = dsdt(0x3ff7b000u, -1, i);   /* ambiguous: twice */
        CHECK(tp_cmos_dsdt_match(t.b, t.n, &box, &why) == -ENOENT && !strcmp(why, names[i]));
    }
    /* One byte different in each signature refuses the table. */
    struct table g = dsdt(0x3ff7b000u, -1, -1);
    uint8_t *p = find(g.b, g.n, smi, sizeof(smi));
    p[48] = 0xf6;   /* APMC = 0xF6: another SMI function */
    CHECK(tp_cmos_dsdt_match(g.b, g.n, &box, &why) == -ENOENT && !strcmp(why, "smi"));
    g = dsdt(0x3ff7b000u, -1, -1);
    p = find(g.b, g.n, cmos, sizeof(cmos)); p[13] = 0x03;   /* SMI (3, ...) */
    CHECK(tp_cmos_dsdt_match(g.b, g.n, &box, &why) == -ENOENT && !strcmp(why, "cmos"));
    g = dsdt(0x3ff7b000u, -1, -1);
    p = find(g.b, g.n, field, sizeof(field)); p[10] = 0xe1;   /* another mailbox offset */
    CHECK(tp_cmos_dsdt_match(g.b, g.n, &box, &why) == -ENOENT && !strcmp(why, "mailbox"));
    g = dsdt(0x3ff7b000u, -1, -1);
    p = find(g.b, g.n, smi0, sizeof(smi0)); p[8] = 0xb3;   /* another port */
    CHECK(tp_cmos_dsdt_match(g.b, g.n, &box, &why) == -ENOENT && !strcmp(why, "apmc"));
    g = dsdt(0x3ff7b000u, -1, -1);
    p = find(g.b, g.n, q14, sizeof(q14)); p[13] = 0x05;   /* _Q14 -> \CMOS (5): q14 missing, q15 twice */
    CHECK(tp_cmos_dsdt_match(g.b, g.n, &box, &why) == -ENOENT && !strcmp(why, "q14"));
    /* MNVS shape: SystemIO, a different length, a zero base. */
    { struct table m = {0}; m = dsdt(0x3ff7b000u, 6, -1); mnvs(&m, 0x3ff7b000u, 0x0800);
      CHECK(tp_cmos_dsdt_match(m.b, m.n, &box, &why) == -ENOENT && !strcmp(why, "mnvs")); }
    { struct table m = dsdt(0, -1, -1); CHECK(tp_cmos_dsdt_match(m.b, m.n, &box, &why) == -ENOENT && !strcmp(why, "mnvs")); }
    { struct table m = dsdt(0xfffff000u, -1, -1); CHECK(!tp_cmos_dsdt_match(m.b, m.n, &box, &why) && box.phys == 0xffffffc0u); }
    { struct table m = dsdt(0xfffff001u, -1, -1); CHECK(tp_cmos_dsdt_match(m.b, m.n, &box, &why) == -ENOENT); }
    /* Not a DSDT, too short, NULL. */
    t = dsdt(0x3ff7b000u, -1, -1); t.b[0] = 'S';
    CHECK(tp_cmos_dsdt_match(t.b, t.n, &box, &why) == -ENOENT && !strcmp(why, "table"));
    CHECK(tp_cmos_dsdt_match(t.b, 20, &box, &why) == -ENOENT);
    CHECK(tp_cmos_dsdt_match(NULL, 0, &box, NULL) == -ENOENT);
    /* A signature cut by the end of the table. */
    t = dsdt(0x3ff7b000u, -1, -1);
    CHECK(tp_cmos_dsdt_match(t.b, t.n - (uint32_t)sizeof(filler) - 3, &box, &why) == -ENOENT && !strcmp(why, "q15"));
}

static void test_command(void)
{
    struct twin t = t23(3); struct tp_cmos_io io = io_of(&t); struct tp_cmos_result r;
    memset(t.mailbox, 0xaa, sizeof(t.mailbox));   /* stale mailbox: every field is written */
    CHECK(!tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_UP, &r) && t.smis == 1 && !t.bad && t.level == 4 && r.err == 0 &&
          r.par0 == 0 && !r.retries && t.last_cmd == 4);
    /* Busy: re-triggered every 100 ms, as the AML's While (ERR == 1). */
    t.busy = 3;
    CHECK(!tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_DOWN, &r) && r.retries == 3 && t.smis == 5 && t.slept_ms == 300 && t.level == 3);
    /* Busy forever: bounded (the AML would loop). */
    t = t23(3); io = io_of(&t); t.busy = 1000;
    CHECK(tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_UP, &r) == -EBUSY && r.retries == TP_CMOS_BUSY_RETRIES &&
          t.smis == TP_CMOS_BUSY_RETRIES + 1 && t.slept_ms == TP_CMOS_BUSY_RETRIES * TP_CMOS_BUSY_SLEEP_MS && t.level == 3);
    /* NULL result accepted. */
    t = t23(0); io = io_of(&t);
    CHECK(!tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_UP, NULL) && t.level == 1);
}

static void test_probe(void)
{
    struct tp_cmos_probe p;
    for (unsigned l = 0; l <= 7; l++) {
        struct twin t = t23(l); struct tp_cmos_io io = io_of(&t);
        CHECK(!tp_cmos_probe(&io, &p) && p.verdict == TP_CMOS_PROVEN && p.before == l && p.restored == l &&
              p.stepped == (l < 7 ? l + 1 : 6) && p.first == (l < 7 ? 4 : 5) && p.second == (l < 7 ? 5 : 4) &&
              t.level == l && t.smis == 2 && !t.bad && t.nvram == (0x20 | l));
    }
    /* The firmware does not record the level: no proof, the panel restored. */
    struct twin t = t23(2); t.records = false; struct tp_cmos_io io = io_of(&t);
    CHECK(tp_cmos_probe(&io, &p) == -EIO && p.verdict == TP_CMOS_NO_CHANGE && t.level == 2 && t.smis == 2 &&
          t.slept_ms == TP_CMOS_SETTLE_READS * TP_CMOS_SETTLE_MS);
    /* A dead SMI. */
    t = t23(5); t.dead = true; io = io_of(&t);
    CHECK(tp_cmos_probe(&io, &p) == -EIO && p.verdict == TP_CMOS_NO_CHANGE && t.level == 5);
    /* Commands the other way round (not the T23's): wrong step, restored. */
    t = t23(3); t.inverted = true; io = io_of(&t);
    CHECK(tp_cmos_probe(&io, &p) == -EIO && p.verdict == TP_CMOS_WRONG_STEP && p.stepped == 2 && t.level == 3);
    /* Inverted at level 0: the first command is a no-op at the bottom, the
     * reverse brightens: the panel ends one step up (the residual of an
     * unrecorded or reversed pair at a limit), and no proof. */
    t = t23(0); t.inverted = true; io = io_of(&t);
    CHECK(tp_cmos_probe(&io, &p) == -EIO && p.verdict == TP_CMOS_NO_CHANGE && t.level == 1 && p.restored == 1);
    /* First command busy forever: no second command. */
    t = t23(4); t.busy = 1000; io = io_of(&t);
    CHECK(tp_cmos_probe(&io, &p) == -EBUSY && p.verdict == TP_CMOS_BUSY && !p.second && t.level == 4);
    CHECK(strcmp(tp_cmos_verdict_name(TP_CMOS_NOT_RESTORED), "not-restored") == 0 &&
          strcmp(tp_cmos_verdict_name(TP_CMOS_PROVEN), "proven") == 0 && strcmp(tp_cmos_verdict_name(TP_CMOS_BUSY), "busy") == 0 &&
          strcmp(tp_cmos_verdict_name((enum tp_cmos_verdict)99), "unknown") == 0);
}

/* A twin whose second SMI is busy forever, and one that drops the reverse. */
struct twin_step { struct twin t; unsigned calls, busy_from, drop_from; };
static void step_apmc(void *ctx, uint8_t v)
{
    struct twin_step *s = ctx;
    s->calls++;
    if (s->busy_from && s->calls >= s->busy_from) s->t.busy = 1;
    if (s->drop_from && s->calls >= s->drop_from) { s->t.smis++; wr32(s->t.mailbox + TP_CMOS_OFF_ERR, 0); return; }
    twin_apmc(&s->t, v);
}
static void step_sleep(void *ctx, uint32_t ms) { twin_sleep(&((struct twin_step *)ctx)->t, ms); }
static uint8_t step_nvram(void *ctx) { return ((struct twin_step *)ctx)->t.nvram; }
static void test_probe_second(void)
{
    struct tp_cmos_probe p;
    struct twin_step s = {t23(4), 0, 2, 0};
    struct tp_cmos_io io = {&s, s.t.mailbox, step_apmc, step_sleep, step_nvram, NULL};
    CHECK(tp_cmos_probe(&io, &p) == -EBUSY && p.verdict == TP_CMOS_BUSY && p.stepped == 5 && p.second == 5);
    struct twin_step d = {t23(4), 0, 0, 2};
    struct tp_cmos_io io2 = {&d, d.t.mailbox, step_apmc, step_sleep, step_nvram, NULL};
    CHECK(tp_cmos_probe(&io2, &p) == -EIO && p.verdict == TP_CMOS_NOT_RESTORED && p.stepped == 5 && p.restored == 5);
}

static void test_set(void)
{
    unsigned final, steps; struct tp_cmos_result r;
    struct twin t = t23(1); struct tp_cmos_io io = io_of(&t);
    CHECK(!tp_cmos_set_level(&io, 6, &final, &steps, &r) && final == 6 && steps == 5 && t.level == 6 && t.smis == 5 && t.last_cmd == 4);
    CHECK(!tp_cmos_set_level(&io, 0, &final, &steps, &r) && final == 0 && steps == 6 && t.level == 0 && t.last_cmd == 5);
    unsigned before = t.smis;
    CHECK(!tp_cmos_set_level(&io, 0, &final, &steps, NULL) && steps == 0 && t.smis == before);   /* equal: no SMI */
    CHECK(tp_cmos_set_level(&io, 8, &final, &steps, &r) == -EINVAL && t.smis == before);
    /* Read-back failure. */
    t = t23(3); t.records = false; io = io_of(&t);
    CHECK(tp_cmos_set_level(&io, 5, &final, &steps, &r) == -EIO && final == 3 && steps == 2 && t.level == 5);
    /* Busy mid-way: stops, reports the level reached. */
    struct twin_step s = {t23(2), 0, 3, 0};
    struct tp_cmos_io sio = {&s, s.t.mailbox, step_apmc, step_sleep, step_nvram, NULL};
    CHECK(tp_cmos_set_level(&sio, 7, &final, &steps, &r) == -EBUSY && steps == 3 && final == 4 && r.retries == TP_CMOS_BUSY_RETRIES);
    /* The upper NVRAM bits survive (the firmware's own toggle bits). */
    t = t23(2); t.nvram = 0xa2; io = io_of(&t);
    CHECK(!tp_cmos_set_level(&io, 3, &final, NULL, NULL) && t.nvram == 0xa3 && tp_cmos_level(&io) == 3);
}

/* The exclusive hook: every trigger (first and busy re-triggers) runs
 * inside it with the mailbox stores; a refusal triggers nothing. */
struct lock_twin { struct twin t; unsigned entered, refuse_from, calls; bool inside; };
static void lock_apmc(void *ctx, uint8_t v)
{
    struct lock_twin *l = ctx;
    CHECK(l->inside);   /* OUT 0B2h only under the lock */
    twin_apmc(&l->t, v);
}
static void lock_sleep(void *ctx, uint32_t ms) { struct lock_twin *l = ctx; CHECK(!l->inside); twin_sleep(&l->t, ms); }
static uint8_t lock_nvram(void *ctx) { return ((struct lock_twin *)ctx)->t.nvram; }
static int lock_run(void *ctx, int (*step)(void *), void *arg)
{
    struct lock_twin *l = ctx;
    l->calls++;
    if (l->refuse_from && l->calls >= l->refuse_from) return -EAGAIN;
    l->entered++; l->inside = true;
    int r = step(arg);
    l->inside = false;
    return r;
}
static void test_exclusive(void)
{
    struct tp_cmos_result r; struct tp_cmos_probe p; unsigned final, steps;
    struct lock_twin l = {t23(3), 0, 0, 0, false};
    struct tp_cmos_io io = {&l, l.t.mailbox, lock_apmc, lock_sleep, lock_nvram, lock_run};
    CHECK(!tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_UP, &r) && l.entered == 1 && l.t.smis == 1 && l.t.level == 4);
    /* Busy twice: three triggers, three lock sections, sleeps outside. */
    l.t.busy = 2;
    CHECK(!tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_DOWN, &r) && r.retries == 2 && l.entered == 4 && l.t.smis == 4 && l.t.level == 3);
    /* Refused at once: nothing written, nothing triggered. */
    memset(l.t.mailbox, 0x5a, sizeof(l.t.mailbox));
    l.refuse_from = l.calls + 1;
    unsigned smis = l.t.smis;
    CHECK(tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_UP, &r) == -EAGAIN && l.t.smis == smis && l.t.mailbox[TP_CMOS_OFF_CMD] == 0x5a);
    /* The probe: -EAGAIN, first = 0, the panel untouched. */
    CHECK(tp_cmos_probe(&io, &p) == -EAGAIN && p.verdict == TP_CMOS_BUSY && !p.first && !p.second && l.t.level == 3 && l.t.smis == smis);
    /* Refused on a busy re-trigger: the command may have run: -EBUSY. */
    l.refuse_from = 0; l.calls = 0; l.t.busy = 1; l.refuse_from = 2;
    CHECK(tp_cmos_command(&io, TP_CMOS_BRIGHTNESS_UP, &r) == -EBUSY);
    /* A full set and proof under the hook. */
    struct lock_twin m = {t23(6), 0, 0, 0, false};
    struct tp_cmos_io mio = {&m, m.t.mailbox, lock_apmc, lock_sleep, lock_nvram, lock_run};
    CHECK(!tp_cmos_probe(&mio, &p) && p.verdict == TP_CMOS_PROVEN && m.entered == 2 && m.t.level == 6);
    CHECK(!tp_cmos_set_level(&mio, 1, &final, &steps, &r) && final == 1 && steps == 5 && m.entered == 7);
}

static void test_option(void)
{
    const char a[] = "safe=0 tpbright=0 ecpoll=1";
    CHECK(tp_cmos_option_off(a, sizeof(a)));
    CHECK(!tp_cmos_option_off("tpbright=1", 10) && !tp_cmos_option_off("xtpbright=0", 11) &&
          !tp_cmos_option_off("tpbright=00", 11) && !tp_cmos_option_off(NULL, 0));
    CHECK(tp_cmos_option_off("\ttpbright=0\r\n", 13));
    char cut[] = "tpbright=0"; CHECK(!tp_cmos_option_off(cut, 9));   /* bounded by size */
}

int main(void)
{
    test_match(); test_command(); test_probe(); test_probe_second(); test_set(); test_exclusive(); test_option();
    if (failures) { fprintf(stderr, "thinkpad_cmos_test: %u of %u checks failed\n", failures, checks); return 1; }
    printf("thinkpad_cmos_test: %u checks passed\n", checks);
    return 0;
}
