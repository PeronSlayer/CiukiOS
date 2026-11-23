/* MPR policy belongs to the shared session router; a DLL owns only its
 * enumeration snapshots. No credentials are written here.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "internal.h"
static const char provider[]="Microsoft Windows Network";
void *mpr_alloc(DWORD n) { return HeapAlloc(GetProcessHeap(),8,n); }
void mpr_free(void *p) { if(p)HeapFree(GetProcessHeap(),0,p); }
void mpr_erase(void *p,DWORD n) { volatile uint8_t *b=p;while(n--)*b++=0; }
static DWORD error(int e)
{
    switch(e) {
    case 0:return 0;case -ENOENT:return 2250;case -EEXIST:return 85;
    case -EACCES:case -EPERM:return 5;case -EBUSY:return 2401;
    case -ENOMEM:case -ENFILE:case -EMFILE:return 8;
    case -ENOTCONN:case -ECONNRESET:return 64;case -ETIMEDOUT:return 121;
    case -ENODEV:case -ENXIO:case -ENETUNREACH:case -EHOSTUNREACH:case -ECONNREFUSED:return 53;
    case -EOVERFLOW:return 234;case -EOPNOTSUPP:return 50;case -ENAMETOOLONG:return 206;default:return 87;
    }
}
#ifndef W32_HOST_MODEL
extern int mpr_syscall(DWORD,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
DWORD mpr_control(struct ciuki_network_mapping *q)
{
    q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);
    int fd=mpr_syscall(CIUKI_SYS_OPEN,(uintptr_t)"/dev/net",0,0,0);
    int e=fd<0?fd:mpr_syscall(CIUKI_SYS_DEVCTL,(unsigned)fd,NET_PROVIDER_CONTROL,(uintptr_t)q,sizeof(*q));
    if(fd>=0)(void)mpr_syscall(CIUKI_SYS_CLOSE,(unsigned)fd,0,0,0);
    mpr_erase(q->password,sizeof(q->password));return error(e);
}
/* Password-list reads keep the returned password for the caller. */
DWORD mpr_cache_get(struct ciuki_network_mapping *q)
{
    int fd=mpr_syscall(CIUKI_SYS_OPEN,(uintptr_t)"/dev/net",0,0,0);
    int e=fd<0?fd:mpr_syscall(CIUKI_SYS_DEVCTL,(unsigned)fd,NET_PROVIDER_CONTROL,(uintptr_t)q,sizeof(*q));
    if(fd>=0)(void)mpr_syscall(CIUKI_SYS_CLOSE,(unsigned)fd,0,0,0);
    return error(e);
}
#else
DWORD mpr_test_error(int e) { return error(e); }
#endif
int mpr_wide(const WCHAR *s,char *out,DWORD capacity)
{
    if(!s) { if(capacity)out[0]=0;return 1; }
    DWORD used=0;
    while(*s) {
        unsigned c=*s++,n=c<128?1:c<2048?2:3;
        if(c>=0xd800&&c<=0xdfff)return 0;
        if(n>=capacity-used)return 0;
        if(n==1)out[used++]=(char)c;
        else { out[used++]=(char)((n==2?0xc0:0xe0)|(c>>(6*(n-1))));
            for(unsigned j=n-1;j;j--)out[used++]=(char)(0x80|((c>>(6*(j-1)))&63)); }
    }if(used>=capacity)return 0;out[used]=0;return 1;
}
int mpr_to_utf8(const char *s,char *out,DWORD capacity)
{
    if(!s) { if(capacity)out[0]=0;return 1; }
    WCHAR wide[1040];
    return MultiByteToWideChar(1252,0,s,-1,wide,1040)>0&&mpr_wide(wide,out,capacity);
}
int mpr_from_utf8(const char *s,void *out,DWORD capacity,BOOL wide)
{
    WCHAR w[1040];DWORD used=0;
    while(*s) {
        unsigned c=(uint8_t)*s++,n=0;
        if(c>=0xc2&&c<0xe0) { c&=31;n=1; }
        else if(c>=0xe0&&c<0xf0) { c&=15;n=2; }
        else if(c>=128)return 0;
        for(unsigned i=0;i<n;i++) { unsigned b=(uint8_t)*s++;if((b&0xc0)!=0x80)return 0;c=(c<<6)|(b&63); }
        if((n==1&&c<128)||(n==2&&c<2048)||(c>=0xd800&&c<=0xdfff)||used>=1039)return 0;
        w[used++]=(WCHAR)c;
    }w[used++]=0;
    if(wide) { if(!capacity)return (int)used;if(!out||capacity<used)return 0;w32_copy(out,w,used*2);return (int)used; }
    return WideCharToMultiByte(1252,0,w,-1,out,(int)capacity,0,0);
}
static unsigned letter(const char *s)
{
    if(!s||!s[0]||s[1]!=':'||s[2])return 0;
    unsigned c=(uint8_t)s[0];if(c>='a'&&c<='z')c-=32;return c>='A'&&c<='Z'?c:0;
}
static BOOL equal(const char *a,const char *b)
{
    if(!a||!b)return a==b;
    while(*a&&*b) { unsigned x=(uint8_t)*a++,y=(uint8_t)*b++;
        if(x=='/')x='\\';if(y=='/')y='\\';if(x>='a'&&x<='z')x-=32;if(y>='a'&&y<='z')y-=32;
        if(x!=y)return 0;
    }return !*a&&!*b;
}
static DWORD query(unsigned index,struct ciuki_network_mapping *q)
{ w32_fill(q,0,sizeof(*q));q->operation=CIUKI_NETWORK_ENUM;q->index=index;return mpr_control(q); }
static DWORD interactive(HWND,const NETRESOURCEA *,const char *,const char *,DWORD);
/* fx-bc-net7 round 4: an LPT device redirected to a network printer is
 * Windows 98's Capture Printer Port: WNetAddConnection2 with lpLocalName
 * "LPT1".."LPT3" connects to the print share and captures the port for
 * CiukiDOS-mode programs, WNetCancelConnection2("LPT1") ends the capture,
 * WNetGetConnection and connected enumerations report it. The capture lives
 * in the spooler (gdi32 CiukiCapturePrinterPortA, apps/libprint capture record). */
