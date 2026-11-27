/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see recycle.h. A thin synchronous client of the Files model's Recycle Bin jobs, like Files'
 * organize_delete (apps/files/explorer_bars.inc): rb_delete_job, then fm_job_step until the job ends. Like every Files
 * job (app.c: job_launch) the delete records its Undo level in the shared journal (apps/files/operations.inc): a
 * recycled file is one FM_DELETE level that Files' Edit > Undo restores, a delete for good has no inverse and clears
 * the journal, exactly as in Files. */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "recycle.h"
#include "apps/files/model.h"
#include "apps/files/operations.h"
#if !defined(CIUKI_HOST) && (defined(__ciuki__) || defined(__i386__))
#include <ciuki/media.h>
#endif

const struct fm_vfs *ciuki_recycle_vfs;
uint32_t (*ciuki_recycle_fixed_hook)(void);

#define STEP_LIMIT 1000000u	/* a delete of one file ends in a few steps; this only bounds a faulty job */
/* The journal lock is held by one job at a time (a Files copy of a large tree can hold it for minutes). fm_job_step
 * yields 25 ms each time it finds the lock taken; the browser, which waits on its UI thread, gives up after 2 s. */
#define LOCK_WAIT_STEPS 80u

#if !defined(CIUKI_HOST) && (defined(__ciuki__) || defined(__i386__))
uint32_t files_registry_exchange(const void *, uint32_t, void *, uint32_t, uint32_t *);	/* apps/files/registry_transport.c */
#endif

static const struct fm_vfs *vfs(void)
{ return ciuki_recycle_vfs ? ciuki_recycle_vfs : fm_native_vfs(); }

/* The drives that hold a bin: the fixed disks, as the media state says (Files: files_fixed). Before the media state is
 * known only C: counts, which the service always adds. */
static uint32_t fixed_drives(void)
{
	if (ciuki_recycle_fixed_hook)
		return ciuki_recycle_fixed_hook();
#if !defined(CIUKI_HOST) && (defined(__ciuki__) || defined(__i386__))
	struct ciuki_media_state state = { .version = CIUKI_MEDIA_VERSION, .size = sizeof(state) };
	int fd = open("/dev/media", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return 0;
	int error = ciuki_devctl(fd, MEDIA_GET_STATE, &state, sizeof(state));
	close(fd);
	/* fx-ejectui: an empty CD-ROM drive or card reader is not a fixed disk (rb_fixed_mask). */
	return error || !state.version ? 0 : rb_fixed_mask(state.removable_mask, state.type);
#else
	return 0;
#endif
}

static void policy_load(struct rb_policy *policy)
{
	if (rb_policy_load(vfs(), policy))
		rb_policy_default(policy);
}

int ciuki_recycle_plan(const char *path, unsigned flags, int *recycle, int *confirm)
{
	struct rb_policy policy;
	if (!path || path[0] != '/' || !recycle || !confirm)
		return -EINVAL;
	policy_load(&policy);
	*recycle = rb_would_recycle(&policy, fixed_drives() | (1u << 2), flags & CIUKI_RECYCLE_PERMANENT ? RB_PERMANENT : 0, path) != 0;
	*confirm = !*recycle || policy.confirm;
	return 0;
}

int ciuki_recycle_delete(const char *path, unsigned flags, int *recycled)
{ return ciuki_recycle_delete_undo(path, flags, recycled, NULL); }

/* One run of the delete job. \a journal asks for an Undo level (job->record_undo, as Files' job_launch). \a *lock_failed is
 * set when the job failed before it touched anything because the journal could not be locked or created (not because
 * another job holds it): the caller may then run it again without the journal. */
static int delete_once(const char *path, unsigned flags, int journal, int *recycled, int *journaled, int *lock_failed)
{
	struct rb_policy policy;
	struct fm_job *job;
	char *paths[1];
	int error, busy = 0, locked = 0;
	*lock_failed = 0;
	job = calloc(1, sizeof(*job));	/* a job is far larger than the 4 KiB frame */
	if (!job)
		return -ENOMEM;
	policy_load(&policy);
	paths[0] = (char *) path;
	error = rb_delete_job(job, vfs(), paths, 1, &policy, fixed_drives(), flags & CIUKI_RECYCLE_PERMANENT ? RB_PERMANENT : 0);
	if (!error)
		job->record_undo = journal && fm_undo_supported(&job->fs);
	for (unsigned i = 0, waited = 0; !error && (job->state == FM_RUNNING || job->state == FM_REPLACE) && i < STEP_LIMIT; i++) {
		if (job->state == FM_REPLACE)
			fm_job_answer(job, FM_CANCEL);
		else {
			(void) fm_job_step(job);
			locked |= job->undo_locked;
			/* the journal lock is another job's: nothing has been touched yet, so stop waiting and leave the file */
			if (job->state == FM_RUNNING && job->record_undo && !job->undo_locked && ++waited >= LOCK_WAIT_STEPS) {
				busy = 1;
				job->cancel = 1;
			}
		}
	}
	if (!error) {
		if (busy)
			error = -EBUSY;
		else if (job->bin && job->bin->refused_count)
			error = job->bin->refused_reason == RB_REFUSE_LONG ? -ENAMETOOLONG : -EFBIG;
		else if (job->state != FM_DONE) {
			error = job->error ? -abs(job->error) : -EIO;
			*lock_failed = job->state == FM_FAILED && job->record_undo && !locked;
		} else {
			if (recycled)
				*recycled = job->bin && job->bin->recycled != 0;
			if (journaled)
				*journaled = job->undo && job->undo->count && !job->undo_error && !job->undo_lost;
		}
		fm_job_destroy(job);
	}
	free(job);
	return error;
}

int ciuki_recycle_delete_undo(const char *path, unsigned flags, int *recycled, int *journaled)
{
	struct fm_meta meta;
	int error, lock_failed;
	if (recycled)
		*recycled = 0;
	if (journaled)
		*journaled = 0;
	if (!path || path[0] != '/')
		return -EINVAL;
	error = vfs()->stat_path(vfs()->ctx, path, &meta);
	if (error)
		return error == -ENOENT ? 0 : error;
	if (meta.type != FM_FILE)
		return -EISDIR;
#if !defined(CIUKI_HOST) && (defined(__ciuki__) || defined(__i386__))
	if (!fm_registry_exchange)	/* the journal's short broker guard (operations.inc: undo_guard) */
		fm_registry_exchange = files_registry_exchange;
#endif
	error = delete_once(path, flags, 1, recycled, journaled, &lock_failed);
	/* A journal that cannot be created or locked (an unwritable settings folder) must not stop a delete the user asked
	 * for: the same job, still through the Recycle Bin policy, runs again without an Undo level. */
	if (error && lock_failed)
		error = delete_once(path, flags, 0, recycled, journaled, &lock_failed);
	return error;
}
