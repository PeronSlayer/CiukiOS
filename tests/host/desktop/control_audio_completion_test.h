/* SPDX-License-Identifier: MIT
 * Real desktop receive/queue/worker completion; only hardware and disk failpoints
 * are fake. Include from desktop_test.c, whose channels are production queues. */
#include "../../../apps/desktop/settings_io.h"
static struct cfg_writer settings_writer;
static uint32_t mixer_serial;
#include "../../../apps/desktop/mixer_job.h"
static int audio_hardware_error,audio_store_error;
static int review_devctl(int fd,unsigned op,void *record,size_t n)
{ (void)fd; (void)op; (void)record; (void)n; if(audio_hardware_error) { errno=audio_hardware_error; return -1; } return 0; }
static int review_master_save(const char *path,unsigned left,unsigned right,unsigned mute)
{ (void)path; (void)left; (void)right; (void)mute; if(audio_store_error) { errno=audio_store_error; return -1; } return 0; }
static int review_line_save(const char *path,const struct ciuki_mixer_line *line)
{ (void)line; return review_master_save(path,0,0,0); }
static int review_restore(int fd,int (*apply)(int,unsigned,void *,size_t))
{ (void)fd; (void)apply; return 0; }
#define ciuki_devctl review_devctl
#define master_preference_save review_master_save
#define line_preference_save review_line_save
#define mixer_preferences_restore review_restore
#ifndef REG_DIRECTORY
#define REG_DIRECTORY "/unused"
#endif
#include "../../../apps/desktop/mixer_worker.h"
#undef mixer_preferences_restore
#undef line_preference_save
#undef master_preference_save
#undef ciuki_devctl
static struct mixer_job review_audio_job;
static int review_master_apply(struct desktop *desk,uint32_t left,uint32_t right,uint32_t mute)
{
    (void)desk;
    review_audio_job=(struct mixer_job){.mask=1,.master={.version=1,.size=sizeof(struct ciuki_mixer_master),.left=left,.right=right,.mute=mute}};
    return 0;
}
static int review_line_apply(struct desktop *desk,const struct ciuki_mixer_line *line)
{ (void)desk; memset(&review_audio_job,0,sizeof(review_audio_job)); return mixer_pack_line(&review_audio_job,line); }
static void test_control_audio_completion(void)
{
    setup(640,480); desk_shell_enable(&d);
    int i=client(7,17,64,48,0); d.clients[i].program=DESK_APP_CONTROL;
    d.clients[i].version=DESK_SHELL_VERSION; d.clients[i].mixer=1; d.mixer_fd=17; d.mixer_async=1;
    d.mixer_set=review_master_apply; d.mixer_line=review_line_apply; desk_flush(&d,i);
    assert(!mixer_session_restore(17,18)); /* preserve restoration authority path */
    assert(!pthread_mutex_init(&settings_writer.lock,NULL) && !pthread_cond_init(&settings_writer.changed,NULL));
    settings_writer.live=1; settings_writer.run_job=mixer_job_run;
    struct mixer_job packed={0}; assert(!mixer_submit(&packed));
    assert(!pthread_mutex_destroy(&settings_writer.lock) && !pthread_cond_destroy(&settings_writer.changed));
    for(unsigned line=0;line<2;line++) for(unsigned fault=0;fault<3;fault++) {
        struct ciuki_message m;
        request(&m,line ? DESK_MIXER_SET : DESK_SETTINGS,line ? 28 : 24); m.data[0]=DESK_SHELL_VERSION;
        desk_put32(m.data+4,42+fault);
        if(line) { desk_put32(m.data+8,30); desk_put32(m.data+12,30); desk_put32(m.data+16,1); desk_put32(m.data+20,CIUKI_MIXER_MIC); desk_put32(m.data+24,1); }
        else { desk_put32(m.data+8,DESK_SETTINGS_MASTER); desk_put32(m.data+12,30); desk_put32(m.data+16,30); }
        desk_receive(&d,i,&m);
        assert(d.mixer_reply_active && !d.clients[i].tx_count);
        /* A second request cannot replace the pending transaction or get a
         * premature success; a second client is subject to the same gate. */
        desk_receive(&d,i,&m); assert(terminal_result(i)==-EBUSY);
        audio_hardware_error=fault==1 ? EIO : 0; audio_store_error=fault==2 ? ENOSPC : 0;
        int error=mixer_job_run(&review_audio_job,sizeof(review_audio_job));
        assert(error==(fault==1 ? EIO : fault==2 ? ENOSPC : 0));
        desk_mixer_reply(&d,-error); assert(!d.mixer_reply_active);
        assert(terminal_result(i)==-error);
    }
    audio_hardware_error=audio_store_error=0; cleanup();
    puts("PASS review audio: master and recording replies follow real worker hardware/persistence result; concurrent request refused");
}
