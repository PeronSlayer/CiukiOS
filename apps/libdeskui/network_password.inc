/* Shared native Open/Save password sheet. No SMB waits on the UI thread.
 * SPDX-License-Identifier: MIT */
#if defined(__i386__) || defined(DU_NETWORK_PASSWORD)
#include "job.h"
#include <fcntl.h>
#include <unistd.h>
extern int ciuki_devctl(int,uint32_t,void *,uint32_t);
#define NETWORK_PASSWORD_DIALOG (-9600)
struct network_password {
    struct du_job job;
    struct ciuki_network_mapping request;
    int error;
};
static void network_password_erase(void *p,size_t n)
{ volatile unsigned char *s=p;while(n--)*s++=0; }
static int network_password_control(struct ciuki_network_mapping *q)
{
    q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
    int e=ciuki_devctl(fd,NET_PROVIDER_CONTROL,q,sizeof(*q));int saved=e<0?-errno:0;
    close(fd);return saved;
}
static void network_password_work(void *arg)
{
    struct network_password *s=arg;s->error=network_password_control(&s->request);
    network_password_erase(s->request.password,sizeof(s->request.password));
}
static void network_password_free(void *arg)
{
    struct network_password *s=arg;du_job_finish(&s->job);
    network_password_erase(s,sizeof(*s));free(s);
}
static void network_password_result(struct du_ui *u,int button,const char *text,void *arg)
{
    (void)text;char *path=arg;
    if(!button && (u->dialog.kind==DU_DLG_OPEN||u->dialog.kind==DU_DLG_SAVE)){
        int r=navigate_fill(u,path,0,NULL);
        if(r)du_dialog_alert(u,DU_DLG_ICON_WARNING,NULL,_("The network folder could not be opened."));
    }
}
static int network_password_accept(struct du_ui *u,int button,void *arg)
{
    struct network_password *s=arg;
    if(s->job.started)return 1;
    if(button){network_password_erase(u->dialog.items[7].text,sizeof(u->dialog.items[7].text));return 0;}
    const char *account=u->dialog.items[5].text,*password=u->dialog.items[7].text;
    if(strlen(account)>=sizeof(s->request.user) || strlen(password)>=sizeof(s->request.password))
        return du_dialog_problem(u,DU_DLG_ICON_WARNING,"%s",_("The user name or password is too long."));
    strcpy(s->request.user,account);strcpy(s->request.password,password);
    char *slash=strchr(s->request.user,'\\');
    s->request.domain[0]=0;
    if(slash){size_t n=(size_t)(slash-s->request.user);memcpy(s->request.domain,s->request.user,n);s->request.domain[n]=0;memmove(s->request.user,slash+1,strlen(slash+1)+1);}
    s->request.flags=u->dialog.items[8].value?CIUKI_NETWORK_SAVE_PASSWORD:0;
    network_password_erase(u->dialog.items[7].text,sizeof(u->dialog.items[7].text));
    int e=du_job_start_ui(&s->job,network_password_work,s,u);
    if(e){network_password_erase(s->request.password,sizeof(s->request.password));return du_dialog_problem(u,DU_DLG_ICON_ERROR,"%s",_("Cannot start the network request."));}
    u->dialog.items[0].disabled=u->dialog.items[1].disabled=1;
    du_set_text(&u->dialog.items[9],_("Connecting..."));return 1;
}
static int network_password_busy(const struct du_ui *u)
{ return u->dialog.id==NETWORK_PASSWORD_DIALOG && u->dialog.state && ((const struct network_password *)u->dialog.state)->job.started; }
static void network_password_tick(struct du_ui *u)
{
    if(!network_password_busy(u))return;
    struct network_password *s=u->dialog.state;if(!du_job_ready(&s->job))return;
    du_job_finish(&s->job);
    if(!s->error){du_dialog_finish(u,0,"");return;}
    u->dialog.items[0].disabled=u->dialog.items[1].disabled=0;u->dialog.focus=7;
    du_set_text(&u->dialog.items[9],s->error==-EACCES?_("The network password is not correct. Try again."):
        _("The network connection failed. Check the computer and share name."));dialog_damage(u);
}
static int network_password_same(const char *a,const char *b)
{
    while(*a&&*b){unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;if(x=='/')x='\\';if(y=='/')y='\\';
        if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;if(x!=y)return 0;}
    return !*a&&!*b;
}
static int network_password_prompt(struct du_ui *u,const char *path)
{
    if(u->dialog.kind!=DU_DLG_OPEN && u->dialog.kind!=DU_DLG_SAVE)return 0;
    struct network_password *s=calloc(1,sizeof(*s));if(!s)return 0;
    struct ciuki_network_mapping *q=&s->request;
    unsigned letter=0;char root[1040]={0};
    if(!strncmp(path,"/mnt/",5)&&path[5]&&(!path[6]||path[6]=='/'))letter=(unsigned char)path[5];
    if(letter>='a'&&letter<='z')letter-=32;
    if(path[0]=='/'&&path[1]=='/'){
        unsigned n=2;root[0]=root[1]='\\';unsigned parts=0;
        for(;path[n]&&n+1<sizeof(root);n++){if(path[n]=='/'&&++parts==2)break;root[n]=path[n]=='/'?'\\':path[n];}
        if(!parts||root[n-1]=='\\'){free(s);return 0;}root[n]=0;
    }
    if(!letter&&!root[0]){free(s);return 0;}
    unsigned operation=CIUKI_NETWORK_MAP;
    for(unsigned i=0;i<26;i++){
        memset(q,0,sizeof(*q));q->operation=CIUKI_NETWORK_ENUM;q->index=i;
        int e=network_password_control(q);if(e)break;
        if((letter&&q->letter==letter)||(!letter&&network_password_same(q->target,root))){
            if(q->connected){network_password_free(s);return 0;} /* a live file ACL refusal */
            if(letter)operation=CIUKI_NETWORK_RECONNECT;
            break;
        }
    }
    if(letter && (q->letter!=letter || !q->target[0])){network_password_free(s);return 0;}
    if(!letter){memset(q,0,sizeof(*q));strcpy(q->target,root);}
    q->operation=operation;q->letter=letter;
    char *retry=FILE_STATE(&u->dialog)->network_retry;
    if(strlen(path)>=DU_TEXT_MAX){network_password_free(s);return 0;}strcpy(retry,path);
    du_dialog_nest(u);
    const char *buttons[]={_("OK"),_("Cancel")};
    if(du_form_dialog(u,NETWORK_PASSWORD_DIALOG,_("Enter Network Password"),q->target,500,256,buttons,2,1)){
        du_dialog_unpark(u);network_password_free(s);return 0;
    }
    u->dialog.state=s;u->dialog.free_state=network_password_free;u->dialog.accept=network_password_accept;u->dialog.accept_ctx=s;
    u->dialog.on_result=network_password_result;u->dialog.result_ctx=retry;
    du_property_control(u,4,DU_LABEL,0,(struct du_rect){14,66,94,22},_("User name:"));
    du_property_control(u,5,DU_EDIT,9601,(struct du_rect){112,66,370,23},q->user);
    du_property_control(u,6,DU_LABEL,0,(struct du_rect){14,98,94,22},_("Password:"));
    du_property_control(u,7,DU_EDIT,9602,(struct du_rect){112,98,370,23},"")->secret=1;
    du_property_control(u,8,DU_CHECKBOX,9603,(struct du_rect){14,136,468,23},_("Save this password in your password list"))->value=1;
    du_property_control(u,9,DU_LABEL,0,(struct du_rect){14,164,468,36},"");u->dialog.focus=7;return 1;
}
#else
static void network_password_tick(struct du_ui *u){(void)u;}
static int network_password_busy(const struct du_ui *u){(void)u;return 0;}
static int network_password_prompt(struct du_ui *u,const char *path){(void)u;(void)path;return 0;}
#endif
