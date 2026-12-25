/* SPDX-License-Identifier: MIT
 * G18 private shell helpers. Included by shell.c after its painting helpers. */
#ifndef CIUKI_SHELL_G18_H
#define CIUKI_SHELL_G18_H
#include "desk_tr.h"   /* fx-l10n */
/* SH_LINK_MENU_BASE/DEPTH: shell.h (fx-areafix2). Menu kinds travel in sh_item.arg (int16_t). */
_Static_assert(SH_LINK_MENU_BASE>=SH_MENU_FOLDER_BASE+SH_FOLDERS && SH_LINK_MENU_BASE+DESK_LINKS*SH_LINK_MENU_DEPTH<=32767,"Start menu kind ranges"); /* l10n-ignore: build check */
#include "input_vk.h"
static unsigned shortcut_vk(const struct desktop *d,int code)
{ return ciuki_input_vk((unsigned)d->sh.cfg.keyboard,(unsigned)code); }
static unsigned shortcut_modifiers(const struct desktop *d,int code)
{
    return (d->sh.modifiers&DU_SHIFT ? 1u : 0u) |
        (d->sh.modifiers&DU_CTRL ? 2u : 0u) |
        (d->sh.modifiers&DU_ALT ? 4u : 0u) | (code>=0x100 ? 8u : 0u);
}
/* fx-gap61 w32r4: a Win32 RegisterHotKey key (client.c desk_win32_hotkey_key): a press or autorepeat with
 * exactly the registered modifiers (MOD_ALT 1, MOD_CONTROL 2, MOD_SHIFT 4, MOD_WIN 8) is the hot key; the
 * release reaches the program (Wine 10.0 server/queue.c queue_hotkey_message). */
int desk_win32_hotkey_key(struct desktop *,unsigned,unsigned,int);
static int win32_hotkey(struct desktop *d,int code,int value)
{
    if (!value) return 0;
    unsigned vk=shortcut_vk(d,code);
    unsigned mods=(d->sh.modifiers&DU_ALT ? 1u : 0u)|(d->sh.modifiers&DU_CTRL ? 2u : 0u)|
        (d->sh.modifiers&DU_SHIFT ? 4u : 0u)|(d->sh.logo_keys ? 8u : 0u);
    if (!vk || (code==0x153 && (mods&3u)==3u)) return 0; /* system Ctrl+Alt+Del */
    if (!desk_win32_hotkey_key(d,vk,mods,value==2)) return 0;
    if (mods&1u) d->sh.alt_used=1;
    d->sh.logo_down=0;
    return 1;
}
static int shortcut_hotkey(struct desktop *d,int code,int value)
{
    if (d->focus>=0 && d->clients[d->focus].internal==DESK_INTERNAL_SHORTCUT) return 0;
    unsigned vk=shortcut_vk(d,code), mods=shortcut_modifiers(d,code);
    if (code==0x153 && (mods&6u)==6u) return 0; /* system Ctrl+Alt+Del */
    if (!vk || !(mods&7u)) return 0;
    uint32_t key=vk|(mods<<8);
    /* fx-pif: a running MS-DOS program's PIF shortcut key brings its window
     * to the front (Windows 98 "Shortcut key"), restoring it if minimised. */
    for (int k=0;k<DESK_CLIENTS;k++) {
        struct desk_client *c=&d->clients[k];
        if (!c->window || !c->dosbox || !c->dos_policy || c->dos_hotkey!=key) continue;
        if (value==1) { d->sh.alt_used=1; if (c->minimized) desk_minimize(d,k); else desk_focus(d,k); }
        return 1;
    }
    for (unsigned k=0;k<d->v3_link_count;k++) if (d->v3_links[k].launch.hotkey==key) {
        if (value==1) {
            d->sh.alt_used=1;
            if (desk_link_launch(d,k)<0) desk_shortcut_properties(d,k,1);
        }
        return 1;
    }
    /* fx-pif: otherwise a stored DOS program profile with that key starts it. */
    for (unsigned k=0;k<d->dos_hotkey_count;k++) if (d->dos_hotkeys[k].hotkey==key) {
        if (value==1) {
            char name[24]; snprintf(name,sizeof(name),"--name=%s",d->dos_hotkeys[k].name);
            d->sh.alt_used=1;
            if (desk_task_launch_args(d,"dosbox",(const char *const[]){name,d->dos_hotkeys[k].command},2)<0)
                desk_shell_message(d,DESK_TR(N_("Shortcut key")),DESK_TR(N_("The MS-DOS program could not be started.")),1);
        }
        return 1;
    }
    return 0;
}
void desk_shortcut_properties(struct desktop *d,unsigned link,int repair)
{
    if (link>=d->v3_link_count) return;
    if (!repair && program_index(d,"files")>=0) {
        char argument[FM_PATH+16];
        snprintf(argument,sizeof(argument),"--properties=%s",d->v3_links[link].source);
        desk_menu_close(d); launch_named(d,"files",argument); return;
    }
    d->sh.shortcut_record=d->v3_links[link].launch;
    d->sh.shortcut_item=d->v3_links[link].source_item;
    if (!d->sh.shortcut_item.path[0]) (void)desk_folder_capture_path(d,d->v3_links[link].source,&d->sh.shortcut_item);
    /* An initial scan can precede the first published media snapshot. Bind
     * its previously unknown generation when the user accepts this source. */
    if (!d->sh.shortcut_item.generation && d->sh.shortcut_item.volume>='A' && d->sh.shortcut_item.volume<='Z')
        d->sh.shortcut_item.generation=d->sh.media.generation[d->sh.shortcut_item.volume-'A'];
    snprintf(d->sh.shortcut_source,sizeof(d->sh.shortcut_source),"%s",d->v3_links[link].source);
    snprintf(d->sh.shortcut_number,sizeof(d->sh.shortcut_number),"%d",d->sh.shortcut_record.icon_index);
    snprintf(d->sh.shortcut_status,sizeof(d->sh.shortcut_status),"%s",repair ?
        DESK_TR(N_("The target could not be started. Enter its new location, then Repair Target.")) : "");
    d->sh.shortcut_index=(int)link; d->sh.shortcut_field=0; d->sh.shortcut_repair=(unsigned)repair;
    d->sh.shortcut_picker=0;
    desk_menu_close(d);
    int i=desk_internal_open(d,DESK_INTERNAL_SHORTCUT);
    if (i>=0) {
        snprintf(d->clients[i].title,sizeof(d->clients[i].title),"%.48s Properties",d->sh.shortcut_record.label);
        damage(d,desk_outer(&d->clients[i])); damage(d,desk_taskbar(d));
    }
}
static char *shortcut_field(struct desktop *d,unsigned field,size_t *cap)
{
    switch (field) {
    case 0: *cap=sizeof(d->sh.shortcut_record.target); return d->sh.shortcut_record.target;
    case 1: *cap=sizeof(d->sh.shortcut_record.arguments); return d->sh.shortcut_record.arguments;
    case 2: *cap=sizeof(d->sh.shortcut_record.directory); return d->sh.shortcut_record.directory;
    case 5: *cap=sizeof(d->sh.shortcut_record.icon); return d->sh.shortcut_record.icon;
    case 6: *cap=sizeof(d->sh.shortcut_number); return d->sh.shortcut_number;
    default: *cap=0; return NULL;
    }
}
static struct desk_box shortcut_field_box(struct desk_box c,unsigned row)
{ return (struct desk_box){c.x+116,c.y+48+(int)row*32,c.w-130,24}; }
static struct desk_box shortcut_action_box(struct desk_box c,unsigned row)
{ return (struct desk_box){c.x+12+(int)row*172,c.y+282,164,26}; }
/* Keep the sheet's storage/commands, and delegate actual field editing to
 * the same native edit engine used by ordinary dialogs. */