extern HANDLE W32API LoadLibraryA(const char *);
extern void *W32API GetProcAddress(HANDLE,const char *);
extern DWORD W32API GetLastError(void);
static int lpt(const char *s)
{ return s&&(s[0]|32)=='l'&&(s[1]|32)=='p'&&(s[2]|32)=='t'&&s[3]>='1'&&s[3]<='3'&&(!s[4]||(s[4]==':'&&!s[5])); }
static void *spooler(const char *name) { HANDLE g=LoadLibraryA("gdi32.dll");return g?GetProcAddress(g,name):0; }
static DWORD capture(const char *local,const char *remote)
{
    BOOL (W32API *set)(const char *,const char *)=(BOOL (W32API *)(const char *,const char *))spooler("CiukiCapturePrinterPortA");
    if(!set)return 50;
    if(set(local,remote))return 0;
    DWORD e=GetLastError();return e?e:31;
}
static DWORD captured(const char *local,char *remote,DWORD capacity)
{
    BOOL (W32API *get)(const char *,char *,DWORD)=(BOOL (W32API *)(const char *,char *,DWORD))spooler("CiukiPrinterPortCaptureA");
    if(!get)return 2250;
    if(get(local,remote,capacity))return 0;
    DWORD e=GetLastError();return e?e:2250;
}
/* save: the MPR password box's "Save this password in your password list"
 * (fx-bc-nw4); the kernel keeps the password only once the server accepts it. */
