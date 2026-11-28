/* fx-ndis round 13: the registry protocol's little-endian field helpers
 * (sdk/private/registry_protocol.h) for the Control Panel, which speaks the
 * REGISTRY broker's driver-pack operations (main.c pack_transaction,
 * driver_pack_coinst.c). No Control Panel source defined them, so the
 * production link of the Control Panel lacked rb_get32/rb_put32 since the
 * fx-ndis round 9 transaction client; the broker keeps its own copy
 * (apps/registry/broker.c). SPDX-License-Identifier: GPL-2.0-only */
#include "../../sdk/private/registry_protocol.h"
uint32_t rb_get32(const void *v) { const uint8_t *p=v;return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24; }
uint64_t rb_get64(const void *v) { const uint8_t *p=v;return rb_get32(p)|(uint64_t)rb_get32(p+4)<<32; }
void rb_put32(void *v,uint32_t x) { uint8_t *p=v;for(unsigned i=0;i<4;i++) p[i]=(uint8_t)(x>>(8*i)); }
void rb_put64(void *v,uint64_t x) { rb_put32(v,(uint32_t)x);rb_put32((uint8_t *)v+4,(uint32_t)(x>>32)); }