static void shortcut_edit_event(struct du_ui *u,const struct du_event *e,void *context)
{
    struct desktop *d=context;
    if (e->type!=DU_EV_CHANGE || e->id<100 || e->id>107) return;
    unsigned field=(unsigned)e->id-100;
    size_t cap; char *text=field==7 ? d->sh.shortcut_icon_file : shortcut_field(d,field,&cap);
    if (field==7) cap=sizeof(d->sh.shortcut_icon_file);
    struct du_widget *w=du_get(u,e->id);
    if (text && w && strlen(w->text)<cap) memcpy(text,w->text,strlen(w->text)+1);
}
static struct du_ui *shortcut_edits(struct desktop *d,struct desk_box content)
{
    struct du_ui *u=d->sh.shortcut_editor;
    if (!u) {
        u=calloc(1,sizeof(*u)); if (!u) return NULL;
        du_init(u,d->pixels,d->width,d->height); u->event=shortcut_edit_event;u->user=d;
        d->sh.shortcut_editor=u;
        for (unsigned k=0;k<8;k++) {
            size_t cap; char *text=k==7 ? d->sh.shortcut_icon_file : shortcut_field(d,k,&cap);
            if (!text) continue;
            struct du_widget *w=du_add(u,DU_EDIT,100+(int)k,(struct du_rect){0},text);
            w->text_limit=k==7 ? sizeof(d->sh.shortcut_icon_file) : cap;
        }
    }
    u->canvas.pixels=d->pixels;u->canvas.width=d->width;u->canvas.height=d->height;
    u->input_layout=(unsigned)d->sh.cfg.keyboard;u->caps=d->text_caps;
    u->modifiers=d->sh.modifiers; u->keys[DU_KEY_RALT]=d->sh.alt_code==DU_KEY_RALT;
    u->keys[DU_KEY_LALT]=!!(d->sh.modifiers&DU_ALT) && !u->keys[DU_KEY_RALT];
    u->keys[DU_KEY_LCTRL]=!!(d->sh.modifiers&DU_CTRL);u->keys[DU_KEY_RCTRL]=0;
    u->keys[DU_KEY_LSHIFT]=!!(d->sh.modifiers&DU_SHIFT);u->keys[DU_KEY_RSHIFT]=0;
    for(unsigned k=0;k<u->count;k++) {
        struct du_widget *w=&u->widgets[k];unsigned field=(unsigned)w->id-100;
        size_t cap;char *text=field==7 ? d->sh.shortcut_icon_file : shortcut_field(d,field,&cap);
        w->box=field==7 ? (struct du_rect){content.x+12,content.y+48,content.w-24,24} : R(shortcut_field_box(content,field));
        w->hidden=d->sh.shortcut_picker ? field!=7 : field==7;
        if (strcmp(w->text,text)) {du_set_text(w,text); w->cursor=w->anchor=strlen(w->text);}
    }
    return u;
}
static void shortcut_edit_input(struct desktop *d,struct du_ui *u,struct ciuki_input_event event)
{
    event.monotonic_ns=d->now_ns;
    du_input(u,&event);
    if(u->focus>=0) {
        unsigned field=(unsigned)u->widgets[u->focus].id-100;
        if(field<7)d->sh.shortcut_field=field;
    }
}
static int shortcut_pointer(struct desktop *d,int button,int down)
{
    if (d->focus<0 || d->clients[d->focus].internal!=DESK_INTERNAL_SHORTCUT) return 0;
    struct desk_box content=desk_content(&d->clients[d->focus]);
    struct du_ui *u=shortcut_edits(d,content); if(!u)return 0;
    int hit=-1;
    for(unsigned k=0;k<u->count;k++)if(!u->widgets[k].hidden && du_contains(u->widgets[k].box,d->mouse_x,d->mouse_y))hit=(int)k;
    if(hit<0 && u->capture<0 && !u->popup)return 0;
    shortcut_edit_input(d,u,(struct ciuki_input_event){.type=CIUKI_INPUT_MOTION,.value=d->mouse_x,.value2=d->mouse_y});
    if(button)shortcut_edit_input(d,u,(struct ciuki_input_event){.type=CIUKI_INPUT_BUTTON,.code=button,.value=down});
    damage(d,desk_outer(&d->clients[d->focus]));return 1;
}
static void shortcut_hotkey_text(uint32_t key,char *out,size_t cap)
{
    if (!(key&255u)) { snprintf(out,cap,"%s",DESK_TR(N_("None"))); return; }
    du_hotkey_format(out,cap,key);   /* the same names as Files' hot key control */
}
/* A page holds eighteen group previews; file I/O and group enumeration use
 * libdeskui's existing worker. The sheet retains only paths and indices. */
