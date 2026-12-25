/* fx-ndis round 32 (teams, round 31 lead decision 1): the installed-host
 * policy of a team: formation from the protocol's per-binding UpperBindings,
 * one attempt record per member function opened and cleared with the group,
 * the members of a group that hung skipped across a simulated reboot,
 * Device Manager rows of the members from the group's host, Disable/Enable
 * of one member, a member's service stop and update routed to the group.
 * Included by installed_test.c. SPDX-License-Identifier: GPL-2.0-only */
bool kattempt_bound(void) { return true; }
bool kattempt_held(const struct kattempt_key *k) { (void)k;return false; }
int kattempt_status(const struct kattempt_key *k,struct kattempt_status *out)
{ int i=r32_key(k);assert(i>=0);memset(out,0,sizeof(*out));out->present=true;out->open=r32_open[i];return 0; }
void ndis_native_adapter_name(const struct pci_func *p,char out[80])
{ snprintf(out,80,"\\Device\\{%02X%02X%X}",p->bus,p->dev,p->fn); }
void ndis_native_device_name(const struct ndis_native *n,char out[80])
{ ndis_native_adapter_name(&n->pci,out); }
static int package_order=-1;
int ndis_package_compare_order(const struct ndp_manifest *a,const struct ndp_manifest *b)
{ (void)a;(void)b;return package_order; }
static struct ndis_miniport r32_member;static bool r32_member_live,r32_halted=true;
static unsigned r32_member_disables;static bool r32_member_last;
struct ndis_miniport *ndis_native_member_miniport(struct ndis_native *n,unsigned k)
{ assert(n==&card.native && !k);return r32_member_live?&r32_member:0; }
int ndis_native_member_disable(struct ndis_native *n,unsigned k,bool disabled)
{ assert(n==&card.native && !k);r32_member_disables++;r32_member_last=disabled;return 1; }
bool ndis_native_members_halted(struct ndis_native *n) { (void)n;return r32_halted; }
/* Agent H: the first adapter's Disable/Enable alone (native.c). */
static unsigned r32_first_calls;static bool r32_first_last;
int ndis_native_first_disable(struct ndis_native *n,bool disabled)
{
    assert(n==&card.native);r32_first_calls++;r32_first_last=disabled;
    n->miniport.state=disabled?NDIS_MP_STOPPED:NDIS_MP_INITIALIZING;n->upper.published=!disabled;return 1;
}
bool ndis_native_first_feeds(struct ndis_native *n) { (void)n;return false; }
static void r32_member_setup(struct installed *s,unsigned dev,struct ndp_manifest *package,struct ndp_manifest *protocol,
                             struct ndp_manifest *virtual_package);
/* Agent H: teams regrouped while their adapters run (teams_regroup_with). */
static unsigned r32h_halts,r32h_starts;static const char *r32h_want[2];
static struct ndp_manifest *r32h_proto,*r32h_virtual;
static int r32h_halt(const struct pci_func *p)
{
    r32h_halts++;
    for(unsigned i=0;i<NDIS_HOST_MAX;i++) if(installed[i] && same(&installed[i]->pci,p)) installed[i]->activation.state=NDIS_ACT_SKIPPED;
    return 0;
}
static int r32h_restart(struct installed *s) { r32h_starts++;s->activation.state=NDIS_ACT_READY;return 0; }
static bool r32h_wants(struct installed *s,char out[NDIS_BIND_NAME])
{
    const char *w=s==&card?r32h_want[0]:s==&card2?r32h_want[1]:0;out[0]=0;
    if(!w) return false;
    strcpy(out,w);return true;
}
static int r32h_refresh(struct installed *s)
{
    struct ndp_manifest *package=s->package;const enum ndis_activation_state state=s->activation.state;
    r32_member_setup(s,s==&card?3u:4u,package,r32h_proto,r32h_virtual);s->activation.state=state;return 1;
}
/* The protocol package (Intel ANS's iANSProtocol) whose notify object wrote
 * each adapter's UpperBindings, and the virtual-miniport package. */