static DWORD add_ex(const NETRESOURCEA *r,const char *password,const char *user,DWORD flags,BOOL save)
{
    if(!r||!r->lpRemoteName)return 487;
    if(r->dwType!=RESOURCETYPE_ANY&&r->dwType!=RESOURCETYPE_DISK&&r->dwType!=RESOURCETYPE_PRINT)return 66;
    /* fx-netprint: a device-less printer connection (\\server\printer).
     * round 4: an LPT device is captured to it (Capture Printer Port). */
    if(r->dwType==RESOURCETYPE_PRINT&&r->lpLocalName&&*r->lpLocalName) {
        if(!lpt(r->lpLocalName))return 1200;
        if(r->lpProvider&&*r->lpProvider&&!equal(r->lpProvider,provider))return 1204;
        NETRESOURCEA share=*r;share.lpLocalName=0;
        DWORD e=add_ex(&share,password,user,flags&~CONNECT_REDIRECT,save);
        return e?e:capture(r->lpLocalName,r->lpRemoteName);
    }
    if(r->dwType==RESOURCETYPE_PRINT&&(flags&CONNECT_REDIRECT))return 1200;
    if(r->lpProvider&&*r->lpProvider&&!equal(r->lpProvider,provider))return 1204;
    if(flags&~(CONNECT_UPDATE_PROFILE|CONNECT_TEMPORARY|CONNECT_INTERACTIVE|CONNECT_PROMPT|CONNECT_REDIRECT|CONNECT_CURRENT_MEDIA))return 1004;
    if(flags&CONNECT_INTERACTIVE)return interactive(0,r,password,user,flags);
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    unsigned drive=letter(r->lpLocalName);DWORD e=0;
    if(r->lpLocalName&&*r->lpLocalName&&!drive)e=1200;
    if(!e&&(!mpr_to_utf8(r->lpRemoteName,q->target,sizeof(q->target))||
       !mpr_to_utf8(password,q->password,sizeof(q->password))||!mpr_to_utf8(user,q->user,sizeof(q->user))))e=206;
    if(!e) {
        /* DOMAIN\\user is split at the MPR boundary, not inside SMB. */
        char *slash=0;for(char *p=q->user;*p;p++)if(*p=='\\') { slash=p;break; }
        if(slash) { DWORD n=(DWORD)(slash-q->user);w32_copy(q->domain,q->user,n);q->domain[n]=0;
            DWORD rest=w32_strlen(slash+1)+1;for(DWORD i=0;i<rest;i++)q->user[i]=slash[1+i]; }
        q->operation=CIUKI_NETWORK_MAP;q->letter=drive;
        if(!drive&&(flags&CONNECT_REDIRECT)) {
            if(r->dwType==RESOURCETYPE_ANY)e=87;
            else for(unsigned d='C';d<='Z';d++) {
                q->letter=d;q->flags=((flags&CONNECT_UPDATE_PROFILE)&&!(flags&CONNECT_TEMPORARY)?CIUKI_NETWORK_REMEMBER:0)|(save?CIUKI_NETWORK_SAVE_PASSWORD:0);
                if(!mpr_to_utf8(password,q->password,sizeof(q->password))) { e=206;break; }
                e=mpr_control(q);if(e!=85)break;
            }
        } else {
            q->flags=(drive&&(flags&CONNECT_UPDATE_PROFILE)&&!(flags&CONNECT_TEMPORARY)?CIUKI_NETWORK_REMEMBER:0)|(save?CIUKI_NETWORK_SAVE_PASSWORD:0);
            if(r->dwType==RESOURCETYPE_PRINT)q->flags|=CIUKI_NETWORK_PRINT;
            e=mpr_control(q);
        }
        if(e==85) {
            struct ciuki_network_mapping *old=mpr_alloc(sizeof(*old));if(!old)e=8;
            else { for(unsigned i=0;i<26;i++) {
                DWORD found=query(i,old);if(found)break;
                if(old->letter==drive&&equal(old->target,q->target)&&equal(old->user,q->user)&&equal(old->domain,q->domain)) {
                    if(old->connected)e=0;
                    else if(drive) {
                        q->operation=CIUKI_NETWORK_RECONNECT;q->connected=0;q->flags=save?CIUKI_NETWORK_SAVE_PASSWORD:0;
                        e=mpr_to_utf8(password,q->password,sizeof(q->password))?mpr_control(q):206;
                    }
                    break;
                }
            }mpr_free(old); }
        }
    }
    mpr_erase(q,sizeof(*q));mpr_free(q);return e;
}
static DWORD add(const NETRESOURCEA *r,const char *password,const char *user,DWORD flags)
{ return add_ex(r,password,user,flags,0); }
DWORD mpr_add_connection(const NETRESOURCEA *r,const char *password,const char *user,DWORD flags,BOOL save)
{ return flags&CONNECT_INTERACTIVE?87:add_ex(r,password,user,flags,save); }
DWORD W32API WNetAddConnection2A(const NETRESOURCEA *r,const char *p,const char *u,DWORD f) { return add(r,p,u,f); }
static int convert_resource(const NETRESOURCEW *w,NETRESOURCEA *a,char *strings)
{
    if(!w)return 0;
    a->dwScope=w->dwScope;a->dwType=w->dwType;a->dwDisplayType=w->dwDisplayType;a->dwUsage=w->dwUsage;
    const WCHAR *in[]={w->lpLocalName,w->lpRemoteName,w->lpComment,w->lpProvider};
    char **out[]={&a->lpLocalName,&a->lpRemoteName,&a->lpComment,&a->lpProvider};
    /* W wrappers convert to ACP because A's contract is ACP; reject any
     * lossy conversion, then A converts ACP to the provider's UTF-8. */
    for(unsigned i=0;i<4;i++) {
        *out[i]=in[i]?strings+i*1040:0;if(!in[i])continue;
        BOOL used=0;if(!WideCharToMultiByte(1252,0,in[i],-1,*out[i],1040,0,&used)||used)return 0;
    }return 1;
}
DWORD W32API WNetAddConnection2W(const NETRESOURCEW *r,const WCHAR *p,const WCHAR *u,DWORD flags)
{
    if(!r)return 487;
    char *scratch=mpr_alloc(6*1040);if(!scratch)return 8;NETRESOURCEA a;BOOL used=0;
    DWORD e=convert_resource(r,&a,scratch)?0:87;
    if(!e&&((p&&!WideCharToMultiByte(1252,0,p,-1,scratch+4160,1040,0,&used))||used))e=87;
    if(!e&&((u&&!WideCharToMultiByte(1252,0,u,-1,scratch+5200,1040,0,&used))||used))e=87;
    if(!e)e=add(&a,p?scratch+4160:0,u?scratch+5200:0,flags);
    mpr_erase(scratch,6*1040);mpr_free(scratch);return e;
}
DWORD W32API WNetAddConnectionA(const char *r,const char *p,const char *l)
{ NETRESOURCEA n={.dwType=1,.lpLocalName=(char *)l,.lpRemoteName=(char *)r};return add(&n,p,0,1); }
DWORD W32API WNetAddConnectionW(const WCHAR *r,const WCHAR *p,const WCHAR *l)
{ NETRESOURCEW n={.dwType=1,.lpLocalName=(WCHAR *)l,.lpRemoteName=(WCHAR *)r};return WNetAddConnection2W(&n,p,0,1); }
/* fx-bc-nw3: CONNECT_INTERACTIVE "may interact with the user for
 * authentication": connect with the given or saved credentials first and
 * prompt only when the server refuses them; CONNECT_PROMPT always offers
 * the dialog (Microsoft WNetAddConnection3 documentation). */
