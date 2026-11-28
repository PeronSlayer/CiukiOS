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
    profile_logoff(three);vfs_table_destroy(t);free(t);
    CHECK(!vfs_detach(&vfs,2));vfs_destroy(&vfs);cache_destroy(&cache);CHECK(!system_vfs && profile_opens==profile_closes);CHECK(!pages_used && heap_blocks==1);free(ram);
    puts("PASS production per-user FAT profile save, password exclusion, logoff, next-logon offline restore, reconnect, persistent removal and teardown");return 0;
}
