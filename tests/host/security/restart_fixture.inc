/* fx-instacc: the restart journals' host fixture, shared by
 * restart_work_test.c (modes engine, session, uncertain) and
 * restart_review4_test.c (the round 2 review findings). The production
 * REGISTRY broker (broker.c), journal library (restart.c, restart_store.c,
 * restart_posix.c), restart engine (restart_work.c), the w32srv hive code
 * and the desktop driver (apps/desktop/win32_restart.c) run on a temporary
 * directory standing for C:; the kernel boundary is faked: peer identities,
 * accounts, the kernel's path check (fx-instacc round 4, finding 1) and
 * FAT's 8.3 alias resolution (a fixed alias table the fs wrapper resolves
 * for every production POSIX operation, as the CiukiOS VFS does).
 * round 4 builds (RB_ADMIT_LOGON defined) bind the check and the boot
 * counter; round 3 sources (the review4 baseline) build without them.
 * SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "../../../apps/registry/restart_work.h"
#include "../../../apps/desktop/win32_restart.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ciuki/sha256.h>
/* each test uses a subset of the fixture's helpers */
#pragma GCC diagnostic ignored "-Wunused-function"
#ifdef RB_ADMIT_LOGON
#define ROUND4 1
#else
#define ROUND4 0
#endif
/* fx-instacc round 5: the round 5 sources (RB_DONE_ABANDON defined) bind
 * the pins; the round 4 sources (the review5 baseline) build without them. */
#ifdef RB_DONE_ABANDON
#define ROUND5 1
#else
#define ROUND5 0
#endif
/* fx-instacc round 6: the round 6 sources (WR_RESERVED_RESTART defined,
 * apps/w32srv/registry.h); the round 5 sources (d54b507a7, the review6
 * baseline) build without it. */
#ifdef WR_RESERVED_RESTART
#define ROUND6 1
#else
#define ROUND6 0
#endif

/* ---- kernel boundary fake ---------------------------------------------------- */
#define PEERS 5
static struct rb_identity peers[PEERS];   /* lease 1 Alice desktop, 2 Alice w32srv, 3 Bob desktop, 4 Carol desktop, 5 Alice's second desktop link */
static int live[PEERS];
static unsigned refs[PEERS];
static int role(void *p){(void)p;return 0;}
static int inspect(void *p,uintptr_t lease,struct rb_identity *out){(void)p;if(!lease||lease>PEERS||!live[lease-1])return -ESRCH;*out=peers[lease-1];return 0;}
static int retain(void *p,uintptr_t l){(void)p;if(!l||l>PEERS||!live[l-1])return -ESRCH;refs[l-1]++;return 0;}
static void release(void *p,uintptr_t l){(void)p;assert(l&&l<=PEERS&&refs[l-1]);refs[l-1]--;}
struct account { uint32_t uid; int admin, enabled, deleted; };
static struct account accounts[3]={{1000,1,1,0},{1001,0,1,0},{1002,1,1,0}};
static unsigned account_failures;   /* the next lookups fail (ACCOUNTS not up yet) */
static uint32_t account_fail_uid;   /* fx-instacc round 6: the next account_fail_count lookups of this uid fail */
static unsigned account_fail_count;
static int account(void *p,uint32_t uid,struct rb_identity *out,int *enabled)
{
    (void)p;if(account_failures){account_failures--;return -EIO;}
    if(account_fail_count&&uid==account_fail_uid){account_fail_count--;return -EIO;}
    for(unsigned i=0;i<3;i++)if(accounts[i].uid==uid){
        if(accounts[i].deleted)return -ESRCH;
        *out=(struct rb_identity){.uid=uid,.machine_sid={1,2,3},.volume=42,.account_generation=1,.group_count=1};
        out->groups[0]=accounts[i].admin?544:545;*enabled=accounts[i].enabled;
        snprintf(out->profile,sizeof(out->profile),"/Windows/Profiles/u%08x",uid);return 0;
    }
    return -ESRCH;
}
static void set_peer(unsigned lease,uint32_t uid,uint32_t session,uint32_t role_id,int admin,const char *profile)
{
    struct rb_identity *c=&peers[lease-1];
    *c=(struct rb_identity){.uid=uid,.session=session,.interactive=1,.process_generation=1,.role=role_id,
                            .machine_sid={1,2,3},.volume=42,.account_generation=1,.group_count=1};
    c->groups[0]=admin?544:545;snprintf(c->profile,sizeof(c->profile),"%s",profile);snprintf(c->name,sizeof(c->name),"u%u",uid);
    live[lease-1]=1;
}
static int storage_read(void *p,unsigned root,char **out,size_t *n){(void)p;(void)root;(void)out;(void)n;return -EACCES;}
static int storage_write(void *p,unsigned root,const char *v,size_t n,uint64_t g){(void)p;(void)root;(void)v;(void)n;(void)g;return -EACCES;}
struct rt;struct rt *reg_hardware(uint64_t p){(void)p;return 0;}