static DWORD interactive(HWND h,const NETRESOURCEA *r,const char *p,const char *u,DWORD f)
{
    if(!r||!r->lpRemoteName)return 487;
    if(r->dwType!=RESOURCETYPE_ANY&&r->dwType!=RESOURCETYPE_DISK&&r->dwType!=RESOURCETYPE_PRINT)return 66;
    if(r->lpProvider&&*r->lpProvider&&!equal(r->lpProvider,provider))return 1204;
    if(f&~(CONNECT_UPDATE_PROFILE|CONNECT_TEMPORARY|CONNECT_INTERACTIVE|CONNECT_PROMPT|CONNECT_REDIRECT|CONNECT_CURRENT_MEDIA))return 1004;
    if(f&CONNECT_PROMPT)return mpr_password_dialog(h,r,f,u);
    DWORD e=add(r,p,u,f&~(DWORD)CONNECT_INTERACTIVE);
    return e==5||e==86?mpr_password_dialog(h,r,f,u):e;
}
DWORD W32API WNetAddConnection3A(HWND h,const NETRESOURCEA *r,const char *p,const char *u,DWORD f)
{ return f&CONNECT_INTERACTIVE?interactive(h,r,p,u,f):add(r,p,u,f); }
DWORD W32API WNetAddConnection3W(HWND h,const NETRESOURCEW *r,const WCHAR *p,const WCHAR *u,DWORD f)
{
    if(!(f&CONNECT_INTERACTIVE))return WNetAddConnection2W(r,p,u,f);
    if(!r)return 487;
    char *strings=mpr_alloc(6*1040);if(!strings)return 8;NETRESOURCEA a;BOOL used=0;
    DWORD e=convert_resource(r,&a,strings)?0:87;
    if(!e&&((p&&!WideCharToMultiByte(1252,0,p,-1,strings+4160,1040,0,&used))||used))e=87;
    if(!e&&((u&&!WideCharToMultiByte(1252,0,u,-1,strings+5200,1040,0,&used))||used))e=87;
    if(!e)e=interactive(h,&a,p?strings+4160:0,u?strings+5200:0,f);
    mpr_erase(strings,6*1040);mpr_free(strings);return e;
}
DWORD W32API WNetCancelConnection2A(const char *name,DWORD flags,BOOL force)
{
    if(!name)return 487;if(flags&~CONNECT_UPDATE_PROFILE)return 1004;
    if(lpt(name))return capture(name,0);
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    q->operation=CIUKI_NETWORK_DISCONNECT;q->letter=letter(name);
    DWORD e=!q->letter&&!mpr_to_utf8(name,q->target,sizeof(q->target))?206:0;
    q->flags=(flags&CONNECT_UPDATE_PROFILE?CIUKI_NETWORK_REMEMBER:0)|(force?CIUKI_NETWORK_FORCE:0);
    if(!e)e=mpr_control(q);mpr_free(q);return e;
}
DWORD W32API WNetCancelConnection2W(const WCHAR *name,DWORD f,BOOL force)
{ char text[1040];BOOL used=0;return name&&WideCharToMultiByte(1252,0,name,-1,text,sizeof(text),0,&used)&&!used?WNetCancelConnection2A(text,f,force):87; }
DWORD W32API WNetCancelConnectionA(const char *name,BOOL force) { return WNetCancelConnection2A(name,0,force); }
DWORD W32API WNetCancelConnectionW(const WCHAR *name,BOOL force) { return WNetCancelConnection2W(name,0,force); }
static DWORD connection(const char *local,void *remote,DWORD *count,BOOL wide)
{
    if(lpt(local)) {
        if(!count)return 487;
        char path[1040];DWORD e=captured(local,path,sizeof(path));if(e)return e;
        int n=mpr_from_utf8(path,0,0,wide);if(n<=0)return 87;
        if(!remote||*count<(DWORD)n) { *count=(DWORD)n;return 234; }
        mpr_from_utf8(path,remote,*count,wide);*count=(DWORD)n;return 0;
    }
    unsigned drive=letter(local);if(!drive)return 1200;if(!count)return 487;
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;DWORD e=2250;
    for(unsigned i=0;i<26;i++) {
        e=query(i,q);if(e)break;if(q->letter!=drive) { e=2250;continue; }
        int n=mpr_from_utf8(q->target,0,0,wide);
        if(n<=0)e=87;
        else if(!remote||*count<(DWORD)n) { *count=(DWORD)n;e=234; }
        else { mpr_from_utf8(q->target,remote,*count,wide);*count=(DWORD)n;e=q->connected?0:1201; }
        break;
    }mpr_free(q);return e;
}
DWORD W32API WNetGetConnectionA(const char *local,char *remote,DWORD *n) { return connection(local,remote,n,0); }
/* fx-inst-sysfacts: the remote name of a redirected drive letter for the
 * universal-name and use-connection entry points (surface.c). */
