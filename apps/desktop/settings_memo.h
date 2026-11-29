/* SPDX-License-Identifier: MIT
 * fx-duke3dperf round 3: desktop.cfg is written only when its text changes.
 *
 * Trial machine, boot 93 (update upd12x), Duke Nukem 3D in full screen: every
 * shortcut refresh re-laid the auto-arranged desktop icons and saved
 * desktop.cfg although no icon had moved (`desktop#59` storage barriers of
 * 3072, 2560 and 1536 bytes, 400-853 ms each, right after each links job,
 * s2 1251/1257/1266 and 3555/3564/3572). The layout side no longer flags an
 * unchanged layout (settings.c position_write, shell.c icons_layout); this
 * memo is the general rule for every other `want_save`: the formatted text is
 * compared with the text this desktop last saved, and an identical text is not
 * submitted.
 *
 * The Windows registry rule (RegFlushKey, Microsoft Learn): modifications are
 * kept in memory and a "lazy flush" writes them, "the most efficient way to
 * manage registry writes"; a flush "is an expensive operation that
 * significantly affects system-wide performance". A key nobody modified is
 * never written; here an unchanged desktop.cfg is never rewritten.
 *
 * What is remembered is a 64-bit FNV-1a digest and the length of:
 * - `confirmed`: the text this writer last completed without an error, i.e.
 *   the file's content as far as this desktop knows;
 * - `inflight`: the text last submitted and not yet completed.
 * Rules (each keeps a needed write; a skipped write needs the same text on
 * disk):
 * - submitting a text forgets `confirmed` (until the write completes the file
 *   holds either text);
 * - a completion without error makes `inflight` the confirmed text; an error
 *   forgets both;
 * - a read of the file whose text differs from `confirmed` (another writer:
 *   Display Properties, a reload, the theme poll) forgets it; so do a new
 *   session and a writer restart;
 * - a text equal to `confirmed` is skipped. A digest collision (2^-64 for
 *   two different texts of the same length) would skip one save; the next
 *   change writes the file again.
 * Pure; tests/host/desktop/settings_memo_test.c. */
#ifndef DESK_SETTINGS_MEMO_H
#define DESK_SETTINGS_MEMO_H
#include <stddef.h>
#include <stdint.h>

struct cfg_save_memo {
    uint64_t confirmed, inflight;
    size_t confirmed_n, inflight_n;
    unsigned char confirmed_valid, inflight_valid;
    unsigned skipped, written;   /* counters for the [desktop] settings record */
};

static inline uint64_t cfg_save_digest(const char *text, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)text[i]; h *= 1099511628211ull; }
    return h;
}
/* 1: the same text is already in the file (do not submit it). */
static inline int cfg_save_memo_same(const struct cfg_save_memo *m, const char *text, size_t n)
{
    return m->confirmed_valid && m->confirmed_n == n && m->confirmed == cfg_save_digest(text, n);
}
static inline void cfg_save_memo_submitted(struct cfg_save_memo *m, const char *text, size_t n)
{
    m->inflight = cfg_save_digest(text, n); m->inflight_n = n; m->inflight_valid = 1;
    m->confirmed_valid = 0; m->written++;
}
/* The writer reported the completion of the latest submitted text. */
static inline void cfg_save_memo_completed(struct cfg_save_memo *m, int error)
{
    if (!error && m->inflight_valid) { m->confirmed = m->inflight; m->confirmed_n = m->inflight_n; m->confirmed_valid = 1; }
    else m->confirmed_valid = 0;
    m->inflight_valid = 0;
}
/* A complete read of the file (any reader of this desktop). */
static inline void cfg_save_memo_read(struct cfg_save_memo *m, const char *text, size_t n)
{
    if (!m->confirmed_valid) return;
    if (m->confirmed_n != n || m->confirmed != cfg_save_digest(text, n)) m->confirmed_valid = 0;
}
static inline void cfg_save_memo_forget(struct cfg_save_memo *m)
{
    m->confirmed_valid = 0; m->inflight_valid = 0;
}
/* Log the skip count at 1, 2, 4, 8, ...: bounded output for a long session. */
static inline int cfg_save_memo_skip(struct cfg_save_memo *m)
{
    m->skipped++;
    return (m->skipped & (m->skipped - 1)) == 0;
}
#endif
