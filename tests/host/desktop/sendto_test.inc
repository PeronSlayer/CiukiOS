/* SPDX-License-Identifier: MIT -- native providers through the production model. */
#define BC_TEST_ALL (~0u)
/* Existing behavior fixtures select a fresh row immediately before each call.
 * Stale-selection regressions below pass their retained record directly. */
static int bc_test_update_index(const struct fm_vfs *fs,const char *root,unsigned index,
    enum fm_briefcase_action action,const struct fm_send_callbacks *cb)
{
    if(index==BC_TEST_ALL)return fm_briefcase_update(fs,root,NULL,action,cb);
    struct fm_briefcase b={0};int e=fm_briefcase_open(fs,root,0,&b);
    if(!e)e=index<b.count?fm_briefcase_update(fs,root,&b.records[index],action,cb):-EINVAL;
    fm_briefcase_free(&b);return e;
}
static enum fm_briefcase_state bc_test_state(const char *root,const char *member)
{
    struct fm_briefcase *b=calloc(1,sizeof(*b));assert(b);assert(!fm_briefcase_open(&fake_vfs,root,0,b));
    int index=-1;for(unsigned i=0;i<b->count;i++)if(!strcmp(b->records[i].member,member))index=(int)i;assert(index>=0);
    enum fm_briefcase_state state;assert(!fm_briefcase_status(&fake_vfs,b,(unsigned)index,&state,NULL));fm_briefcase_free(b);free(b);return state;
}
static unsigned bc_test_index(const char *root,const char *member)
{
    struct fm_briefcase *b=calloc(1,sizeof(*b));assert(b);assert(!fm_briefcase_open(&fake_vfs,root,0,b));
    unsigned index=BC_TEST_ALL;for(unsigned i=0;i<b->count;i++)if(!strcmp(b->records[i].member,member))index=i;
    fm_briefcase_free(b);free(b);assert(index!=BC_TEST_ALL);return index;
}
static int send_cancel(void *ctx) { unsigned *n=ctx;return !(*n)--; }
static int bc_test_owner(uint32_t pid,uint32_t *actual,uint64_t *start)
{ if(pid==999999)return -ESRCH;*actual=pid?pid:42;*start=123;return 0; }
static uint64_t bc_test_bytes(const char *path)
{
    int n=fake_lookup(path);if(n<0)return 0;
    uint64_t h=UINT64_C(1469598103934665603);
    for(unsigned i=0;i<fake_nodes[n].meta.size;i++) { h^=fake_nodes[n].data[i];h*=UINT64_C(1099511628211); }
    return h;
}
static void bc_test_clean(void)
{
    fake_assert_clean();
    for(unsigned i=0;i<FAKE_NODES;i++)if(fake_nodes[i].live) {
        assert(!strstr(fake_nodes[i].path,".bc-"));
        assert(!strstr(fake_nodes[i].path,".ciuki-briefcase."));
    }
}
static void bc_test_repeated_update(const struct fm_vfs *fs,const char *root,const char *member,enum fm_briefcase_state expected)
{
    struct fm_briefcase *b=calloc(1,sizeof(*b));assert(b);assert(!fm_briefcase_open(fs,root,0,b));
    unsigned index=bc_test_index(root,member);uint64_t baseline=b->records[index].baseline;
    char local[FM_PATH],source[FM_PATH];snprintf(local,sizeof(local),"%s/%s",root,member);strcpy(source,b->records[index].source);
    uint64_t original_bytes=bc_test_bytes(source),local_bytes=bc_test_bytes(local);fm_briefcase_free(b);
    for(unsigned repeat=0;repeat<3;repeat++) {
        assert(!bc_test_update_index(fs,root,BC_TEST_ALL,FM_BC_UPDATE,NULL));
        int error=expected==FM_BC_CONFLICT?-EEXIST:expected==FM_BC_UNAVAILABLE?-EIO:-ENOENT;
        assert(bc_test_update_index(fs,root,index,FM_BC_UPDATE,NULL)==error);
        assert(!fm_briefcase_open(fs,root,0,b));assert(b->records[index].baseline==baseline);
        enum fm_briefcase_state state;assert(!fm_briefcase_status(fs,b,index,&state,NULL) && state==expected);
        assert(bc_test_bytes(source)==original_bytes && bc_test_bytes(local)==local_bytes);fm_briefcase_free(b);
    }
    free(b);
}
static int bc_denied_stat(void *ctx,const char *path,struct fm_meta *meta)
{ return !strcmp(path,"/work/a.txt")?-EACCES:fake_vfs.stat_path(ctx,path,meta); }
static unsigned bc_guard_acquires,bc_guard_releases;
static int bc_guard_test(unsigned acquire)
{ if(acquire)bc_guard_acquires++;else bc_guard_releases++;return 0; }
/* Edit after returning the metadata for a completed classification read.
 * Deliberately retain size and FAT timestamp: content is the authority. */