DWORD mpr_drive_remote(char drive,char *remote,DWORD *count)
{ char local[3]={drive,':',0};return connection(local,remote,count,0); }
DWORD W32API WNetGetConnectionW(const WCHAR *local,WCHAR *remote,DWORD *n)
{ char a[6];BOOL used=0;return local&&WideCharToMultiByte(1252,0,local,-1,a,6,0,&used)&&!used?connection(a,remote,n,1):1200; }
struct item { char local[6],remote[1040];DWORD display,usage,type; };
struct enumeration { DWORD token,scope,count,cursor,capacity;struct item *items; };
static DWORD push(struct enumeration *e,const struct item *row)
{
    for(unsigned i=0;i<e->count;i++)if(equal(e->items[i].remote,row->remote)&&equal(e->items[i].local,row->local))return 0;
    if(e->count==e->capacity) {
        DWORD capacity=e->capacity?e->capacity*2:8;if(capacity>2048)return 8;
        struct item *items=mpr_alloc(capacity*sizeof(*items));if(!items)return 8;
        if(e->count)w32_copy(items,e->items,e->count*sizeof(*items));mpr_free(e->items);e->items=items;e->capacity=capacity;
    }e->items[e->count++]=*row;return 0;
}
static struct enumeration *enums[32];
static volatile LONG enum_lock;
static DWORD serial;
static void lock(void) { while(__sync_lock_test_and_set(&enum_lock,1))Sleep(0); }
static void unlock(void) { __sync_lock_release(&enum_lock); }
static struct enumeration *find(HANDLE h)
{ DWORD token=(DWORD)(uintptr_t)h;unsigned slot=token%32;return enums[slot]&&enums[slot]->token==token?enums[slot]:0; }
DWORD W32API WNetOpenEnumA(DWORD scope,DWORD type,DWORD usage,const NETRESOURCEA *resource,HANDLE *out)
{
    if(!out)return 487;*out=0;
    if(scope!=1&&scope!=2&&scope!=3&&scope!=5)return 87;
    if(type>2)return 87;if(usage&~0x1fu)return 87;
    if(resource&&resource->lpProvider&&*resource->lpProvider&&!equal(resource->lpProvider,provider))return 1204;
    struct enumeration *e=mpr_alloc(sizeof(*e));if(!e)return 8;e->scope=scope;
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q) { mpr_free(e);return 8; }
    DWORD result=0;
    const char *container=resource?resource->lpRemoteName:0;
    if((scope==2||scope==5)&&(!container||!*container)) {
        struct item row={.display=6,.usage=2};w32_copy(row.remote,provider,sizeof(provider));
        if(!usage||(usage&2))result=push(e,&row);
    } else if((scope==2||scope==5)&&container&&!equal(container,provider)) {
        for(unsigned i=0;i<2048;i++) {
            w32_fill(q,0,sizeof(*q));q->operation=CIUKI_NETWORK_BROWSE;q->index=i;
            if(!mpr_to_utf8(container,q->target,sizeof(q->target))) { result=206;break; }
            result=mpr_control(q);if(result==2250) { result=0;break; }if(result)break;
            struct item row={.display=3,.usage=1,.type=q->flags&CIUKI_NETWORK_PRINT?2:1};
            if(type&&type!=row.type)continue;if(usage&&!(usage&1))continue;
            w32_copy(row.remote,q->target,w32_strlen(q->target)+1);result=push(e,&row);if(result)break;
        }
    } else for(unsigned i=0;i<26;i++) {
        result=query(i,q);if(result==2250) { result=0;break; }if(result)break;
        if(type==2&&scope!=2&&scope!=5)continue;
        if(scope==1&&!q->connected)continue;if(scope==3&&!(q->flags&CIUKI_NETWORK_REMEMBER))continue;
        struct item row={.display=3,.usage=1,.type=1};
        if(scope==2||scope==5) {
            if(equal(container,provider)) {
                unsigned end=2;while(q->target[end]&&q->target[end]!='\\')end++;
                if(end>=sizeof(row.remote))continue;w32_copy(row.remote,q->target,end);row.remote[end]=0;row.display=2;row.usage=2;row.type=0;
            } else {
                /* Match server container without including its leading share. */
                unsigned end=2;while(q->target[end]&&q->target[end]!='\\')end++;
                char save=q->target[end];q->target[end]=0;BOOL matches=equal(container,q->target);q->target[end]=save;
                if(!matches)continue;w32_copy(row.remote,q->target,w32_strlen(q->target)+1);
            }
            if(usage&&!(usage&row.usage))continue;
        } else {
            w32_copy(row.remote,q->target,w32_strlen(q->target)+1);
            if(q->letter) { row.local[0]=(char)q->letter;row.local[1]=':'; }
        }
        result=push(e,&row);if(result)break;
    }
    /* round 4: captured LPT ports are connected (and remembered) print resources. */
    if(!result&&(scope==1||scope==3)&&(!type||type==2))for(unsigned port=0;port<3&&!result;port++) {
        struct item row={.local={'L','P','T',(char)('1'+port),':',0},.display=3,.usage=1,.type=2};
        if(!captured(row.local,row.remote,sizeof(row.remote)))result=push(e,&row);
    }
    mpr_free(q);
    if(result) { mpr_free(e->items);mpr_free(e);return result; }
    lock();unsigned slot=0;while(slot<32&&enums[slot])slot++;
    if(slot==32||serial>=0x03ffffffu)result=8;
    else { e->token=(++serial)*32+slot;enums[slot]=e;*out=(HANDLE)(uintptr_t)e->token; }
    unlock();if(result) { mpr_free(e->items);mpr_free(e); }return result;
}
DWORD W32API WNetOpenEnumW(DWORD scope,DWORD type,DWORD usage,const NETRESOURCEW *r,HANDLE *out)
{ NETRESOURCEA a;char *s=mpr_alloc(4160);if(!s)return 8;DWORD e=!r?WNetOpenEnumA(scope,type,usage,0,out):
    convert_resource(r,&a,s)?WNetOpenEnumA(scope,type,usage,&a,out):87;mpr_free(s);return e; }
