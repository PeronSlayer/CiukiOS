/* Private desktop mixer queue, shared with its host harness. SPDX-License-Identifier: MIT */
#ifndef CIUKI_DESKTOP_MIXER_JOB_H
#define CIUKI_DESKTOP_MIXER_JOB_H
/* One packed word per source keeps the complete coalescing snapshot within
 * the existing worker's 64-byte slot. Bits 0/7: levels, 14: mute, 15: Select.
 * Bit 0 of mask is the master; 1..5 playback, 6..10 recording. */
struct mixer_job {
    uint32_t serial;
    int fd;
    struct ciuki_mixer_master master;
    uint16_t mask;
    uint16_t values[10];
    uint16_t save_only; /* bit 0 master save-only; bits 1..7 Bass, 8..14 Treble */
};
_Static_assert(sizeof(struct mixer_job)<=sizeof(((struct cfg_writer *)0)->job),"mixer job fits worker slot");
static struct mixer_job mixer_pending;
static int mixer_submit(struct mixer_job *job)
{
    job->serial=mixer_serial+1; if (!job->serial) job->serial=1;
    if (cfg_writer_job(&settings_writer,job,sizeof(*job))) return -errno;
    mixer_serial=job->serial; mixer_pending=*job; return 0;
}
static int mixer_pack_line(struct mixer_job *job,const struct ciuki_mixer_line *line)
{
    if (line->line==CIUKI_MIXER_BASS || line->line==CIUKI_MIXER_TREBLE) {
        if (line->recording || line->mute || line->selected || line->left>100 || line->left!=line->right) return -EINVAL;
        unsigned shift=line->line==CIUKI_MIXER_BASS ? 1 : 8;
        job->save_only=(uint16_t)((job->save_only&~(127u<<shift))|(line->left<<shift));
        job->mask|=1u<<(line->line+5);return 0;
    }
    if(line->line==CIUKI_MIXER_MIC_BOOST) {
        if(line->recording || line->selected || line->mute || line->left!=line->right ||
            (line->left!=0 && line->left!=100))return -EINVAL;
        job->mask|=1u<<11;
        job->values[6]=(job->values[6]&~0x100u)|(line->left ? 0x100u : 0);return 0;
    }
    if (line->line<1 || line->line>5 || line->recording>1 || line->left>100 || line->right>100 || line->mute>1 || line->selected>1 ||
        (line->recording && line->line==CIUKI_MIXER_MIDI)) return -EINVAL;
    unsigned i=line->line+line->recording*5;
    if (line->recording) {
        /* The unused MIDI-input word carries only the latest explicit mux
         * selection. Every input retains its own packed level. */
        if (!(job->mask & 0x7c0)) job->values[6]&=0x100;
        if (line->selected) job->values[6]=(job->values[6]&0x100)|(uint16_t)line->line;
    }
    job->mask|=(uint16_t)(1u<<i);
    job->values[i-1]=(uint16_t)(line->left | line->right<<7 | line->mute<<14 | line->selected<<15);
    if (!(job->mask & 1)) job->save_only&=~1u;
    return 0;
}
static int mixer_record_line(const struct mixer_job *job,unsigned source,struct ciuki_mixer_line *line)
{
    if (source<1 || source>5 || source==CIUKI_MIXER_MIDI || !(job->mask & (1u<<(source+5)))) return 0;
    uint16_t v=job->values[source+4];
    *line=(struct ciuki_mixer_line){.version=1,.size=sizeof(*line),.line=source,
        .recording=1,.left=v&127,.right=(v>>7)&127,.mute=(v>>14)&1,.selected=(job->values[6]&7)==source};
    return 1;
}
#endif
