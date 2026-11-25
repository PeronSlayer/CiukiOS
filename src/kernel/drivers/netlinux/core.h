/* Private netdev lifetime primitives; SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_NETLINUX_CORE_H
#define CIUKI_NETLINUX_CORE_H
#include <ciuki/kernel.h>

/* These records are private to the kernel, never part of the native SDK. */
#define NLC_CALLBACKS 16u
#define NLC_SKBS 16u
#define NLC_DATA_BYTES 2048u
#define NLC_RX_QUEUE 16u
#define NLC_DMA_MAPS 16u
#define NLC_WORK_BUDGET 16u

struct nlc_owner;
struct nlc_callback {
    struct nlc_owner *owner;
    void (*run)(struct nlc_callback *);
    uint64_t deadline;
    uint32_t generation;
    bool pending, running, disabled;
};
struct nlc_napi {
    struct nlc_owner *owner;
    int (*poll)(struct nlc_napi *, int);
    unsigned weight;
    unsigned poll_budget;
    bool enabled, scheduled, running;
};
struct nlc_skb {
    struct nlc_owner *owner;
    uint8_t *head, *data;
    unsigned capacity, length;
    bool allocated, queued;
    unsigned mappings;
};
enum nlc_dma_direction { NLC_TO_DEVICE, NLC_FROM_DEVICE, NLC_BIDIRECTIONAL };
struct nlc_dma_map {
    struct nlc_skb *skb;
    uint32_t bus;
    unsigned offset, length;
    enum nlc_dma_direction direction;
    bool active;
    bool error_counted;
};
struct nlc_owner {
    /* Storage and bus range are borrowed from the already claimed arena.
     * Never derive a bus address by casting a CPU pointer. */
    uint8_t *storage;
    uint32_t bus;
    size_t bytes;
    struct nlc_skb skb[NLC_SKBS];
    struct nlc_dma_map maps[NLC_DMA_MAPS];
    struct nlc_callback *callbacks[NLC_CALLBACKS];
    struct nlc_napi *napi[NLC_CALLBACKS];
    struct nlc_skb *rx[NLC_RX_QUEUE];
    unsigned rx_head, rx_count, in_callback;
    uint32_t callback_serial;
    bool stopping, fault;
};

int nlc_owner_init(struct nlc_owner *, void *, uint32_t, size_t);
/* Disable future dispatch. A running callback prevents successful teardown. */
int nlc_owner_stop(struct nlc_owner *);
int nlc_owner_restart(struct nlc_owner *);
int nlc_callback_init(struct nlc_owner *, struct nlc_callback *,
                      void (*)(struct nlc_callback *));
int nlc_callback_schedule(struct nlc_callback *, uint64_t);
int nlc_callback_cancel(struct nlc_callback *);
int nlc_callback_remove(struct nlc_callback *);
unsigned nlc_dispatch(struct nlc_owner *, uint64_t, unsigned);
int nlc_napi_add(struct nlc_owner *, struct nlc_napi *,
                 int (*)(struct nlc_napi *, int), unsigned);
int nlc_napi_enable(struct nlc_napi *);
bool nlc_napi_schedule(struct nlc_napi *);
bool nlc_napi_complete(struct nlc_napi *, unsigned);
int nlc_napi_disable(struct nlc_napi *);
int nlc_napi_remove(struct nlc_napi *);
int nlc_napi_poll(struct nlc_napi *, unsigned);
struct nlc_skb *nlc_skb_alloc(struct nlc_owner *, unsigned);
int nlc_skb_reserve(struct nlc_skb *, unsigned);
void *nlc_skb_put(struct nlc_skb *, unsigned);
int nlc_skb_pull(struct nlc_skb *, unsigned);
int nlc_skb_free(struct nlc_skb *);
int nlc_rx_submit(struct nlc_owner *, struct nlc_skb *);
int nlc_rx_copy(struct nlc_owner *, void *, unsigned);
int nlc_dma_map(struct nlc_owner *, struct nlc_skb *, unsigned, unsigned,
                enum nlc_dma_direction, uint32_t *);
int nlc_dma_unmap(struct nlc_owner *, uint32_t, unsigned, enum nlc_dma_direction);
void nlc_dma_barrier(void);
#endif
