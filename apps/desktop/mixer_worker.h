/* Private desktop mixer worker, shared with the kernel regression fixture.
 * SPDX-License-Identifier: MIT */
static int mixer_line_save(int fd,struct ciuki_mixer_line *line)
{
    int error=ciuki_devctl(fd,MIXER_SET_LINE,line,sizeof(*line)) ? errno : 0;
    if (!error && line_preference_save(REG_DIRECTORY,line)) error=errno;
    return error;
}
/* Session restoration retains the designated desktop authority checks. */
static int mixer_restore_apply(int fd, unsigned line, void *record, size_t n)
{
    return ciuki_devctl(fd,line ? MIXER_SET_LINE : MIXER_SET_MASTER,record,n) ? -1 : 0;
}
static int mixer_job_run(void *record, size_t n)
{
    if (n!=sizeof(struct mixer_job)) return EINVAL;
    struct mixer_job job; memcpy(&job,record,n);
    if (job.mask & ~0x3fffu) return EINVAL;
    int error=0;
    if (job.mask & 1) {
        if (!(job.save_only&1)) error=ciuki_devctl(job.fd,MIXER_SET_MASTER,&job.master,sizeof(job.master)) ? errno : 0;
        if (!error) {
            int saved=master_preference_save(REG_DIRECTORY,job.master.left,job.master.right,job.master.mute);
            job.master.save_state=saved ? CIUKI_MIXER_UNSAVED : CIUKI_MIXER_SAVED;
            job.master.save_error=saved ? -errno : 0;
            if(saved) error=errno ? errno : EIO;
        }
    }
    for (unsigned i=1;i<=5;i++) if (job.mask & (1u<<i)) {
        uint16_t v=job.values[i-1];
        struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=i,
            .left=v&127,.right=(v>>7)&127,.mute=(v>>14)&1,.selected=v>>15};
        int e=mixer_line_save(job.fd,&line); if (!error) error=e;
    }
    for (unsigned i=1;i<=5;i++) {
        struct ciuki_mixer_line recording;
        if (mixer_record_line(&job,i,&recording)) {
            int e=mixer_line_save(job.fd,&recording); if (!error) error=e;
        }
    }
    if(job.mask&(1u<<11)) {
        unsigned level=job.values[6]&0x100 ? 100 : 0;
        struct ciuki_mixer_line boost={.version=1,.size=sizeof(boost),.line=CIUKI_MIXER_MIC_BOOST,.left=level,.right=level};
        int e=mixer_line_save(job.fd,&boost);if(!error)error=e;
    }
    for (unsigned line=CIUKI_MIXER_BASS;line<=CIUKI_MIXER_TREBLE;line++) if (job.mask&(1u<<(line+5))) {
        unsigned shift=line==CIUKI_MIXER_BASS ? 1 : 8,level=(job.save_only>>shift)&127;
        struct ciuki_mixer_line tone={.version=1,.size=sizeof(tone),.line=line,.left=level,.right=level};
        int e=mixer_line_save(job.fd,&tone);if(!error)error=e;
    }
    memcpy(record,&job,n); return error;
}
static int mixer_session_restore(int control_fd,int observer_fd)
{
    int fd=control_fd>=0 ? control_fd : observer_fd;
    return mixer_preferences_restore(fd,mixer_restore_apply);
}
