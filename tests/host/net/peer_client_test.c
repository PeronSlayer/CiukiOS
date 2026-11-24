/* fx-peerqual: the CiukiOS network client against an INDEPENDENT peer (Samba
 * smbd/nmbd from the host distribution) in an isolated network namespace,
 * driven by tests/host/net/test_peerqual.py.
 *
 * Production code on the CiukiOS side: the MPR DLL entry points
 * (sdk/win32/mpr, W32_HOST_MODEL: only the /dev/net device call is a direct
 * router call, as in tests/host/net/mpr_test.c), the session network router
 * and password list (src/kernel/fs/network_provider.c), the registered SMB
 * provider (network_smb.c), the SMB1 wire client (apps/files/smb_client.c),
 * the print spooler and its network print provider (apps/libprint/print.c,
 * netprint.c), and the NBNS question/answer codec (network_name.h,
 * sdk/libciuki/name_wire.h).
 *
 * Harness code: the TCP/UDP transport below. It follows the kernel transport
 * (src/kernel/net/network_tcp.c open_tcp/netbios_name) over Linux sockets
 * instead of lwIP: IPv4 literal or NBNS name (h-node: WINS, then broadcast),
 * direct-hosted TCP 445 first, then RFC 1002 TCP 139 with a session request.
 * The capture entry point stands in for gdi32's CiukiCapturePrinterPortA
 * with the native capture record (cp_capture_connect), and "LPT1 output" is
 * the spooler job the DOS VM capture submits for the captured printer.
 *
 * Usage: peer-client <case> ; environment PEER_SERVER (NetBIOS name),
 * PEER_WINS, PEER_BCAST, PEER_PORTS ("445,139" or "139"), PEER_NTLM ("1"
 * selects NTLMv1: no random source), PEER_WORK (scratch folder).
 * SPDX-License-Identifier: MIT */
#include "../../../sdk/win32/mpr/internal.h"
#include "../../../src/kernel/fs/network_smb.h"
#include "../../../apps/libprint/print.h"
#include "../../../apps/libprint/provider.h"
#include "../../../apps/libprint/netprint.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CHECK(x) do { if(!(x)) { fprintf(stderr,"%s:%d: CHECK failed: %s\n",__FILE__,__LINE__,#x); exit(1); } } while(0)
#define CHECKE(e,x) do { int got_=(x); if(got_!=(e)) { fprintf(stderr,"%s:%d: %s returned %d, expected %d\n",__FILE__,__LINE__,#x,got_,(e)); exit(1); } } while(0)

void *fs_contig_alloc(size_t n) { return calloc(1,n); }
void fs_contig_free(void *p,size_t n) { (void)n; free(p); }

static const char *env(const char *name,const char *fallback) { const char *v=getenv(name); return v&&*v ? v : fallback; }

/* ---- harness transport: tests/host/net/peer_transport.c ---------------- */
int peer_open(void *,const struct smb_path *,struct smb_io *,void **);
void peer_close(void *,void *);
int peer_random(void *,void *,size_t);
int peer_nbns(const char *,unsigned,uint32_t *,int *);
void peer_format(uint32_t,char [16]);
extern unsigned peer_by_wins,peer_by_broadcast,peer_sessions_139,peer_sessions_445;
static struct np_smb_transport transport={0,peer_open,peer_close,NULL,peer_random};

/* ---- router, password list storage and spooler backend ------------------ */
static struct np_router router;
static struct np_identity who={1000,7};
static struct np_cached stored[NP_CACHE]; static unsigned stored_count,list_saves; /* the user's password list file */
static int save_cache(void *ctx,struct np_identity id,const struct np_cached *list,unsigned n)
{ (void)ctx; CHECK(id.uid==who.uid); memcpy(stored,list,n*sizeof(*list)); stored_count=n; list_saves++; return 0; }
static void start(void)
{
    np_init(&router,(struct np_host){.save_cache=save_cache});
    CHECK(!np_smb_register(&router,&transport));
}
static uint64_t position[NP_HANDLES];
static int router_open(void *ctx,const char *target)
{ (void)ctx; struct np_info info; int h=np_open(&router,who,target,O_WRONLY|O_CREAT|O_TRUNC,&info);
  if(h<0) { errno=-h; return -1; } position[(unsigned)h%NP_HANDLES]=0; return h; }
