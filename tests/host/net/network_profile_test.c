/* Production MPR profile backend over a real in-memory FAT16 volume.
 * SMB is the independently encoded authored wire peer. SPDX-License-Identifier: MIT */
#define FD_TABLE_STACK_TEST 1
#include "../proc/files_test.c"
#include "smb_peer.h"
#include "../../../src/kernel/fs/network_smb.h"
#include "../../../src/kernel/fs/network_runtime.c"
void fs_assert_io_unlocked(void);
static struct peer profile_peer;
static unsigned profile_opens,profile_closes;
static uint8_t profile_disk[8192*512];
static int profile_read(struct blkdev *dev,uint64_t at,uint32_t n,void *p)
{ (void)dev; fs_assert_io_unlocked(); CHECK(at+n<=8192); memcpy(p,profile_disk+at*512,n*512); return 0; }
static int profile_write(struct blkdev *dev,uint64_t at,uint32_t n,const void *p)
{ (void)dev; fs_assert_io_unlocked(); CHECK(at+n<=8192); memcpy(profile_disk+at*512,p,n*512); return 0; }
static int profile_flush(struct blkdev *dev) { (void)dev;fs_assert_io_unlocked();return 0; }
static int profile_connect(void *ctx,const struct smb_path *path,struct smb_io *io,void **owner)
{ (void)ctx; CHECK(!strcmp(path->server,"SERVER")); profile_opens++; *owner=&profile_peer; *io=(struct smb_io){&profile_peer,send_bytes,recv_bytes}; return 0; }
static void profile_disconnect(void *ctx,void *owner) { (void)ctx;CHECK(owner==&profile_peer);profile_closes++; }
struct np_smb_transport network_tcp_transport={0,profile_connect,profile_disconnect,0,0};
static struct security_subject *profile_subject(struct ciuki_security_profile profile)
{
    struct ciuki_credential c={.version=1,.size=64,.uid=profile.uid,.flags=CIUKI_CRED_INTERACTIVE};
    uint32_t id;CHECK(!session_reserve(&c,&profile,&id));
    struct security_subject *s=kzalloc(sizeof(*s));CHECK(s);s->refs=1;s->live=true;
    s->session=session_find(id);s->session->refs++;s->credential=s->session->credential;return s;
}
static void profile_logoff(struct security_subject *s)
{
    uint32_t id=s->credential.session_id,state;
    network_session_end(id); CHECK(!security_session_end(id,true,&state) && state==CIUKI_SECURITY_SESSION_DEAD);
    security_subject_put(s);
}
/* fx-pointprint c23: the password list sealed with the session key (pwl_crypt.c) on the real FAT volume. */
static struct np_identity bind_key(struct security_subject *s,unsigned attempt,int fill)
{
    struct np_identity id={s->credential.uid,s->credential.session_id};
    struct ciuki_network_logon q={.uid=id.uid,.attempt_lo=attempt};strcpy(q.user,"u");strcpy(q.password,"p");
    CHECK(!np_logon_prepare(vfs.network,&q));
    if(fill>=0) { struct ciuki_network_logon k={.uid=id.uid,.attempt_lo=attempt,.length=CIUKI_NETWORK_LOGON_KEY_BYTES,.operation=CIUKI_NETWORK_LOGON_KEY};
        memset(k.data,fill,32);CHECK(!np_logon_key(vfs.network,&k)); }
    CHECK(!np_logon_bind(vfs.network,id,&q));return id;
}
static int cache_op(struct security_subject *s,unsigned operation,const char *resource,const char *password,char got[128])
{
    struct ciuki_network_mapping q={.version=1,.size=sizeof(q),.operation=operation,.index=0x4E};
    strcpy(q.target,resource);if(password)strcpy(q.password,password);strcpy(q.user,"nwuser");
    int e=network_mapping_control(&vfs,s,&q);if(!e && got)memcpy(got,q.password,128);return e;
}
static size_t pwl_read(struct vfs_table *t,const char *path,uint8_t *buf,size_t cap)
{
    int h=vfs_open(t,path,VFS_READ,VFS_DENY_NONE,0);if(h<0)return 0;
    size_t got=0;CHECK(!vfs_read(t,h,buf,cap,&got));CHECK(!vfs_close(t,h));return got;
}
static bool contains(const uint8_t *p,size_t n,const char *needle)
{ size_t k=strlen(needle);for(size_t i=0;i+k<=n;i++)if(!memcmp(p+i,needle,k))return true;return false; }
/* fx-pointprint c25: crash points of the journalled re-key on the real FAT volume. */
static unsigned crash_attempt=200;
static void pwl_file(struct vfs_table *t,uint32_t uid,enum pwl_kind kind,char path[64]){CHECK(!pwl_path(uid,path,64,kind,"C:"));(void)t;}
static bool pwl_exists(struct vfs_table *t,uint32_t uid,enum pwl_kind kind)
{ char p[64];pwl_file(t,uid,kind,p);int h=vfs_open(t,p,VFS_READ,VFS_DENY_NONE,0);if(h<0)return false;CHECK(!vfs_close(t,h));return true; }
static void pwl_remove_all(struct vfs_table *t,uint32_t uid)
{ char p[64];for(enum pwl_kind k=PWL_KIND_FILE;k<=PWL_KIND_JOURNAL;k++){pwl_file(t,uid,k,p);(void)vfs_delete(t,p);} }
static void pwl_put(struct vfs_table *t,uint32_t uid,enum pwl_kind kind,const uint8_t *data,size_t n)
{ char p[64];pwl_file(t,uid,kind,p);int h=vfs_open(t,p,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);CHECK(h>=0);size_t w=0;CHECK(!vfs_write(t,h,data,n,&w) && w==n);CHECK(!vfs_commit(t,h));CHECK(!vfs_close(t,h)); }
/* one logon with key `fill`: read `resource` (GET, *error) or store `value` under it (SET, got unused), then log off */
static int crash_logon(struct ciuki_security_profile profile,int fill,const char *resource,const char *value,char got[128])
{
    struct security_subject *s=profile_subject(profile);bind_key(s,crash_attempt++,fill);CHECK(!network_session_restore(&vfs,s));
    int e=value ? cache_op(s,CIUKI_NETWORK_CACHE_SET,resource,value,0) : cache_op(s,CIUKI_NETWORK_CACHE_GET,resource,0,got);
    profile_logoff(s);return e;
}
static void crash_points(struct vfs_table *t,struct ciuki_security_profile profile)
{
    uint8_t k1[32],k2[32],*cur=malloc(8192),*jr=malloc(8192),*after=malloc(8192);CHECK(cur && jr && after);memset(k1,0x61,32);memset(k2,0x62,32);
    char got[128],pl[64],jl[64];size_t ncur,njr,nafter;pwl_file(t,1000,PWL_KIND_FILE,pl);pwl_file(t,1000,PWL_KIND_JOURNAL,jl);
    #define FRESH() do{pwl_remove_all(t,1000);CHECK(!crash_logon(profile,0x61,"NWNP32\\A","alpha",0));CHECK(pwl_exists(t,1000,PWL_KIND_FILE) && !pwl_exists(t,1000,PWL_KIND_JOURNAL));}while(0)
    /* no list: PREPARE writes no journal, COMMIT and ABANDON are quiet */
    pwl_remove_all(t,1000);
    CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2) && !pwl_exists(t,1000,PWL_KIND_JOURNAL) && !network_pwl_rekey(&vfs,1000,k1,k2) && !network_pwl_rekey_abandon(&vfs,1000));
    CHECK(!pwl_exists(t,1000,PWL_KIND_FILE) && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    CHECK(network_pwl_rekey_prepare(&vfs,0,k1,k2)==-EINVAL && network_pwl_rekey_abandon(&vfs,0)==-EINVAL);
    /* PREPARE only seals a copy under the new key: the list itself is byte for byte what it was */
    FRESH();ncur=pwl_read(t,pl,cur,8192);
    CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));njr=pwl_read(t,jl,jr,8192);nafter=pwl_read(t,pl,after,8192);
    CHECK(njr==ncur && !memcmp(jr,"PWL2",4) && !contains(jr,njr,"alpha") && memcmp(jr,cur,ncur) && nafter==ncur && !memcmp(after,cur,ncur));
    /* crash point 1: the password was not committed (key stays k1): the list opens, the stale journal is removed, the list is unchanged */
    CHECK(!crash_logon(profile,0x61,"NWNP32\\A",0,got) && !strcmp(got,"alpha") && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    nafter=pwl_read(t,pl,after,8192);CHECK(nafter==ncur && !memcmp(after,cur,ncur));
    /* crash point 2: the verifier was committed but COMMIT never came (key is k2): the journal becomes the list, once and for good */
    FRESH();ncur=pwl_read(t,pl,cur,8192);CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));njr=pwl_read(t,jl,jr,8192);
    CHECK(!crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha") && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    nafter=pwl_read(t,pl,after,8192);CHECK(nafter==njr && !memcmp(after,jr,njr));
    CHECK(!crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha") && crash_logon(profile,0x61,"NWNP32\\A",0,got)==-ENOENT);
    /* crash point 3: the whole change: PREPARE, COMMIT; the journal is retired, k2 reads, k1 does not */
    FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2) && !network_pwl_rekey(&vfs,1000,k1,k2) && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    CHECK(!network_pwl_rekey(&vfs,1000,k1,k2) && !pwl_exists(t,1000,PWL_KIND_JOURNAL));                        /* a repeated COMMIT changes nothing */
    CHECK(!crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha") && crash_logon(profile,0x61,"NWNP32\\A",0,got)==-ENOENT);
    /* crash point 4: COMMIT rewrote the list but did not retire the journal (key k2): the list opens, the journal is removed */
    FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));njr=pwl_read(t,jl,jr,8192);CHECK(!network_pwl_rekey(&vfs,1000,k1,k2));pwl_put(t,1000,PWL_KIND_JOURNAL,jr,njr);
    CHECK(!crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha") && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    /* a live session's save between PREPARE and COMMIT is kept by COMMIT (the list is re-sealed from its current content, not from the journal) */
    FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));CHECK(!crash_logon(profile,0x61,"NWNP32\\B","beta",0));   /* removes the journal as stale; also saves under k1 */
    CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));
    {   struct security_subject *s=profile_subject(profile);struct np_identity id=bind_key(s,crash_attempt++,0x61);CHECK(!network_session_restore(&vfs,s));
        CHECK(!cache_op(s,CIUKI_NETWORK_CACHE_SET,"NWNP32\\C","gamma",0));                                    /* after PREPARE, before COMMIT */
        {uint8_t live[32];CHECK(!network_pwl_rekey(&vfs,1000,k1,k2) && !np_session_key(vfs.network,id,live) && !memcmp(live,k2,32));}
        CHECK(!cache_op(s,CIUKI_NETWORK_CACHE_GET,"NWNP32\\C",0,got) && !strcmp(got,"gamma"));profile_logoff(s); }
    CHECK(!crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha") && !crash_logon(profile,0x62,"NWNP32\\C",0,got) && !strcmp(got,"gamma") && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    /* ABANDON removes the journal and leaves the list */
    FRESH();ncur=pwl_read(t,pl,cur,8192);CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2) && pwl_exists(t,1000,PWL_KIND_JOURNAL) && !network_pwl_rekey_abandon(&vfs,1000));
    nafter=pwl_read(t,pl,after,8192);CHECK(!pwl_exists(t,1000,PWL_KIND_JOURNAL) && nafter==ncur && !memcmp(after,cur,ncur) && !network_pwl_rekey_abandon(&vfs,1000));
    /* PREPARE twice: the second journal replaces the first (another new key) and is the one k3 would find */
    {   uint8_t k3[32];memset(k3,0x63,32);FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2) && !network_pwl_rekey_prepare(&vfs,1000,k1,k3));
        CHECK(crash_logon(profile,0x62,"NWNP32\\A",0,got)==-ENOENT && !pwl_exists(t,1000,PWL_KIND_JOURNAL));   /* k2 is nobody's: list and journal unreadable, journal removed */
        CHECK(!crash_logon(profile,0x61,"NWNP32\\A",0,got));                                                  /* the list itself was never touched */ }
    /* a stale temporary file of a write that stopped (PWL<uid>.NEW) is neither read nor in the way */
    FRESH();{uint8_t junk[40];memset(junk,0xA5,sizeof(junk));pwl_put(t,1000,PWL_KIND_TEMP,junk,sizeof(junk));}
    CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2) && !network_pwl_rekey(&vfs,1000,k1,k2) && !crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha"));
    /* a torn journal (the second half of the sealed bytes is missing) with the verifier committed: the list is lost, nothing crashes, the next save works */
    FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));njr=pwl_read(t,jl,jr,8192);pwl_put(t,1000,PWL_KIND_JOURNAL,jr,njr/2);
    CHECK(crash_logon(profile,0x62,"NWNP32\\A",0,got)==-ENOENT && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    CHECK(!crash_logon(profile,0x62,"NWNP32\\Z","zeta",0) && !crash_logon(profile,0x62,"NWNP32\\Z",0,got) && !strcmp(got,"zeta"));
    /* a flipped bit in the journal, the same */
    FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));njr=pwl_read(t,jl,jr,8192);jr[PWL_HEADER_BYTES+3]^=1;pwl_put(t,1000,PWL_KIND_JOURNAL,jr,njr);
    CHECK(crash_logon(profile,0x62,"NWNP32\\A",0,got)==-ENOENT && !pwl_exists(t,1000,PWL_KIND_JOURNAL));
    /* a journal and no list at all (the list file was lost) under the committed key: recovered */
    FRESH();CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2));{char p[64];pwl_file(t,1000,PWL_KIND_FILE,p);CHECK(!vfs_delete(t,p));}
    CHECK(!crash_logon(profile,0x62,"NWNP32\\A",0,got) && !strcmp(got,"alpha"));
    /* another user's files are never touched: uid 1001 keeps its list and journal */
    FRESH();{uint8_t other[16];memset(other,7,sizeof(other));pwl_put(t,1001,PWL_KIND_FILE,other,sizeof(other));pwl_put(t,1001,PWL_KIND_JOURNAL,other,sizeof(other));}
    CHECK(!network_pwl_rekey_prepare(&vfs,1000,k1,k2) && !network_pwl_rekey(&vfs,1000,k1,k2) && !network_pwl_rekey_abandon(&vfs,1000));
    CHECK(pwl_exists(t,1001,PWL_KIND_FILE) && pwl_exists(t,1001,PWL_KIND_JOURNAL));pwl_remove_all(t,1001);
    #undef FRESH
    pwl_remove_all(t,1000);free(cur);free(jr);free(after);(void)njr;
}
int main(void)
{
    ram=calloc(HOST_PAGES,PAGE_SIZE);CHECK(ram);controller.state=T_RUNNING;g_current=&controller;proc_init();
    uint8_t *b=profile_disk;b[0]=0xeb;b[1]=0x3c;b[2]=0x90;memcpy(b+3,"CIUKINP ",8);
    fs_wr16(b+11,512);b[13]=1;fs_wr16(b+14,1);b[16]=2;fs_wr16(b+17,512);fs_wr16(b+19,8192);b[21]=0xf8;fs_wr16(b+22,32);
    b[38]=0x29;fs_wr32(b+39,0x490049);memcpy(b+43,"CIUKINET   ",11);memcpy(b+54,"FAT16   ",8);b[510]=0x55;b[511]=0xaa;
    for(unsigned i=0;i<2;i++) { fs_wr16(b+(1+i*32)*512,0xfff8);fs_wr16(b+(1+i*32)*512+2,0xffff); }
    struct blkdev dev={.read=profile_read,.write=profile_write,.flush=profile_flush,.capacity=8192,.sector_size=512,.write_cache_state=BLKDEV_CACHE_ENABLED};
    CHECK(!cache_init(&cache,65536));CHECK(!fat_mount(&volumes[0],&cache,&dev,0,8192,true));vfs_init(&vfs);CHECK(!vfs_attach(&vfs,2,&volumes[0]));
    CHECK(!files_attach(&vfs,&space));struct vfs_table *t=calloc(1,sizeof(*t));CHECK(t);CHECK(!vfs_table_init(&vfs,t,2));
    int mk=vfs_mkdir(t,"C:/Windows",0);if(mk)fprintf(stderr,"profile mkdir errno=%d readonly=%d first=%u\n",mk,volumes[0].readonly,volumes[0].root);CHECK(!mk);CHECK(!vfs_mkdir(t,"C:/Windows/Profiles",0));CHECK(!vfs_mkdir(t,"C:/Windows/Profiles/u000003e8",0));
    CHECK(!vfs_mkdir(t,"C:/Windows/Profiles/u000003e9",0));
    struct ciuki_security_profile profile={.version=1,.size=112,.uid=1000,.path="/Windows/Profiles/u000003e8"};profile.path_bytes=(unsigned)strlen(profile.path)+1;
    struct security_subject *one=profile_subject(profile);CHECK(!network_runtime_init(&vfs));CHECK(!network_session_restore(&vfs,one));
    profile_peer.security=3;profile_peer.caps=4|8|16|64|512;profile_peer.directory=1;
    struct ciuki_network_mapping q={.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_MAP,.flags=CIUKI_NETWORK_REMEMBER,.letter='Z',
        .target="\\\\SERVER\\Share",.user="User",.domain="Domain",.password="Password"};
    CHECK(!network_mapping_control(&vfs,one,&q));CHECK(!q.password[0] && profile_opens==1);
    int h=vfs_open(t,"C:/Windows/Profiles/u000003e8/NETWORK.DAT",VFS_READ,VFS_DENY_NONE,0);CHECK(h>=0);
    struct profile_file *record=calloc(1,sizeof(*record));CHECK(record);size_t got;
    CHECK(!vfs_read(t,h,record,sizeof(*record),&got));CHECK(!vfs_close(t,h));
    CHECK(got==12+sizeof(struct np_mapping) && record->magic==0x3152504e && record->count==1 && record->maps[0].letter=='Z');
    for(size_t i=0;i+8<=got;i++) CHECK(memcmp((uint8_t *)record+i,"Password",8));free(record);
    uint32_t first=one->credential.session_id;profile_logoff(one);CHECK(profile_closes==1);
    struct ciuki_security_profile other_profile=profile;other_profile.uid=1001;
    other_profile.path[strlen(other_profile.path)-1]='9';
    struct security_subject *other=profile_subject(other_profile);CHECK(!network_session_restore(&vfs,other));
    memset(&q,0,sizeof(q));q.version=1;q.size=sizeof(q);q.operation=CIUKI_NETWORK_QUERY;
    CHECK(network_mapping_control(&vfs,other,&q)==-ENOENT);profile_logoff(other);
    struct security_subject *two=profile_subject(profile);CHECK(two->credential.session_id!=first);CHECK(!network_session_restore(&vfs,two));
    memset(&q,0,sizeof(q));q.version=1;q.size=sizeof(q);q.operation=CIUKI_NETWORK_QUERY;
    CHECK(!network_mapping_control(&vfs,two,&q) && q.letter=='Z' && !q.connected && profile_opens==1);
    q.connected=0;q.operation=CIUKI_NETWORK_RECONNECT;strcpy(q.password,"Password");CHECK(!network_mapping_control(&vfs,two,&q) && profile_opens==2);
    q=(struct ciuki_network_mapping){.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_BROWSE,.target="\\\\SERVER"};
    CHECK(!network_mapping_control(&vfs,two,&q)&&!strcmp(q.target,"\\\\SERVER\\Data")&&!q.flags);
    q.index=1;strcpy(q.target,"\\\\SERVER");CHECK(!network_mapping_control(&vfs,two,&q)&&!strcmp(q.target,"\\\\SERVER\\Laser")&&q.flags==CIUKI_NETWORK_PRINT);
    q.index=2;q.flags=0;strcpy(q.target,"\\\\SERVER");CHECK(network_mapping_control(&vfs,two,&q)==-ENOENT);
    /* Server security probe: input fields other than the target are refused; without the print runtime in this
     * harness there is no answer (EOPNOTSUPP) and no index is returned. */
    q=(struct ciuki_network_mapping){.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_SECURITY,.target="\\\\SERVER\\Laser"};
    CHECK(network_mapping_control(&vfs,two,&q)==-EOPNOTSUPP && !q.index);
    q.flags=CIUKI_NETWORK_REMEMBER;CHECK(network_mapping_control(&vfs,two,&q)==-EINVAL);
    q.flags=0;q.letter='Z';CHECK(network_mapping_control(&vfs,two,&q)==-EINVAL);
    q.letter=0;q.index=1;CHECK(network_mapping_control(&vfs,two,&q)==-EINVAL);
    q.index=0;strcpy(q.password,"x");CHECK(network_mapping_control(&vfs,two,&q)==-EOPNOTSUPP && !q.password[0]);
    q=(struct ciuki_network_mapping){.version=1,.size=sizeof(q),.operation=CIUKI_NETWORK_DISCONNECT,.flags=CIUKI_NETWORK_REMEMBER,.letter='Z'};
    CHECK(!network_mapping_control(&vfs,two,&q));
    profile_logoff(two);
    struct security_subject *three=profile_subject(profile);CHECK(!network_session_restore(&vfs,three));
    memset(&q,0,sizeof(q));q.version=1;q.size=sizeof(q);q.operation=CIUKI_NETWORK_QUERY;CHECK(network_mapping_control(&vfs,three,&q)==-ENOENT);
    profile_logoff(three);
    /* fx-pointprint c23: the stored password list is sealed with the key of the logon (CIUKI_NETWORK_LOGON_KEY) */
    {
        char pwl[64];CHECK(!pwl_path(1000,pwl,sizeof(pwl),false,"C:"));
        for(char *c=pwl+3;*c;c++) if(*c=='/') { *c=0;(void)vfs_mkdir(t,pwl,0);*c='/'; }
        uint8_t *a=malloc(8192),*b=malloc(8192);CHECK(a && b);char got[128];size_t n1,n2;uint8_t key[32];
        /* logon 1 with key 0x11: an entry is saved sealed; nothing readable in the file */
        struct security_subject *s1=profile_subject(profile);struct np_identity id=bind_key(s1,70,0x11);CHECK(!network_session_restore(&vfs,s1));
        CHECK(!cache_op(s1,CIUKI_NETWORK_CACHE_SET,"NWNP32\\SRV","secret-pass-1",0));
        n1=pwl_read(t,pwl,a,8192);CHECK(n1==PWL_SEALED_BYTES(sizeof(struct np_cached)) && !memcmp(a,"PWL2",4));
        CHECK(!contains(a,n1,"secret-pass-1") && !contains(a,n1,"SRV") && !contains(a,n1,"nwuser"));
        CHECK(!np_session_key(vfs.network,id,key) && key[0]==0x11);profile_logoff(s1);CHECK(np_session_key(vfs.network,id,key)==-ENOENT);
        /* logon 2 with the same key reads it back; the entry is the user's own */
        struct security_subject *s2=profile_subject(profile);bind_key(s2,71,0x11);CHECK(!network_session_restore(&vfs,s2));
        CHECK(!cache_op(s2,CIUKI_NETWORK_CACHE_GET,"NWNP32\\SRV",0,got) && !strcmp(got,"secret-pass-1"));profile_logoff(s2);
        /* another key (the password changed): unreadable, ignored, the next save replaces the file; the old key then reads nothing */
        struct security_subject *s3=profile_subject(profile);bind_key(s3,72,0x22);CHECK(!network_session_restore(&vfs,s3));
        CHECK(cache_op(s3,CIUKI_NETWORK_CACHE_GET,"NWNP32\\SRV",0,got)==-ENOENT);
        CHECK(!cache_op(s3,CIUKI_NETWORK_CACHE_SET,"NWNP32\\OTHER","secret-pass-2",0));
        n2=pwl_read(t,pwl,b,8192);CHECK(n2==n1 && memcmp(a,b,n1) && !contains(b,n2,"secret-pass-2"));profile_logoff(s3);
        struct security_subject *s4=profile_subject(profile);bind_key(s4,73,0x11);CHECK(!network_session_restore(&vfs,s4));
        CHECK(cache_op(s4,CIUKI_NETWORK_CACHE_GET,"NWNP32\\SRV",0,got)==-ENOENT && cache_op(s4,CIUKI_NETWORK_CACHE_GET,"NWNP32\\OTHER",0,got)==-ENOENT);profile_logoff(s4);
        /* a session without a key (no logon through ACCOUNT): the list lives in memory, the file is neither read nor written */
        struct security_subject *s5=profile_subject(profile);CHECK(!network_session_restore(&vfs,s5));
        CHECK(cache_op(s5,CIUKI_NETWORK_CACHE_GET,"NWNP32\\OTHER",0,got)==-ENOENT);
        CHECK(!cache_op(s5,CIUKI_NETWORK_CACHE_SET,"NWNP32\\MEM","memory-only",0) && !cache_op(s5,CIUKI_NETWORK_CACHE_GET,"NWNP32\\MEM",0,got) && !strcmp(got,"memory-only"));
        a[0]=0;n1=pwl_read(t,pwl,a,8192);CHECK(n1==n2 && !memcmp(a,b,n1));profile_logoff(s5);
        struct security_subject *s6=profile_subject(profile);CHECK(!network_session_restore(&vfs,s6));
        CHECK(cache_op(s6,CIUKI_NETWORK_CACHE_GET,"NWNP32\\MEM",0,got)==-ENOENT);profile_logoff(s6);
        /* the plaintext list of the first kernel: untouched without a key, read once and rewritten sealed with one */
        {
            struct np_cached *old=calloc(1,sizeof(*old));CHECK(old);old->uid=1000;old->type=0x4E;strcpy(old->resource,"NWNP32\\OLD");strcpy(old->user,"olduser");strcpy(old->password,"legacy-secret");
            uint8_t *legacy=calloc(1,12+sizeof(*old));CHECK(legacy);memcpy(legacy,"PWL1",4);legacy[4]=1;legacy[8]=1;memcpy(legacy+12,old,sizeof(*old));free(old);
            int h=vfs_open(t,pwl,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);CHECK(h>=0);size_t w=0;CHECK(!vfs_write(t,h,legacy,12+sizeof(struct np_cached),&w) && w==12+sizeof(struct np_cached));CHECK(!vfs_close(t,h));
            struct security_subject *s7=profile_subject(profile);CHECK(!network_session_restore(&vfs,s7));
            CHECK(cache_op(s7,CIUKI_NETWORK_CACHE_GET,"NWNP32\\OLD",0,got)==-ENOENT);
            n1=pwl_read(t,pwl,a,8192);CHECK(n1==12+sizeof(struct np_cached) && !memcmp(a,legacy,n1));profile_logoff(s7);
            struct security_subject *s8=profile_subject(profile);bind_key(s8,74,0x33);CHECK(!network_session_restore(&vfs,s8));
            CHECK(!cache_op(s8,CIUKI_NETWORK_CACHE_GET,"NWNP32\\OLD",0,got) && !strcmp(got,"legacy-secret"));
            n1=pwl_read(t,pwl,a,8192);CHECK(n1==PWL_SEALED_BYTES(sizeof(struct np_cached)) && !memcmp(a,"PWL2",4) && !contains(a,n1,"legacy-secret") && !contains(a,n1,"olduser"));profile_logoff(s8);
            struct security_subject *s9=profile_subject(profile);bind_key(s9,75,0x33);CHECK(!network_session_restore(&vfs,s9));
            CHECK(!cache_op(s9,CIUKI_NETWORK_CACHE_GET,"NWNP32\\OLD",0,got) && !strcmp(got,"legacy-secret"));profile_logoff(s9);
            /* a damaged file (one flipped bit in the ciphertext): ignored, replaced by the next save */
            a[PWL_HEADER_BYTES+5]^=1;h=vfs_open(t,pwl,VFS_WRITE|VFS_CREATE|VFS_TRUNCATE,VFS_DENY_NONE,0);CHECK(h>=0);CHECK(!vfs_write(t,h,a,n1,&w) && w==n1);CHECK(!vfs_close(t,h));
            struct security_subject *s10=profile_subject(profile);bind_key(s10,76,0x33);CHECK(!network_session_restore(&vfs,s10));
            CHECK(cache_op(s10,CIUKI_NETWORK_CACHE_GET,"NWNP32\\OLD",0,got)==-ENOENT && !cache_op(s10,CIUKI_NETWORK_CACHE_SET,"NWNP32\\NEW","fresh",0));profile_logoff(s10);
            struct security_subject *s11=profile_subject(profile);bind_key(s11,77,0x33);CHECK(!network_session_restore(&vfs,s11));
            CHECK(!cache_op(s11,CIUKI_NETWORK_CACHE_GET,"NWNP32\\NEW",0,got) && !strcmp(got,"fresh"));profile_logoff(s11);
            free(legacy);
        }
        /* fx-pointprint c24: the user's own password change re-seals the list (CIUKI_NETWORK_LOGON_REKEY): live session and file move to the new key */
        {
            uint8_t k33[32],k44[32],k55[32];memset(k33,0x33,32);memset(k44,0x44,32);memset(k55,0x55,32);
            struct security_subject *s12=profile_subject(profile);struct np_identity id12=bind_key(s12,78,0x33);CHECK(!network_session_restore(&vfs,s12));
            CHECK(!cache_op(s12,CIUKI_NETWORK_CACHE_GET,"NWNP32\\NEW",0,got) && !strcmp(got,"fresh"));
            n1=pwl_read(t,pwl,a,8192);CHECK(n1==PWL_SEALED_BYTES(sizeof(struct np_cached)) && !memcmp(a,"PWL2",4));
            CHECK(!network_pwl_rekey(&vfs,1000,k55,k44));                           /* an old key that is nobody's: nothing changes */
            n2=pwl_read(t,pwl,b,8192);CHECK(n2==n1 && !memcmp(a,b,n1) && !np_session_key(vfs.network,id12,key) && key[0]==0x33);
            CHECK(!network_pwl_rekey(&vfs,1000,k33,k44));                           /* the change: the file and the live session take the new key */
            n2=pwl_read(t,pwl,b,8192);CHECK(n2==n1 && memcmp(a,b,n1) && !memcmp(b,"PWL2",4) && !contains(b,n2,"fresh") && !contains(b,n2,"nwuser"));
            CHECK(!np_session_key(vfs.network,id12,key) && key[0]==0x44 && key[31]==0x44);
            CHECK(!cache_op(s12,CIUKI_NETWORK_CACHE_GET,"NWNP32\\NEW",0,got) && !strcmp(got,"fresh"));
            CHECK(!cache_op(s12,CIUKI_NETWORK_CACHE_SET,"NWNP32\\AFTER","after-change",0));   /* the session keeps saving, now under the new key */
            profile_logoff(s12);
            struct security_subject *s13=profile_subject(profile);bind_key(s13,79,0x44);CHECK(!network_session_restore(&vfs,s13));
            CHECK(!cache_op(s13,CIUKI_NETWORK_CACHE_GET,"NWNP32\\NEW",0,got) && !strcmp(got,"fresh"));
            CHECK(!cache_op(s13,CIUKI_NETWORK_CACHE_GET,"NWNP32\\AFTER",0,got) && !strcmp(got,"after-change"));profile_logoff(s13);
            struct security_subject *s14=profile_subject(profile);bind_key(s14,80,0x33);CHECK(!network_session_restore(&vfs,s14));
            CHECK(cache_op(s14,CIUKI_NETWORK_CACHE_GET,"NWNP32\\NEW",0,got)==-ENOENT);profile_logoff(s14);   /* the old password's key no longer opens it */
            CHECK(!network_pwl_rekey(&vfs,1001,k33,k44));                           /* a user without a stored list: nothing to do */
            CHECK(network_pwl_rekey(&vfs,0,k33,k44)==-EINVAL);
        }
        crash_points(t,profile);                                                                        /* fx-pointprint c25 */
        free(a);free(b);
    }
    vfs_table_destroy(t);free(t);
    CHECK(!vfs_detach(&vfs,2));vfs_destroy(&vfs);cache_destroy(&cache);CHECK(!system_vfs && profile_opens==profile_closes);CHECK(!pages_used && heap_blocks==1);free(ram);
    puts("PASS production per-user FAT profile save, password exclusion, logoff, next-logon offline restore, reconnect, persistent removal and teardown");return 0;
}
