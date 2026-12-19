/* fx-ndis round 33 (lead decisions 2 and 7, agent A): a removed or replaced
 * network component leaves the running NDIS hosts before its files are
 * deleted, through the production call-99 adapter (syscalls_sysvc.c
 * pack_release_hosts) and the SYSTEM store (sysvc_drivers.c
 * component_release). The NDIS side (installed.c, its own host test
 * r33a_release.inc in tests/host/ndis) is observed here: when it is asked,
 * the leaving package's files must all be present and, on the registry
 * path, the transaction begun (SEAL) but no file step taken; its last
 * written values come back through keep; a refusal changes nothing; a
 * held image answers the restart Windows asks for. Included by
 * system_services_test.c after the round 32 live-path helpers. */
static unsigned r33_releases,r33_ends;static int r33_result,r33_kept=1;
static bool r33_present,r33_begun,r33_detached,r33_keep;static uint32_t r33_sequence=5;
static char r33_leaving[64],r33_arriving[64];
static bool r33_files(const struct ndp_manifest *m)
{
    char path[200];snprintf(path,sizeof(path),"C:/System/drivers/%s/manifest.ndp",m->package);
    if(!kernel_exists(path)) return false;
    for(unsigned i=0;i<m->file_count;i++) {
        snprintf(path,sizeof(path),"C:/System/drivers/%s/%s",m->package,m->files[i].name);if(!kernel_exists(path)) return false;
    }
    return true;
}
int ndis_installed_component_release(const struct ndp_manifest *leaving,const struct ndp_manifest *arriving,
                                     int (*keep)(void *,const void *,size_t),void *kctx)
{
    r33_releases++;
    snprintf(r33_leaving,sizeof(r33_leaving),"%s",leaving?leaving->package:"");
    snprintf(r33_arriving,sizeof(r33_arriving),"%s",arriving?arriving->package:"");
    r33_present=leaving && r33_files(leaving);
    r33_begun=kernel_exists("C:/System/drivers/_ndp.transaction/begin.ndp");
    if(leaving) { char path[200];snprintf(path,sizeof(path),"C:/System/drivers/%s.remove",leaving->package);r33_detached=kernel_exists(path); }
    if(r33_keep && leaving && keep) {
        uint8_t record[512];size_t n=0;
        CHECK(ndis_config_encode(record,sizeof(record),r33_sequence,leaving->seal,r21_entries,0,&n));
        r33_kept=keep(kctx,record,n);
    }
    return r33_result;
}
void ndis_installed_release_end(void) { r33_ends++; }
static uint8_t r33_restart_image[32];static bool r33_restart;
bool ndis_installed_component_restart(const uint8_t hash[32]) { return r33_restart && !memcmp(hash,r33_restart_image,32); }
/* The installed record's seal (the registry path binds the ownership
 * ledger, which re-seals it). */
static void r33_installed_seal(const char *package,uint8_t seal[32])
{
    char path[160];snprintf(path,sizeof(path),"C:/System/drivers/%s/manifest.ndp",package);
    struct ndp_manifest *m=malloc(NDP_MANIFEST_MAX);size_t n=0;CHECK(m);
    CHECK(!kernel_read(path,m,NDP_MANIFEST_MAX,&n) && n>=sizeof(*m));memcpy(seal,m->seal,32);free(m);
}
/* One live (registry-path) transaction of manifest (NEXT) on the installed
 * package (OLD): open, envelope, SEAL, then APPLY; 0 or APPLY's error. */
