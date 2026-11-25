/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "compat/pnp_linux.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wpointer-sign"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-parameter"
#include "../../../../third_party/linux-audiomore/ciuki/drivers/pnp/isapnp/core.c"
#pragma clang diagnostic pop

int audiomore_isapnp_enumerate(void)
{
 kmutex_init(&isapnp_cfg_mutex.lock);
 isapnp_rdp=0;isapnp_csn_count=0;isapnp_disable=0;isapnp_reset=0;isapnp_verbose=0;
 return isapnp_init();
}
int audiomore_isapnp_read_resources(struct pnp_dev *d){return isapnp_get_resources(d);}
int audiomore_isapnp_write_resources(struct pnp_dev *d){return isapnp_set_resources(d);}
int audiomore_isapnp_disable_device(struct pnp_dev *d){return isapnp_disable_resources(d);}
