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
    unsigned uploads=0,triangles=0;
    struct cm_cost initial;cm_get_cost(gl_mesa_context(gl_current()),&initial);
    for (unsigned frame=0;frame<9;frame++) {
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
            assert(model.uploaded==uploads); /* resident-texture steady frames */
            cpu+=elapsed;kernel+=control_cpu_ns-control_before;draw_cpu+=draw_elapsed;
            words+=model.gpu.words-w;jobs+=model.gpu.submits-j;events+=model.events-e;waits+=model.waits-wait;
            triangles+=model.gpu.triangles-t;
        }
    }
    struct cm_cost cost;cm_get_cost(gl_mesa_context(gl_current()),&cost);
    assert(!cost.error && !cost.fallback_mask && cost.software_spans==initial.software_spans && !model.reads);
    printf("Q3PERF_REPLAY frames=8 triangles=%u words=%llu submissions=%llu events=%llu waits=%llu host_cpu_ns=%llu host_dri_wgl_ns=%llu host_draw_pipeline_ns=%llu host_verifier_decoder_ns=%llu cpu_readback_bytes=0 software_spans=0\n",
        triangles,(unsigned long long)words,(unsigned long long)jobs,(unsigned long long)events,(unsigned long long)waits,
        (unsigned long long)cpu,(unsigned long long)(cpu-kernel),(unsigned long long)draw_cpu,(unsigned long long)kernel);
    /* Same verified stream before/after; transport owner fixture independently
     * proves 17 -> 13 overhead words and 4 -> 2 completed events per job.
     * Assume <=20 ms feeding per job (one stream window), 1 GHz PIII,
     * 32 FIFO words, 250 cycles/status read, 100 MiB/s VRAM guard reads.
     * UC writes and fence latency are sensitivities, not measured hardware.
     * GPU raster time, TNL on the PIII and scheduling stay unmodeled. */
    double w=(double)words/8,j=(double)jobs/8;
    for (unsigned cycles=120;cycles<=3000;cycles=cycles==120 ? 1200 : cycles==1200 ? 3000 : 3001) {
        double old_words=w+17*j,new_words=w+13*j;
        for (unsigned fence_us=5;fence_us<=250;fence_us=fence_us==5 ? 250 : 251) {
            double old_us=old_words*cycles/1000+(old_words/32+8*j)*.25+4*j*fence_us;
            double new_us=new_words*cycles/1000+(new_words/32+4*j)*.25+2*j*fence_us;
            double guards_us=(8192+8*16*4)/(100.*1024*1024)*1000000;
            assert(new_us<old_us);
            printf("Q3PERF_PIII words_per_frame=%.0f jobs_per_frame=%.3f uc_cycles=%u fence_us=%u before_submit_us=%.3f after_submit_us=%.3f guard_us=%.3f before_fences=%.3f after_fences=%.3f dma_admitted=0\n",
                w,j,cycles,fence_us,old_us,new_us,guards_us,4*j,2*j);
        }
    }
    w32_glDeleteTextures(1,&image);
    w32_glDisableClientState(GL_COLOR_ARRAY);w32_glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    w32_glMatrixMode(GL_PROJECTION);w32_glLoadIdentity();w32_glMatrixMode(GL_MODELVIEW);w32_glLoadIdentity();
}