/* ---- the C: tree -------------------------------------------------------------- */
static char root[256];
static char log_text[131072];
static size_t log_used;
static void log_line(void *p,const char *line)
{
    (void)p;printf("LOG %s\n",line);size_t n=strlen(line);
    if(log_used+n+2<sizeof(log_text)){memcpy(log_text+log_used,line,n);log_used+=n;log_text[log_used++]='\n';log_text[log_used]=0;}
}
static int logged(const char *text){return strstr(log_text,text)!=NULL;}
static void log_reset(void){log_used=0;log_text[0]=0;}
static void hive_log(void *p,const char *line){(void)p;printf("HIVE %s\n",line);}
static void path_of(const char *native,char *out,size_t cap){int n=snprintf(out,cap,"%s%s",root,native);assert(n>0&&(size_t)n<cap);}
static void mkdirs(const char *native)
{
    char p[512];path_of(native,p,sizeof(p));
    for(char *q=p+strlen(root)+1;*q;q++)if(*q=='/'){*q=0;(void)mkdir(p,0700);*q='/';}
    (void)mkdir(p,0700);
}
static void put(const char *native,const char *text)
{char p[512];path_of(native,p,sizeof(p));FILE *f=fopen(p,"wb");assert(f);assert(fwrite(text,1,strlen(text),f)==strlen(text));assert(!fclose(f));}
static int present(const char *native){char p[512];path_of(native,p,sizeof(p));struct stat st;return !stat(p,&st);}
static int holds(const char *native,const char *text)
{
    char p[512],b[256];path_of(native,p,sizeof(p));FILE *f=fopen(p,"rb");if(!f)return 0;
    size_t n=fread(b,1,sizeof(b)-1,f);fclose(f);b[n]=0;return !strcmp(b,text);
}
static void drop(const char *native){char p[512];path_of(native,p,sizeof(p));(void)unlink(p);}

/* ---- FAT 8.3 aliases (the VFS resolves them for every caller) ------------------- */
static const char *const alias_table[][2]={
    {"/WINDOWS/SYSTEM~1.0","/WINDOWS/SYSTEM.CRG.0"},
    {"/WINDOWS/PROFIL~1","/Windows/Profiles"},
};
static const char *unalias(const char *path,char *buffer,size_t cap)
{
    for(unsigned i=0;i<sizeof(alias_table)/sizeof(*alias_table);i++){size_t n=strlen(alias_table[i][0]);
        if(!strncasecmp(path,alias_table[i][0],n)&&(path[n]=='/'||!path[n])){
            snprintf(buffer,cap,"%s%s",alias_table[i][1],path+n);return buffer;}}
    return path;
}
static struct rw_fs posix;   /* the production POSIX fs underneath */
static int a_read(void *c,const char *p,uint8_t **o,size_t *n,size_t l){char b[400];(void)c;return posix.read(posix.context,unalias(p,b,sizeof(b)),o,n,l);}
static int a_hash(void *c,const char *p,uint8_t d[32],uint64_t *n){char b[400];(void)c;return posix.hash(posix.context,unalias(p,b,sizeof(b)),d,n);}
static int a_kind(void *c,const char *p){char b[400];(void)c;return posix.kind(posix.context,unalias(p,b,sizeof(b)));}
static void registry_touch(const char *physical);
static int a_rename(void *c,const char *f,const char *t){char b[400],d[400];(void)c;const char *x=unalias(f,b,sizeof(b)),*y=unalias(t,d,sizeof(d));
    registry_touch(x);registry_touch(y);return posix.rename(posix.context,x,y);}
static int a_unlink(void *c,const char *p){char b[400];(void)c;const char *x=unalias(p,b,sizeof(b));registry_touch(x);return posix.unlink(posix.context,x);}
static int a_rmdir(void *c,const char *p){char b[400];(void)c;const char *x=unalias(p,b,sizeof(b));registry_touch(x);return posix.rmdir(posix.context,x);}
static int a_sync(void *c,const char *p){char b[400];(void)c;return posix.sync(posix.context,unalias(p,b,sizeof(b)));}

