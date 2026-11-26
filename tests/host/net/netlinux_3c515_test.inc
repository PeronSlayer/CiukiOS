/* 3c515 Corkscrew PIO windows plus an ISA 8237 cascade channel. */
int nlc_isa_prepare_515(struct netif *,unsigned);
int nlc_isa_release_515(struct netif *);
static u8 cs_dma_mask,cs_dma_mode;
static bool cs_hold_eeprom,cs_invalid_dma,cs_down_stall,cs_hold_dma;
static unsigned cs_flip_down;
static unsigned cs_bus_mode;
static u32 cs_up,cs_down,cs_master_addr,cs_master_len,cs_master_status;
static void cs_download(void)
{
    for(unsigned n=0;n<4 && cs_down && !cs_down_stall && !el.hold_tx;n++) {
        u32 *r=bus_pointer(cs_down,16);unsigned bytes=r[3]&0x1fff;
        T(bytes>=60 && bytes<=1514 && (r[3]&0x80000000u));
        memcpy(el.frame,bus_pointer(r[2],bytes),bytes);el.tx_packets++;cs_down=r[0];el.status|=0x201;
    }
}
static u32 cs_read(void *cookie,u16 port,unsigned width)
{
    T(port!=0xde && port!=0xd0); /* write-only mask / read-clear shared status */
    T(port>=device.base);unsigned r=port-device.base;
    if(r==0x404) {if(cs_flip_down && ++cs_flip_down==3)return UINT32_MAX;return cs_down;}
    if(r==0x418)return cs_up;
    if(el.window==7) {
        if(r==0)return cs_master_addr;
        if(r==6)return cs_master_len;
        if(r==12)return cs_master_status;
    }
    if(r==0x2000)return 5;
    if(r==0x2002)return (device.base&0x1f0)|11;
    if(r==0x200a)return cs_hold_eeprom ? 0x200 : 0;
    if(r==0x200c)return el.eeprom[el.ee_index];
    if(el.window==3 && r==0 && width==4)return 4u<<20; /* 100baseTX */
    if(el.window==3 && r==8)return 2;
    if(r>=16 && r<32) {
        u16 old=el.window;el.window=1;u32 v=el_read(cookie,device.base+r-16,width);el.window=old;return v;
    }
    return el_read(cookie,port,width);
}
static void cs_write(void *cookie,u16 port,u32 value,unsigned width)
{
    if(port==0xd4) {T(width==1 && (value&3)==1);if(value&4)cs_dma_mask|=2;else cs_dma_mask&=~2;return;}
    if(port==0xd6) {T(width==1 && value==0xc1 && (cs_dma_mask&2));cs_dma_mode=value;return;}
    T(port>=device.base);unsigned r=port-device.base;
    if(r==0x40f) {T(width==1 && value==6);return;}
    if(r==0x404) {cs_down=value;cs_download();return;}
    if(r==0x418) {cs_up=value;return;}
    if(r==0xe && width==2 && (value==0x3002 || value==0x3000)) {
        if(value==0x3002)cs_down_stall=true;
        if(!cs_hold_dma)el.status&=~0x800u;
        return;
    }
    if(r==0xe && width==2 && value==0x3003) {cs_down_stall=false;cs_download();return;}
    if(r==0xe && width==2 && value==0xa001) {
        T(cs_master_len>=el.tx_length && cs_master_len<=1520);
        memcpy(el.frame,bus_pointer(cs_master_addr,cs_master_len),el.tx_length);
        el.tx_headers=0;el.tx_packets++;cs_master_status|=0x1000;el.status|=0x101;return;
    }
    if(el.window==7) {
        if(r==0 && width==4) {cs_master_addr=value;return;}
        if(r==6 && width==2) {cs_master_len=value;return;}
        if(r==12 && width==2) {cs_master_status&=~value;if(value&0x1000)el.status&=~0x100u;return;}
    }
    if(r==0x200a) {T((value&0xc0)==0x80);el.ee_index=value&63;return;}
    if(r>=16 && r<32) {
        if(r==16 && width==4 && !el.tx_headers) {el.tx_length=value;el.tx_headers=2;return;}
        u16 old=el.window;el.window=1;el_write(cookie,device.base+r-16,value,width);el.window=old;return;
    }
    /* Window 3 configuration, station masks and diagnostic extension. */
    if(el.window==3 && r==0 && width==4)return;
    el_write(cookie,port,value,width);
}
static int cs_activate_fixture(void *cookie)
{T(cookie==&device);device.media_control=cs_bus_mode==1 ? 16 : 0;return nlc_isa_prepare_515(&device,cs_invalid_dma ? 4 : 5);}
static int cs_restore_fixture(void *cookie)
{T(cookie==&device && !(el.diag&0xe00) && (cs_dma_mask&2));return nlc_isa_release_515(&device);}
static int cs_setup_fixture(unsigned fault)
{
    init();nlc_linux_release(&context);nlc_linux_leave(&context);memset(&el,0,sizeof(el));
    struct net_io io=device.io;io.read=cs_read;io.write=cs_write;
    memset(&device,0,sizeof(device));memset(resources,0,sizeof(resources));
    resource_count=physical_pages=physical_released=irq_added=irq_removed=mmio_maps=mmio_unmaps=0;
    devices[0]=&device;device_count=1;g_boot.flags=0;worker=0;worker_wait_ready=false;
    el.eeprom[0]=0x5254;el.eeprom[1]=0x0012;el.eeprom[2]=0x3456;el.eeprom[7]=0x6d50;
    el.eeprom[16]=0x11c7;el.media=0x800;cs_invalid_dma=fault==1;cs_dma_mask=15;
    cs_up=cs_down=cs_master_addr=cs_master_len=cs_master_status=0;cs_down_stall=cs_hold_dma=false;cs_flip_down=0;
    if(cs_bus_mode==1)device.media_control=16;
    if(cs_bus_mode==2)el.eeprom[16]=0x11e7;cs_dma_mode=0;cs_hold_eeprom=fault==2;
    if(fault==3)el.eeprom[16]=0x1234;
    return netif_attach_isa(&device,&nlc_net_3c515,0x300,11,&io,&device,cs_activate_fixture,cs_restore_fixture);
}
static void cs_receive(const u8 *frame,unsigned bytes)
{
    if(cs_up) {
        u32 *r=bus_pointer(cs_up,16);T(!(r[1]&0x8000));memcpy(bus_pointer(r[2],bytes),frame,bytes);
        r[1]=0x8000|bytes;cs_up=r[0];el.status|=0x401;
    } else el_receive(frame,bytes);
}
static void framework_cs_test(void)
{
    int attach=cs_setup_fixture(0);
    if(attach)fprintf(stderr,"CS mode=%u attach=%d reason=%s status=%x diag=%x up=%x down=%x corefault=%u\n",cs_bus_mode,attach,device.reason,el.status,el.diag,cs_up,cs_down,device.driver_context ? ((struct nlc_linux *)device.driver_context)->core.fault : 0);
    T(!attach);
    T(device.ready && device.running && device.irq_attached && device.isa && device.isa_dma==5);
    T(resource_count==6 && !(cs_dma_mask&2) && cs_dma_mode==0xc1);
    u8 frame[1514];for(unsigned i=0;i<sizeof(frame);i++)frame[i]=(u8)i;
    for(unsigned i=0;i<64;i++) {
        unsigned bytes=i&1 ? 1514 : 60;T(!netif_transmit(&device,device.generation,frame,bytes));
        T(!memcmp(frame,el.frame,bytes));cs_receive(frame,bytes);
        T(chained(11,chained_owner));T(!el.mask);
        T(netif_poll(&device));struct net_packet p;T(netif_pop(&device,&p));
        T(p.length==bytes && !memcmp(p.data,frame,bytes));T(!el.status && el.mask);
    }
    T(device.stats.tx_completed==64 && device.stats.rx_packets==64 && device.stats.tx_bytes==32*(60+1514));
    if(cs_up) {
        for(unsigned i=0;i<8;i++)cs_receive(frame,60);
        T(chained(11,chained_owner));
        for(unsigned i=0;i<8;i++) {T(netif_poll(&device));struct net_packet p;T(netif_pop(&device,&p) && p.length==60);}
        T(device.stats.rx_packets==72);
    }
    T(!netif_promiscuous(&device,device.generation,true));
    el.media&=~0x800;T(nlc_native_link(&device)==NET_LINK_DOWN);
    el.media|=0x800;T(nlc_native_link(&device)==NET_LINK_UP);
    for(unsigned i=0;i<2;i++) {
        T(!net_power_suspend());T(!(el.diag&0xe00) && (cs_dma_mask&2));
        T(!net_power_resume());T(el.filter==15 && el.mask && device.running && !(cs_dma_mask&2));
    }
    T(!netif_stop(&device));T(!allocations && !physical_pages && irq_removed==1 && (cs_dma_mask&2));
    for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
}

