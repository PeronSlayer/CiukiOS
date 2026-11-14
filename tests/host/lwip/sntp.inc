/* Real UDP fake server, on lwIP loopback. No external network. */
#include <ciuki/sntp.h>
#pragma weak sntp_core_pass
#pragma weak sntp_transport_configure
#pragma weak sntp_transport_update
#pragma weak sntp_transport_snapshot
#pragma weak sntp_transport_sample
#pragma weak sntp_transport_complete
#pragma weak sntp_server_valid
static int fake_sntp_mode;
static int64_t fake_sntp_offset;
static struct udp_pcb *fake_sntp;
static unsigned fake_sntp_packets;
static int64_t fake_sntp_epoch=1794614400000LL;
int64_t sntp_utc_ms(void) { return fake_sntp_epoch + (int64_t)cu_now(); }
static void ntp_stamp(unsigned char *b,int64_t ms)
{
    put32(b,(uint32_t)(ms/1000+2208988800LL));
    put32(b+4,(uint32_t)(((uint64_t)(ms%1000)<<32)/1000));
}
static void fake_sntp_reply(void *a,struct udp_pcb *pcb,struct pbuf *p,const ip_addr_t *from,u16_t port)
{
    (void)a; unsigned char b[48]={0};CHECK(p->tot_len==48);
    CHECK(pbuf_copy_partial(p,b,48,0)==48);pbuf_free(p);fake_sntp_packets++;
    CHECK(b[0]==0x23);memcpy(b+24,b+40,8);b[0]=0x24;b[1]=2;
    ntp_stamp(b+32,sntp_utc_ms()+fake_sntp_offset);memcpy(b+40,b+32,8);
    if(fake_sntp_mode==1){b[1]=0;memcpy(b+12,"RATE",4);}
    if(fake_sntp_mode==2)b[0]=0x23;
    if(fake_sntp_mode==3)b[0]=0x1c;
    if(fake_sntp_mode==4)return;
    if(fake_sntp_mode==5){b[1]=0;memcpy(b+12,"DENY",4);}
    if(fake_sntp_mode==6)b[0]|=0xc0;
    if(fake_sntp_mode==7)b[24]^=1;
    if(fake_sntp_mode==8)memset(b+40,0,8);
    if(fake_sntp_mode==9){b[1]=0;memcpy(b+12,"RSTR",4);}
    if(fake_sntp_mode==10)b[1]=16;
    if(fake_sntp_mode==11)memset(b+32,0,8);
    struct pbuf *reply=pbuf_alloc(PBUF_TRANSPORT,48,PBUF_RAM);CHECK(reply);
    memcpy(reply->payload,b,48);CHECK(udp_sendto(pcb,reply,from,port)==ERR_OK);pbuf_free(reply);
}
static void fake_sntp_start(void *unused)
{
    (void)unused;fake_sntp=udp_new();CHECK(fake_sntp);
    CHECK(udp_bind(fake_sntp,IP4_ADDR_ANY,123)==ERR_OK);udp_recv(fake_sntp,fake_sntp_reply,NULL);
}
static void fake_sntp_pass(void *unused) { (void)unused;sntp_core_pass(); }
static void fake_sntp_stop(void *unused) { (void)unused;udp_remove(fake_sntp); }
static void sntp_pass(void)
{
    CHECK(tcpip_callback_wait(fake_sntp_pass,NULL)==ERR_OK);
    CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK);
    cu_sleep(5);CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK);
}
static struct ciuki_sntp sntp_status(void)
{struct ciuki_sntp q;sntp_transport_snapshot(&q);return q;}
static void sntp_tests(void)
{
    CHECK(sntp_server_valid("pool.ntp.org") && !sntp_server_valid("bad\nserver") && !sntp_server_valid("-bad") && !sntp_server_valid("bad..name"));
    CHECK(!net_stack_attach(0,client_mac,true));check_address(PP_HTONL(0xc0000264));
    CHECK(tcpip_callback_wait(fake_sntp_start,NULL)==ERR_OK);
    uint64_t advance=0;
    for(int mode=0;mode<=11;mode++) {
        if(mode==11)fake_sntp_epoch=2114380800000LL; /* 2037: NTP era 1. */
        /* Different textual loopback address resets the old association's KoD. */
        char server[128]={0};snprintf(server,sizeof(server),"127.0.0.%0*d",mode+1,1);
        fake_sntp_mode=mode;fake_sntp_offset=mode ? 60000 : -250;
        sntp_transport_configure(server,true);advance+=20000;cu_host_clock_offset(advance);
        unsigned packets=fake_sntp_packets;sntp_pass();
        if(fake_sntp_packets!=packets+1) { struct ciuki_sntp dbg=sntp_status();fprintf(stderr,"SNTP mode=%d packets=%u/%u result=%u flags=%u server=%s\n",mode,fake_sntp_packets,packets,dbg.result,dbg.flags,dbg.server); }
        CHECK(fake_sntp_packets==packets+1);
        struct ciuki_sntp q=sntp_status();int64_t offset=0;
        if(mode==0) {
            CHECK(sntp_transport_sample(&offset) && offset>=-252 && offset<=-248);
            sntp_transport_complete(CIUKI_SNTP_SLEW,0,sntp_utc_ms()/1000);
            CHECK(sntp_status().result==CIUKI_SNTP_SLEW);
            CHECK(sntp_transport_update()==-EBUSY);
            advance+=604800001;cu_host_clock_offset(advance);fake_sntp_offset=120000;sntp_pass();
            CHECK(sntp_transport_sample(&offset) && offset>=119998 && offset<=120002);
            sntp_transport_complete(CIUKI_SNTP_STEP,0,sntp_utc_ms()/1000);
        } else if(mode==1 || mode==5 || mode==9) {
            CHECK(q.result==CIUKI_SNTP_KOD && !sntp_transport_sample(&offset));
            CHECK(sntp_transport_update()==(mode==5 || mode==9 ? -EACCES : -EBUSY));
        } else if(mode==4 || mode==7) {
            CHECK(q.result==CIUKI_SNTP_WAITING);
            advance+=10001;cu_host_clock_offset(advance);sntp_pass();CHECK(sntp_status().result==CIUKI_SNTP_TIMEOUT);
        } else CHECK(q.result==CIUKI_SNTP_INVALID && !sntp_transport_sample(&offset));
    }
    /* Good era-1 reply after the 2036 seconds rollover. */
    fake_sntp_mode=0;fake_sntp_offset=250;
    sntp_transport_configure("127.0.0.0000000000001",true);sntp_pass();
    int64_t era_offset;CHECK(sntp_transport_sample(&era_offset) && era_offset>=248 && era_offset<=252);
    sntp_transport_complete(CIUKI_SNTP_SLEW,0,sntp_utc_ms()/1000);
    CHECK(sntp_status().last_utc>2085978496LL);
    sntp_transport_configure("127.0.0.20",false);sntp_pass();
    unsigned packets=fake_sntp_packets;advance+=604800001;cu_host_clock_offset(advance);sntp_pass();CHECK(packets==fake_sntp_packets);
    /* A pending DNS operation must be harmless after link loss. */
    dns_drop=true;sntp_transport_configure("missing.sntp.invalid",true);sntp_pass();
    CHECK(sntp_status().result==CIUKI_SNTP_WAITING);
    net_stack_link(0,false);CHECK(tcpip_callback_wait(core_barrier,NULL)==ERR_OK);sntp_pass();
    CHECK(!(sntp_status().flags&CIUKI_SNTP_PENDING));dns_drop=false;
    CHECK(sntp_transport_update()==-ENETDOWN);
    CHECK(tcpip_callback_wait(fake_sntp_stop,NULL)==ERR_OK);
    cu_host_clock_offset(0);puts("PASS fx-sntp: real UDP good/large/small, KoD RATE/DENY, mode/version, LI/zero, timeout/origin, weekly/disabled/offline, DNS cancellation and era 1");
}
