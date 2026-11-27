/* Kernel-owned network provider registration. SPDX-License-Identifier: MIT */
#ifndef CIUKI_VFS_NETWORK_H
#define CIUKI_VFS_NETWORK_H
#include "vfs.h"
#include "network_provider.h"
/* Register before admitting user I/O (quiescent startup only). There is one
 * router per VFS, shared by every frontend using that VFS. Its storage and
 * physical-letter callbacks are fixed by the first successful registration.
 * Drivers must never supply callbacks from userspace. */
int vfs_network_register(struct vfs *,const struct np_ops *,void *,struct np_host);
void vfs_network_destroy(struct vfs *); /* quiescent, called by vfs_destroy */
int vfs_network_resolve(struct vfs_table *,const char *,char out[NP_PATH]);
int vfs_network_mapping(struct vfs_table *,unsigned operation,struct np_mapping *,const char *password,unsigned index,bool *connected);
/* fx-bc-nw3: free/total space and volume data of a UNC or mapped path. */
int vfs_network_space(struct vfs_table *,const char *,struct np_volume *);
#endif
