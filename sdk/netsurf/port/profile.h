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
/* Browser area round 4 (lead decision 2026-11-20): the reload after another
 * window's change runs off the UI thread. refresh_async starts a check on a
 * thread of its own (0, or 0 at once while any profile job runs): it reads
 * the change token and the clear marker and, when either moved since this
 * window last looked, takes the profile lock, imports History.html into its
 * own list and notes whether Bookmarks.html was replaced (its identity:
 * device, inode, size, time). refresh_poll adopts a finished check on the UI
 * thread: 0 nothing finished, 1 adopted with *changes (CIUKI_PROFILE_*), -1
 * failed (errno; the change is seen again on the next check). The window
 * then re-reads its bookmarks only when Bookmarks.html changed: NetSurf's
 * hotlist (desktop/hotlist.c over libdom and the treeview) belongs to the
 * UI thread. ciuki_profile_replace records this window's own change token
 * (when nothing else had changed the profile since it last looked) and the
 * identity of a Bookmarks.html it wrote, so its own saves are not reloaded. */
#define CIUKI_PROFILE_HISTORY_CHANGED 1u
#define CIUKI_PROFILE_BOOKMARKS_CHANGED 2u
int ciuki_profile_refresh_async(void);
int ciuki_profile_refresh_poll(unsigned *changes);
struct ciuki_profile_refresh_stats {
    uint64_t started, unchanged, adopted, bookmarks, failed, own_tokens;
    uint64_t max_us;      /* the longest check, start to adoption (monotonic) */
    uint64_t ui_max_us;   /* the longest UI-thread adoption, bookmarks re-read included (chrome.c) */
    /* Browser area round 5: replaced Bookmarks.html files parsed on the
     * check's thread, those left to the UI thread's reader (unparsed: not
     * NetSurf's own format; fallbacks: read on the UI thread), and the
     * longest read and parse on the thread. */
    uint64_t bookmarks_parsed, bookmarks_unparsed, bookmarks_fallbacks, bookmarks_read_max_us;
};
void ciuki_profile_refresh_stats_get(struct ciuki_profile_refresh_stats *);
void ciuki_profile_refresh_ui_time(uint64_t us);
/* Browser area round 5 (lead decision 2026-11-20): when a check reported
 * CIUKI_PROFILE_BOOKMARKS_CHANGED, the replaced Bookmarks.html was read and
 * parsed on its thread (bookmark_records.h). take: 1 with the records
 * (the caller frees them with ciuki_bookmarks_free), 0 when the UI thread
 * must read the file itself (not NetSurf's format, unreadable); fallback
 * counts that read. */
struct ciuki_bookmark_list;
int ciuki_profile_bookmarks_take(struct ciuki_bookmark_list *out);
void ciuki_profile_bookmarks_fallback(void);
#endif
