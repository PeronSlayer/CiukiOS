/* Session input and default endpoint preferences. Recording levels belong
 * to the mixer registry and are restored by mixer_session_restore.
 * SPDX-License-Identifier: MIT */
static void input_settings_apply(struct desktop *d)
{
    static int tap=-1,scroll=-1;
    if (tap!=d->sh.cfg.touchpad_tapping || scroll!=d->sh.cfg.touchpad_scrolling) {
        struct ciuki_touchpad_settings t={.version=1,.size=sizeof(t),
            .tapping=d->sh.cfg.touchpad_tapping,.scrolling=d->sh.cfg.touchpad_scrolling};
        if (!ciuki_devctl(d->input,INPUT_TOUCHPAD_SET,&t,sizeof(t))) {
            tap=d->sh.cfg.touchpad_tapping; scroll=d->sh.cfg.touchpad_scrolling;
        }
    }
    int preference_fd=d->mixer_fd>=0 ? d->mixer_fd : d->mixer_observer_fd;
    static int preferred[3]={-1,-1,-1};
    if (preference_fd>=0 && memcmp(preferred,d->sh.cfg.audio_preferred,sizeof(preferred))) {
        struct ciuki_audio_defaults a={.version=1,.size=sizeof(a),
            .playback=d->sh.cfg.audio_preferred[0],.capture=d->sh.cfg.audio_preferred[1],.midi=d->sh.cfg.audio_preferred[2]};
        if (!ciuki_devctl(preference_fd,MIXER_SET_DEFAULTS,&a,sizeof(a)))
            memcpy(preferred,d->sh.cfg.audio_preferred,sizeof(preferred));
    }
    static int delay=-1,speed=-1;
    if(delay==d->sh.cfg.repeat_delay && speed==d->sh.cfg.repeat_speed)return;
    struct ciuki_keyboard_settings s={1,sizeof(s),(unsigned)d->sh.cfg.repeat_delay,(unsigned)d->sh.cfg.repeat_speed};
    if(ciuki_devctl(d->input,INPUT_KEYBOARD_SET,&s,sizeof(s))) {
        snprintf(d->notice,sizeof(d->notice),"Keyboard settings: error %d",errno);
    }
    delay=d->sh.cfg.repeat_delay;speed=d->sh.cfg.repeat_speed;
}
