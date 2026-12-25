/* SPDX-License-Identifier: MIT
 * In-memory FAT-like tree for Files host tests, with injected failures. */
#ifndef CIUKI_TEST_FAKE_VFS_H
#define CIUKI_TEST_FAKE_VFS_H
#include "../../../apps/files/model.h"
/* fx-explorerkeys: a harness may size the tree for its fixtures (-DFAKE_NODES=..., -DFAKE_DATA=...). */
#ifndef FAKE_NODES
#define FAKE_NODES 160
#endif
#ifndef FAKE_DATA
#define FAKE_DATA 40000
#endif
struct fake_node { char path[FM_PATH]; struct fm_meta meta; unsigned char data[FAKE_DATA]; int live; };
extern struct fake_node fake_nodes[FAKE_NODES];
extern int fake_countdown, fake_operations, fake_metadata_count, fake_short_io;
/* fx-17: a read-only volume (mutations under the prefix fail EROFS, rename
 * reports EROFS before EXDEV like the CiukiOS VFS) and a removed medium
 * (after fake_gone_after further reads, every operation under the prefix
 * fails EIO and its root disappears). Empty prefixes disable both. */
extern char fake_readonly[FM_PATH], fake_gone[FM_PATH];
extern int fake_gone_after, fake_rofs_first;
/* fx-rtfm round 3: nodes at or below this path (empty: none) take the highest free slot instead of the lowest. A
 * node's fake timestamps and inode come from its slot, and the session records a Files worker writes on a timer
 * (files.navigation, files.view: a temporary file renamed into place) are created at moments that depend on the
 * host's speed; kept apart, they no longer shift the slots, and so the Modified times, of the fixtures a test
 * creates afterwards (files_properties_test: /system/settings). */
extern char fake_session_prefix[FM_PATH];
uint32_t fake_volume(const char *path);
struct fake_read_stats { uint64_t bytes, requested; unsigned calls, max_request; };
extern struct fake_read_stats fake_reads;
extern struct fm_vfs fake_vfs;
void fake_reset(void);
int fake_lookup(const char *);
int fake_create(const char *, enum fm_type);
int fake_file(const char *, unsigned size, unsigned char seed);
void fake_assert_clean(void);
void fake_image_tree(void);   /* mirrors the canonical image's / , /Programs and /system */
#endif
