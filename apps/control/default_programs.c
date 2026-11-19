/* SPDX-License-Identifier: MIT
 * cpaudit: Default Programs model (default_programs.h). Sources:
 * Microsoft Learn, "Registering Programs with Client Types"
 * (https://learn.microsoft.com/en-us/windows/win32/shell/reg-middleware-apps),
 * "How to Register an Internet Browser or Email Client With the Windows
 * Start Menu" (https://learn.microsoft.com/en-us/windows/win32/shell/start-menu-reg)
 * and "Registering an Application to a URI Scheme"
 * (https://learn.microsoft.com/en-us/previous-versions/windows/internet-explorer/ie-developer/platform-apis/aa767914(v=vs.85)):
 * a client is a subkey of HKLM\Software\Clients\<type> whose default value
 * is its display name and whose shell\open\command starts it; the default
 * value of Software\Clients\<type> names the chosen client, HKCU before HKLM;
 * a URL protocol is HKCR\<scheme> with "URL Protocol" and shell\open\command. */
#include "default_programs.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
static const char *const client_keys[CP_DEFAULT_KINDS]={
    "Software\\Clients\\StartMenuInternet","Software\\Clients\\Mail","Software\\Clients\\Media"};
/* Built-in programs (/Programs, apps/desktop/catalog.h): NetSurf opens Web
 * pages and links (op_url_association's fallback), Music Player the
 * music files of its catalogue entry (wav, mp3, ogg). CiukiOS Mail and News
 * takes no message argument, so it is not a Send To mail client. */
static const struct { unsigned kind; const char *id, *label, *program; } builtins[]={
    {CP_DEFAULT_BROWSER,"NetSurf","NetSurf","/Programs/netsurf"},     /* l10n-ignore: product name */
    {CP_DEFAULT_MEDIA,"Music Player","Music Player","/Programs/music"}};   /* l10n-ignore: client id and catalogue name, translated by the page (desktop catalog) */