static int router_write(void *ctx,int h,const void *data,size_t n)
{ (void)ctx; int k=np_io(&router,who,h,position[(unsigned)h%NP_HANDLES],(void *)data,(unsigned)n,true);
  if(k<0) { errno=-k; return -1; } position[(unsigned)h%NP_HANDLES]+=(unsigned)k; return k; }
static int router_close(void *ctx,int h) { (void)ctx; int e=np_close(&router,who,h); if(e) { errno=-e; return -1; } return 0; }
static void router_abort(void *ctx,int h,const char *target,int lost)
{ (void)ctx; if(!lost) (void)np_cancel_name(&router,who,target,NP_FORCE); (void)np_close(&router,who,h); }
static const struct cp_net_backend backend={NULL,router_open,router_write,router_close,router_abort};

/* ---- MPR host model (as tests/host/net/mpr_test.c) ---------------------- */
static DWORD last_error;
static unsigned heaps,dialogs,dialog_attempts,dialog_refusals;
static const char *typed[4]; static int typed_save;
HANDLE W32API GetProcessHeap(void) { return (HANDLE)(uintptr_t)1; }
void *W32API HeapAlloc(HANDLE h,DWORD flags,DWORD n) { (void)h; CHECK(flags==8); void *p=calloc(1,n); if(p) heaps++; return p; }
BOOL W32API HeapFree(HANDLE h,DWORD flags,void *p) { (void)h; (void)flags; if(p) heaps--; free(p); return 1; }
void W32API Sleep(DWORD n) { (void)n; }
void W32API SetLastError(DWORD e) { last_error=e; }
DWORD W32API GetLastError(void) { return last_error; }
void w32_diag(const char *a,const char *b,const char *c) { (void)a; (void)b; (void)c; }
BOOL W32API GetUserNameA(char *out,DWORD *n) { if(*n<6) { *n=6; return 0; } strcpy(out,"ciuki"); *n=6; return 1; }
BOOL W32API GetUserNameW(WCHAR *out,DWORD *n) { const char *s="ciuki"; if(*n<6) { *n=6; return 0; } for(unsigned i=0;i<6;i++) out[i]=(WCHAR)s[i]; *n=6; return 1; }
extern DWORD mpr_test_error(int);
static const char *spool_root(void) { static char p[CP_PATH]; snprintf(p,sizeof(p),"%s/client-spool",env("PEER_WORK",".")); return p; }
/* gdi32 CiukiCapturePrinterPortA/CiukiPrinterPortCaptureA over the native
 * capture record that NET USE LPTn: and the DOS VM capture share. */
static BOOL W32API capture_port(const char *local,const char *remote)
{
    unsigned port=(unsigned)(local[3]-'1'); CHECK(port<3);
    if(!remote) return !cp_capture_set(spool_root(),port,CP_PRINTERS);
    if(cp_capture_connect(spool_root(),port,remote)) { last_error=67; return 0; } return 1;
}
static BOOL W32API port_capture(const char *local,char *remote,DWORD capacity)
{
    unsigned port=(unsigned)(local[3]-'1'); char target[CP_PATH]; CHECK(port<3);
    if(cp_capture_target(spool_root(),port,target) || strlen(target)>=capacity) { last_error=2250; return 0; }
    strcpy(remote,target); return 1;
}
HANDLE W32API LoadLibraryA(const char *name) { CHECK(!strcmp(name,"gdi32.dll")); return (HANDLE)(uintptr_t)9; }
void *W32API GetProcAddress(HANDLE h,const char *name)
{ CHECK(h==(HANDLE)(uintptr_t)9); return !strcmp(name,"CiukiCapturePrinterPortA") ? (void *)capture_port :
      !strcmp(name,"CiukiPrinterPortCaptureA") ? (void *)port_capture : 0; }
DWORD mpr_dialog(HWND h,BOOL disconnect,const NETRESOURCEA *r,DWORD flags) { (void)h; (void)disconnect; (void)r; (void)flags; return ~0u; }
DWORD mpr_restore_dialog(HWND h,const NETRESOURCEA *r,DWORD flags,const char *user) { (void)user; return mpr_dialog(h,0,r,flags); }
/* The Enter Network Password sheet's contract (sdk/win32/mpr/dialog.c): each
 * OK calls mpr_add_connection with the typed password and the "Save this
 * password in your password list" box; a refusal (5/86) keeps the sheet open
 * for another try; Cancel answers 1223. The typed passwords are the user. */
