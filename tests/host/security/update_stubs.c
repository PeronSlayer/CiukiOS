/* Integration img34: the call-99 adapter (proc/syscalls_sysvc.c) gained the
 * fx-ota update operations. This suite tests the SYSTEM services, not the
 * update agent (tests/host/fs/test_update_apply.c, tests/host/update and
 * tests/host/bootstat_test.c cover it), so the update entry points answer
 * "not available" here. SPDX-License-Identifier: GPL-2.0-only */
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/bootstat.h>
#include <ciuki/update.h>

bool host_update_available;
int host_update_live_error;
unsigned host_update_reads,host_update_lives;
struct update_status host_update_status;
static struct bootstat_record host_bootstat;
void bootstat_update_get(struct bootstat_record *out) { if (out) *out=host_bootstat; }
int bootstat_update_settle(bool rollback_set) { (void)rollback_set; host_bootstat.update_state=BOOTSTAT_UPDATE_NONE; return host_update_available ? 0 : -ENOSYS; }
int bootstat_update_request_fallback(void) { return -ENOSYS; }
void bootstat_hold_completion(bool hold) { (void)hold; }
int update_status(struct vfs_table *t, unsigned drive, struct update_status *out)
{ (void)t; (void)drive; host_update_reads++; if (out) *out=host_update_status; return host_update_available ? 0 : -ENOSYS; }
unsigned host_update_stages;   /* fx-updatedist round 3: op UPDATE STAGE reached the staging */
int update_stage(struct vfs_table *t, unsigned drive, const struct update_source *pkg,
                 const char *current_identity, bool armed, char reason[96])
{ (void)t; (void)drive; (void)pkg; (void)current_identity; (void)armed; if (reason) reason[0] = 0; host_update_stages++; return -ENOSYS; }
int update_cancel(struct vfs_table *t, unsigned drive) { (void)t; (void)drive; return -ENOSYS; }
bool update_trial_parse(const char *text, size_t n, struct update_trial *out)
{   /* fx-folderids: accepts exactly one record, so the SETTING TRIAL path (the file's folder) can be exercised. */
    if (out) memset(out, 0, sizeof(*out));
    return n == 22 && !memcmp(text, "update_confirm=manual\n", 22);
}

void (*update_progress_observer)(unsigned,unsigned,unsigned);
void (*update_metadata_observer)(const struct update_header *);
int update_live_apply(struct vfs_table *t,unsigned drive,struct update_result *out,char names[256])
{
    (void)t; (void)drive; memset(out,0,sizeof(*out)); names[0]=0; host_update_lives++;
    if(!host_update_available)return -ENOSYS;
    if(update_progress_observer)update_progress_observer(2,2,4);
    if(host_update_live_error==-EBUSY)strcpy(names,"Telegram; CiukiNote");
    else {
        host_update_status.pending=false;
        if(!host_update_live_error)strcpy(host_update_status.identity,host_update_status.target);
        else out->rolled_back=true;
    }
    return host_update_live_error;
}
int bootstat_update_arm(uint8_t limit,bool rollback_set,bool complete)
{ (void)limit; (void)rollback_set;
  if(!host_update_available)return -ENOSYS;
  host_bootstat.update_state=BOOTSTAT_UPDATE_ARMED;if(complete)host_bootstat.update_generation++;return 0; }

/* fx-updatedist: the download cache (fs/update_cache.c, tested over FAT in
 * tests/host/fs/test_update_cache.c). Here only the adapter's admission is
 * under test: each entry point counts its calls and answers "not available". */
unsigned host_update_cache_calls;
/* Round 7: INFO calls host_update_info_hook (when set) while the syscall
 * holds the flag it took for INFO. */
void (*host_update_info_hook)(void);
int update_cache_info(struct vfs_table *t, unsigned drive, const char *channel, struct update_cache_state *s)
{ (void)t; (void)drive; (void)channel; memset(s,0,sizeof(*s)); host_update_cache_calls++;
  if (host_update_info_hook) host_update_info_hook();
  return -ENOSYS; }
/* Round 7: READ copies host_update_read_text (host_update_read_error:
 * the answer, default 0) with the FAT date and time given, records the name
 * and capacity it got, and calls host_update_read_hook (when set) while the
 * syscall holds its reader flag. */
