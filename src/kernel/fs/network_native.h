/* Native redirector nodes; private kernel layout. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETWORK_NATIVE_H
#define CIUKI_NETWORK_NATIVE_H
#include "network_provider.h"
struct px_network_node {
    struct np_identity id;
    struct np_info info;
    char path[NP_PATH];
    char display[NP_PATH];
};
struct px_node;
struct file_description;
int px_network_io_locked(struct file_description *,void *,size_t,bool,bool,uint64_t,size_t *);
int px_network_resize_locked(struct file_description *,uint64_t);
int px_network_close_locked(struct file_description *);
int px_network_flush_locked(struct file_description *);
int px_network_lock_locked(struct file_description *,uint64_t,uint64_t,bool,bool);
int px_network_metadata_locked(struct px_node *,const struct np_info *);
int px_network_handle_metadata_locked(struct file_description *,const struct np_info *);
bool px_network_same_file(const struct px_node *,const struct px_node *);
#endif