DWORD mpr_password_dialog(HWND h,const NETRESOURCEA *r,DWORD flags,const char *user)
{
    (void)h; dialogs++; DWORD e=1223;
    for(unsigned i=0;i<4 && typed[i];i++) {
        dialog_attempts++;
        e=mpr_add_connection(r,typed[i],user,flags&~(DWORD)(CONNECT_INTERACTIVE|CONNECT_PROMPT),typed_save);
        if(e!=5 && e!=86) return e;
        dialog_refusals++;
    }
    return e==5||e==86 ? 1223 : e;
}
DWORD mpr_control(struct ciuki_network_mapping *q)
{
    struct np_mapping m={.letter=q->letter,.flags=q->flags}; bool connected=false; int e;
    memcpy(m.target,q->target,sizeof(m.target)); memcpy(m.user,q->user,sizeof(m.user)); memcpy(m.domain,q->domain,sizeof(m.domain));
    switch(q->operation) {
    case CIUKI_NETWORK_MAP: e=np_map(&router,who,&m,q->password); break;
    case CIUKI_NETWORK_RECONNECT: e=np_reconnect_ex(&router,who,q->letter,q->password,q->flags&CIUKI_NETWORK_SAVE_PASSWORD); break;
    case CIUKI_NETWORK_DISCONNECT: e=q->letter ? np_disconnect(&router,who,q->letter,q->flags) : np_cancel_name(&router,who,q->target,q->flags); break;
    case CIUKI_NETWORK_ENUM: e=np_query_resource(&router,who,q->index,&m,&connected); break;
    case CIUKI_NETWORK_CACHE_SET: e=np_cache_set(&router,who,q->target,q->index,q->user,q->domain,q->password); break;
    case CIUKI_NETWORK_CACHE_REMOVE: e=np_cache_forget(&router,who,q->target,q->index); break;
    default: e=-EOPNOTSUPP; break;
    }
    if(!e && q->operation==CIUKI_NETWORK_ENUM) {
        q->letter=m.letter; q->flags=m.flags; q->connected=connected;
        strcpy(q->target,m.target); strcpy(q->user,m.user); strcpy(q->domain,m.domain);
    }
    memset(q->password,0,sizeof(q->password)); return mpr_test_error(e);
}
DWORD mpr_cache_get(struct ciuki_network_mapping *q)
{
    int e;
    if(q->operation==CIUKI_NETWORK_CACHE_GET) { char secret[128]; e=np_cache_get(&router,who,q->target,q->index,secret); if(!e) memcpy(q->password,secret,128); }
    else { struct np_cached c; e=np_cache_query(&router,who,q->index,q->letter,&c);
        if(!e) { strcpy(q->target,c.resource); strcpy(q->user,c.user); memcpy(q->password,c.password,128); q->index=c.type; } }
    return mpr_test_error(e);
}