static struct ndp_manifest *r32_team_protocol(const char *first,const char *second)
{
    struct ndp_build b={0};char a[64]={0},c[64]={0};                  /* REG_MULTI_SZ: the list's own empty string */
    assert(strlen(first)+2<=sizeof(a) && strlen(second)+2<=sizeof(c));memcpy(a,first,strlen(first));memcpy(c,second,strlen(second));
    assert(!ndp_build_put(&b,0,"binding/{00030}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)a,(uint32_t)(strlen(first)+2)));
    assert(!ndp_build_put(&b,1,"binding/{00040}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)c,(uint32_t)(strlen(second)+2)));
    struct ndp_manifest header={0};header.version=NDP_VERSION;header.size=sizeof(header);header.tail.kind=NDP_KIND_PROTOCOL;header.file_count=1;
    strcpy(header.service,"iANSProtocol");strcpy(header.files[0].name,"ianswxp.sys");
    struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m) && m);ndp_build_free(&b);return m;
}
static void r32_member_setup(struct installed *s,unsigned dev,struct ndp_manifest *package,struct ndp_manifest *protocol,
                             struct ndp_manifest *virtual_package)
{
    memset(s,0,sizeof(*s));s->pci=(struct pci_func){.dev=(uint8_t)dev};s->package=package;
    snprintf(s->owner,sizeof(s->owner),"ndis-0:%u.0",dev);
    s->component[0].package=protocol;s->component[0].virtual_package=virtual_package;s->component_count=1;
}
static void round32_teams(void)
{
    struct installed saved=card;
    struct ndp_manifest *e1000=calloc(1,sizeof(*e1000)),*other=calloc(1,sizeof(*other)),*virtual=calloc(1,sizeof(*virtual));
    assert(e1000 && other && virtual);
    strcpy(e1000->package,"e1000-w2k");e1000->seal[0]=0x31;strcpy(e1000->name,"Intel(R) PRO/1000");strcpy(e1000->service,"E1000");
    strcpy(e1000->files[0].name,"e1000325.sys");                       /* round 33: drivers compared by service and image name */
    *other=*e1000;other->seal[0]=0x32;strcpy(other->service,"E1000X");virtual->tail.kind=NDP_KIND_VIRTUAL;
    struct ndp_manifest *team=r32_team_protocol("\\Device\\{TEAM}","\\Device\\{team}");      /* names compare case-insensitively */
    struct ndp_manifest *apart=r32_team_protocol("\\Device\\{TEAM}","\\Device\\{OTHER}");
    /* Formation: both functions run e1000 and name the same virtual miniport. */
    memset(r32_open,0,sizeof(r32_open));
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e1000,team,virtual);
    struct installed *fresh[2]={&card,&card2};teams_form(fresh,2);
    assert(card2.leader==&card && card.team_count==1 && card.team[0]==&card2 && !card.leader && card2.member_index==0);
    assert(!strcmp(card.team_name,"\\Device\\{TEAM}") && !strcmp(card2.reason,"team_member_waiting"));
    /* Not a team: another service bringing an image of the same file name
     * (round 33: one module name in one address space), another virtual
     * miniport, no virtual-miniport package, a previous attempt open. */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,other,team,virtual);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count);
    r32_member_setup(&card,3,e1000,apart,virtual);r32_member_setup(&card2,4,e1000,apart,virtual);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count);
    r32_member_setup(&card,3,e1000,team,0);r32_member_setup(&card2,4,e1000,team,0);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count);
    /* The group's start opens every member's record; its success clears them. */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e1000,team,virtual);teams_form(fresh,2);
    unsigned m0=markers;assert(begin(&card) && markers==m0+2 && r32_open[0] && r32_open[1]);
    assert(clear(&card) && !r32_open[0] && !r32_open[1]);
    /* A group host that hung: both records stay open; after the reboot
     * neither function joins a group and each is skipped on its own
     * (previous() is its activation's skip test). */
    assert(begin(&card) && r32_open[0] && r32_open[1]);
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e1000,team,virtual);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count && previous(&card) && previous(&card2));
    /* Enable cleared the second's record: still no group (the first stays
     * out), the second starts alone. */
    r32_open[1]=false;
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e1000,team,virtual);teams_form(fresh,2);
    assert(!card2.leader && !card.team_count && previous(&card) && !previous(&card2));
    /* Three functions, the first's record open: the other two group, the
     * second leading. */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e1000,team,virtual);
    r32_member_setup(&card3,5,e1000,team,virtual);r32_open[0]=true;r32_open[1]=r32_open[2]=false;
    struct ndp_manifest *three=r32_team_protocol("\\Device\\{TEAM}","\\Device\\{TEAM}");
    {   /* the third function's binding key too */
        struct ndp_build b={0};
        assert(!ndp_build_put(&b,0,"binding/{00040}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)"\\Device\\{TEAM}\0",16));
        assert(!ndp_build_put(&b,1,"binding/{00050}","UpperBindings",NDP_MULTI_STRING,(const uint8_t *)"\\Device\\{TEAM}\0",16));
        struct ndp_manifest header={0};header.version=NDP_VERSION;header.size=sizeof(header);header.tail.kind=NDP_KIND_PROTOCOL;
        struct ndp_manifest *m=NULL;assert(!ndp_build_finish(&b,&header,&m) && m);ndp_build_free(&b);free(three);three=m;
    }
    card2.component[0].package=three;card3.component[0].package=three;
    struct installed *fresh3[3]={&card,&card2,&card3};teams_form(fresh3,3);
    assert(!card.team_count && !card.leader && card3.leader==&card2 && card2.team_count==1 && card2.team[0]==&card3);
    r32_open[0]=false;
    /* Device Manager: the member's row from the group's host. */
    r32_member_setup(&card,3,e1000,team,virtual);r32_member_setup(&card2,4,e1000,team,virtual);teams_form(fresh,2);
    struct installed *saved_slots[2]={installed[0],installed[1]};installed[0]=&card;installed[1]=&card2;
    struct ciuki_device_record d;memset(&d,0,sizeof(d));
    card.activation.state=NDIS_ACT_NEW;ndis_installed_device(&card2.pci,&d);
    assert(!strcmp(d.reason,"team_member_waiting") && d.state==CIUKI_DEVICE_READY && !strcmp(d.driver,"E1000"));
    card.activation.state=NDIS_ACT_READY;card.native.host.state=NDIS_HOST_LIVE;r32_member_live=false;
    ndis_installed_device(&card2.pci,&d);assert(!strcmp(d.reason,"team_member_starting"));
    r32_member_live=true;r32_member=(struct ndis_miniport){.state=NDIS_MP_RUNNING};
    ndis_installed_device(&card2.pci,&d);assert(!strcmp(d.reason,"team_member_running") && d.state==CIUKI_DEVICE_READY);
    r32_member=(struct ndis_miniport){.state=NDIS_MP_STOPPED,.init_failed=true};
    ndis_installed_device(&card2.pci,&d);assert(!strcmp(d.reason,"team_member_initialize_failed") && d.state==CIUKI_DEVICE_QUARANTINED);
    /* Disable halts this adapter alone; Enable starts it again. */
    r32_member=(struct ndis_miniport){.state=NDIS_MP_RUNNING};card.control_busy=false;
    assert(!member_control(&card2,false) && r32_member_disables==1 && r32_member_last && !strcmp(card2.reason,"disabled"));
    r32_member=(struct ndis_miniport){.state=NDIS_MP_STOPPED,.halted=true};
    ndis_installed_device(&card2.pci,&d);assert(!strcmp(d.reason,"disabled") && d.state==CIUKI_DEVICE_READY);
    assert(!member_control(&card2,true) && r32_member_disables==2 && !r32_member_last);
    card.control_busy=true;assert(member_control(&card2,false)==-EBUSY);card.control_busy=false;
    /* Agent H (E's decision 2): the first adapter's Disable halts it alone;
     * its row shows its restart; Enable starts it again. */
    card.native.upper.live=true;card.native.upper.member_count=1;card.team_count=1;card.native.miniport.state=NDIS_MP_RUNNING;
    assert(admin(&card,false) && r32_first_calls==1 && r32_first_last && !strcmp(card.reason,"disabled") &&
           card.native.miniport.admin_disabled && card.native.host.state==NDIS_HOST_LIVE);
    assert(admin(&card,true) && r32_first_calls==2 && !r32_first_last && !strcmp(card.reason,"running"));
    ndis_installed_device(&card.pci,&d);assert(!strcmp(d.reason,"team_first_starting") && d.state==CIUKI_DEVICE_READY);
    card.native.miniport=(struct ndis_miniport){.state=NDIS_MP_STOPPED,.init_failed=true};
    ndis_installed_device(&card.pci,&d);assert(!strcmp(d.reason,"team_first_initialize_failed") && d.state==CIUKI_DEVICE_QUARANTINED);
    card.native.miniport=(struct ndis_miniport){0};card.native.upper.live=false;card.native.upper.member_count=0;
    /* The group's host failed: the member shows the group's fault. */
    strcpy(card.reason,"ndis-host-quarantined");card.native.host.state=NDIS_HOST_QUARANTINED;card.activation.state=NDIS_ACT_FAILED;
    ndis_installed_device(&card2.pci,&d);assert(!strcmp(d.reason,"ndis-host-quarantined") && d.state==CIUKI_DEVICE_QUARANTINED);
    assert(member_control(&card2,false)==-EBUSY);
    /* The member's service stop and update are the group's (one driver). */
    card.activation.state=NDIS_ACT_SKIPPED;assert(ndis_installed_service_stop(&card2.pci)==1);
    card.activation.state=NDIS_ACT_FAILED;assert(!ndis_installed_replaceable(&card2.pci));
    /* Agent H: a team configured while both adapters run in their own
     * hosts forms at once: both hosts stop, one group host starts; then
     * the team dissolved (the member's UpperBindings gone): the group host
     * stops and each adapter starts in its own host; no change: nothing. */
    r32_member_setup(&card,3,e1000,apart,virtual);r32_member_setup(&card2,4,e1000,apart,virtual);
    card.activation.state=card2.activation.state=NDIS_ACT_READY;r32h_halts=r32h_starts=0;
    r32h_proto=team;r32h_virtual=virtual;r32h_want[0]=r32h_want[1]=0;
    assert(!teams_regroup_with(r32h_halt,r32h_restart,r32h_wants,r32h_refresh) && !r32h_halts && !r32h_starts);
    r32h_want[0]="\\Device\\{TEAM}";r32h_want[1]="\\Device\\{team}";
    assert(teams_regroup_with(r32h_halt,r32h_restart,r32h_wants,r32h_refresh)==2 && r32h_halts==2 && r32h_starts==1);
    assert(card2.leader==&card && card.team_count==1 && card.activation.state==NDIS_ACT_READY && card2.activation.state==NDIS_ACT_SKIPPED);
    assert(!teams_regroup_with(r32h_halt,r32h_restart,r32h_wants,r32h_refresh) && r32h_halts==2);   /* already the team */
    r32h_want[1]=0;r32h_proto=apart;
    assert(teams_regroup_with(r32h_halt,r32h_restart,r32h_wants,r32h_refresh)==2 && r32h_halts==3 && r32h_starts==3);
    assert(!card2.leader && !card.team_count && card.activation.state==NDIS_ACT_READY && card2.activation.state==NDIS_ACT_READY);
    puts("PASS round 32 teams regrouped while running (agent H): formed at once and dissolved, hosts stopped in order and started again");
    installed[0]=saved_slots[0];installed[1]=saved_slots[1];
    free(team);free(apart);free(three);free(e1000);free(other);free(virtual);
    memset(&card2,0,sizeof(card2));memset(&card3,0,sizeof(card3));card=saved;
    puts("PASS round 32 teams in the installed worker: formed from the per-binding UpperBindings (compatible drivers and "
         "the same virtual miniport only), each member's attempt record opened and cleared with the group, a hung group's members skipped "
         "after the reboot, member rows from the group's host, member Disable/Enable, service stop and update routed to the group; "
         "the first adapter disabled and enabled alone (agent H)");
}
