/* fx-ndis round 33 (agent B, the round-32 remaining item): the deferred
 * (NDIS_STATUS_PENDING) path of NdisIMQueueMiniportCallback with its
 * MiniportCallback in an export-driver module of the host, as an
 * intermediate driver loaded beside the miniport (one NT kernel address
 * space) passes it. ndis_nt_deferred_call accepts the host's code: the
 * image or a module of its set (ntimage.h ntimage_executable; native.c
 * gives the host image the host's module set, images loaded later
 * included). Included by miniport_test.c after r32_sysdma.inc.
 * SPDX-License-Identifier: GPL-2.0-only */
static struct ntimage r33b_module;
static bool r33b_queued(uint32_t fn,uint32_t context,uint32_t argument)
{
    for(unsigned i=0;i<64;i++) if(calls[i].live && calls[i].kind==NDIS_HOST_DPC && calls[i].fn==fn && calls[i].args[0]==context &&
        calls[i].args[1]==argument) return true;
    return false;
}
static void round33b_deferred_module(void)
{
    mp_setup(false);
    r33b_module=(struct ntimage){.loaded=true,.platform={.user_host=true},.pe={.base=0x300000,.size=0x2000,.section_count=1,
        .sections={{.span=0x2000,.flags=0x60000020}}}};
    struct ndis_module_set set={0};
    assert(ndis_module_add(&set,&r33b_module,"R33MOD.SYS"));
    /* Without the module in the host's set its routine is not the host's
     * code: refused, nothing queued, no fault. */
    uint32_t sw=ndis_nt_pool(&r,0,8,1),sa[2]={mp.adapter,sw},handle=0;
    assert(svc(NDIS_OP_NdisIMSwitchToMiniport,sa,2)==1 && rd(0,sw,&handle,4) && handle);   /* a switch in effect: queued, not run in place */
    uint32_t qc[3]={mp.adapter,0x300010,0x3333};
    assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_FAILURE && h.state==NDIS_HOST_LIVE && !r33b_queued(0x300010,mp.context,0x3333));
    /* The module loaded beside the miniport: queued at DISPATCH_LEVEL,
     * NDIS_STATUS_PENDING. */
    image.platform.modules=&set;
    assert(svc(NDIS_OP_NdisIMQueueMiniportCallback,qc,3)==NDIS_PENDING && h.state==NDIS_HOST_LIVE && r33b_queued(0x300010,mp.context,0x3333));
    const uint32_t args[2]={0x11,0x22};
    assert(ndis_nt_deferred_call(&r,0x300020,2,args,true)==1 && r33b_queued(0x300020,0x11,0x22));
    assert(!ndis_nt_deferred_call(&r,0x7000,2,args,true) && h.state==NDIS_HOST_LIVE);   /* outside every image */
    /* Its image cannot leave while the callback is queued (Windows' bug
     * check 0xCE, contained by the held-image check). */
    const char *what=0;uint32_t at=0;
    assert(ndis_nt_pending_in(&r,0x300000,0x2000,&what,&at)==2 && what && !strcmp(what,"queued miniport callback") && at==0x300010);
    uint32_t rb[2]={mp.adapter,handle};assert(!svc(NDIS_OP_NdisIMRevertBack,rb,2));
    image.platform.modules=0;
    puts("PASS NDIS round 33 NdisIMQueueMiniportCallback deferred to an export-driver module's routine (agent B)");
}