static DWORD enumerate(HANDLE handle,DWORD *count,void *buffer,DWORD *bytes,BOOL wide)
{
    if(!count||!bytes)return 487;if(!*count)return 87;
    lock();struct enumeration *e=find(handle);if(!e) { unlock();return 6; }
    DWORD requested=*count;*count=0;
    if(e->cursor==e->count) { unlock();return 259; }
    DWORD step=wide?2:1,header=wide?sizeof(NETRESOURCEW):sizeof(NETRESOURCEA),used=0,n=0;
    while(n<requested&&e->cursor+n<e->count) {
        struct item *row=&e->items[e->cursor+n];
        int a=mpr_from_utf8(row->remote,0,0,wide),b=mpr_from_utf8(provider,0,0,wide);
        if(a<=0||b<=0) { unlock();return 87; }
        DWORD need=header+(DWORD)(a+b+(row->local[0]?(int)w32_strlen(row->local)+1:0))*step;
        if(!buffer||need>*bytes-used) {
            if(!n) { *bytes=need;unlock();return 234; }break;
        }used+=need;n++;
    }
    char *strings=(char *)buffer+n*header;
    for(DWORD i=0;i<n;i++) {
        struct item *row=&e->items[e->cursor+i];
        NETRESOURCEA a={.dwScope=e->scope,.dwType=row->type,.dwDisplayType=row->display,.dwUsage=row->usage};
        if(row->local[0]) { a.lpLocalName=strings;int k=mpr_from_utf8(row->local,strings,6,wide);strings+=k*step; }
        a.lpRemoteName=strings;int k=mpr_from_utf8(row->remote,strings,1040,wide);strings+=k*step;
        a.lpProvider=strings;k=mpr_from_utf8(provider,strings,1040,wide);strings+=k*step;
        /* Both records have identical pointer/field layout, including on host. */
        w32_copy((char *)buffer+i*header,&a,header);
    }
    e->cursor+=n;*count=n;*bytes=used;unlock();return 0;
}
DWORD W32API WNetEnumResourceA(HANDLE h,DWORD *n,void *b,DWORD *size) { return enumerate(h,n,b,size,0); }
DWORD W32API WNetEnumResourceW(HANDLE h,DWORD *n,void *b,DWORD *size) { return enumerate(h,n,b,size,1); }
DWORD W32API WNetCloseEnum(HANDLE h)
{ lock();struct enumeration *e=find(h);if(!e) { unlock();return 6; }enums[e->token%32]=0;unlock();mpr_free(e->items);mpr_free(e);return 0; }
DWORD W32API WNetConnectionDialog(HWND h,DWORD type)
{ NETRESOURCEA r={.dwType=type};return type==1||type==2?mpr_dialog(h,0,type==2?&r:0,CONNECT_UPDATE_PROFILE):87; }
DWORD W32API WNetDisconnectDialog(HWND h,DWORD type)
{ NETRESOURCEA r={.dwType=type};return type==1||type==2?mpr_dialog(h,1,type==2?&r:0,0):87; }

