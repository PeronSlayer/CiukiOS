/* SPDX-License-Identifier: MIT
 * Private property-sheet transactions. No I/O from an ordinary edit; only
 * Apply/OK submits it. The baseline advances after durable completion. */
struct cp_preferences {
    struct ciuki_settings original;
    struct ciuki_settings pending;
    struct pp_config power;
    struct pp_config pending_power;
    struct sound_scheme sounds;
    struct ciuki_mixer_line lines[5], line_original[5];
    unsigned line_mask;
    struct mc_config mapper;
    struct sf_options options;
    int midi_loaded, sf_writing, audio_writing; /* 1 master, 2..6 line slot */
    int volume, muted, secure_resume;
    int writing, accept, reload_error;
    int settings_writing, file_before_write;
};
static int preferences_page(int page)
{
    return page==CP_MOUSE || page==CP_KEYBOARD || page==CP_SOUNDS ||
        page==CP_POWER || page==CP_ACCESS || page==CP_TASKBAR ||
        page==CP_NOTIFICATIONS || page==CP_MULTIMEDIA;
}
static int preferences_sound_equal(const struct sound_scheme *a,const struct sound_scheme *b)
{
    if(a->enabled!=b->enabled || a->volume!=b->volume) return 0;
    for(unsigned k=0;k<SOUND_EVENTS;k++) if(strcmp(a->file[k],b->file[k])) return 0;
    return 1;
}
static void preferences_snapshot(struct cp_app *a)
{
    struct cp_preferences *p=a->preferences;
    p->original=a->cfg; p->sounds=a->sounds; p->power=a->pw_cfg;
    p->volume=a->volume; p->muted=a->muted; p->secure_resume=a->secure_resume;
}
static void preferences_access_loaded(struct cp_app *a)
{
    if(a->preferences) a->preferences->original=a->cfg;
}
static int preferences_dirty(const struct cp_app *a)
{
    const struct cp_preferences *p=a->preferences;
    return p && (p->reload_error || p->line_mask || memcmp(&p->original,&a->cfg,sizeof(a->cfg)) ||
        (a->page==CP_MULTIMEDIA && p->midi_loaded &&
            (memcmp(&p->mapper,&a->sf.mapper,sizeof(p->mapper)) || memcmp(&p->options,&a->sf.options,sizeof(p->options)))) ||
        (a->page==CP_POWER && (memcmp(&p->power,&a->pw_cfg,sizeof(a->pw_cfg)) || p->secure_resume!=a->secure_resume)) ||
        (a->page==CP_SOUNDS && (!preferences_sound_equal(&p->sounds,&a->sounds) || p->volume!=a->volume || p->muted!=a->muted)));
}
static unsigned preferences_line_slot(const struct ciuki_mixer_line *line)
{
    if(!line->recording) return line->line==CIUKI_MIXER_CD ? 4 : 5;
    const unsigned ids[]={CIUKI_MIXER_MIC,CIUKI_MIXER_LINE,CIUKI_MIXER_CD,CIUKI_MIXER_WAVE};
    for(unsigned k=0;k<4;k++) if(line->line==ids[k]) return k;
    return 5;
}
static int preferences_line_read(struct cp_app *a,struct ciuki_mixer_line *line)
{
    unsigned slot=preferences_line_slot(line);
    if(a->preferences && slot<5 && (a->preferences->line_mask&(1u<<slot))) {
        *line=a->preferences->lines[slot]; return 0;
    }
    return a->host.audio_line ? a->host.audio_line(a->host.ctx,line,0) : -ENOSYS;
}
static int preferences_line_edit(struct cp_app *a,const struct ciuki_mixer_line *line)
{
    unsigned slot=preferences_line_slot(line);
    if(!a->preferences || slot>=5) return -EINVAL;
    struct cp_preferences *p=a->preferences;
    if(!(p->line_mask&(1u<<slot))) {
        struct ciuki_mixer_line current=*line;
        if(!a->host.audio_line || a->host.audio_line(a->host.ctx,&current,0) || !current.available) return -ENODEV;
        p->lines[slot]=p->line_original[slot]=current;
    }
    p->lines[slot].left=line->left; p->lines[slot].right=line->right;
    if(p->lines[slot].left==p->line_original[slot].left && p->lines[slot].right==p->line_original[slot].right) p->line_mask&=~(1u<<slot);
    else p->line_mask|=1u<<slot;
    preferences_changed(a); return 0;
}
static void preferences_sync(struct cp_app *a)
{
    struct du_widget *w=du_get(a->ui,CP_APPLY);
    if(a->preferences && w) {
        int disabled=a->preferences->writing || !preferences_dirty(a);
        if(w->disabled!=disabled) { w->disabled=disabled; du_invalidate_widget(a->ui,CP_APPLY); }
    }
}
static void preferences_changed(struct cp_app *a)
{
    text(a,C_STATUS,preferences_dirty(a) ? _("Choose Apply to save, or Cancel to discard changes.") : "");
    preferences_sync(a);
}
static void preferences_midi_baseline(struct cp_app *a)
{
    struct cp_preferences *p=a->preferences;
    if(!p || p->midi_loaded) return;
    p->midi_loaded=1; p->mapper=a->sf.mapper; p->options=a->sf.options;
}
static void preferences_sf_adopt(struct cp_app *a,const struct cp_sf_view *view)
{
    struct cp_preferences *p=a->preferences;
    if(!p || a->page!=CP_MULTIMEDIA) { a->sf=*view; return; }
    static struct mc_config draft;
    draft=a->sf.mapper;
    struct sf_options options=a->sf.options, before=p->options;
    int mapper_dirty=p->midi_loaded && memcmp(&p->mapper,&draft,sizeof(draft));
    int options_dirty=p->midi_loaded && memcmp(&p->options,&options,sizeof(options));
    if(p->sf_writing && !view->error) {
        if(a->sf_action==CP_MC_SAVE) { p->mapper=draft; mapper_dirty=1; }
    }
    a->sf=*view; mc_prepare(a);
    if(view->error && p->midi_loaded) { a->sf.mapper=draft; a->sf.options=options; return; }
    if(mapper_dirty) a->sf.mapper=draft; else p->mapper=a->sf.mapper;
    p->options=a->sf.options;
    if(options_dirty) {
        if(options.gain!=before.gain) a->sf.options.gain=options.gain;
        if(options.reverb!=before.reverb) a->sf.options.reverb=options.reverb;
        if(options.chorus!=before.chorus) a->sf.options.chorus=options.chorus;
        if(strcmp(options.path,before.path)) snprintf(a->sf.options.path,sizeof(a->sf.options.path),"%s",options.path);
    }
    if(p->sf_writing && a->sf_action==CP_SF_OPTIONS) p->options=a->sf.options;
    p->midi_loaded=1;
}
static int preferences_open(struct cp_app *a)
{
    if(!preferences_page(a->page)) return 0;
    a->preferences=calloc(1,sizeof(*a->preferences));
    if(!a->preferences) return -ENOMEM;
    preferences_snapshot(a);
    return 0;
}
static void preferences_discard(struct cp_app *a)
{
    struct cp_preferences *p=a->preferences;
    if(!p) return;
    a->cfg=p->original; a->sounds=p->sounds; a->pw_cfg=p->power;
    a->volume=p->volume; a->muted=p->muted; a->secure_resume=p->secure_resume;
    if(p->midi_loaded) { a->sf.mapper=p->mapper; a->sf.options=p->options; }
    a->ac_wiz_dpi_set=a->ac_wiz_swap_set=0;
    a->pointer_generation++; /* a cursor result submitted before Cancel is stale */
    free(p); a->preferences=NULL;
}
/* Merge changed fields, even between two open copies of the same applet.
 * Unknown keys and settings owned by other windows survive the write. */