static const char *bc_race_trigger,*bc_race_edit;
static unsigned bc_race_visits,bc_race_at;
static int bc_race_create,bc_race_fired,bc_race_output;
static void bc_race_change(void)
{
    int node=fake_lookup(bc_race_edit);
    if(bc_race_create) { assert(node<0);node=fake_file(bc_race_edit,8,99); }
    else { assert(node>=0);fake_nodes[node].data[0]=99; }
    bc_race_fired=1;
}
static int bc_race_stat(void *ctx,const char *path,struct fm_meta *meta)
{
    int e=fake_vfs.stat_path(ctx,path,meta);
    if(!strcmp(path,bc_race_trigger) && ++bc_race_visits==bc_race_at)bc_race_change();
    return e;
}
static int bc_race_sync(void *ctx,int fd)
{
    int e=fake_vfs.sync(ctx,fd);
    if(!e && fd==bc_race_output && !bc_race_fired && !bc_race_at)bc_race_change();
    return e;
}
static int bc_race_open(void *ctx,const char *path,int make)
{
    int fd=fake_vfs.open(ctx,path,make);
    if(fd>=0 && make && strstr(path,".bc-"))bc_race_output=fd;
    return fd;
}
static int bc_save_race_rename(void *ctx,const char *from,const char *to)
{
    if(!strcmp(to,"/Documents/Desktop/My Briefcase/.ciuki-briefcase")) {
        bc_race_change();return -EIO;
    }
    return fake_vfs.rename(ctx,from,to);
}
static void briefcase_publication_tests(void)
{
    const char *root="/Documents/Desktop/My Briefcase",*original="/work/a.txt",*copy="/Documents/Desktop/My Briefcase/a.txt";
    struct { enum fm_briefcase_action action;unsigned reverse,source,current,missing,late; } cases[]={
        {FM_BC_UPDATE,0,0,0,0,0},{FM_BC_UPDATE,1,0,0,0,0},
        {FM_BC_UPDATE,0,1,0,0,0},{FM_BC_UPDATE,1,1,0,0,0},
        {FM_BC_KEEP_ORIGINAL,0,0,0,0,0},{FM_BC_KEEP_COPY,1,0,0,0,0},
        {FM_BC_UPDATE,0,1,1,0,0},
        {FM_BC_KEEP_ORIGINAL,0,0,0,1,0},{FM_BC_KEEP_COPY,1,0,0,1,0},
        {FM_BC_UPDATE,0,0,0,0,1},{FM_BC_UPDATE,1,1,0,0,1}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(*cases);i++) {
        baseline();char *paths[]={"/work/a.txt"};assert(!fm_briefcase_add(&fake_vfs,root,paths,1,NULL));
        const char *from=cases[i].reverse?copy:original,*to=cases[i].reverse?original:copy;
        if(!cases[i].current)fake_nodes[fake_lookup(from)].data[0]=55;
        if(cases[i].missing)assert(!fake_vfs.unlink(NULL,to));
        uint64_t manifest=bc_test_bytes("/Documents/Desktop/My Briefcase/.ciuki-briefcase");
        bc_race_trigger=copy;bc_race_edit=cases[i].source?from:to;
        bc_race_at=cases[i].late?0:cases[i].missing && !cases[i].reverse?1:2;
        bc_race_visits=0;bc_race_fired=0;bc_race_create=(int)cases[i].missing;bc_race_output=-1;
        struct fm_vfs fs=fake_vfs;fs.stat_path=bc_race_stat;fs.sync=bc_race_sync;fs.open=bc_race_open;
        int e=bc_test_update_index(&fs,root,0,cases[i].action,NULL);
        assert(bc_race_fired);assert(e==-EBUSY);
        assert(fake_nodes[fake_lookup(bc_race_edit)].data[0]==99);
        assert(manifest==bc_test_bytes("/Documents/Desktop/My Briefcase/.ciuki-briefcase"));
        bc_test_clean();
    }
    puts("PASS fx-bc Briefcase publication: classified fingerprints survive concurrent edits in both directions, explicit choices, current pairs, missing targets and staging");
}
static void briefcase_folder_update_tests(void)
{
    baseline();fake_create("/work/tree",FM_DIR);fake_create("/work/tree/sub",FM_DIR);
    fake_file("/work/tree/sub/child.txt",8,11);
    fake_create("/work/tree-other",FM_DIR);fake_file("/work/tree-other/child.txt",8,12);
    const char *root="/Documents/Desktop/My Briefcase";
    char *paths[]={"/work/tree","/work/tree-other","/work/a.txt"};
    assert(!fm_briefcase_add(&fake_vfs,root,paths,3,NULL));
    fake_nodes[fake_lookup("/work/tree/sub/child.txt")].data[0]=55;
    fake_nodes[fake_lookup("/work/tree-other/child.txt")].data[0]=66;
    fake_nodes[fake_lookup("/work/a.txt")].data[0]=77;
    fake_file("/work/tree/sub/new.txt",8,31);
    fake_create("/Documents/Desktop/My Briefcase/tree/newdir",FM_DIR);
    fake_create("/Documents/Desktop/My Briefcase/tree/newdir/deeper",FM_DIR);
    fake_file("/Documents/Desktop/My Briefcase/tree/newdir/deeper/local.txt",8,32);
    fake_create("/work/tree/sub/newdir",FM_DIR);fake_file("/work/tree/sub/newdir/source.txt",8,33);
    fake_file("/work/tree-other/unselected.txt",8,34);
    unsigned selected=bc_test_index(root,"tree");
    assert(!bc_test_update_index(&fake_vfs,root,selected,FM_BC_UPDATE,NULL));
    assert(fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/child.txt")].data[0]==55);
    assert(fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/new.txt")>=0);
    assert(fake_lookup("/work/tree/newdir/deeper/local.txt")>=0);
    assert(fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/newdir/source.txt")>=0);
    assert(fake_lookup("/Documents/Desktop/My Briefcase/tree-other/unselected.txt")==-1);
    assert(bc_test_state(root,"tree/sub/child.txt")==FM_BC_CURRENT);
    assert(bc_test_state(root,"tree-other/child.txt")==FM_BC_UPDATE_COPY);
    assert(bc_test_state(root,"a.txt")==FM_BC_UPDATE_COPY);
    fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/child.txt")].data[0]=88;
    assert(!bc_test_update_index(&fake_vfs,root,selected,FM_BC_UPDATE,NULL));
    assert(fake_nodes[fake_lookup("/work/tree/sub/child.txt")].data[0]==88);
    /* A conflict remains visible without preventing other selected children
     * from updating, as for Update All. Forced choices also cover the subtree. */
    fake_nodes[fake_lookup("/work/tree/sub/child.txt")].data[0]=89;
    fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/child.txt")].data[0]=90;
    fake_nodes[fake_lookup("/work/tree/sub/new.txt")].data[0]=91;
    assert(!bc_test_update_index(&fake_vfs,root,selected,FM_BC_UPDATE,NULL));
    assert(bc_test_state(root,"tree/sub/child.txt")==FM_BC_CONFLICT);
    assert(fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/new.txt")].data[0]==91);
    assert(!bc_test_update_index(&fake_vfs,root,selected,FM_BC_KEEP_ORIGINAL,NULL));
    assert(fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/child.txt")].data[0]==89);
    fake_nodes[fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/child.txt")].data[0]=92;
    assert(!bc_test_update_index(&fake_vfs,root,selected,FM_BC_KEEP_COPY,NULL));
    assert(fake_nodes[fake_lookup("/work/tree/sub/child.txt")].data[0]==92);
    assert(!bc_test_update_index(&fake_vfs,root,selected,FM_BC_UPDATE,NULL));
    bc_test_clean();puts("PASS fx-bc selected Briefcase folder: recursive updates, new descendants in both directions, selection boundary and repeat");
}
static void briefcase_creation_race_tests(void)
{
    const char *root="/Documents/Desktop/My Briefcase";
    for(unsigned discovery=0;discovery<3;discovery++) {
        baseline();fake_create("/work/tree",FM_DIR);char *paths[]={"/work/tree"};
        assert(!fm_briefcase_add(&fake_vfs,root,paths,1,NULL));
        int reverse=discovery==2;
        const char *source=discovery?reverse?"/Documents/Desktop/My Briefcase/tree/new.txt":"/work/tree/new.txt":"/work/a.txt";
        const char *target=discovery?reverse?"/work/tree/new.txt":"/Documents/Desktop/My Briefcase/tree/new.txt":"/Documents/Desktop/My Briefcase/a.txt";
        if(discovery)fake_file(source,8,55);
        uint64_t manifest=bc_test_bytes("/Documents/Desktop/My Briefcase/.ciuki-briefcase");
        bc_race_trigger=target;bc_race_edit=target;bc_race_at=1;
        bc_race_visits=0;bc_race_fired=0;bc_race_create=1;
        struct fm_vfs fs=fake_vfs;fs.stat_path=bc_race_stat;
        char *addition[]={"/work/a.txt"};
        int e=discovery?bc_test_update_index(&fs,root,bc_test_index(root,"tree"),FM_BC_UPDATE,NULL):fm_briefcase_add(&fs,root,addition,1,NULL);
        assert(bc_race_fired && e==-EBUSY);
        assert(fake_nodes[fake_lookup(target)].data[0]==99);
        assert(manifest==bc_test_bytes("/Documents/Desktop/My Briefcase/.ciuki-briefcase"));
        bc_test_clean();
    }
    baseline();struct fm_briefcase *b=calloc(1,sizeof(*b));assert(b);
    assert(!fm_briefcase_open(&fake_vfs,root,1,b));fm_briefcase_free(b);free(b);
    uint64_t manifest=bc_test_bytes("/Documents/Desktop/My Briefcase/.ciuki-briefcase");
    struct fm_vfs fs=fake_vfs;fs.rename=bc_save_race_rename;
    bc_race_edit="/Documents/Desktop/My Briefcase/a.txt";bc_race_create=0;bc_race_fired=0;
    char *addition[]={"/work/a.txt"};assert(fm_briefcase_add(&fs,root,addition,1,NULL)==-EIO);
    assert(bc_race_fired && fake_lookup(bc_race_edit)>=0);
    assert(fake_nodes[fake_lookup(bc_race_edit)].data[0]==99);
    assert(manifest==bc_test_bytes("/Documents/Desktop/My Briefcase/.ciuki-briefcase"));bc_test_clean();
    puts("PASS fx-bc Briefcase creation races: import and new descendants in both directions retain concurrent creations and unchanged relationships");
}
/* Finish a cooperating window's Split just before this worker acquires its
 * lock. Resolution before the lock would still use the obsolete manifest. */
static const char *bc_selection_split_root;
static int bc_selection_lock_open(void *ctx,const char *path,int make)
{
    if(make && bc_selection_split_root && strstr(path,"/.ciuki-briefcase.lock")) {
        const char *root=bc_selection_split_root;bc_selection_split_root=NULL;
        /* Publish the other writer's completed one-record manifest at this
         * lock handoff. A nested public Split would reacquire the broker's
         * transaction guard, which is deliberately nonrecursive. */
        char manifest[FM_PATH];assert(!fm_join(manifest,root,".ciuki-briefcase"));
        int node=fake_lookup(manifest);assert(node>=0 && fake_lookup(path)<0);
        uint8_t *data=fake_nodes[node].data;unsigned record_bytes=2u*FM_PATH+16u;
        assert(!memcmp(data,"CIUKBC01",8) && desk_link_get32(data+8)==2);
        memmove(data+12,data+12+record_bytes,record_bytes);desk_link_put32(data+8,1);
        fake_nodes[node].meta.size=12+record_bytes;
    }
    return fake_vfs.open(ctx,path,make);
}
static void briefcase_selection_tests(void)
{
    const char *root="/Documents/Desktop/My Briefcase";
    const char *manifest_path="/Documents/Desktop/My Briefcase/.ciuki-briefcase";
    for(unsigned variant=0;variant<5;variant++)for(unsigned action=FM_BC_UPDATE;action<=FM_BC_SPLIT;action++) {
        baseline();char *paths[]={"/work/a.txt","/work/b.txt"};
        assert(!fm_briefcase_add(&fake_vfs,root,paths,2,NULL));
        struct fm_briefcase displayed={0};assert(!fm_briefcase_open(&fake_vfs,root,0,&displayed));
        assert(!strcmp(displayed.records[0].member,"a.txt") && !strcmp(displayed.records[1].member,"b.txt"));
        int shifted=variant==1 || variant==4;
        const struct fm_briefcase_record *selected=&displayed.records[shifted?1:0];
        if(variant==4)bc_selection_split_root=root;
        else assert(!fm_briefcase_update(&fake_vfs,root,&displayed.records[0],FM_BC_SPLIT,NULL));
        if(variant==2 || variant==3) {
            /* The same relative name can acquire a different original or
             * change from file to directory while the old sheet is open. */
            assert(!fake_vfs.unlink(NULL,"/Documents/Desktop/My Briefcase/a.txt"));
            if(variant==2) { fake_create("/else",FM_DIR);fake_file("/else/a.txt",8,41); }
            else { assert(!fake_vfs.unlink(NULL,"/work/a.txt"));fake_create("/work/a.txt",FM_DIR); }
            char *replacement[]={variant==2?"/else/a.txt":"/work/a.txt"};
            assert(!fm_briefcase_add(&fake_vfs,root,replacement,1,NULL));
        }
        int original=fake_lookup("/work/b.txt"),copy=fake_lookup("/Documents/Desktop/My Briefcase/b.txt");
        fake_nodes[original].data[0]=55;
        if(!shifted || action!=FM_BC_UPDATE)fake_nodes[copy].data[0]=99;
        uint64_t manifest=bc_test_bytes(manifest_path),a_original=bc_test_bytes("/work/a.txt");
        uint64_t a_copy=bc_test_bytes("/Documents/Desktop/My Briefcase/a.txt");
        uint64_t b_original=bc_test_bytes("/work/b.txt"),b_copy=bc_test_bytes("/Documents/Desktop/My Briefcase/b.txt");
        struct fm_vfs fs=fake_vfs;if(variant==4)fs.open=bc_selection_lock_open;
        int e=fm_briefcase_update(&fs,root,selected,(enum fm_briefcase_action)action,NULL);
        if(!shifted) {
            assert(e==-EBUSY);assert(manifest==bc_test_bytes(manifest_path));
            assert(b_original==bc_test_bytes("/work/b.txt") && b_copy==bc_test_bytes("/Documents/Desktop/My Briefcase/b.txt"));
        } else {
            assert(!e && !bc_selection_split_root);
            if(action==FM_BC_SPLIT) {
                struct fm_briefcase current={0};assert(!fm_briefcase_open(&fake_vfs,root,0,&current));
                assert(!current.count);fm_briefcase_free(&current);
                assert(b_original==bc_test_bytes("/work/b.txt") && b_copy==bc_test_bytes("/Documents/Desktop/My Briefcase/b.txt"));
            } else {
                int node=fake_lookup(action==FM_BC_KEEP_COPY?"/work/b.txt":"/Documents/Desktop/My Briefcase/b.txt");
                assert(fake_nodes[node].data[0]==(action==FM_BC_KEEP_COPY?99:55));
                assert(bc_test_state(root,"b.txt")==FM_BC_CURRENT);
            }
        }
        assert(a_original==bc_test_bytes("/work/a.txt") && a_copy==bc_test_bytes("/Documents/Desktop/My Briefcase/a.txt"));
        fm_briefcase_free(&displayed);bc_test_clean();
    }
    puts("PASS fx-bc Briefcase row identity: all four actions reject removed/rebound/type-changed rows, resolve compacted rows and validate after lock acquisition");
}
static void briefcase_tests(void)
{
    baseline();fake_create("/work/tree",FM_DIR);fake_create("/work/tree/sub",FM_DIR);fake_file("/work/tree/sub/c.txt",100,4);
    static const char root[]="/Documents/Desktop/My Briefcase";
    char *paths[]={"/work/a.txt","/work/b.txt","/work/tree"};
    fake_short_io=1;int added=fm_briefcase_add(&fake_vfs,root,paths,3,NULL);if(added)fprintf(stderr,"briefcase add=%d\n",added);assert(!added);fake_short_io=0;
    assert(fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/c.txt")>=0);
    assert(bc_test_state(root,"a.txt")==FM_BC_CURRENT);
    unsigned a=bc_test_index(root,"a.txt"),b=bc_test_index(root,"b.txt");
    int original=fake_lookup("/work/a.txt"),copy=fake_lookup("/Documents/Desktop/My Briefcase/a.txt");
    fake_nodes[original].data[0]^=1;assert(bc_test_state(root,"a.txt")==FM_BC_UPDATE_COPY);
    assert(!bc_test_update_index(&fake_vfs,root,a,FM_BC_UPDATE,NULL));copy=fake_lookup("/Documents/Desktop/My Briefcase/a.txt");assert(fake_nodes[original].data[0]==fake_nodes[copy].data[0]);
    int bo=fake_lookup("/work/b.txt"),bl=fake_lookup("/Documents/Desktop/My Briefcase/b.txt");fake_nodes[bl].data[2]^=1;
    assert(bc_test_state(root,"b.txt")==FM_BC_UPDATE_ORIGINAL);
    assert(!bc_test_update_index(&fake_vfs,root,b,FM_BC_UPDATE,NULL));bo=fake_lookup("/work/b.txt");assert(fake_nodes[bo].data[2]==fake_nodes[bl].data[2]);
    fake_nodes[original].data[1]^=1;fake_nodes[copy].data[2]^=1;
    unsigned char saved=fake_nodes[copy].data[2];assert(bc_test_state(root,"a.txt")==FM_BC_CONFLICT);
    bc_test_repeated_update(&fake_vfs,root,"a.txt",FM_BC_CONFLICT);
    assert(bc_test_update_index(&fake_vfs,root,a,FM_BC_UPDATE,NULL)==-EEXIST);assert(fake_nodes[copy].data[2]==saved);
    fake_nodes[bo].data[3]^=1;assert(!bc_test_update_index(&fake_vfs,root,BC_TEST_ALL,FM_BC_UPDATE,NULL));
    bl=fake_lookup("/Documents/Desktop/My Briefcase/b.txt");assert(fake_nodes[bl].data[3]==fake_nodes[bo].data[3] && bc_test_state(root,"a.txt")==FM_BC_CONFLICT);
    assert(!bc_test_update_index(&fake_vfs,root,a,FM_BC_KEEP_ORIGINAL,NULL));copy=fake_lookup("/Documents/Desktop/My Briefcase/a.txt");assert(bc_test_state(root,"a.txt")==FM_BC_CURRENT);
    fake_nodes[original].data[4]^=1;fake_nodes[copy].data[5]^=1;
    assert(!bc_test_update_index(&fake_vfs,root,a,FM_BC_KEEP_COPY,NULL));original=fake_lookup("/work/a.txt");assert(bc_test_state(root,"a.txt")==FM_BC_CURRENT);
    fake_file("/work/tree/new.txt",8,3);fake_file("/Documents/Desktop/My Briefcase/tree/sub/local.txt",13,2);
    fake_create("/Documents/Desktop/My Briefcase/tree/localdir",FM_DIR);fake_file("/Documents/Desktop/My Briefcase/tree/localdir/new.txt",3,1);
    assert(!bc_test_update_index(&fake_vfs,root,BC_TEST_ALL,FM_BC_UPDATE,NULL));
    assert(fake_lookup("/Documents/Desktop/My Briefcase/tree/new.txt")>=0 && fake_lookup("/work/tree/sub/local.txt")>=0 && fake_lookup("/work/tree/localdir/new.txt")>=0);
    assert(!fake_vfs.unlink(NULL,"/work/a.txt"));assert(bc_test_state(root,"a.txt")==FM_BC_ORPHAN);
    bc_test_repeated_update(&fake_vfs,root,"a.txt",FM_BC_ORPHAN);
    assert(bc_test_update_index(&fake_vfs,root,a,FM_BC_UPDATE,NULL)==-ENOENT);
    assert(!bc_test_update_index(&fake_vfs,root,a,FM_BC_KEEP_COPY,NULL));assert(fake_lookup("/work/a.txt")>=0);
    assert(!fake_vfs.unlink(NULL,"/Documents/Desktop/My Briefcase/a.txt"));assert(bc_test_state(root,"a.txt")==FM_BC_COPY_MISSING);
    bc_test_repeated_update(&fake_vfs,root,"a.txt",FM_BC_COPY_MISSING);
    assert(!bc_test_update_index(&fake_vfs,root,a,FM_BC_KEEP_ORIGINAL,NULL));
    original=fake_lookup("/work/a.txt");copy=fake_lookup("/Documents/Desktop/My Briefcase/a.txt");
    struct fm_vfs unavailable=fake_vfs;unavailable.stat_path=bc_denied_stat;
    bc_test_repeated_update(&unavailable,root,"a.txt",FM_BC_UNAVAILABLE);
    fake_nodes[original].data[0]^=2;strcpy(fake_readonly,root);
    assert(bc_test_update_index(&fake_vfs,root,a,FM_BC_UPDATE,NULL)==-EROFS);fake_readonly[0]=0;
    assert(bc_test_state(root,"a.txt")==FM_BC_UPDATE_COPY);
    unsigned until=0;struct fm_send_callbacks cb={&until,send_cancel};saved=fake_nodes[copy].data[0];
    assert(bc_test_update_index(&fake_vfs,root,a,FM_BC_UPDATE,&cb)==-ECANCELED);assert(fake_nodes[copy].data[0]==saved);
    char *collision[]={"/dest/a.txt"};fake_file(collision[0],4,42);assert(fm_briefcase_add(&fake_vfs,root,collision,1,NULL)==-EEXIST);
    struct fm_briefcase *nested=calloc(1,sizeof(*nested));assert(nested);assert(fm_briefcase_open(&fake_vfs,"/Documents/Desktop/My Briefcase/Nested",1,nested)==-EINVAL);free(nested);
    assert(!bc_test_update_index(&fake_vfs,root,bc_test_index(root,"tree"),FM_BC_SPLIT,NULL));
    nested=calloc(1,sizeof(*nested));assert(nested);assert(!fm_briefcase_open(&fake_vfs,root,0,nested));assert(nested->count==2);fm_briefcase_free(nested);free(nested);
    assert(fake_lookup("/work/tree/sub/c.txt")>=0 && fake_lookup("/Documents/Desktop/My Briefcase/tree/sub/c.txt")>=0);
    /* A live or incomplete lock is never stolen; dead-process recovery is exact. */
    uint8_t lock[20]={0};memcpy(lock,"BCLK",4);desk_link_put32(lock+4,999999);lock[8]=123;
    assert(!fm_write_new(&fake_vfs,"/Documents/Desktop/My Briefcase/.ciuki-briefcase.lock",lock,sizeof(lock)));
    fm_undo_owner_hook=bc_test_owner;fm_transaction_guard_hook=bc_guard_test;
    bc_guard_acquires=bc_guard_releases=0;assert(!bc_test_update_index(&fake_vfs,root,BC_TEST_ALL,FM_BC_UPDATE,NULL));
    desk_link_put32(lock+4,42);assert(!fm_write_new(&fake_vfs,"/Documents/Desktop/My Briefcase/.ciuki-briefcase.lock",lock,sizeof(lock)));
    assert(bc_test_update_index(&fake_vfs,root,BC_TEST_ALL,FM_BC_UPDATE,NULL)==-EBUSY);
    assert(!fake_vfs.unlink(NULL,"/Documents/Desktop/My Briefcase/.ciuki-briefcase.lock"));fm_undo_owner_hook=NULL;
    assert(bc_guard_acquires==2 && bc_guard_releases==2);fm_transaction_guard_hook=NULL;
    assert(!fake_vfs.unlink(NULL,"/work/a.txt"));assert(!fake_vfs.unlink(NULL,"/Documents/Desktop/My Briefcase/a.txt"));
    assert(bc_test_state(root,"a.txt")==FM_BC_BOTH_MISSING);
    bc_test_repeated_update(&fake_vfs,root,"a.txt",FM_BC_BOTH_MISSING);
    assert(!bc_test_update_index(&fake_vfs,root,a,FM_BC_SPLIT,NULL));
    fake_assert_clean();puts("PASS fx-bc Send To Briefcase: persistent relationships, recursive copies/new children both ways, content-based status, conflict choices, split, missing copies, write protection, cancellation, collisions, nesting and live/stale locks");
}
struct mail_creation_probe {
    unsigned phase,attempts,created,removed;
    int output,error;
};
static int mail_probe_open(void *ctx,const char *path,int make)
{
    struct mail_creation_probe *p=ctx;
    if(make) { p->attempts++;if(p->phase==1)return p->error; }
    int fd=fake_vfs.open(fake_vfs.ctx,path,make);
    if(make && fd>=0) { p->created++;p->output=fd; }return fd;
}
static int mail_probe_write(void *ctx,int fd,const void *bytes,unsigned n)
{
    struct mail_creation_probe *p=ctx;
    return p->phase==2 && fd==p->output?p->error:fake_vfs.write(fake_vfs.ctx,fd,bytes,n);
}
static int mail_probe_sync(void *ctx,int fd)
{
    struct mail_creation_probe *p=ctx;
    return p->phase==3 && fd==p->output?p->error:fake_vfs.sync(fake_vfs.ctx,fd);
}
static int mail_probe_close(void *ctx,int fd)
{
    struct mail_creation_probe *p=ctx;int e=fake_vfs.close(fake_vfs.ctx,fd);
    return p->phase==4 && fd==p->output?p->error:e;
}
static int mail_probe_unlink(void *ctx,const char *path)
{
    struct mail_creation_probe *p=ctx;p->removed++;return fake_vfs.unlink(fake_vfs.ctx,path);
}
static void mail_creation_tests(void)
{
    char *paths[]={"/work/a.txt"};char out[FM_PATH];
    for(unsigned mapi=0;mapi<2;mapi++)for(unsigned phase=1;phase<=4;phase++) {
        unsigned errors=phase==1?3:1;
        for(unsigned i=0;i<errors;i++) {
            struct mail_creation_probe p={.phase=phase,.output=-1,.error=i==1?-EACCES:i==2?-EIO:phase==1?-EEXIST:-EIO};
            struct fm_vfs fs=fake_vfs;fs.ctx=&p;fs.open=mail_probe_open;fs.write=mail_probe_write;
            fs.sync=mail_probe_sync;fs.close=mail_probe_close;fs.unlink=mail_probe_unlink;
            strcpy(out,"/not-owned");
            int e=mapi?fm_shell_selection_write(&fs,paths,1,out):fm_mail_draft(&fs,"/Documents/Mail Drafts",paths,1,out,NULL);
            assert(e==p.error && !out[0]);
            assert(p.attempts==(p.error==-EEXIST?128:1));
            assert(p.created==(phase==1?0:1) && p.removed==p.created);fake_assert_clean();
        }
        strcpy(out,"/not-owned");
        int e=mapi?fm_shell_selection_write(&fake_vfs,paths,0,out):fm_mail_draft(&fake_vfs,"/Documents/Mail Drafts",paths,0,out,NULL);
        assert(e==-EINVAL && !out[0]);
    }
    puts("PASS Mail output ownership: native/MAPI empty outputs on validation, 128 collisions, access/I/O/open/write/sync/close failure; only successful exclusive creations cleaned once");
}
static void mail_tests(const char *directory)
{
    baseline();struct wr_io io;wr_posix_io(&io,directory);assert(wr_init(&registry,&io,0));fm_registry_exchange=exchange;
    struct desk_launch_record *r=calloc(1,sizeof(*r));assert(r);
    assert(fm_mail_client(r,"/Documents/Mail Drafts/test.eml")==-ENOENT);
    { char sent[FM_PATH]="x";assert(fm_mail_send(&fake_vfs,"/work/a.txt","/Documents/Mail Drafts",r,sent,NULL)==FM_MAIL_SEND_NATIVE && !sent[0]); }   /* no registered client: CiukiOS Mail takes the file */
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail","","Ciuki Mail"));
    assert(fm_mail_client(r,"/Documents/Mail Drafts/test.eml")==-ENOTSUP);
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail\\Ciuki Mail\\shell\\compose\\command","","\"/Programs/mail\" --draft \"%1\""));
    assert(!fm_mail_client(r,"/Documents/Mail Drafts/test.eml") && !strcmp(r->target,"/Programs/mail"));
    assert(strstr(r->arguments,"--draft \"/Documents/Mail Drafts/test.eml\""));
    /* A per-user default may select a machine-wide registered client. */
    assert(!fm_registry_root_set(W32R_HKCU,"Software\\Clients\\Mail","","Ciuki Mail"));assert(!fm_mail_client(r,"/draft.eml"));
    assert(!fm_registry_root_set(W32R_HKCU,"Software\\Clients\\Mail\\Ciuki Mail\\shell\\compose\\command","","\"/Programs/usermail\" \"%1\""));
    assert(!fm_mail_client(r,"/draft.eml") && !strcmp(r->target,"/Programs/usermail"));
    mail_creation_tests();
    int a=fake_lookup("/work/a.txt"),b=fake_lookup("/work/b.txt");memcpy(fake_nodes[a].data,"abc",3);fake_nodes[a].meta.size=3;
    memcpy(fake_nodes[b].data,"\0\1\2\3",4);fake_nodes[b].meta.size=4;fake_file("/work/empty",0,0);
    fake_file("/work/quoted\"name.txt",1,1);char *paths[]={"/work/a.txt","/work/b.txt","/work/empty","/work/quoted\"name.txt"};char draft[FM_PATH];
    fake_short_io=1;assert(!fm_mail_draft(&fake_vfs,"/Documents/Mail Drafts",paths,4,draft,NULL));fake_short_io=0;
    int n=fake_lookup(draft);assert(n>=0);char *text=calloc(1,(size_t)fake_nodes[n].meta.size+1);assert(text);memcpy(text,fake_nodes[n].data,(size_t)fake_nodes[n].meta.size);
    assert(strstr(text,"X-Unsent: 1\r\n") && strstr(text,"MIME-Version: 1.0\r\n") && strstr(text,"multipart/mixed"));
    assert(strstr(text,"filename*=UTF-8''a.txt") && strstr(text,"filename*=UTF-8''b.txt") && strstr(text,"filename*=UTF-8''empty"));
    assert(strstr(text,"filename*=UTF-8''quoted%22name.txt") && strstr(text,"\r\nYWJj\r\n") && strstr(text,"\r\nAAECAw==\r\n"));
    free(text);
    /* Non-ASCII filenames need long RFC2231 continuations, each bounded. */
    char long_path[300]="/work/";for(unsigned i=0;i<90;i++) { long_path[6+2*i]=(char)0xc3;long_path[7+2*i]=(char)0xa9; }long_path[186]=0;
    fake_file(long_path,1,1);char *long_paths[]={long_path};assert(!fm_mail_draft(&fake_vfs,"/Documents/Mail Drafts",long_paths,1,draft,NULL));
    n=fake_lookup(draft);assert(n>=0);text=calloc(1,(size_t)fake_nodes[n].meta.size+1);assert(text);memcpy(text,fake_nodes[n].data,(size_t)fake_nodes[n].meta.size);
    assert(strstr(text,"filename*0*=UTF-8''") && strstr(text,"\r\n filename*1*="));
    for(const char *line=text;*line;) { const char *end=strstr(line,"\r\n");assert(end && end-line<100);line=end+2; }
    free(text);unsigned until=0;struct fm_send_callbacks cb={&until,send_cancel};
    assert(fm_mail_draft(&fake_vfs,"/Documents/Mail Drafts",paths,4,draft,&cb)==-ECANCELED && !draft[0]);
    /* fx-gap61 axr3: File > Send of Paint and WordPad goes to the registered client (HKCU usermail "%1") with one attachment. */
    {
        struct desk_launch_record *sr=calloc(1,sizeof(*sr));assert(sr);char sent[FM_PATH];
        assert(!fm_mail_send(&fake_vfs,"/work/a.txt","/Documents/Mail Drafts",sr,sent,NULL) && !strcmp(sr->target,"/Programs/usermail"));
        assert(strstr(sr->arguments,sent) && fake_lookup(sent)>=0 && strstr(sent,"/Documents/Mail Drafts/Message-"));
        int sn=fake_lookup(sent);char *body=calloc(1,(size_t)fake_nodes[sn].meta.size+1);assert(body);memcpy(body,fake_nodes[sn].data,(size_t)fake_nodes[sn].meta.size);
        assert(strstr(body,"filename*=UTF-8''a.txt") && strstr(body,"\r\nYWJj\r\n") && strstr(body,"X-Unsent: 1"));free(body);
        unsigned stop=0;struct fm_send_callbacks scb={&stop,send_cancel};   /* cancelled: nothing is left behind */
        assert(fm_mail_send(&fake_vfs,"/work/a.txt","/Documents/Mail Drafts",sr,sent,&scb)==-ECANCELED && !sent[0]);
        assert(fm_mail_send(&fake_vfs,"relative.txt","/Documents/Mail Drafts",sr,sent,NULL)==-EINVAL && !sent[0]);
        assert(fm_mail_send(&fake_vfs,"/work/missing.txt","/Documents/Mail Drafts",sr,sent,NULL)<0 && !sent[0]);
        char *dir[]={"/work"};(void)dir;assert(fm_mail_send(&fake_vfs,"/work","/Documents/Mail Drafts",sr,sent,NULL)==-EISDIR && !sent[0]);
        free(sr);
    }
    char *folders[]={"/work"};assert(fm_mail_draft(&fake_vfs,"/Documents/Mail Drafts",folders,1,draft,NULL)==-EISDIR);
    assert(!fm_registry_root_set(W32R_HKCU,"Software\\Clients\\Mail\\Ciuki Mail\\shell\\compose\\command","","\"/Programs/usermail\""));
    assert(fm_mail_client(r,"/draft.eml")==-ENOTSUP);
    { char sent[FM_PATH]="x";assert(fm_mail_send(&fake_vfs,"/work/a.txt","/Documents/Mail Drafts",r,sent,NULL)==-ENOTSUP && !sent[0]); }   /* registered but unusable: an error, not the native Mail */
    /* Windows mail clients normally have a plain open command plus DLLPath.
     * Their real attachment route is the private Simple MAPI PE helper. */
    assert(!fm_registry_root_set(W32R_HKLM,"Software\\Clients\\Mail\\Ciuki Mail","DLLPath","D:\\Mail\\mapi.dll"));
    assert(fm_mail_client(r,"/system/settings/selection-17.dat")==1);
    assert(!strcmp(r->target,"/System/Win32/sendmail.exe") && !strcmp(r->arguments,"\"/system/settings/selection-17.dat\""));
    { char sent[FM_PATH];   /* the Simple MAPI route hands the helper a selection manifest */
      assert(!fm_mail_send(&fake_vfs,"/work/a.txt","/Documents/Mail Drafts",r,sent,NULL) && strstr(sent,"selection-") && !strcmp(r->target,"/System/Win32/sendmail.exe") && fake_lookup(sent)>=0); }
    free(r);wr_destroy(&registry);fm_registry_exchange=NULL;fake_assert_clean();
    puts("PASS fx-bc Send To Mail Recipient: default/client registration, HKCU precedence and shared registration, absent/unsupported provider errors, unsent MIME drafts, multiple attachments, base64 short reads, safe filenames, empty files and cancellation cleanup");
}
