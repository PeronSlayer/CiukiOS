/* Registered SMB1 filesystem provider. SPDX-License-Identifier: MIT */
#ifndef CIUKI_NETWORK_SMB_H
#define CIUKI_NETWORK_SMB_H
#include "network_provider.h"
#include "../../../apps/files/smb_client.h"
/* The platform owns sockets, framing session setup and deadlines. open must
 * establish a direct-hosted or RFC1002 TCP session. It returns SMB byte I/O
 * callbacks and an owner token; close retires it on every outcome. */
struct np_smb_transport {
    void *ctx;
    int (*open)(void *,const struct smb_path *,struct smb_io *,void **);
    void (*close)(void *,void *);
    void (*begin)(void *,void *);
    int (*random)(void *,void *,size_t);
};
int np_smb_register(struct np_router *,struct np_smb_transport *);
struct vfs;
int vfs_network_smb_register(struct vfs *,struct np_smb_transport *,struct np_host);
#endif
