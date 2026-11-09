/* SPDX-License-Identifier: LGPL-2.1-or-later
 * Windows 98 style Paper properties over USER's real modal dialog engine.
 * Resolve USER dynamically: GDI remains usable before USER is loaded.
 */
#include "internal.h"
#include "../../../apps/libprint/print.h"
#include <w32/ui_language.h>
#if defined(_WIN32) && !defined(W32_HOST_MODEL)
#define IMPORT __declspec(dllimport)
#else
#define IMPORT extern
#endif
IMPORT void *W32API LoadLibraryA(const char *);
IMPORT void *W32API GetProcAddress(void *,const char *);
IMPORT BOOL W32API FreeLibrary(void *);
typedef intptr_t (W32API *property_proc)(uintptr_t,unsigned,uintptr_t,intptr_t);
typedef intptr_t (W32API *get_data_fn)(uintptr_t,int);
typedef intptr_t (W32API *set_data_fn)(uintptr_t,int,intptr_t);
static void release_module(void **module){if(*module)(void)FreeLibrary(*module);}
struct property_ui {
    intptr_t (W32API *dialog)(void *,const void *,uintptr_t,property_proc,intptr_t);
    intptr_t (W32API *send)(uintptr_t,int,unsigned,uintptr_t,intptr_t);
    BOOL (W32API *set_int)(uintptr_t,int,unsigned,BOOL);
    unsigned (W32API *get_int)(uintptr_t,int,BOOL *,BOOL);
    BOOL (W32API *check)(uintptr_t,int,int,int);
    unsigned (W32API *checked)(uintptr_t,int);
    BOOL (W32API *end)(uintptr_t,intptr_t);
    struct cp_page page;
    unsigned driver;
};
/* USER stores the context in its ordinary window user-data slot. This
 * permits concurrent prompts in separate application threads. */
