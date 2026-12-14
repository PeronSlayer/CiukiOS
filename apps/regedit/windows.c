/* Windows REGEDIT mode. Native regedit keeps its own libreg roots.
 * Only the existing REGISTRY broker resolves HKCU and authorizes mutations;
 * neither a user hive path nor a caller identity is accepted from argv.
 * SPDX-License-Identifier: MIT */
#include "regedit.h"
#include "windows.h"
#include "l10n.h"
#include "../libdeskui/native_path.h"
#include "../../sdk/libreg/transport.h"
#include "../../sdk/win32/include/w32/server.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define WINREG_API static __attribute__((unused))
#include "../../sdk/libreg/winreg.h"
#include "../../sdk/libreg/winreg.inc"

static const char *const roots[]={"HKEY_CLASSES_ROOT","HKEY_CURRENT_USER","HKEY_LOCAL_MACHINE","HKEY_USERS",
                                "HKEY_PERFORMANCE_DATA","HKEY_CURRENT_CONFIG","HKEY_DYN_DATA"};
struct re_windows {
    struct reg_remote remote;
    struct du_ui *ui;
    _Alignas(4) uint8_t input[W32R_MAX];
    _Alignas(4) uint8_t output[W32R_MAX];
    struct w32r_reply *reply;
    unsigned touched;
    int input_format,output_format;
    char path[W32R_PATH];
    struct du_item *rows;
    unsigned count;
    char **keys;
};
static struct re_windows *new_client(void)
{
    struct re_windows *w=calloc(1,sizeof(*w));
    if(w)w->remote.fd=-1;
    return w;
}
static int rpc(struct re_windows *w,unsigned op,uint32_t key,const char *path,const char *name,
               unsigned access,unsigned index,unsigned type,const void *data,size_t bytes)
{
    if(!path)path="";
    if(!name)name="";
    size_t pn=strlen(path)+1,nn=strlen(name)+1;
    if(pn>W32R_PATH||nn>W32R_NAME||bytes>W32R_DATA){errno=E2BIG;return -1;}
    struct w32r_request a={.version=W32R_VERSION,.op=op,.key=key,.index=index,.type=type,
        .access=access,.path_bytes=(uint32_t)pn,.name_bytes=(uint32_t)nn,.data_bytes=(uint32_t)bytes};
    memcpy(w->input,&a,sizeof(a));memcpy(w->input+sizeof(a),path,pn);
    memcpy(w->input+sizeof(a)+pn,name,nn);
    if(bytes)memcpy(w->input+sizeof(a)+pn+nn,data,bytes);
    size_t used=0;
    if(reg_remote_win32(&w->remote,w->input,sizeof(a)+pn+nn+bytes,w->output,sizeof(w->output),&used))return -1;
    w->reply=(struct w32r_reply *)w->output;
    if(used<sizeof(*w->reply)||w->reply->version!=W32R_VERSION){errno=EIO;return -1;}
    unsigned e=w->reply->error;
    if(e){errno=e==2||e==259?ENOENT:e==5?EACCES:e==8?ENOMEM:e==234?ERANGE:EINVAL;return -1;}
    size_t names=w->reply->name_bytes;
    if(op==W32R_ENUM_KEY||op==W32R_ENUM_VALUE)names++;
    if(w->reply->name_bytes>=W32R_NAME||w->reply->data_bytes>W32R_DATA||used!=sizeof(*w->reply)+names+w->reply->data_bytes||
       (names && w->output[sizeof(*w->reply)+names-1])){errno=EIO;return -1;}
    return 0;
}
static int split_key(const char *key,uint32_t *root,const char **path)
{
    if(!key)return -1;
    size_t n=strcspn(key,"\\");
    for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++)if(strlen(roots[i])==n&&!strncasecmp(key,roots[i],n)) {
        *root=0x80000000u+i;*path=key+n+!!key[n];return 0;
    }
    errno=EINVAL;return -1;
}
static int open_key(struct re_windows *w,const char *key,int create,uint32_t *handle)
{
    uint32_t root;const char *path;
    if(split_key(key,&root,&path)||rpc(w,create==1?W32R_CREATE:W32R_OPEN,root,path,NULL,create?0x2001f:0x20019,0,0,NULL,0))return -1;
    if(create==1)w->touched|=1u<<(root-0x80000000u);
    *handle=w->reply->key;return 0;
}
static void close_key(struct re_windows *w,uint32_t h)
{ int e=errno;rpc(w,W32R_CLOSE,h,NULL,NULL,0,0,0,NULL,0);errno=e; }
static int delete_branch(struct re_windows *w,const char *key,unsigned depth)
{
    uint32_t root,h;const char *path;
    if(depth>WINREG_DEPTH_MAX||split_key(key,&root,&path)||!*path){errno=EACCES;return -1;}
    char *child=malloc(W32R_PATH);if(!child)return -1;
    if(open_key(w,key,0,&h)){free(child);return -1;}
    int e=0;
    for(;;) {
        if(rpc(w,W32R_ENUM_KEY,h,NULL,NULL,0,0,0,NULL,0)){if(errno!=ENOENT)e=-1;break;}
        if(snprintf(child,W32R_PATH,"%s\\%s",key,w->output+sizeof(*w->reply))>=(int)W32R_PATH){errno=ENAMETOOLONG;e=-1;break;}
        if(delete_branch(w,child,depth+1)){e=-1;break;}
    }
    free(child);close_key(w,h);
    w->touched|=1u<<(root-0x80000000u);
    return e?e:rpc(w,W32R_DELETE_KEY,root,path,NULL,0,0,0,NULL,0);
}
/* The interchange parser emits SZ as UTF-8, but preserves raw hex bytes.
 * REGEDIT4 hex(2)/hex(7) are counted Windows-1252; version 5 uses UTF-16LE.
 * Counted conversion preserves every embedded and trailing multi-string NUL. */
