/* Windows 98 composes General and the PIF pages in one property sheet.
 * This adapter uses DOS Box's field table and profile codec, never a VM.
 * SPDX-License-Identifier: MIT */
#include "../dosbox/fields.h"
#define PROP_DOS_FIRST 800
#define PROP_DOS_LAST 999
#define PROP_DOS_UPDATE 998
#define PROP_DOS_VERSIONS 997
/* Use Files' existing Windows argument parser. DOS Box joins command words
 * after its launch options; a command remains data and is never executed. */
static int property_dos_command(const char *arguments,char out[97])
{
    char *text=malloc(strlen(arguments)+1); if (!text) return -ENOMEM;
    strcpy(text,arguments); char *argv[32]; int count=fm_launch_arguments(text,argv,32),e=0;
    out[0]=0;
    for (int i=0;i<count && !e;i++) {
        const char *word=argv[i];
        if (!strncmp(word,"--name=",7) || !strncmp(word,"--dos-kernel=",13) || !strncmp(word,"--network=",10) ||
            !strcmp(word,"--screen=full") || !strcmp(word,"--pause-background") || !strcmp(word,"--properties") || !strcmp(word,"--dos-mode")) continue;
        if (!strncmp(word,"--",2)) { e=-EINVAL; break; }
        size_t used=strlen(out),n=strlen(word);
        if (used+!!used+n>=97) { e=-ENAMETOOLONG; break; }
        if (used) out[used++]=' '; memcpy(out+used,word,n+1);
    }
    if (count<0 || !out[0]) e=-EINVAL;
    if (e) out[0]=0;
    free(text); return e;
}
static void property_dos_prepare(struct files_app *a)
{
    if (!a->dos_profile_read || a->job.count!=1) return;
    const char *path=a->property_link_dos ? a->property_dos_target : a->job.sources[0];
    a->property_dos_command[0]=0;
    if (a->property_have_link && property_dos_launcher(a->property_link.target))
        (void)property_dos_command(a->property_link.arguments,a->property_dos_command);
    const char *command=a->property_dos_command[0] ? a->property_dos_command : NULL;
    struct dosbox_profile *p=calloc(1,sizeof(*p)),*saved=malloc(sizeof(*saved));
    if (!p || !saved || a->dos_profile_read(path,command,p)<0) { free(p); free(saved); return; }
    /* A bundled command rooted at '\' is on private C:, not native C:. */
    if (command && p->command[0]=='\\' && strlen(p->command)+2<sizeof(p->command)) {
        memmove(p->command+2,p->command,strlen(p->command)+1); p->command[0]='C'; p->command[1]=':';
    }
    if (command) {
        snprintf(a->property_target_kind,sizeof(a->property_target_kind),"%s",_("MS-DOS program"));
        char key[97]; if (!dosbox_program_key(p->command,key)) {
            char *slash=strrchr(key,'\\'); if (slash) *slash=0;
            if (key[1]==':' && key[0]!='C') snprintf(a->property_target_folder,sizeof(a->property_target_folder),"%s",key);
            else snprintf(a->property_target_folder,sizeof(a->property_target_folder),_("%s (CiukiDOS C:)"),key);
        }
    }
    *saved=*p; a->property_dos=p; a->property_dos_saved=saved; a->property_have_dos=1;
}
static int property_dos_collect(struct files_app *a)
{
    int page=a->property_last_page-a->property_dos_page;
    if (page<0 || page>=6) return 0;
    struct du_dialog *d=&a->ui->dialog;
    for (unsigned k=8;k<d->count;k++) {
        int field=d->items[k].id-PROP_DOS_FIRST;
        if (field<0 || (unsigned)field>=DB_FIELD_COUNT) continue;
        const struct dosbox_field *f=&db_fields[field];
        if (f->kind==DB_KIND_TEXT) {
            if (strlen(d->items[k].text)>f->maximum) return -ENAMETOOLONG;
            strcpy(db_text(a->property_dos,(unsigned)field),d->items[k].text);
        } else if (f->kind==DB_KIND_HOTKEY) {
            a->property_dos->hotkey=(uint32_t)d->items[k].value;
            if (!dosbox_hotkey_valid(a->property_dos->hotkey)) return -EINVAL;
        } else if (f->kind==DB_KIND_CHECK) *db_value(a->property_dos,(unsigned)field)=(uint32_t)!!d->items[k].value;
        else if (f->kind==DB_KIND_BIT) {
            uint32_t *v=db_value(a->property_dos,(unsigned)field);
            *v=d->items[k].value ? *v|f->maximum : *v&~f->maximum;
        }
    }
    return 0;
}
static void property_dos_controls(struct files_app *a,int page)
{
    unsigned slot=8;
    for (unsigned i=0;i<DB_FIELD_COUNT;i++) {
        const struct dosbox_field *f=&db_fields[i]; if ((int)f->page!=page) continue;
        int x=24+(int)f->col*(552/(int)f->cols), y=48+(int)f->row*32;
        int width=552/(int)f->cols-8; unsigned kind=f->kind;
        if (kind==DB_KIND_LABEL) {
            du_property_control(a->ui,slot++,DU_LABEL,PROP_DOS_FIRST+(int)i,(struct du_rect){x,y,width,24},db_tr(f->name)); continue;
        }
        if (kind==DB_KIND_BUTTON) {
            /* Export/Advanced stays in the existing DOS Box editor. */
            struct du_widget *w=du_property_control(a->ui,slot++,DU_BUTTON,PROP_DOS_LAST,(struct du_rect){x,y,300,25},_("Advanced program settings..."));
            w->disabled=!a->dos_settings && !a->dos_command_settings; continue;
        }
        char text[128];
        if (kind==DB_KIND_CHECK || kind==DB_KIND_BIT) {
            struct du_widget *w=du_property_control(a->ui,slot++,DU_CHECKBOX,PROP_DOS_FIRST+(int)i,(struct du_rect){x,y,width,24},db_tr(f->name));
            w->value=db_checked(a->property_dos,i); w->disabled=!a->dos_profile_write; continue;
        }
        du_property_control(a->ui,slot++,DU_LABEL,PROP_DOS_FIRST+100+(int)i,(struct du_rect){x,y,290,24},db_tr(f->name));
        if (kind==DB_KIND_TEXT) snprintf(text,sizeof(text),"%s",db_text(a->property_dos,i));
        else if (kind==DB_KIND_HOTKEY) property_hotkey(text,a->property_dos->hotkey);
        else if (kind==DB_KIND_COMBO) snprintf(text,sizeof(text),"%s",db_tr(f->choices[db_choice(a->property_dos,i)]));
        else snprintf(text,sizeof(text),"%u",*db_value(a->property_dos,i));
        struct du_widget *w=du_property_control(a->ui,slot++,kind==DB_KIND_TEXT || kind==DB_KIND_HOTKEY ? DU_EDIT : DU_BUTTON,
            PROP_DOS_FIRST+(int)i,(struct du_rect){320,y,254,24},text);
        w->disabled=!a->dos_profile_write;
        if(kind==DB_KIND_HOTKEY) {w->hotkey_capture=1;w->value=(int)a->property_dos->hotkey;
            w->help=_("Press the key combination that will open this shortcut. Backspace clears it.");}
    }
    struct du_widget *w=du_property_control(a->ui,slot++,DU_BUTTON,PROP_LINK_FIND,(struct du_rect){24,326,180,26},_("Find Target..."));
    w->disabled=!a->target_open;
    if (page==0) {
        w=du_property_control(a->ui,slot++,DU_BUTTON,PROP_DOS_UPDATE,(struct du_rect){222,326,190,26},_("Update CiukiDOS"));
        w->disabled=!a->dos_update || a->dos_updating;
        w=du_property_control(a->ui,slot++,DU_BUTTON,PROP_DOS_VERSIONS,(struct du_rect){420,326,154,26},_("Previous versions"));
        w->disabled=!a->dos_version || a->dos_updating;
    }
}
static void property_dos_switch(struct files_app *a)
{
    struct du_dialog *d=&a->ui->dialog;
    int page=(int)d->items[3].active;
    if (page==a->property_last_page) return;
    int e=a->property_have_link && a->property_last_page==1 ? property_link_draft(a) : property_dos_collect(a);
    if (e) { d->items[3].active=(unsigned)a->property_last_page; return; }
    for (unsigned i=8;i<DU_DIALOG_ITEMS;i++) memset(&d->items[i],0,sizeof(d->items[i]));
    d->count=8;
    a->property_last_page=page;
    if (a->property_have_link && page==1) property_link_controls(a);
    else if (page>=a->property_dos_page && page<a->property_dos_page+6) property_dos_controls(a,page-a->property_dos_page);
    else {
        char parent[FM_PATH]; fm_parent(parent,a->job.sources[0]); fm_display_path(parent,parent);
        struct du_widget *w=du_property_control(a->ui,31,DU_EDIT,490,(struct du_rect){164,122,410,23},parent); w->disabled=1;
    }
}
static void property_dos_action(struct files_app *a,int id)
{
    if (id==PROP_DOS_VERSIONS) {
        int e=property_dos_collect(a); if (e) { files_launch_failed(a,e); return; }
        a->dos_version_cursor=0;
        e=scan_submit(a,SCAN_DOS_VERSIONS,NULL,0);
        if (e) files_launch_failed(a,e);
        else { a->dos_updating=1; du_message(a->ui,D_INFO,_("Previous versions"),_("Opening the selected DOS data..."),DU_DLG_ICON_INFO,NULL,0,0,0); }
        return;
    }
    if (id==PROP_DOS_UPDATE) {
        int e=scan_submit(a,SCAN_DOS_UPDATE,NULL,0);
        if (e) files_launch_failed(a,e);
        else {
            a->dos_updating=1;
            du_message(a->ui,D_INFO,_("Update CiukiDOS"),_("Updating CiukiDOS and keeping your DOS files..."),DU_DLG_ICON_INFO,NULL,0,0,0);
        }
        return;
    }
    if (id==PROP_DOS_LAST) {
        int e=a->property_game && a->dos_command_settings ? a->dos_command_settings(a,desk_games[a->property_game-1].command) :
            a->dos_settings ? a->dos_settings(a,a->property_link_dos ? a->property_dos_target : a->job.sources[0]) : -ENOSYS;
        if (e<0) files_launch_failed(a,e);
        return;
    }
    unsigned i=(unsigned)(id-PROP_DOS_FIRST); if (i>=DB_FIELD_COUNT) return;
    if (db_kind(i)==DB_KIND_COMBO || db_kind(i)==DB_KIND_SLIDER) {
        db_step(a->property_dos,i,1);
        for (unsigned k=8;k<a->ui->dialog.count;k++) if (a->ui->dialog.items[k].id==id) {
            char text[128];
            if (db_kind(i)==DB_KIND_COMBO) snprintf(text,sizeof(text),"%s",db_tr(db_fields[i].choices[db_choice(a->property_dos,i)]));
            else snprintf(text,sizeof(text),"%u",*db_value(a->property_dos,i));
            du_set_text(&a->ui->dialog.items[k],text);
        }
    }
    a->ui->dialog.items[2].disabled=0;
}
static int dos_versions_accept(struct du_ui *u,int button,void *ctx)
{
    struct files_app *a=ctx;
    if (button==0) {
        a->dos_version_choice=u->dialog.items[5].value;
        if (a->dos_version_choice<0 || (unsigned)a->dos_version_choice>=a->dos_version_count) return 1;
    }
    return 0;
}
static void dos_versions_changed(struct du_ui *u,const struct du_event *event,void *ctx)
{
    (void)event; struct files_app *a=ctx; int selected=u->dialog.items[5].value;
    du_set_text(&u->dialog.items[6],selected>=0 && (unsigned)selected<a->dos_version_count ? a->dos_versions[selected].base : "");
}
static void dos_versions_dialog(struct files_app *a)
{
    const char *buttons[]={_("Restore"),_("More versions"),_("Close")};
    du_form_dialog(a->ui,D_DOS_VERSIONS,_("Previous versions"),"",600,240,buttons,3,2);
    struct du_dialog *d=&a->ui->dialog;
    for (unsigned i=0;i<3;i++) d->items[i].box=(struct du_rect){d->box.x+240+(int)i*112,d->box.y+202,108,26};
    d->items[0].disabled=!a->dos_version_count; d->items[1].disabled=a->dos_version_count<16;
    for (unsigned i=0;i<a->dos_version_count;i++) {
        const struct ciuki_dosvm_save_version *v=&a->dos_versions[i];
        snprintf(a->dos_version_labels[i],sizeof(a->dos_version_labels[i]),_("%04u-%02u-%02u %02u:%02u:%02u   %.12s   %u bytes"),
            1980u+(v->write_date>>9),(v->write_date>>5)&15u,v->write_date&31u,
            v->write_time>>11,(v->write_time>>5)&63u,(v->write_time&31u)*2u,v->base,v->bytes);
        a->dos_version_items[i]=(struct du_item){.text={a->dos_version_labels[i]}};
    }
    du_property_control(a->ui,4,DU_LABEL,994,(struct du_rect){18,42,564,44},
        a->dos_version_count ? _("Choose a date, DOS base and size. Restoring keeps the current data as a previous version.") : _("No previous versions are available on this page."));
    struct du_widget *w=du_property_control(a->ui,5,DU_COMBO,995,(struct du_rect){18,96,564,26},"");
    du_combo_set(w,a->dos_version_items,a->dos_version_count,a->dos_version_count ? 0 : -1);
    w=du_property_control(a->ui,6,DU_EDIT,996,(struct du_rect){18,140,564,26},a->dos_version_count ? a->dos_versions[0].base : "");
    w->disabled=1;
    d->changed=dos_versions_changed; d->sheet_ctx=a;
    d->accept=dos_versions_accept; d->accept_ctx=a; d->focus=a->dos_version_count ? 5 : 2;
}
static int property_dos_commit(struct files_app *a)
{
    int e=property_dos_collect(a); if (e) return e;
    if (!dosbox_profile_valid(a->property_dos)) return -EINVAL;
    if (!memcmp(a->property_dos,a->property_dos_saved,sizeof(*a->property_dos))) return 0;
    e=a->dos_profile_write ? a->dos_profile_write(a->property_dos) : -EROFS;
    if (!e) *a->property_dos_saved=*a->property_dos;
    return e;
}

