/* SPDX-License-Identifier: MIT */
#include "help.h"
#include "l10n.h"
#include "../desktop/help_request.h"
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
/* fx-bc-acc1 HP-5: a keyword request (HELP_KEY, HELP_PARTIALKEY, HELP_MULTIKEY, HH_KEYWORD_LOOKUP,
 * HH_ALINK_LOOKUP). One topic opens; none or several leave the page and show the Index with the keyword
 * (WinHelpA: "If there is more than one match, displays the Index"; HELP_PARTIALKEY "" shows the Index). */
static int keyword_request(struct hf_document *d,const struct desk_help_request *r,unsigned *topics)
{
    const char *names=r->query; char table='K'; int prefix=0;
    if (d->format==1 && r->command==DESK_WH_MULTIKEY) { if (!names[0]) return -EINVAL; table=names[0]; names++; }
    else if (d->format==1) prefix=r->command==DESK_WH_PARTIALKEY;
    else if (r->command==DESK_HH_ALINK_LOOKUP) table='A';
    return hf_table_keyword(d,table,names,prefix,topics);
}
static int keyword_command(const struct desk_help_request *r)
{
    return r->format==1 ? r->command==DESK_WH_KEY || r->command==DESK_WH_PARTIALKEY || r->command==DESK_WH_MULTIKEY :
        r->command==DESK_HH_KEYWORD_LOOKUP || r->command==DESK_HH_ALINK_LOOKUP;
}
/* Commands that select no topic of an open document: Help Topics, HELP_FORCEFILE on the file already shown,
 * HELP_SETWINPOS, and a keyword without a single topic. */
static int request_stays(struct hf_document *d,const struct desk_help_request *r)
{
    if (r->format!=d->format) return 0;
    if (keyword_command(r)) { unsigned topics; return keyword_request(d,r,&topics)<0 || topics!=1; }
    return r->format==1 && (r->command==DESK_WH_FINDER || r->command==DESK_WH_FORCEFILE || r->command==DESK_WH_SETWINPOS);
}
static int select_request(struct hf_document *d,const struct desk_help_request *r)
{
    if (!r) return (int)d->home;
    if (r->format!=d->format) return -EINVAL;
    if (keyword_command(r)) {
        if (d->format==1 && r->command==DESK_WH_MULTIKEY && !r->query[0]) return -EINVAL;
        unsigned topics; int page=keyword_request(d,r,&topics);
        return page>=0 && topics==1 ? page : (int)d->home;   /* the Index follows (help_request_ui) */
    }
    if (d->format==1) {
        switch (r->command) {
        case DESK_WH_CONTEXT: case DESK_WH_CONTEXTPOPUP: return hf_context(d,r->context);
        case DESK_WH_COMMAND: return hf_macro(d,r->query,d->home);
        /* HELP_CONTENTS/HELP_INDEX: the |SYSTEM contents topic; dwData is ignored. */
        case DESK_WH_CONTENTS: case DESK_WH_FINDER: case DESK_WH_HELPONHELP: case DESK_WH_FORCEFILE: case DESK_WH_SETWINPOS:
            return (int)d->home;
        default: return -ENOSYS;
        }
    }
    switch (r->command) {
    case DESK_HH_DISPLAY_TOPIC: return r->query[0] ? hf_find(d,r->query) : (int)d->home;
    case DESK_HH_DISPLAY_TOC: case DESK_HH_DISPLAY_INDEX: case DESK_HH_DISPLAY_SEARCH: return (int)d->home;
    case DESK_HH_HELP_CONTEXT: return hf_context(d,r->context);
    default: return -ENOSYS;
    }
}
static int request_fragment(struct hf_document *d,unsigned page,const struct desk_help_request *r)
{
    if (!r || r->format!=2 || r->command!=0) return 0;
    const char *fragment=strchr(r->query,'#'); if (!fragment || !fragment[1]) return 0;
    int e=hf_page_load(d,page); if (e) return e;
    struct hf_page *p=&d->pages[page];
    for (unsigned i=0;i<p->anchor_count;i++) if (!strcmp(p->anchors[i].name,fragment+1)) return 0;
    return -ENOENT;
}
/* hf_macro validates the complete string first. Here only the final call's
 * display mode matters; quoted semicolons/parentheses are not separators. */