#define SHORTCUT_ICON_PAGE 18u
static int shortcut_icon_count(struct desktop *d)
{
    if (!d->sh.shortcut_icon_loaded[0]) return 0;
    char key[DU_FILE_ICON_KEY];
    snprintf(key,sizeof(key),"%s|0",d->sh.shortcut_icon_loaded);
    return du_file_icon_groups(key);
}
static struct desk_box shortcut_icon_cell(struct desk_box c,unsigned cell)
{ return (struct desk_box){c.x+12+(int)(cell%6)*(c.w-24)/6,c.y+112+(int)(cell/6)*64,(c.w-24)/6,60}; }
static struct desk_box shortcut_icon_button(struct desk_box c,unsigned part)
{
    if (part==1) return (struct desk_box){c.x+c.w-92,c.y+78,80,26};
    if (part==3 || part==4) return (struct desk_box){c.x+12+(int)(part-3)*90,c.y+310,84,26};
    return button_box(c,part==5 ? 0 : 1,2);
}
static void shortcut_icon_load(struct desktop *d)
{
    d->sh.shortcut_icon_page=d->sh.shortcut_icon_selected=0;
    d->sh.shortcut_icon_loaded[0]=0;
    if (du_file_icon_native(d->sh.shortcut_icon_file,NULL,d->sh.shortcut_icon_loaded,sizeof(d->sh.shortcut_icon_loaded)))
        d->sh.shortcut_icon_loaded[0]=0;
    (void)shortcut_icon_count(d);
}
static void shortcut_icon_action(struct desktop *d,unsigned action)
{
    int count=shortcut_icon_count(d);
    if (action==1) shortcut_icon_load(d);
    else if (action==3 && d->sh.shortcut_icon_page) {
        d->sh.shortcut_icon_page--; d->sh.shortcut_icon_selected=d->sh.shortcut_icon_page*SHORTCUT_ICON_PAGE;
    } else if (action==4 && count>0 && (d->sh.shortcut_icon_page+1)*SHORTCUT_ICON_PAGE<(unsigned)count) {
        d->sh.shortcut_icon_page++; d->sh.shortcut_icon_selected=d->sh.shortcut_icon_page*SHORTCUT_ICON_PAGE;
    } else if (action==5 && count>0 && d->sh.shortcut_icon_selected<(unsigned)count) {
        /* Do not accept a damaged image that only has a valid directory. */
        char key[DU_FILE_ICON_KEY];
        snprintf(key,sizeof(key),"%s|%u",d->sh.shortcut_icon_loaded,d->sh.shortcut_icon_selected);
        if (!du_file_icon_flags(key,0,32,0)) return;
        snprintf(d->sh.shortcut_record.icon,sizeof(d->sh.shortcut_record.icon),"%s",d->sh.shortcut_icon_loaded);
        snprintf(d->sh.shortcut_number,sizeof(d->sh.shortcut_number),"%u",d->sh.shortcut_icon_selected);
        d->sh.shortcut_picker=0;
    } else if (action==6) d->sh.shortcut_picker=0;
}
static void shortcut_icon_paint(struct desktop *d,struct du_canvas *c,struct desk_box content)
{
    bold(c,content.x+12,content.y+14,DESK_TR(N_("Change Icon")),SH_INK);
    du_text(c,content.x+12,content.y+35,DESK_TR(N_("Look for icons in this file (.exe, .dll, .ico, .icl):")),SH_INK);
    struct desk_box edit={content.x+12,content.y+48,content.w-24,24};
    du_well(c,R(edit),SH_WINDOW);
    du_text_fit(c,edit.x+5,edit.y+5,edit.w-10,d->sh.shortcut_icon_file,SH_INK);
    if (!d->sh.shortcut_icon_focus) du_focus_ring(c,R(edit));
    int count=shortcut_icon_count(d); char text[96];
    if (count<0) snprintf(text,sizeof(text),"%s",DESK_TR(N_("Loading icons...")));
    else if (!count) snprintf(text,sizeof(text),"%s",DESK_TR(N_("No readable icons in this file.")));
    else snprintf(text,sizeof(text),DESK_TR(N_("%d icon(s), page %u of %u")),count,d->sh.shortcut_icon_page+1,((unsigned)count+17)/18);
    du_text(c,content.x+12,content.y+84,text,SH_INK);
    for (unsigned k=0;k<SHORTCUT_ICON_PAGE;k++) {
        unsigned n=d->sh.shortcut_icon_page*SHORTCUT_ICON_PAGE+k;
        if (count<=0 || n>=(unsigned)count) break;
        struct desk_box cell=shortcut_icon_cell(content,k); char key[DU_FILE_ICON_KEY],label[16];
        int selected=n==d->sh.shortcut_icon_selected;
        du_fill(c,R(cell),selected ? DU_SELECT : SH_WINDOW);
        snprintf(key,sizeof(key),"%s|%u",d->sh.shortcut_icon_loaded,n);
        const uint32_t *px=du_file_icon_flags(key,0,32,0);
        du_icon_blit(c,cell.x+(cell.w-32)/2,cell.y+3,px ? px : desk_shell_icon("application-x-executable",32),32,DU_ICON_NORMAL);
        snprintf(label,sizeof(label),"%u",n);
        du_text(c,cell.x+8,cell.y+40,label,selected ? DU_SELECT_INK : SH_INK);
        if (selected && d->sh.shortcut_icon_focus==2) du_focus_ring(c,R(cell));
    }
    const unsigned actions[]={1,3,4,5,6};
    const char *labels[]={N_("Load"),N_("Previous"),N_("Next"),"OK",N_("Cancel")};
    for (unsigned k=0;k<5;k++) push_button(c,shortcut_icon_button(content,actions[k]),DESK_TR(labels[k]),d->sh.shortcut_icon_focus==actions[k]);
}
static void shortcut_icon_key(struct desktop *d,int code)
{
    unsigned focus=d->sh.shortcut_icon_focus;
    int count=shortcut_icon_count(d);
    if (code==DU_KEY_ESC) shortcut_icon_action(d,6);
    else if (code==DU_KEY_TAB) d->sh.shortcut_icon_focus=(focus+(d->sh.modifiers&DU_SHIFT ? 6u : 1u))%7u;
    else if (code==DU_KEY_ENTER) shortcut_icon_action(d,focus==0 ? 1 : focus==2 ? 5 : focus);
    else if (focus==2 && count>0) {
        int n=(int)d->sh.shortcut_icon_selected;
        if (code==DU_KEY_LEFT) n--; else if (code==DU_KEY_RIGHT) n++;
        else if (code==DU_KEY_UP) n-=6; else if (code==DU_KEY_DOWN) n+=6;
        else if (code==DU_KEY_HOME) n=0; else if (code==DU_KEY_END) n=count-1;
        if (n<0) n=0;
        if (n>=count) n=count-1;
        d->sh.shortcut_icon_selected=(unsigned)n; d->sh.shortcut_icon_page=(unsigned)n/SHORTCUT_ICON_PAGE;
    } else if (focus && code==DU_KEY_SPACE) shortcut_icon_action(d,focus);
    else if (!focus) {
        char *text=d->sh.shortcut_icon_file; size_t n=strlen(text);
        if ((d->sh.modifiers&DU_CTRL) && code==0x1e) text[0]=0;
        else if (code==DU_KEY_BACKSPACE && n) { do { n--; } while (n && ((unsigned char)text[n]&0xc0u)==0x80u); text[n]=0; }
        else if (!(d->sh.modifiers&(DU_CTRL|DU_ALT))) {
            unsigned ch=ciuki_keymap_char(d->sh.cfg.keyboard,(unsigned)code,d->sh.modifiers&DU_SHIFT ? CIUKI_KEYMAP_SHIFT : 0);
            char encoded[5]; size_t bytes=ciuki_utf8_encode(ch,encoded);
            if (ch>=32 && ch!=127 && bytes && n+bytes<sizeof(d->sh.shortcut_icon_file)) { memcpy(text+n,encoded,bytes); text[n+bytes]=0; }
        }
    }
}
static void shortcut_paint(struct desktop *d,int index,struct du_canvas *c,struct desk_box content)
{
    struct du_ui *u=shortcut_edits(d,content);
    if (d->sh.shortcut_picker) {
        shortcut_icon_paint(d,c,content);
        if(u) {du_draw_edit(c,du_get(u,107),!d->sh.shortcut_icon_focus);u->canvas=*c;du_draw_menus(u);}
        return;
    }
    static const char *const labels[]={N_("Target:"),N_("Arguments:"),N_("Start in:"),N_("Shortcut key:"),N_("Run:"),N_("Icon path:"),N_("Icon index:")};
    const uint32_t *icon=d->v3_link_icon ? d->v3_link_icon(d,d->sh.shortcut_source,32) : NULL;
    du_icon_blit(c,content.x+12,content.y+8,icon ? icon : desk_shell_icon("application-x-executable",32),32,DU_ICON_NORMAL);
    bold(c,content.x+56,content.y+14,d->sh.shortcut_record.label,SH_INK);
    for (unsigned k=0;k<7;k++) {
        struct desk_box b=shortcut_field_box(content,k);
        du_text(c,content.x+12,b.y+5,DESK_TR(labels[k]),SH_INK);
        du_well(c,R(b),SH_WINDOW);
        if (d->focus==index && d->sh.shortcut_field==k) du_focus_ring(c,R(b));
        if (u && k!=3 && k!=4) {
            du_draw_edit(c,du_get(u,100+(int)k),d->focus==index && d->sh.shortcut_field==k);
            continue;
        }
        char hotkey[64]; size_t cap;
        const char *text=shortcut_field(d,k,&cap);
        if (k==3) { shortcut_hotkey_text(d->sh.shortcut_record.hotkey,hotkey,sizeof(hotkey)); text=hotkey; }
        if (k==4) text=d->sh.shortcut_record.show==3 ? DESK_TR(N_("Maximized")) : d->sh.shortcut_record.show==7 ? DESK_TR(N_("Minimized")) : DESK_TR(N_("Normal window"));
        struct du_canvas fc=*c; fc.clip=du_intersection(c->clip,(struct du_rect){b.x+3,b.y+3,b.w-6,b.h-6});
        while (*text && du_text_width(text)>b.w-12) text++;
        du_text(&fc,b.x+5,b.y+5,text,SH_INK);
    }
    push_button(c,shortcut_action_box(content,0),DESK_TR(N_("Find Target")),d->sh.shortcut_field==7);
    push_button(c,shortcut_action_box(content,1),DESK_TR(N_("Change Icon")),d->sh.shortcut_field==8);
    push_button(c,shortcut_action_box(content,2),DESK_TR(N_("Repair Target")),d->sh.shortcut_field==9);
    du_text_wrap(c,(struct du_rect){content.x+12,content.y+316,content.w-24,28},d->sh.shortcut_status,SH_INK);
    push_button(c,button_box(content,0,3),DESK_TR("OK"),d->sh.shortcut_field==10);
    push_button(c,button_box(content,1,3),DESK_TR("Cancel"),d->sh.shortcut_field==11);
    push_button(c,button_box(content,2,3),DESK_TR(N_("Apply")),d->sh.shortcut_field==12);
    if(u) {u->canvas=*c;du_draw_menus(u);}
}
static int shortcut_save(struct desktop *d,int index,int close)
{
    char *end=NULL; errno=0; long n=strtol(d->sh.shortcut_number,&end,10);
    if (errno==ERANGE || !d->sh.shortcut_number[0] || *end || n<(-2147483647L-1L) || n>2147483647L || !desk_launch_valid(&d->sh.shortcut_record)) {
        snprintf(d->sh.shortcut_status,sizeof(d->sh.shortcut_status),"%s",DESK_TR(N_("Enter a valid absolute target and signed icon index.")));
        damage(d,desk_outer(&d->clients[index])); return 0;
    }
    d->sh.shortcut_record.icon_index=(int32_t)n;
    int error=d->v3_link_save ? d->v3_link_save(d,&d->sh.shortcut_item,&d->sh.shortcut_record) : -EOPNOTSUPP;
    snprintf(d->sh.shortcut_status,sizeof(d->sh.shortcut_status),"%s",error ?
        DESK_TR(N_("The shortcut could not be saved. Try again after the current operation.")) : DESK_TR(N_("Changes queued for saving.")));
    if (!error && close) desk_request_close(d,index);
    else damage(d,desk_outer(&d->clients[index]));
    return !error;
}
static void shortcut_action(struct desktop *d,int index,unsigned action)
{
    if (action==7) {
        char path[FM_PATH],argument[FM_PATH+10];
        if (fm_posix_path(path,d->sh.shortcut_record.target) || path[0]!='/') {
            snprintf(d->sh.shortcut_status,sizeof(d->sh.shortcut_status),"%s",DESK_TR(N_("Enter an absolute file or folder target.")));
            damage(d,desk_outer(&d->clients[index])); return;
        }
        snprintf(argument,sizeof(argument),"--select=%s",path);
        launch_named(d,"files",argument);
    } else if (action==8) {
        d->sh.shortcut_picker=1; d->sh.shortcut_icon_focus=0;
        snprintf(d->sh.shortcut_icon_file,sizeof(d->sh.shortcut_icon_file),"%s",d->sh.shortcut_record.icon[0] ? d->sh.shortcut_record.icon : d->sh.shortcut_record.target);
        shortcut_icon_load(d);
    } else if (action==9 || action==12) (void)shortcut_save(d,index,0);
    else if (action==10) (void)shortcut_save(d,index,1);
    else if (action==11) desk_request_close(d,index);
    damage(d,desk_outer(&d->clients[index]));
}
static int shortcut_click(struct desktop *d,int index,int32_t x,int32_t y)
{
    struct desk_box content=desk_content(&d->clients[index]);
    if (d->sh.shortcut_picker) {
        struct desk_box edit={content.x+12,content.y+48,content.w-24,24};
        if (desk_contains(edit,x,y)) d->sh.shortcut_icon_focus=0;
        int count=shortcut_icon_count(d);
        for (unsigned k=0;k<SHORTCUT_ICON_PAGE;k++) if (desk_contains(shortcut_icon_cell(content,k),x,y) &&
            count>0 && d->sh.shortcut_icon_page*SHORTCUT_ICON_PAGE+k<(unsigned)count) {
            d->sh.shortcut_icon_selected=d->sh.shortcut_icon_page*SHORTCUT_ICON_PAGE+k; d->sh.shortcut_icon_focus=2;
        }
        const unsigned actions[]={1,3,4,5,6};
        for (unsigned k=0;k<5;k++) if (desk_contains(shortcut_icon_button(content,actions[k]),x,y)) {
            d->sh.shortcut_icon_focus=actions[k]; shortcut_icon_action(d,actions[k]);
        }
        damage(d,desk_outer(&d->clients[index])); return 1;
    }
    for (unsigned k=0;k<7;k++) if (desk_contains(shortcut_field_box(content,k),x,y)) {
        d->sh.shortcut_field=k;
        if (k==4) d->sh.shortcut_record.show=d->sh.shortcut_record.show==1 ? 7 : d->sh.shortcut_record.show==7 ? 3 : 1;
        damage(d,desk_outer(&d->clients[index])); return 1;
    }
    for (unsigned k=0;k<3;k++) {
        if (desk_contains(shortcut_action_box(content,k),x,y)) { d->sh.shortcut_field=k+7; shortcut_action(d,index,k+7); return 1; }
        if (desk_contains(button_box(content,(int)k,3),x,y)) { d->sh.shortcut_field=k+10; shortcut_action(d,index,k+10); return 1; }
    }
    return 1;
}
static int shortcut_key(struct desktop *d,int index,int code,int value)
{
    struct du_ui *u=shortcut_edits(d,desk_content(&d->clients[index]));
    unsigned edit=d->sh.shortcut_picker ? 7 : d->sh.shortcut_field;
    if(u && (u->popup || (du_get(u,100+(int)edit) && (!d->sh.shortcut_picker || !d->sh.shortcut_icon_focus) && code!=DU_KEY_TAB && code!=DU_KEY_ESC && code!=DU_KEY_ENTER))) {
        du_focus(u,100+(int)edit);
        struct ciuki_input_event event={.type=CIUKI_INPUT_KEY,.code=code,.value=value};
        if(d->sh.text_insert)event=(struct ciuki_input_event){.type=CIUKI_INPUT_TEXT,.source=2,.code=(int)d->sh.text_insert};
        shortcut_edit_input(d,u,event);damage(d,desk_outer(&d->clients[index]));return 1;
    }
    if (!value) return 1;
    if (d->sh.shortcut_picker) { shortcut_icon_key(d,code); damage(d,desk_outer(&d->clients[index])); return 1; }
    unsigned field=d->sh.shortcut_field;
    if (code==DU_KEY_ESC) desk_request_close(d,index);
    else if (code==DU_KEY_TAB) d->sh.shortcut_field=(field+(d->sh.modifiers&DU_SHIFT ? 12u : 1u))%13u;
    else if (code==DU_KEY_ENTER) shortcut_action(d,index,field>=7 ? field : 10u);
    else if (field==3) {
        unsigned vk=shortcut_vk(d,code);
        if (code==DU_KEY_BACKSPACE || code==DU_KEY_DELETE) d->sh.shortcut_record.hotkey=0;
        else if (vk && vk!=0x10 && vk!=0x11 && vk!=0x12) {   /* a modifier alone is not a chord */
            unsigned mods=shortcut_modifiers(d,code); if (!(mods&6u)) mods|=6u;
            d->sh.shortcut_record.hotkey=vk|(mods<<8);
        }
    } else if (field==4 && (code==DU_KEY_SPACE || code==DU_KEY_LEFT || code==DU_KEY_RIGHT || code==DU_KEY_UP || code==DU_KEY_DOWN))
        d->sh.shortcut_record.show=d->sh.shortcut_record.show==1 ? 7 : d->sh.shortcut_record.show==7 ? 3 : 1;
    else if (field>=7 && code==DU_KEY_SPACE) shortcut_action(d,index,field);
    damage(d,desk_outer(&d->clients[index])); return 1;
}
/* Dynamic submenu identity: a representative link plus the full component
 * depth, rather than the visible (possibly duplicate/truncated) folder name. */
