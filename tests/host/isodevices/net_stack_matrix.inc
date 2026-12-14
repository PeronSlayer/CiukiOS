/* One process per cold boot. Real NIC -> net_worker_step -> production
 * lwip_handoff -> lwIP DHCP, and back through hardware DMA/PIO. */
uint32_t iso_net_irq_save(void) {return irq_save();}
void iso_net_irq_restore(uint32_t f) {irq_restore(f);}
uint64_t iso_net_tsc(void) {return read_tsc_serialized();}
static struct model iso_first;
static struct second_model iso_second;
static unsigned iso_row;
static bool iso_cable=true;
static void iso_pump(unsigned ms)
{
    uint8_t frame[NET_FRAME_MAX];unsigned n;
    while((n=iso_peer_rx(frame))) {
        if(!iso_cable)continue;
        if(iso_row<3)model_receive(&iso_first,frame,n,false);
        else second_receive(&iso_second,frame,n,false);
        net_worker_step();
    }
    g_ticks+=ms;net_worker_step();iso_stack_tick(ms);
}
static void iso_wait_address(bool bound)
{
    for(unsigned i=0;i<2000;i++) {
        iso_pump(10);uint32_t ip=iso_stack_address();
        if(bound?ip==0x640200c0u:!ip)return;
    }
    fprintf(stderr,"ISO stack row=%u wanted bound=%u ip=%08x discover=%u request=%u\n",
            iso_row,bound,iso_stack_address(),iso_peer_discovers(),iso_peer_requests());
    CHECK(false);
}
static void iso_cable_set(bool up)
{
    iso_cable=up;
    if(iso_row==0) {if(up)iso_first.reg[0x58]&=~4u;else iso_first.reg[0x58]|=4;}
    else if(iso_row==1) {if(up) {iso_first.mii_status|=4;iso_first.latch_low=true;}else iso_first.mii_status&=~4u;}
    else if(iso_row==2)iso_first.cable_down=!up;
    else second_link(&iso_second,up);
    g_ticks+=1000;net_worker_step();iso_stack_barrier();
}
static int iso_stack_matrix(unsigned row)
{
    CHECK(row<6);iso_row=row;struct netif *d=devices[0];
    if(row<3) {model_setup(&iso_first,d,row==0?M_RTL:row==1?M_E100:M_NE);CHECK(!model_attach(&iso_first,d));}
    else {second_setup(&iso_second,d,row==3?S_E1000:row==4?S_PCNET:S_3COM);CHECK(!second_attach(&iso_second,d));}
    device_count=1;wire_tx=iso_peer_tx;iso_stack_begin();
    gen_t generation=d->generation;unsigned pages=page_count,adds=irq_adds;
    iso_wait_address(true);CHECK(iso_peer_discovers() && iso_peer_requests() && d->stats.rx_packets && d->stats.tx_completed);
    for(unsigned cycle=0;cycle<3;cycle++) {
        iso_cable_set(false);
        CHECK(d->link==(row==2?NET_LINK_UNKNOWN:NET_LINK_DOWN));
        if(row==2) {
            /* 8029 has no carrier sensor. An unplugged segment aborts TX
             * and drops every reply; the lease expires on real DHCP timers. */
            uint8_t frame[60]={0};uint64_t errors=d->stats.tx_errors,rx=d->stats.rx_packets;
            CHECK(!netif_transmit(d,d->generation,frame,sizeof(frame)));iso_pump(10);
            CHECK(d->stats.tx_errors>errors && d->stats.rx_packets==rx && !d->quarantined);
            iso_stack_expire();iso_pump(10);iso_stack_expire();iso_pump(10);
            iso_wait_address(false);
            unsigned before=iso_peer_requests();
            for(unsigned i=0;i<400;i++)iso_pump(10);
            CHECK(!iso_stack_address() && iso_peer_requests()==before && d->stats.rx_packets==rx);
        } else iso_wait_address(false);
        CHECK(d->running && d->ready && !d->quarantined);
        iso_cable_set(true);iso_wait_address(true);
        CHECK(d->generation==generation && page_count==pages && irq_adds==adds);
    }
    wire_tx=NULL;CHECK(!netif_stop(d) && !page_count);iso_stack_finish();device_count=0;
    printf("PASS fx-isodevices %s: physical TX/RX -> production worker/handoff -> DHCP bound, three cable losses/recoveries, stable leases/rings\n",d->driver->name);
    return 0;
}
