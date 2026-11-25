/* Shared services regressions. SPDX-License-Identifier: GPL-2.0-only */
static unsigned work_calls;
static unsigned timer_calls;
static void service_timer(struct timer_list *timer)
{(void)timer;timer_calls++;}
static void service_work(struct work_struct *w)
{work_calls++;T(nlc_linux_work_schedule(w));}
static void services_round2_tests(void)
{
    init();dma_addr_t a,b,d;
    void *first=dma_alloc_coherent(&context.pci.dev,256,&a,0);
    void *middle=dma_alloc_coherent(&context.pci.dev,512,&b,0);
    void *last=dma_alloc_coherent(&context.pci.dev,256,&d,0);
    T(first && middle && last && a+256<=b && b+512<=d);
    for(unsigned i=0;i<64;i++) {
        dma_free_coherent(&context.pci.dev,512,middle,b);
        dma_addr_t bus=0;middle=dma_alloc_coherent(&context.pci.dev,512,&bus,0);T(middle && bus==b);
    }
    dma_free_coherent(&context.pci.dev,256,last,d);
    dma_free_coherent(&context.pci.dev,512,middle,b);
    dma_free_coherent(&context.pci.dev,256,first,a);
    struct work_struct *w=nlc_linux_alloc(sizeof(*w),true);T(w);
    INIT_WORK(w,service_work);T(schedule_work(w));T(!schedule_work(w));
    T(nlc_dispatch(&context.core,model.now,16)==1 && work_calls==1);
    T(cancel_work_sync(w));T(!nlc_dispatch(&context.core,model.now,16));
    T(schedule_work(w));T(nlc_dispatch(&context.core,model.now,16)==1 && work_calls==2);
    T(cancel_work_sync(w));nlc_linux_free(w);
    /* The private-record cap includes allocator rounding, not just payload.
     * Seventeen 2041-byte page allocations would otherwise exceed 64 KiB. */
    void *records[16];
    for(unsigned i=0;i<16;i++) {records[i]=nlc_linux_alloc(KHEAP_MAX_REQUEST+1,true);T(records[i]);}
    T(!nlc_linux_alloc(KHEAP_MAX_REQUEST+1,true));
    for(unsigned i=0;i<16;i++)nlc_linux_free(records[i]);
    /* Preserve i686 jiffies semantics on a 64-bit host and schedule into
     * the native owner's next epoch rather than firing before wrap. */
    struct timer_list timer={0};timer_setup(&timer,service_timer,0);
    model.now=(1ull<<32)-5;
    T(time_before(0xfffffff0u,0x10u));T(time_after(0x10u,0xfffffff0u));
    T(time_after_eq(0x10u,0x10u));
    mod_timer(&timer,(u32)(jiffies+10));
    T(timer.cb.deadline==model.now+10);
    T(!nlc_dispatch(&context.core,model.now+5,16));
    T(nlc_dispatch(&context.core,model.now+10,16)==1 && timer_calls==1);
    T(!nlc_callback_remove(&timer.cb));
    for(unsigned i=0;i<NLC_CALLBACKS;i++)T(!context.core.callbacks[i]);
    /* Narrow MMIO accesses keep byte/word transactions, never a widened RMW
     * that could acknowledge adjacent W1C/status fields. */
    device.mmio=model.registers;model.registers[7]=0xa5;
    nlc_linux_write(0x55,model.registers+6,1);T(model.registers[6]==0x55 && model.registers[7]==0xa5);
    nlc_linux_write(0x1234,model.registers+4,2);T(get(model.registers+4,2)==0x1234);
    T(nlc_linux_read(model.registers+7,1)==0xa5 && nlc_linux_read(model.registers+4,2)==0x1234);
    T(!context.core.fault);nlc_linux_release(&context);T(!allocations);nlc_linux_leave(&context);
}