static void framework_cs_fault_tests(void)
{
    for(unsigned fault=1;fault<=7;fault++) {
        int e=cs_setup_fixture(fault<=3 ? fault : 0);
        if(fault<=3)T(e<0);
        else {
            T(!e);
            if(fault==4) {el.hold_stop=true;T(netif_stop(&device)==-EIO);}
            if(fault==5) {el.missing=true;T(chained(11,chained_owner));T(!netif_poll(&device));}
            if(fault==6) {el.hold_discard=true;T(!netif_poll(&device));}
            if(fault==7) {u8 frame[60]={0};el.hold_tx=true;T(!netif_transmit(&device,device.generation,frame,60));model.now+=1001;T(!netif_poll(&device));}
        }
        T(device.quarantined && device.dma && physical_pages==7 && (cs_dma_mask&2));
        for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_QUARANTINED);
        /* Fixture-only repair; production never clears a fault or reclaims
         * these leases without an independent stop proof. */
        el.hold_stop=el.hold_discard=el.hold_tx=el.missing=false;cs_hold_eeprom=false;
        device.quarantined=device.stopping=device.fault_pending=false;
        for(unsigned i=0;i<resource_count;i++)resources[i].state=RS_ACTIVE;
        if(device.driver_context)((struct nlc_linux *)device.driver_context)->core.fault=false;
        T(!netif_stop(&device));T(!allocations && !physical_pages && (cs_dma_mask&2));
        for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_RELEASED);
    }
}

