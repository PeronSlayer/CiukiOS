/* Private legacy-dispatch declarations. SPDX-License-Identifier: MIT */
#include "network_provider.h"
struct vfs_network_file { struct np_identity id; struct np_info info; int token; };
static int vn_identity(struct vfs_table *,struct np_identity *);
static int vn_open(struct vfs_table *,const char *,unsigned,unsigned,unsigned,unsigned *,int *);
static int vn_handle(struct vfs_table *,int,unsigned,void *,size_t,size_t *,uint64_t,uint64_t *,int *);
static int vn_stat_mutate(struct vfs_table *,const char *,const char *,unsigned,struct fat_entry *,int *);
static int vn_find_first(struct vfs_table *,const char *,uint8_t,struct vfs_find *,struct fat_entry *,int *);
static int vn_find_next(struct vfs_table *,struct vfs_find *,struct fat_entry *);
static int vn_metadata(struct vfs_table *,const char *,int,const struct fat_times *,unsigned,int *);
static int vn_handle_times(struct vfs_table *,int,const struct fat_times *,unsigned,int *);