static int preferences_merge(struct cp_app *a,struct ciuki_settings *now)
{
    const struct ciuki_settings *was=&a->preferences->original, *mine=&a->cfg;
#define PREF(field) do { if(memcmp(&mine->field,&was->field,sizeof(mine->field))) \
    memcpy(&now->field,&mine->field,sizeof(mine->field)); } while(0)
    if(a->page==CP_MOUSE) {
        PREF(mouse_speed); PREF(mouse_spi_speed); PREF(double_click_ms);
        PREF(mouse_threshold1); PREF(mouse_threshold2); PREF(mouse_acceleration);
        PREF(touchpad_tapping); PREF(touchpad_scrolling); PREF(mouse_swap);
        PREF(mouse_trails); PREF(wheel_lines); PREF(pointer_scheme); PREF(pointer_name);
        for(unsigned k=0;k<CFG_POINTER_ROLES;k++) { PREF(pointer_file[k]); }
        for(unsigned k=0;k<CFG_POINTER_USERS;k++) { PREF(pointer_saved[k]); }
    } else if(a->page==CP_KEYBOARD) {
        unsigned bits=(unsigned)(mine->keyboard_mask^was->keyboard_mask);
        now->keyboard_mask=(now->keyboard_mask&~bits)|(mine->keyboard_mask&bits);
        PREF(keyboard_default); PREF(repeat_delay); PREF(repeat_speed);
        PREF(cursor_blink_ms); PREF(layout_switch); PREF(language_indicator);
        /* The active layout follows the merged default before sanitizing: sanitize re-installs the
         * active layout, and the file's old active layout may be the one Properties just replaced. */
        now->keyboard=now->keyboard_default; cfg_keyboard_sanitize(now); now->keyboard=now->keyboard_default;
    } else if(a->page==CP_MULTIMEDIA) {
        for(unsigned k=0;k<3;k++) { PREF(audio_preferred[k]); }
    } else if(a->page==CP_TASKBAR) {
        PREF(taskbar_clock); PREF(quick_launch); PREF(taskbar_top);
        PREF(taskbar_autohide); PREF(start_small);
        if(a->menu_cleared) now->recent_count=0;
    } else if(a->page==CP_ACCESS) {
        const uint32_t *old=(const uint32_t *)&was->access, *edit=(const uint32_t *)&mine->access;
        uint32_t *out=(uint32_t *)&now->access;
        unsigned first=offsetof(struct access_settings,scheme)/4;
        unsigned end=first+sizeof(now->access.scheme)/4;
        for(unsigned k=0;k<sizeof(now->access)/4;k++)
            if((k<first || k>=end) && old[k]!=edit[k]) out[k]=edit[k];
        PREF(access.scheme); PREF(mouse_swap); PREF(appearance.dpi); PREF(appearance_set);
    } else if(a->page==CP_NOTIFICATIONS) {
        PREF(notify_off); PREF(notify_silent); PREF(notify_fullscreen);
        /* Remove only entries the user removed. Keep new external mutes. */
        for(unsigned k=0;k<CFG_NOTIFY_MUTES;k++) if(was->notify_mute[k][0]) {
            int kept=0;
            for(unsigned j=0;j<CFG_NOTIFY_MUTES;j++) kept|=!strcmp(was->notify_mute[k],mine->notify_mute[j]);
            if(!kept) for(unsigned j=0;j<CFG_NOTIFY_MUTES;j++)
                if(!strcmp(was->notify_mute[k],now->notify_mute[j])) now->notify_mute[j][0]=0;
        }
        nf_pack(now);
    } else if(a->page==CP_POWER) {
        PREF(monitor_seconds);
        struct pp_config personal;
        pp_load(&personal,now->extra);
        struct pp_config existing=personal;
        /* Button and lid are machine settings when the machine store exists
         * (sec-k08); without it they stay in the user's file as before.
         * fx-sshfix round 3: so is "Enable hibernation". */
        const struct pp_config *old=&a->preferences->power, *edit=&a->pw_cfg;
#define POWER(field) do { if(memcmp(&old->field,&edit->field,sizeof(old->field))) personal.field=edit->field; } while(0)
        POWER(count); POWER(active); POWER(show_meter); POWER(password);
        for(unsigned k=0;k<PP_SCHEMES_MAX;k++) {
            if(strcmp(old->schemes[k].name,edit->schemes[k].name))
                memcpy(personal.schemes[k].name,edit->schemes[k].name,sizeof(personal.schemes[k].name));
            for(unsigned s=0;s<PP_SOURCES;s++) for(unsigned t=0;t<PP_TIMERS;t++) { POWER(schemes[k].timer[s][t]); }
        }
#define ALARM(which) POWER(which.enabled); POWER(which.level); POWER(which.sound); POWER(which.message); POWER(which.action); POWER(which.force)
        ALARM(low); ALARM(critical);
#undef ALARM
        if(!a->host.power_machine_save) { POWER(power_button); POWER(lid); POWER(hibernate); }
        POWER(brightness[PP_AC]); POWER(brightness[PP_BATTERY]);   /* fx-powerdisp */
#undef POWER
        if(memcmp(&personal,&existing,sizeof(personal)) && pp_store(&personal,now->extra,sizeof(now->extra))) return -1;
        if(a->secure_resume!=a->preferences->secure_resume &&
            desk_secure_store(now->extra,sizeof(now->extra),DESK_SECURE_RESUME,a->secure_resume)) return -1;
    }