static uint8_t *hex_string(const uint8_t *in,size_t *bytes,int to_unicode)
{
    size_t n=*bytes;
    if(!to_unicode && (n&1)){errno=EINVAL;return NULL;}
    uint8_t *out=malloc((to_unicode?n*2:n/2)+1);if(!out)return NULL;
    size_t at=0;
    for(size_t i=0;i<n;i+=to_unicode?1:2) {
        unsigned c=to_unicode?in[i]:le16(in+i);
        if(to_unicode) {
            if(c>=0x80&&c<0xa0)c=cp1252[c-0x80];
            out[at++]=(uint8_t)c;out[at++]=(uint8_t)(c>>8);
        } else {
            uint8_t a='?';
            if(c<0x80||(c>=0xa0&&c<=0xff))a=(uint8_t)c;
            else for(unsigned k=0;k<32;k++)if(c==cp1252[k]){a=(uint8_t)(k+0x80);break;}
            if(c>=0xd800&&c<=0xdbff&&i+3<n&&le16(in+i+2)>=0xdc00&&le16(in+i+2)<=0xdfff)i+=2;
            out[at++]=a;
        }
    }
    *bytes=at;return out;
}
static uint8_t *utf16(const char *s,size_t *bytes)
{
    size_t cap=strlen(s)*2+2,at=0;uint8_t *out=malloc(cap);
    if(!out)return NULL;
    while(*s) {
        uint32_t c=(uint8_t)*s++;unsigned n=0;
        if(c>=0xc0){n=c<0xe0?1:c<0xf0?2:3;c&=n==1?31:n==2?15:7;}
        for(unsigned i=0;i<n;i++){if(((uint8_t)*s&0xc0)!=0x80){free(out);errno=EILSEQ;return NULL;}c=(c<<6)|((uint8_t)*s++&63);}
        if(c>0x10ffff||(c>=0xd800&&c<=0xdfff)){free(out);errno=EILSEQ;return NULL;}
        if(c>0xffff){uint32_t h=0xd800+((c-0x10000)>>10);out[at++]=(uint8_t)h;out[at++]=(uint8_t)(h>>8);c=0xdc00+((c-0x10000)&1023);}
        out[at++]=(uint8_t)c;out[at++]=(uint8_t)(c>>8);
    }
    out[at++]=0;out[at++]=0;*bytes=at;return out;
}
static int validate_event(void *ctx,const struct winreg_event *e)
{
    struct re_windows *w=ctx;uint32_t root;const char *path;
    if(e->op==WINREG_VALUE&&(e->type==WR_TYPE_EXPAND_SZ||e->type==WR_TYPE_MULTI_SZ) &&
       ((w->input_format==4 && e->size>W32R_DATA/2) || (w->input_format==5 && (e->size&1)))) {
        errno=EINVAL;return -1;
    }
    if(split_key(e->key,&root,&path)||strlen(e->key)>=W32R_PATH||
       (e->name&&strlen(e->name)>=W32R_NAME)||e->size>W32R_DATA||
       (e->op==WINREG_DELETE_KEY&&!*path)){errno=EINVAL;return -1;}
    return 0;
}
static int import_event(void *ctx,const struct winreg_event *e)
{
    struct re_windows *w=ctx;
    if(e->op==WINREG_DELETE_KEY){int r=delete_branch(w,e->key,0);return r&&errno!=ENOENT?r:0;}
    uint32_t h;
    if(open_key(w,e->key,e->op==WINREG_DELETE_VALUE?2:1,&h))return e->op==WINREG_DELETE_VALUE&&errno==ENOENT?0:-1;
    int r=0;
    if(e->op==WINREG_VALUE) {
        size_t bytes=e->size;
        int ansi_hex=w->input_format==4&&(e->type==WR_TYPE_EXPAND_SZ||e->type==WR_TYPE_MULTI_SZ);
        uint8_t *converted=e->type==WR_TYPE_SZ?utf16(e->data,&bytes):ansi_hex?hex_string(e->data,&bytes,1):NULL;
        r=(e->type==WR_TYPE_SZ||ansi_hex)&&!converted?-1:rpc(w,W32R_SET,h,NULL,e->name,0,0,e->type,converted?converted:e->data,bytes);
        free(converted);
    } else if(e->op==WINREG_DELETE_VALUE) {
        r=rpc(w,W32R_DELETE_VALUE,h,NULL,e->name,0,0,0,NULL,0);if(r&&errno==ENOENT)r=0;
    }
    close_key(w,h);return r;
}
static int import_file(struct re_windows *w,const char *path)
{
    FILE *f=fopen(path,"rb");if(!f)return -1;
    uint8_t *b=malloc(WINREG_FILE_MAX+1);if(!b){fclose(f);return -1;}
    size_t n=fread(b,1,WINREG_FILE_MAX+1,f);int bad=ferror(f);fclose(f);
    int e;
    if(bad||n>WINREG_FILE_MAX){errno=bad?EIO:E2BIG;e=-1;}
    else {
        w->input_format=winreg_text_kind(b,n);
        e=winreg_text_parse(b,n,validate_event,w)||winreg_text_parse(b,n,import_event,w)?-1:0;
    }
    free(b);return e;
}
struct walk {struct re_windows *w;const char *key;unsigned depth;};
static int export_walk(void *ctx,winreg_emit emit,void *out)
{
    struct walk *walk=ctx;struct re_windows *w=walk->w;uint32_t h;
    if(walk->depth>WINREG_DEPTH_MAX){errno=E2BIG;return -1;}
    char *scratch=malloc(W32R_NAME+W32R_PATH);if(!scratch)return -1;
    char *name=scratch,*key=scratch+W32R_NAME;
    if(open_key(w,walk->key,0,&h)){free(scratch);return -1;}
    struct winreg_event event={.op=WINREG_KEY,.key=walk->key};
    int r=emit(out,&event);
    for(unsigned i=0;!r;i++) {
        if(rpc(w,W32R_ENUM_VALUE,h,NULL,NULL,0,i,0,NULL,0)){if(errno!=ENOENT)r=-1;break;}
        memcpy(name,w->output+sizeof(*w->reply),w->reply->name_bytes+1);
        event=(struct winreg_event){.op=WINREG_VALUE,.key=walk->key,.name=name,.type=w->reply->type,
            .data=w->output+sizeof(*w->reply)+w->reply->name_bytes+1,.size=w->reply->data_bytes};
        char *str=event.type==WR_TYPE_SZ?winreg_utf16_to_utf8(event.data,event.size):NULL;
        if(event.type==WR_TYPE_SZ){if(!str){r=-1;break;}event.data=str;event.size=strlen(str)+1;}
        uint8_t *ansi=NULL;
        if(w->output_format==4&&(event.type==WR_TYPE_EXPAND_SZ||event.type==WR_TYPE_MULTI_SZ)) {
            ansi=hex_string(event.data,&event.size,0);
            if(!ansi){free(str);r=-1;break;}
            event.data=ansi;
        }
        r=emit(out,&event);free(ansi);free(str);
    }
    for(unsigned i=0;!r;i++) {
        if(rpc(w,W32R_ENUM_KEY,h,NULL,NULL,0,i,0,NULL,0)){if(errno!=ENOENT)r=-1;break;}
        if(snprintf(key,W32R_PATH,"%s\\%s",walk->key,w->output+sizeof(*w->reply))>=(int)W32R_PATH){errno=ENAMETOOLONG;r=-1;break;}
        struct walk child={w,key,walk->depth+1};r=export_walk(&child,emit,out);
    }
    free(scratch);close_key(w,h);return r;
}
static int export_all(void *ctx,winreg_emit emit,void *out)
{
    struct re_windows *w=ctx;
    for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++) {
        if(i==4)continue;
        struct walk walk={w,roots[i],0};if(export_walk(&walk,emit,out))return -1;
    }
    return 0;
}
static int export_file(struct re_windows *w,const char *path,const char *key)
{
    w->output_format=4;
    struct walk walk={w,key,0};size_t n=0;
    uint8_t *b=winreg_text_write(4,key?export_walk:export_all,key?(void *)&walk:w,&n);if(!b)return -1;
    FILE *f=fopen(path,"wb");int r=-1;
    if(f){r=fwrite(b,1,n,f)==n?0:-1;if(fclose(f))r=-1;}
    free(b);return r;
}
int re_windows_run(const struct re_cmd *c)
{
    struct re_windows *w=new_client();if(!w)return 1;
    int failed=0;
    for(unsigned i=0;i<c->count;i++) {
        char file[512];const char *name=c->items[i];int e;
        if(c->action!=RE_CMD_DELETE) {
            e=du_native_path(name,file,sizeof(file));
            if(e<0){failed=1;break;}name=file;
        }
        if(c->action==RE_CMD_IMPORT) {
            char text[512];snprintf(text,sizeof(text),_("Add the information in %.300s to the Windows registry?"),name);
            if(!c->silent&&c->box&&c->box(c->box_ctx,RE_BOX_QUESTION,text)==0)continue;
            e=import_file(w,name);
        } else if(c->action==RE_CMD_EXPORT)e=export_file(w,name,c->key);
        else if(c->action==RE_CMD_DELETE)e=delete_branch(w,name,0);
        else {failed=1;break;}
        if(e){fprintf(stderr,"regedit: %s: %s\n",name,strerror(errno));failed=1;}
        else if(!c->silent&&c->box)c->box(c->box_ctx,RE_BOX_INFO,_("Windows registry operation completed."));
    }
    /* Flush through the same authorization boundary, including the caller's
     * HKCU mapping. Each operation still has normal Reg* partial-write semantics. */
    if(!failed)for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++) {
        if(!(w->touched&(1u<<i)))continue;
        if(rpc(w,W32R_FLUSH,0x80000000u+i,NULL,NULL,0,0,0,NULL,0)){failed=1;break;}
    }
    re_windows_destroy(w);return failed;
}
/* The Windows view provides key browsing and import/export/delete against
 * those same hives; the existing full native editor is unchanged. */