static const char *const music_files[]={"music.wav","music.mp3","music.ogg"};   /* l10n-ignore: association probes */
static const char *const url_schemes[]={"http","https"};   /* l10n-ignore: protocol names */
int cp_defaults_program(const char *command,char *out,unsigned cap)
{
    if(!command || !out || !cap)return -EINVAL;
    while(*command==' ' || *command=='\t')command++;
    int quoted=*command=='"';if(quoted)command++;
    unsigned n=0;
    while(*command && (quoted ? *command!='"' : *command!=' ' && *command!='\t')){
        if(n+1>=cap)return -ENAMETOOLONG;
        out[n++]=*command++;
    }
    if(quoted && *command!='"')return -EINVAL;
    out[n]=0;return n ? 0 : -ENOENT;
}
static int same_program(const char *a,const char *b)
{
    if(!*a || !*b)return 0;
    /* C:\X and /X spell one file on drive C (fm_associate accepts both). */
    char x[264],y[264];const char *in[2]={a,b};char *out[2]={x,y};
    for(unsigned k=0;k<2;k++){
        const char *p=in[k];if((p[0]=='C' || p[0]=='c') && p[1]==':')p+=2;
        snprintf(out[k],264,"%s",p);for(char *q=out[k];*q;q++)if(*q=='\\')*q='/';
    }
    return !strcasecmp(x,y);
}
static int safe_id(const char *id)
{ return *id && !strchr(id,'\\') && !strchr(id,'/') && strlen(id)<128; }
static int add_choice(struct cp_defaults_view *v,unsigned kind,const char *id,const char *label,const char *program,unsigned builtin)
{
    for(unsigned i=0;i<v->count[kind];i++)
        if(!strcasecmp(v->choices[kind][i].id,id) || (program[0] && same_program(v->choices[kind][i].program,program)))return (int)i;
    if(v->count[kind]>=CP_DEFAULT_CHOICES)return -ENOSPC;
    struct cp_default_choice *c=&v->choices[kind][v->count[kind]];memset(c,0,sizeof(*c));
    snprintf(c->id,sizeof(c->id),"%s",id);snprintf(c->label,sizeof(c->label),"%s",label && *label ? label : id);
    snprintf(c->program,sizeof(c->program),"%s",program);c->builtin=builtin;
    return (int)v->count[kind]++;
}
/* Clients registered for the machine, then for this user. */
static int read_clients(const struct cp_defaults_ops *o,struct cp_defaults_view *v,unsigned kind)
{
    static const uint32_t roots[]={CP_DEFAULTS_HKLM,CP_DEFAULTS_HKCU};
    for(unsigned r=0;r<2;r++){
        for(unsigned index=0;index<64;index++){
            char id[260],key[512],label[260],command[1024],program[264];
            int e=o->enumerate(o->ctx,roots[r],client_keys[kind],index,id,sizeof(id));
            if(e==-ENOENT || e==-ENOSYS || e==-EPIPE)break;
            if(e)return e;
            if(!safe_id(id))continue;
            snprintf(key,sizeof(key),"%s\\%s",client_keys[kind],id);
            if(o->get(o->ctx,roots[r],key,"",label,sizeof(label)))label[0]=0;
            snprintf(key,sizeof(key),"%s\\%s\\shell\\open\\command",client_keys[kind],id);
            program[0]=0;
            if(!o->get(o->ctx,roots[r],key,"",command,sizeof(command)))(void)cp_defaults_program(command,program,sizeof(program));
            /* A browser or player is started by its command; a mail
             * client may be a MAPI DLL (Send To resolves its key). */
            if(kind!=CP_DEFAULT_MAIL && !program[0])continue;
            int added=add_choice(v,kind,id,label,program,0);
            if(added==-ENOSPC)break;
        }
    }
    return 0;
}
static int current_choice(struct cp_defaults_view *v,unsigned kind,const char *id,const char *program)
{
    for(unsigned i=0;i<v->count[kind];i++){
        const struct cp_default_choice *c=&v->choices[kind][i];
        if((id && *id && !strcasecmp(c->id,id)) || (program && same_program(c->program,program)))return (int)i;
    }
    if((!id || !*id) && (!program || !*program))return -1;
    /* Keep a present association that names no listed program. */
    const char *base=program && *program ? program : id;
    for(const char *p=base;*p;p++)if(*p=='\\' || *p=='/')base=p+1;
    int added=add_choice(v,kind,id && *id ? id : base,base,program ? program : "",0);
    if(added>=0)v->choices[kind][added].current_only=1;
    return added<0 ? -1 : added;
}
static int association_program(const struct cp_defaults_ops *o,const char *extension,char *program,unsigned cap)
{
    char cls[260],key[400],command[1024];program[0]=0;
    int e=o->get(o->ctx,CP_DEFAULTS_HKCR,extension,"",cls,sizeof(cls));
    if(e)return e;
    if(!cls[0] || strchr(cls,'\\') || strchr(cls,'/'))return -ENOENT;
    snprintf(key,sizeof(key),"%s\\shell\\open\\command",cls);
    e=o->get(o->ctx,CP_DEFAULTS_HKCR,key,"",command,sizeof(command));
    return e ? e : cp_defaults_program(command,program,cap);
}
int cp_defaults_read(const struct cp_defaults_ops *o,struct cp_defaults_view *v)
{
    if(!o || !v || !o->get || !o->enumerate)return -EINVAL;
    int results[CP_DEFAULT_KINDS];memcpy(results,v->results,sizeof(results));unsigned applied=v->applied;
    memset(v,0,sizeof(*v));
    if(applied){memcpy(v->results,results,sizeof(results));v->applied=1;}
    for(unsigned i=0;i<sizeof(builtins)/sizeof(*builtins);i++)
        if(!o->exists || o->exists(o->ctx,builtins[i].program)>0)
            (void)add_choice(v,builtins[i].kind,builtins[i].id,builtins[i].label,builtins[i].program,1);
    for(unsigned kind=0;kind<CP_DEFAULT_KINDS;kind++){
        int e=read_clients(o,v,kind);if(e && !v->error)v->error=e;
    }
    char command[1024],program[264],id[260];
    /* Web: the http command; none means NetSurf (op_url_association). */
    int e=o->get(o->ctx,CP_DEFAULTS_HKCR,"http\\shell\\open\\command","",command,sizeof(command));
    if(!e && !cp_defaults_program(command,program,sizeof(program)))v->current[CP_DEFAULT_BROWSER]=current_choice(v,CP_DEFAULT_BROWSER,NULL,program);
    else v->current[CP_DEFAULT_BROWSER]=current_choice(v,CP_DEFAULT_BROWSER,NULL,"/Programs/netsurf");
    if(e && e!=-ENOENT && !v->error)v->error=e;
    /* Mail: the user's client, else the machine's (fm_mail_client order). */
    id[0]=0;
    e=o->get(o->ctx,CP_DEFAULTS_HKCU,client_keys[CP_DEFAULT_MAIL],"",id,sizeof(id));
    if(e || !id[0]){id[0]=0;e=o->get(o->ctx,CP_DEFAULTS_HKLM,client_keys[CP_DEFAULT_MAIL],"",id,sizeof(id));if(e)id[0]=0;}
    v->current[CP_DEFAULT_MAIL]=safe_id(id) ? current_choice(v,CP_DEFAULT_MAIL,id,NULL) : -1;
    /* Music: the .mp3 association; none means the catalogue's Music Player. */
    e=association_program(o,".mp3",program,sizeof(program));
    v->current[CP_DEFAULT_MEDIA]=current_choice(v,CP_DEFAULT_MEDIA,NULL,!e ? program : "/Programs/music");
    return v->error;
}
static void note(int *result,int e){if(e && !*result)*result=e;}
static int apply_one(const struct cp_defaults_ops *o,unsigned kind,const struct cp_default_choice *c)
{
    int result=0;
    /* The associations first: a refused shared write (standard user) is
     * reported, and the per-user record is still kept. */
    if(kind==CP_DEFAULT_BROWSER){
        if(!o->associate)return -ENOSYS;
        note(&result,o->associate(o->ctx,"page.htm",c->program));   /* l10n-ignore: association probe */
        note(&result,o->associate(o->ctx,"page.html",c->program));  /* l10n-ignore: association probe */
        char key[80],value[300];snprintf(value,sizeof(value),"\"%s\" \"%%1\"",c->program);
        for(unsigned i=0;i<2;i++){
            snprintf(key,sizeof(key),"%s\\shell\\open\\command",url_schemes[i]);note(&result,o->set(o->ctx,CP_DEFAULTS_HKCR,key,"",value));
            snprintf(key,sizeof(key),"%s\\shell",url_schemes[i]);note(&result,o->set(o->ctx,CP_DEFAULTS_HKCR,key,"","open"));
            note(&result,o->set(o->ctx,CP_DEFAULTS_HKCR,url_schemes[i],"URL Protocol",""));   /* l10n-ignore: registry value name */
        }
    } else if(kind==CP_DEFAULT_MEDIA){
        if(!o->associate)return -ENOSYS;
        for(unsigned i=0;i<sizeof(music_files)/sizeof(*music_files);i++)note(&result,o->associate(o->ctx,music_files[i],c->program));
    }
    note(&result,o->set(o->ctx,CP_DEFAULTS_HKCU,client_keys[kind],"",c->id));
    return result;
}
int cp_defaults_apply(const struct cp_defaults_ops *o,struct cp_defaults_view *v,const int selected[CP_DEFAULT_KINDS])
{
    if(!o || !v || !selected || !o->set)return -EINVAL;
    int first=0;
    for(unsigned kind=0;kind<CP_DEFAULT_KINDS;kind++){
        int k=selected[kind];
        if(k<0 || (unsigned)k>=v->count[kind] || v->choices[kind][k].current_only || (k==v->current[kind] && kind==CP_DEFAULT_MAIL)){
            v->results[kind]=1;continue;
        }
        if(kind!=CP_DEFAULT_MAIL && !v->choices[kind][k].program[0]){v->results[kind]=-EINVAL;note(&first,-EINVAL);continue;}
        v->results[kind]=apply_one(o,kind,&v->choices[kind][k]);note(&first,v->results[kind]);
    }
    v->applied=1;
    int e=cp_defaults_read(o,v);
    return first ? first : e;
}