#if ROUND4
/* ---- the kernel's path check (CIUKI_SECURITY_PATH_CHECK), faked ---------------- */
/* The decisions the kernel's policy table gives for this fixture's tree
 * (src/kernel/fs/security_policy.c): hive slots and /System/Security are
 * SECRET, sealed boot files refuse every change, a profile belongs to its
 * owner (administrators pass the kernel; the broker narrows), a standard
 * user changes nothing outside his profile.
 * fx-instacc round 5: the fake models the kernel the broker now relies on.
 * Session view (D1): an account whose profile holds AppData/Local/Temp sees
 * /WINDOWS/TEMP as that folder (as layout 1's {profile}/AppData/Local/Temp;
 * the other fixture profiles have no such folder and keep the machine
 * Temp, so the older cases keep their tree). physical: the host-relative
 * path the walk reached (aliases and the view resolved). Identities (D2):
 * SHA-256 over the physical path and the kind, the worst case of FAT (a
 * delete-and-create in the same slot with the same first cluster and a
 * restored creation stamp reproduces the identity). Pins and the touched
 * set model call 101 operations 23/24: user_* helpers are the other
 * callers (fenced: EBUSY), the broker's own fs wrapper is REGISTRY. A
 * refused check carries no metadata (D4). */
static unsigned check_calls;
static int secret_name(const char *leaf){return !strncasecmp(leaf,"SYSTEM.CRG",10)||!strncasecmp(leaf,"USER.CRG",8);}
static void identity_of(const char *physical,int kind,uint8_t out[32])
{
    memset(out,0,32);if(!kind)return;
    struct sha256_ctx h;sha256_init(&h);sha256_update(&h,physical,strlen(physical)+1);uint8_t k=(uint8_t)kind;
    sha256_update(&h,&k,1);sha256_final(&h,out);
}
static uint32_t profile_owner(const char *path)
{
    unsigned u=0;if(sscanf(path,"/Windows/Profiles/u%08x",&u)==1||sscanf(path,"/WINDOWS/Profiles/u%08x",&u)==1)return u;
    return RW_UID_NONE;
}
/* fx-instacc round 9: policy anchors refuse REMOVE and RENAME to every
 * account, administrators included (security_policy.c policy_check: "if
 * (l->anchor && (access&(POLICY_REMOVE|POLICY_RENAME))) return -EACCES",
 * before the administrator rule): the volume root (policy_root), every
 * default rule of policy_init and its ancestors (policy_rule_add marks the
 * whole prefix), and a profile root under Profiles (policy_child). The fake
 * lacked this rule, so a REMOVE asked on /WINDOWS passed here and failed on
 * the image (acc-installer-restart 76379d87, WININIT line 4 error -13). */
static int anchored(const char *path)
{
    static const char *const anchors[]={"/","/WINDOWS","/WINDOWS/Profiles","/WINDOWS/Profiles/Default",
        "/WINDOWS/Profiles/All Users","/System","/System/Security","/System/Services","/System/Drivers",
        "/System/Registry","/System/Settings","/System/Settings/Hardware","/System/Settings/ShellLinks",
        "/System/Logs","/System/Update","/System/Rollback","/Programs","/Programs/setup","/Program Files",
        "/Documents","/Documents/Desktop","/CIUKILDR","/RECYCLER","/RECYCLED"};
    for(unsigned i=0;i<sizeof(anchors)/sizeof(*anchors);i++)if(!strcasecmp(path,anchors[i]))return 1;
    unsigned u=0;int end=-1;
    if(!strncasecmp(path,"/WINDOWS/Profiles/",18)&&sscanf(path+18,"u%08x%n",&u,&end)==1&&end>0&&!path[18+end])return 1;
    return 0;
}
static int decide(const char *path,const struct rb_identity *as,unsigned access)
{
    if(!access)return 0;
    if((access&(RW_ACCESS_REMOVE|RW_ACCESS_RENAME))&&anchored(path))return -EACCES;
    const char *leaf=strrchr(path,'/');leaf=leaf?leaf+1:path;
    int admin=0;for(unsigned i=0;i<as->group_count;i++)admin|=as->groups[i]==544;
    unsigned mutate=access&~(RW_ACCESS_READ|RW_ACCESS_EXEC|RW_ACCESS_TRAVERSE);
    if(!strncasecmp(path,"/System/Security",16))return -EACCES;
    if(secret_name(leaf)&&(!strncasecmp(path,"/WINDOWS/",9)||profile_owner(path)!=RW_UID_NONE))return -EACCES;
    if(mutate&&(!strcasecmp(path,"/System/VMM.ELF")||!strcasecmp(path,"/BOOT.CFG")||!strncasecmp(path,"/CIUKILDR",9)))return -EACCES;
    uint32_t owner=profile_owner(path);
    if(owner!=RW_UID_NONE&&!admin&&owner!=as->uid)return -EACCES;
    if(mutate&&!admin&&owner!=as->uid&&strncasecmp(path,"/Documents",10))return -EACCES;
    return 0;
}
/* the account's view of a logical path: 8.3 aliases, then /WINDOWS/TEMP */
static const char *view_of(const char *path,const struct rb_identity *as,char *buffer,size_t cap)
{
    char unaliased[400];const char *real=unalias(path,unaliased,sizeof(unaliased));
    if(as&&as->profile[0]=='/'&&!strncasecmp(real,"/WINDOWS/TEMP",13)&&(real[13]=='/'||!real[13])){
        char probe[700],temp[400];snprintf(temp,sizeof(temp),"%s/AppData/Local/Temp",as->profile);path_of(temp,probe,sizeof(probe));
        struct stat st;if(!stat(probe,&st)&&S_ISDIR(st.st_mode)){snprintf(buffer,cap,"%s%s",temp,real+13);return buffer;}
    }
    snprintf(buffer,cap,"%s",real);return buffer;
}
#if ROUND5
#define FAKE_PINS 256
/* fx-inuse round 2: the kernel keys a pin on the object (posixpath.c
 * px_pin_object: the slot while it still names the object the pin
 * recorded). The fake records the host inode: pinned_at answers the object
 * still in that place, slot_pin_at any pin of the place (reused in place
 * by a new mark, dropped by an allowed change). */
