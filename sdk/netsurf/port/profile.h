/* SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETSURF_PROFILE_H
#define CIUKI_NETSURF_PROFILE_H
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>
struct internet_profile_lock;
int ciuki_profile_transaction_begin(struct internet_profile_lock *);
void ciuki_profile_history_days(unsigned);
int ciuki_profile_init(const char *);
const char *ciuki_profile_path(const char *);
int ciuki_profile_replace(const char *,int (*)(const char *,void *),void *);
int ciuki_profile_admit(const char *,size_t,unsigned);
int ciuki_profile_visit(const char *);
int ciuki_profile_history_save(void);
/* 1: committed store changed, 0: unchanged, -1: read/reload failed. */
int ciuki_profile_changed(void);
int ciuki_profile_history_reload(void);
/* fx-browser2-ui: remembered pages for the Library (0 oldest .. count-1 newest);
 * forget removes one address from the saved history and the pending visits. */
unsigned ciuki_profile_history_count(void);
const char *ciuki_profile_history_at(unsigned index,uint64_t *visited);
int ciuki_profile_history_forget(const char *url);
void ciuki_profile_fini(void);
/* Browser area round 3: the history save of a completed page on a thread of
 * its own (profile.c). save_async starts it (0, or -1 with errno when even
 * the synchronous fallback failed); poll adopts a finished save on the UI
 * thread: 0 nothing finished, 1 saved, -1 failed (errno; the visits stay
 * pending for the next save). */
int ciuki_profile_history_save_async(void);
int ciuki_profile_history_poll(void);
bool ciuki_profile_history_busy(void);
struct ciuki_profile_save_stats {
    uint64_t started, saved, failed, folded, waits, own_tokens, sync_fallbacks;
    uint64_t max_us;   /* the longest job, start to adoption (monotonic) */
};
void ciuki_profile_save_stats_get(struct ciuki_profile_save_stats *);
#endif