#undef PREF
    return 0;
}
void cp_settings_reload_result(struct cp_app *a,int error)
{
    if(a->preferences) a->preferences->reload_error=error;
    else a->settings_reload_error=error;
    if(error) {
        if(cp_display_page(a->page)) a->display_dirty=1;
        a->display_accept=a->dt_accept=a->regional_accept=0;
        a->close_pending=a->navigation_pending=0;
    }
}
static void preferences_done(struct cp_app *a,int error)
{
    struct cp_preferences *p=a->preferences;
    if(!p || !p->writing) return;
    p->writing=0;
    if(error) {
        if(p->settings_writing) a->cfg_loaded=p->file_before_write;
        p->settings_writing=0;
        p->accept=0; a->close_pending=a->navigation_pending=0;
        preferences_sync(a); return;
    }
    if(p->settings_writing) { a->cfg=p->pending; if(a->page==CP_POWER) a->pw_cfg=p->pending_power; }
    preferences_snapshot(a);
    /* Sound schemes use their own store, but open sheets need the same
     * post-Apply notification as desktop.cfg preferences. */
    if(a->page==CP_SOUNDS && a->host.apply) (void)a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0);
    p->settings_writing=0;
    a->access_loaded=a->cfg.access;
    a->ac_wiz_dpi_set=a->ac_wiz_swap_set=0;
    a->menu_cleared=0;
    if(p->accept && !p->reload_error) { p->accept=0; a->quit=1; }
    preferences_sync(a);
    sync(a);
}
static int preferences_apply(struct cp_app *a,int accept)
{
    struct cp_preferences *p=a->preferences;
    if(!p || p->writing) return -1;
    if(a->page==CP_TASKBAR && a->menu_busy) { text(a,C_STATUS,_("Updating Start menu...")); return -1; }
    p->accept=accept;
    if(!preferences_dirty(a)) { if(accept) a->quit=1; return 0; }
    if(a->page==CP_MULTIMEDIA && p->midi_loaded) {
        if(a->sf_busy) { text(a,C_STATUS,_("Wait for the SoundFont operation to finish, then choose Apply.")); return -1; }
        unsigned action=memcmp(&p->mapper,&a->sf.mapper,sizeof(p->mapper)) ? CP_MC_SAVE :
            memcmp(&p->options,&a->sf.options,sizeof(p->options)) ? CP_SF_OPTIONS : 0;
        if(action) {
            a->mc_edit=a->sf.mapper; sf_submit(a,action,NULL);
            if(!a->sf_busy) goto failed;
            p->writing=p->sf_writing=1;
            text(a,C_STATUS,_("Saving settings...")); preferences_sync(a); return 0;
        }
    }
    for(unsigned k=0;k<5;k++) if(p->line_mask&(1u<<k)) {
        if(!a->host.audio_line || a->host.audio_line(a->host.ctx,&p->lines[k],1)) goto failed;
        if(a->host.mixer_async) {
            p->writing=1; p->audio_writing=(int)k+2;
            text(a,C_STATUS,_("Saving settings...")); preferences_sync(a); return 0;
        }
        p->line_mask&=~(1u<<k);
    }
    if(a->page==CP_SOUNDS) {
        if(!preferences_sound_equal(&a->sounds,&p->sounds)) {
            size_t n=sound_format(&a->sounds,a->sound_text,sizeof(a->sound_text));
            if(!n || !a->host.save_sounds || a->host.save_sounds(a->host.ctx,a->sound_text,n)) goto failed;
            p->sounds=a->sounds;
            p->reload_error=!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_SOUND_RELOAD,0,0);
        }
        if(p->volume!=a->volume || p->muted!=a->muted) {
            if(!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_MASTER,a->volume,a->muted)) goto failed;
            if(a->host.mixer_async) {
                p->writing=p->audio_writing=1;
                text(a,C_STATUS,_("Saving settings...")); preferences_sync(a); return 0;
            }
            p->volume=a->volume; p->muted=a->muted;
        }
        if(p->reload_error) {
            p->reload_error=!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_SOUND_RELOAD,0,0);
            if(p->reload_error) goto failed;
        }
        p->writing=1; preferences_done(a,0);
    } else {
        static struct ciuki_settings now, before; static char out[CFG_TEXT_MAX];
        /* load() already said why (unreadable file, or the profile path is a folder); keep that
         * message instead of the generic disk-space advice below (fx-cpfunc). */
        int machine=a->page==CP_POWER && a->host.power_machine_save &&
            (p->power.power_button!=a->pw_cfg.power_button || p->power.lid!=a->pw_cfg.lid ||
             p->power.hibernate!=a->pw_cfg.hibernate);   /* fx-sshfix round 3 */
        if(a->host.settings_begin && a->host.settings_begin(a->host.ctx,machine)) {
            p->accept=0;
            text(a,C_STATUS,errno==EBUSY ? _("Waiting for settings to finish saving...") :
                _("Settings could not be applied. Check access and free disk space, then choose Apply to retry."));
            preferences_sync(a); return -1;
        }
        if(load(a,&now)) { if(a->host.settings_end) a->host.settings_end(a->host.ctx); p->accept=0; preferences_sync(a); return -1; }
        before=now;
        if(preferences_merge(a,&now)) goto failed;
        int cfg_changed=memcmp(&before,&now,sizeof(now))!=0;
        if(machine) {
            struct pp_machine m; char buf[PP_MACHINE_MAX+1];
            size_t bytes=0; pp_machine_defaults(&m);
            int error=a->host.power_machine_load ? a->host.power_machine_load(a->host.ctx,buf,sizeof(buf),&bytes) : -ENOSYS;
            if(error && error!=-ENOENT) goto failed;
            if(!error && pp_machine_parse(&m,buf,bytes)) goto failed;
            if(p->power.power_button!=a->pw_cfg.power_button) m.power_button=a->pw_cfg.power_button;
            if(p->power.lid!=a->pw_cfg.lid) m.lid=a->pw_cfg.lid;
            /* fx-sshfix round 3: hibernation is the machine's; a power.cfg
             * written before it was takes this administrator's value (the
             * service refuses everyone else) - the one-time migration. */
            if(p->power.hibernate!=a->pw_cfg.hibernate) { m.hibernate=!!a->pw_cfg.hibernate; m.hibernate_set=1; }
            (void)pp_machine_migrate(&m,&a->pw_cfg);
            size_t n=pp_machine_format(&m,buf,sizeof(buf));
            if(!n || a->host.power_machine_save(a->host.ctx,buf,n)) goto failed;
            pp_machine_apply(&a->pw_cfg,&m);
            p->power.power_button=m.power_button; p->power.lid=m.lid; p->power.hibernate=a->pw_cfg.hibernate;
        }
        size_t n=cfg_changed ? cfg_format(&now,out,sizeof(out)) : 0;
        p->file_before_write=a->cfg_loaded;
        if(cfg_changed && (!n || !a->host.save || a->host.save(a->host.ctx,out,n))) goto failed;
        if(cfg_changed) a->cfg_loaded=1;
        p->pending=now; p->pending_power=a->pw_cfg;
        p->writing=1; p->settings_writing=cfg_changed;
        if(a->page==CP_POWER) {
            int button=a->pw_cfg.power_button,lid=a->pw_cfg.lid,hibernate=a->pw_cfg.hibernate;
            pp_load(&p->pending_power,now.extra);
            if(a->host.power_machine_save) { p->pending_power.power_button=button; p->pending_power.lid=lid; p->pending_power.hibernate=hibernate; }
        }
        if(!cfg_changed) { a->cfg=now; if(a->page==CP_POWER) a->pw_cfg=p->pending_power; }
        p->reload_error=!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0);
        if(!cfg_changed || !a->host.save_async) {
            if(a->host.settings_end) a->host.settings_end(a->host.ctx);
            preferences_done(a,0);
        }
    }
    text(a,C_STATUS,p->writing ? _("Saving settings...") : p->reload_error ?
        _("Settings saved. Choose Apply to retry updating the desktop.") : _("Settings saved and applied."));
    preferences_sync(a); return 0;
