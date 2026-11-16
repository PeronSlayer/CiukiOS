/* Real Fonts UI, native client, FreeType and secured persistent registry;
 * call-99 disk adapter is covered on production FAT in H16.
 * SPDX-License-Identifier: MIT */
#include "fonts_service.h"
#include "../../../apps/w32srv/registry.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#undef _SC_PAGESIZE
#undef _SC_OPEN_MAX
#undef _SC_ARG_MAX
#undef _SC_THREAD_KEYS_MAX
#undef _SC_THREAD_STACK_MIN
#include <unistd.h>
static struct wr_server registry;
static struct cp_font_services services;
static unsigned notifications;
static int admin=1,fail_set,fail_remove;
static char store[260];
static uint32_t exchange(const void *in,uint32_t n,void *out,uint32_t cap,uint32_t *used)
{
    struct w32r_request r;memcpy(&r,in,sizeof(r));
    if(fail_set && r.op==W32R_SET) { fail_set=0;return 5; }
    registry.subject.uid=1000;registry.subject.session=1;registry.subject.group_count=1;
    registry.subject.groups[0]=admin ? 544 : 545;
    size_t count=0;uint32_t e=wr_dispatch(&registry,10,in,n,out,cap,&count);*used=(uint32_t)count;return e;
}
static int dos(const char *in,char *out,size_t cap)
{
    int n=snprintf(out,cap,"C:%s",in);if(n<0 || (size_t)n>=cap)return -ENAMETOOLONG;
    for(char *p=out;*p;p++)if(*p=='/')*p='\\';return 0;
}
static int native(const char *in,char *out,size_t cap)
{
    if(strncmp(in,"C:",2))return -EINVAL;
    if(strlen(in+2)>=cap)return -ENAMETOOLONG;
    strcpy(out,in+2);for(char *p=out;*p;p++)if(*p=='\\')*p='/';return 0;
}
static int copy_file(const char *from,const char *to)
{
    FILE *in=fopen(from,"rb");if(!in)return -errno;
    FILE *out=fopen(to,"wbx");if(!out) { int e=-errno;fclose(in);return e; }
    char data[4096];size_t n;
    while((n=fread(data,1,sizeof(data),in)))assert(fwrite(data,1,n,out)==n);
    assert(!ferror(in));assert(!fclose(in));assert(!fclose(out));return 0;
}
static int system_op(void *ctx,struct ciuki_system_font *r)
{
    (void)ctx;
    if(!admin)return -EPERM;
    char target[520];snprintf(target,sizeof(target),"%s/%s",store,r->leaf);
    if(r->action==CIUKI_SYSTEM_FONT_AUTHORIZE)return 0;
    if(r->action==CIUKI_SYSTEM_FONT_NOTIFY) { notifications++;return 0; }
    if(r->action==CIUKI_SYSTEM_FONT_CHECK)return access(r->source,R_OK) ? -errno : 0;
    if(r->action==CIUKI_SYSTEM_FONT_INSTALL)return copy_file(r->source,target);
    assert(r->action==CIUKI_SYSTEM_FONT_REMOVE);
    if(fail_remove) { fail_remove=0;return -EBUSY; }
    return unlink(target) ? -errno : 0;
}
static int install(void *ctx,const char *source,int copy)
{ (void)ctx;return cp_font_service_install(&services,source,copy); }
static int remove_font(void *ctx,const struct cp_font_entry *f)
{ (void)ctx;return cp_font_service_remove(&services,f); }
static int catalog(void *ctx,struct cp_font_entry *out,unsigned cap)
{ (void)ctx;return cp_font_service_catalog(&services,out,cap); }
static void event(struct cp_app *a,int type,int id,int index,const char *text,unsigned flags)
{
    struct du_event e={.type=type,.id=id,.index=index,.text=text,.modifiers=flags};
    a->ui->event(a->ui,&e,a->ui->user);
}
static void finish(struct cp_app *a)
{
    for(unsigned i=0;i<4000 && a->fonts_loaded<0;i++) { cp_fonts_poll(a);nanosleep(&(struct timespec){.tv_nsec=1000000},NULL); }
    assert(a->fonts_loaded==1 && !a->font_job);
}
static unsigned find_font(struct cp_app *a,const char *file)
{
    for(unsigned i=0;i<a->font_count;i++)if(!strcmp(a->fonts[i].file,file))return i;
    assert(0);return 0;
}
static void merged_views(struct cp_app *a,const char *regular,const char *baseline,const char *work)
{
    char from[520],to[520],source[260];
    const char *slash=strrchr(regular,'/');assert(slash);
    const char *files[]={"LiberationSans-Regular.ttf","LiberationSans-Bold.ttf","../fallback/DejaVuSans.ttf"};
    for(unsigned i=0;i<3;i++) {
        snprintf(from,sizeof(from),"%.*s/%s",(int)(slash-regular),regular,files[i]);
        snprintf(to,sizeof(to),"%s/%s",baseline,i==2 ? "DejaVuSans.ttf" : files[i]);
        assert(!copy_file(from,to));
    }
    snprintf(from,sizeof(from),"%.*s/LiberationMono-Regular.ttf",(int)(slash-regular),regular);
    snprintf(source,sizeof(source),"%s/view.ttf",work);assert(!copy_file(from,source));
    cp_fonts_close(a);cp_open(a,CP_FONTS);
    assert(a->font_count==3 && du_get(a->ui,CP_FONT_INSTALL) && du_get(a->ui,CP_FONT_VIEW));
    event(a,DU_EV_ACTIVATE,CP_FONT_HIDE_VARIATIONS,0,NULL,0);
    event(a,DU_EV_ACTIVATE,CP_FONT_SIMILARITY,0,NULL,0);
    unsigned bold=find_font(a,"LiberationSans-Bold.ttf"),sans=find_font(a,"LiberationSans-Regular.ttf");
    event(a,DU_EV_SELECT,CP_FONT_REFERENCE,(int)bold,NULL,0);
    assert(a->font_visible==2 && a->font_order[0]==sans);
    event(a,DU_EV_SELECT,CP_FONT_LIST,0,NULL,0);
    assert(a->font_selected==sans);
    event(a,DU_EV_DIALOG,CP_FONT_PICK,0,source,DU_FILE_READONLY);
    assert(du_get(a->ui,CP_FONT_INSTALL)->disabled && du_get(a->ui,CP_FONT_DELETE)->disabled);
    finish(a);
    assert(a->font_hide_variations && a->font_similarity && a->font_count==4 && a->font_visible==3);
    assert(!strcmp(a->fonts[a->font_reference].file,"LiberationSans-Bold.ttf"));
    assert(!strcmp(a->fonts[a->font_selected].file,"LiberationSans-Regular.ttf"));
    assert(a->font_order[0]==a->font_selected && strstr(a->font_status,"installed"));
    assert(!du_get(a->ui,CP_FONT_INSTALL)->disabled && !du_get(a->ui,CP_FONT_DELETE)->disabled);
    assert((a->font_view_items[0].flags & DU_ITEM_CHECKED) && (a->font_view_items[1].flags & DU_ITEM_CHECKED));
    unsigned mono=find_font(a,"view.ttf");
    assert(a->fonts[mono].installed && a->fonts[mono].classification.panose[0]==2 && a->fonts[mono].classification.weight==400);
    unsigned row=0;while(row<a->font_visible && a->font_order[row]!=mono)row++;
    assert(row<a->font_visible && row!=mono); /* Delete must translate the view row. */
    event(a,DU_EV_SELECT,CP_FONT_LIST,(int)row,NULL,0);
    event(a,DU_EV_SELECT,CP_FONT_REFERENCE,(int)mono,NULL,0);
    event(a,DU_EV_ACTIVATE,CP_FONT_DELETE,0,NULL,0);
    assert(a->font_delete.installed && !strcmp(a->font_delete.file,"view.ttf"));
    du_dialog_close(a->ui);event(a,DU_EV_DIALOG,CP_FONT_CONFIRM,0,NULL,0);
    cp_open(a,CP_HOME);du_render(a->ui);assert(!a->ui->dirty);
    finish(a);assert(!a->ui->dirty); /* Completion must not repaint Home. */
    assert(a->font_reference==0 && a->font_hide_variations && a->font_similarity && a->font_count==3 && a->font_visible==2);
    assert(strstr(a->font_status,"removed"));
    cp_open(a,CP_FONTS);
    assert(du_get(a->ui,CP_FONT_LIST)->count==2 && du_get(a->ui,CP_FONT_REFERENCE)->count==3);
    struct ciuki_font_metrics m;assert(a->font_face && !ciuki_font_get_metrics(a->font_face,&m));
    assert(!strcmp(m.family,a->fonts[a->font_selected].family));
    event(a,DU_EV_ACTIVATE,CP_FONT_DELETE,0,NULL,0); /* Fallback/system faces remain protected. */
    assert(!a->font_delete.installed && a->ui->dialog.id==CP_FONT_CONFIRM);du_dialog_close(a->ui);
}
int main(int argc,char **argv)
{
    assert(argc==3);char source[260],target[260],regdir[260];
    assert(snprintf(store,sizeof(store),"%s/installed",argv[2])<(int)sizeof(store));assert(!mkdir(store,0700));
    snprintf(source,sizeof(source),"%s/source.ttf",argv[2]);assert(!copy_file(argv[1],source));
    snprintf(target,sizeof(target),"%s/source.ttf",store);
    snprintf(regdir,sizeof(regdir),"%s/registry",argv[2]);assert(!mkdir(regdir,0700));
    const char *dirs[]={"/System","/System/Security","/System/Security/Registry","/System/Security/Registry/Machine"};
    for(unsigned i=0;i<4;i++) { char dir[520];snprintf(dir,sizeof(dir),"%s%s",regdir,dirs[i]);assert(!mkdir(dir,0700)); }
    struct wr_io io;wr_posix_io(&io,regdir);assert(wr_init_secure(&registry,&io,0));
    services=(struct cp_font_services){.system=system_op,.registry=exchange,.native_path=native,.windows_path=dos,.installed_dir=store};
    admin=0;assert(install(NULL,source,1)==-EPERM);assert(!notifications && access(target,F_OK));
    struct cp_font_entry f={.installed=1};assert(remove_font(NULL,&f)==-EPERM);admin=1;
    fail_set=1;assert(install(NULL,source,1)==-EACCES && access(target,F_OK) && !notifications);
    static struct cp_app a;static struct du_ui ui;static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
    char baseline[260];snprintf(baseline,sizeof(baseline),"%s/baseline",argv[2]);assert(!mkdir(baseline,0700));
    a.host.fonts_path=baseline;a.host.font_catalog=catalog;a.host.font_install=install;a.host.font_remove=remove_font;
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);assert(!cp_attach(&a,&ui,CP_FONTS));
    assert(ui.menu_count==1 && !strcmp(ui.menus[0].label,"&File"));
    assert(!a.font_count && du_get(&ui,CP_FONT_DELETE)->disabled && (a.font_commands[1].flags&DU_ITEM_DISABLED));
    event(&a,DU_EV_ACTIVATE,CP_FONT_INSTALL,0,NULL,0);
    assert(ui.dialog.id==CP_FONT_PICK && ui.dialog.kind==DU_DLG_OPEN);
    int copy_box=0;for(unsigned i=0;i<ui.dialog.count;i++)if(ui.dialog.items[i].kind==DU_CHECKBOX) {
        assert(strstr(ui.dialog.items[i].text,"Copy fonts to Fonts folder") && ui.dialog.items[i].value);copy_box++;
    }
    assert(copy_box==1);du_dialog_close(&ui);
    event(&a,DU_EV_DIALOG,CP_FONT_PICK,1,source,DU_FILE_READONLY);
    assert(!a.font_job && !notifications && access(target,F_OK));
    event(&a,DU_EV_DIALOG,CP_FONT_PICK,0,source,DU_FILE_READONLY);finish(&a);
    assert(a.font_count==1 && a.fonts[0].installed && a.font_face && notifications==1 && !access(target,F_OK));
    assert(strstr(a.fonts[0].registration,"(TrueType)"));
    assert(install(NULL,source,1)==-EEXIST && notifications==1);
    /* The registry survives reopening its real protected hive storage. */
    wr_destroy(&registry);assert(wr_init_secure(&registry,&io,1));
    assert(catalog(NULL,&f,1)==1 && !strcmp(f.path,target));
    assert(catalog(NULL,&f,0)==0); /* capacity bounds retain a usable prefix */
    fail_remove=1;assert(remove_font(NULL,&f)==-EBUSY && !access(target,F_OK));
    assert(catalog(NULL,&f,1)==1); /* registration restored when the file is busy */
    event(&a,DU_EV_ACTIVATE,CP_FONT_DELETE,0,NULL,0);assert(ui.dialog.id==CP_FONT_CONFIRM && ui.dialog.cancel==1);
    du_dialog_close(&ui);event(&a,DU_EV_DIALOG,CP_FONT_CONFIRM,1,NULL,0);
    assert(!access(target,F_OK) && notifications==1);
    du_focus(&ui,CP_FONT_LIST);
    struct ciuki_input_event delete_key={.type=CIUKI_INPUT_KEY,.code=DU_KEY_DELETE,.value=1};
    du_input(&ui,&delete_key);assert(ui.dialog.id==CP_FONT_CONFIRM);du_dialog_close(&ui);
    event(&a,DU_EV_DIALOG,CP_FONT_CONFIRM,0,NULL,0);finish(&a);
    assert(a.font_count==0 && access(target,F_OK) && notifications==2);
    assert(du_get(&ui,CP_FONT_DELETE)->disabled && (a.font_commands[1].flags&DU_ITEM_DISABLED));
    event(&a,DU_EV_DIALOG,CP_FONT_PICK,0,source,0);finish(&a);
    assert(a.font_count==1 && !strcmp(a.fonts[0].path,source) && !access(source,F_OK) && access(target,F_OK));
    assert(notifications==3);assert(!remove_font(NULL,&a.fonts[0]) && !access(source,F_OK) && notifications==4);
    /* Baseline rows cannot be removed even through the native client API. */
    f.installed=0;assert(remove_font(NULL,&f)==-EBUSY);
    assert(!cp_font_service_catalog(&services,&f,1));
    merged_views(&a,argv[1],baseline,argv[2]);assert(notifications==6);
    cp_open(&a,CP_HOME);assert(!ui.menu_count);cp_detach(&a);wr_destroy(&registry);
    puts("PASS Fonts install/remove: real UI, copy checkbox, registry persistence, no-copy, confirmation, administrator refusal, rollback, notification and merged fallback/family/similarity refreshes");
    return 0;
}