static struct { char path[400]; uint32_t generation; int used; ino_t object; } fake_pins[FAKE_PINS];
static uint32_t pin_generation=1;
static char fake_touched[64][400];
static unsigned touched_count;
static unsigned fence_refusals;
static int object_of(const char *physical,ino_t *out){char host[700];struct stat st;path_of(physical,host,sizeof(host));if(stat(host,&st))return -1;*out=st.st_ino;return 0;}
static int slot_pin_at(const char *physical){for(unsigned i=0;i<FAKE_PINS;i++)if(fake_pins[i].used&&!strcasecmp(fake_pins[i].path,physical))return (int)i;return -1;}
static int pinned_at(const char *physical)
{
    int at=slot_pin_at(physical);ino_t now;
    return at>=0&&!object_of(physical,&now)&&now==fake_pins[at].object ? at : -1;
}
/* a slot rewritten outside the namespace's transactions (a raw writer): another
 * object in the same place, no touch; the new file exists before the old goes,
 * so the host cannot hand the old inode number back */
static void raw_replace(const char *native,const char *data)
{
    char host[700],temporary[720];path_of(native,host,sizeof(host));snprintf(temporary,sizeof(temporary),"%s.raw",host);
    FILE *f=fopen(temporary,"wb");assert(f);fputs(data,f);fclose(f);assert(!rename(temporary,host));
}
static int touched_at(const char *physical){for(unsigned i=0;i<touched_count;i++)if(!strcasecmp(fake_touched[i],physical))return 1;return 0;}
static void touch(const char *physical)
{
    if(!touched_at(physical)&&touched_count<64)snprintf(fake_touched[touched_count++],400,"%s",physical);
    int at=slot_pin_at(physical);if(at>=0)memset(&fake_pins[at],0,sizeof(fake_pins[at]));   /* REGISTRY's own change takes the pin (a stale one goes too) */
}
static int pin_mark(const char *physical)
{
    ino_t object=0;(void)object_of(physical,&object);
    int at=pinned_at(physical);
    if(at>=0){fake_pins[at].generation=pin_generation;return 1;}
    at=slot_pin_at(physical);   /* a stale pin of the place is replaced in place */
    if(at>=0){fake_pins[at].generation=pin_generation;fake_pins[at].object=object;return 0;}
    for(unsigned i=0;i<FAKE_PINS;i++)if(!fake_pins[i].used){fake_pins[i].used=1;fake_pins[i].generation=pin_generation;
        fake_pins[i].object=object;snprintf(fake_pins[i].path,400,"%s",physical);return 0;}
    return -ENOSPC;
}
/* fx-instacc round 6 (kernel posixpath.c px_pin_marks): one check's pins
 * all or none; an absent object has nothing to pin, its parent still has */
