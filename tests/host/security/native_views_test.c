/* Detached production walker, real revision-1 rows, no path-only authority.
 * SPDX-License-Identifier: GPL-2.0-only */
#include <ciuki/abi.h>
#include <ciuki/security.h>
#include "native_views.h"
#include "native_layout_names.h"
#include "owner.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
struct security_subject { struct ciuki_credential credential; bool live; };
struct object { unsigned parent; const char *name,*sfn; uint32_t uid; bool directory,secret; };
static struct object objects[]={
    {0,"","",0,true,false},
    {0,"CiukiOS","CIUKIOS",0,true,false},
    {1,"System","SYSTEM",0,true,false},
    {2,"Compat","COMPAT",0,true,false},
    {3,"Windows","WINDOWS",0,true,false},
    {4,"app.ini","APP.INI",0,false,false},
    {1,"Shared","SHARED",0,true,false},
    {6,"Documents","DOCUME~7",0,true,false},
    {7,"shared.txt","SHARED.TXT",0,false,false},
    {1,"Users","USERS",0,true,false},
    {9,"Alice","ALICE",1000,true,false},
    {10,"AppData","APPDATA",1000,true,false},
    {11,"Local","LOCAL",1000,true,false},
    {12,"Temp","TEMP",1000,true,false},
    {13,"private.tmp","PRIVATE.TMP",1000,false,false},
    {10,"Secret","SECRET",1000,true,true},
    {2,"Temp","TEMP",0,true,true}
};
static unsigned source_checks,shadow_checks;
static bool shadow,missing_temporary;
static int root(void *ctx,void **out) { (void)ctx; *out=&objects[0]; return 0; }
static int child(void *ctx,void *parent,const char *name,void **out,char actual[FS_NAME_BYTES])
{
    (void)ctx;
    for(unsigned i=1;i<sizeof(objects)/sizeof(*objects);i++) if(&objects[objects[i].parent]==parent &&
        (path_equal(name,objects[i].name) || path_equal(name,objects[i].sfn))) {
        if(missing_temporary && i==13)return -ENOENT;
        *out=&objects[i]; strcpy(actual,objects[i].name); return 0;
    }
    return -ENOENT;
}
static int check(void *ctx,void *node,const struct security_subject *s,unsigned access)
{
    (void)ctx; struct object *o=node;
    if(!s->live || (o->secret && s->credential.uid) || (o->uid && s->credential.uid && o->uid!=s->credential.uid)) return -EACCES;
    return (access&POLICY_TRAVERSE) && !o->directory ? -ENOTDIR : 0;
}
static int admit(void *ctx,const struct nl_record *r)
{ (void)ctx; (void)r; shadow_checks++; return shadow?-EEXIST:0; }
static int source(void *ctx,const struct nl_record *r,const struct security_subject *s)
{ (void)ctx; (void)r; source_checks++; return s->live?0:-EACCES; }
static int next(void *ctx,void *parent,uint32_t *position,char actual[FS_NAME_BYTES])
{
    (void)ctx;
    while(*position<sizeof(objects)/sizeof(*objects)) {
        unsigned i=(*position)++;
        if(i && &objects[objects[i].parent]==parent) { strcpy(actual,objects[i].name); return 0; }
    }
    return -ENOENT;
}
static const struct nl_identity identity={1,77,42,10};
static void alias(uint8_t p[512],const char *from,const char *to,uint32_t scope,uint32_t id)
{
    uint8_t body[368]={0}; size_t n;
    strcpy((char *)body,from); strcpy((char *)body+160,to);
    nl_put32(body+324,id); nl_put64(body+344,77); nl_put64(body+352,77); nl_put32(body+360,scope);
    assert(!nl_record_build(NL_ALIAS,&identity,body,sizeof(body),p,512,&n));
}
static struct policy_label label_path(struct policy_volume *v,const char *path)
{
    struct policy_label p; assert(!policy_root(v,1,&p));
    uint64_t object=2;
    while(*path) {
        if(*path=='/') path++;
        if(!*path) break;
        char component[64]; unsigned n=0;
        while(*path && *path!='/') component[n++]=*path++;
        component[n]=0;
        assert(!policy_child(v,&p,component,object++,0,&p));
    }
    return p;
}
void native_views_tests(void)
{
    uint8_t rows[4][512];
    alias(rows[0],"/Documents","/CiukiOS/Shared/Documents",1,38);
    alias(rows[1],"/System","/CiukiOS/System",1,45);
    alias(rows[2],"/Windows","/CiukiOS/System/Compat/Windows",1,77);
    alias(rows[3],"/Windows/TEMP","/{profile}/AppData/Local/Temp",3,18);
    struct nl_generation g={.layout=1,.verified=true,.sid={1,2,3},.account_generation=8,.owner_generation=20};
    g.bundle.header.identity=identity;
    g.bundle.tables[0]=(struct nl_table){.header={.identity=identity},.kind=NL_ALIAS,.count=4,.records=rows[0]};
    uint8_t allocation_row[512]; size_t n;
    struct nl_allocation a={.identity=identity,.uid=1000,.state=1,.owner_key=1100,.owner_generation=19,
        .account_generation=8,.sid={1,2,3},.login="Alice",.folder="Alice",.short_name={'A','L','I','C','E',' ',' ',' ',' ',' ',' '},
        .root="/CiukiOS/Users/Alice",.old_root="/Windows/Profiles/u000003e8",.account_sha256={1}};
    for(unsigned id=4;id<=32;id++) {
        const struct nl_folder_definition *definition=nl_folder(id);
        assert(definition && !strcmp(nl_name_profile_suffix(id,true),definition->path+1));
    }
    for(unsigned id=33;id<=88;id++) {
        if(id==87)continue;
        const struct nl_folder_definition *definition=nl_folder(id);assert(definition);
        char expected[160];const char *p=definition->path;
        if(*p=='S' || *p=='Y')snprintf(expected,sizeof(expected),"/CiukiOS/%s%s",*p=='S'?"Shared":"System",p+1);
        else snprintf(expected,sizeof(expected),"%s",p);
        assert(nl_name_machine_path(id,true) && !strcmp(expected,nl_name_machine_path(id,true)));
    }
    assert(!strcmp(nl_name_machine_path(34,false),"/Documents/Desktop") && !nl_name_machine_path(4,true));
    assert(!nl_allocation_encode(&a,allocation_row,512,&n));
    g.bundle.tables[1]=(struct nl_table){.header={.identity=identity},.kind=NL_ALLOCATION,.count=1,.records=allocation_row};
    struct nl_view_ops ops={.root=root,.child=child,.check=check,.admit=admit,.source=source,.next=next};
    struct nl_views views={0}; assert(!nl_views_prepare(&views,&g,&ops)); assert(shadow_checks==4);
    struct security_subject user={.credential={.version=1,.size=64,.uid=1000},.live=true};
    struct nl_view_result *r=calloc(1,sizeof(*r)),*other=calloc(1,sizeof(*other)); assert(r && other);
    assert(!nl_view_walk(&views,&user,0,"\\wInDoWs\\TEMP\\private.tmp",false,r)); assert(r->node==&objects[14]);
    assert(source_checks==2 && !strcmp(r->cursor.logical,"/wInDoWs/TEMP/private.tmp"));
    assert(nl_view_walk(&views,&user,&r->cursor,"..",false,other)==-ENOTDIR);
    assert(!nl_view_walk(&views,&user,0,"/Windows/TEMP",false,r));
    assert(!nl_view_walk(&views,&user,&r->cursor,".",false,other)); assert(other->node==&objects[13]);
    assert(!nl_view_walk(&views,&user,&other->cursor,"..",false,r)); assert(r->node==&objects[4]);
    assert(!nl_view_walk(&views,&user,&r->cursor,"..",false,other)); assert(other->node==&objects[0]);
    assert(!nl_view_walk(&views,&user,0,"/CiukiOS/Shared/DOCUME~7/shared.txt",false,r)); assert(r->node==&objects[8]);
    assert(strstr(r->cursor.logical,"/Documents/shared.txt"));
    assert(nl_view_walk(&views,&user,0,"/WindowsOld/app.ini",false,r)==-ENOENT);
    assert(!nl_view_walk(&views,&user,0,"/Windows/new.ini",true,r)); assert(!r->node && r->parent==&objects[4]);
    assert(nl_view_walk(&views,&user,0,"/Windows/new.ini/",true,r)==-ENOENT);
    assert(nl_view_walk(&views,&user,0,"/Windows/app.ini/",false,r)==-ENOTDIR);
    assert(nl_view_walk(&views,&user,0,"/CiukiOS/Users/Alice/Secret/..",false,r)==-EACCES);
    user.credential.uid=501; assert(nl_view_walk(&views,&user,0,"/Windows/TEMP/private.tmp",false,r)<0);
    user.credential.uid=1000; user.live=false; assert(nl_view_walk(&views,&user,0,"/Windows",false,r)==-EACCES); user.live=true;
    user.credential.size=63; assert(nl_view_walk(&views,&user,0,"/Windows",false,r)==-EACCES); user.credential.size=64;
    assert(!nl_view_walk(&views,&user,0,"/Windows",false,r));
    r->cursor.generation--; assert(nl_view_walk(&views,&user,&r->cursor,"app.ini",false,other)==-ESTALE);
    assert(!nl_view_walk(&views,&user,0,"/Windows",false,r));
    struct nl_view_iterator iterator={0}; unsigned items=0,temporary=0,ini=0;
    int enumeration;
    while(!(enumeration=nl_view_next(&views,&user,&r->cursor,&iterator,other))) {
        items++; temporary+=other->node==&objects[13]; ini+=other->node==&objects[5];
        assert(other->parent==&objects[4]);
    }
    assert(enumeration==-ENOENT && items==2 && temporary==1 && ini==1);
    iterator.generation--; assert(nl_view_next(&views,&user,&r->cursor,&iterator,other)==-ESTALE);
    iterator=(struct nl_view_iterator){0}; user.credential.uid=501; items=0;
    assert(nl_view_next(&views,&user,&r->cursor,&iterator,other)==-ESTALE);
    assert(!nl_view_walk(&views,&user,0,"/Windows",false,r));
    while(!(enumeration=nl_view_next(&views,&user,&r->cursor,&iterator,other))) items++;
    assert(enumeration==-ENOENT && items==1); user.credential.uid=1000;
    assert(!nl_view_walk(&views,&user,0,"/Windows",false,r));
    struct security_subject replacement=user;
    assert(nl_view_walk(&views,&replacement,&r->cursor,"app.ini",false,other)==-ESTALE);
    user.credential.session_id++;
    assert(nl_view_walk(&views,&user,&r->cursor,"app.ini",false,other)==-ESTALE);user.credential.session_id--;
    user.credential.uid=0;
    assert(!nl_view_walk(&views,&user,0,"/Windows/TEMP",false,other) && other->node==&objects[16]);
    user.credential.uid=1000;
    assert(!nl_view_walk(&views,&user,0,"/Windows",false,r));
    iterator=(struct nl_view_iterator){0};missing_temporary=true;
    assert(!nl_view_next(&views,&user,&r->cursor,&iterator,other) && other->node==&objects[5]);
    assert(nl_view_next(&views,&user,&r->cursor,&iterator,other)==-EIO);
    struct nl_view_iterator failed=iterator;
    assert(nl_view_next(&views,&user,&r->cursor,&iterator,other)==-EIO && !memcmp(&failed,&iterator,sizeof(iterator)));
    missing_temporary=false;
    assert(!nl_view_next(&views,&user,&r->cursor,&iterator,other) && other->node==&objects[13]);
    struct nl_views saved=views; shadow=true; assert(nl_views_prepare(&views,&g,&ops)==-EEXIST); assert(!memcmp(&views,&saved,sizeof(views))); shadow=false;
    alias(rows[1],"/System","/Windows",1,45); alias(rows[2],"/Windows","/System",1,77);
    assert(nl_views_prepare(&views,&g,&ops)==-FS_ELOOP);
    alias(rows[1],"/System","/System/Child",1,45); assert(nl_views_prepare(&views,&g,&ops)==-FS_ELOOP);
    alias(rows[1],"/System","/CiukiOS/System",1,45); alias(rows[2],"/Windows","/CiukiOS/System/Compat/Windows",1,77);
    assert(!nl_views_prepare(&views,&g,&ops));
    uint8_t policy_row[512],body[224]={0}; strcpy((char *)body,"/CiukiOS/Shared/Documents/shared.txt");
    nl_put32(body+160,POLICY_CREATOR); nl_put32(body+164,2); nl_put32(body+168,1000);
    nl_put64(body+176,11); nl_put64(body+184,20); body[192]=7;
    assert(!nl_record_build(NL_POLICY,&identity,body,sizeof(body),policy_row,512,&n));
    g.bundle.tables[2]=(struct nl_table){.header={.identity=identity},.kind=NL_POLICY,.count=1,.records=policy_row};
    struct policy_label label={.kind=POLICY_PROGRAM}; uint8_t proof[32]={7};
    assert(nl_view_exception(&views,(char *)body,12,20,proof,&label)==-ESTALE); assert(label.kind==POLICY_PROGRAM);
    assert(!nl_view_exception(&views,(char *)body,11,20,proof,&label)); assert(label.kind==POLICY_CREATOR && label.uid==1000);
    label.kind=POLICY_SECRET; assert(nl_view_exception(&views,(char *)body,11,20,proof,&label)==-EACCES);
    struct owner_store *owners=calloc(1,sizeof(*owners)); assert(owners); owners->volume=77;
    struct policy_volume policy={0}; assert(!policy_native_prepare(&policy,77,1,owners)); policy.ready=true;
    const char *sealed[]={"/CiukiOS/System/HWPROF.CFG","/CiukiOS/System/DOSBOOT.CFG","/CiukiOS/System/Settings/clock.cfg",
        "/CiukiOS/System/Settings/performance.cfg","/CiukiOS/System/Settings/accel123.cfg","/CiukiOS/System/SFC.PND"};
    for(unsigned i=0;i<sizeof(sealed)/sizeof(*sealed);i++) { label=label_path(&policy,sealed[i]); assert(label.kind==POLICY_SEALED && label.anchor); }
    label=label_path(&policy,"/CiukiOS/System/Compat/Windows/SYSTEM.CRG.1"); assert(label.kind==POLICY_SECRET);
    label=label_path(&policy,"/CiukiOS/System/Compat/Windows/new-app-dir"); assert(label.kind==POLICY_PROGRAM);
    free(owners); free(r); free(other);
    puts("native views: component/SFN/parent/session/cycle/shadow/generation/object exceptions and native policy PASS");
}
