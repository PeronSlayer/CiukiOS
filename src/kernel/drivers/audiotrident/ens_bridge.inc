/* SPDX-License-Identifier: GPL-2.0-or-later
 * Included after each complete upstream configuration; static hardware helpers
 * remain upstream-owned. Native publication has no module-instance counter. */
#define AT_JOIN_(a,b) a##b
#define AT_JOIN(a,b) AT_JOIN_(a,b)
#ifdef CHIP1371
#define AT_CHIP ens1371
#else
#define AT_CHIP ens1370
#endif
bool AT_JOIN(at_ids_,AT_CHIP)(const struct pci_func *p)
{
    for(const struct pci_device_id *id=snd_audiopci_ids;id->vendor;id++)
        if(p->vendor==id->vendor && p->device==id->device)return true;
    return false;
}
static int at_ens_idle(struct at_context *c,unsigned s)
{
    struct ensoniq *e=c->card.private_data;
    if(!e || !e->port)return 0;
    u32 run=inl(ES_REG(e,CONTROL));
    return run!=UINT32_MAX && !(run&(s ? ES_ADC_EN : ES_DAC2_EN)) ? 0 : -EIO;
}
static int at_ens_position(struct at_context *c,unsigned s,unsigned *frame)
{
    struct ensoniq *e=c->card.private_data;
    spin_lock(&e->reg_lock);
    outl(s ? ES_PAGE_ADC : ES_PAGE_DAC,ES_REG(e,MEM_PAGE));
    u32 raw=inl(e->port+(s ? ES_REG_ADC_SIZE : ES_REG_DAC2_SIZE));
    spin_unlock(&e->reg_lock);
    if(raw==UINT32_MAX || (raw&0xffff)!=AUDIO_HW_BYTES/4-1)return -EIO;
    *frame=ES_REG_FCURR_COUNTI(raw)/4;
    return *frame<AUDIO_HW_BYTES/4 ? 0 : -EIO;
}
static int at_ens_quiesce(struct at_context *c)
{
    struct ensoniq *e=c->card.private_data;
    if(!e || !e->port)return 0;
    snd_ensoniq_free(&c->card);
    return inl(ES_REG(e,SERIAL))==0 &&
        !(inl(ES_REG(e,CONTROL))&~ES_1370_SERR_DISABLE) ? 0 : -EIO;
}
int AT_JOIN(at_create_,AT_CHIP)(struct at_context *c)
{
    c->idle=at_ens_idle;c->quiesce=at_ens_quiesce;c->position=at_ens_position;
    c->card.private_data=at_alloc(sizeof(struct ensoniq),true);
    if(!c->card.private_data)return -ENOMEM;
    struct ensoniq *e=c->card.private_data;
    int err=snd_ensoniq_create(&c->card,&c->pci);
    if(err)return err;
#ifdef CHIP1371
    err=snd_ensoniq_1371_mixer(e,0,0);c->codec=e->u.es1371.ac97;
#else
    err=snd_ensoniq_1370_mixer(e);c->ak=e->u.es1370.ak4531;
#endif
    if(!err)err=snd_ensoniq_pcm(e,0);
    if(!err)err=snd_ensoniq_pcm2(e,1);
    if(!err)err=snd_ensoniq_midi(e,0);
    if(err)return err;
    /* Upstream swaps the two public PCM devices between configurations. */
#ifdef CHIP1371
    c->stream[0]=e->pcm2->streams[0].substream;
#else
    c->stream[0]=e->pcm1->streams[0].substream;
#endif
    c->stream[1]=e->pcm1->streams[1].substream;
    c->midi=&c->midi_storage;
    *c->midi=(struct snd_rawmidi_substream){.rmidi=e->rmidi};
    c->midi_ops=&snd_ensoniq_midi_output;
    c->midi_input=(struct snd_rawmidi_substream){.rmidi=e->rmidi};
    c->midi_input_ops=&snd_ensoniq_midi_input;
    (void)snd_ensoniq_create_gameport(e,0);
    return 0;
}