/* This provider returns system errors directly, never ERROR_EXTENDED_ERROR.
 * There is consequently no provider-specific error to retain in TLS. */
DWORD W32API WNetGetLastErrorA(DWORD *code,char *message,DWORD count,char *name,DWORD names)
{
    if(!code || (count&&!message) || (names&&!name))return 487;
    *code=0;if(count)message[0]=0;if(names)name[0]=0;return 0;
}
DWORD W32API WNetGetLastErrorW(DWORD *code,WCHAR *message,DWORD count,WCHAR *name,DWORD names)
{
    if(!code || (count&&!message) || (names&&!name))return 487;
    *code=0;if(count)message[0]=0;if(names)name[0]=0;return 0;
}
DWORD W32API WNetRestoreConnectionA(HWND parent,const char *device)
{
    unsigned drive=device?letter(device):0;if(device&&!drive)return 1200;
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    DWORD result=0;BOOL found=0;
    for(unsigned i=0;i<26;i++) {
        DWORD e=query(i,q);if(e==2250)break;if(e) { result=e;break; }
        if((drive&&q->letter!=drive) || (!drive&&!(q->flags&CIUKI_NETWORK_REMEMBER)))continue;
        found=1;if(q->connected) { if(drive)break;continue; }
        q->operation=CIUKI_NETWORK_RECONNECT;e=mpr_control(q);
        if(e==5) {
            /* Prompt through the existing masked-password map sheet. */
            char target[1040],user[128],domain[128],account[256],local[3]={(char)q->letter,':',0};
            if(!mpr_from_utf8(q->target,target,sizeof(target),0) ||
               !mpr_from_utf8(q->user,user,sizeof(user),0) ||
               !mpr_from_utf8(q->domain,domain,sizeof(domain),0))e=1113;
            else {
                NETRESOURCEA resource={.dwType=1,.lpLocalName=local,.lpRemoteName=target};
                unsigned at=0;
                if(*domain) { while(domain[at]) { account[at]=domain[at];at++; }account[at++]='\\'; }
                w32_copy(account+at,user,w32_strlen(user)+1);
                e=mpr_restore_dialog(parent,&resource,(q->flags&CIUKI_NETWORK_REMEMBER)?CONNECT_UPDATE_PROFILE:0,account);
                if(e==~0u)e=1223;
            }
        }
        if(e&&!result)result=e;if(drive)break;
    }
    mpr_erase(q,sizeof(*q));mpr_free(q);return !found&&drive?2250:result;
}
DWORD W32API WNetRestoreConnectionW(HWND parent,const WCHAR *device)
{
    char local[4];BOOL used=0;
    if(device&&(!WideCharToMultiByte(1252,0,device,-1,local,sizeof(local),0,&used)||used))return 1200;
    return WNetRestoreConnectionA(parent,device?local:0);
}

