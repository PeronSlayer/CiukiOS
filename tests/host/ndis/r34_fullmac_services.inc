/* SPDX-License-Identifier: GPL-2.0-only */
static uint32_t r34fm_alloc(void *ctx,uint32_t bytes) { (void)ctx;return ndis_nt_pool(&r,0,bytes,1); }
static int r34fm_free(void *ctx,uint32_t at) { (void)ctx;return ndis_nt_free(&r,at); }
static void *r34fm_store(void *ctx,void *old,uint32_t before,uint32_t bytes)
{ (void)ctx;(void)before;if(!bytes) { free(old);return 0; }assert(!old);return calloc(1,bytes); }
static bool r34fm_executable(void *ctx,uint32_t fn) { (void)ctx;return fn==0x101000; }
static void r34fm_fault(void *ctx,const char *why) { (void)ctx;(void)why;assert(0); }
static void r34fm_complete(void *ctx,enum ndis_fm_operation op,uint32_t binding,uint32_t cookie,uint32_t status,uint32_t extra,uint32_t done)
{ (void)ctx;(void)op;(void)binding;(void)cookie;(void)status;(void)extra;(void)done;assert(0); }
static void round34_fullmac_services(void)
{
    mp_setup(false);struct ndis_fullmac fm;
    struct ndis_fullmac_ops ops={.read=rd,.write=wr,.alloc=r34fm_alloc,.free=r34fm_free,.store=r34fm_store,
        .executable=r34fm_executable,.enqueue=mp_queue,.result=mp_result,.fault=r34fm_fault,.complete=r34fm_complete};
    assert(ndis_fullmac_init(&fm,&ops,h.generation));ns.fullmac=&fm;
    uint32_t out=ndis_nt_pool(&r,0,128,1),p=ndis_nt_pool(&r,0,192,1),b=ndis_nt_pool(&r,0,32,1);assert(out && p && b);
    uint32_t init[4]={out,0,0,0};assert(!ndis_fullmac_service(&fm,0x31,init,4));
    uint8_t chars[54]={3};for(unsigned i=0;i<10;i++) pe_put32(chars+6+i*4u,0x101000);
    assert(wr(0,p+128,chars,54));uint32_t reg[6]={out,out+4,r32d_word(out),0,p+128,54};
    assert(!ndis_fullmac_service(&fm,0x33,reg,6) && !r32d_word(out));uint32_t mac=r32d_word(out+4),zero[2]={0,0};assert(wr(0,p+112,zero,8));
    uint32_t ar[6]={out,mac,1,mp.config,p+112,0};assert(!ndis_fullmac_service(&fm,0x35,ar,6));uint32_t adapter=r32d_word(out);assert(adapter);
    mp.attributes_set=false;uint32_t share[5]={adapter,256,1,out,out+4};assert(!svc(NDIS_OP_CiukiVxdNdisAllocateSharedMemory,share,5));
    uint32_t shared=r32d_word(out),physical=r32d_word(out+4);assert(shared && physical && !mp.attributes_set);
    uint32_t free_shared[5]={adapter,256,1,shared,physical};assert(!svc(NDIS_OP_CiukiVxdNdisFreeSharedMemory,free_shared,5));mp.attributes_set=true;
    uint32_t no_bus[4]={out,mp.config,out+4,out+8};assert(!svc(NDIS_OP_CiukiVxdNdisReadEisaSlotInformation,no_bus,4) && r32d_word(out)==NDIS_FAILURE);
    assert(!svc(NDIS_OP_CiukiVxdNdisReadMcaPosInformation,no_bus,4) && r32d_word(out)==NDIS_FAILURE);
    /* A real packed Win9x DMA description and buffer use the same owned
     * controller/map buffer as the miniport path, with explicit layouts. */
    struct ndis_sysdma model={.ops={0,r32d_out,r32d_in,r32d_exclude,r32d_restore,r32d_claim,r32d_release,r32d_buffer,r32d_free}};ns.sysdma=&model;
    uint8_t desc[19]={0,0,1};pe_put32(desc+15,3);assert(wr(0,p+64,desc,19));
    uint32_t dma[5]={out,out+4,adapter,p+64,128};assert(!svc(NDIS_OP_CiukiVxdNdisAllocateDmaChannel,dma,5) && !r32d_word(out));
    uint32_t dh=r32d_word(out+4);assert(dh && model.channel[0].live && r32d_word(dh)==3);
    uint32_t db[4]={0,p+96,0,16};uint8_t pattern[16];memset(pattern,0x5a,16);assert(wr(0,b,db,16) && wr(0,p+96,pattern,16));
    uint32_t dx[6]={out,dh,b,2,8,1};assert(!svc(NDIS_OP_CiukiVxdNdisSetupDmaTransfer,dx,6) && !r32d_word(out) && !memcmp(model.channel[0].buffer,pattern+2,8));
    assert(!svc(NDIS_OP_CiukiVxdNdisCompleteDmaTransfer,dx,6) && !r32d_word(out));
    assert(!svc(NDIS_OP_CiukiVxdNdisFreeDmaChannel,&dh,1) && !model.channel[0].live);ns.sysdma=0;
    uint32_t pa[3]={b,out,out+24};assert(!svc(NDIS_OP_CiukiVxdNdisGetBufferPhysicalAddress,pa,3) && r32d_word(out+24)==1 && r32d_word(out+4)==16);
    uint32_t chain[8]={b+16,0x20f003,0,13,0,0x20f000,0,4097},packet[8]={0,0,b,b+16,0,0,0,0};
    assert(wr(0,b,chain,sizeof(chain)) && wr(0,p,packet,sizeof(packet)));
    uint32_t query[5]={p,out,out+4,out+8,out+12};assert(!svc(NDIS_OP_CiukiVxdNdisQueryPacket,query,5));
    uint32_t result[4];assert(rd(0,out,result,sizeof(result)) && result[0]==3 && result[1]==2 && result[2]==b && result[3]==4110);
    uint32_t qb[3]={b,out,out+4};assert(!svc(NDIS_OP_CiukiVxdNdisQueryBuffer,qb,3));
    assert(rd(0,out,result,8) && result[0]==0x20f003 && result[1]==13);
    uint32_t next[2]={b,out};assert(!svc(NDIS_OP_CiukiVxdNdisGetNextBuffer,next,2) && rd(0,out,result,4) && result[0]==b+16);
    assert(!svc(NDIS_OP_CiukiVxdNdisReinitializePacket,&p,1));assert(rd(0,p,packet,sizeof(packet)) && !packet[2] && !(packet[7]&255));
    uint32_t memory[4]={out,64,0,UINT32_MAX};assert(svc(NDIS_OP_CiukiVxdNdisAllocateMemory,memory,4)==NDIS_SUCCESS);
    assert(rd(0,out,result,4) && result[0] && ndis_nt_free(&r,result[0]));
    uint32_t buffer_pool[3]={out,out+4,4};assert(!svc(NDIS_OP_NdisAllocateBufferPool,buffer_pool,3));uint32_t pool;assert(rd(0,out+4,&pool,4) && pool);
    uint8_t source[16],copied[16];for(unsigned i=0;i<16;i++) source[i]=(uint8_t)(i+1);
    assert(wr(0,p+64,source,16));
    uint32_t ab[5]={out,out+4,pool,p+64,16};assert(!svc(NDIS_OP_CiukiVxdNdisAllocateBuffer,ab,5));uint32_t first;assert(rd(0,out+4,&first,4) && first);
    ab[3]=p+96;assert(!svc(NDIS_OP_CiukiVxdNdisAllocateBuffer,ab,5));uint32_t second;assert(rd(0,out+4,&second,4) && second);
    uint32_t q=ndis_nt_pool(&r,0,192,1),chain_args[2]={p,first};assert(q && !svc(NDIS_OP_CiukiVxdNdisChainBufferAtFront,chain_args,2));
    chain_args[0]=q;chain_args[1]=second;assert(!svc(NDIS_OP_CiukiVxdNdisChainBufferAtBack,chain_args,2));
    uint32_t copy[6]={q,2,8,p,3,out};assert(!svc(NDIS_OP_CiukiVxdNdisCopyFromPacketToPacket,copy,6));assert(rd(0,out,result,4) && result[0]==8);
    assert(rd(0,p+96,copied,16) && !memcmp(copied+2,source+3,8));
    uint32_t first_args[5]={p,out,out+4,out+8,out+12};assert(!svc(NDIS_OP_CiukiVxdNdisGetFirstBufferFromPacket,first_args,5));
    assert(rd(0,out,result,16) && result[0]==first && result[1]==p+64 && result[2]==16 && result[3]==16);
    uint32_t unchain[2]={p,out};assert(!svc(NDIS_OP_CiukiVxdNdisUnchainBufferAtFront,unchain,2));assert(rd(0,out,result,4) && result[0]==first);
    unchain[0]=q;assert(!svc(NDIS_OP_CiukiVxdNdisUnchainBufferAtBack,unchain,2));assert(rd(0,out,result,4) && result[0]==second);
    assert(!svc(NDIS_OP_CiukiVxdNdisFreeBuffer,&first,1) && !svc(NDIS_OP_CiukiVxdNdisFreeBuffer,&second,1) && !svc(NDIS_OP_NdisFreeBufferPool,&pool,1));assert(ndis_nt_free(&r,q));
    /* Original EqualString ignores counts and compares NUL ANSI buffers. */
    struct ndis_nt_string x={0,0,out+64},y={99,99,out+80};assert(wr(0,out+24,&x,8) && wr(0,out+32,&y,8) && wr(0,out+64,"AbC",4) && wr(0,out+80,"aBc",4));
    uint32_t equal[3]={out+24,out+32,1};assert(svc(NDIS_OP_CiukiVxdNdisEqualString,equal,3)==1);equal[2]=0;assert(!svc(NDIS_OP_CiukiVxdNdisEqualString,equal,3));
    memset(&configuration,0,sizeof(configuration));configuration.version=7;configuration.parameter_count=1;ns.parameters=CONFIG;
    struct ndp_parameter *parameter=&configuration.parameters[0];strcpy(parameter->key,"adapter/");strcpy(parameter->name,"v\351");
    parameter->type=NDP_STRING;parameter->bytes=2;parameter->data[0]=0xe9;parameter->data[1]=0;
    uint32_t open[3]={out,out+4,mp.config};assert(!svc(NDIS_OP_CiukiVxdNdisOpenConfiguration,open,3));uint32_t handle;assert(rd(0,out+4,&handle,4) && handle);
    struct ndis_nt_string ansi={2,2,out+32};uint8_t keyword[2]={'V',0xc9};assert(wr(0,out+24,&ansi,8) && wr(0,out+32,keyword,2));
    uint32_t args[5]={out,out+4,handle,out+24,2};assert(!svc(NDIS_OP_CiukiVxdNdisReadConfiguration,args,5));
    uint32_t value;assert(rd(0,out,result,8) && !result[0]);value=result[1];assert(rd(0,value,result,12) && result[0]==2 && result[1]==(1u|1u<<16));
    uint8_t bytes[1];assert(rd(0,result[2],bytes,1) && bytes[0]==0xe9);
    assert(!svc(NDIS_OP_NdisCloseConfiguration,&handle,1));ndis_fullmac_stop(&fm);ns.fullmac=0;
    assert(ndis_nt_free(&r,out) && ndis_nt_free(&r,p) && ndis_nt_free(&r,b));
    /* A cyclic buffer chain cannot spin in a kernel service. */
    mp_setup(false);fm=(struct ndis_fullmac){.live=true,.generation=h.generation};ns.fullmac=&fm;
    out=ndis_nt_pool(&r,0,32,1);p=ndis_nt_pool(&r,0,192,1);b=ndis_nt_pool(&r,0,16,1);
    uint32_t cycle[4]={b,0x20f000,0,1};packet[2]=packet[3]=b;assert(wr(0,b,cycle,16) && wr(0,p,packet,32));
    query[0]=p;query[1]=query[2]=query[3]=query[4]=out;
    assert(svc(NDIS_OP_CiukiVxdNdisQueryPacket,query,5)==NDIS_FAILURE && !ndis_host_live(&h));ns.fullmac=0;
    puts("PASS full-MAC VxD packet/buffer allocation/chains/copies, ANSI configuration/string ABI, memory32 and cycle containment");
}