static const char *shortcut_programs_path(const struct desktop *d,const struct desk_link_entry *e)
{
    const char *roots[]={d->sh.profile.programs,profile_common_folder(36)};
    for (unsigned k=0;k<2;k++) {
        size_t n=strlen(roots[k]);
        if (n && !strncmp(e->source,roots[k],n) && e->source[n]=='/') return e->source+n+1;
    }
    return NULL;
}
static const char *shortcut_component(const char *path,unsigned depth)
{
    while (depth-- && path) { path=strchr(path,'/'); if (path) path++; }
    return path;
}
static int shortcut_menu_compare(const struct sh_item *a,const struct sh_item *b)
{
    int folder_a=a->action==SH_ACT_SUBMENU,folder_b=b->action==SH_ACT_SUBMENU;
    if (folder_a!=folder_b) return folder_b-folder_a;
    const unsigned char *x=(const unsigned char *)a->label,*y=(const unsigned char *)b->label;
    while (*x && *y) {
        unsigned xx=*x>='A' && *x<='Z' ? *x+32u : *x;
        unsigned yy=*y>='A' && *y<='Z' ? *y+32u : *y;
        if (xx!=yy) return xx<yy ? -1 : 1;
        x++; y++;
    }
    return (*x!=0)-(*y!=0);
}
/* A Start menu entry already shown by the built-in catalogue (items before `first`):
 * the same label, or the same target. Windows 98 shows one entry per program. */
