/* SPDX-License-Identifier: MIT
 * Volume Control window (Windows 98 "Volume Control" master column). */
#include "mixer.h"
#include "l10n.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

void mixer_split(int volume, int balance, uint32_t *left, uint32_t *right)
{
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    if (balance < -100) balance = -100;
    if (balance > 100) balance = 100;
    *left = (uint32_t)(balance > 0 ? volume * (100 - balance) / 100 : volume);
    *right = (uint32_t)(balance < 0 ? volume * (100 + balance) / 100 : volume);
}
void mixer_join(uint32_t left, uint32_t right, int *volume, int *balance)
{
    uint32_t v = left > right ? left : right;
    *volume = (int)v;
    if (!v || left == right) *balance = 0;
    else if (right > left) *balance = 100 - (int)(left * 100 / v);
    else *balance = -(100 - (int)(right * 100 / v));
}

static const char *const line_names[]={N_("Master"),N_("Wave"),"MIDI",N_("CD Audio"),N_("Line In"),N_("Microphone")};
static int line_id(unsigned line,unsigned kind) { return MX_LINE_BASE+(int)line*10+(int)kind; }
static unsigned mode(const struct mixer_app *a) { return a->other ? 2u : (unsigned)a->recording; }
static void visibility(struct mixer_app *a)
{
    unsigned mask=a->visible[mode(a)];int x=8,changed=0;
    for (unsigned i=0;i<6;i++) {
        int visible=!a->other && (mask&(1u<<i));
        int group_id=i ? line_id(i,4) : MX_GROUP;
        struct du_widget *g=du_get(a->ui,group_id);
        int dx=g ? x-g->box.x : 0;
        for (unsigned j=0;j<a->ui->count;j++) {
            struct du_widget *w=&a->ui->widgets[j];
            if ((i && w->id>=line_id(i,0) && w->id<=line_id(i,5)) ||
                (!i && ((w->id>=MX_VOLUME && w->id<=MX_LEVEL) || w->id==MX_GROUP || w->id==MX_BALANCE || w->id==MX_LEFT || w->id==MX_RIGHT || w->id==MX_MASTER_ADV))) {
                int advanced=w->id==MX_MASTER_ADV || w->id==line_id(CIUKI_MIXER_MIC,5);
                changed|=(!advanced && w->hidden!=!visible) || (visible && dx);
                if (!advanced) w->hidden=!visible;
                if (visible) w->box.x+=dx;
            }
        }
        struct du_widget *button=du_get(a->ui,i ? line_id(i,5) : MX_MASTER_ADV);
        if (button) {
            int hidden=!visible || !a->advanced_enabled || (i!=0 && i!=CIUKI_MIXER_MIC) ||
                !(a->advanced_available & (i ? 4u : 3u));
            changed|=button->hidden!=hidden;button->hidden=hidden;
        }
        if (visible) x+=i ? 102 : 100;
    }
    struct du_widget *boost=du_get(a->ui,MX_BOOST);
    if (boost) {int hidden=a->other && !(mask&4);changed|=boost->hidden!=hidden;boost->hidden=hidden;}
    for(unsigned i=0;i<2;i++) {
        struct du_widget *w=du_get(a->ui,i ? MX_OTHER_HINT : MX_OTHER_OPEN);
        if(w){changed|=w->hidden!=!a->other;w->hidden=!a->other;}
    }
    if(changed) du_invalidate(a->ui,(struct du_rect){0,28,MIXER_W,MIXER_H-48});
}
static void lines_show(struct mixer_app *a)
{
    for (unsigned i=1;i<=5;i++) {
        struct ciuki_mixer_line *l=&a->lines[i];
        struct du_widget *v=du_get(a->ui,line_id(i,0)), *b=du_get(a->ui,line_id(i,1));
        struct du_widget *m=du_get(a->ui,line_id(i,2)), *label=du_get(a->ui,line_id(i,3));
        if (!v || !b || !m || !label) continue;
        int changed=v->value!=100-a->line_volume[i] || b->value!=a->line_balance[i]+100 ||
            v->disabled!=!l->available;
        v->value=100-a->line_volume[i]; b->value=a->line_balance[i]+100;
        v->disabled=m->disabled=!l->available;
        b->disabled=!l->available || a->recording || i==CIUKI_MIXER_MIC;
        char text[64];
        snprintf(text,sizeof(text),"%s",a->recording ? _("Select") : _("Mute"));
        m->value=(int)(a->recording ? l->selected : l->mute);
        changed|=strcmp(m->text,text)!=0; du_set_text(m,text);
        snprintf(text,sizeof(text),l->available ? "%d%%" : _("Unavailable"),a->line_volume[i]);
        changed|=strcmp(label->text,text)!=0; du_set_text(label,text);
        struct du_widget *group=du_get(a->ui,line_id(i,4));
        const char *name=a->recording && i==CIUKI_MIXER_WAVE ? _("Stereo Mix") : _(line_names[i]);
        if (group && strcmp(group->text,name)) { changed=1; du_set_text(group,name); }
        if (changed) { struct du_widget *group=du_get(a->ui,line_id(i,4));if(group) du_invalidate(a->ui,group->box); }
    }
    struct du_widget *mode=du_get(a->ui,MX_MODE);
    const char *caption=a->recording ? C_("mixer mode", "&Playback controls") : C_("mixer mode", "&Recording controls");
    if (mode && strcmp(mode->text,caption)) { du_set_text(mode,caption); du_invalidate(a->ui,mode->box); }
}
static int advanced_get(struct mixer_app *,unsigned,struct ciuki_mixer_line *);
static void lines_refresh(struct mixer_app *a)
{
    for (unsigned i=1;i<=5;i++) {
        if (a->line_pending & (1u<<i)) continue;
        struct ciuki_mixer_line l={.version=1,.size=sizeof(l),.line=i,.recording=(unsigned)a->recording};
        int e=a->backend && a->backend->line_get ? a->backend->line_get(a->backend->ctx,&l) : -ENODEV;
        if (e) l.available=0;
        a->lines[i]=l; mixer_join(l.left,l.right,&a->line_volume[i],&a->line_balance[i]);
    }
    struct ciuki_mixer_line boost={.version=1,.size=sizeof(boost),.line=CIUKI_MIXER_MIC_BOOST};
    int e=a->backend && a->backend->line_get ? a->backend->line_get(a->backend->ctx,&boost) : -ENODEV;
    a->boost_available=!e && boost.available;a->boost=boost.left!=0;
    struct du_widget *w=du_get(a->ui,MX_BOOST);
    if(w){w->disabled=!a->boost_available;w->value=a->boost;du_set_text(w,_("Microphone boost"));du_invalidate(a->ui,w->box);}
    a->advanced_available=0;
    for (unsigned i=0;i<3;i++) {
        struct ciuki_mixer_line line;
        if (!advanced_get(a,i,&line) && line.available) a->advanced_available|=1u<<i;
    }
    lines_show(a);
}
static void lines_apply(struct mixer_app *a)
{
    for (unsigned i=1;i<=5;i++) if (a->line_pending & (1u<<i)) {
        struct ciuki_mixer_line l=a->lines[i];
        mixer_split(a->line_volume[i],a->line_balance[i],&l.left,&l.right);
        l.available=l.reserved=0;
        int e=a->backend && a->backend->line_set ? a->backend->line_set(a->backend->ctx,&l) : -ENODEV;
        if (e) snprintf(a->status,sizeof(a->status),_("The %s control could not be changed (error %d)"),_(line_names[i]),e);
    }
    a->line_pending=0;
}
static void show(struct mixer_app *a)
{
    struct du_ui *u=a->ui;
    for (unsigned i=0;i<u->count;i++) {
        struct du_widget *w=&u->widgets[i];
        int value=w->value,disabled=w->disabled; char text[sizeof(w->text)];
        snprintf(text,sizeof(text),"%s",w->text);
        if (w->id==MX_VOLUME) value=100-a->volume;
        if (w->id==MX_BALANCE) value=a->balance+100;
        if (w->id==MX_MUTE) { value=a->mute;snprintf(text,sizeof(text),"%s",C_("dialog:mixer","&Mute")); }
        if (w->id==MX_LEVEL) {
            uint32_t l,r; mixer_split(a->volume,a->balance,&l,&r);
            if (l==r) snprintf(text,sizeof(text),"%d%%",a->volume);
            else snprintf(text,sizeof(text),_("L %u  R %u"),(unsigned)l,(unsigned)r);
        }
        if (w->id>=MX_VOLUME && w->id<=MX_MUTE) disabled=!a->available || a->recording;
        if (w->id==MX_STATUS) snprintf(text,sizeof(text),"%s",a->status);
        if (value!=w->value || disabled!=w->disabled || strcmp(text,w->text)) {
            w->value=value; w->disabled=(uint8_t)disabled; du_set_text(w,text); du_invalidate(u,w->box);
        }
    }
}
static uint32_t master_levels(const struct ciuki_mixer_master *m)
{ return (m->left & 0xffu) | (m->right & 0xffu) << 8 | (m->mute ? 1u : 0u) << 16; }
static void describe(struct mixer_app *a)
{
    if (!a->available) snprintf(a->status, sizeof(a->status), _("No mixer: /dev/mixer is unavailable (error %d)"), a->error);
    else if (a->waiting || a->pending) snprintf(a->status, sizeof(a->status), _("Applying..."));
    else if (a->master.save_state == CIUKI_MIXER_SAVED) snprintf(a->status, sizeof(a->status), _("Saved in the system audio settings"));
    /* fx-9b: a volume-key change is applied at once and saved by the desktop
     * once the keys are quiet (error 0). */
    else if (a->master.save_state == CIUKI_MIXER_UNSAVED && !a->master.save_error) snprintf(a->status, sizeof(a->status), _("Applied by the volume keys; saved shortly"));
    /* fx-areafix2 item 7: inside a user session the kernel applies the
     * master for the session only and never writes the machine default
     * (sec-k04, audio_dev.c audio_master_apply: save_error -EOPNOTSUPP).
     * The desktop keeps the session's levels in the user's profile
     * (Desktop\Audio, master_storage.c) and applies them again at logon;
     * its answer to this window's own change reports a failed profile save. */
    else if (mixer_session_scope(&a->master)) {
        if (a->unsaved_error && master_levels(&a->master) == a->unsaved_levels)
            snprintf(a->status, sizeof(a->status), _("Applied, not saved (error %d)"), a->unsaved_error);
        else snprintf(a->status, sizeof(a->status), _("Saved in your user profile"));
    }
    else if (a->master.save_state == CIUKI_MIXER_UNSAVED) snprintf(a->status, sizeof(a->status), _("Applied, not saved (error %d)"), (int)a->master.save_error);
    else snprintf(a->status, sizeof(a->status), _("Default setting (nothing saved yet)"));
}
void mixer_refresh(struct mixer_app *a)
{
    struct ciuki_mixer_master m;
    memset(&m, 0, sizeof(m)); m.version = 1; m.size = sizeof(m);
    int err = a->backend && a->backend->get ? a->backend->get(a->backend->ctx, &m) : -ENODEV;
    a->available = !err; a->error = err;
    if (!err) {
        a->master = m;
        if (!a->pending && !a->waiting) { mixer_join(m.left, m.right, &a->volume, &a->balance); a->mute = m.mute != 0; }
    }
    describe(a); show(a); lines_refresh(a); visibility(a);
}
static void apply(struct mixer_app *a)
{
    uint32_t l, r; mixer_split(a->volume, a->balance, &l, &r);
    a->pending = 0;
    int err = a->backend && a->backend->set ? a->backend->set(a->backend->ctx, l, r, (uint32_t)a->mute) : -ENODEV;
    if (err) { snprintf(a->status, sizeof(a->status), _("The volume could not be changed (error %d)"), err); show(a); return; }
    a->waiting = 1; describe(a); show(a);
}
void mixer_result(struct mixer_app *a, int result)
{
    a->waiting = 0;
    a->unsaved_error = 0;
    if (result) {
        mixer_refresh(a);
        /* Applied but the desktop could not save it in the profile. */
        if (a->available && mixer_session_scope(&a->master)) {
            a->unsaved_error = result;
            a->unsaved_levels = master_levels(&a->master);
        }
        snprintf(a->status, sizeof(a->status), result == -EPERM ? _("Only the desktop can change the volume (access denied)") :
                 result == -ENODEV ? _("The desktop has no mixer control handle") : _("The volume could not be changed (error %d)"), result);
        show(a);
        if (a->ui->dialog.id==MX_D_ADVANCED) {du_set_text(&a->ui->dialog.items[11],a->status);du_invalidate(a->ui,a->ui->dialog.box);}
        return;
    }
    mixer_refresh(a);
}