static get_data_fn get_data;
static set_data_fn set_data;
static intptr_t W32API property_event(uintptr_t window,unsigned message,uintptr_t w,intptr_t l)
{
    struct property_ui *u;
    get_data_fn get=__atomic_load_n(&get_data,__ATOMIC_ACQUIRE);
    set_data_fn set=__atomic_load_n(&set_data,__ATOMIC_ACQUIRE);
    if(message==0x110){
        u=(void *)l;set(window,-21,l);
        static const char *const papers[]={"Letter (8.5 x 11 in)","Legal (8.5 x 14 in)","A4 (210 x 297 mm)","Custom paper"};
        static const char *const papers_it[]={"Letter (8,5 x 11 pollici)","Legal (8,5 x 14 pollici)","A4 (210 x 297 mm)","Formato personalizzato"};
        for(unsigned i=0;i<4;i++)u->send(window,100,0x143,0,(intptr_t)(w32_ui_italian(0)?papers_it[i]:papers[i]));
        unsigned paper=u->page.width==612 && u->page.height==792?0:u->page.width==612 && u->page.height==1008?1:u->page.width==595 && u->page.height==842?2:3;
        u->send(window,100,0x14e,paper,0);
        u->check(window,101,102,u->page.landscape?102:101);
        u->set_int(window,103,u->page.copies,0);
        u->set_int(window,104,u->page.width,0);u->set_int(window,105,u->page.height,0);
        return 1;
    }
    u=(void *)get(window,-21);if(!u)return 0;
    if(message==0x10 || (message==0x111 && (w&0xffff)==2)){u->end(window,2);return 1;}
    if(message==0x111 && (w&0xffff)==100 && (w>>16)==1){
        intptr_t index=u->send(window,100,0x147,0,0);
        static const unsigned size[][2]={{612,792},{612,1008},{595,842}};
        if(index>=0 && index<3){u->set_int(window,104,size[index][0],0);u->set_int(window,105,size[index][1],0);}
        return 1;
    }
    if(message==0x111 && (w&0xffff)==1){
        BOOL ok=0;unsigned copies=u->get_int(window,103,&ok,0);if(!ok || !copies || copies>99)return 1;
        unsigned width=u->get_int(window,104,&ok,0);if(!ok || width<144 || width>2448)return 1;
        unsigned height=u->get_int(window,105,&ok,0);if(!ok || height<144 || height>2448)return 1;
        if(u->driver==CP_PCL && !((width==612 && (height==792 || height==1008)) || (width==595 && height==842)))return 1;
        struct cp_page p=u->page;p.copies=copies;p.width=width;p.height=height;p.landscape=!!u->checked(window,102);
        unsigned pw=p.landscape?p.height:p.width,ph=p.landscape?p.width:p.height;
        if(p.left>=pw || p.right>=pw-p.left || p.top>=ph || p.bottom>=ph-p.top)return 1;
        u->page=p;u->end(window,1);return 1;
    }
    return 0;
}
static void word(uint8_t *b,unsigned *n,unsigned v){w32_put16(b+*n,v);*n+=2;}
static void string(uint8_t *b,unsigned *n,const char *s){do{word(b,n,(uint8_t)*s);}while(*s++);}
static void control(uint8_t *b,unsigned *n,unsigned id,unsigned klass,unsigned style,int x,int y,int w,int h,const char *label)
{
    *n=(*n+3)&~3u;w32_put32(b+*n,style|0x50010000u);*n+=4;w32_put32(b+*n,0);*n+=4;
    word(b,n,x);word(b,n,y);word(b,n,w);word(b,n,h);word(b,n,id);
    word(b,n,0xffff);word(b,n,klass);string(b,n,label);word(b,n,0);
}
int gdi_printer_prompt(DWORD parent,const char *name,struct cp_page *page,unsigned driver)
{
    struct property_ui u;w32_fill(&u,0,sizeof(u));u.page=*page;u.driver=driver;
    void *user __attribute__((cleanup(release_module)))=LoadLibraryA("user32.dll");if(!user){SetLastError(126);return -1;}
#define RESOLVE(field,name) do{*(void **)&u.field=GetProcAddress(user,name);if(!u.field){SetLastError(127);return -1;}}while(0)
    RESOLVE(dialog,"DialogBoxIndirectParamA");RESOLVE(send,"SendDlgItemMessageA");
    RESOLVE(set_int,"SetDlgItemInt");RESOLVE(get_int,"GetDlgItemInt");
    RESOLVE(check,"CheckRadioButton");RESOLVE(checked,"IsDlgButtonChecked");RESOLVE(end,"EndDialog");
#undef RESOLVE
    /* These immutable function addresses are the same for every thread. */
    get_data_fn get=(get_data_fn)GetProcAddress(user,"GetWindowLongA");
    set_data_fn set=(set_data_fn)GetProcAddress(user,"SetWindowLongA");
    if(!get || !set){SetLastError(127);return -1;}
    __atomic_store_n(&get_data,get,__ATOMIC_RELEASE);__atomic_store_n(&set_data,set,__ATOMIC_RELEASE);
    uint8_t b[2048];w32_fill(b,0,sizeof(b));unsigned n=0;
    w32_put32(b,0x80c80080u);n=8;word(b,&n,13);word(b,&n,0);word(b,&n,0);word(b,&n,250);word(b,&n,184);
    word(b,&n,0);word(b,&n,0);string(b,&n,W32_TEXT("Printer Properties","Propriet\xe0 stampante"));
    control(b,&n,200,0x82,0,10,8,230,12,name);
    control(b,&n,201,0x80,7,8,24,234,126,W32_TEXT("Paper","Carta"));
    control(b,&n,202,0x82,0,18,39,40,10,W32_TEXT("&Size:","&Formato:"));
    control(b,&n,100,0x85,0x200103,65,36,165,65,"");
    control(b,&n,101,0x80,9,18,64,95,12,W32_TEXT("&Portrait","&Verticale"));
    control(b,&n,102,0x80,9,126,64,100,12,W32_TEXT("&Landscape","&Orizzontale"));
    control(b,&n,203,0x82,0,18,88,96,10,W32_TEXT("&Width / height (pt):","&Larghezza / altezza (pt):"));
    control(b,&n,104,0x81,0x00802000,126,84,46,14,"");
    control(b,&n,105,0x81,0x00802000,182,84,46,14,"");
    control(b,&n,204,0x82,0,18,115,60,10,W32_TEXT("&Copies:","&Copie:"));
    control(b,&n,103,0x81,0x00802000,126,111,46,14,"");
    control(b,&n,1,0x80,1,82,160,70,16,"OK");control(b,&n,2,0x80,0,162,160,70,16,W32_TEXT("Cancel","Annulla"));
    intptr_t result=u.dialog(0,b,parent,property_event,(intptr_t)&u);
    if(result==1)*page=u.page;
    return result==1?1:result==2?2:-1;
}
