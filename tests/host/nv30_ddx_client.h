/* Whole-DDX model client's private interface. SPDX-License-Identifier: MIT */
#ifndef NV30_DDX_CLIENT_H
#define NV30_DDX_CLIENT_H
#include <stdint.h>
struct nv61;
int nouveau_ddx_model_run(struct nv61 *, uint16_t device, void (*stall)(void *), void *, uint32_t (*)(void *,uint32_t));
/* fx-nvops round A6: Stand by of the whole DDX (nv30_ddx_client.c). */
int nouveau_ddx_model_power(struct nv61 *, uint16_t device, int (*cycle)(void *, struct nv61 *, unsigned views, int phase),
                            void *cycle_ctx, uint32_t (*read_register)(void *, uint32_t), void *reg_ctx);
#endif
