/* SPDX-License-Identifier: GPL-2.0-only
 * Native dispatch to the complete Linux v6.12 Trident driver. */
#include "audiotrident/api.h"
bool trident_match(const struct pci_func *p,enum audio_backend_kind *kind)
{
    if(!at_ids_trident(p))return false;
    *kind=p->vendor==0x1039 ? AUDIO_SIS7018 : p->device==0x2000 ? AUDIO_TRIDENT_DX : AUDIO_TRIDENT_NX;
    return true;
}
const struct audio_dma_ops trident_ops=AT_NATIVE_OPS;