static int popup_macro(const char *s)
{
    int popup=0;
    const char *names[]={"PopupId","PI","PopupContext","PC","PopupHash","PH"};
    while (*s) {
        while (*s==' ' || *s==';' || *s==':') s++;
        if (!*s) break;
        size_t n=strcspn(s,"("); if (!s[n]) return 0;
        size_t word=n; while (word && s[word-1]==' ') word--;
        popup=0;
        for (unsigned i=0;i<sizeof(names)/sizeof(*names);i++) if (strlen(names[i])==word && !strncasecmp(s,names[i],word)) popup=1;
        s+=n+1; char quote=0;
        while (*s) {
            char c=*s++;
            if (quote) { if (c=='\\' && (*s=='"' || *s=='\\')) s++; else if (c==quote) quote=0; }
            else if (c=='"' || c=='\'' || c=='`') quote=c=='`' ? '\'' : c;
            else if (c==')') break;
        }
    }
    return popup;
}
static int popup_request(const char *argument)
{
    struct desk_help_request r;
    return desk_help_decode(argument,&r) && r.format==1 &&
        (r.command==8 || (r.command==0x102 && popup_macro(r.query)));
}
/* HELP_SETPOPUP_POS's packed signed screen coordinates travel with the popup
 * request, so simultaneous callers never share mutable viewer position state. */