enum { WW_PATH=200,WW_OPEN,WW_UP,WW_KEYS,WW_FILE,WW_IMPORT,WW_EXPORT,WW_DELETE,WW_STATUS };
static void clear_rows(struct re_windows *w)
{
    for(unsigned i=0;i<w->count;i++)free(w->keys[i]);
    free(w->rows);free(w->keys);w->rows=NULL;w->keys=NULL;w->count=0;
}
static int add_row(struct re_windows *w,const char *key,const char *value)
{
    struct du_item *rows=realloc(w->rows,(w->count+1)*sizeof(*rows));if(!rows)return -1;w->rows=rows;
    char **keys=realloc(w->keys,(w->count+1)*sizeof(*keys));if(!keys)return -1;w->keys=keys;
    keys[w->count]=strdup(key);if(!keys[w->count])return -1;
    struct du_item *r=&rows[w->count++];memset(r,0,sizeof(*r));r->text[0]=keys[w->count-1];
    if(value){r->text[1]=strdup(value);if(!r->text[1])return -1;}
    return 0;
}
static void view_free_rows(struct re_windows *w)
{ for(unsigned i=0;i<w->count;i++)free((void *)w->rows[i].text[1]);clear_rows(w); }
static int refresh(struct re_windows *w)
{
    view_free_rows(w);struct du_widget *list=du_get(w->ui,WW_KEYS);list->items=NULL;list->count=0;
    uint32_t h;int r=0;
    if(!w->path[0]) {
        for(unsigned i=0;i<sizeof(roots)/sizeof(*roots);i++) {
            if(i==4)continue; /* HKPD is a provider API, not a stored hive. */
            if(add_row(w,roots[i],NULL)){r=-1;break;}
        }
    } else if(open_key(w,w->path,0,&h))r=-1;
    else {
        for(unsigned i=0;!r;i++) {
            if(rpc(w,W32R_ENUM_KEY,h,NULL,NULL,0,i,0,NULL,0)){if(errno!=ENOENT)r=-1;break;}
            r=add_row(w,(char *)w->output+sizeof(*w->reply),NULL);
        }
        for(unsigned i=0;!r;i++) {
            if(rpc(w,W32R_ENUM_VALUE,h,NULL,NULL,0,i,0,NULL,0)){if(errno!=ENOENT)r=-1;break;}
            char name[W32R_NAME],value[128];memcpy(name,w->output+sizeof(*w->reply),w->reply->name_bytes+1);
            snprintf(value,sizeof(value),_("type %u, %u bytes"),w->reply->type,w->reply->data_bytes);
            r=add_row(w,name,value);
        }
        close_key(w,h);
    }
    list->items=w->rows;list->count=w->count;list->active=list->scroll=0;
    du_set_text(du_get(w->ui,WW_PATH),w->path);
    du_set_text(du_get(w->ui,WW_STATUS),r?strerror(errno):_("Windows registry (current user's hives)"));
    du_invalidate(w->ui,(struct du_rect){0,0,RE_WIDTH,RE_HEIGHT});return r;
}
static void view_event(struct du_ui *ui,const struct du_event *e,void *ctx)
{
    struct re_windows *w=ctx;if(e->type!=DU_EV_ACTIVATE)return;
    if(e->id==WW_OPEN)snprintf(w->path,sizeof(w->path),"%s",du_get(ui,WW_PATH)->text);
    else if(e->id==WW_UP){char *p=strrchr(w->path,'\\');if(p)*p=0;else w->path[0]=0;}
    else if(e->id==WW_KEYS) {
        unsigned i=du_get(ui,WW_KEYS)->active;if(i>=w->count||w->rows[i].text[1])return;
        size_t used=strlen(w->path),n=strlen(w->keys[i]);
        if(used+n+2>sizeof(w->path))return;
        if(used)w->path[used++]='\\';
        memcpy(w->path+used,w->keys[i],n+1);
    } else if(e->id==WW_IMPORT||e->id==WW_EXPORT||e->id==WW_DELETE) {
        const char *name=du_get(ui,WW_FILE)->text;
        int r=e->id==WW_IMPORT?import_file(w,name):e->id==WW_EXPORT?export_file(w,name,w->path):-1;
        if(e->id==WW_DELETE){
            const char *const buttons[]={_("Delete"),_("Cancel")};
            du_message(ui,WW_DELETE+100,_("Delete Windows registry key"),w->path,DU_DLG_ICON_WARNING,buttons,2,1,1);return;
        }
        if(r){du_set_text(du_get(ui,WW_STATUS),strerror(errno));return;}
    } else return;
    refresh(w);
}
static void view_dispatch(struct du_ui *ui,const struct du_event *e,void *ctx)
{
    struct re_windows *w=ctx;
    if(e->type==DU_EV_DIALOG&&e->id==WW_DELETE+100) {
        if(e->index)return;
        if(delete_branch(w,w->path,0)){du_set_text(du_get(ui,WW_STATUS),strerror(errno));return;}
        char *parent=strrchr(w->path,'\\');if(parent)*parent=0;
        refresh(w);return;
    }
    view_event(ui,e,ctx);
}
struct re_windows *re_windows_attach(struct du_ui *ui)
{
    struct re_windows *w=new_client();if(!w)return NULL;
    w->ui=ui;ui->event=view_dispatch;ui->user=w;
    du_add(ui,DU_EDIT,WW_PATH,(struct du_rect){8,8,452,23},"");
    du_add(ui,DU_BUTTON,WW_OPEN,(struct du_rect){466,8,70,23},_("Open"));
    du_add(ui,DU_BUTTON,WW_UP,(struct du_rect){542,8,70,23},_("Up"));
    struct du_widget *list=du_add(ui,DU_LISTVIEW,WW_KEYS,(struct du_rect){8,38,604,248},"");
    list->view=DU_DETAILS;list->column_count=2;list->columns[0]=(struct du_column){_("Key / Value"),360,0};list->columns[1]=(struct du_column){_("Data"),240,0};
    du_add(ui,DU_EDIT,WW_FILE,(struct du_rect){8,294,604,23},"");
    du_add(ui,DU_BUTTON,WW_IMPORT,(struct du_rect){8,324,100,23},_("Import file"));
    du_add(ui,DU_BUTTON,WW_EXPORT,(struct du_rect){116,324,100,23},_("Export key"));
    du_add(ui,DU_BUTTON,WW_DELETE,(struct du_rect){224,324,100,23},_("Delete key"));
    du_add(ui,DU_STATUS,WW_STATUS,(struct du_rect){0,358,620,22},"");
    refresh(w);return w;
}
void re_windows_destroy(struct re_windows *w)
{ if(w){view_free_rows(w);reg_remote_close(&w->remote);free(w);} }