/* ---- helpers ------------------------------------------------------------ */
static char unc_buffer[4][NP_PATH]; static unsigned unc_next;
static const char *unc(const char *share,const char *rest)
{
    char *out=unc_buffer[unc_next++%4];
    snprintf(out,NP_PATH,"\\\\%s\\%s%s",env("PEER_SERVER","SAMBAPEER"),share,rest?rest:""); return out;
}
static void pattern(unsigned char *p,size_t n,unsigned seed)
{ for(size_t i=0;i<n;i++) p[i]=(unsigned char)((i*131u+(i>>7)+seed)&255u); }
static int listed(void *ctx,const char *name,const struct np_info *info)
{ (void)info; const char **want=ctx; if(!strcasecmp(name,want[0])) want[1]=name; return 0; }
static unsigned share_count; static char share_names[32][64];
static int share(void *ctx,const char *name,const struct np_info *info)
{ (void)ctx; (void)info; if(share_count<32) snprintf(share_names[share_count++],64,"%s",name); return 0; }
static int has_share(const char *name)
{ for(unsigned i=0;i<share_count;i++) if(!strcasecmp(share_names[i],name)) return 1; return 0; }
static void write_file(const char *path,const unsigned char *data,size_t n,unsigned chunk)
{
    struct np_info info; int h=np_open(&router,who,path,O_WRONLY|O_CREAT|O_TRUNC,&info); CHECK(h>0);
    for(size_t at=0;at<n;) { unsigned k=(unsigned)(n-at<chunk ? n-at : chunk);
        int w=np_io(&router,who,h,at,(void *)(data+at),k,true); CHECK(w>0); at+=(size_t)w; }
    CHECKE(0,np_close(&router,who,h));
}
static void read_compare(const char *path,const unsigned char *data,size_t n)
{
    struct np_info info; int h=np_open(&router,who,path,O_RDONLY,&info); CHECK(h>0); CHECK(info.size==n);
    unsigned char *got=malloc(n+1); CHECK(got);
    for(size_t at=0;at<n;) { int r=np_io(&router,who,h,at,got+at,(unsigned)(n-at>16384 ? 16384 : n-at),false); CHECK(r>0); at+=(size_t)r; }
    CHECK(!memcmp(got,data,n)); free(got); CHECKE(0,np_close(&router,who,h));
}
static struct np_mapping mapping(unsigned letter,const char *target,unsigned flags)
{ struct np_mapping m={.letter=letter,.flags=flags}; snprintf(m.target,sizeof(m.target),"%s",target); strcpy(m.user,"ciuki"); return m; }

