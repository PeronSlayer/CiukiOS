/* fx-war2b: identical palette bytes through scalar CPU and counted paths.
 * No game payload, guest image, timing approximation or alternate kernel.
 * SPDX-License-Identifier: GPL-2.0-only */
struct war2b_reference { struct dosvm *v; cvga_state *palette; unsigned ports; };
static int war2b_read(void *arg,uint32_t address,uint8_t *value)
{ return dosvm_read(((struct war2b_reference *)arg)->v,address,value,1); }
static uint32_t war2b_base(void *arg,uint16_t sel)
{
    struct dpmi_seg s; CHECK(dpmi_seg(((struct war2b_reference *)arg)->v,sel,&s)); return s.base;
}
static int war2b_validate(void *arg,uint16_t sel,uint32_t off,unsigned size,int write)
{
    uint32_t linear;
    return dpmi_ptr(((struct war2b_reference *)arg)->v,sel,off,size,write!=0,&linear) ? 0 : -EFAULT;
}
static int war2b_port(void *arg,uint16_t port,unsigned size,int write,uint32_t *value)
{
    struct war2b_reference *r=arg;
    CHECK(port==0x3C9 && size==1 && write);
    cvga_write_port(r->palette,port,(uint8_t)*value); r->ports++; return 0;
}
static void war2b_cpu_equal(const cvx_cpu *a,const cvx_cpu *b)
{
    CHECK(!memcmp(a->gpr,b->gpr,sizeof(a->gpr)) && a->eip==b->eip && a->eflags==b->eflags);
    CHECK(!memcmp(a->sreg,b->sreg,sizeof(a->sreg)) && a->code32==b->code32 && a->lock_sp==b->lock_sp);
}
static void war2b_palette_equal(const cvga_state *a,const cvga_state *b)
{
    CHECK(!memcmp(a->dac,b->dac,sizeof(a->dac)) && !memcmp(a->dac_pending,b->dac_pending,3));
    CHECK(a->dac_index==b->dac_index && a->dac_component==b->dac_component &&
          a->dac_write_index==b->dac_write_index && a->dac_read_mode==b->dac_read_mode);
}
static void war2b_component_reference(void)
{
    static cvga_state expected;
    const unsigned regs[]={CVX_EBX,CVX_ESI,CVX_EDI};
    unsigned cases=0;
    for (unsigned ri=0;ri<3;ri++) for (unsigned carry=0;carry<2;carry++)
    for (unsigned segmented=0;segmented<2;segmented++) for (unsigned phase=0;phase<3;phase++) {
        unsigned reg=regs[ri]; struct dosvm *v=fx27_vm(true);
        uint32_t csbase=segmented ? 0x1000 : 0, dsbase=segmented ? 0x10000 : 0;
        client_desc(v,902,csbase,UINT32_MAX,0xFA,0x40);
        client_desc(v,903,dsbase,UINT32_MAX,0xF2,0x40);
        cur.tf.cs=DPMI_SEL(902); cur.tf.ds=DPMI_SEL(903);
        const uint8_t code[]={0xEB,0,0x8A,(uint8_t)reg,(uint8_t)(0x40+reg),0xEE,0x49,0x75,0xF7,0x90};
        uint8_t bytes[257]; for (unsigned i=0;i<sizeof(bytes);i++) bytes[i]=(uint8_t)((i*17+3)&63);
        CHECK(!dosvm_write(v,0x32000,code,sizeof(code)) && !dosvm_write(v,0x50F80,bytes,sizeof(bytes)));
        port_out(v,0x3C8,1,255);
        for (unsigned i=0;i<phase;i++) port_out(v,0x3C9,1,11+i);
        expected=v->vga;
        cvx_cpu c={.code32=1,.lock_sp=1,.eip=0x32006-csbase,.eflags=0xED6u|carry,
            .base_valid=(1u<<CVX_CS)|(1u<<CVX_DS)};
        c.sreg[CVX_CS]=(uint16_t)cur.tf.cs; c.sreg[CVX_DS]=(uint16_t)cur.tf.ds;
        c.seg_base[CVX_CS]=csbase; c.seg_base[CVX_DS]=dsbase;
        for (unsigned i=0;i<8;i++) c.gpr[i]=0x12340000+i*0x111;
        c.gpr[CVX_EAX]=0xABCDEF00; c.gpr[CVX_ECX]=sizeof(bytes)+1;
        c.gpr[CVX_EDX]=0x123403C9; c.gpr[reg]=0x50F80-dsbase;
        cvx_cpu reference=c;
        struct war2b_reference oracle={v,&expected,0};
        cvx_bus scalar={.read=war2b_read,.fetch=war2b_read,.segment_base=war2b_base,
            .validate=war2b_validate,.port=war2b_port,.context=&oracle};
        struct dac_bus ctx={.cache={.v=v}};
        cvx_bus bus={.read=dac_read,.fetch=dac_fetch,.validate=dac_validate,.segment_base=dac_base,
            .port=dac_port,.context=&ctx};
        for (unsigned i=0;i<sizeof(bytes);i++) {
            cvx_result result;
            for (unsigned insn=0;insn<6;insn++) CHECK(cvx_execute(&reference,&scalar,1,&result)==CVX_DONE);
            CHECK(oracle.ports==i+1);
            CHECK(dac_counted_run(v,&cur,&c,&ctx,&bus,1,g_ticks)==1);
            war2b_cpu_equal(&c,&reference); war2b_palette_equal(&v->vga,&expected);
        }
        /* The final DEC/JNZ must still execute on the CPU, leaving zero
         * count and DEC flags, not the last pointer INC's flags. */
        cvx_result result;
        for (unsigned insn=0;insn<2;insn++) {
            CHECK(cvx_execute(&c,&scalar,1,&result)==CVX_DONE);
            CHECK(cvx_execute(&reference,&scalar,1,&result)==CVX_DONE);
        }
        CHECK(!c.gpr[CVX_ECX] && c.eip==0x32009-csbase && (c.eflags&0x40));
        war2b_cpu_equal(&c,&reference);
        destroy(v,true); empty(); cases++;
    }
    printf("PASS fx-war2b: %u scalar CPU comparisons at every DAC component, all source registers/carry states, segmented bases, source page crossing, partial RGB/index wrap and final DEC/JNZ\n",cases);
}
static void war2b_transport_reference(void)
{
    bool available=fs_vbe_available; unsigned bits=fs_dac_bits;
    static cvga_state expected;
    struct trap_frame reference={0};
    const unsigned regs[]={CVX_EBX,CVX_ESI,CVX_EDI},counts[]={1,2,769};
    unsigned cases=0;
    for (unsigned mode=0;mode<3;mode++) for (unsigned ri=0;ri<3;ri++)
    for (unsigned sample=0;sample<3;sample++) for (unsigned carry=0;carry<2;carry++)
    for (unsigned fast=0;fast<2;fast++) {
        window_fixtures(); fs_vbe_available=true; fs_dac_bits=mode==1 ? 6 : 8;
        unsigned reg=regs[ri],count=counts[sample];
        struct dosvm *v=mode ? dosvga_native_vm(true) : fx27_vm(true);
        if (mode) { dosvga_bus_reset(fs_dac_bits); (void)linear_palette(v,true); }
        if (!mode) {
            struct v86_frame f=vf(0x4F02,0x101,0,0);
            CHECK(!dosvm_vga_bios(v,&f) && (uint16_t)f.tf.eax==0x4F);
        }
        const uint8_t code[]={0xEB,0,0x8A,(uint8_t)reg,(uint8_t)(0x40+reg),0xEE,0x49,0x75,0xF7,0x90};
        uint8_t data[769]; for (unsigned i=0;i<sizeof(data);i++) data[i]=(uint8_t)((i*7+19)&63);
        CHECK(!dosvm_write(v,0x32000,code,sizeof(code)) && !dosvm_write(v,0x50F80,data,sizeof(data)));
        cur.tf.eip=0x32000; cur.tf.edx=0xABCD03C9; cur.tf.ecx=count; cur.tf.eax=0xCAFEBA07;
        cur.tf.ebx=0x12340003; cur.tf.esi=0x12340006; cur.tf.edi=0x12340007;
        *(reg==CVX_EBX ? &cur.tf.ebx : reg==CVX_ESI ? &cur.tf.esi : &cur.tf.edi)=0x50F80;
        cur.tf.eflags=0xED6u|carry;
        port_out(v,0x3C8,1,255);
        for (unsigned i=0;i<sample;i++) port_out(v,0x3C9,1,23+i);
        fx27_run(v,0x32009,100000,!fast); /* identical code, scalar traps vs actual burst */
        CHECK(!cur.tf.ecx && (cur.tf.eflags&0x40));
        CHECK(v->perf.dac_counted==(fast ? count-1 : 0));
        if (!fast) { expected=v->vga; reference=cur.tf; }
        else { war2b_palette_equal(&v->vga,&expected); CHECK(!memcmp(&reference,&cur.tf,sizeof(reference))); cases++; }
        if (mode) {
            dosvga_bus_palette(&v->vga,true);
            CHECK(!dosvm_fullscreen_leave(dosvm_key(v),false));
        }
        destroy(v,true); empty(); fs_expected_owner=0; fs_port_in=0; fs_port_out=0;
    }
    window_fixtures();
    fs_vbe_available=available; fs_dac_bits=bits;
    printf("PASS fx-war2b: %u identical-code scalar/burst palette comparisons through windowed VBE and six/eight-bit fullscreen transports, 1/2/769 components and all RGB phases\n",cases);
}
static void test_war2b(void)
{
    war2b_component_reference(); war2b_transport_reference();
    test_war2lag("all"); test_doswin3(); test_acc19_vga();
}
