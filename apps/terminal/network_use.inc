/* NET USE shares Files/MPR's logon-session mappings. Windows 98 RK ch. 16,
 * ch. 18 and WNetAdd/CancelConnection2. SPDX-License-Identifier: MIT */
extern int ciuki_devctl(int,uint32_t,void *,uint32_t);
#include "../libprint/print.h"
static void ip_text(char out[16],uint32_t ip);
static int use_call(struct ciuki_network_mapping *q)
{
    int fd=open("/dev/net",O_RDONLY);if(fd<0)return -errno;
    q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);
    int e=ciuki_devctl(fd,NET_PROVIDER_CONTROL,q,sizeof(*q));int saved=e<0?-errno:0;
    close(fd);return saved;
}
static void use_erase(void *p,size_t n) { volatile unsigned char *v=p;while(n--)*v++=0; }
static int use_letter(const char *s)
{
    unsigned c=(unsigned char)s[0];if(c>='a'&&c<='z')c-=32;
    return c>='A'&&c<='Z'&&s[1]==':'&&!s[2]?(int)c:0;
}
static int use_lpt(const char *s)
{ return s&&(s[0]|32)=='l'&&(s[1]|32)=='p'&&(s[2]|32)=='t'&&s[3]>='1'&&s[3]<='3'&&(!s[4]||(s[4]==':'&&!s[5]))?s[3]-'1':-1; }
/* NET LOGON [user [password]] /DOMAIN:name [/YES] [/SAVEPW:NO] (Windows 98 NET.EXE): validate the user against a
 * Windows NT domain, the check Client for Microsoft Networks makes at logon with "Log on to Windows NT domain"
 * (Resource Kit ch. 16, 18). The domain controllers are found as <domain><1C> (WINS, broadcast, LMHOSTS #DOM), then the
 * user's NTLMv2 session setup to the controller's IPC$ share is the validation, over the same kernel SMB client as
 * NET USE; it is closed at once and nothing is saved. A wrong password is refused with the server's answer; no
 * reachable controller is reported separately, as the Windows 98 logon dialog does. fx-gap61 round 3: the same
 * kernel request (CIUKI_NETWORK_DOMAIN_LOGON) asks the controller for the Windows 9x logon record (RAP
 * NetWkstaUserLogon) and reports the logon script on its NETLOGON share. */
