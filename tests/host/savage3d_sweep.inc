/* Failed-minimum sweep: independent engine decoding, not mocked successes.
 * SPDX-License-Identifier: GPL-2.0-only */
static int sweep_checkpoint3d(void *ctx)
{
    (void)ctx;
    CHECK(!locks && !drawing && !accel_inflight);
    if (sweep_case3d==4 && gpu3d.evidence.sweep_count==4) return -ETIMEDOUT;
    return 0;
}
static void sweep_verify3d(int original)
{
    CHECK(original==-EIO && gpu3d.refused && gpu3d.contained && !gpu3d.qualified);
    struct savage3d_evidence before=gpu3d.evidence;
    unsigned phase=gpu3d.failed_phase,expected=gpu3d.expected,actual=gpu3d.actual;
    /* Restore a real inherited partial mask, not only the all-ones value
     * each trial itself programs. */
    m.reg[0x8128/4]=0x13579bdf;
    uint32_t saved_mask=m.reg[0x8128/4],saved_power=m.reg[0x48c24/4],saved_tile=m.reg[0x48c40/4];
    uint32_t saved_bitmap[4]; memcpy(saved_bitmap,m.reg+0x8170/4,sizeof(saved_bitmap));
    unsigned writes=writes3d;
    gpu3d.probe_checkpoint=sweep_checkpoint3d;
    /* Every case uses the same failed minimum. Variant 1 retains a broken
     * texture path; variants 2/3 model a different post-minimum fault. */
    if (sweep_case3d!=1) black_texture3d=false;
    int e=savage3d_color_sweep(&gpu3d);
    black_texture3d=true; /* backend3d's original-minimum assertions */
    const struct savage3d_evidence *v=&gpu3d.evidence;
    CHECK(v->sweep_started && writes3d>writes && !gpu3d.qualified && !test_engine.render3d_qualified);
    CHECK(!memcmp(v->results,before.results,sizeof(v->results)) &&
        !memcmp(v->samples,before.samples,sizeof(v->samples)) &&
        !memcmp(v->minimum_state,before.minimum_state,sizeof(v->minimum_state)) &&
        !memcmp(v->minimum_draw,before.minimum_draw,sizeof(v->minimum_draw)) &&
        !memcmp(v->diagnostic,before.diagnostic,sizeof(v->diagnostic)));
    CHECK(!locks && !drawing && !accel_inflight);
    if (sweep_case3d==5) {
        CHECK(e==-EIO && gpu3d.lost && !gpu3d.contained && gpu3d.guard_offset==gpu3d.heap.first &&
            test_engine.quarantined && !test_engine.active && v->sweep_count==1);
        /* This fixture subsequently checks the original failure's lifecycle;
         * the next backend3d invocation constructs a fresh engine. */
        return;
    }
    CHECK(gpu3d.refused && gpu3d.contained && !gpu3d.lost && !gpu3d.dirty && test_engine.active &&
        !test_engine.quarantined && test_engine.cpu_safe && !test_engine.event_pending);
    CHECK(gpu3d.expected==expected && gpu3d.actual==actual && gpu3d.failed_phase==phase);
    CHECK(m.reg[0x8128/4]==saved_mask && m.reg[0x48c24/4]==saved_power && m.reg[0x48c40/4]==saved_tile &&
        !memcmp(saved_bitmap,m.reg+0x8170/4,sizeof(saved_bitmap)));
    if (sweep_case3d==4) {
        CHECK(e==-ETIMEDOUT && v->sweep_count==4 && v->sweep[3].error==-ETIMEDOUT &&
            v->sweep[3].restored && v->sweep_error==-ETIMEDOUT);
    } else {
        CHECK(!e && !v->sweep_error && v->sweep_count==16);
        for (unsigned i=0;i<16;i++) {
            const struct savage3d_sweep_result *s=&v->sweep[i];
            CHECK(s->restored && !s->error && s->base_qword==0x100200 && s->base_2k==0x100200);
            CHECK((s->bitmap&0xff000000u)==(i==1 ? 0x10000000u : 0x11000000u));
            CHECK(!(s->state[12]&0x7fc00080u) && !(s->state[14]&0x80000000u));
        }
        if (sweep_case3d==1) {
            CHECK(v->sweep_winner==4 && !strcmp(v->sweep[3].name,"vertex32") && v->sweep_matches>0);
            CHECK(!v->sweep[0].match && !v->sweep[1].match && !v->sweep[2].match);
            CHECK(v->sweep[3].match && v->sweep[4].match && v->sweep[5].match &&
                v->sweep[6].match && v->sweep[7].match && v->sweep[8].match &&
                v->sweep[9].match && v->sweep[10].match && v->sweep[11].match && v->sweep[12].match);
            const struct savage3d_sweep_result *cpu=&v->sweep[13];
            CHECK(cpu->match && cpu->before.tiled[0]==0xff406080 && cpu->before.tiled[2]==0x102030 &&
                cpu->after.copy[0]==0xff406080 && (cpu->state[0]&0x77)==0x11);
            CHECK(v->sweep[14].control && v->sweep[15].control && v->sweep[15].match);
        } else if (sweep_case3d==2) {
            CHECK(v->sweep_winner==8 && !strcmp(v->sweep[7].name,"dp_off") && v->sweep_matches==1);
        } else if (sweep_case3d==3) {
            CHECK(!v->sweep_winner && !v->sweep_matches);
            CHECK(v->sweep[0].before.tiled[0]==0xff4080c0 && !v->sweep[0].after.tiled[0] &&
                (v->sweep[0].failures&2));
        }
    }
    writes=writes3d;
    CHECK(savage3d_color_sweep(&gpu3d)==-ENODEV && writes3d==writes); /* once */
}
static void sweep_suite3d(void)
{
    /* A passing minimum must leave the sweep completely inert. */
    backend3d(0,false);
    CHECK(!gpu3d.evidence.sweep_started && !gpu3d.evidence.sweep_count);
    for (unsigned i=1;i<=5;i++) {
        sweep_case3d=i; black_texture3d=true;
        backend3d(0,false);
        printf("color sweep case=%u: candidate selection, raw pixels, reserved bits, guards, original refusal and exact restoration PASS\n",i);
    }
    sweep_case3d=0; black_texture3d=false;
}