/* ---- fx-bc-nw3: Windows 9x password cache over the kernel password list.
 * Resources are counted byte strings (Wine pwcache.c); the kernel keys them
 * by NUL-terminated name, so an embedded NUL is refused. WN_* codes:
 * 0 success, 5 access denied, 87 bad value, 8 out of memory, 1223 cancel
 * (no entry, as Wine reports). */
static DWORD cache_control(unsigned operation,const char *resource,unsigned short n,unsigned type,struct ciuki_network_mapping *q)
{
    w32_fill(q,0,sizeof(*q));
    if(!resource||n>=260)return 87;
    for(unsigned short i=0;i<n;i++) { if(!resource[i])return 87;q->target[i]=resource[i]; }
    q->operation=operation;q->index=type;
    return 0;
}
DWORD W32API WNetCachePassword(char *resource,unsigned short cb,char *password,unsigned short cbp,unsigned char type,unsigned short x)
{
    (void)x;struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    DWORD e=cache_control(CIUKI_NETWORK_CACHE_SET,resource,cb,type,q);
    if(!e&&(!password||cbp>=sizeof(q->password)))e=87;
    if(!e) { for(unsigned short i=0;i<cbp;i++)q->password[i]=password[i];e=mpr_control(q); }
    mpr_erase(q,sizeof(*q));mpr_free(q);return e;
}
DWORD W32API WNetGetCachedPassword(char *resource,unsigned short cb,char *password,unsigned short *cbp,unsigned char type)
{
    if(!password||!cbp)return 87;
    for(unsigned short i=0;i<*cbp;i++)password[i]=0;
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    DWORD e=cache_control(CIUKI_NETWORK_CACHE_GET,resource,cb,type,q);
    if(!e) {
        /* mpr_control erases the password field; read it through the device. */
        q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);
        e=mpr_cache_get(q);
        if(e==2250)e=1223;
        if(!e) { unsigned short n=0;while(n<sizeof(q->password)&&q->password[n])n++;
            if(n>*cbp)e=234;else for(unsigned short i=0;i<n;i++)password[i]=q->password[i];*cbp=n; }
    }
    mpr_erase(q,sizeof(*q));mpr_free(q);return e;
}
DWORD W32API WNetRemoveCachedPassword(char *resource,unsigned short cb,unsigned char type)
{
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    DWORD e=cache_control(CIUKI_NETWORK_CACHE_REMOVE,resource,cb,type,q);
    if(!e)e=mpr_control(q);if(e==2250)e=1223;
    mpr_free(q);return e;
}
DWORD W32API WNetEnumCachedPasswords(char *prefix,unsigned short cb,unsigned char type,ENUMPASSWORDPROC callback,DWORD param)
{
    if(!callback||(cb&&!prefix))return 87;
    struct ciuki_network_mapping *q=mpr_alloc(sizeof(*q));if(!q)return 8;
    PASSWORD_CACHE_ENTRY *entry=mpr_alloc(sizeof(*entry)+260+128);if(!entry) { mpr_free(q);return 8; }
    DWORD e=0;
    for(unsigned i=0;!e;i++) {
        w32_fill(q,0,sizeof(*q));q->operation=CIUKI_NETWORK_CACHE_ENUM;q->index=i;q->letter=type;
        q->version=CIUKI_NETWORK_VERSION;q->size=sizeof(*q);
        DWORD r=mpr_cache_get(q);if(r==2250)break;if(r) { e=r;break; }
        unsigned short n=0,p=0;while(n<259&&q->target[n])n++;while(p<127&&q->password[p])p++;
        if(n<cb)continue;
        int match=1;for(unsigned short j=0;j<cb;j++)if(q->target[j]!=prefix[j])match=0;
        if(!match)continue;
        entry->cbEntry=(unsigned short)(sizeof(*entry)-1+n+p);entry->cbResource=n;entry->cbPassword=p;
        entry->iEntry=(unsigned char)i;entry->nType=(unsigned char)q->index;
        w32_copy(entry->abResource,q->target,n);w32_copy(entry->abResource+n,q->password,p);
        BOOL more=callback(entry,param);
        mpr_erase(entry->abResource,n+p);
        if(!more)break;
    }
    mpr_erase(q,sizeof(*q));mpr_free(q);mpr_free(entry);return e;
}
