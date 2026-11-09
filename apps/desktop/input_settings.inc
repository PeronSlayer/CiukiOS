/* Session input and endpoint preferences. Controller commands and the audio
 * control mutex belong on the settings worker, never behind shell-done on
 * the UI thread. Each queued record is a complete latest snapshot.
 * SPDX-License-Identifier: MIT */
#include "l10n.h"   /* fx-l10n: also when a test includes this file directly */
struct input_settings_job {
    int input, mixer, tap, scroll, delay, speed, preferred[3];
    int touch_error, keyboard_error, audio_error;
};
_Static_assert(sizeof(struct input_settings_job)<=sizeof(settings_writer.aux),"input policy fits mailbox");
static struct input_settings_job input_settings_sent;
static int input_settings_valid;
static int input_settings_job_run(void *record,size_t n)
{
    if (n!=sizeof(struct input_settings_job)) return EINVAL;
    struct input_settings_job job; memcpy(&job,record,n);
    struct ciuki_touchpad_settings touch={.version=1,.size=sizeof(touch),.tapping=job.tap,.scrolling=job.scroll};
    job.touch_error=ciuki_devctl(job.input,INPUT_TOUCHPAD_SET,&touch,sizeof(touch)) ? errno : 0;
    struct ciuki_keyboard_settings keyboard={1,sizeof(keyboard),(unsigned)job.delay,(unsigned)job.speed};
    job.keyboard_error=ciuki_devctl(job.input,INPUT_KEYBOARD_SET,&keyboard,sizeof(keyboard)) ? errno : 0;
    struct ciuki_audio_defaults defaults={.version=1,.size=sizeof(defaults),
        .playback=job.preferred[0],.capture=job.preferred[1],.midi=job.preferred[2]};
    job.audio_error=job.mixer>=0 && ciuki_devctl(job.mixer,MIXER_SET_DEFAULTS,&defaults,sizeof(defaults)) ? errno : 0;
    memcpy(record,&job,n); return 0;
}
static void input_settings_result(struct desktop *d)
{
    if (!settings_writer_started) return;
    struct input_settings_job job; size_t n; int error;
    if (!cfg_writer_aux_result(&settings_writer,&job,&n,&error)) return;
    if (n!=sizeof(job)) error=EIO;
    /* Keep failed touch/audio preferences eligible for retry, as before,
     * with a real deadline instead of issuing one controller job per frame. */
    if (!error) input_settings_retry_ns=job.touch_error || job.audio_error ? d->now_ns+2000000000ull : 0;
    if (!error) error=job.keyboard_error ? job.keyboard_error : job.touch_error;
    if (error) snprintf(d->notice,sizeof(d->notice),_("Input settings: error %d"),error);
}
static void input_settings_apply(struct desktop *d)
{
    if (!settings_writer_started || d->power.state) return;
    if (input_settings_retry_ns && d->now_ns>=input_settings_retry_ns) {
        input_settings_valid=0; input_settings_retry_ns=0;
    }
    struct input_settings_job job={.input=d->input,.mixer=d->mixer_fd>=0 ? d->mixer_fd : d->mixer_observer_fd,
        .tap=d->sh.cfg.touchpad_tapping,.scroll=d->sh.cfg.touchpad_scrolling,
        .delay=d->sh.cfg.repeat_delay,.speed=d->sh.cfg.repeat_speed};
    memcpy(job.preferred,d->sh.cfg.audio_preferred,sizeof(job.preferred));
    if (input_settings_valid && !memcmp(&job,&input_settings_sent,sizeof(job))) return;
    if (!cfg_writer_aux_submit(&settings_writer,&job,sizeof(job))) {
        input_settings_sent=job; input_settings_valid=1;
        input_settings_retry_ns=0;
    }
}