static int pin_marks(const char *object,const char *parent)
{
    unsigned need=0,free_entries=0;
    if(object&&slot_pin_at(object)<0)need++;
    if(parent&&slot_pin_at(parent)<0)need++;
    for(unsigned i=0;i<FAKE_PINS;i++)free_entries+=!fake_pins[i].used;
    if(free_entries<need)return -ENOSPC;
    if(object)(void)pin_mark(object);
    if(parent)(void)pin_mark(parent);
    return 0;
}
static int fake_pins_op(void *ctx,unsigned action,unsigned *count)
{
    (void)ctx;
    if(action==1)pin_generation++;
    else if(action==2){for(unsigned i=0;i<FAKE_PINS;i++)if(fake_pins[i].used&&fake_pins[i].generation!=pin_generation)memset(&fake_pins[i],0,sizeof(fake_pins[i]));}
    else return -EINVAL;
    unsigned n=0;for(unsigned i=0;i<FAKE_PINS;i++)n+=fake_pins[i].used!=0;*count=n;return 0;
}
static void fake_kernel_restart(void){memset(fake_pins,0,sizeof(fake_pins));touched_count=0;}   /* pins and the touched set are boot-lifetime */
/* the other callers' changes, as the kernel fences them */
static int user_parent_of(const char *physical,char *out,size_t cap)
{snprintf(out,cap,"%s",physical);char *slash=strrchr(out,'/');if(!slash)return -1;if(slash==out)slash[1]=0;else *slash=0;return 0;}
static int user_drop(const char *native)
{
    char b[400];const char *real=unalias(native,b,sizeof(b));
    if(pinned_at(real)>=0){fence_refusals++;return -EBUSY;}
    touch(real);char host[700];path_of(real,host,sizeof(host));return unlink(host)?-errno:0;
}
static int user_rmdir(const char *native)
{
    char b[400];const char *real=unalias(native,b,sizeof(b));
    if(pinned_at(real)>=0){fence_refusals++;return -EBUSY;}
    touch(real);char host[700];path_of(real,host,sizeof(host));return rmdir(host)?-errno:0;
}
#endif
static int fake_check(void *ctx,const char *path,const struct rb_identity *as,unsigned access,unsigned parent_access,unsigned flags,
                      struct rw_check *out)
{
    (void)ctx;check_calls++;
    char buffer[400],host[700],parent_path[400];const char *real=view_of(path,as,buffer,sizeof(buffer));
    memset(out,0,sizeof(*out));out->profile_uid=RW_UID_NONE;
    snprintf(parent_path,sizeof(parent_path),"%s",real);char *slash=strrchr(parent_path,'/');
    if(slash==parent_path)slash[1]=0;else if(slash)*slash=0;
    path_of(parent_path,host,sizeof(host));
    struct stat st;if(stat(host,&st)||!S_ISDIR(st.st_mode)){out->result=-ENOENT;return 0;}
    path_of(real,host,sizeof(host));int kind;
    if(stat(host,&st)){if(!(flags&RW_CHECK_MISSING)){out->result=-ENOENT;return 0;}kind=0;}
    else kind=S_ISDIR(st.st_mode)?2:1;
    int d=kind?decide(real,as,access):0;
    if(!d)d=decide(parent_path,as,parent_access);
    if(d){out->result=d;return 0;}   /* round 5 (D4): decision only */
    out->kind=kind;identity_of(real,kind,out->object);identity_of(parent_path,2,out->parent);
    out->profile_uid=profile_owner(real);
#if ROUND5
    snprintf(out->physical,sizeof(out->physical),"%s",real);
    if(kind&&pinned_at(real)>=0)out->state|=RW_STATE_OBJECT_PINNED;
    if(pinned_at(parent_path)>=0||!strcmp(parent_path,"/"))out->state|=RW_STATE_PARENT_PINNED;
    if(kind&&touched_at(real))out->state|=RW_STATE_OBJECT_TOUCHED;
    if(touched_at(parent_path))out->state|=RW_STATE_PARENT_TOUCHED;
    /* the kernel's semantics (round 6): a missing object pins nothing, both pins or neither */
    if(flags&(RW_CHECK_PIN|RW_CHECK_PIN_PARENT))
        out->result=pin_marks((flags&RW_CHECK_PIN)&&kind?real:NULL,(flags&RW_CHECK_PIN_PARENT)&&strcmp(parent_path,"/")?parent_path:NULL);
    if(out->result){int r=out->result;memset(out,0,sizeof(*out));out->profile_uid=RW_UID_NONE;out->result=r;}   /* D4 */
#endif
    return 0;
}
#endif

