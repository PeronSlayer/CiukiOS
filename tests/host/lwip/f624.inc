/* f6-24: actual core timers, public SO_ERROR, and protected summaries. */
static void expire_syn(void *unused)
{
    (void)unused;
    for(unsigned i=0;i<300;i++)tcp_slowtmr();
}
static void refuse_syn(void *unused)
{
    (void)unused;
    CHECK(output_bytes>=54 && output_frame[23]==6 && (output_frame[47]&2));
    tcp_reply(output_frame,0,get32(output_frame+38)+1,0x14,NULL,0);
}
/* fx-dplaylan round 4: per-socket traffic records (what each socket moved in
 * the window, a closed socket's last traffic) and the UDP counters line, with
 * a datagram to a port nobody listens on counted as no_port. */
static void f624_traffic_records(void)
{
    cu_host_record=record_line;
    cu_host_clock_offset(120000);watch_pass(); /* earlier traffic reported, a window opens */
    unsigned from=records_now();
    int rx=net_socket_create(&client,AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0),tx=net_socket_create(&client,AF_INET,SOCK_DGRAM|SOCK_NONBLOCK,0);
    CHECK(rx>=0 && tx>=0);
    struct ciuki_sockaddr_in any={.family=AF_INET,.port=PP_HTONS(47624)},loop=address(47624),nobody=address(47699),source={0};
    CHECK(!net_socket_bind(&client,rx,&any,NULL));char text[8];
    for(unsigned i=0;i<3;i++) {
        CHECK(net_socket_io(&client,tx,"enum",4,0,&loop,true,NULL)==4);
        struct ciuki_pollfd p={rx,POLLIN,0};CHECK(net_poll(&client,&p,1,1000,NULL)==1);
        unsigned out=0;CHECK(net_socket_receive(&client,rx,text,sizeof(text),0,&source,NULL,&out)==4 && !memcmp(text,"enum",4));
    }
    CHECK(net_socket_io(&client,tx,"lost",4,0,&nobody,true,NULL)==4);
    unsigned open=net_socket_count();CHECK(!file_close(&client,tx));
    uint64_t end=cu_now()+4000;while(net_socket_count()>=open && cu_now()<end)cu_sleep(1);CHECK(net_socket_count()==open-1);
    cu_host_clock_offset(140000);watch_pass();
    CHECK(find_record(from,"[net] socket pid=1 proto=udp local=0.0.0.0:47624 ","in=3 rx=3 rx_bytes=12 tx=0 tx_bytes=0 closed=0 window_ms=10000")>=0);
    CHECK(find_record(from,"[net] socket pid=1 proto=udp ","last=127.0.0.1:47699 in=0 rx=0 rx_bytes=0 tx=4 tx_bytes=16 closed=1 window_ms=10000")>=0);
    CHECK(find_record(from,"[net] udp recv=","no_port=1 ")>=0);
    unsigned lines=count_records(from,"[net] socket ");
    cu_host_clock_offset(160000);watch_pass();CHECK(count_records(from,"[net] socket ")==lines);
    CHECK(!file_close(&client,rx));drain();
    cu_host_clock_offset(0);cu_host_record=NULL;
    puts("PASS fx-dplaylan [net] socket traffic records per socket and window, closed socket flushed, [net] udp no_port");
}
static void f624_tcp_tests(void)
{
    cu_host_record=record_line;
    unsigned from=records_now();
    struct ciuki_sockaddr_in a={.family=AF_INET,.address=PP_HTONL(0xc633640a),.port=PP_HTONS(443)};
    int fd=net_socket_create(&client,AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);CHECK(fd>=0);
    CHECK(net_socket_connect(&client,fd,&a,NULL)==-EINPROGRESS);
    CHECK(tcpip_callback_wait(expire_syn,NULL)==ERR_OK);
    struct ciuki_pollfd p={fd,POLLOUT,0};CHECK(net_poll(&client,&p,1,1000,NULL)==1 && (p.revents&POLLERR));
    int error=0;unsigned bytes=4;
    CHECK(!net_socket_option(&client,fd,0,SOL_SOCKET,SO_ERROR,&error,&bytes,NULL) && error==ETIMEDOUT);
    CHECK(!file_close(&client,fd));drain();
    a.port=PP_HTONS(80);fd=net_socket_create(&client,AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);CHECK(fd>=0);
    CHECK(net_socket_connect(&client,fd,&a,NULL)==-EINPROGRESS);
    CHECK(tcpip_callback_wait(refuse_syn,NULL)==ERR_OK);
    p=(struct ciuki_pollfd){fd,POLLOUT,0};CHECK(net_poll(&client,&p,1,1000,NULL)==1 && (p.revents&POLLERR));
    CHECK(!net_socket_option(&client,fd,0,SOL_SOCKET,SO_ERROR,&error,&bytes,NULL) && error==ECONNREFUSED);
    CHECK(!file_close(&client,fd));drain();
    cu_host_clock_offset(60000);watch_pass();
    CHECK(find_record(from,"[net] tcp connect ","window_ms=10000")>=0);
    CHECK(find_record(from,"[net] tcp timeout ","port=443")>=0);
    CHECK(find_record(from,"[net] tcp reset ","port=80")>=0);
    unsigned records_after=count_records(from,"[net] tcp ");
    watch_pass();CHECK(count_records(from,"[net] tcp ")==records_after);
    cu_host_clock_offset(0);
    cu_host_record=NULL;
    puts("PASS f6-24 SYN retry exhaustion -> ETIMEDOUT, RST -> ECONNREFUSED; bounded TCP summaries");
    f624_traffic_records();
}
