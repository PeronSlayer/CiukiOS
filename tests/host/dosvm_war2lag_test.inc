/* Production counted DAC loader against native INC flags, including
 * signed register wrap and the general-decoder work per palette. No guest
 * binary, hardware timing model or image fixture. SPDX-License-Identifier: GPL-2.0-only */
static uint32_t war2lag_inc_flags(uint32_t value, bool carry)
{
    unsigned long flags;
    if (carry) __asm__ volatile("stc; incl %0; pushf; pop %1" : "+r"(value), "=&r"(flags) :: "cc");
    else __asm__ volatile("clc; incl %0; pushf; pop %1" : "+r"(value), "=&r"(flags) :: "cc");
    return (uint32_t)flags & 0x8D5u;
}
static void war2lag_palette(unsigned reg, uint32_t source, unsigned components, bool carry)
{
    struct dosvm *v=fx27_vm(true);
    uint8_t code[]={0xEB,0,0x8A,(uint8_t)reg,(uint8_t)(0x40+reg),0xEE,0x49,0x75,0xF7,0x90};
    CHECK(!dosvm_write(v,0x30000,code,sizeof(code)));
    uint8_t bytes[768];
    CHECK(components<=sizeof(bytes));
    for (unsigned i=0;i<components;i++) bytes[i]=(uint8_t)((i*7+11)&63u);
    /* High aliases exercise INC's signed wrap on real resident
     * backing, without allocating gigabytes or weakening segment checks. */
    unsigned offset=source&0xFFFu;
    CHECK(offset+components<=PAGE_SIZE);
    CHECK(!dosvm_write(v,0x40000+offset,bytes,components));
    if ((source&~0xFFFu)!=0x40000)
        CHECK(!as_map(&v->as,source&~0xFFFu,v->frames[0x40],PTE_U|PTE_W));
    uint32_t *pointer=reg==CVX_EBX ? &cur.tf.ebx : reg==CVX_ESI ? &cur.tf.esi : &cur.tf.edi;
    *pointer=source;
    cur.tf.eip=0x30006; cur.tf.edx=0x3C9; cur.tf.ecx=components+1;
    cur.tf.eax=0xA5A50007;
    cur.tf.eflags=V86_IF|2|0x8D4u|(carry ? 1u : 0u)|0x400u;
    uint32_t original=cur.tf.eflags, high=cur.tf.eax&~255u;
    port_out(v,0x3C8,1,0);
    unsigned before=vga_decoder_calls;
    CHECK(!dosvm_vga_dac_burst(v,&cur));
    unsigned calls=vga_decoder_calls-before;
    CHECK(*pointer==source+components && cur.tf.ecx==1 && cur.tf.eip==0x30006);
    CHECK(cur.tf.eax==(high|bytes[components-1]));
    uint32_t expected=war2lag_inc_flags(source+components-1,carry);
    CHECK((cur.tf.eflags&0x8D5u)==expected);
    CHECK((cur.tf.eflags&~0x8D5u)==(original&~0x8D5u));
    for (unsigned i=0;i<components/3;i++) CHECK(!memcmp(v->vga.dac[i],bytes+3*i,3));
    CHECK(v->perf.dac_counted==components && v->perf.dac_batched>=components);
    /* The unrecognized suffix is still checked by the ordinary decoder;
     * a palette must not re-enter it once per recognized component. */
    printf("fx-war2lag palette reg=%u source=%08x components=%u carry=%u decoder_calls=%u limit=8\n",
           reg,source,components,carry,calls);
    fflush(stdout);
    CHECK(calls<=8);
    if ((source&~0xFFFu)!=0x40000) {
        /* This test alias has no second frame owner. Remove only its
         * mapping before production teardown frees the original frame. */
        *window_pte(v,source)=0; v->as.pages--; g_user_mappings--;
        if (ledger_mapping) ledger_mapping(-1,0);
    }
    destroy(v,true); empty();
}
static void war2lag_records(void)
{
    struct dosvm *v=fx27_vm(true);
    struct dosvm_key key=v->info.key;
    v->info.key.id=v->info.key.generation=UINT32_MAX;
    for (unsigned i=0;i<DOSVM_IF_PATHS;i++) v->perf.if_enable[i]=UINT32_MAX;
    v->perf.if_samples_ms=v->perf.if_clear_ms=v->perf.if_outside_ms=UINT64_MAX;
    v->perf.isr_max_depth=v->perf.isr_retired=v->perf.isr_expired=UINT32_MAX;
    for (unsigned i=0;i<8;i++) v->perf.isr[i].count=v->perf.isr[i].max_us=UINT32_MAX;
    if_row_count=0;
    perf_if_live(v,UINT32_MAX);
    CHECK(if_row_count==3);
    CHECK(strstr(if_rows[0],"samples_ms=18446744073709551615 clear_ms=18446744073709551615 outside_ms=18446744073709551615 isr_depth=4294967295"));
    CHECK(strstr(if_rows[1],"enable=4294967295,4294967295,4294967295,4294967295,4294967295,4294967295 isr_retired=4294967295"));
    CHECK(strstr(if_rows[2],"isr_expired=4294967295 isr0=4294967295/4294967295 isr5=4294967295/4294967295 isr7=4294967295/4294967295"));
    for (unsigned i=0;i<3;i++) CHECK(strlen(if_rows[i])<=240);
    v->info.key=key;
    memset(v->perf.if_enable,0,sizeof(v->perf.if_enable));
    v->perf.if_samples_ms=v->perf.if_clear_ms=v->perf.if_outside_ms=0;
    v->perf.isr_max_depth=v->perf.isr_retired=v->perf.isr_expired=0;
    memset(v->perf.isr,0,sizeof(v->perf.isr));
    destroy(v,true); empty();
    puts("fx-war2lag IF evidence: every counter survives at maximum width, three wire records <=240 bytes PASS");
}
static void test_war2lag(const char *only)
{
    if (strcmp(only,"records")) {
        const unsigned regs[]={CVX_EBX,CVX_ESI,CVX_EDI};
        const uint32_t edges[]={0x4000Fu,0x400FFu,0x7FFFFFFFu};
        for (unsigned r=0;r<3;r++) for (unsigned cf=0;cf<2;cf++) {
            war2lag_palette(regs[r],0x40000,768,cf!=0);
            for (unsigned i=0;i<ARRAY_SIZE(edges);i++) war2lag_palette(regs[r],edges[i],1,cf!=0);
        }
    }
    if (strcmp(only,"palette")) war2lag_records();
}
