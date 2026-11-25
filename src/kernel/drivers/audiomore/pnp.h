/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AUDIOMORE_PNP_H
#define CIUKI_AUDIOMORE_PNP_H
#include "compat/pnp_linux.h"
struct audiomore_pnp_assignment {unsigned csn,ldn,awe_ldn,base,irq,dma8,dma16,awe_port;char card_id[8],audio_id[8],awe_id[8];};
int audiomore_pnp_scan(const struct ac97_io *);
int audiomore_pnp_assignment(struct audiomore_pnp_assignment *);
int audiomore_pnp_configure(struct audio_dma_device *,const struct audiomore_pnp_assignment *);
int audiomore_pnp_restore(void);
int audiomore_isapnp_enumerate(void);
int audiomore_isapnp_read_resources(struct pnp_dev *);
int audiomore_isapnp_write_resources(struct pnp_dev *);
int audiomore_isapnp_disable_device(struct pnp_dev *);
int audiomore_pnp_awe_activate(unsigned,const int [3],const gen_t [3]);
int audiomore_pnp_awe_restore(void);
#endif