#if ROUND5
static void registry_touch(const char *physical){char host[700];struct stat st;path_of(physical,host,sizeof(host));if(!stat(host,&st))touch(physical);}
#else
static void registry_touch(const char *physical){(void)physical;}
#endif
/* ---- hive commit faults (finding 7) -------------------------------------------- */
static struct wr_io hive_io;
static int hive_write_fails;
static int f_write(void *o,const char *n,const void *v,size_t k){if(hive_write_fails&&strstr(n,".CRG"))return -1;return hive_io.write(o,n,v,k);}
static int f_patch(void *o,const char *n,size_t at,const void *v,size_t k){if(hive_write_fails&&strstr(n,".CRG"))return -1;return hive_io.patch(o,n,at,v,k);}

/* ---- broker ------------------------------------------------------------------- */
static struct wr_server w;
static struct rb_broker broker;
static struct rw_engine engine;
static struct rw_posix fs_root;
static unsigned slots[PEERS];
static int connected[PEERS];
static uint32_t boot_counter=7;   /* the kernel's boot counter (finding 8) */
static int boot_unknown;          /* fx-instacc round 5 (D10): the counter cannot be read this boot */
static void start_service(void)   /* the REGISTRY service starts in the current boot */
{
    wr_posix_io(&hive_io,root);hive_io.log=hive_log;struct wr_io io=hive_io;io.write=f_write;io.patch=f_patch;
    assert(wr_init_secure(&w,&io,0));
    struct rb_authority a={.context=NULL,.registry_role=role,.retain=retain,.release=release,.inspect=inspect};
    struct rb_storage storage={.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&w));
    assert(!rw_posix_fs(&fs_root,root,&posix));
    struct rw_fs fs={NULL,a_read,a_hash,a_kind,a_rename,a_unlink,a_rmdir,a_sync
#if ROUND4
        ,fake_check
#endif
#if ROUND5
        ,fake_pins_op
#endif
    };
    char machine[256];path_of("/System/Security/Restart",machine,sizeof(machine));
#if ROUND4
    assert(!rw_init(&engine,&broker,&fs,machine,root,account,NULL,log_line,NULL,boot_unknown?0u:boot_counter));
#else
    assert(!rw_init(&engine,&broker,&fs,machine,root,account,NULL,log_line,NULL));
#endif
    broker.restart=&engine;memset(connected,0,sizeof(connected));
}
#if ROUND5
static void start_broker(void){boot_counter++;fake_kernel_restart();start_service();}   /* a machine restart */
#else
static void start_broker(void){boot_counter++;start_service();}   /* a machine restart */
#endif
static void stop_broker(void)
{
    for(unsigned i=0;i<PEERS;i++)if(connected[i]){rb_disconnect(&broker,slots[i]);connected[i]=0;}
    broker.maintenance=1;assert(!wr_flush(&w));broker.maintenance=0;
    rw_destroy(&engine);rb_destroy(&broker);wr_destroy(&w);
}
/* a crash: nothing more reaches the disk */
static void crash_broker(void)
{
    int saved=hive_write_fails;hive_write_fails=1;
    for(unsigned i=0;i<PEERS;i++)if(connected[i]){rb_disconnect(&broker,slots[i]);connected[i]=0;}
    rw_destroy(&engine);rb_destroy(&broker);wr_destroy(&w);hive_write_fails=saved;
}
/* fx-instacc round 6 (third review, item 5): the REGISTRY service's fault
 * path (apps/registry/main.c): the server and its broker are destroyed
 * (every link dropped) and initialized again on the same objects, the
 * hives reloaded from disk; the restart engine lives on. */
static void broker_fault_reset(void)
{
    for(unsigned i=0;i<PEERS;i++)connected[i]=0;
    rb_destroy(&broker);wr_destroy(&w);
    struct wr_io io=hive_io;io.write=f_write;io.patch=f_patch;
    assert(wr_init_secure(&w,&io,0));
    struct rb_authority a={.context=NULL,.registry_role=role,.retain=retain,.release=release,.inspect=inspect};
    struct rb_storage storage={.read=storage_read,.write=storage_write};
    assert(!rb_init(&broker,&a,&storage,&w));
    broker.restart=&engine;
}
/* fx-instacc round 6 (third review, item 6): faults inside the machine
 * journal's store write (rj_store_write): the intent's mark (patch) or the
 * replacement (move) fails the next n times. */