const char *host_update_read_text = "format=1\n";
int host_update_read_error;
uint16_t host_update_read_date, host_update_read_time;
unsigned host_update_read_calls;
size_t host_update_read_cap;
char host_update_read_name[64];
void (*host_update_read_hook)(void);
int update_cache_read(struct vfs_table *t, unsigned drive, const char *name, void *buf, size_t cap,
                      uint32_t *total, size_t *got, uint16_t *write_date, uint16_t *write_time)
{
    (void)t; (void)drive; host_update_cache_calls++; host_update_read_calls++; host_update_read_cap = cap;
    snprintf(host_update_read_name, sizeof(host_update_read_name), "%s", name ? name : "");
    *total = 0; *got = 0; *write_date = 0; *write_time = 0;
    if (host_update_read_hook) host_update_read_hook();
    if (host_update_read_error) return host_update_read_error;
    size_t n = strlen(host_update_read_text);
    *total = (uint32_t)n; *got = n < cap ? n : cap; memcpy(buf, host_update_read_text, *got);
    *write_date = host_update_read_date; *write_time = host_update_read_time;
    return 0;
}
/* Round 3: FEED receives the kernel clock (host_update_feed_now: the last
 * value, -1 when the clock is not valid); REPAIR counts its calls. Round 4:
 * REPAIR records the channel and the administrator's sequence it got, and
 * STAGE's admission the kernel clock (host_update_admit_now). */
int64_t host_update_feed_now = -2, host_update_admit_now = -2;
unsigned host_update_repairs;
uint32_t host_update_repair_given;
char host_update_repair_channel[32];
int update_cache_feed(struct vfs_table *t, unsigned drive, const uint8_t *message, size_t bytes,
                      const uint8_t *sig, size_t sig_len, const char *channel, int64_t now_utc, uint32_t *sequence, char reason[96])
{ (void)t; (void)drive; (void)message; (void)bytes; (void)sig; (void)sig_len; (void)channel; if (sequence) *sequence=0;
  host_update_feed_now=now_utc; if (reason) reason[0]=0; host_update_cache_calls++; return -ENOSYS; }
int update_cache_repair(struct vfs_table *t, unsigned drive, const char *channel, uint32_t given, char reason[96])
{ (void)t; (void)drive; if (reason) reason[0]=0; host_update_cache_calls++; host_update_repairs++;
  host_update_repair_given=given; snprintf(host_update_repair_channel,sizeof(host_update_repair_channel),"%s",channel ? channel : "");
  return -ENOSYS; }
/* Round 6: RESET records its channel and exact floor as REPAIR does. */
unsigned host_update_resets;
uint32_t host_update_reset_given;
char host_update_reset_channel[32];
int update_cache_reset(struct vfs_table *t, unsigned drive, const char *channel, uint32_t sequence, char reason[96])
{ (void)t; (void)drive; if (reason) reason[0]=0; host_update_cache_calls++; host_update_resets++;
  host_update_reset_given=sequence; snprintf(host_update_reset_channel,sizeof(host_update_reset_channel),"%s",channel ? channel : "");
  return -ENOSYS; }
int update_cache_begin(struct vfs_table *t, unsigned drive, const char *channel, const char *sha256, uint32_t total,
                       const char *name, struct update_cache_state *s, char reason[96])
{ (void)t; (void)drive; (void)channel; (void)sha256; (void)total; (void)name; memset(s,0,sizeof(*s)); if (reason) reason[0]=0;
  host_update_cache_calls++; return -ENOSYS; }
int update_cache_write(struct vfs_table *t, unsigned drive, uint32_t offset, const void *data, uint32_t n,
                       struct update_cache_state *s, char reason[96])
{ (void)t; (void)drive; (void)offset; (void)data; (void)n; memset(s,0,sizeof(*s)); if (reason) reason[0]=0;
  host_update_cache_calls++; return -ENOSYS; }
/* Round 2: CLEAR passes the caller's administrator authority; STAGE's
 * admission (update_cache_admit) runs only for administrators, under the
 * update flag, before the staging (update_stage above answers ENOSYS). The
 * stub answers host_update_admit (default: not available) and records the
 * expected package and channel it was asked about. */
unsigned host_update_clears_admin, host_update_admits;
int host_update_admit = -ENOSYS;
char host_update_admit_sha[68], host_update_admit_channel[32];
int update_cache_clear(struct vfs_table *t, unsigned drive, bool administrator, char reason[96])
{ (void)t; (void)drive; if (reason) reason[0]=0; host_update_cache_calls++; host_update_clears_admin+=administrator; return -ENOSYS; }
int update_cache_admit(struct vfs_table *t, unsigned drive, const char *channel, const char *expected, int64_t now_utc,
                       struct update_cache_state *s, char reason[96])
{ (void)t; (void)drive; memset(s,0,sizeof(*s)); host_update_cache_calls++; host_update_admits++; host_update_admit_now=now_utc;
  snprintf(host_update_admit_sha,sizeof(host_update_admit_sha),"%s",expected ? expected : "");
  snprintf(host_update_admit_channel,sizeof(host_update_admit_channel),"%s",channel ? channel : "");
  if (reason) snprintf(reason,96,"%s",host_update_admit ? "the update feed no longer offers the downloaded package to this computer" : "admitted");
  return host_update_admit; }