/* ---- cases -------------------------------------------------------------- */
/* NW-12 client: Client for Microsoft Networks file I/O on a user-level server. */
static int case_files(void)
{
    start(); struct np_mapping z=mapping('Z',unc("files",0),0);
    CHECKE(0,np_map(&router,who,&z,env("PEER_PASSWORD","Secret1")));
    printf("PASS NW-12 map Z: %s as ciuki (%s, port %s, resolved by %s)\n",z.target,getenv("PEER_NTLM") ? "NTLMv1" : "NTLMv2",
           peer_sessions_139 ? "139" : "445",peer_by_wins ? "WINS" : peer_by_broadcast ? "broadcast" : "address");
    static unsigned char data[70000],samba[64];
    pattern(data,sizeof(data),7);
    CHECKE(0,np_mutate(&router,who,0,"Z:\\Dir",0,0));
    write_file("Z:\\Dir\\Long File Name.bin",data,sizeof(data),16384);
    read_compare("Z:\\Dir\\Long File Name.bin",data,sizeof(data));
    const char *want[2]={"Long File Name.bin",0}; CHECKE(0,np_list(&router,who,"Z:\\Dir",listed,want)); CHECK(want[1]);
    struct np_info info; CHECKE(0,np_stat(&router,who,"Z:\\Dir\\Long File Name.bin",&info)); CHECK(info.size==sizeof(data));
    printf("PASS NW-12 long-name create/write/read/list/stat of %zu bytes in 16 KiB requests (alias %s)\n",sizeof(data),info.alias[0]?info.alias:"-");
    CHECKE(0,np_mutate(&router,who,3,"Z:\\Dir\\Long File Name.bin","Z:\\Dir\\renamed.bin",0));
    struct np_info times={.modified=1000000000,.set=NP_SET_MODIFIED};
    CHECKE(0,np_mutate(&router,who,4,"Z:\\Dir\\renamed.bin",0,&times));
    CHECKE(0,np_stat(&router,who,"Z:\\Dir\\renamed.bin",&info)); CHECK(info.modified==1000000000);
    int h=np_open(&router,who,"Z:\\Dir\\renamed.bin",O_RDWR,&info),g; CHECK(h>0);
    CHECKE(0,np_truncate(&router,who,h,1234));
    CHECKE(0,np_lock_ex(&router,who,h,0,100,true,false));
    g=np_open(&router,who,"Z:\\Dir\\renamed.bin",O_RDWR,&info); CHECK(g>0);
    int conflict=np_lock_ex(&router,who,g,50,10,true,false); CHECK(conflict<0);
    CHECKE(0,np_lock_ex(&router,who,h,0,100,true,true));
    CHECKE(0,np_lock_ex(&router,who,g,50,10,true,false)); CHECKE(0,np_lock_ex(&router,who,g,50,10,true,true));
    CHECKE(0,np_close(&router,who,g)); CHECKE(0,np_close(&router,who,h));
    CHECKE(0,np_stat(&router,who,"Z:\\Dir\\renamed.bin",&info)); CHECK(info.size==1234);
    printf("PASS NW-12 rename, set write time, truncate, byte-range lock conflict (%d) and release across two handles\n",conflict);
    struct np_volume v; CHECKE(0,np_volume(&router,who,"Z:\\",&v)); CHECK(v.total>0 && v.free_bytes<=v.total);
    printf("PASS NW-12 volume query: %llu of %llu bytes free\n",(unsigned long long)v.free_bytes,(unsigned long long)v.total);
    /* Witness files: Samba's disk holds what the client wrote; the client
     * reads what Samba's side placed there. */
    pattern(data,4096,11); write_file("Z:\\from-ciukios.bin",data,4096,4096);
    pattern(samba,sizeof(samba),3); read_compare("Z:\\from-samba.bin",samba,sizeof(samba));
    CHECKE(0,np_mutate(&router,who,1,"Z:\\Dir\\renamed.bin",0,0)); CHECKE(0,np_mutate(&router,who,2,"Z:\\Dir",0,0));
    CHECK(np_stat(&router,who,"Z:\\Dir",&info)==-ENOENT);
    CHECKE(0,np_disconnect(&router,who,'Z',0)); np_destroy(&router);
    puts("PASS NW-12 cross-witness files written/read, delete and remove directory, disconnect");
    return 0;
}
/* NW-12 password prompt, password list reuse, ACL refusal on a live tree. */
static int case_passwords(void)
{
    start();
    NETRESOURCEA disk={.dwType=RESOURCETYPE_DISK,.lpLocalName="Z:",.lpRemoteName=(char *)unc("files",0)};
    typed[0]="wrong-password"; typed[1]="Secret1"; typed_save=1;
    CHECKE(0,(int)WNetAddConnection3A((HWND)(uintptr_t)7,&disk,NULL,"ciuki",CONNECT_INTERACTIVE));
    CHECK(dialogs==1 && dialog_attempts==2 && dialog_refusals==1);
    struct np_cached entry; CHECKE(0,np_cache_query(&router,who,0,NP_CACHE_NETWORK,&entry));
    CHECK(!strcasecmp(entry.resource,unc("files",0)) && !strcmp(entry.user,"ciuki") && !entry.password[0]);
    CHECK(np_cache_query(&router,who,1,NP_CACHE_ANY,&entry)==-ENOENT && stored_count==1 && list_saves>=1 && !strcmp(stored[0].password,"Secret1"));
    puts("PASS NW-12 CONNECT_INTERACTIVE: server refusal opens the password sheet, a wrong password is refused and kept out of the list, the accepted saved one is listed");
    /* A refusal on a live connection is an access check, not a new prompt. */
    NETRESOURCEA ro={.dwType=RESOURCETYPE_DISK,.lpLocalName="Y:",.lpRemoteName=(char *)unc("readonly",0)};
    typed[0]=0;
    CHECKE(0,(int)WNetAddConnection3A((HWND)(uintptr_t)7,&ro,NULL,"ciuki",CONNECT_INTERACTIVE)); CHECK(dialogs==1);
    struct np_info info; CHECKE(-EACCES,np_open(&router,who,"Y:\\denied.txt",O_WRONLY|O_CREAT|O_TRUNC,&info));
    CHECKE(0,np_stat(&router,who,"Y:\\from-samba.bin",&info)); CHECK(info.size==64);
    puts("PASS NW-12 second share on the same server reuses the session credentials without a prompt; a read-only ACL refusal returns EACCES and the tree stays usable");
    CHECKE(0,(int)WNetCancelConnection2A("Y:",0,1)); CHECKE(0,(int)WNetCancelConnection2A("Z:",0,1));
    /* Password list reuse after disconnect: no prompt, no password given. */
    CHECKE(0,(int)WNetAddConnection3A((HWND)(uintptr_t)7,&disk,NULL,"ciuki",CONNECT_INTERACTIVE)); CHECK(dialogs==1);
    CHECKE(0,(int)WNetCancelConnection2A("Z:",0,1));
    puts("PASS NW-12 reconnecting after disconnect takes the password from the password list (no sheet)");
    /* Logoff wipes the list from memory; the next logon unlocks the stored list. */
    unsigned saved=stored_count; struct np_cached copy[NP_CACHE]; memcpy(copy,stored,sizeof(copy));
    np_logoff(&router,who); CHECK(np_cache_query(&router,who,0,NP_CACHE_ANY,&entry)==-ENOENT);
    who.session++; CHECKE(0,np_cache_unlock(&router,who,copy,saved));
    CHECKE(0,(int)WNetAddConnection3A((HWND)(uintptr_t)7,&disk,NULL,"ciuki",CONNECT_INTERACTIVE)); CHECK(dialogs==1);
    CHECKE(0,(int)WNetCancelConnection2A("Z:",0,1));
    puts("PASS NW-12 logoff wipes the list; the restored list at the next logon connects without a prompt (Quick Logon / password caching)");
    /* Printer: same password list, printer resource type kept. */
    /* The list is keyed by resource (Resource Kit ch. 18): a printer share
     * prompts once, its saved entry then serves later connections. */
    NETRESOURCEA lp={.dwType=RESOURCETYPE_PRINT,.lpRemoteName=(char *)unc("lp",0)};
    typed[0]="Secret1"; typed[1]=0; typed_save=1;
    CHECKE(0,(int)WNetAddConnection3A((HWND)(uintptr_t)7,&lp,NULL,"ciuki",CONNECT_INTERACTIVE)); CHECK(dialogs==2);
    CHECKE(0,(int)WNetCancelConnection2A(unc("lp",0),0,1)); typed[0]=0;
    CHECKE(0,(int)WNetAddConnection3A((HWND)(uintptr_t)7,&lp,NULL,"ciuki",CONNECT_INTERACTIVE)); CHECK(dialogs==2);
    CHECK(np_cache_query(&router,who,1,NP_CACHE_NETWORK,&entry)==0 && !strcasecmp(entry.resource,unc("lp",0)));
    CHECKE(0,(int)WNetCancelConnection2A(unc("lp",0),0,1));
    np_destroy(&router); CHECK(!heaps);
    puts("PASS NW-12 device-less printer connection: one prompt saves \\\\SAMBAPEER\\LP in the password list, the next connection uses it");
    return 0;
}
static unsigned char document[9000];
static void spool(const char *title,unsigned printer)
{
    struct cp_page page; cp_page_default(&page); page.copies=1;
    CHECK(cp_submit_raw(spool_root(),printer,title,document,sizeof(document),&page,NULL)>0);
    unsigned ids[CP_JOBS]; int rounds=0;
    while(cp_job_ids(spool_root(),ids)>0 && rounds++<200) CHECK(cp_service_step(spool_root())>=0);
    CHECKE(0,cp_job_ids(spool_root(),ids));
}
/* NW-12 printing: spooler -> network print provider -> router -> Samba, and
 * Capture Printer Port (LPT1) with the shared capture record. */
