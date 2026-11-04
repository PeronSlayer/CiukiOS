/* Production desktop queue, worker, registry restore and input replay against
 * real kernel observer descriptors and copied capture PCM. Hardware/time only
 * are fakes from audio_test.c. SPDX-License-Identifier: MIT */
/* Kernel and desktop sound enums have separate capacities. */
#undef SOUND_EVENTS
#undef REG_DATA_MAX /* resource registry capacity versus SDK value capacity */
#include <errno.h>
#include "../../../sdk/sysroot-overlay/include/ciuki/registry.h"
#include "../../../apps/desktop/settings_io.h"
#include "../../../apps/desktop/sound_storage.h"
int unlink(const char *);
int rmdir(const char *);
char *getcwd(char *,size_t);
static struct cfg_writer settings_writer;
static uint32_t mixer_serial;
static int preference_devctl(int fd,uint32_t op,void *record,uint32_t bytes)
{
    int result=ctl(fd,op,record,bytes);
    if (result<0) { errno=-result; return -1; }
    return result;
}
#define ciuki_devctl preference_devctl
#include "../../../apps/desktop/mixer_job.h"
#include "../../../apps/desktop/mixer_worker.h"
/* Only these fields are consumed by the production input replay. */
struct desktop {
    int input,mixer_fd,mixer_observer_fd;
    struct { struct ciuki_settings cfg; } sh;
    char notice[256];
};
#include "../../../apps/desktop/input_settings.inc"
#undef ciuki_devctl
static void preference_job_drain(void)
{
    struct mixer_job job;
    CHECK(settings_writer.job_pending && settings_writer.job_length==sizeof(job));
    memcpy(&job,settings_writer.job,sizeof(job)); settings_writer.job_pending=0;
    CHECK(!mixer_job_run(&job,sizeof(job)));
}
static struct ciuki_mixer_line preference_line(int fd,unsigned source)
{
    struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=source,.recording=1};
    CHECK(!ctl(fd,MIXER_GET_LINE,&line,sizeof(line))); return line;
}
static void test_device_preferences(void)
{
    struct ciuki_credential saved_credential=client->subject->credential;
    uint32_t saved_desktop=fake_desktop_pid;
    char profile[]="build/host/audio-preferences-XXXXXX";
    CHECK(mkdtemp(profile));
    char cwd[512],absolute[600],settings[650]; CHECK(getcwd(cwd,sizeof(cwd)));
    snprintf(absolute,sizeof(absolute),"%s/%s",cwd,profile);
    snprintf(settings,sizeof(settings),"%s/desktop.cfg",absolute);
    char *old_profile=getenv("CIUKI_PROFILE_SETTINGS");
    old_profile=old_profile ? strdup(old_profile) : NULL;
    CHECK(!setenv("CIUKI_PROFILE_SETTINGS",settings,1));
    CHECK(!pthread_mutex_init(&settings_writer.lock,NULL));
    CHECK(!pthread_cond_init(&settings_writer.changed,NULL));
    settings_writer.live=1; settings_writer.run_job=mixer_job_run;
    for (unsigned guest=0;guest<2;guest++) {
        client->subject->credential=(struct ciuki_credential){.version=1,.size=64,.uid=guest ? 501 : 1001,
            .session_id=1,.flags=CIUKI_CRED_INTERACTIVE,.primary_gid=guest ? 546 : 545,
            .group_count=1,.groups={guest ? 546 : 545}};
        fake_desktop_pid=client->pid;
        int observer=file_open(client,"/dev/mixer",O_RDONLY,0); CHECK(observer>=0);
        CHECK(!file_fd(client,observer)->mixer_control);
        struct ciuki_mixer_line saved={.version=1,.size=sizeof(saved),.line=CIUKI_MIXER_MIC,
            .recording=1,.left=27,.right=27,.selected=1};
        CHECK(!line_preference_save(REG_DIRECTORY,&saved));
        audio.lines_initialized=false;
        CHECK(mixer_session_restore(-1,observer)==1);
        struct ciuki_mixer_line got=preference_line(observer,CIUKI_MIXER_MIC);
        CHECK(got.left==27 && got.right==27 && got.selected);
        int capture=file_open(client,"/dev/audio",O_RDONLY,0); CHECK(capture>=0);
        struct ciuki_audio_capture start={.version=1,.size=sizeof(start),.source=CIUKI_CAPTURE_MIC,
            .gain=100,.rate=48000,.channels=2,.format=CIUKI_AUDIO_S16LE};
        CHECK(!ctl(capture,AUDIO_CAPTURE_START,&start,sizeof(start)));
        mock_sleep(&hw,15);
        struct ciuki_audio_capture_data pcm={.version=1,.size=sizeof(pcm),.frames=128};
        CHECK(!ctl(capture,AUDIO_CAPTURE_READ,&pcm,sizeof(pcm)) && pcm.captured==128);
        CHECK(pcm.pcm[254]==34 && pcm.pcm[1]==-33); /* 127 and -123 at 27% */
        CHECK(!file_close(client,capture));
        struct ciuki_mixer_line denied={.version=1,.size=sizeof(denied),.line=CIUKI_MIXER_WAVE,.left=27,.right=27};
        CHECK(ctl(observer,MIXER_SET_LINE,&denied,sizeof(denied))==-EACCES);
        fake_desktop_pid=0; denied.recording=1;
        CHECK(ctl(observer,MIXER_SET_LINE,&denied,sizeof(denied))==-EACCES);
        fake_desktop_pid=client->pid;

        /* Both requests enter the production 64-byte mailbox before completion. */
        mixer_pending=(struct mixer_job){0};
        struct mixer_job job={.fd=observer};
        saved.left=saved.right=75;
        CHECK(!mixer_pack_line(&job,&saved) && !mixer_submit(&job));
        job=mixer_pending; saved.line=CIUKI_MIXER_LINE; saved.left=saved.right=60; saved.selected=0;
        CHECK(!mixer_pack_line(&job,&saved) && !mixer_submit(&job));
        preference_job_drain();
        got=preference_line(observer,CIUKI_MIXER_MIC); CHECK(got.left==75 && got.selected);
        got=preference_line(observer,CIUKI_MIXER_LINE); CHECK(got.left==60 && !got.selected);
        /* Volume Control saves 40%; recreate the desktop session, then execute
         * the real registry and desktop.cfg/input replay paths in startup order. */
        mixer_pending=(struct mixer_job){0}; job=(struct mixer_job){.fd=observer};
        saved.line=CIUKI_MIXER_MIC; saved.left=saved.right=40; saved.selected=1;
        CHECK(!mixer_pack_line(&job,&saved) && !mixer_submit(&job)); preference_job_drain();
        audio.lines_initialized=false;
        struct desktop session={.input=-1,.mixer_fd=-1,.mixer_observer_fd=observer};
        session.sh.cfg.touchpad_tapping=session.sh.cfg.touchpad_scrolling=1;
        CHECK(mixer_session_restore(session.mixer_fd,session.mixer_observer_fd)==2);
        input_settings_apply(&session);
        got=preference_line(observer,CIUKI_MIXER_MIC); CHECK(got.left==40 && got.selected);
        got=preference_line(observer,CIUKI_MIXER_LINE); CHECK(got.left==60 && !got.selected);
        CHECK(!file_close(client,observer));
        /* Start the other role with an empty personal root. */
        char path[650]; snprintf(path,sizeof(path),"%s/Desktop.reg",absolute); CHECK(!unlink(path));
    }
    CHECK(!pthread_cond_destroy(&settings_writer.changed));
    CHECK(!pthread_mutex_destroy(&settings_writer.lock));
    if (old_profile) { CHECK(!setenv("CIUKI_PROFILE_SETTINGS",old_profile,1)); free(old_profile); }
    else CHECK(!unsetenv("CIUKI_PROFILE_SETTINGS"));
    CHECK(!rmdir(profile));
    client->subject->credential=saved_credential; fake_desktop_pid=saved_desktop;
    audio.lines_initialized=false;
    puts("device preferences: Standard/Guest real observers attenuate PCM to 27%, production queue retains Mic=75/Line=60 and mux, Volume Control 40% survives both startup restore paths PASS");
}
