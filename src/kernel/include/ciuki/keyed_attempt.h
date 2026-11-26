/* Device-keyed attempts and the Automatic Skip Driver policy (fx-kmod K1,
 * docs/design/kernel-modules.md KM11).
 *
 * Windows 98 ASD "tracks device load failures by identifying the specific
 * device(s)" and disables the device after two failed attempts (Windows 98
 * Resource Kit, chapter 27, "Using Automatic Skip Driver Agent"). DM8
 * (drivers/video/attempt.c, accel-<id>-<vvvv>-<dddd>-asd.cfg files) was the
 * first implementation. This header holds the policy it applies, as pure
 * functions over one record value, so that the two stores of the one policy
 * (DM8's files, and the raw CKA1 store of audio and network modules in
 * partition sectors 10 and 11, core/keyed_attempt.c) cannot drift:
 *
 *   phases       held, counted, armed, activated;
 *   the count    one failure per boot that finds an attempt unended, the
 *                limit BOOTSTAT_SKIP_AFTER;
 *   the exemption  one per run of failures, for a leftover that the black
 *                box shows an unrelated panic ended (the attempt's own task:
 *                the display marker worker, drivers_init, the kmod worker);
 *   the retry    the user's Enable ends the key's history.
 *
 * The policy lives in this header (static inline) so that every unit that
 * links drivers/video/attempt.c keeps linking unchanged: only the CKA1
 * store needs keyed_attempt.c.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_KEYED_ATTEMPT_H
#define CIUKI_KEYED_ATTEMPT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <ciuki/bootstat.h>
#include <ciuki/blackbox.h>
#include <ciuki/hangdiag.h>

/* The boot history the policy reads; weak so a fixture without the module
 * keeps DM8's fail-closed first-failure rule (fx-glacc). */
#pragma weak hangdiag_previous
#pragma weak blackbox_replay

#define KATTEMPT_LIMIT BOOTSTAT_SKIP_AFTER

/* ---- policy: the record value --------------------------------------- */
enum kattempt_phase { KATTEMPT_HELD, KATTEMPT_COUNTED, KATTEMPT_ARMED, KATTEMPT_ACTIVATED, KATTEMPT_PHASES };
static inline const char *kattempt_phase_name(unsigned phase)
{
    static const char *const names[KATTEMPT_PHASES] = { "held", "counted", "armed", "activated" };
    return phase < KATTEMPT_PHASES ? names[phase] : "unknown";
}
/* failures: consecutive boots that found an attempt of the key unended;
 * exempt: 1 once a leftover was cleared as an unrelated panic's; boot: the
 * boot-status number of the last count or exemption; phase: where that count
 * stands (DM8: attempt.c, fx-glacc round 2); present: a record exists. */
struct kattempt_record { unsigned failures, exempt, phase; uint32_t boot; bool present; };

/* A malformed or oversized record counts as one failure with its exemption
 * used: fail toward the limit (DM8). The CKA1 store gives a key with no entry
 * the same value while the store is "recovered" (KM11). */
static inline struct kattempt_record kattempt_malformed(void)
{
    return (struct kattempt_record){ .failures = 1, .exempt = 1, .phase = KATTEMPT_ARMED, .present = true };
}

/* What the evaluation at the first activation of a key in a boot does. */
enum kattempt_action {
    KATTEMPT_NONE,           /* nothing to do */
    KATTEMPT_RESUME,         /* a cut re-arm: finish it (leftovers cleared, armed), no second count */
    KATTEMPT_CLEAR_HISTORY,  /* an activated record and no leftover: the run of failures ends */
    KATTEMPT_KEPT,           /* no leftover: the history stays */
    KATTEMPT_DISABLED,       /* at the limit with a leftover: held, the leftovers stay */
    KATTEMPT_ALREADY,       /* session: already counted this boot */
    KATTEMPT_COUNT,          /* count (or exempt) this leftover */
};
/* left: a nonempty attempt not begun by this boot exists; session: the
 * session variant; readonly: the store cannot be written. */
