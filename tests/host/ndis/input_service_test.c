/* Actual native INS/port adapters, fake I/O observations only. GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include "src/kernel/ndis/native.h"
#include <ciuki/kernel.h>
static unsigned io_calls,last_port,last_width,port_calls;
static bool generation=true;
static uint32_t rejected_port(void *ctx,uint32_t port,unsigned width,bool write,uint32_t value,bool *ok)
{ (void)ctx;(void)port;(void)width;(void)write;(void)value;port_calls++;*ok=false;return UINT32_MAX; }
static bool owned(void *ctx,uint32_t g) { (void)ctx;return generation && g==7; }
static uint32_t read_port(unsigned port,unsigned width)
{ io_calls++;last_port=port;last_width=width;return 0xfedcba98; }
static void write_port(unsigned port,unsigned value,unsigned width)
{ (void)value;io_calls++;last_port=port;last_width=width; }
#define inb(p) read_port(p,1)
#define cpu_inw(p) read_port(p,2)
#define inl(p) read_port(p,4)
#define outb(p,v) write_port(p,v,1)
#define cpu_outw(p,v) write_port(p,v,2)
#define outl(p,v) write_port(p,v,4)
#include "input_service.inc"
static struct ndis_native native;
static struct ntimage image;
int main(void)
{
    native.host=(struct ndis_user_host){.image=&image,.native=&native,.generation=7,
        .state=NDIS_HOST_LIVE,.ops={.owned=owned},.ports={{0x320,0x330}},.port_count=1};
    native.services=(struct ndis_nt_services){.context=&native,.port=nt_port};
    struct task task={.ndis_user_host=&native.host};unsigned checks=0;
    for(unsigned width=1;width<=4;width++) for(unsigned port=0;port<65536;port++) {
        uint32_t value=0x12345678;io_calls=0;
        bool expected=(width==1 || width==2 || width==4) && port>=0x320 && port+width<=0x330;
        assert(flag_input(&task,(uint16_t)port,width,&value)==expected);
        assert(io_calls==(unsigned)expected);
        if(expected) assert(value==0xfedcba98 && last_port==port && last_width==width);
        else assert(value==0x12345678);
        checks++;
    }
    for(unsigned test=0;test<10;test++) {
        uint32_t value=0x12345678;io_calls=0;
        if(test==0) task.ndis_user_host=NULL;
        if(test==1) native.host.native=NULL;
        if(test==2) generation=false;
        if(test==3) image.quarantined=true;
        if(test==4) native.host.state=NDIS_HOST_QUARANTINED;
        if(test==5) native.services.port=NULL;
        if(test==6) native.host.generation=8;
        if(test==7) native.host.port_count=0;
        if(test==8) { struct ndis_user_host other=native.host;task.ndis_user_host=&other;
            assert(!flag_input(&task,0x320,1,&value) && !io_calls && value==0x12345678);task.ndis_user_host=&native.host; }
        else assert(!flag_input(&task,0x320,1,test==9?NULL:&value) && !io_calls && value==0x12345678);
        task.ndis_user_host=&native.host;native.host.native=&native;generation=true;
        image.quarantined=false;native.host.state=NDIS_HOST_LIVE;native.services.port=nt_port;
        native.host.generation=7;native.host.port_count=1;checks++;
    }
    const unsigned widths[]={0,3,5,65536,UINT32_MAX};
    for(unsigned i=0;i<sizeof(widths)/sizeof(*widths);i++) {
        bool ok=true;io_calls=0;
        assert(!nt_port(&native,0x320,widths[i],false,0,&ok) && !ok && !io_calls);checks++;
    }
    /* Direct service callers also cannot use a truncated/overflowed address. */
    for(unsigned address=65535;address<65538;address++) {
        bool ok=true;io_calls=0;
        assert(!nt_port(&native,address,4,false,0,&ok) && !ok && !io_calls);checks++;
    }
    /* Failed native port service must leave the caller's output unchanged. */
    native.services.port=rejected_port;
    uint32_t value=0x12345678;io_calls=0;
    assert(!flag_input(&task,0x320,4,&value) && port_calls==1 && !io_calls && value==0x12345678);checks++;
    printf("PASS %u production INS/port checks: every port/width, live ownership, range ends, stale hosts and unchanged failure output; no actual I/O\n",checks);
    return 0;
}
