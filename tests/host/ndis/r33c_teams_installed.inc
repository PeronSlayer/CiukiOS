/* fx-ndis round 33 (lead decision 4, agent C) in the installed worker:
 * (4a) a team forms across packages whose drivers can share one host (an
 * e1000 and an e100 under one Intel ANS team: two services, two images;
 * one service never with two images, two services never with one image
 * name), the members' other drivers listed once per service, a member whose
 * driver cannot be loaded leaving the group with its attempt record closed,
 * a member's row showing its driver's failed DriverEntry; (4b) each member's
 * written values restored from and stored to its own package's record.
 * Included by installed_test.c after r32_teams_installed.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static const char *r33c_problem;
const char *ndis_native_member_problem(struct ndis_native *n,unsigned k) { assert(n==&card.native && !k);return r33c_problem; }
int ndis_native_member_package(struct ndis_native *n,unsigned k,const struct ndp_manifest *m,uint32_t name)
{ (void)n;(void)k;(void)m;(void)name;return 1; }
int ndis_native_member_driver(struct ndis_native *n,unsigned k,uint32_t entry,uint32_t object,uint32_t path)
{ (void)n;(void)k;(void)entry;(void)object;(void)path;return 1; }
static struct ndp_manifest *r33c_miniport(const char *package,const char *service,const char *file,uint8_t seal)
{
    struct ndp_manifest *m=calloc(1,sizeof(*m));assert(m);m->version=NDP_VERSION;m->size=sizeof(*m);m->tail.kind=NDP_KIND_MINIPORT;
    strcpy(m->package,package);strcpy(m->service,service);strcpy(m->files[0].name,file);strcpy(m->name,service);m->seal[0]=seal;
    return m;
}
/* (lead, round 33) team_prepare: a fake load whose result depends on which
 * drivers are planned (bad: the drivers whose image does not load). */