static int shortcut_target_same(const char *a,const char *b)
{
    char x[FM_PATH],y[FM_PATH];
    if (!a || !b || fm_posix_path(x,a) || fm_posix_path(y,b)) return 0;
    return !strcasecmp(x,y);
}
/* fx-areafix2: an installed Programs shortcut (not a desktop one) starts this program with no arguments. */
static int shortcut_lists_program(const struct desktop *d,const char *path)
{
    for (unsigned k=0;k<d->v3_link_count;k++) {
        const struct desk_link_entry *e=&d->v3_links[k];
        if (!e->desktop && !e->launch.arguments[0] && shortcut_target_same(path,e->launch.target)) return 1;
    }
    return 0;
}
static int shortcut_builtin_item(const struct desktop *d,const struct sh_menu *m,unsigned first,
                                 const struct desk_launch_record *r,const char *label,int folder)
{
    for (unsigned j=0;j<first && j<(unsigned)m->count;j++) {
        const struct sh_item *it=&m->items[j];
        if (it->action==SH_ACT_NONE || !it->label[0]) continue;
        if (!strcasecmp(it->label,label)) return 1;
        if (folder || !r) continue;
        if (it->action==SH_ACT_LAUNCH && it->arg>=0 && (unsigned)it->arg<d->program_count &&
            shortcut_target_same(d->programs[it->arg].path,r->target)) return 1;
        if (it->action==SH_ACT_WIN32_PROGRAM && it->arg>=0 && (size_t)it->arg<sizeof(programs)/sizeof(programs[0]) &&
            programs[it->arg].target && shortcut_target_same(programs[it->arg].target,r->target)) return 1;
        if (it->action==SH_ACT_GAME && it->arg>=0 && (unsigned)it->arg<DESK_GAME_COUNT &&
            shortcut_target_same("/Programs/dosbox",r->target) && strstr(r->arguments,desk_games[it->arg].command)) return 1;
    }
    return 0;
}
/* fx-itnames r2: the Games edition build writes "<title> (Games edition)" into each shortcut label (a fixed,
 * English byte string in the shortcut file). The title stays as written; the suffix is translated when the menu is built
 * ("(edizione Giochi)"). English output is the stored label, byte for byte. */
