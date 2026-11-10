/* NET USE shares Files/MPR's logon-session mappings. Windows 98 RK ch. 16,
 * ch. 18 and WNetAdd/CancelConnection2. SPDX-License-Identifier: MIT */
extern int ciuki_devctl(int,uint32_t,void *,uint32_t);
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
static int net_use(struct terminal *t,int argc,char **argv)
{
    if(argc<2||strcasecmp(argv[1],"USE"))return -EINVAL;
    struct ciuki_network_mapping *q=calloc(1,sizeof(*q));if(!q)return -ENOMEM;
    int e=0,remove=0,remember=0,force=0;const char *device=0,*target=0,*user=0,*password=0;
    for(int i=2;i<argc;i++) {
        const char *a=argv[i];
        if(!strcasecmp(a,"/DELETE"))remove=1;
        else if(!strcasecmp(a,"/YES"))force=1;
        else if(!strncasecmp(a,"/PERSISTENT:",12)) {
            if(!strcasecmp(a+12,"YES"))remember=1;
            else if(!strcasecmp(a+12,"NO"))remember=0;
            else { e=-EINVAL;break; }
        } else if(!strncasecmp(a,"/USER:",6))user=a+6;
        else if(a[0]=='/') { e=-EINVAL;break; }
        else if(!device)device=a;
        else if(!target)target=a;
        else if(!password)password=a;
        else { e=-EINVAL;break; }
    }
    if(e)goto done;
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
        }if(!e&&device&&!found)e=-ENOENT;goto done;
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
    if(!q->letter&&strcmp(device,"*")) { e=-EINVAL;goto done; }
    if(strlen(target)>=sizeof(q->target)|| (user&&strlen(user)>=sizeof(q->user)) || (password&&strlen(password)>=sizeof(q->password))) { e=-ENAMETOOLONG;goto done; }
    strcpy(q->target,target);if(user)strcpy(q->user,user);if(password)strcpy(q->password,password);
    if(user) {
        char *slash=strchr(q->user,'\\');if(slash) {
            size_t n=(size_t)(slash-q->user);memcpy(q->domain,q->user,n);q->domain[n]=0;
            memmove(q->user,slash+1,strlen(slash+1)+1);
        }
    }
    q->operation=CIUKI_NETWORK_MAP;q->flags=remember?CIUKI_NETWORK_REMEMBER:0;
    if(q->letter)e=use_call(q);
    else for(unsigned drive='C';drive<='Z';drive++) {
        q->letter=drive;if(password)strcpy(q->password,password);e=use_call(q);if(e!=-EEXIST)break;
    }
    if(!e)term_printf(t,_("Drive %c: is connected to %s.\n"),q->letter,q->target);
done:
    use_erase(q,sizeof(*q));free(q);return e;
}