static int net_logon(struct terminal *t,int argc,char **argv)
{
    if(argc<2||strcasecmp(argv[1],"LOGON"))return -EINVAL;
    const char *domain=0,*user=0,*password=0;int e=0;
    for(int i=2;i<argc;i++) {
        const char *a=argv[i];
        if(!strncasecmp(a,"/DOMAIN:",8))domain=a+8;
        else if(!strcasecmp(a,"/YES")||!strcasecmp(a,"/SAVEPW:NO"))continue;
        else if(a[0]=='/') { e=-EINVAL;break; }
        else if(!user)user=a;
        else if(!password)password=a;
        else { e=-EINVAL;break; }
    }
    char name[64]={0},dom[16]={0};
    if(!e && user) {
        const char *slash=strchr(user,'\\');
        if(slash) { size_t n=(size_t)(slash-user);if(!n||n>=sizeof(dom)||domain) e=-EINVAL;else { memcpy(dom,user,n);domain=dom;user=slash+1; } }
    }
    if(!e && (!user||!*user||!domain||!*domain||strlen(user)>=sizeof(name)||strlen(domain)>15||(password&&!strcmp(password,"?")))) e=-EINVAL;
    if(e==-EINVAL) { term_write(t,_("The syntax of this command is:\n\nNET LOGON user [password] /DOMAIN:name [/YES] [/SAVEPW:NO]\n"));return e; }
    if(e) return e;
    uint32_t address=0;
    if(ciuki_netbios_resolve(domain,0x1c,&address)||!address) { term_write(t,_("No domain server was available to validate your password.\n"));return -ENETUNREACH; }
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q));if(!q)return -ENOMEM;
    char ip[16];ip_text(ip,address);
    const char *station=getenv("COMPUTERNAME");if(!station||!*station||strlen(station)>15)station="CIUKIOS";
    int n=snprintf(q->target,sizeof(q->target),"\\\\%s",ip);
    if(n>=0&&(size_t)n+2+strlen(station)<sizeof(q->target))memcpy(q->target+n+1,station,strlen(station)+1);else n=-1;
    if(n<0||(size_t)n>=sizeof(q->target)||strlen(user)>=sizeof(q->user)||strlen(domain)>=sizeof(q->domain)||(password&&strlen(password)>=sizeof(q->password))) { use_erase(q,sizeof(*q));free(q);return -ENAMETOOLONG; }
    strcpy(q->user,user);strcpy(q->domain,domain);if(password)strcpy(q->password,password);
    q->operation=CIUKI_NETWORK_DOMAIN_LOGON;q->letter=0;q->flags=0;
    e=use_call(q);use_erase(q->password,sizeof(q->password));
    if(!e) {   /* the kernel kept no connection: the validation and the logon record used a session of their own */
        term_printf(t,_("The domain controller %s has validated the logon of %s in the domain %s.\n"),ip,user,domain);
        q->target[sizeof(q->target)-1]=0;
        if(q->target[0])term_printf(t,_("Logon script: %s\n"),q->target);
    } else if(e==-EACCES) term_write(t,_("The domain password you supplied is not correct.\n"));
    else term_write(t,_("No domain server was available to validate your password.\n"));
    use_erase(q,sizeof(*q));free(q);return e;
}
static int net_use(struct terminal *t,int argc,char **argv)
{
    if(argc<2||strcasecmp(argv[1],"USE"))return -EINVAL;
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q));if(!q)return -ENOMEM;
    int e=0,remove=0,remember=0,force=0,save=1;const char *device=0,*target=0,*user=0,*password=0;
    for(int i=2;i<argc;i++) {
        const char *a=argv[i];
        if(!strcasecmp(a,"/DELETE"))remove=1;
        else if(!strcasecmp(a,"/YES"))force=1;
        else if(!strncasecmp(a,"/PERSISTENT:",12)) {
            if(!strcasecmp(a+12,"YES"))remember=1;
            else if(!strcasecmp(a+12,"NO"))remember=0;
            else { e=-EINVAL;break; }
        } else if(!strncasecmp(a,"/USER:",6))user=a+6;
        else if(!strcasecmp(a,"/SAVEPW:NO"))save=0;
        else if(!strcasecmp(a,"/SAVEPW:YES"))save=1;
        else if(a[0]=='/') { e=-EINVAL;break; }
        else if(!device)device=a;
        else if(!target)target=a;
        else if(!password)password=a;
        else { e=-EINVAL;break; }
    }
    if(e)goto done;
    int port=use_lpt(device);
    if(port>=0 && (!target || remove)) {
        char remote[CP_PATH];
        if(target||user||password){e=-EINVAL;goto done;}
        if(cp_capture_target(NULL,(unsigned)port,remote)){e=-errno;goto done;}
        if(remove){if(cp_capture_set(NULL,(unsigned)port,CP_PRINTERS))e=-errno;else term_write(t,_("The network connection was deleted.\n"));}
        else term_printf(t,"LPT%u:  %s\n",(unsigned)port+1,remote);   /* l10n-ignore: device name and UNC path, no words */
        goto done;
    }
    if(!device || (!target&&!remove)) {
        int drive=device?use_letter(device):0;if(device&&!drive) { e=-EINVAL;goto done; }
        term_write(t,_("Status        Local  Remote\n"));unsigned found=0;
        for(unsigned i=0;i<26;i++) {
            memset(q,0,sizeof(*q));q->operation=CIUKI_NETWORK_ENUM;q->index=i;
            e=use_call(q);if(e==-ENOENT) { e=0;break; }if(e)break;
            if(drive&&q->letter!=(unsigned)drive)continue;
            char local[3]={(char)q->letter,':',0};if(!q->letter)local[0]=0;
            term_printf(t,"%-13s %-6s %s%s\n",q->connected?"OK":_("Disconnected"),local,q->target,
                q->flags&CIUKI_NETWORK_REMEMBER?_(" (persistent)"):"");found++;
        }
        if(!device&&!e)for(unsigned p=0;p<3;p++){char remote[CP_PATH];if(!cp_capture_target(NULL,p,remote))term_printf(t,"%-13s LPT%u:  %s\n","OK",p+1,remote);}
        if(!e&&device&&!found)e=-ENOENT;goto done;
    }
    if(remove) {
        if(target||user||password) { e=-EINVAL;goto done; }
        q->operation=CIUKI_NETWORK_DISCONNECT;q->flags=CIUKI_NETWORK_REMEMBER|(force?CIUKI_NETWORK_FORCE:0);
        q->letter=(unsigned)use_letter(device);
        if(!q->letter) {
            if(strlen(device)>=sizeof(q->target)) { e=-ENAMETOOLONG;goto done; }strcpy(q->target,device);
        }e=use_call(q);if(!e)term_write(t,_("The network connection was deleted.\n"));goto done;
    }
    q->letter=(unsigned)use_letter(device);
    if(!q->letter&&port<0&&strcmp(device,"*")) { e=-EINVAL;goto done; }
    if(strlen(target)>=sizeof(q->target)|| (user&&strlen(user)>=sizeof(q->user)) || (password&&strlen(password)>=sizeof(q->password))) { e=-ENAMETOOLONG;goto done; }
    strcpy(q->target,target);if(user)strcpy(q->user,user);if(password&&strcmp(password,"*"))strcpy(q->password,password);
    if(user) {
        char *slash=strchr(q->user,'\\');if(slash) {
            size_t n=(size_t)(slash-q->user);memcpy(q->domain,q->user,n);q->domain[n]=0;
            memmove(q->user,slash+1,strlen(slash+1)+1);
        }
    }
    q->operation=CIUKI_NETWORK_MAP;q->flags=port>=0?CIUKI_NETWORK_PRINT:remember?CIUKI_NETWORK_REMEMBER:0;
    if(password&&!strcmp(password,"*")){e=term_network_password(t,q->password,sizeof(q->password));if(e)goto done;}
    if(save)q->flags|=CIUKI_NETWORK_SAVE_PASSWORD;
    if(q->letter||port>=0)e=use_call(q);
    else for(unsigned drive='C';drive<='Z';drive++) {
        q->letter=drive;if(password&&strcmp(password,"*"))strcpy(q->password,password);e=use_call(q);if(e!=-EEXIST)break;
    }
    /* A refused password can be retried; EOF/Cancel never becomes an empty
     * password. The input helper masks it in Terminal and in the console. */
    while(e==-EACCES && !t->interrupted && !t->quit){
        term_write(t,_("The network password is not correct.\n"));
        e=term_network_password(t,q->password,sizeof(q->password));if(e)break;
        e=use_call(q);
    }
    if(port>=0 && (e==0||e==-EEXIST)){
        e=cp_capture_connect(NULL,(unsigned)port,target)?-errno:0;
        if(!e)term_printf(t,_("LPT%u: is connected to %s.\n"),(unsigned)port+1,target);
    }else if(!e)term_printf(t,_("Drive %c: is connected to %s.\n"),q->letter,q->target);
done:
    use_erase(q,sizeof(*q));free(q);return e;
}
