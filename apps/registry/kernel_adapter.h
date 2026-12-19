/* Accepted endpoint leases over the frozen call-101 ABI. SPDX-License-Identifier: MIT */
#ifndef CIUKI_REGISTRY_KERNEL_ADAPTER_H
#define CIUKI_REGISTRY_KERNEL_ADAPTER_H
#include "broker.h"
#include <ciuki/abi.h>
struct rb_kernel_link {
    struct ciuki_security_link wire;
    struct ciuki_credential credential;
    uint32_t serial,refs;
    int retiring;
};
struct rb_kernel {
    struct rb_kernel_link links[RB_LINK_MAX];
    uint32_t serial;
    /* SYSTEM/ACCOUNT binding supplies only public account state, committed
     * profile and validated installation SID; no verifier crosses this seam. */
    void *context;
    int (*account)(void *,uint32_t,struct rb_identity *,int *enabled);
    int listener; /* fx-acceptwake: listening descriptor + 1 (0: none yet) */
    /* fx-gamesquit round 2: QUERY_PEER checks of accepted leases (records) */
    uint64_t peer_queries;
};
int rb_kernel_init(struct rb_kernel *,struct rb_authority *);
struct rb_ndp_store;
void rb_kernel_ndp_init(struct rb_kernel *,struct rb_ndp_store *);
int rb_kernel_accept(struct rb_kernel *,uintptr_t *lease,int *fd,uint32_t *generation);
void rb_kernel_retire(struct rb_kernel *,uintptr_t lease);
int rb_kernel_live(struct rb_kernel *,uintptr_t lease);
/* fx-acceptwake: the REGISTRY listening descriptor (call 101 SERVICE_LISTEN),
 * created on first use and kept until rb_kernel_shutdown; poll reports POLLIN
 * on it while a connection waits for ACCEPT. The fd, or -errno. */
int rb_kernel_listen(struct rb_kernel *);
void rb_kernel_shutdown(struct rb_kernel *);
/* fx-gamesquit: the process id the kernel named for an accepted link (0 when
 * the lease is not live); diagnostics only, never an authority. */
uint32_t rb_kernel_peer_pid(struct rb_kernel *,uintptr_t lease);
#endif