static unsigned r33c_attempts,r33c_bad;static bool r33c_main_bad;
static int r33c_attempt(void *ctx)
{
    struct team_drivers *t=ctx;bool ok=!r33c_main_bad;r33c_attempts++;
    for(unsigned d=0;d<t->count;d++) { t->planned[d]=!t->excluded[d];if(t->planned[d] && (r33c_bad>>d&1u)) ok=false; }
    return ok;
}
static void round33c_prepare(void)
{
    struct ndp_manifest *a=r33c_miniport("e100b-00-04-0","E100B","e100b325.sys",1),*b=r33c_miniport("other-00-05-0","OTHER","other.sys",2);
    struct team_drivers t;
    /* No other driver: one attempt, its answer. */
    memset(&t,0,sizeof(t));r33c_attempts=0;r33c_bad=0;r33c_main_bad=false;
    assert(team_prepare(&t,r33c_attempt,&t) && r33c_attempts==1);
    r33c_main_bad=true;r33c_attempts=0;assert(!team_prepare(&t,r33c_attempt,&t) && r33c_attempts==1);
    /* Two other drivers, the second's image does not load: only it is left out. */
    memset(&t,0,sizeof(t));t.count=2;t.package[0]=a;t.package[1]=b;r33c_main_bad=false;r33c_bad=2;r33c_attempts=0;
    assert(team_prepare(&t,r33c_attempt,&t) && r33c_attempts==3 && !t.excluded[0] && t.excluded[1] && t.planned[0] && !t.planned[1]);
    /* Both bad: both left out (the host's own driver still starts). */
    memset(&t,0,sizeof(t));t.count=2;t.package[0]=a;t.package[1]=b;r33c_bad=3;r33c_attempts=0;
    assert(team_prepare(&t,r33c_attempt,&t) && r33c_attempts==4 && t.excluded[0] && t.excluded[1]);
    /* The host's own image does not load: the start fails as before. */
    memset(&t,0,sizeof(t));t.count=2;t.package[0]=a;t.package[1]=b;r33c_bad=0;r33c_main_bad=true;r33c_attempts=0;
    assert(!team_prepare(&t,r33c_attempt,&t) && r33c_attempts==4);
    free(a);free(b);r33c_main_bad=false;
    puts("PASS round 33 team prepare: a member driver whose image does not load leaves only its own members out");
}
static void round33c_teams(void)
{
    struct installed saved=card;
    struct ndp_manifest *e1000=r33c_miniport("e1000-00-03-0","E1000","e1000325.sys",0xe1);
    struct ndp_manifest *e100=r33c_miniport("e100b-00-04-0","E100B","e100b325.sys",0xe2);
    struct ndp_manifest *twin=r33c_miniport("e1000-00-05-0","E1000","e1000325.sys",0xe3);   /* the same driver on a third card */
    struct ndp_manifest *two_images=r33c_miniport("e1000-00-04-0","E1000","e1000xx.sys",0xe4);
    struct ndp_manifest *one_name=r33c_miniport("other-00-04-0","OTHERNIC","e1000325.sys",0xe5);
    struct ndp_manifest *virtual=calloc(1,sizeof(*virtual));assert(virtual);virtual->tail.kind=NDP_KIND_VIRTUAL;
    struct ndp_manifest *team=r32_team_protocol("\\Device\\{TEAM}","\\Device\\{TEAM}");
    struct installed *fresh[2]={&card,&card2};
    memset(r32_open,0,sizeof(r32_open));
    /* An e1000 and an e100 naming one virtual miniport: one team, one host. */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e100,team,virtual);teams_form(fresh,2);
    assert(card2.leader==&card && card.team_count==1 && card.team[0]==&card2 && !strcmp(card.team_name,"\\Device\\{TEAM}"));
    struct team_drivers t;team_drivers_of(&card,&t);
    assert(t.count==1 && t.package[0]==e100 && team_driver_of(&t,&card,0)==0);
    /* Not a team: one service with two images (a Windows service has one
     * ImagePath), two services with one image name (one module name). */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,two_images,team,virtual);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count);
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,one_name,team,virtual);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count);
    /* Three cards: the e100 and a second e1000 join the e1000; the second
     * e1000 is the host's own driver (one service: one image, one
     * DriverEntry), the e100 the one other driver. */
    {
        struct ndp_build b={0};
        assert(!ndp_build_put(&b,0,"binding/{00030}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)"\\Device\\{TEAM}\0",16));
        assert(!ndp_build_put(&b,1,"binding/{00040}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)"\\Device\\{TEAM}\0",16));
        assert(!ndp_build_put(&b,2,"binding/{00050}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)"\\Device\\{TEAM}\0",16));
        struct ndp_manifest header={0};header.version=NDP_VERSION;header.size=sizeof(header);header.tail.kind=NDP_KIND_PROTOCOL;
        struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m) && m);ndp_build_free(&b);free(team);team=m;
    }
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e100,team,virtual);r32_member_setup(&card3,5,twin,team,virtual);
    struct installed *fresh3[3]={&card,&card2,&card3};teams_form(fresh3,3);
    assert(card.team_count==2 && card.team[0]==&card2 && card.team[1]==&card3);
    team_drivers_of(&card,&t);
    assert(t.count==1 && t.package[0]==e100 && team_driver_of(&t,&card,0)==0 && team_driver_of(&t,&card,1)==-1);
    /* The e100's driver could not be loaded: it leaves the group (its
     * attempt record, opened with the group's, closed); the twin stays. */
    assert(begin(&card) && r32_open[0] && r32_open[1] && r32_open[2]);
    team_drop(&card,0,"team_member_driver_not_loaded");
    assert(card.team_count==1 && card.team[0]==&card3 && card3.member_index==0 && !card2.leader && !r32_open[1] && r32_open[2]);
    assert(card2.activation.state==NDIS_ACT_SKIPPED && !strcmp(card2.reason,"team_member_driver_not_loaded"));
    assert(clear(&card) && !r32_open[0] && !r32_open[2]);
    /* Each member's written values: its own package's record, restored
     * before the host's and stored on its own sequence. */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e100,team,virtual);teams_form(fresh,2);
    card.component_count=0;card.config_blocked=false;card2.config_blocked=true;card.config_retry=0;   /* a member's flag is this start's */
    r28_logged=0;assert(restore_config(&card) && !card2.config_blocked && !card.config_blocked);
    assert(r28_logged==4 && !strcmp(r28_log[0],"load e100b-00-04-0 0") && !strcmp(r28_log[1],"restore member 6") &&
           !strcmp(r28_log[2],"load e1000-00-03-0 0") && !strcmp(r28_log[3],"restore own 0"));
    struct ndis_native *n=&card.native;
    n->config_member_sequence[0]=3;n->config_member_persisted[0]=2;n->config_sequence=n->config_persisted=1;
    r28_logged=0;persist_config(&card,10);
    assert(r28_logged==1 && !strcmp(r28_log[0],"store e100b-00-04-0 6") && n->config_member_persisted[0]==3);
    /* A member's replaced package (ESTALE) ends that member's persistence only. */
    n->config_member_sequence[0]=4;n->config_sequence=2;r33c_member_store=-ESTALE;r28_logged=0;persist_config(&card,2000000);
    assert(card2.config_blocked && !card.config_blocked && n->config_persisted==2 && n->config_member_persisted[0]==3);
    r33c_member_store=0;
    /* The member's Device Manager row shows its driver's failed DriverEntry. */
    struct installed *saved_slots[2]={installed[0],installed[1]};installed[0]=&card;installed[1]=&card2;
    struct ciuki_device_record d;memset(&d,0,sizeof(d));
    card.activation.state=NDIS_ACT_READY;card.native.host.state=NDIS_HOST_LIVE;r32_member_live=false;
    r33c_problem="team_member_driver_entry_failed";ndis_installed_device(&card2.pci,&d);
    assert(!strcmp(d.reason,"team_member_driver_entry_failed") && d.state==CIUKI_DEVICE_QUARANTINED && !strcmp(d.driver,"E100B"));
    r33c_problem=0;ndis_installed_device(&card2.pci,&d);assert(!strcmp(d.reason,"team_member_starting"));
    installed[0]=saved_slots[0];installed[1]=saved_slots[1];
    memset(n,0,sizeof(*n));free(team);free(e1000);free(e100);free(twin);free(two_images);free(one_name);free(virtual);
    memset(&card2,0,sizeof(card2));memset(&card3,0,sizeof(card3));card=saved;
    puts("PASS round 33 mixed-driver teams in the installed worker: an e1000 and an e100 in one team (one service, one "
         "image; never two images for one service or one image name for two), the other drivers listed once, a member "
         "whose driver cannot load leaving the group with its record closed, each member's values in its own package's "
         "record, a member's driver problem on its row");
}