static int r33_live_update(struct snapshot_link *link,const char *package,struct nds_request *opened,uint8_t **payload)
{
    CHECK(!snapshot_begin(link,"/Program Files/pack",opened) && (opened->flags&(NDS_OLD|NDS_NEXT))==(NDS_OLD|NDS_NEXT));
    envelope_package=package;size_t bytes=0;*payload=live_envelope(opened,&bytes,NULL);envelope_package=NULL;
    CHECK(!checkpoint_upload_flags(link,opened,*payload,bytes,NDS_LIVE));
    return live_action(link,opened,NDS_APPLY);
}
/* After a refused APPLY: the journal BEGIN rolls back (no COMMIT). */
static void r33_rollback(struct snapshot_link *link,const struct nds_request *opened)
{
    char reason[160];(void)snapshot_end(link,opened);
    struct nds_request recovery=checkpoint_recovery(NDS_RECOVER_OPEN,NULL);
    CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&recovery,sizeof(recovery)) && !(recovery.flags&NDS_RECOVER_COMMITTED));
    struct nds_request finish=checkpoint_recovery(NDS_RECOVER_FINISH,&recovery);
    CHECK(!service(&systemp,CIUKI_RECOVERY_DRIVER_PACK,&finish,sizeof(finish)));
    CHECK(!sysvc_pack_recover(reason) && !kernel_exists("C:/System/drivers/_ndp.transaction"));
}
static void test_driver_pack_round33a(void)
{
    char reason[160];unsigned cases=0;uint8_t seal[32];
    systemp.p->subject->role=CIUKI_SECURITY_ROLE_REGISTRY;snapshot_pci_visible=true;
    struct snapshot_link link=snapshot_link(&admin);
    const int qualified=dev_qualified;dev_qualified=1;
    r33_releases=r33_ends=0;r33_result=0;r33_keep=false;
    /* Direct path. A fresh component: asked about the arriving package
     * alone (an earlier image of its name may still be held). */
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP");
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(r33_releases==1 && !r33_leaving[0] && !strcmp(r33_arriving,"tcpip-ms_tcpip"));cases++;
    /* Its update: the installed one leaves first, every file of it still in
     * place; its last written values come back and go to the new package,
     * bound to its seal (round 22 decision 4), and to the old record. */
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP v2");r33_keep=true;r33_kept=1;r33_sequence=5;
    CHECK(!install(&admin,"/Program Files/pack",reason));
    CHECK(r33_releases==2 && !strcmp(r33_leaving,"tcpip-ms_tcpip") && !strcmp(r33_arriving,"tcpip-ms_tcpip") && r33_present && !r33_detached);
    CHECK(!r33_kept && r22_config_is("tcpip-ms_tcpip",manifest->seal,5) && !kernel_exists("C:/System/drivers/tcpip-ms_tcpip/config.tmp"));
    cases+=2;
    /* A refused release (a component in transition): nothing changes. */
    r33_result=-EBUSY;r33_keep=false;r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP v3");
    CHECK(install(&admin,"/Program Files/pack",reason)==-EBUSY && strstr(reason,"starting or stopping"));
    {
        struct ndp_manifest *observed=malloc(NDP_MANIFEST_MAX);size_t n=0;CHECK(observed);
        CHECK(!kernel_read("C:/System/drivers/tcpip-ms_tcpip/manifest.ndp",observed,NDP_MANIFEST_MAX,&n) && !strcmp(observed->name,"Fixture TCP/IP v2"));
        free(observed);
    }
    CHECK(!kernel_exists("C:/System/drivers/tcpip-ms_tcpip.stage") && !kernel_exists("C:/System/drivers/_ndp.transaction"));cases++;
    /* A held image: the update completes, the restart is asked for. */
    r33_result=SYSVC_PACK_RESTART;
    CHECK(!install(&admin,"/Program Files/pack",reason) && strstr(reason,"Restart the computer"));
    r33_result=0;cases++;
    /* Registry path (the production adapter at APPLY): the release runs
     * after BEGIN, before the old folder is detached or a file deleted. */
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP v4");r33_keep=true;r33_kept=1;r33_sequence=7;
    struct nds_request opened;uint8_t *payload=0;unsigned releases=r33_releases,ends=r33_ends;
    CHECK(!r33_live_update(&link,"tcpip-ms_tcpip",&opened,&payload));
    CHECK(r33_releases==releases+1 && r33_present && r33_begun && !r33_detached && !r33_kept && r33_ends==ends);
    CHECK(!live_action(&link,&opened,NDS_COMMIT) && r33_ends==ends);
    CHECK(!live_action(&link,&opened,NDS_FINISH) && r33_ends==ends+1);
    CHECK(!snapshot_end(&link,&opened));free(payload);
    /* The kept values follow the installed record's seal (the ownership
     * binding re-sealed it after the staging). */
    r33_installed_seal("tcpip-ms_tcpip",seal);CHECK(r22_config_is("tcpip-ms_tcpip",seal,7));cases+=3;
    /* APPLY refused by the release: no file step, the BEGIN rolls back, the
     * hosts' comparison runs (end), the package stays as it was. */
    r33_result=-EBUSY;r33_keep=false;ends=r33_ends;r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP v5");
    CHECK(r33_live_update(&link,"tcpip-ms_tcpip",&opened,&payload)==-EBUSY && r33_ends==ends+1);free(payload);
    r33_rollback(&link,&opened);
    CHECK(kernel_exists("C:/System/drivers/tcpip-ms_tcpip/manifest.ndp") && !kernel_exists("C:/System/drivers/tcpip-ms_tcpip.stage"));
    r33_installed_seal("tcpip-ms_tcpip",seal);CHECK(r22_config_is("tcpip-ms_tcpip",seal,7));
    r33_result=0;cases+=2;
    /* The removal (v2 record): the component leaves with all its files in
     * place; then they and its folder go. */
    releases=r33_releases;
    struct ndp_removal_v2 named=r32_named(&(struct ndp_device){0},NDP_KIND_PROTOCOL,"tcpip-ms_tcpip","MS_TCPIP");
    r32_component("tcpip-ms_tcpip","MS_TCPIP","Fixture TCP/IP v4");
    r32_live_remove(&link,&named);
    CHECK(r33_releases==releases+1 && !strcmp(r33_leaving,"tcpip-ms_tcpip") && !r33_arriving[0] && r33_present && r33_begun && !r33_detached);
    CHECK(!kernel_exists("C:/System/drivers/tcpip-ms_tcpip"));cases++;
    /* A miniport package is not a network component: no release. */
    releases=r33_releases;make_manifest(0);CHECK(!install(&admin,"/Program Files/pack",reason) && r33_releases==releases);
    CHECK(!uninstall(&admin,reason) && r33_releases==releases);cases++;
    /* Decision 7: the component query (all-zero device) of /dev/net. */
    {
        int32_t fd=sys_open_as(&admin,"/dev/net",O_RDONLY);CHECK(fd>=0);
        struct ciuki_driver_pack_query q={.version=CIUKI_DRIVER_PACK_VERSION,.size=sizeof(q)};
        memset(q.binary_hash,0x33,32);memset(r33_restart_image,0x33,32);
        for(unsigned k=0;k<3;k++) {
            r33_restart=k==2;component_transition=k==1;
            struct ciuki_driver_pack_query a=q;as(&admin);CHECK(!ua_write(admin.p->memory,USER2,&a,sizeof(a)));
            CHECK(!call(CIUKI_SYS_DEVCTL,(uint32_t)fd,NET_QUERY_DRIVER_PACK,USER2,sizeof(a),0));
            CHECK(!ua_read(admin.p->memory,&a,USER2,sizeof(a)) && a.qualified==1);
            CHECK(a.busy==(k==2?CIUKI_DRIVER_PACK_BUSY_RESTART:k==1?1u:0u));
        }
        r33_restart=false;component_transition=0;sys_close_as(&admin,fd);cases+=3;
    }
    snapshot_unlink(&link);dev_qualified=qualified;snapshot_pci_visible=false;systemp.p->subject->role=0;
    printf("fx-ndis round 33 H16 component release before file deletion: %u cases (fresh install asks about the arriving image, "
           "update and removal release with every file present, after BEGIN and before any file step on the registry path, "
           "written values kept and bound to the installed seal, refusal changes nothing, held image asks for the restart, "
           "miniports untouched, component query busy/restart) PASS\n",cases);
}
