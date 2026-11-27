/* SPDX-License-Identifier: MIT
 * cpaudit: every Control Panel applet and Start > Settings entry on the
 * production panel (app.c, the shared catalogue settings_catalog.h), with
 * real data for the two applets reported on the trial machine:
 * Add/Remove Programs (an inventory of InstallShield, Windows Installer,
 * NSIS and Inno Setup programs, the bundled games, DOS Box programs and
 * protected components, delivered asynchronously as the production scan
 * does) and Default Programs (registered browsers, mail and media clients
 * under Software\Clients, current associations in HKCR). One review frame
 * per applet (frames/applets, unpinned) and pinned frames of the two pages.
 * -DCPAUDIT_BASELINE builds against the previous app.c: it fails with a
 * CPAUDIT- marker (Default Programs was an alias of Internet Options with
 * the generic executable icon; Add/Remove showed no loading state). */
#include "control.h"
#include "acc_test.h"
#include "display_fixture.h"
#include <errno.h>
#include <sys/stat.h>
static struct cp_app app;
static struct du_ui ui;
static uint32_t pixels[CP_WIDTH*CP_HEIGHT];
static char saved[CFG_TEXT_MAX];
static size_t saved_n;
static int launched=-1,telephony=-1,file_types;static unsigned closes;
static const char *frames;
static unsigned failures;
#define AUDIT(cond,marker,...) do{if(!(cond)){fprintf(stderr,"CPAUDIT-%s ",marker);fprintf(stderr,__VA_ARGS__);fputc('\n',stderr);failures++;}}while(0)
static int load(void *ctx,char *out,size_t cap,size_t *n)
{ (void)ctx;assert(saved_n<=cap);memcpy(out,saved,saved_n);*n=saved_n;return 0; }
static int save(void *ctx,const char *text,size_t n)
{ (void)ctx;assert(n<sizeof(saved));memcpy(saved,text,n);saved[n]=0;saved_n=n;return 0; }
static int display(void *ctx,struct ciuki_display_info *out){(void)ctx;display_fixture(out);return 0;}
static int open_applet(void *ctx,int page){(void)ctx;launched=page;return 0;}
static int open_telephony(void *ctx,int modems){(void)ctx;telephony=modems;return 0;}
static int internet_programs(void *ctx){(void)ctx;file_types++;return 0;}
static int administrator(void *ctx){(void)ctx;return 1;}
/* --- Add/Remove Programs: the scan's adopted inventory --- */
static struct desk_uninstall_entry inventory[CP_PROGRAM_MAX];
static int inventory_count,inventory_ready,scanning;
static unsigned list_calls,refresh_calls,remove_calls;
static char removed[64];
static void inventory_fixture(void)
{
    static const struct { const char *name,*key,*version,*publisher,*location; unsigned kind,kb,protect; } rows[]={
        {"Adobe Acrobat Reader 5.0","{AC76BA86-7AD7-1033-7B44-A00000000001}","5.0.5","Adobe Systems","/Program Files/Adobe/Acrobat 5.0",0,24576,0},
        {"WinZip 8.1","WinZip","8.1 SR-1","WinZip Computing","/Program Files/WinZip",0,3072,0},
        {"Winamp","Winamp","2.95","Nullsoft","/Program Files/Winamp",0,4096,0},
        {"Mozilla Firefox (1.5)","Mozilla Firefox (1.5)","1.5","Mozilla","/Program Files/Mozilla Firefox",0,20480,0},
        {"Mozilla Thunderbird (1.5)","Mozilla Thunderbird (1.5)","1.5","Mozilla","/Program Files/Mozilla Thunderbird",0,19456,0},
        {"7-Zip 4.65","7-Zip","4.65","Igor Pavlov","/Program Files/7-Zip",0,2560,0},
        {"InstallShield Demo 6","InstallShield_{12345678-1111-2222-3333-444455556666}","6.0","InstallShield","/Program Files/Demo",0,8192,0},
        {"DirectX 7.0a Runtime","HKCU/DirectXUser","7.0a","Microsoft Corporation","/Windows/System",0,0,1},
        {"Wolfenstein 3D (shareware)","","1.4","id Software","/WOLF3D",1,1300,0},
        {"DOOM (shareware)","","1.9","id Software","/DOOM",1,4300,0},
        {"Quake (shareware)","","1.06","id Software","/QUAKE",1,10200,0},
        {"Warcraft II (demo)","","1.0","Blizzard Entertainment","/WAR2",1,15000,0},
        {"Duke Nukem 3D (shareware)","","1.3d","3D Realms","/DUKE3D",1,11000,0},
        {"KEEN (MS-DOS program)","DOSC/KEEN","","DOS Box C:\\GAME\\KEEN","dosc:C:\\GAME\\KEEN",4,512,0},
        {"CiukiDOS kernel","","","","/System/DOS/UNIFIED.IMG",3,2048,1},
        {"Windows service","","","","/System/Win32/w32srv",3,1800,1},
        {"System fonts","","","","/System/fonts",3,9000,1}};
    inventory_count=0;
    for(unsigned i=0;i<sizeof(rows)/sizeof(*rows);i++){
        struct desk_uninstall_entry *e=&inventory[inventory_count++];memset(e,0,sizeof(*e));
        snprintf(e->name,sizeof(e->name),"%s",rows[i].name);snprintf(e->key,sizeof(e->key),"%s",rows[i].key);
        snprintf(e->version,sizeof(e->version),"%s",rows[i].version);snprintf(e->publisher,sizeof(e->publisher),"%s",rows[i].publisher);
        snprintf(e->location,sizeof(e->location),"%s",rows[i].location);e->kind=rows[i].kind;
        e->disk_bytes=(uint64_t)rows[i].kb*1024u;e->no_remove=e->system_component=rows[i].protect;
        if(!e->kind && !rows[i].protect)snprintf(e->command,sizeof(e->command),"\"C:%s\\uninst.exe\"",rows[i].location);
        e->game=e->kind==1 ? 1+(unsigned)(i-8) : 0;
    }
}
static int uninstall_list(void *ctx,struct desk_uninstall_entry *out,unsigned cap)
{
    (void)ctx;list_calls++;
#ifndef CPAUDIT_BASELINE
    if(!inventory_ready)return -EINPROGRESS;
#else
    if(!inventory_ready)return 0;
#endif
    unsigned n=(unsigned)inventory_count<cap ? (unsigned)inventory_count : cap;
    memcpy(out,inventory,n*sizeof(*out));return (int)n;
}
static int program_remove(void *ctx,const struct desk_uninstall_entry *r)
{ (void)ctx;remove_calls++;snprintf(removed,sizeof(removed),"%s",r->name);return -EINPROGRESS; }
static int programs_page(void *ctx,int next){(void)ctx;(void)next;return 0;}
#ifndef CPAUDIT_BASELINE
static int programs_refresh(void *ctx){(void)ctx;refresh_calls++;scanning=1;return 0;}
static int programs_scanning(void *ctx){(void)ctx;return scanning;}
/* --- Default Programs: an in-memory registry behind the production model --- */
struct reg_value { uint32_t root; char key[200], name[40], value[300]; };
static struct reg_value reg[256];static unsigned reg_count;static int hkcr_refused;
static int reg_get(void *ctx,uint32_t root,const char *key,const char *name,char *out,unsigned cap)
{
    (void)ctx;
    for(unsigned i=0;i<reg_count;i++)if(reg[i].root==root && !strcasecmp(reg[i].key,key) && !strcasecmp(reg[i].name,name)){
        if(strlen(reg[i].value)>=cap)return -EOVERFLOW;strcpy(out,reg[i].value);return 0;
    }
    return -ENOENT;
}
static int reg_set(void *ctx,uint32_t root,const char *key,const char *name,const char *value)
{
    (void)ctx;if(root==CP_DEFAULTS_HKCR && hkcr_refused)return -EACCES;
    for(unsigned i=0;i<reg_count;i++)if(reg[i].root==root && !strcasecmp(reg[i].key,key) && !strcasecmp(reg[i].name,name)){
        snprintf(reg[i].value,sizeof(reg[i].value),"%s",value);return 0;
    }
    assert(reg_count<256);reg[reg_count]=(struct reg_value){.root=root};
    snprintf(reg[reg_count].key,sizeof(reg[0].key),"%s",key);snprintf(reg[reg_count].name,sizeof(reg[0].name),"%s",name);
    snprintf(reg[reg_count].value,sizeof(reg[0].value),"%s",value);reg_count++;return 0;
}
static int reg_enum(void *ctx,uint32_t root,const char *key,unsigned index,char *out,unsigned cap)
{
    (void)ctx;size_t n=strlen(key);char seen[32][128];unsigned count=0;
    for(unsigned i=0;i<reg_count;i++){
        if(reg[i].root!=root || strncasecmp(reg[i].key,key,n) || reg[i].key[n]!='\\')continue;
        char child[128];snprintf(child,sizeof(child),"%s",reg[i].key+n+1);char *slash=strchr(child,'\\');if(slash)*slash=0;
        unsigned k=0;while(k<count && strcasecmp(seen[k],child))k++;
        if(k==count && count<32)strcpy(seen[count++],child);
    }
    if(index>=count)return -ENOENT;
    if(strlen(seen[index])>=cap)return -EOVERFLOW;strcpy(out,seen[index]);return 0;
}
/* fm_associate (apps/files/operations.inc): HKCR\.ext -> CiukiOS.ext -> command. */
static int reg_associate(void *ctx,const char *file,const char *program)
{
    const char *ext=strrchr(file,'.');assert(ext);char cls[64],key[160],value[320];
    snprintf(cls,sizeof(cls),"CiukiOS%s",ext);snprintf(key,sizeof(key),"%s\\shell\\open\\command",cls);
    snprintf(value,sizeof(value),"\"%s\" \"%%1\"",program);
    int e=reg_set(ctx,CP_DEFAULTS_HKCR,key,"",value);
    if(!e){snprintf(key,sizeof(key),"%s\\shell",cls);e=reg_set(ctx,CP_DEFAULTS_HKCR,key,"","open");}
    if(!e)e=reg_set(ctx,CP_DEFAULTS_HKCR,cls,"",ext+1);
    if(!e)e=reg_set(ctx,CP_DEFAULTS_HKCR,ext,"",cls);
    return e;
}
static int reg_exists(void *ctx,const char *program)
{ (void)ctx;return !strcmp(program,"/Programs/netsurf") || !strcmp(program,"/Programs/music"); }
static const struct cp_defaults_ops ops={.get=reg_get,.set=reg_set,.enumerate=reg_enum,.associate=reg_associate,.exists=reg_exists};
static struct cp_defaults_view worker_view;static int worker_pending,worker_done,worker_selected[CP_DEFAULT_KINDS],worker_apply;
static unsigned defaults_begins;
static int defaults_begin(void *ctx,const int *selected)
{
    (void)ctx;if(worker_pending)return -EBUSY;defaults_begins++;
    worker_pending=1;worker_done=0;worker_apply=selected!=NULL;
    if(selected){memcpy(worker_selected,selected,sizeof(worker_selected));worker_view=app.defaults;}
    return 0;
}
static void worker_run(void)
{
    assert(worker_pending && !worker_done);
    if(worker_apply)(void)cp_defaults_apply(&ops,&worker_view,worker_selected);else (void)cp_defaults_read(&ops,&worker_view);
    worker_done=1;
}
static int defaults_poll(void *ctx,struct cp_defaults_view *out)
{ (void)ctx;if(!worker_pending || !worker_done)return 0;worker_pending=0;*out=worker_view;return 1; }
static void registry_fixture(void)
{
    reg_count=0;
    static const char *const clients[][4]={
        {"Software\\Clients\\StartMenuInternet","FIREFOX.EXE","Mozilla Firefox","\"C:\\Program Files\\Mozilla Firefox\\firefox.exe\""},
        {"Software\\Clients\\StartMenuInternet","Opera","Opera","\"C:\\Program Files\\Opera\\Opera.exe\""},
        {"Software\\Clients\\Mail","Mozilla Thunderbird","Mozilla Thunderbird","\"C:\\Program Files\\Mozilla Thunderbird\\thunderbird.exe\" -mail"},
        {"Software\\Clients\\Media","Winamp","Winamp","\"C:\\Program Files\\Winamp\\winamp.exe\" \"%1\""}};
    for(unsigned i=0;i<4;i++){
        char key[200];snprintf(key,sizeof(key),"%s\\%s",clients[i][0],clients[i][1]);
        assert(!reg_set(NULL,CP_DEFAULTS_HKLM,key,"",clients[i][2]));
        snprintf(key,sizeof(key),"%s\\%s\\shell\\open\\command",clients[i][0],clients[i][1]);
        assert(!reg_set(NULL,CP_DEFAULTS_HKLM,key,"",clients[i][3]));
    }
    assert(!reg_set(NULL,CP_DEFAULTS_HKCR,"http\\shell\\open\\command","","\"C:\\Program Files\\Opera\\Opera.exe\" \"%1\""));
    assert(!reg_set(NULL,CP_DEFAULTS_HKCR,".mp3","","Winamp.File"));
    assert(!reg_set(NULL,CP_DEFAULTS_HKCR,"Winamp.File\\shell\\open\\command","","\"C:\\Program Files\\Winamp\\winamp.exe\" \"%1\""));
}
#endif
static void frame(const char *name)
{
    du_render(&ui);
    char path[1024];snprintf(path,sizeof(path),"%s/%s.xrgb",frames,name);
    FILE *f=fopen(path,"wb");assert(f);size_t n=(size_t)ui.canvas.width*(size_t)ui.canvas.height;
    assert(fwrite(ui.canvas.pixels,4,n,f)==n);assert(!fclose(f));
}
static unsigned visible_widgets(void)
{ unsigned n=0;for(unsigned k=0;k<ui.count;k++)if(!ui.widgets[k].hidden)n++;return n; }
static const struct du_widget *find_text(const char *text)
{
    for(unsigned k=0;k<ui.count;k++)if(ui.widgets[k].text[0] && strstr(ui.widgets[k].text,text))return &ui.widgets[k];
    return NULL;
}
static void post(enum du_event_type type,int id,int index){du_post(&ui,type,id,index);}
/* The home tile of an applet, as a user opens it from its category. */
static void open_tile(const struct cp_applet *applet)
{
    cp_open(&app,CP_HOME);post(DU_EV_SELECT,CP_CATEGORY,applet->category);
    struct du_widget *list=NULL;for(unsigned k=0;k<ui.count;k++)if(ui.widgets[k].kind==DU_LISTVIEW)list=&ui.widgets[k];
    assert(list);
    for(unsigned k=0;k<list->count;k++)if(app.applet_pages[k]==applet->page){post(DU_EV_OPEN,list->id,(int)k);return;}
    AUDIT(0,"TILE","%s has no tile in its category",applet->name);
}
static void audit_applets(void)
{
    const uint32_t *generic=du_icon_argb("application-x-executable",32);assert(generic);
    printf("| Applet | --panel | Page | Window title | Icon | Widgets | Tile opens |\n");
    for(unsigned k=0;k<CP_APPLETS;k++){
        const struct cp_applet *a=&cp_applets[k];
        /* Start > Settings and Files' Control Panel folder start
         * "control --panel=<name>" (shell.c, files namespace.inc). */
        int page=cp_page_index(a->name);
        int expected=a->page==CP_ACCESS_WIZARD ? CP_ACCESS : a->page;
        AUDIT(page==expected,"ROUTE","%s: --panel=%s opens page %d, not %d",a->label,a->name,page,expected);
        const uint32_t *icon32=du_icon_argb(du_icon_name(a->icon),32),*icon16=du_icon_argb(du_icon_name(a->icon),16);
        AUDIT(icon32 && icon16,"ICON","%s: icon %s has no 16/32 px image",a->label,a->icon);
        AUDIT(!icon32 || memcmp(icon32,generic,32*32*sizeof(*generic)),"ICON","%s: generic executable icon (%s)",a->label,a->icon);
        launched=telephony=-1;
        open_tile(a);
        const char *route=launched>=0 ? "own window (host)" : telephony>=0 ? "own sheet (telephon.exe)" : "panel page";
        if(a->page==CP_DISPLAY)AUDIT(launched==CP_DISPLAY,"TILE","Display tile must open Display Properties");
        else if(a->page==CP_MODEMS || a->page==CP_TELEPHONY)AUDIT(telephony==(a->page==CP_MODEMS),"TILE","%s tile must start its sheet",a->label);
        /* The page itself, as --panel opens it in a new panel. */
        cp_open(&app,a->page);
        const char *title=cp_window_title(&app);
        AUDIT(strcmp(title,"Control Panel"),"TITLE","%s: window title is the generic Control Panel",a->label);
        int own=app.page==a->page || (a->page==CP_PERFORMANCE && app.page==CP_SYSTEM && app.system_tab==4) ||
                (a->page==CP_ACCESS_WIZARD && app.page==CP_ACCESS) ||
                (cp_display_page(a->page) && app.page==a->page);
        AUDIT(own,"PAGE","%s: --panel=%s shows page %d (%s), not its own",a->label,a->name,app.page,title);
        unsigned widgets=visible_widgets();
        AUDIT(widgets>=4,"EMPTY","%s: only %u widgets",a->label,widgets);
        char name[96];snprintf(name,sizeof(name),"applets/%02u-%s",k,a->name);frame(name);
        printf("| %s | %s | %d | %s | %s | %u | %s |\n",a->label,a->name,app.page,title,a->icon,widgets,route);
        /* Close: no applet keeps the panel open without pending work. */
        if(!app.close_pending && !app.remove_busy){
            int closed=cp_close(&app);
            if(closed){app.quit=0;closes++;}
        }
    }
}
int main(int argc,char **argv)
{
    assert(argc==2);frames=argv[1];
    static struct ciuki_settings cfg;cfg_defaults(&cfg);saved_n=cfg_format(&cfg,saved,sizeof(saved));assert(saved_n);
    inventory_fixture();
    app.host=(struct cp_host){.load=load,.save=save,.display=display,.open_applet=open_applet,.open_telephony=open_telephony,
        .self_admin=administrator,.internet_programs=internet_programs,.uninstall_list=uninstall_list,.program_remove=program_remove,
        .programs_page=programs_page,
#ifndef CPAUDIT_BASELINE
        .programs_refresh=programs_refresh,.programs_scanning=programs_scanning,.defaults_begin=defaults_begin,.defaults_poll=defaults_poll,
#endif
    };
    du_init(&ui,pixels,CP_WIDTH,CP_HEIGHT);ui.focused_window=1;assert(!cp_attach(&app,&ui,CP_HOME));
    /* --- Add/Remove Programs --- */
    cp_open(&app,CP_UNINSTALL);
    const struct du_widget *list=du_get(&ui,982);assert(list);
    AUDIT(!list->count && strstr(list->text,"Please wait"),"AR","Add/Remove shows \"%s\" while the inventory is read",list->text);
    AUDIT(du_get(&ui,983)->disabled && du_get(&ui,984)->disabled,"AR","Remove/Refresh enabled before the list exists");
    frame("cpaudit-addremove-loading");
    inventory_ready=1;scanning=0;cp_open(&app,CP_UNINSTALL);   /* programs_poll's adoption */
    list=du_get(&ui,982);
    AUDIT(list->count==(unsigned)inventory_count,"AR","Add/Remove lists %u of %d programs",list->count,inventory_count);
    for(unsigned i=0;i<list->count;i++)AUDIT(app.uninstall_items[i].icon16 && app.uninstall_items[i].icon32,"AR","row %u has no icon",i);
    AUDIT(!du_get(&ui,984)->disabled,"AR","Refresh disabled with the list shown");
    AUDIT(app.uninstall_selected>=app.uninstall_count && !list->selection_active && du_get(&ui,983)->disabled,"AR","Remove enabled without a selected program");
    post(DU_EV_SELECT,982,1);AUDIT(!du_get(&ui,983)->disabled,"AR","Remove disabled for %s",app.uninstall[1].name);
    frame("cpaudit-addremove");
    post(DU_EV_SELECT,982,14);AUDIT(du_get(&ui,983)->disabled,"AR","Remove enabled for a protected component");
    post(DU_EV_SELECT,982,1);at_click_widget(&ui,983);
    assert(ui.dialog.kind && ui.dialog.id==987);
    struct du_rect r=du_dialog_button(&ui,0);at_click(&ui,r.x+r.w/2,r.y+r.h/2);
    AUDIT(remove_calls==1 && !strcmp(removed,app.uninstall[1].name) && app.remove_busy,"AR","Remove did not start the removal of %s",app.uninstall[1].name);
    cp_program_removed(&app,0);AUDIT(!app.remove_busy,"AR","removal never ended");
#ifndef CPAUDIT_BASELINE
    unsigned calls=list_calls;at_click_widget(&ui,984);
    AUDIT(refresh_calls==1 && du_get(&ui,984)->disabled && list_calls==calls+1,"AR","Refresh did not ask for a new inventory");
    AUDIT(du_get(&ui,982)->count==(unsigned)inventory_count,"AR","Refresh emptied the shown list");
    AUDIT(app.uninstall_selected==1 && du_get(&ui,982)->selection_active && du_get(&ui,982)->active==1,"AR","Refresh lost the selected program highlight");
    scanning=0;
    puts("PASS cpaudit Add/Remove: loading state off the UI thread, 17 real entries with icons, Remove confirms and starts the worker, Refresh re-reads");
#endif
    /* --- Default Programs --- */
    cp_open(&app,CP_DEFAULT_PROGRAMS);
    AUDIT(app.page==CP_DEFAULT_PROGRAMS,"DP","Default Programs opens page %d (Internet Options tab %d)",app.page,app.internet_tab);
#ifndef CPAUDIT_BASELINE
    registry_fixture();
    AUDIT(app.defaults_busy==1 && defaults_begins==1 && find_text("Reading the current default programs"),"DP","defaults not read by the worker");
    AUDIT(du_get(&ui,DP_CHOICE0)->disabled,"DP","choices enabled before they were read");
    frame("cpaudit-default-programs-loading");
    worker_run();cp_jobs_poll(&app);
    AUDIT(!app.defaults_busy && app.defaults_loaded,"DP","read never adopted");
    AUDIT(app.defaults.count[CP_DEFAULT_BROWSER]==3 && app.defaults.count[CP_DEFAULT_MAIL]==1 && app.defaults.count[CP_DEFAULT_MEDIA]==2,
          "DP","choices %u/%u/%u",app.defaults.count[0],app.defaults.count[1],app.defaults.count[2]);
    AUDIT(app.defaults.current[CP_DEFAULT_BROWSER]==2 && !strcmp(app.defaults.choices[0][2].id,"Opera"),"DP","current browser not Opera");
    AUDIT(app.defaults.current[CP_DEFAULT_MAIL]==-1 && app.defaults.current[CP_DEFAULT_MEDIA]==1,"DP","current mail/media wrong");
    AUDIT(du_get(&ui,DP_APPLY)->disabled,"DP","Apply enabled without a change");
    frame("cpaudit-default-programs");
    AUDIT(app.defaults_offset[CP_DEFAULT_MAIL]==1 && !strcmp(app.defaults_labels[CP_DEFAULT_MAIL][0],"(None)"),"DP","no (None) row for the unset mail client");
    post(DU_EV_SELECT,DP_CHOICE0,0);post(DU_EV_SELECT,DP_CHOICE1,1);post(DU_EV_SELECT,DP_CHOICE2,0);
    AUDIT(!du_get(&ui,DP_APPLY)->disabled,"DP","Apply disabled with pending choices");
    at_click_widget(&ui,DP_APPLY);
    AUDIT(app.defaults_busy==2 && defaults_begins==2 && find_text("Saving your choices"),"DP","Apply did not start the worker");
    worker_run();cp_jobs_poll(&app);
    char value[300];
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCR,"http\\shell\\open\\command","",value,sizeof(value)) && !strcmp(value,"\"/Programs/netsurf\" \"%1\""),"DP","http not NetSurf");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCR,"https\\shell\\open\\command","",value,sizeof(value)) && !strcmp(value,"\"/Programs/netsurf\" \"%1\""),"DP","https not NetSurf");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCR,".html","",value,sizeof(value)) && !strcmp(value,"CiukiOS.html"),"DP",".html not associated");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCR,".mp3","",value,sizeof(value)) && !strcmp(value,"CiukiOS.mp3"),"DP",".mp3 not associated");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCR,"CiukiOS.ogg\\shell\\open\\command","",value,sizeof(value)) && !strcmp(value,"\"/Programs/music\" \"%1\""),"DP",".ogg not Music Player");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCU,"Software\\Clients\\Mail","",value,sizeof(value)) && !strcmp(value,"Mozilla Thunderbird"),"DP","mail client not recorded for the user");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCU,"Software\\Clients\\StartMenuInternet","",value,sizeof(value)) && !strcmp(value,"NetSurf"),"DP","browser not recorded for the user");
    AUDIT(app.defaults.current[0]==0 && app.defaults.current[1]==0 && app.defaults.current[2]==0,"DP","view not re-read after Apply");
    AUDIT(find_text("Your default programs were saved"),"DP","no saved message");
    frame("cpaudit-default-programs-saved");
    /* A standard user: the shared associations are refused, the per-user
     * choice is kept and the page says why. */
    hkcr_refused=1;post(DU_EV_SELECT,DP_CHOICE0,1);at_click_widget(&ui,DP_APPLY);worker_run();cp_jobs_poll(&app);
    AUDIT(app.defaults.results[CP_DEFAULT_BROWSER]==-EACCES && find_text("Only an administrator"),"DP","refused write not reported");
    AUDIT(!reg_get(NULL,CP_DEFAULTS_HKCU,"Software\\Clients\\StartMenuInternet","",value,sizeof(value)) && !strcmp(value,"FIREFOX.EXE"),"DP","per-user browser lost");
    hkcr_refused=0;
    at_click_widget(&ui,DP_FILE_TYPES);AUDIT(file_types==1,"DP","File Types did not open");
    /* OK saves, then closes. */
    post(DU_EV_SELECT,DP_CHOICE2,1);at_click_widget(&ui,CP_OK);worker_run();cp_jobs_poll(&app);
    AUDIT(app.quit && !reg_get(NULL,CP_DEFAULTS_HKCR,"CiukiOS.wav\\shell\\open\\command","",value,sizeof(value)) && strstr(value,"winamp.exe"),"DP","OK did not save and close");
    app.quit=0;
    puts("PASS cpaudit Default Programs: own page and icon, read and applied on the worker, HKCR associations and per-user clients, refused writes explained, File Types, OK");
#endif
    audit_applets();
    if(failures){fprintf(stderr,"cpaudit: %u findings\n",failures);return 1;}
    printf("PASS cpaudit applets: %u applets route, open their own page, carry a distinct Tango icon; %u closed at once\n",(unsigned)CP_APPLETS,closes);
    return 0;
}