static int advanced_get(struct mixer_app *a,unsigned i,struct ciuki_mixer_line *line)
{
    static const unsigned ids[]={CIUKI_MIXER_BASS,CIUKI_MIXER_TREBLE,CIUKI_MIXER_MIC_BOOST};
    *line=(struct ciuki_mixer_line){.version=1,.size=sizeof(*line),.line=ids[i]};
    return a->backend && a->backend->line_get ? a->backend->line_get(a->backend->ctx,line) : -ENODEV;
}
static const char *advanced_name(unsigned i)
{
    static const char *const names[]={NC_("dialog:mixer-advanced","&Bass"),NC_("dialog:mixer-advanced","&Treble"),NC_("dialog:mixer-advanced","&Microphone boost")};
    return C_("dialog:mixer-advanced",names[i]);
}
static void properties_read(struct mixer_app *a)
{
    unsigned mask=0;
    for (unsigned i=0;i<6;i++) if (a->ui->dialog.items[12+i].value) mask|=1u<<i;
    a->draft_visible[a->properties_mode]=mask;
}
static void properties_lines(struct mixer_app *a)
{
    struct du_ui *u=a->ui;
    for (unsigned i=0;i<6;i++) {
        const char *name=_(line_names[i]);int available=0;
        if (a->properties_mode==2) {
            if (i<3) { struct ciuki_mixer_line l;available=!advanced_get(a,i,&l) && l.available;static const char *const extras[]={NC_("dialog:mixer-lines","&Bass"),NC_("dialog:mixer-lines","Tr&eble"),NC_("dialog:mixer-lines","Microphone boo&st")};name=C_("dialog:mixer-lines",extras[i]); }
        } else if (!i) available=!a->properties_mode && a->available;
        else {
            struct ciuki_mixer_line l={.version=1,.size=sizeof(l),.line=i,.recording=(unsigned)a->properties_mode};
            available=a->backend && a->backend->line_get && !a->backend->line_get(a->backend->ctx,&l) && l.available;
            if (a->properties_mode && i==1) name=_("Stereo Mix");
        }
        static const char *const captions[]={NC_("dialog:mixer-lines","&Master"),NC_("dialog:mixer-lines","&Wave"),NC_("dialog:mixer-lines","M&IDI"),NC_("dialog:mixer-lines","CD &Audio"),NC_("dialog:mixer-lines","&Line In"),NC_("dialog:mixer-lines","Microp&hone")};
        if (a->properties_mode!=2) name=a->properties_mode && i==1 ? C_("dialog:mixer-lines","Stereo Mi&x") : C_("dialog:mixer-lines",captions[i]);
        struct du_widget *w=du_property_control(u,12+i,DU_CHECKBOX,MX_VISIBLE_BASE+(int)i,
            (struct du_rect){16+(int)(i%2)*280,132+(int)(i/2)*26,268,22},name);
        w->hidden=a->properties_mode==2 && i>=3;
        w->disabled=!available;w->value=!!(a->draft_visible[a->properties_mode]&(1u<<i));
    }
    du_invalidate(u,u->dialog.box);
}
static void properties_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct mixer_app *a=ctx;(void)u;
    if (e->type==DU_EV_CHANGE && e->id>=MX_PLAYBACK && e->id<=MX_OTHER) {
        properties_read(a);a->properties_mode=e->id-MX_PLAYBACK;properties_lines(a);
    }
}
static int properties_accept(struct du_ui *u,int button,void *ctx)
{
    struct mixer_app *a=ctx;(void)u;if (button) return 0;
    properties_read(a);memcpy(a->visible,a->draft_visible,sizeof(a->visible));
    if (a->line_pending) lines_apply(a);
    a->other=a->properties_mode==2;a->recording=a->properties_mode==1;
    mixer_refresh(a);return 0;
}
static void properties_open(struct mixer_app *a)
{
    struct du_ui *u=a->ui;static const char *buttons[2];
    buttons[0]=C_("dialog:mixer-properties","&OK");buttons[1]=C_("dialog:mixer-properties","&Cancel");
    memcpy(a->draft_visible,a->visible,sizeof(a->visible));a->properties_mode=(int)mode(a);
    if (du_form_dialog(u,MX_D_PROPERTIES,_("Volume Control Properties"),"",600,296,buttons,2,1)) return;
    u->dialog.accept=properties_accept;u->dialog.accept_ctx=a;u->dialog.changed=properties_changed;u->dialog.sheet_ctx=a;
    du_property_control(u,4,DU_LABEL,0,(struct du_rect){16,4,568,20},C_("dialog:mixer-properties","Mixer &device:"))->buddy=MX_DEVICE;
    a->device_item=(struct du_item){.text={a->device_name}};
    struct du_widget *w=du_property_control(u,5,DU_COMBO,MX_DEVICE,(struct du_rect){16,28,568,24},"");
    du_combo_set(w,&a->device_item,1,0);w->disabled=1; /* one mixer endpoint in the current driver API */
    du_property_control(u,6,DU_LABEL,0,(struct du_rect){16,60,568,20},_("Adjust volume for:"));
    const char *names[]={C_("dialog:mixer-properties","&Playback"),C_("dialog:mixer-properties","&Recording"),C_("dialog:mixer-properties","O&ther")};
    for (unsigned i=0;i<3;i++) {
        w=du_property_control(u,7+i,DU_RADIO,MX_PLAYBACK+(int)i,(struct du_rect){16+(int)i*184,84,180,22},names[i]);
        w->total=1;w->value=(int)i==a->properties_mode;
    }
    du_property_control(u,10,DU_LABEL,0,(struct du_rect){16,110,568,20},_("Show the following controls:"));
    properties_lines(a);u->dialog.focus=7+(int)mode(a);
}
static void advanced_changed(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct mixer_app *a=ctx;
    if ((e->type!=DU_EV_CHANGE && e->type!=DU_EV_ACTIVATE) || e->id<MX_ADV_BASE || e->id>=MX_ADV_BASE+3) return;
    unsigned i=(unsigned)(e->id-MX_ADV_BASE);if (!a->advanced[i].available) return;
    struct ciuki_mixer_line line=a->advanced[i];unsigned level=(unsigned)u->dialog.items[5+i*2].value;
    line.left=line.right=i==2 ? (level ? 100 : 0) : level;line.available=0;
    int error=a->backend && a->backend->line_set ? a->backend->line_set(a->backend->ctx,&line) : -ENODEV;
    if (error) {
        u->dialog.items[5+i*2].value=i==2 ? a->advanced[i].left!=0 : (int)a->advanced[i].left;
        du_set_text(&u->dialog.items[11],_("The audio control could not be changed."));
    }
    else {
        a->advanced[i]=line;a->advanced[i].available=1;
        if(i<2){char text[96];snprintf(text,sizeof(text),"%s: %u%%",advanced_name(i),line.left);du_set_text(&u->dialog.items[4+i*2],text);}
    }
    du_invalidate(u,u->dialog.box);
}
static void advanced_open(struct mixer_app *a,int line)
{
    struct du_ui *u=a->ui;static const char *buttons[1];buttons[0]=C_("dialog:mixer-advanced","&Close");
    unsigned rows=0;
    for (unsigned i=0;i<3;i++) if (!(line==0 && i==2) && !(line==CIUKI_MIXER_MIC && i!=2) &&
        !(a->other && !(a->visible[2]&(1u<<i)))) rows++;
    if (du_form_dialog(u,MX_D_ADVANCED,_("Advanced Controls"),"",400,118+(int)rows*48,buttons,1,0)) return;
    u->dialog.changed=advanced_changed;u->dialog.sheet_ctx=a;
    unsigned row=0;
    for (unsigned i=0;i<3;i++) {
        int hidden=(line==0 && i==2) || (line==CIUKI_MIXER_MIC && i!=2) || (a->other && !(a->visible[2]&(1u<<i)));
        int y=12+(int)row*48;if (!hidden) row++;
        int error=advanced_get(a,i,&a->advanced[i]);int available=!error && a->advanced[i].available;
        if (error) a->advanced[i].available=0;
        struct du_widget *label=du_property_control(u,4+i*2,DU_LABEL,0,(struct du_rect){16,y,120,22},i==2 ? "" : advanced_name(i));
        label->buddy=MX_ADV_BASE+(int)i;
        struct du_widget *w=du_property_control(u,5+i*2,i==2 ? DU_CHECKBOX : DU_TRACKBAR,MX_ADV_BASE+(int)i,
            (struct du_rect){i==2 ? 16 : 144,y,i==2 ? 368 : 240,24},i==2 ? advanced_name(i) : "");
        if (i<2) du_trackbar_set(w,0,100,(int)a->advanced[i].left,7,14,0);else w->value=a->advanced[i].left!=0;
        if (i<2) {
            char text[96];snprintf(text,sizeof(text),"%s: %u%%",advanced_name(i),a->advanced[i].left);du_set_text(label,text);
        }
        w->disabled=!available;w->hidden=hidden;label->hidden=w->hidden;
    }
    du_property_control(u,11,DU_LABEL,0,(struct du_rect){16,16+(int)rows*48,368,32},_("Unavailable controls are not supported by this device."));
    u->dialog.focus=0;
}