static inline enum kattempt_action kattempt_classify(const struct kattempt_record *r, bool left,
    bool session, bool readonly, uint32_t boot)
{
    if (r->present && r->phase == KATTEMPT_COUNTED) return readonly ? KATTEMPT_NONE : KATTEMPT_RESUME;
    if (!left) {
        if (r->present && r->phase == KATTEMPT_ACTIVATED && !readonly) return KATTEMPT_CLEAR_HISTORY;
        return r->present ? KATTEMPT_KEPT : KATTEMPT_NONE;
    }
    if (r->failures >= KATTEMPT_LIMIT) return KATTEMPT_DISABLED;
    if (session && r->present && r->boot == boot) return KATTEMPT_ALREADY;
    return KATTEMPT_COUNT;
}
/* The record after counting a leftover (KATTEMPT_COUNT). One exemption per
 * run of failures: it stays used until the run ends, so a misattributed
 * panic costs at most one more attempt than the limit. At the limit the
 * phase is held (the leftovers stay); below it, counted: the count reaches
 * storage before the leftovers are re-armed, and the caller then sets the
 * phase to armed. */
static inline struct kattempt_record kattempt_count(const struct kattempt_record *r, uint32_t boot, bool unrelated)
{
    struct kattempt_record next = *r;
    next.present = true;
    next.boot = boot;
    if (unrelated) next.exempt = 1;
    else next.failures = r->failures + 1;
    next.phase = next.failures >= KATTEMPT_LIMIT ? KATTEMPT_HELD : KATTEMPT_COUNTED;
    return next;
}
/* The session variant's "previous" answer (DM8 display_attempt_session): a
 * leftover, a held record, or a count of this very boot that no CLEAR ended. */
static inline bool kattempt_session_previous(const struct kattempt_record *r, bool left, uint32_t boot)
{
    return left || (r->present && (r->failures >= KATTEMPT_LIMIT ||
        (boot && r->boot == boot && r->phase != KATTEMPT_ACTIVATED)));
}

/* ---- policy: the unrelated-panic exemption ---------------------------- */
/* The previous boot's last panic, from its black-box replay: the PANIC
 * record must be the replay's last line (core/output.c writes it last, with
 * interrupts off; nothing is flushed after it) and its DATA records directly
 * precede it. group=context names the task whose kernel stack the panic ran
 * on (fx-hlpanic). The stack is the attempt's own when the task is the
 * attempt's worker, when it may be an interrupt handler's (IF clear with no
 * irq_save section open: the driver's ISR can run on any task's stack), or
 * the boot stack. */
struct kattempt_panic {
    bool found, context, worker, interrupt;
    char task[24];
};
static inline bool kattempt_panic_field(const char *line, size_t n, const char *key,
    const char **value, size_t *length)
{
    size_t k = __builtin_strlen(key);
    for (size_t i = 0; i + k <= n; i++) {
        if ((i && line[i-1] != ' ') || __builtin_memcmp(line + i, key, k)) continue;
        size_t j = i + k;
        while (j < n && line[j] != ' ' && line[j] != '\n' && line[j] != '\r') j++;
        *value = line + i + k; *length = j - (i + k);
        return true;
    }
    return false;
}
static inline bool kattempt_panic_has(const char *line, size_t n, const char *text)
{
    size_t k = __builtin_strlen(text);
    for (size_t i = 0; i + k <= n; i++) if (!__builtin_memcmp(line + i, text, k)) return true;
    return false;
}
static inline void kattempt_panic_parse(const char *replay, size_t n, const char *worker, struct kattempt_panic *out)
{
    *out = (struct kattempt_panic){0};
    if (!replay || !worker) return;
    size_t end = n;
    while (end && (replay[end-1] == '\n' || replay[end-1] == '\r' || replay[end-1] == ' ')) end--;
    for (unsigned lines = 0; end && lines < 8; lines++) {
        size_t start = end;
        while (start && replay[start-1] != '\n') start--;
        const char *line = replay + start;
        size_t length = end - start;
        static const char tag[] = "[blackbox] ";
        if (length >= sizeof(tag) - 1 && !__builtin_memcmp(line, tag, sizeof(tag) - 1)) { line += sizeof(tag) - 1; length -= sizeof(tag) - 1; }
        if (!lines) {
            if (!kattempt_panic_has(line, length, "probe=panic event=PANIC")) return;
            out->found = true;
        } else {
            if (!kattempt_panic_has(line, length, "probe=panic event=DATA")) return;
            const char *task, *flag, *crit;
            size_t task_n, flag_n, crit_n;
            if (kattempt_panic_has(line, length, "group=context ") && kattempt_panic_field(line, length, "task=", &task, &task_n) &&
                kattempt_panic_field(line, length, "if=", &flag, &flag_n) && kattempt_panic_field(line, length, "crit=", &crit, &crit_n)) {
                size_t name = 0;
                while (name < task_n && task[name] != '#') name++;
                size_t copy = task_n < sizeof(out->task) - 1 ? task_n : sizeof(out->task) - 1;
                __builtin_memcpy(out->task, task, copy); out->task[copy] = 0;
                out->context = true;
                out->worker = (name == __builtin_strlen(worker) && !__builtin_memcmp(task, worker, name)) ||
                    (name == 4 && !__builtin_memcmp(task, "boot", 4));
                out->interrupt = flag_n == 1 && flag[0] == '0' && crit_n == 4 && !__builtin_memcmp(crit, "none", 4);
                return;
            }
        }
        end = start ? start - 1 : 0;
        while (end && replay[end-1] == '\r') end--;
    }
}
/* Whether the previous boot's panic ended this attempt's leftover without
 * being the attempt's own: the previous boot's end is known only from the
 * hangdiag breadcrumb (without one the event is unknown and the replay
 * decides), and the replay's last panic ran on a task other than `worker`'s
 * (DM8 asd_evaluate; fx-glacc round 2). Callers ask only for a record whose
 * exemption is unused and whose class was blamed. */
