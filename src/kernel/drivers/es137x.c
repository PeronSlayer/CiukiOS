/* SPDX-License-Identifier: GPL-2.0-only
 * Native dispatch to both complete Linux v6.12 AudioPCI configurations. */
#include "audiotrident/api.h"
#include <ciuki/cpu.h>
bool es137x_match(const struct pci_func *p,enum audio_backend_kind *kind)
{
    if(at_ids_ens1370(p))*kind=AUDIO_ES1370;
    else if(at_ids_ens1371(p))*kind=AUDIO_ES1371;
    else return false;
    return true;
}
int es137x_codec_read(struct audio_dma_device *d,uint16_t r,uint16_t *v) {return at_codec_read(d,r,v);}
int es137x_codec_write(struct audio_dma_device *d,uint16_t r,uint16_t v) {return at_codec_write(d,r,v);}
int es1370_mixer_write(struct audio_dma_device *d,unsigned r,unsigned v) {return at_ak_write(d,r,v);}
int es137x_midi_open(struct audio_dma_device *d,const void *o) {return at_midi_open(d,o);}
int es137x_midi_write(struct audio_dma_device *d,const void *o,uint8_t b) {return at_midi_write(d,o,b);}
void es137x_midi_close(struct audio_dma_device *d,const void *o) {at_midi_close(d,o);}
bool es137x_midi_pending(struct audio_dma_device *d,const void *o)
{uint32_t f=irq_save();bool pending=d->midi_owner==o && d->midi_count;irq_restore(f);return pending;}
const struct audio_dma_ops es137x_ops=AT_NATIVE_OPS;
bool es137x_midi_input_ready(struct audio_dma_device *d) {return at_midi_input_ready(d);}
int es137x_midi_input_open(struct audio_dma_device *d,const void *o) {return at_midi_input_open(d,o);}
int es137x_midi_input_read(struct audio_dma_device *d,const void *o,uint8_t *b,unsigned n) {return at_midi_input_read(d,o,b,n);}
void es137x_midi_input_close(struct audio_dma_device *d,const void *o) {at_midi_input_close(d,o);}