static void framework_cs_dma_faults(void)
{
    cs_bus_mode=2;
    for(unsigned fault=0;fault<5;fault++) {
        T(!cs_setup_fixture(0));struct nlc_linux *c=device.driver_context;
        u32 *rx=c->coherent[0].pointer,*tx=rx+8*4;u32 saved=rx[2];
        if(fault==0)rx[2]=UINT32_MAX;
        if(fault==1)rx[1]=0x8000|1600;
        if(fault==2 || fault==3) {
            u8 frame[60]={0};T(!netif_transmit(&device,device.generation,frame,60));
            if(fault==2) {saved=tx[2];tx[2]=UINT32_MAX;}else cs_flip_down=1;
        }
        if(fault==4) {el.status|=0x800;cs_hold_dma=true;T(netif_stop(&device)==-EIO);}else T(!netif_poll(&device));
        T(device.quarantined && c->core.fault && physical_pages==7 && c->coherent[0].pointer && (cs_dma_mask&2));
        for(unsigned i=0;i<resource_count;i++)T(resources[i].state==RS_QUARANTINED);
        if(fault==0)rx[2]=saved;if(fault==1)rx[1]=0;if(fault==2)tx[2]=saved;
        cs_flip_down=0;cs_hold_dma=false;el.status&=~0x800u;
        c->core.fault=device.fault_pending=device.quarantined=device.stopping=false;
        for(unsigned i=0;i<resource_count;i++)resources[i].state=RS_ACTIVE;
        T(!netif_stop(&device));T(!allocations && !physical_pages);
    }
    cs_bus_mode=1;T(!cs_setup_fixture(0));u8 frame[60]={0};T(!netif_transmit(&device,device.generation,frame,60));
    T(!netif_stop(&device));T(!allocations && !physical_pages);cs_bus_mode=0;
}
