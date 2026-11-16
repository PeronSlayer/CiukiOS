/* Real WGL/Mesa replay, measured host CPU and explicit PIII bus model.
 * CPU nanoseconds below describe this host with the selected sanitizer;
 * they are never converted into a claimed T23 frame rate. */
static void q3_perf(void)
{
    GLuint image=q3_image(64,64,GL_RGB,0,0xff8090a0u);
    static const float projection[16]={1,0,0,0,0,1.3333f,0,0,0,0,-1.002f,-1,0,0,-8.008f,0};
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadMatrixf(projection);
    w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
    w32_glDisable(GL_SCISSOR_TEST);w32_glDisable(GL_CULL_FACE);w32_glDisable(GL_BLEND);
    w32_glEnable(GL_DEPTH_TEST);w32_glDepthMask(GL_TRUE);
    q3_select(1);w32_glDisable(GL_TEXTURE_2D);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    q3_select(0);w32_glEnable(GL_TEXTURE_2D);w32_glBindTexture(GL_TEXTURE_2D,image);
    w32_glTexEnvf(GL_TEXTURE_ENV,GL_TEXTURE_ENV_MODE,GL_MODULATE);
    w32_glVertexPointer(3,GL_FLOAT,16,q3_xyz);w32_glEnableClientState(GL_VERTEX_ARRAY);
    w32_glColorPointer(4,GL_UNSIGNED_BYTE,0,q3_colors);w32_glEnableClientState(GL_COLOR_ARRAY);
    w32_glTexCoordPointer(2,GL_FLOAT,0,q3_st0);w32_glEnableClientState(GL_TEXTURE_COORD_ARRAY);
    uint64_t cpu=0,kernel=0,draw_cpu=0,words=0,jobs=0,events=0,waits=0;
    unsigned frame_words[8],frame_jobs[8];
    unsigned uploads=0,triangles=0;
    struct cm_cost initial;cm_get_cost(gl_mesa_context(gl_current()),&initial);
    for (unsigned frame=0;frame<9;frame++) {
        mesa_clock_ms=100+frame*400;
        uint64_t start=cpu_ns(),control_before=control_cpu_ns;
        unsigned w=model.gpu.words,j=model.gpu.submits,e=model.events,wait=model.waits,t=model.gpu.triangles;
        w32_glClear(GL_DEPTH_BUFFER_BIT);
        uint64_t draw_start=cpu_ns(),draw_control=control_cpu_ns;
        for (unsigned surface=0;surface<1000;surface++) (void)q3_surface(-40,16,1);
        uint64_t draw_elapsed=cpu_ns()-draw_start-(control_cpu_ns-draw_control);
        assert(w32_gl_swap(model.dc));
        uint64_t elapsed=cpu_ns()-start;
        assert(model.gpu.triangles-t==2000);
        if (!frame) uploads=model.uploaded;
        else {
            frame_words[frame-1]=model.gpu.words-w;frame_jobs[frame-1]=model.gpu.submits-j;
            assert(model.uploaded==uploads); /* resident-texture steady frames */
            cpu+=elapsed;kernel+=control_cpu_ns-control_before;draw_cpu+=draw_elapsed;
            words+=model.gpu.words-w;jobs+=model.gpu.submits-j;events+=model.events-e;waits+=model.waits-wait;
            triangles+=model.gpu.triangles-t;
        }
    }
    assert(mesa_second_records==2); /* one bounded aggregate every 1200 ms */
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    assert(!cost.error && !cost.fallback_mask && cost.software_spans==initial.software_spans && !model.reads);
    printf("Q3PERF_REPLAY frames=8 triangles=%u words=%llu submissions=%llu events=%llu waits=%llu host_cpu_ns=%llu host_dri_wgl_ns=%llu host_draw_pipeline_ns=%llu host_verifier_decoder_ns=%llu cpu_readback_bytes=0 software_spans=0\n",
        triangles,(unsigned long long)words,(unsigned long long)jobs,(unsigned long long)events,(unsigned long long)waits,
        (unsigned long long)cpu,(unsigned long long)(cpu-kernel),(unsigned long long)draw_cpu,(unsigned long long)kernel);
    /* Compare the fx-q3perf baseline (13 overhead words/two waits per job)
     * with retained posting (two fence words/job, one mask+restore per frame).
     * Assume <=20 ms feeding per job (one stream window), 1 GHz PIII,
     * 32 FIFO words, 250 cycles/status read, 100 MiB/s VRAM guard reads.
     * UC writes and outstanding GPU latency are sensitivities, not hardware
     * measurements. The conservative residual model charges one full draw
     * latency at the frame boundary plus the restore fence; FIFO stalls,
     * PIII TNL/game CPU and scheduling remain unmodeled. */
    double w=(double)words/8,j=(double)jobs/8;
    for (unsigned cycles=120;cycles<=3000;cycles=cycles==120 ? 1200 : cycles==1200 ? 3000 : 3001) {
        double old_words=w+13*j,new_words=w+2*j+11;
        for (unsigned fence_us=5;fence_us<=250;fence_us=fence_us==5 ? 250 : 251) {
            double old_us=old_words*cycles/1000+(old_words/32+4*j)*.25+2*j*fence_us;
            double new_us=new_words*cycles/1000+(new_words/32+2*j+2)*.25+2*fence_us;
            double guards_us=(8192+8*16*4)/(100.*1024*1024)*1000000;
            assert(new_us<old_us);
            printf("Q3ASYNC_FRAME_MODEL words_per_frame=%.0f jobs_per_frame=%.3f uc_cycles=%u residual_gpu_us=%u before_frame_us=%.3f after_frame_us=%.3f guard_us=%.3f before_cpu_waits=%.3f after_cpu_waits=2 dma_admitted=0 game_tnl_scheduler_us=unmodeled\n",
                w,j,cycles,fence_us,old_us+guards_us,new_us+guards_us,guards_us,2*j);
        }
        /* Full synthetic frame timeline using the observed job count of
         * each frame. Uniform payload/job, 10 ms game+TNL before posting,
         * 5 us restore latency, and explicit GPU work/job sensitivities.
         * CPU and GPU clocks overlap only in the asynchronous timeline.
         * Additional silicon FIFO back-pressure is not modeled. */
        for (unsigned gpu_us=5;gpu_us<=5000;gpu_us=gpu_us==5?250:gpu_us==250?5000:5001) {
            double before=0,after=0;
            for (unsigned frame=0;frame<8;frame++) {
                unsigned count=frame_jobs[frame];assert(count && count<64);
                double payload=(double)frame_words[frame]/count;
                double serial=0,posting=0,gpu=0;
                for (unsigned job=0;job<count;job++) {
                    double old_words=payload+13,new_words=payload+2+(job?0:2);
                    serial+=old_words*cycles/1000+(old_words/32+4)*.25+gpu_us+5;
                    posting+=new_words*cycles/1000+(new_words/32)*.25;
                    gpu=(gpu>posting?gpu:posting)+gpu_us;
                }
                double guards_us=83.0078125;
                before+=10000+serial+guards_us;
                after+=10000+(gpu>posting?gpu:posting)+9.*cycles/1000+5+guards_us;
            }
            assert(after<before);
            printf("Q3ASYNC_TIMELINE frames=8 uc_cycles=%u assumed_game_tnl_us=10000 assumed_gpu_job_us=%u assumed_restore_us=5 before_frame_us=%.3f after_frame_us=%.3f extra_fifo_stalls=unmodeled\n",
                cycles,gpu_us,before/8,after/8);
        }
    }
    w32_glDeleteTextures(1,&image);
    w32_glDisableClientState(GL_COLOR_ARRAY);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
}