static int property_dos_path(const struct dosbox_profile *profile,char out[FM_PATH])
{
    char key[97]; if (dosbox_program_key(profile->command,key)) return -EINVAL;
    const char *p=key; char drive='C';
    if (p[0] && p[1]==':') { drive=p[0]; p+=2; }
    char full[260];
    if (*p!='\\' && *p!='/') {
        const char *dir=profile->directory; if (dir[0] && dir[1]==':') { drive=dir[0]; dir+=2; }
        int n=snprintf(full,sizeof(full),"%s\\%s",dir,p); if (n<0 || (size_t)n>=sizeof(full)) return -ENAMETOOLONG;
        p=full;
    }
    if (drive>='a' && drive<='z') drive=(char)(drive-32);
    if (drive<'A' || drive>'Z') return -EINVAL;
    while (*p=='\\' || *p=='/') p++;
    int n=drive=='C' ? snprintf(out,FM_PATH,FM_DOS_ROOT "/%s",p) : drive=='D' ? snprintf(out,FM_PATH,"/%s",p) : snprintf(out,FM_PATH,"/mnt/%c/%s",drive-'A'+'a',p);
    if (n<0 || n>=FM_PATH) return -ENAMETOOLONG;
    for (char *q=out;*q;q++) if (*q=='\\') *q='/';
    return 0;
}

static int property_dos_target(struct files_app *a,char out[FM_PATH])
{
    int e=property_dos_collect(a); if (e) return e;
    if (a->property_have_link && a->property_last_page==1 && a->property_dos_command[0]) {
        const char *target=a->ui->dialog.items[PROP_LINK_SLOT+5].text;
        if (!property_dos_launcher(target)) return fm_posix_path(out,target);
        char command[97];
        e=property_dos_command(a->ui->dialog.items[PROP_LINK_SLOT+7].text,command); if (e) return e;
        if (strcmp(command,a->property_dos_command)) {
            struct dosbox_profile *p=malloc(sizeof(*p)); if (!p) return -ENOMEM;
            e=a->dos_profile_read(NULL,command,p); if (!e) e=property_dos_path(p,out);
            free(p); return e;
        }
    }
    return property_dos_path(a->property_dos,out);
}