static void popup_position(struct help_app *a,const char *argument)
{
    struct desk_help_request r; a->popup_position_set=0;
    if (!desk_help_decode(argument,&r) || r.format!=1 || r.command!=DESK_WH_CONTEXTPOPUP ||
        r.query[0]!='@' || strlen(r.query)!=9) return;
    uint32_t packed=0;
    for (unsigned i=1;i<9;i++) {
        unsigned c=(unsigned char)r.query[i];
        unsigned n=c>='0' && c<='9' ? c-'0' : c>='A' && c<='F' ? c-'A'+10 : 16;
        if (n==16) return; packed=(packed<<4)|n;
    }
    a->popup_x=(int16_t)(packed&65535); a->popup_y=(int16_t)(packed>>16); a->popup_position_set=1;
}
int help_accept_document(struct help_app *a,struct hf_document *d,unsigned page,const char *path,const char *argument)
{
    int popup=popup_request(argument);
    if (popup) popup_position(a,argument);
    int e=popup ? help_popup(a,d,page,1) : help_document_adopt(a,d,page,path);
    if (!e && !popup) { int restoring=a->restoring; a->restoring=1; help_request_ui(a,argument); a->restoring=restoring; }
    return e;
}
int help_prepare_document(const char *argument,struct hf_document **out,unsigned *page,char path[161])
{
    *out=NULL;
    struct desk_help_request request,*r=NULL;
    if (desk_help_decode(argument,&request)) { r=&request; argument=request.path; }
    size_t n=strlen(argument); if (!n || n>160) return -EINVAL;
    memcpy(path,argument,n+1);
    int e=hf_open_file(out,path); if (e) return e;
    int selected=select_request(*out,r);
    if (selected>=0) e=hf_page_images(*out,(unsigned)selected); else e=selected;
    if (!e) e=request_fragment(*out,(unsigned)selected,r);
    if (e) { hf_close(*out); *out=NULL; return e; }
    *page=(unsigned)selected; return 0;
}
int help_request_current(struct help_app *a,const char *argument)
{
    struct desk_help_request r;
    if (!a->document || !desk_help_decode(argument,&r) || strcmp(a->path,r.path)) return -EAGAIN;
    if (r.format==1 && r.command==0x102) {
        char macro[168]; snprintf(macro,sizeof(macro),"macro:%s",r.query); return help_follow(a,macro);
    }
    if (request_stays(a->document,&r)) { help_request_ui(a,argument); return 0; }
    int selected=select_request(a->document,&r); if (selected<0) return selected;
    int fragment_error=request_fragment(a->document,(unsigned)selected,&r); if (fragment_error) return fragment_error;
    if (popup_request(argument)) { popup_position(a,argument); return help_popup(a,a->document,(unsigned)selected,0); }
    int e=help_document_show(a,(unsigned)selected); if (!e) help_request_ui(a,argument); return e;
}
static void index_show(struct help_app *a,const char *keyword)
{
    help_tab(a,1);
    char first[128]; size_t n=strcspn(keyword,";"); if (n>=sizeof(first)) n=sizeof(first)-1;
    memcpy(first,keyword,n); first[n]=0;
    du_set_text(du_get(a->ui,H_INDEX_EDIT),first);
    struct du_event e={.type=DU_EV_CHANGE,.id=H_INDEX_EDIT}; help_event(a->ui,&e,a);
    du_invalidate_widget(a->ui,H_INDEX_EDIT);
}
void help_request_ui(struct help_app *a,const char *argument)
{
    struct desk_help_request r;
    if (!desk_help_decode(argument,&r)) return;
    if (a->document && r.format==a->document->format && keyword_command(&r)) {
        /* None or several topics: the Index tab with the keyword typed (fx-bc-acc1 HP-5). */
        unsigned topics; int page=keyword_request(a->document,&r,&topics);
        if (page<0 || topics!=1) index_show(a,r.format==1 && r.command==DESK_WH_MULTIKEY && r.query[0] ? r.query+1 : r.query);
        return;
    }
    if (r.format==1) {
        if (r.command==DESK_WH_FINDER) help_tab(a,0);   /* HELP_FINDER: the Help Topics (Contents) tab */
        return;
    }
    if (r.command>=DESK_HH_DISPLAY_TOC && r.command<=DESK_HH_DISPLAY_SEARCH) {
        help_tab(a,(int)r.command-1);
        if (r.command==DESK_HH_DISPLAY_INDEX && r.query[0]) index_show(a,r.query);
    } else if (r.command==DESK_HH_DISPLAY_TOPIC && r.query[0]) {
        const char *fragment=strchr(r.query,'#'); if (fragment) (void)help_follow(a,fragment);
    }
}
static void link_add(struct help_app *a,const char *label,const char *target)
{
    if (a->link_count==HF_LINKS) return;
    unsigned i=a->link_count++;
    snprintf(a->link_labels[i],sizeof(a->link_labels[i]),"%s",label);
    snprintf(a->link_targets[i],sizeof(a->link_targets[i]),"%s",target);
    a->link_rows[i]=(struct du_item){.text={a->link_labels[i]}};
}
void help_links(struct help_app *a)
{
    a->link_count=0;
    if (a->topic==-2 && a->document) {
        struct hf_page *p=&a->document->pages[a->external_page];
        char target[32];
        if (a->external_offset) { snprintf(target,sizeof(target),"part:%u",(unsigned)(a->external_offset>HF_TEXT_LIMIT ? a->external_offset-HF_TEXT_LIMIT : 0)); link_add(a,_("Previous part of this topic"),target); }
        if (p->length-a->external_offset>HF_TEXT_LIMIT) { snprintf(target,sizeof(target),"part:%u",(unsigned)(a->external_offset+HF_TEXT_LIMIT)); link_add(a,_("Next part of this topic"),target); }
        if (a->document->format==1) {
            if (p->browse_prev!=UINT32_MAX) link_add(a,_("Previous topic in sequence"),"macro:Prev()");
            if (p->browse_next!=UINT32_MAX) link_add(a,_("Next topic in sequence"),"macro:Next()");
        }
        for (unsigned i=0;i<p->link_count;i++) {
            struct hf_link *l=&p->links[i]; char label[160];
            size_t n=l->end>=l->start && l->end<=p->length ? l->end-l->start : 0;
            if (n>sizeof(label)-1) n=sizeof(label)-1;
            if (n) { memcpy(label,p->text+l->start,n); label[n]=0; for (size_t k=0;k<n;k++) if ((unsigned char)label[k]<32) label[k]=' '; }
            else snprintf(label,sizeof(label),_("Related topic %u"),i+1);
            link_add(a,label,l->target);
        }
    } else if (a->topic>=0) {
        const struct help_topic *t=&help_topics[a->topic];
        for (unsigned i=0;i<HELP_WIZARDS_MAX;i++) {
            const char *id=help_wizard_topic(i); if (!id) break;
            if (!strcmp(t->id,id) || !strcmp(t->id,"troubleshooting")) {
                char target[32],label[160]; snprintf(target,sizeof(target),"wizard:%u",i);
                int topic=help_topic_find(id); if (topic<0) continue;
                snprintf(label,sizeof(label),_("Troubleshooter: %s"),help_title((unsigned)topic)); link_add(a,label,target);
            }
        }
        for (unsigned i=0;i<help_topic_count;i++) {
            const struct help_topic *other=&help_topics[i];
            if ((int)i==a->topic || !other->book || !t->book || strcmp(other->book,t->book)) continue;
            char target[64]; snprintf(target,sizeof(target),"topic:%s",other->id); link_add(a,help_title(i),target);
        }
        link_add(a,_("Help contents"),"topic:welcome");
        link_add(a,_("Troubleshooting"),"topic:troubleshooting");
    }
    struct du_widget *w=du_get(a->ui,H_LINKS);
    w->items=a->link_rows; w->count=a->link_count; w->active=w->scroll=0;
    du_invalidate_widget(a->ui,H_LINKS);
}
static int external_path(const struct help_app *a,const char *file,char path[256])
{
    size_t at=0;
    if (file[0] && file[1]==':') {
        unsigned drive=(unsigned char)file[0]; if (drive>='a' && drive<='z') drive-=32;
        if (drive<'A' || drive>'Z' || (file[2]!='/' && file[2]!='\\')) return -EINVAL;
        if (drive!='C') { memcpy(path,"/mnt/",5); path[5]=(char)drive; at=6; } file+=2;
    } else if (*file!='/' && *file!='\\') {
        const char *slash=strrchr(a->path,'/');
        if (slash) { at=(size_t)(slash-a->path)+1; if (at>=256) return -EFBIG; memcpy(path,a->path,at); }
    }
    for (;*file;file++) { if (at+1>=256) return -EFBIG; path[at++]=*file=='\\' ? '/' : *file; }
    path[at]=0; return 0;
}
int help_follow(struct help_app *a,const char *target)
{
    /* Targets live in the widget rows, which navigation rebuilds. */
    char copy[256]; if (!target || strlen(target)>=sizeof(copy)) return -EINVAL;
    snprintf(copy,sizeof(copy),"%s",target); target=copy;
    if (!strncmp(target,"topic:",6)) { int t=help_topic_find(target+6); if (t<0) return -ENOENT; help_show_topic(a,t); return 0; }
    if (!strncmp(target,"wizard:",7)) { char *end; unsigned long k=strtoul(target+7,&end,10); if (*end || k>=HELP_WIZARDS_MAX || !help_wizard_topic((unsigned)k)) return -EINVAL; help_wizard_begin(a,(int)k); return 0; }
    if (!a->document || a->topic!=-2) return -ENOENT;
    if (!strncmp(target,"part:",5)) { char *end; unsigned long offset=strtoul(target+5,&end,10); if (*end || offset>HF_PAGE_LIMIT) return -EINVAL; return help_document_part(a,a->external_page,(size_t)offset); }
    int popup=0;
    if (!strncmp(target,"popup:",6)) { popup=1; target+=6; }
    int p;
    const char *fragment=strchr(target,'#');
    if (!strncmp(target,"external:",9)) {
        char *end; unsigned long hash=strtoul(target+9,&end,10); if (*end++!=':' || hash>UINT32_MAX || !*end) return -EINVAL;
        char path[256]; int path_error=external_path(a,end,path); if (path_error) return path_error;
        struct hf_document *next=NULL; int e=hf_open_file(&next,path); if (e) return e;
        p=hf_hash(next,(uint32_t)hash);
        if (p<0) { hf_close(next); return p; }
        e=popup ? help_popup(a,next,(unsigned)p,1) : help_document_adopt(a,next,(unsigned)p,path); if (e) hf_close(next); return e;
    }
    const char *separator=strstr(target,"::");
    if (separator) {
        char file[256],path[256]; size_t n=(size_t)(separator-target);
        if (!n || n>=sizeof(file)) return -EINVAL;
        memcpy(file,target,n); file[n]=0;
        int e=external_path(a,file,path); if (e) return e;
        struct hf_document *next=NULL; e=hf_open_file(&next,path); if (e) return e;
        p=next->format==2 ? hf_find(next,separator+2) : -EINVAL;
        if (p>=0) e=hf_page_load(next,(unsigned)p); else e=p;
        if (!e && fragment && fragment[1]) {
            int found=0; struct hf_page *page=&next->pages[p];
            for (unsigned i=0;i<page->anchor_count;i++) if (!strcmp(page->anchors[i].name,fragment+1)) found=1;
            if (!found) e=-ENOENT;
        }
        if (!e) e=help_document_adopt(a,next,(unsigned)p,path);
        if (e) { hf_close(next); return e; }
        if (fragment) { int restoring=a->restoring; a->restoring=1; e=help_follow(a,fragment); a->restoring=restoring; return e; }
        return 0;
    }
    if (!strncmp(target,"hash:",5)) { char *end; unsigned long h=strtoul(target+5,&end,10); if (*end || h>UINT32_MAX) return -EINVAL; p=hf_hash(a->document,(uint32_t)h); }
    else if (!strncmp(target,"macro:",6)) {
        const char *macro=target+6;
        if (!strcasecmp(macro,"Back()") || !strcasecmp(macro,"B()")) { help_back(a); return 0; }
        if (!strcasecmp(macro,"Exit()") || !strcasecmp(macro,"CloseWindow()")) { if (a->quit) a->quit(a->host); return 0; }
        p=hf_macro(a->document,macro,a->external_page);
        if (popup_macro(macro)) popup=1;
    }
    else {
        /* Resolve relative member paths, including ../, inside the archive.
         * URI schemes and archive escapes never leave the Help viewer. */
        if (strchr(target,':')) return -ENOSYS;
        char normal[256];
        if (target[0]=='#') { p=(int)a->external_page; goto selected; }
        int error=hf_member_path(normal,a->document->pages[a->external_page].name,target);
        if (error) return error;
        p=hf_find(a->document,normal);
    }
selected:
    if (p<0) return p;
    int e=hf_page_load(a->document,(unsigned)p); if (e) return e;
    size_t position=0;
    if (fragment && fragment[1]) {
        struct hf_page *page=&a->document->pages[p]; int found=0;
        for (unsigned i=0;i<page->anchor_count;i++) if (!strcmp(page->anchors[i].name,fragment+1)) { position=page->anchors[i].position; found=1; break; }
        if (!found) return -ENOENT;
    }
    if (popup) return help_popup(a,a->document,(unsigned)p,0);
    size_t part=position/HF_TEXT_LIMIT*HF_TEXT_LIMIT;
    if (a->external_page==(unsigned)p && a->external_offset==part && a->ta.cursor!=position-part) help_remember(a);
    e=help_document_part(a,(unsigned)p,part);
    if (!e && position) {
        struct du_rect box=du_get(a->ui,H_TEXT)->box; box.w-=12;
        help_render_page(&a->document->pages[p],NULL,box,part,0,position,&a->page_scroll,0,0,NULL);
        help_surface_update(a);
        du_ta_select(&a->ta,position-part,position-part); du_ta_reveal(&a->ta); du_invalidate_widget(a->ui,H_TEXT); }
    return e;
}