failed:
    if(a->host.settings_end) a->host.settings_end(a->host.ctx);
    p->accept=0;
    text(a,C_STATUS,_("Settings could not be applied. Check access and free disk space, then choose Apply to retry."));
    preferences_sync(a); return -1;
}
static int preferences_sf_finished(struct cp_app *a)
{
    struct cp_preferences *p=a->preferences;
    if(!p || !p->sf_writing) return 0;
    p->sf_writing=p->writing=0;
    if(a->sf.error) {
        p->accept=0; a->close_pending=a->navigation_pending=0;
        text(a,C_STATUS,_("MIDI settings could not be saved. Choose Apply to retry."));
        preferences_sync(a);
    } else {
        (void)preferences_apply(a,p->accept);
        if(!p->writing) text(a,C_STATUS,_("MIDI configuration saved. Reopen MIDI outputs to apply it."));
    }
    return 1;
}
void cp_audio_saved(struct cp_app *a,int error)
{
    struct cp_preferences *p=a->preferences;
    if(!p || !p->writing || !p->audio_writing) return;
    int pending=p->audio_writing; p->audio_writing=p->writing=0;
    if(error) {
        p->accept=0; a->close_pending=a->navigation_pending=0;
        text(a,C_STATUS,_("The audio settings could not be saved. Choose Apply to retry."));
        preferences_sync(a); return;
    }
    if(pending==1) { p->volume=a->volume; p->muted=a->muted; }
    else p->line_mask&=~(1u<<(pending-2));
    (void)preferences_apply(a,p->accept);
    if(!p->writing && !preferences_dirty(a)) text(a,C_STATUS,_("Settings saved and applied."));
}