static struct rj_io machine_io;
static unsigned machine_patch_failures,machine_move_failures,machine_write_skip,machine_write_failures;
static int m_patch(void *c,const char *n,size_t at,const void *v,size_t k)
{if(machine_patch_failures){machine_patch_failures--;return -EIO;}return machine_io.patch(c,n,at,v,k);}
static int m_move(void *c,const char *a,const char *b)
{if(machine_move_failures){machine_move_failures--;return -EIO;}return machine_io.move(c,a,b);}
static int m_write(void *c,const char *n,const void *v,size_t k)
{
    if(machine_write_failures&&strstr(n,".intent")){if(machine_write_skip)machine_write_skip--;else{machine_write_failures--;return -EIO;}}
    return machine_io.write(c,n,v,k);
}
static void machine_faults(void)
{machine_io=engine.machine_store.io;engine.machine_store.io.patch=m_patch;engine.machine_store.io.move=m_move;engine.machine_store.io.write=m_write;}
static const uint32_t sid[3]={1,2,3};
static void boot(void){start_broker();int r=rw_boot(&engine,sid,42);assert(!r);assert(engine.ready);}
static void service_restart(void){start_service();int r=rw_boot(&engine,sid,42);assert(!r);assert(engine.ready);}
static unsigned slot_of(unsigned lease)
{if(!connected[lease-1]){assert(!rb_connect(&broker,lease,&slots[lease-1]));connected[lease-1]=1;}return slots[lease-1];}
static void disconnect(unsigned lease){if(connected[lease-1]){rb_disconnect(&broker,slots[lease-1]);connected[lease-1]=0;}}
static int request(unsigned lease,unsigned op,uint32_t argument,uint8_t *out,size_t cap,size_t *used)
{
    uint8_t in[RB_RESTART_RECORD]={0};rb_put32(in,1);rb_put32(in+4,argument);
    return rb_exchange(&broker,slot_of(lease),op,in,sizeof(in),out,cap,used);
}
static uint32_t word(const uint8_t *out,unsigned i){return rb_get32(out+4*i);}
#if ROUND4
/* NEXT, and the acknowledgement of a handed command (finding 3) */
static const char *reply_image(const uint8_t *out){return (const char *)out+RB_RESTART_RECORD+word(out,4);}
static int done(unsigned lease,uint32_t result,uint64_t id,uint32_t scope,uint32_t error)
{
    uint8_t in[RB_RESTART_RECORD]={0},out[RB_RESTART_RECORD];size_t used=0;
    rb_put32(in,1);rb_put32(in+4,result);rb_put64(in+8,id);rb_put32(in+16,scope);rb_put32(in+20,error);
    return rb_exchange(&broker,slot_of(lease),RB_RESTART_DONE,in,sizeof(in),out,sizeof(out),&used);
}
static int next_ack(unsigned lease,uint32_t action,uint8_t *out,size_t cap,size_t *used)
{
    int r=request(lease,RB_RESTART_NEXT,action,out,cap,used);
    if(!r&&!word(out,1))assert(!done(lease,1,rb_get64(out+24),word(out,2)==2?RJ_PERSONAL:RJ_MACHINE,0));
    return r;
}
#endif

/* ---- registry ----------------------------------------------------------------- */
static struct wr_key *key_path(struct wr_key *k,unsigned hive,const char *path)
{
    char part[96];
    while(*path){size_t n=strcspn(path,"\\");assert(n&&n<sizeof(part));memcpy(part,path,n);part[n]=0;
        struct wr_key *c=wr_child(&w,k,part);if(!c)c=wr_add_key(&w,k,part,hive);assert(c);k=c;path+=n;if(*path)path++;}
    return k;
}
static void set_value(struct wr_key *k,const char *name,uint32_t type,const char *ascii,size_t repeat)
{
    size_t n=repeat?repeat:strlen(ascii);uint8_t *data=malloc(2*(n+1));assert(data);
    for(size_t i=0;i<n;i++){data[2*i]=(uint8_t)(repeat?ascii[0]:ascii[i]);data[2*i+1]=0;}data[2*n]=data[2*n+1]=0;
    broker.maintenance=1;assert(!wr_put(&w,k,name,type,data,(uint32_t)(2*(n+1))));assert(!wr_flush(&w));broker.maintenance=0;free(data);
}
static void set_sz(struct wr_key *k,const char *name,const char *ascii){set_value(k,name,1,ascii,0);}
static const char run[]="Software\\Microsoft\\Windows\\CurrentVersion\\";
static struct wr_key *machine_key(const char *tail){char p[200];snprintf(p,sizeof(p),"%s%s",run,tail);return key_path(w.roots[0],0,p);}
static struct wr_key *user_key(unsigned lease,const char *tail)
{
    broker.maintenance=1;struct wr_key *branch=rb_user_branch(&broker,&peers[lease-1]);broker.maintenance=0;assert(branch);
    char p[200];snprintf(p,sizeof(p),"%s%s",run,tail);return key_path(branch,branch->hive,p);
}
static unsigned values_of(const char *tail){
    char p[200];snprintf(p,sizeof(p),"%s%s",run,tail);struct wr_key *k=wr_walk(&w,0,p);
    unsigned n=0;for(struct wr_value *v=k?k->values:NULL;v;v=v->next)n++;return n;}
