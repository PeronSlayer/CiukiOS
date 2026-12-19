/* Firmware notifications run the production installed CM worker with
 * modeled firmware and a fresh-start transport. SPDX-License-Identifier: GPL-2.0-only */
static unsigned r34_queries,r34_cancels,r34_requeries,r34_cached,r34_restarts,r34_discoveries,r34_responses,r34_eject_failures;
static unsigned r34_query_pending;
static bool r34_veto,r34_gone,r34_accept;
static int r34_response;
int ndis_bind_pnp_step(struct ndis_binding *b,unsigned adapter,uint32_t code,uint32_t *status)
{
    assert(b==&card.native.binding && !adapter && ndis_host_live(&card.native.host));
    if(code==NDIS_NET_EVENT_QUERY_REMOVE) {
        r34_queries++;if(r34_query_pending) { r34_query_pending--;return -EAGAIN; }
        *status=r34_veto?NDIS_BIND_FAILURE:NDIS_BIND_SUCCESS;
    } else { assert(code==NDIS_NET_EVENT_CANCEL_REMOVE);r34_cancels++;*status=NDIS_BIND_SUCCESS; }
    return 1;
}
bool firmware_isa_affected(unsigned candidate,unsigned source) { return candidate==7 && source==3; }
int firmware_isa_requery(unsigned source)
{ assert(source==3 || source==FIRMWARE_ISA_ALL);assert(!ndis_host_live(&card.native.host));r34_requeries++;return 0; }
int firmware_isa_eject(unsigned source) { assert(source==3);return firmware_isa_requery(source); }
int firmware_isa_eject_failed(unsigned source) { assert(source==3);r34_eject_failures++;return 0; }
int firmware_pnp_requery(void) { return firmware_isa_requery(FIRMWARE_ISA_ALL); }
int firmware_pnp_respond(bool accept) { r34_responses++;r34_accept=accept;return r34_response; }
int ndis_isa_requery_cached(unsigned origin,unsigned source)
{
    assert(origin==r34_node.id.origin && (source==3 || source==FIRMWARE_ISA_ALL));
    assert(card.native.host.state==NDIS_HOST_STOPPED);r34_cached++;r34_node.missing=r34_gone;return 0;
}
int ndis_isa_enumerate(void) { assert(r34_cached);return 0; }
static int r34_restart(struct installed *s)
{
    assert(s==&card && r34_cached && s->native.host.state==NDIS_HOST_STOPPED && !r34_node.missing);
    r34_restarts++;s->native.host.state=NDIS_HOST_LIVE;s->native.miniport.state=NDIS_MP_RUNNING;s->activation.state=NDIS_ACT_READY;reason(s,"running");return 0;
}
static void r34_discover(void) { r34_discoveries++; }
static void r34_event(unsigned event)
{
    struct isa_firmware_event *e=desktop_buffer_alloc(sizeof(*e),MM_NET);assert(e);
    *e=(struct isa_firmware_event){r34_node.id.origin,r34_node.id.origin==NDIS_ISA_ACPI?3:FIRMWARE_ISA_ALL,event};
    isa_firmware_work_with(e,r34_restart,r34_discover);
}
static void round34_firmware_lifecycle(void)
{
    static struct installed saved; saved=card;
    struct installed *previous[NDIS_HOST_MAX];memcpy(previous,installed,sizeof(previous));memset(installed,0,sizeof(installed));
    struct ndp_manifest *package=card.package;memset(&card,0,sizeof(card));card.package=package;installed[0]=&card;
    memset(&r34_node,0,sizeof(r34_node));r34_node.id.origin=NDIS_ISA_ACPI;r34_node.source=7;r34_isa_nodes=1;
    card.native.nonpci=true;card.native.isa_id=r34_node.id;card.native.host.state=NDIS_HOST_LIVE;
    card.native.binding.adapter[0].live=true;card.native.miniport.state=NDIS_MP_RUNNING;card.activation.state=NDIS_ACT_READY;
    r34_query_pending=2;r34_event(FIRMWARE_ISA_CHECK);
    assert(r34_queries==3 && !r34_cancels && r34_cached==1 && r34_restarts==1 && r34_discoveries==1 && !card.firmware_restart);
    /* A veto sends cancellation and leaves the operational host untouched. */
    r34_veto=true;r34_event(FIRMWARE_ISA_EJECT);
    assert(r34_cancels==1 && r34_requeries==1 && r34_restarts==1 && r34_eject_failures==1 && ndis_host_live(&card.native.host) && !strcmp(card.reason,"running"));
    r34_veto=false;r34_gone=true;r34_event(FIRMWARE_ISA_EJECT);
    assert(!ndis_host_live(&card.native.host) && card.firmware_restart && !strcmp(card.reason,"device-not-present") && r34_restarts==1);
    r34_gone=false;r34_event(FIRMWARE_ISA_CHECK);
    assert(ndis_host_live(&card.native.host) && !card.firmware_restart && r34_restarts==2);
    /* BIOS PREPARE is acknowledged only after stop, then waits for CHECK. */
    r34_node.id.origin=NDIS_ISA_BIOS;card.native.isa_id.origin=NDIS_ISA_BIOS;
    unsigned cached=r34_cached;r34_event(FIRMWARE_ISA_PREPARE);
    assert(r34_responses==1 && r34_accept && !ndis_host_live(&card.native.host) && r34_cached==cached && card.firmware_restart);
    r34_event(FIRMWARE_ISA_CHECK);assert(ndis_host_live(&card.native.host) && r34_restarts==3);
    r34_veto=true;r34_event(FIRMWARE_ISA_PREPARE);
    assert(r34_responses==2 && !r34_accept && ndis_host_live(&card.native.host));r34_veto=false;
    r34_response=1;r34_event(FIRMWARE_ISA_PREPARE);r34_response=0;
    assert(r34_responses==3 && r34_accept && ndis_host_live(&card.native.host) && !card.firmware_restart && r34_restarts==4);
    card=saved;memcpy(installed,previous,sizeof(previous));r34_isa_nodes=0;
    puts("PASS round 34 firmware CM lifecycle: query/cancel veto, stop before requery, missing/reappeared node, BIOS prepare acknowledgement then restart");
}
