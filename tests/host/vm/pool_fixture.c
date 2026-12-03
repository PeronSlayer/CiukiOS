/* Real upstream allocator for isolated device/VM fixtures. No transport or
 * TCP core runs here; reject the optional out-of-order reclaim notification.
 * The full native-stack/shared-pool test runs in tests/host/lwip instead.
 * SPDX-License-Identifier: GPL-2.0-only */
#include "lwip/mem.h"
#include "lwip/memp.h"
#include "lwip/tcpip.h"
#include "lwip/priv/tcp_priv.h"
#include "../../../src/kernel/net/lwip/workspace.h"
#include <stdlib.h>
struct tcp_pcb *tcp_active_pcbs;
/* fx-vbefull: sys_arch.c lwip_buffers_reserve (fx-bootmap3) sizes the two
 * private PPP pools, which netif/ppp defines; that module is not part of
 * this allocator-only fixture, so every DOS VM host test stopped linking.
 * The pool shapes of lwipopts.h (MEMP_NUM_PPP_PCB 3,
 * MEMP_NUM_PPPOS_INTERFACES 2); weak, for a link that has the real ones. */
__attribute__((weak)) struct memp_desc memp_PPP_PCB = {.size=64,.num=3};
__attribute__((weak)) struct memp_desc memp_PPPOS_PCB = {.size=32,.num=2};
void tcp_free_ooseq(struct tcp_pcb *pcb) { (void)pcb; abort(); }
err_t tcpip_try_callback(tcpip_callback_fn fn, void *arg)
{ (void)fn; (void)arg; return ERR_MEM; }
/* fx-bootmap3: kmain reserves the lwIP pools and sync backing
 * (lwip_buffers_reserve, sys_arch.c) before the workspace; cu_arch_init
 * refuses without them. Idempotent, so a fixture whose boot_buffers_fixture.h
 * constructor ran first is unchanged. */
int lwip_buffers_reserve(void);
__attribute__((constructor)) void pool_fixture_start(void)
{ if (lwip_buffers_reserve() || cu_workspace_init()) abort(); mem_init(); memp_init(); }