static const struct du_menu_item options_template[] = { {NC_("menu:mixer-options", "&Refresh"), MX_M_REFRESH, DU_KEY_F5, 0, 0},
    {NC_("menu:mixer-options", "&Properties..."),MX_M_PROPERTIES,0,0,0},
    {NC_("menu:mixer-options", "&Advanced Controls"),MX_M_ADVANCED,0,0,0},
    {"", 0, 0, 0, DU_ITEM_SEPARATOR}, {NC_("menu:mixer-options", "E&xit"), MX_M_EXIT, 0, 0, 0} };
static const struct du_menu_item help_template[] = { {NC_("menu:mixer-help", "&About Volume Control"), MX_M_ABOUT, 0, 0, 0} };

void mixer_attach(struct mixer_app *a, struct du_ui *u, const struct mixer_backend *backend)
{
    a->ui = u; a->backend = backend; u->event = mixer_event; u->user = a;
    memcpy(a->options_items, options_template, sizeof(options_template));
    memcpy(a->help_items, help_template, sizeof(help_template));
    for(unsigned i=0;i<5;i++) if(i!=3) a->options_items[i].label=C_("menu:mixer-options",a->options_items[i].label);
    a->visible[0]=a->visible[1]=63;a->visible[2]=7;
    if(!a->device_name[0]) snprintf(a->device_name,sizeof(a->device_name),"%s",_("System audio mixer"));
    a->help_items[0].label = C_("menu:mixer-help", a->help_items[0].label);
    a->menus[0] = (struct du_menu){C_("menu:mixer-bar", "&Options"), a->options_items, 5};
    a->menus[1] = (struct du_menu){C_("menu:mixer-bar", "&Help"), a->help_items, 1};
    u->menus = a->menus; u->menu_count = 2;
    du_add(u, DU_GROUP, MX_GROUP, (struct du_rect){8, 28, 96, 262}, _("Master"));
    struct du_widget *v = du_add(u, DU_TRACKBAR, MX_VOLUME, (struct du_rect){44, 86, 26, 110}, "");
    du_trackbar_set(v, 0, 100, 0, 2, 10, 0);
    du_add(u, DU_LABEL, MX_LEVEL, (struct du_rect){14, 200, 86, 16}, "");
    du_add(u, DU_CHECKBOX, MX_MUTE, (struct du_rect){18, 224, 76, 22}, "&Mute");  /* l10n-ignore (replaced by show() with the translated label) */
    du_add(u,DU_BUTTON,MX_MODE,(struct du_rect){8,2,220,24},C_("mixer mode", "&Recording controls"));
    du_add(u,DU_CHECKBOX,MX_BOOST,(struct du_rect){360,2,250,24},"Microphone boost");  /* l10n-ignore (replaced by lines_refresh) */
    struct du_widget *b = du_add(u, DU_TRACKBAR, MX_BALANCE, (struct du_rect){24, 56, 64, 24}, "");
    du_trackbar_set(b, 0, 200, 100, 5, 20, 0);
    du_add(u, DU_LABEL, MX_LEFT, (struct du_rect){14, 60, 10, 18}, C_("balance", "L"));
    du_add(u, DU_LABEL, MX_RIGHT, (struct du_rect){90, 60, 10, 18}, C_("balance", "R"));
    du_add(u, DU_STATUS, MX_STATUS, (struct du_rect){0, MIXER_H - 20, MIXER_W, 20}, "");
    for (unsigned i=1;i<=5;i++) {
        int x=108+(int)(i-1)*102;
        du_add(u,DU_GROUP,line_id(i,4),(struct du_rect){x,28,100,262},_(line_names[i]));
        struct du_widget *vol=du_add(u,DU_TRACKBAR,line_id(i,0),(struct du_rect){x+37,86,26,110},"");
        du_trackbar_set(vol,0,100,0,2,10,0);
        struct du_widget *bal=du_add(u,DU_TRACKBAR,line_id(i,1),(struct du_rect){x+8,56,84,24},"");
        du_trackbar_set(bal,0,200,100,5,20,0);
        du_add(u,DU_LABEL,line_id(i,3),(struct du_rect){x+6,200,88,18},"");
        du_add(u,DU_CHECKBOX,line_id(i,2),(struct du_rect){x+6,224,88,22},"Mute");  /* l10n-ignore (replaced by lines_show) */
    }
    du_add(u,DU_BUTTON,MX_MASTER_ADV,(struct du_rect){14,252,84,23},C_("mixer-line","&Advanced..."));
    du_add(u,DU_BUTTON,line_id(CIUKI_MIXER_MIC,5),(struct du_rect){522,252,88,23},C_("mixer-line","&Advanced..."));
    du_add(u,DU_LABEL,MX_OTHER_HINT,(struct du_rect){16,80,588,36},_("Adjust the selected tone controls and device switches in Advanced Controls."));
    du_add(u,DU_BUTTON,MX_OTHER_OPEN,(struct du_rect){16,128,280,23},C_("dialog:mixer-other","&Advanced Controls..."));
    for (unsigned i=0;i<u->count;i++) if (u->widgets[i].id!=MX_STATUS) u->widgets[i].box.y+=30;
    mixer_refresh(a);
    u->focus = -1;
}