static const char *shortcut_menu_label(const char *label,char *buf,size_t size)
{
    static const char suffix[]=" (Games edition)"; /* l10n-ignore: stored shortcut-label bytes, matched not shown */
    size_t n=label ? strlen(label) : 0, s=sizeof(suffix)-1;
    if (n<=s || strcmp(label+n-s,suffix)) return label;
    snprintf(buf,size,"%.*s %s",(int)(n-s),label,DESK_TR(N_("(Games edition)")));
    return buf;
}
static void shortcut_programs_menu(struct desktop *d,struct sh_menu *m,int kind)
{
    const char *parent=NULL; unsigned depth=0, prefix=0;
    if (kind>=SH_LINK_MENU_BASE) {
        unsigned encoded=(unsigned)(kind-SH_LINK_MENU_BASE), index=encoded/SH_LINK_MENU_DEPTH;
        depth=encoded%SH_LINK_MENU_DEPTH;
        if (index>=d->v3_link_count || !depth) return;
        parent=shortcut_programs_path(d,&d->v3_links[index]);
        const char *at=parent ? shortcut_component(parent,depth) : NULL;
        if (!at) return;
        prefix=(unsigned)(at-parent);
    } else if (kind==SH_MENU_ACCESSORIES) parent="Accessories/"; /* l10n-ignore: folder path */
    else if (kind==SH_MENU_COMMUNICATIONS) parent="Accessories/Communications/"; /* l10n-ignore: folder path */
    else if (kind==SH_MENU_SYSTEM_TOOLS) parent="System Tools/"; /* l10n-ignore: folder path */
    else if (kind==SH_MENU_GAMES) parent="Games/"; /* l10n-ignore: folder path */
    else if (kind==SH_MENU_CLASSIC_GAMES) parent="Games/Classic Games/"; /* l10n-ignore: folder path */
    else if (kind==SH_MENU_DEVELOPER) parent="Developer/"; /* l10n-ignore: folder path */
    else if (kind!=SH_MENU_PROGRAMS) return;
    if (parent && !prefix) { prefix=(unsigned)strlen(parent); depth=1; }
    unsigned first=(unsigned)m->count;
    for (unsigned k=0;k<d->v3_link_count;k++) {
        const struct desk_link_entry *e=&d->v3_links[k];
        if (e->desktop) continue;
        char shown[96];
        const char *link_label=shortcut_menu_label(e->launch.label,shown,sizeof(shown));
        const char *path=shortcut_programs_path(d,e), *child=path;
        if (parent) { if (!path || strncmp(path,parent,prefix)) continue; child=path+prefix; }
        if (!child) {
            if (!parent && !shortcut_builtin_item(d,m,first,&e->launch,link_label,0))
                item(m,link_label,"application-x-executable",SH_ACT_WIN32_LINK,(int)k,0);
            continue;
        }
        const char *slash=strchr(child,'/');
        if (!slash) {
            if (!shortcut_builtin_item(d,m,first,&e->launch,link_label,0))
                item(m,link_label,"application-x-executable",SH_ACT_WIN32_LINK,(int)k,0);
            continue;
        }
        size_t length=(size_t)(slash-child); if (!length || depth+1>=SH_LINK_MENU_DEPTH) continue;
        int duplicate=0;
        for (unsigned j=0;j<(unsigned)m->count;j++) if (m->items[j].action==SH_ACT_SUBMENU) {
            if (m->items[j].arg<SH_LINK_MENU_BASE) {
                if (strlen(m->items[j].label)==length && !strncmp(m->items[j].label,child,length)) duplicate=1;
                continue;
            }
            unsigned id=(unsigned)(m->items[j].arg-SH_LINK_MENU_BASE)/SH_LINK_MENU_DEPTH;
            if (id<d->v3_link_count) {
                const char *old=shortcut_programs_path(d,&d->v3_links[id]);
                old=old ? shortcut_component(old,depth) : NULL;
                if (old && !strncmp(old,child,length) && old[length]=='/') duplicate=1;
            }
        }
        if (!duplicate) {
            char label[44]; size_t n=length<sizeof(label)-1 ? length : sizeof(label)-1;
            memcpy(label,child,n);label[n]=0;
            /* A folder named like a built-in group (Games, Accessories, System Tools, Developer) merges into it:
             * that group's own menu lists the folder's shortcuts. */
            if (shortcut_builtin_item(d,m,first,NULL,label,1)) continue;
            item(m,label,"folder",SH_ACT_SUBMENU,SH_LINK_MENU_BASE+(int)k*SH_LINK_MENU_DEPTH+(int)depth+1,0);
        }
    }
    /* Windows 98 initially orders program groups alphabetically; keep the
     * native catalogue intact and sort the installed portion by folder/name. */
    for (unsigned k=first+1;k<(unsigned)m->count;k++) {
        struct sh_item saved=m->items[k]; unsigned j=k;
        while (j>first && shortcut_menu_compare(&saved,&m->items[j-1])<0) { m->items[j]=m->items[j-1];j--; }
        m->items[j]=saved;
    }
    if (kind>=SH_LINK_MENU_BASE && m->count==(int)first) item(m,DESK_TR("(Empty)"),NULL,SH_ACT_NONE,0,SH_ITEM_DISABLED);
}
#endif
