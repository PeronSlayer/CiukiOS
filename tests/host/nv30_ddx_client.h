/* Whole-DDX model client's private interface. SPDX-License-Identifier: MIT */
#ifndef NV30_DDX_CLIENT_H
#define NV30_DDX_CLIENT_H
#include <stdint.h>
struct nv61;
int nouveau_ddx_model_run(struct nv61 *, uint16_t device, void (*stall)(void *), void *, uint32_t (*)(void *,uint32_t));
#endif