void mixer_event(struct du_ui *u, const struct du_event *e, void *user)
{
    struct mixer_app *a = user;
    struct du_event action=*e;
    if (e->type==DU_EV_CHANGE && (e->id==MX_MUTE || e->id==MX_BOOST)) { action.type=DU_EV_ACTIVATE;e=&action; }
    if ((e->type==DU_EV_CHANGE || e->type==DU_EV_ACTIVATE) && e->id>=MX_LINE_BASE+10 && e->id<MX_LINE_BASE+60) {
        unsigned i=(unsigned)(e->id-MX_LINE_BASE)/10,kind=(unsigned)(e->id-MX_LINE_BASE)%10;
        if (kind==5 && e->type==DU_EV_ACTIVATE && i==CIUKI_MIXER_MIC) { advanced_open(a,(int)i);return; }
        if (!a->lines[i].available) return;
        if (kind==0) a->line_volume[i]=100-du_get(u,e->id)->value;
        else if (kind==1) a->line_balance[i]=du_get(u,e->id)->value-100;
        else if (kind==2) {
            if (a->recording) {
                for (unsigned j=1;j<=5;j++) a->lines[j].selected=j==i;
            }
            else a->lines[i].mute^=1;
        } else return;
        a->line_pending|=1u<<i;
        if (kind==2) { lines_apply(a); lines_show(a); show(a); }
        else { du_timer_start(u,MX_T_APPLY,120000000ull,0); lines_show(a); }
        return;
    }
    switch (e->type) {
    case DU_EV_CHANGE:
        if (e->id == MX_VOLUME) a->volume = 100 - du_get(u, MX_VOLUME)->value;
        else if (e->id == MX_BALANCE) a->balance = du_get(u, MX_BALANCE)->value - 100;
        else return;
        /* A drag produces many values: apply the last one 120 ms after it stops. */
        a->pending = 1; du_timer_start(u, MX_T_APPLY, 120000000ull, 0);
        describe(a); show(a);
        return;
    case DU_EV_TICK:
        if (e->id == MX_T_APPLY) { if (a->pending) apply(a); if (a->line_pending) { lines_apply(a); lines_show(a); show(a); } }
        else if (e->id == MX_T_POLL && !a->pending && !a->waiting && u->capture < 0) mixer_refresh(a);
        return;
    case DU_EV_ACTIVATE:
        if(e->id==MX_BOOST && a->boost_available) {
            unsigned level=a->boost ? 0 : 100;
            struct ciuki_mixer_line boost={.version=1,.size=sizeof(boost),.line=CIUKI_MIXER_MIC_BOOST,.left=level,.right=level};
            int error=a->backend->line_set ? a->backend->line_set(a->backend->ctx,&boost) : -ENODEV;
            if(error)snprintf(a->status,sizeof(a->status),_("Microphone boost failed (error %d)"),error);
            else a->boost^=1;
            du_get(u,MX_BOOST)->value=a->boost;
            du_invalidate(u,du_get(u,MX_BOOST)->box);
        }
        else if (e->id==MX_MODE) {
            if (a->line_pending) lines_apply(a);
            a->other=0;a->recording^=1; lines_refresh(a); visibility(a);
        }
        else if (e->id == MX_MUTE) { a->mute = !a->mute; apply(a); }
        else if (e->id == MX_M_PROPERTIES) properties_open(a);
        else if (e->id == MX_M_ADVANCED) {
            a->advanced_enabled^=1;
            a->options_items[2].flags=a->advanced_enabled ? DU_ITEM_CHECKED : 0;
            visibility(a);
        }
        else if (e->id==MX_MASTER_ADV) advanced_open(a,0);
        else if (e->id==MX_OTHER_OPEN) advanced_open(a,-1);
        else if (e->id == MX_M_REFRESH) mixer_refresh(a);
        else if (e->id == MX_M_EXIT) { if (a->quit) a->quit(a->host); }
        else if (e->id == MX_M_ABOUT) {
            if (du_about(u, _("Volume Control"), _("Playback and recording lines of the audio device.\nCode: MIT.")))
            du_message(u, 1, _("About Volume Control"), _("CiukiOS Volume Control - Classic computing, one woof at a time.\n"
                       "Playback and recording lines supplied by the audio device.\nCode: MIT."), DU_DLG_ICON_INFO, NULL, 0, 0, 0);
        }
        u->focus = -1;
        break;
    case DU_EV_KEY: {
        /* Up/Down or PgUp/PgDn: volume; Left/Right: balance; M: mute. */
        int dv = e->key == DU_KEY_UP ? 2 : e->key == DU_KEY_DOWN ? -2 : e->key == DU_KEY_PGUP ? 10 : e->key == DU_KEY_PGDN ? -10 : 0;
        int db = e->key == DU_KEY_LEFT ? -5 : e->key == DU_KEY_RIGHT ? 5 : 0;
        if (!a->available || a->recording) return;
        if (dv || db) {
            a->volume += dv; a->balance += db;
            if (a->volume < 0) a->volume = 0;
            if (a->volume > 100) a->volume = 100;
            if (a->balance < -100) a->balance = -100;
            if (a->balance > 100) a->balance = 100;
            a->pending = 1; du_timer_start(u, MX_T_APPLY, 120000000ull, 0);
        } else if (e->ch == 'm' || e->ch == 'M') { a->mute = !a->mute; apply(a); }
        else return;
        describe(a); show(a);
        break;
    }
    default: return;
    }
    show(a);
}