static unsigned user_values(unsigned lease,const char *tail)
{
    broker.maintenance=1;struct wr_key *branch=rb_user_branch(&broker,&peers[lease-1]);broker.maintenance=0;if(!branch)return 0;
    char p[200];snprintf(p,sizeof(p),"%s%s",run,tail);
    struct wr_key *k=branch;const char *at=p;char part[96];
    while(k&&*at){size_t n=strcspn(at,"\\");memcpy(part,at,n);part[n]=0;k=wr_child(&w,k,part);at+=n;if(*at)at++;}
    unsigned n=0;for(struct wr_value *v=k&&!k->deleted?k->values:NULL;v;v=v->next)n++;return n;
}

/* shellaudit.exe's restart inputs (tests/win32/fixtures/installers/shellaudit.c) */
static void shellaudit(void)
{
    mkdirs("/WINDOWS/TEMP");
    put("/WINDOWS/WININIT.INI","[rename]\r\nNUL=C:\\WINDOWS\\TEMP\\OLD.TMP\r\nC:\\WINDOWS\\TEMP\\FINAL.DAT=C:\\WINDOWS\\TEMP\\NEW.TMP\r\n");
    put("/WINDOWS/TEMP/OLD.TMP","old");put("/WINDOWS/TEMP/NEW.TMP","new");
    put("/WINDOWS/TEMP/ONCE.EXE","MZ child");put("/WINDOWS/TEMP/EX.EXE","MZ child");
    set_sz(machine_key("RunOnce"),"Cleanup","C:\\WINDOWS\\TEMP\\ONCE.EXE");
    struct wr_key *ex=machine_key("RunOnceEx\\0001");
    set_sz(ex,"Line1","||C:\\WINDOWS\\TEMP\\EX.EXE /S");set_sz(ex,"Line2","shdocvw.dll|DllRegisterServer");
}
static void setup_tree(void)
{
    mkdirs("/System/Security/Registry/Machine");mkdirs("/System/Security/Restart");mkdirs("/System/Win32");
    mkdirs("/Windows/Profiles/u000003e8/Settings/Registry");mkdirs("/Windows/Profiles/u000003e9/Settings/Registry");
    mkdirs("/Windows/Profiles/u000003ea/Settings/Registry");mkdirs("/WINDOWS/TEMP");mkdirs("/WINDOWS/SYSTEM");
    set_peer(1,1000,1,6,1,"/Windows/Profiles/u000003e8");   /* Alice, administrator, her desktop */
    set_peer(2,1000,1,7,1,"/Windows/Profiles/u000003e8");   /* Alice's w32srv */
    set_peer(3,1001,2,6,0,"/Windows/Profiles/u000003e9");   /* Bob, standard user */
    set_peer(4,1002,3,6,1,"/Windows/Profiles/u000003ea");   /* Carol, administrator */
    set_peer(5,1000,1,6,1,"/Windows/Profiles/u000003e8");   /* Alice's desktop again (a second link of her session) */
}
/* Crash evidence: the matching records of a journal rewritten from state
 * `from` to `to` through the production store (generation and checksum
 * renewed), as a crash between two seals leaves them. */
static unsigned set_state(const char *dir_native,unsigned scope,uint32_t uid,unsigned kind,unsigned mask,unsigned from,unsigned to)
{
    char dir[512];path_of(dir_native,dir,sizeof(dir));
    struct rj_posix px;struct rj_io io;assert(!rj_posix_io(&px,dir,&io));
    struct rj_store st;assert(!rj_store_init(&st,&io,scope,uid,sid,42));
    uint8_t *wire=NULL;size_t n=0;assert(!rj_store_read(&st,scope,uid,&wire,&n));
    unsigned changed=0;
    for(unsigned i=0;i<rb_get32(wire+64);i++){uint8_t *j=wire+RJ_HEADER+(size_t)i*RJ_RECORD;
        if(rb_get32(j+RJ_JOB_KIND)!=kind||rb_get32(j+RJ_JOB_STATE)!=from||rb_get32(j+RJ_JOB_MASK)!=mask)continue;
        rb_put32(j+RJ_JOB_STATE,to);changed++;}
    rb_put64(wire+48,rb_get64(wire+48)+1);rb_put32(wire+124,0);rb_put32(wire+124,wr_crc(wire,n));
    assert(!rj_store_write(&st,scope,uid,wire,n));free(wire);return changed;
}