static int case_print(void)
{
    start(); cp_network_backend(&backend); CHECKE(0,cp_init(spool_root()));
    for(unsigned i=0;i<sizeof(document);i++) document[i]=(unsigned char)(i*131u+(i>>7)); /* includes 0x00, 0x1a, CR, LF */
    struct np_mapping lp=mapping(0,unc("lp",0),NP_PRINT|NP_SAVE_PASSWORD);
    CHECKE(-EACCES,np_map(&router,who,&lp,"wrong"));
    CHECKE(0,np_map(&router,who,&lp,"Secret1"));
    unsigned printer; CHECKE(0,cp_add_printer(spool_root(),"Laser on SAMBAPEER",unc("lp",0),CP_TEXT,&printer));
    spool("CiukiOS RAW job",printer);
    puts("PASS NW-12 spooler job delivered to the Samba printer share through the network print provider");
    /* Capture Printer Port: MPR LPT1 -> capture record -> DOS-mode LPT1 output. */
    NETRESOURCEA port={.dwType=RESOURCETYPE_PRINT,.lpLocalName="LPT1",.lpRemoteName=(char *)unc("lp",0)};
    CHECKE(0,(int)WNetAddConnection2A(&port,NULL,"ciuki",0));
    char remote[NP_PATH]; DWORD n=sizeof(remote); CHECKE(0,(int)WNetGetConnectionA("LPT1",remote,&n)); CHECK(!strcasecmp(remote,unc("lp",0)));
    unsigned captured; CHECKE(0,cp_capture_get(spool_root(),0,&captured)); CHECK(captured==printer);
    for(unsigned i=0;i<sizeof(document);i++) document[i]=(unsigned char)(255u-(i*7u&255u));
    spool("LPT1",captured);
    CHECKE(0,(int)WNetCancelConnection2A("LPT1",0,1)); CHECK(cp_capture_get(spool_root(),0,&captured) || captured==CP_PRINTERS);
    cp_network_abandon(); np_destroy(&router);
    puts("PASS NW-12 NET USE LPT1 / Capture Printer Port: captured LPT1 output reaches the Samba printer as RAW data; ending the capture clears the record");
    return 0;
}
/* NW-12 Network Neighborhood: RAP NetShareEnum on IPC$ of the Samba server. */
static int case_shares(void)
{
    start(); struct np_mapping ipc=mapping(0,unc("IPC$",0),0);
    CHECKE(0,np_map(&router,who,&ipc,"Secret1"));
    CHECKE(0,np_list(&router,who,unc("IPC$",0),share,0));
    CHECK(has_share("files") && has_share("readonly") && has_share("lp"));
    printf("PASS NW-12 RAP share enumeration of SAMBAPEER: %u shares including files, readonly and printer lp\n",share_count);
    CHECKE(0,np_cancel_name(&router,who,unc("IPC$",0),0)); np_destroy(&router); return 0;
}
/* NW-6/NW-13: NetBIOS name resolution with the production NBNS codec. */
static int case_names(void)
{
    uint32_t a=0; int wins=-1; char text[16];
    /* h-node (Resource Kit ch. 18, NetBIOS name resolution): WINS first,
     * broadcast when WINS does not answer with an address. Samba's WINS
     * server answers its own computer name negatively (rcode 3), so the
     * answer here normally comes from the broadcast step. */
    CHECKE(0,peer_nbns(env("PEER_SERVER","SAMBAPEER"),0x20,&a,&wins));
    peer_format(a,text); printf("PASS NW-13 h-node query %s<20> -> %s (answered by %s)\n",env("PEER_SERVER","SAMBAPEER"),text,wins ? "WINS" : "broadcast after the WINS step");
    CHECK(!strcmp(text,env("PEER_EXPECT","10.77.0.2")));
    char *saved=getenv("PEER_WINS") ? strdup(getenv("PEER_WINS")) : 0; unsetenv("PEER_WINS");
    a=0; wins=-1; CHECKE(0,peer_nbns(env("PEER_SERVER","SAMBAPEER"),0x20,&a,&wins)); CHECK(wins==0);
    peer_format(a,text); CHECK(!strcmp(text,env("PEER_EXPECT","10.77.0.2")));
    printf("PASS NW-13 broadcast query (b-node) %s<20> -> %s\n",env("PEER_SERVER","SAMBAPEER"),text);
    CHECK(peer_nbns("NOSUCHPEER",0x20,&a,&wins)==-ENOENT);
    puts("PASS NW-13 an unknown name is not answered (ENOENT after three broadcast tries)");
    if(saved) { setenv("PEER_WINS",saved,1); free(saved); }
    /* The CiukiOS sharing server registered itself with the WINS server. */
    if(getenv("PEER_REGISTERED")) {
        a=0; wins=-1; CHECKE(0,peer_nbns(getenv("PEER_REGISTERED"),0x20,&a,&wins)); CHECK(wins==1);
        peer_format(a,text); CHECK(!strcmp(text,env("PEER_REGISTERED_AT","10.77.0.1")));
        printf("PASS NW-13 WINS answers the CiukiOS server's registered name %s<20> -> %s\n",getenv("PEER_REGISTERED"),text);
    }
    return 0;
}

int main(int argc,char **argv)
{
    setvbuf(stdout,NULL,_IONBF,0);
    if(argc!=2) return 2;
    if(getenv("PEER_NTLM") && !strcmp(getenv("PEER_NTLM"),"1")) transport.random=NULL; /* NTLMv1 / LM-free challenge response */
    if(!strcmp(argv[1],"files")) return case_files();
    if(!strcmp(argv[1],"passwords")) return case_passwords();
    if(!strcmp(argv[1],"print")) return case_print();
    if(!strcmp(argv[1],"shares")) return case_shares();
    if(!strcmp(argv[1],"names")) return case_names();
    return 2;
}