static inline bool kattempt_unrelated_panic(const char *worker, struct kattempt_panic *panic)
{
    *panic = (struct kattempt_panic){0};
    bool fatal = true;
    struct hd_prev prev;
    if (hangdiag_previous && hangdiag_previous(&prev) && prev.crumb) fatal = prev.event == HD_EVENT_FATAL;
    size_t n = 0;
    const char *replay = blackbox_replay ? blackbox_replay(&n) : 0;
    if (fatal) kattempt_panic_parse(replay, n, worker, panic);
    return fatal && panic->found && panic->context && !panic->worker && !panic->interrupt;
}

/* ---- the CKA1 store (core/keyed_attempt.c) ---------------------------- */
#define KATTEMPT_SECTOR_A   10u   /* partition-relative; sector 9 is CBS1, 8 and 32-159 the black box */
#define KATTEMPT_SECTOR_B   11u
#define KATTEMPT_ENTRIES    14u
#define KATTEMPT_ID_BYTES   16u   /* 1-15 characters of the DM8 key grammar, NUL-padded */
#define KATTEMPT_VERSION    1u
#define KATTEMPT_FLAG_RECOVERED 1u
#define KATTEMPT_OFF_COUNT      6u
#define KATTEMPT_OFF_FLAGS      7u
#define KATTEMPT_OFF_SEQ        8u
#define KATTEMPT_OFF_BOOT       12u
#define KATTEMPT_OFF_RECOVERED_BOOT 16u
#define KATTEMPT_OFF_ENTRIES    32u
#define KATTEMPT_ENTRY_BYTES    32u
#define KATTEMPT_OFF_CRC        508u
enum kattempt_kind { KATTEMPT_PCI = 1, KATTEMPT_ISAPNP = 2 };
/* The attempt context (who ran it): the exemption reads the task of the
 * previous boot's panic against it. */
#define KATTEMPT_CTX_DRIVERS_INIT 1u   /* the boot task (drivers_init) */
#define KATTEMPT_CTX_WORKER       2u   /* the kmod worker */
static inline const char *kattempt_context_worker(uint32_t context)
{
    return context == KATTEMPT_CTX_WORKER ? "kmod" : "drivers_init";
}
/* Why a record was rebuilt (the catalogue shows it, KM13). */
enum kattempt_reason {
    KATTEMPT_R_NONE, KATTEMPT_R_MAGIC, KATTEMPT_R_VERSION, KATTEMPT_R_CRC, KATTEMPT_R_FIELD,
    KATTEMPT_R_DUPLICATE, KATTEMPT_R_EARLIER   /* recovered flag read from disk: rebuilt by an earlier boot */
};
static inline const char *kattempt_reason_name(unsigned reason)
{
    static const char *const names[] = { "none", "magic", "version", "crc", "field", "duplicate", "earlier" };
    return reason < sizeof(names) / sizeof(names[0]) ? names[reason] : "unknown";
}

