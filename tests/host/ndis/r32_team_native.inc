/* fx-ndis round 32 (teams, round 31 lead decision 1): the host's hardware
 * duties over its team members, in the production native.c: members join
 * before the bind (their line claims validated there), INTx masked and
 * causes read on every connected member, a member's MiniportISR with its own
 * context, a member's own interrupt line joining the kernel's chain with the
 * host's handler and its pending accounting resolved with its own claim, the
 * stop fence and quarantine covering the members. Included by
 * native_test.c. SPDX-License-Identifier: GPL-2.0-only */
static struct ndis_host_event t_step(uint32_t address,enum ndis_host_kind kind,uint32_t result,uint32_t recognized,uint32_t queue,uint32_t context)
{
    struct ndis_host_event e;assert(ndis_host_take(&t.host,0,&e) && e.kind==kind && e.address==address);
    if(kind==NDIS_HOST_ISR) {                            /* MiniportISR(&Recognized, &QueueDpc, Context) */
        uint32_t slot=(e.argument-t.shared_address-(uint32_t)offsetof(struct ndis_channel_shared,callback))/(uint32_t)sizeof(shared.callback[0]);
        assert(slot<NDIS_RING_SLOTS && shared.callback[slot][0]==3 && shared.callback[slot][3]==context);
    }
    shared.irq_result[0]=recognized;shared.irq_result[1]=queue;
    ndis_native_callback_result(&t,&e,result);assert(ndis_host_complete(&t.host,7,e.token,0));return e;
}
static void round32_team_hardware(const struct ntimage *base)
{
    static struct ntimage image;image=*base;image.quarantined=false;image.entered=false;
    static struct pci_func same={.vendor=0x8086,.device=0x100e,.dev=4,.irq_line=11,.irq_pin=1};
    static struct pci_func own={.vendor=0x8086,.device=0x100e,.dev=5,.irq_line=12,.irq_pin=1};
    task.state=T_BLOCKED;task.ndis_user_host=0;adapters[0]=0;claim_live=true;line12_live=true;mask_success=true;
    irq.owner=owner;irq12.owner=owner;config[6]=0;
    t=(struct ndis_native){0};t.memory.generation=7;t.shared_address=0x300000;t.isr=0x101000;t.dpc=0x101010;
    t.wake_worker=worker;t.complete_tx=tx;t.host.image=&image;
    /* Members join before the bind; the same function twice does not. */
    assert(ndis_native_member_join(&t,&same,2,3) && ndis_native_member_join(&t,&own,5,6) && t.member_count==2);
    assert(!ndis_native_member_join(&t,&own,5,6));
    /* A member line claim of another owner refuses the bind. */
    irq12.owner="someone-else";
    assert(!ndis_native_bind(&t,&task,&image,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true));
    irq12.owner=owner;t.host=(struct ndis_user_host){0};t.host.image=&image;adapters[0]=0;
    for(unsigned k=0;k<2;k++) adapters[k]=adapters[k]==&t?0:adapters[k];
    adapters[0]=0;
    unsigned masks_before=masks;
    assert(ndis_native_bind(&t,&task,&image,0,2,3,owner,7,0x200000,0x290000,4096,&shared,true));
    assert(t.host.state==NDIS_HOST_LIVE && !t.member[0].own_line && t.member[1].own_line && masks>masks_before);
    assert(!t.member[0].connected && !t.member[1].connected && !irq12_handler);
    /* A member's MiniportISR: its own context; on its own line, that line
     * joins the chain. A second entry with the same context is refused. */
    assert(ndis_native_member_irq(&t,&t.member[1],true,0x101000,0x101010,0x88) && t.member[1].connected && t.member[1].line_attached && irq12_handler);
    assert(!ndis_native_member_irq(&t,&t.member[1],true,0x101000,0x101010,0x88));
    assert(ndis_native_member_irq(&t,&t.member[0],true,0x101000,0x101010,0x99) && t.member[0].connected && !t.member[0].line_attached);
    /* An interrupt on the member's line: one host delivery; every NDIS
     * entry walks with its own context (level: no one recognises until the
     * member does); the member line's pending accounting resolves with its
     * claim, the host line's is untouched. */
    resolved=resolved12=0;
    assert(!irq12_handler(12,owner) && t.host.irq_pending && t.member[1].line_pending && t.irq_accounted);
    ndis_native_poll(&t);
    t_step(0x101000,NDIS_HOST_ISR,0,0,0,t.adapter_context);
    t_step(0x101000,NDIS_HOST_ISR,0,1,1,0x88);
    assert(resolved12==1 && !resolved && !t.member[1].line_pending && t.dpc_callback);
    t_step(0x101010,NDIS_HOST_DPC,0,0,0,0);assert(!t.host.irq_pending);
    /* The host line: its own accounting; the member on it walks too. */
    resolved=resolved12=0;
    assert(!irq_handler(11,owner) && t.host.irq_pending && !t.irq_accounted);ndis_native_poll(&t);
    t_step(0x101000,NDIS_HOST_ISR,0,0,0,t.adapter_context);t_step(0x101000,NDIS_HOST_ISR,0,0,0,0x88);
    t_step(0x101000,NDIS_HOST_ISR,0,1,0,0x99);
    assert(resolved==1 && resolved_recognized && !resolved12 && !t.host.irq_pending);
    /* A member's configuration space under the host's rules (no command
     * register writes; reads of its own function). */
    uint8_t value=0x55,bytes[4];
    assert(!ndis_native_member_pci(&t,&t.member[0],true,4,&value,1));
    assert(ndis_native_member_pci(&t,&t.member[0],true,0x40,&value,1)==1 && ndis_native_member_pci(&t,&t.member[0],false,0,bytes,4)==4);
    assert((config_selected>>11&31)==4);
    /* Disconnecting the member on its own line leaves that line. */
    assert(ndis_native_member_irq(&t,&t.member[1],false,0,0,0x88) && !t.member[1].connected && !t.member[1].line_attached && !irq12_handler);
    assert(ndis_native_member_irq(&t,&t.member[1],true,0x101000,0x101010,0x88) && irq12_handler);
    /* The stop: every member's function fenced, its own line removed and quarantined. */
    unsigned fenced=member_fences;
    ndis_host_stop(&t.host,"team-synthetic",0,0,0);
    assert(member_fences==fenced+2 && !irq12_handler && quarantines12==1 && !t.member[1].line_attached);
    puts("PASS round 32 team hardware: members joined before the bind (line claims checked), INTx over connected members, "
         "member MiniportISRs with their own contexts, a member's own line chained and accounted with its claim, member "
         "configuration space rules, members fenced and their lines quarantined at the stop");
}
