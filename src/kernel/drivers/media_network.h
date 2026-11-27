/* Mapped-drive space through the session's IFS provider. SPDX-License-Identifier: MIT */
#ifndef CIUKI_MEDIA_NETWORK_H
#define CIUKI_MEDIA_NETWORK_H
#include "../fs/network_provider.h"
static inline int media_network_space(struct np_router *router,
    const struct ciuki_credential *credential, unsigned drive, struct ciuki_media_space *space)
{
    if (!router || !credential || !credential->session_id || drive>=26) return -ENOENT;
    char path[4]={(char)('A'+drive),':','\\',0};
    struct np_volume volume={0};
    int e=np_volume(router,(struct np_identity){credential->uid,credential->session_id},path,&volume);
    if (e) return e;
    if (!volume.cluster_bytes || volume.available>volume.total ||
        volume.total/volume.cluster_bytes>UINT32_MAX) return -EOVERFLOW;
    space->cluster_bytes=volume.cluster_bytes;
    space->total_clusters=(uint32_t)(volume.total/volume.cluster_bytes);
    space->free_clusters=(uint32_t)(volume.available/volume.cluster_bytes);
    return 0;
}
#endif