struct kattempt_key {
    char id[KATTEMPT_ID_BYTES];
    uint8_t kind;               /* enum kattempt_kind */
    uint16_t vendor, device;    /* PCI vendor/device, or the EISA vendor and product */
};
/* One entry, as stored (32 bytes on disk) plus two RAM-only flags. */
struct kattempt_entry {
    struct kattempt_key key;
    uint8_t open;               /* 1 between BEGIN and CLEAR: DM8's marker file */
    uint8_t failures, exempt, phase, context;
    uint32_t boot;              /* boot of the last BEGIN, count or exemption */
    bool begun;                 /* RAM only: BEGUN by this boot, so never a leftover */
    bool evald;                 /* RAM only: evaluated this boot */
};
struct kattempt_image {
    uint32_t seq, boot, recovered_boot;
    uint8_t count;
    bool recovered;
    struct kattempt_entry e[KATTEMPT_ENTRIES];
};
struct kattempt_status {        /* one key, for the Device Manager catalogue */
    bool present, open, held;
    uint8_t failures, exempt, phase, context;
    uint32_t boot;
};
struct kattempt_info {          /* the store, for the catalogue (KM13) */
    bool bound, recovered, dirty;
    uint8_t reason;             /* enum kattempt_reason: why this boot (or an earlier one) rebuilt it */
    uint8_t entries, current;   /* current: 0 or 1 = sector 10 or 11; 2 = none written yet */
    uint32_t seq, boot, recovered_boot;
};

/* Fills *key; false when the id is outside the DM8 grammar (1-15 characters
 * of [a-z0-9_-]) or the kind is not PCI or ISA PnP. */
bool kattempt_key_make(struct kattempt_key *key, const char *id, unsigned kind, uint16_t vendor, uint16_t device);

struct blkdev;
/* Binds the store on the system volume. Called by bootstat_bind after it
 * bound (core/bootstat.c), with the same device and partition and the new
 * boot number. Returns 0 (bound) or -errno (unbound: the asd=unavailable
 * path of KM9 step 14 applies). */
int kattempt_bind(struct blkdev *, uint64_t start, uint64_t count, uint32_t boot);
void kattempt_reset(void);
bool kattempt_bound(void);
/* KM9 step 1: evaluate the key once per boot (the ASD step: count or exempt
 * a leftover, re-arm, hold). *held is true when the key is retained;
 * 0 or -errno otherwise (the key is then unevaluated and kattempt_held fails
 * closed). Not bound: -ENOENT, *held false. */
int kattempt_evaluate(const struct kattempt_key *, bool *held);
/* kattempt_evaluate, failing closed: an I/O error answers "held". An unbound
 * store holds nothing (the caller checks kattempt_bound for asd=unavailable). */
bool kattempt_held(const struct kattempt_key *);
/* KM9 step 2: BEGIN, durable (one sector write and a flush) before module
 * code runs. context: KATTEMPT_CTX_*. 0, -EACCES (held), -ENOSPC
 * (attempt_store_full), -EBUSY (already begun), -EOVERFLOW (saturated
 * sequence) or the device's error: the load is refused (attempt_marker). */
int kattempt_begin(const struct kattempt_key *, uint32_t context);
/* CLEAR: the attempt ended (activation returned, or the refusal rolled
 * back). defer: only memory changes; the write is carried by the next
 * kattempt_begin (one write for a CLEAR and the next BEGIN) or by
 * kattempt_flush / kattempt_service. */
int kattempt_clear(const struct kattempt_key *, bool defer);
int kattempt_flush(void);
/* The user's retry (Enable in Device Manager): the key's entry is dropped. */
int kattempt_retry(const struct kattempt_key *);
/* Memory only, any context (bootstat's completion): the first completed boot
 * after a rebuild clears `recovered`; kattempt_service persists it. */
void kattempt_boot_complete(void);
/* The storage writer's turn (bootstat_service): persist a deferred CLEAR and
 * the cleared `recovered`. Never waits for a busy store. */
int kattempt_service(void);
/* Eviction rule 2 (KM11): whether the key's device is present this boot.
 * Without a callback every device counts as present. */
void kattempt_set_presence(bool (*present)(const struct kattempt_key *));
int kattempt_status(const struct kattempt_key *, struct kattempt_status *);
void kattempt_info(struct kattempt_info *);

/* The codec, public for the host tests. decode returns 0 or an enum
 * kattempt_reason (never KATTEMPT_R_NONE for a bad sector). */
void kattempt_encode(uint8_t out[512], const struct kattempt_image *);
unsigned kattempt_decode(const uint8_t in[512], struct kattempt_image *);
#endif
