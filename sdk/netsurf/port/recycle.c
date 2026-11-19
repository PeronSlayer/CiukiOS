/* SPDX-License-Identifier: MIT
 * fx-browser2-ui: see recycle.h. A thin synchronous client of the Files model's Recycle Bin jobs, like Files'
 * organize_delete (apps/files/explorer_bars.inc): rb_delete_job, then fm_job_step until the job ends. */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "recycle.h"
#include "apps/files/model.h"
#if !defined(CIUKI_HOST) && (defined(__ciuki__) || defined(__i386__))
#include <ciuki/media.h>
#endif

const struct fm_vfs *ciuki_recycle_vfs;
uint32_t (*ciuki_recycle_fixed_hook)(void);

#define STEP_LIMIT 1000000u	/* a delete of one file ends in a few steps; this only bounds a faulty job */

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
	return error || !state.version ? 0 : ~state.removable_mask & 0x03fffff8u;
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
{
	struct fm_meta meta;
	struct rb_policy policy;
	struct fm_job *job;
	char *paths[1];
	int error;
	if (recycled)
		*recycled = 0;
	if (!path || path[0] != '/')
		return -EINVAL;
	error = vfs()->stat_path(vfs()->ctx, path, &meta);
	if (error)
		return error == -ENOENT ? 0 : error;
	if (meta.type != FM_FILE)
		return -EISDIR;
	job = calloc(1, sizeof(*job));	/* a job is far larger than the 4 KiB frame */
	if (!job)
		return -ENOMEM;
	policy_load(&policy);
	paths[0] = (char *) path;
	error = rb_delete_job(job, vfs(), paths, 1, &policy, fixed_drives(), flags & CIUKI_RECYCLE_PERMANENT ? RB_PERMANENT : 0);
	for (unsigned i = 0; !error && (job->state == FM_RUNNING || job->state == FM_REPLACE) && i < STEP_LIMIT; i++) {
		if (job->state == FM_REPLACE)
			fm_job_answer(job, FM_CANCEL);
		else
			(void) fm_job_step(job);
	}
	if (!error) {
		if (job->bin && job->bin->refused_count)
			error = job->bin->refused_reason == RB_REFUSE_LONG ? -ENAMETOOLONG : -EFBIG;
		else if (job->state != FM_DONE)
			error = job->error ? -abs(job->error) : -EIO;
		else if (recycled)
			*recycled = job->bin && job->bin->recycled != 0;
		fm_job_destroy(job);
	}
	free(job);
	return error;
}
