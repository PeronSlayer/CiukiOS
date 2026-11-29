/* SPDX-License-Identifier: MIT
 * Actual matching Mesa GL and bounded Trident framebuffer fallbacks. Included
 * once in each complete Trident module test; never an i386/H1 executable. */
struct trident_cpu_model {
    unsigned begins;
    unsigned ends;
    unsigned held;
    unsigned replayed;
    int error;
    struct gpuhist_trident_capture *sink;
    uint32_t *framebuffer;
    unsigned pitch;
    unsigned offset;
    unsigned chip;
    unsigned vram_bytes;
};
static int trident_cpu_begin(void *opaque)
{
    struct trident_cpu_model *m = opaque;
    ++m->begins;
    assert(!m->held);
    if (m->error) return m->error;
    /* Owner model: pending copied triangles complete before CPU access. The
     * independent decoder/raster samples interiors, not silicon edge rules. */
    if (m->sink && m->sink->count) {
        /* The independent i1 chip model replays every record's register
         * writes (colour, Z, alpha, texture) into the fixture's VRAM. */
        struct i1m chip = {.vram = (unsigned char *)m->framebuffer, .vram_bytes = m->vram_bytes};
        for (unsigned i = 0; i < m->sink->count; ++i)
            i1m_write(&chip, m->sink->pairs[i].reg, m->sink->pairs[i].value);
        m->replayed += m->sink->count;
        assert(!chip.loading);
        m->sink->count = 0;
    }
    m->held = 1;
    return 0;
}
static void trident_cpu_end(void *opaque)
{
    struct trident_cpu_model *m = opaque;
    assert(m->held);
    m->held = 0; ++m->ends;
}
static void trident_sample(unsigned x, unsigned y, unsigned r, unsigned g, unsigned b,
                           unsigned tolerance)
{
    GLubyte rgba[4] = {0};
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    assert(glGetError() == GL_NO_ERROR);
    if (abs((int)rgba[0] - (int)r) > (int)tolerance ||
        abs((int)rgba[1] - (int)g) > (int)tolerance ||
        abs((int)rgba[2] - (int)b) > (int)tolerance) {
        fprintf(stderr, "Trident GL sample %u,%u: %u,%u,%u expected %u,%u,%u tol=%u\n",
                x, y, rgba[0], rgba[1], rgba[2], r, g, b, tolerance);
        assert(0);
    }
}
static void trident_fallback_triangle(void)
{
    glBegin(GL_TRIANGLES);
    glTexCoord2f(.25f, .25f); glVertex3f(-1, -1, -.5f);
    glTexCoord2f(.25f, .25f); glVertex3f(1, -1, -.5f);
    glTexCoord2f(.25f, .25f); glVertex3f(-1, 1, -.5f);
    glEnd();
}
static void trident_span_invoke(GLcontext *ctx, struct gl_renderbuffer *rb, unsigned op,
                                void *output)
{
    const GLubyte rgba[2][4] = {{127, 63, 31, 255}, {16, 32, 48, 64}};
    const GLubyte mask[2] = {1, 1};
    const GLint x[2] = {0, 1}, y[2] = {0, 1};
    switch (op) {
    case 0: rb->PutRow(ctx, rb, 2, 0, 0, rgba, mask); break;
    case 1: rb->PutRowRGB(ctx, rb, 2, 0, 0, rgba, mask); break;
    case 2: rb->PutMonoRow(ctx, rb, 2, 0, 0, rgba, mask); break;
    case 3: rb->PutValues(ctx, rb, 2, x, y, rgba, mask); break;
    case 4: rb->PutMonoValues(ctx, rb, 2, x, y, rgba, mask); break;
    case 5: rb->GetRow(ctx, rb, 2, 0, 0, output); break;
    case 6: rb->GetValues(ctx, rb, 2, x, y, output); break;
    }
}
static void trident_span_faults(tridentContextPtr t, struct trident_cpu_model *owner,
                                unsigned char *memory, unsigned bytes)
{
    GLcontext *ctx = t->glCtx;
    __DRIscreenPrivate *screen = t->driScreen;
    __DRIdrawablePrivate *draw = t->driDrawable;
    struct gl_framebuffer *fb = draw->driverPrivate;
    struct gl_renderbuffer *rb = fb->Attachment[BUFFER_BACK_LEFT].Renderbuffer;
    driRenderbuffer *drb = (void *)rb;
    unsigned char before[28672];
    assert(bytes == sizeof(before));
    /* Pixel-pitch units, independent back origin, Y inversion, clip holes,
     * zeroed obscured readback and the exact last byte of a mapped view. */
    __DRIdrawablePrivate saved_draw = *draw;
    driRenderbuffer saved_rb = *drb;
    int saved_bytes = screen->fbSize;
    drm_clip_rect_t region = {8, 8, 12, 12};
    draw->w = draw->h = 16; draw->backX = 4; draw->backY = 6;
    draw->pBackClipRects = &region;
    rb->Width = rb->Height = 16;
    screen->fbSize = drb->offset + ((6 + 16 - 1) * drb->pitch + 4 + 16) * drb->cpp + 4096;
    const GLubyte colour[4] = {255, 127, 31, 255};
    rb->PutMonoRow(ctx, rb, 16, 0, 10, colour, NULL);
    GLubyte readback[16][4]; memset(readback, 0xa5, sizeof(readback));
    rb->GetRow(ctx, rb, 16, 0, 10, readback);
    assert(glGetError() == GL_NO_ERROR);
    for (unsigned i = 0; i < 16; ++i) {
        if (i >= 4 && i < 8) {
            assert(readback[i][0] == 255 && readback[i][1] >= 125 &&
                   readback[i][1] <= 127 && readback[i][2] >= 24 && readback[i][2] <= 31);
        } else assert(!readback[i][0] && !readback[i][1] && !readback[i][2] && !readback[i][3]);
    }
    *draw = saved_draw; *drb = saved_rb; screen->fbSize = saved_bytes;
    for (unsigned op = 0; op < 7; ++op) for (unsigned fault = 0; fault < 25; ++fault) {
        driRenderbuffer saved = *drb;
        __DRIdrawablePrivate old_draw = *draw;
        __DRIscreenPrivate old_screen = *screen;
        tridentScreenRec old_private = *t->tridentScreen;
        struct gpuhist_trident_cpu_access old_access = t->gpuhist_cpu;
        drm_clip_rect_t bad_clip = {0, 0, 33, 32};
        GLubyte output[8], untouched[8];
        memset(output, 0xc3, sizeof(output)); memcpy(untouched, output, sizeof(output));
        memcpy(before, memory, bytes);
        switch (fault) {
        case 0: screen->pFB = NULL; break;
        case 1: screen->fbSize = -1; break;
        case 2: drb->pitch = INT_MAX; break;
        case 3: drb->offset = -1; break;
        case 4: drb->cpp = 1; break;
        case 5: draw->backX = -1; break;
        case 6: draw->backY = INT_MAX; break;
        case 7: draw->w = 0; break;
        case 8: draw->numBackClipRects = -1; break;
        case 9: draw->numBackClipRects = 4097; break;
        case 10: draw->pBackClipRects = NULL; break;
        case 11: draw->pBackClipRects = &bad_clip; break;
        case 12: rb->Width = 33; break;
        case 13: drb->flippedOffset++; break;
        case 14: drb->flippedPitch++; break;
        case 15: screen->pFB = (void *)(UINTPTR_MAX - 15); break;
        case 16: screen->pFB = memory + 1; break;
        case 17: screen->fbSize = drb->offset + 31 * drb->pitch * drb->cpp + 32 * drb->cpp + 4096 - 1; break;
        case 18: owner->error = -ETIMEDOUT; break;
        case 19: t->gpuhist_cpu.begin = NULL; break;
        case 20: t->gpuhist_cpu.end = NULL; break;
        case 21: t->tridentScreen->backOffset++; break;
        case 22: draw->driScreenPriv = NULL; break;
        case 23: rb->DataType = GL_FLOAT; break;
        case 24: rb->_BaseFormat = GL_DEPTH_COMPONENT; break;
        }
        trident_span_invoke(ctx, rb, op, output);
        assert(t->gpuhist_cpu.error < 0 && glGetError() == GL_INVALID_OPERATION);
        assert(!memcmp(memory, before, bytes) && !memcmp(output, untouched, sizeof(output)));
        assert(!owner->held);
        unsigned begins = owner->begins;
        trident_span_invoke(ctx, rb, op, output); /* Sticky refusal never re-enters the owner. */
        assert(glGetError() == GL_INVALID_OPERATION && owner->begins == begins);
        *drb = saved; *draw = old_draw; *screen = old_screen;
        *t->tridentScreen = old_private; t->gpuhist_cpu = old_access; owner->error = 0;
    }
    /* Zero count is a no-op even with null values and no bound owner. */
    unsigned begins = owner->begins;
    rb->GetRow(ctx, rb, 0, INT_MAX, INT_MIN, NULL);
    assert(owner->begins == begins && glGetError() == GL_NO_ERROR);
    GLubyte output[8] = {1,2,3,4,5,6,7,8};
    rb->GetRow(ctx, rb, UINT_MAX, 0, 0, output);
    assert(glGetError() == GL_INVALID_OPERATION && t->gpuhist_cpu.error == -EINVAL);
    assert(output[0] == 1 && output[7] == 8);
    t->gpuhist_cpu.error = 0;
    puts("Trident spans: 175 malformed/lease-failure cases, seven callback shapes, unchanged pixels/readbacks, sticky refusal PASS");
}
static void trident_cursor_tests(tridentContextPtr t, struct trident_cpu_model *owner,
                                  unsigned char *memory, unsigned bytes,
                                  const struct __DriverAPIRec *api)
{
    GLcontext *ctx = t->glCtx;
    __DRIscreenPrivate *screen = t->driScreen;
    __DRIdrawablePrivate *draw = t->driDrawable;
    struct gl_framebuffer *fb = draw->driverPrivate;
    const unsigned attachments[] = {BUFFER_FRONT_LEFT, BUFFER_BACK_LEFT, BUFFER_DEPTH};
    unsigned char before[28672];
    assert(bytes == sizeof(before));
    int saved_bytes = screen->fbSize;
    for (unsigned a = 0; a < 3; ++a) {
        driRenderbuffer *rb = (void *)fb->Attachment[attachments[a]].Renderbuffer;
        assert(rb);
        unsigned x = a == 1 ? draw->backX : draw->x;
        unsigned y = a == 1 ? draw->backY : draw->y;
        unsigned last = rb->offset + ((y + draw->h - 1) * rb->pitch + x + draw->w) * rb->cpp;
        assert(last + 4096 <= bytes);
        for (unsigned op = 0; op < 7; ++op) {
            if (a == 2 && op == 1) continue; /* Depth has no RGB-only callback. */
            for (unsigned fault = 0; fault < 7; ++fault) {
                const int sizes[] = {(int)last + 4096, (int)last + 4095,
                                     4096, 4095, 1, 0, -1};
                screen->fbSize = sizes[fault];
                GLubyte output[8], untouched[8];
                memset(output, 0xc3, sizeof(output)); memcpy(untouched, output, sizeof(output));
                memcpy(before, memory, bytes);
                unsigned begins = owner->begins, ends = owner->ends;
                trident_span_invoke(ctx, &rb->Base, op, output);
                assert(owner->begins == begins + 1 && owner->ends == ends + 1 && !owner->held);
                if (!fault) {
                    assert(!t->gpuhist_cpu.error && glGetError() == GL_NO_ERROR);
                    assert(!memcmp(memory + last, before + last, bytes - last));
                } else {
                    assert(t->gpuhist_cpu.error == -EINVAL && glGetError() == GL_INVALID_OPERATION);
                    assert(!memcmp(memory, before, bytes) && !memcmp(output, untouched, sizeof(output)));
                    trident_span_invoke(ctx, &rb->Base, op, output);
                    assert(glGetError() == GL_INVALID_OPERATION && owner->begins == begins + 1);
                    t->gpuhist_cpu.error = 0;
                }
            }
        }
    }
    /* A bad back view must refuse the whole swap before a front-row copy.
     * Empty clip lists still cannot grant access to reserved storage. */
    driRenderbuffer *back = (void *)fb->Attachment[BUFFER_BACK_LEFT].Renderbuffer;
    unsigned last = back->offset + ((draw->backY + draw->h - 1) * back->pitch +
                                   draw->backX + draw->w) * back->cpp;
    int clips = draw->numBackClipRects;
    for (unsigned hidden = 0; hidden < 2; ++hidden) {
        screen->fbSize = last + 4095;
        if (hidden) draw->numBackClipRects = 0;
        memcpy(before, memory, bytes);
        unsigned begins = owner->begins, ends = owner->ends;
        api->SwapBuffers(draw);
        assert(t->gpuhist_cpu.error == -EINVAL && glGetError() == GL_INVALID_OPERATION);
        assert(owner->begins == begins + 1 && owner->ends == ends + 1 && !owner->held);
        assert(!memcmp(memory, before, bytes));
        t->gpuhist_cpu.error = 0;
    }
    draw->numBackClipRects = clips;
    screen->fbSize = saved_bytes;
    puts("Trident cursor tails: front/back/Z16/Z24 callbacks, exact usable ends, one-byte crossings, tiny mappings and swap refusal preserve pixels/readbacks and release leases PASS");
}
static void trident_fallback_tests(const struct __DriverAPIRec *api,
                                   __DRIscreenPrivate *screen, const __GLcontextModes *input)
{
    tridentScreenPtr s = screen->private;
    tridentScreenRec old = *s;
    __DRIscreenPrivate old_screen = *screen;
    TRIDENTDRIPtr record = screen->pDevPriv;
    unsigned old_chip = record->deviceID;
    unsigned baseline = live;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) for (unsigned depth = 16; depth <= 24; depth += 8) {
        __GLcontextModes vis = *input;
        vis.redBits = vis.blueBits = cpp == 2 ? 5 : 8;
        vis.greenBits = cpp == 2 ? 6 : 8;
        vis.alphaBits = cpp == 2 ? 0 : 8;
        vis.rgbBits = cpp * 8; vis.depthBits = depth; vis.stencilBits = 8;
        vis.doubleBufferMode = GL_TRUE;
        s->cpp = cpp; s->frontPitch = s->backPitch = s->depthPitch = 48;
        s->frontOffset = 128; s->backOffset = 8192; s->depthOffset = 16384;
        record->deviceID = 0; /* Mesa's complete software path for the sequence below */
        uint32_t memory[7168]; memset(memory, 0x5a, sizeof(memory));
        screen->pFB = (void *)memory; screen->fbSize = sizeof(memory);
        struct gpuhist_pair pairs[46];
        struct gpuhist_trident_capture sink = {pairs, 0, 46, 0};
        s->mmio.map = (void *)&sink;
        struct trident_cpu_model owner = {.sink = &sink, .framebuffer = memory,
            .pitch = 48, .offset = 8192, .chip = 0x8500, .vram_bytes = sizeof(memory)};
        __DRIcontextPrivate context = {.driScreenPriv = screen, .hHWContext = 1};
        drm_clip_rect_t clip = {0, 0, 32, 32};
        __DRIdrawablePrivate draw = {.driScreenPriv = screen, .driContextPriv = &context,
            .w = 32, .h = 32, .numClipRects = 1, .pClipRects = &clip,
            .numBackClipRects = 1, .pBackClipRects = &clip};
        assert(api->CreateContext(&vis, &context, NULL));
        assert(api->CreateBuffer(screen, &draw, &vis, GL_FALSE));
        assert(api->MakeCurrent(&context, &draw, &draw));
        tridentContextPtr t = context.driverPrivate;
        t->gpuhist_cpu = (struct gpuhist_trident_cpu_access){trident_cpu_begin, trident_cpu_end, &owner, 0};
        glDrawBuffer(GL_BACK); glReadBuffer(GL_BACK);
        glClearColor(.25, .5, .75, 1); glClearDepth(1); glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        trident_sample(4, 4, 64, 128, 191, cpp == 2 ? 5 : 1);
        glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 32, 32); /* complete software pipeline */
        glColor3ub(255, 0, 0); glPointSize(3);
        glBegin(GL_POINTS); glVertex3f(0, 0, -.5); glEnd();
        trident_sample(16, 16, 255, 0, 0, 0);
        glColor3ub(0, 255, 0);
        glBegin(GL_LINES); glVertex3f(-.75, 0, -.5); glVertex3f(.75, 0, -.5); glEnd();
        trident_sample(16, 16, 0, 255, 0, 0);
        glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4ub(255, 0, 0, 128); trident_fallback_triangle();
        trident_sample(4, 4, 128, 0, 127, cpp == 2 ? 5 : 1);
        glDisable(GL_BLEND); glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, .75);
        glColor4ub(0, 255, 0, 0); trident_fallback_triangle();
        trident_sample(4, 4, 128, 0, 127, cpp == 2 ? 5 : 1);
        glDisable(GL_ALPHA_TEST); glEnable(GL_DEPTH_TEST);
        glClear(GL_DEPTH_BUFFER_BIT);
        glColor4ub(0, 255, 0, 255); trident_fallback_triangle();
        trident_sample(4, 4, 0, 255, 0, 0);
        GLfloat near_z = -1;
        glReadPixels(4, 4, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &near_z);
        assert(glGetError() == GL_NO_ERROR && near_z > .249 && near_z < .251);
        glBegin(GL_TRIANGLES);
        glColor3ub(255, 0, 0); glVertex3f(-1, -1, .5); glVertex3f(1, -1, .5); glVertex3f(-1, 1, .5);
        glEnd();
        trident_sample(4, 4, 0, 255, 0, 0);
        GLfloat z = -1; glReadPixels(4, 4, 1, 1, GL_DEPTH_COMPONENT, GL_FLOAT, &z);
        assert(glGetError() == GL_NO_ERROR && z > .249 && z < .251);
        if (depth == 24) assert(memory[s->depthOffset / 4 + (31 - 4) * 48 + 4] >> 24 == 0x5a);
        glDisable(GL_DEPTH_TEST);
        glEnable(GL_STENCIL_TEST); glStencilFunc(GL_ALWAYS, 1, 255);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE); glColor3ub(0, 255, 0);
        trident_fallback_triangle();
        glStencilFunc(GL_EQUAL, 0, 255); glColor3ub(255, 0, 0); trident_fallback_triangle();
        trident_sample(4, 4, 0, 255, 0, 0); glDisable(GL_STENCIL_TEST);
        GLuint texture; glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
        const GLubyte texels[16] = {32,96,224,255,32,96,224,255,32,96,224,255,32,96,224,255};
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        glEnable(GL_TEXTURE_2D); trident_fallback_triangle();
        trident_sample(4, 4, cpp == 2 ? 33 : 32, cpp == 2 ? 97 : 96,
                       cpp == 2 ? 231 : 224, 0);
        glDisable(GL_TEXTURE_2D); glDeleteTextures(1, &texture);
        const GLfloat fog_colour[4] = {0, 0, 1, 1};
        glFogfv(GL_FOG_COLOR, fog_colour); glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 0); glFogf(GL_FOG_END, .5);
        glEnable(GL_FOG); glColor3ub(255, 0, 0); trident_fallback_triangle();
        trident_sample(4, 4, 0, 0, 255, 0); glDisable(GL_FOG);
        /* Restore the texture colour for the independent colour-mask check. */
        glColor3ub(32, 96, 224); trident_fallback_triangle();
        glColorMask(GL_FALSE, GL_TRUE, GL_TRUE, GL_TRUE);
        glColor3ub(255, 0, 0); trident_fallback_triangle();
        trident_sample(4, 4, cpp == 2 ? 33 : 32, 0, 0, 0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glScissor(0, 0, 8, 8); glClearColor(1, 1, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
        trident_sample(4, 4, 255, 255, 0, 0);
        glDisable(GL_SCISSOR_TEST);
        glPointSize(1);
        api->SwapBuffers(&draw); glReadBuffer(GL_FRONT);
        trident_sample(4, 4, 255, 255, 0, 0); glReadBuffer(GL_BACK);
        assert(!sink.count && !sink.error && !owner.held && owner.begins == owner.ends);
        record->deviceID = 0x8500; /* i1 again: hardware primitives from here */
        /* fx-tridentxp round 3, lead decision 1: a gradient outside the VT8601A
         * p.110 setup limits is a hardware record, as Trident's Blade 3D ICD
         * sends it (no software fallback for the size or colour deltas). */
        glBegin(GL_TRIANGLES);
        glColor3ub(255, 0, 0); glVertex3f(-1, -1, -1);
        glColor3ub(0, 255, 0); glVertex3f(1, -1, -1);
        glColor3ub(0, 0, 255); glVertex3f(-1, 1, -1);
        glEnd(); glFlush();
        assert(!t->Fallback && sink.count == 15 && !sink.error);
        sink.count = 0;
        if (cpp == 4) {
            glBegin(GL_TRIANGLES); glColor3ub(0, 0, 255);
            glVertex3f(-.75, -.75, -1); glVertex3f(.75, -.75, -1);
            glVertex3f(-.75, .75, -1); glEnd(); glFlush();
            if (t->Fallback || sink.count != 15 || sink.error)
                fprintf(stderr, "Trident handoff fallback=%u caps=%x count=%u error=%d cpu=%d\n",
                    t->Fallback, t->glCtx->_TriangleCaps, sink.count, sink.error, t->gpuhist_cpu.error);
            assert(!t->Fallback && sink.count == 15 && !sink.error);
            trident_sample(8, 8, 0, 0, 255, 0);
            assert(!sink.count && !owner.held); /* owner completed before read */
            owner.error = -ETIMEDOUT;
            GLubyte refused_read[4] = {1, 2, 3, 4};
            struct gl_renderbuffer *back = t->glCtx->DrawBuffer->Attachment[BUFFER_BACK_LEFT].Renderbuffer;
            back->GetRow(t->glCtx, back, 1, 8, 8, refused_read);
            assert(glGetError() == GL_INVALID_OPERATION && refused_read[0] == 1 && refused_read[3] == 4);
            owner.error = 0;
            glBegin(GL_TRIANGLES);
            glVertex3f(-.75, -.75, -1); glVertex3f(.75, -.75, -1);
            glVertex3f(-.75, .75, -1); glEnd(); glFlush();
            assert(glGetError() == GL_INVALID_OPERATION && !sink.count);
            assert(t->gpuhist_cpu.error == -ETIMEDOUT);
            t->gpuhist_cpu.error = 0;
        }
        trident_span_faults(t, &owner, (void *)memory, sizeof(memory));
        trident_cursor_tests(t, &owner, (void *)memory, sizeof(memory), api);
        assert(api->MakeCurrent(NULL, NULL, NULL));
        api->DestroyBuffer(&draw); api->DestroyContext(&context);
        assert(live == baseline);
        printf("Trident real GL fallback %u-bpp Z%u: clear/readback, points/lines, blend/alpha/depth/stencil, texture, mask/scissor and swap PASS\n", cpp * 8, depth);
    }
    *s = old; *screen = old_screen; record->deviceID = old_chip;
}

/* fx-tridentxp: the i1 scene records driven by real GL. Hardware path
 * (records into the copied sink, replayed by the independent chip model) and
 * Mesa's software path (device id 0) draw the same scenes; the comparison is
 * diagnostic, the asserted values are analytic. */
static void trident_scene_triangle(float z, const GLubyte rgba[4], int textured)
{
    glColor4ubv(rgba);
    glBegin(GL_TRIANGLES);
    if (textured) glTexCoord2f(0, 0);
    glVertex3f(-1, -1, z);
    if (textured) glTexCoord2f(1, 0);
    glVertex3f(1, -1, z);
    if (textured) glTexCoord2f(0, 1);
    glVertex3f(-1, 1, z);
    glEnd();
}
static const char *scene_stage = "start";
static const struct gpuhist_trident_capture *scene_sink_debug;
static const tridentContextRec *scene_ctx_debug;
static void trident_scene_pixels(uint32_t out[32][32])
{
    GLubyte rgba[32 * 32 * 4];
    glReadPixels(0, 0, 32, 32, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    { GLenum err = glGetError(); if (err) fprintf(stderr, "scene readback GL error %x stage=%s sink=%d count=%u cpu=%d fallback=%u\n", err, scene_stage, scene_sink_debug ? scene_sink_debug->error : 0, scene_sink_debug ? scene_sink_debug->count : 0, scene_ctx_debug ? scene_ctx_debug->gpuhist_cpu.error : 0, scene_ctx_debug ? scene_ctx_debug->Fallback : 0); assert(err == GL_NO_ERROR); }
    for (unsigned i = 0; i < 32 * 32; ++i)
        out[i / 32][i % 32] = (uint32_t)rgba[i * 4] << 16 | rgba[i * 4 + 1] << 8 | rgba[i * 4 + 2];
}
static void trident_scene_diagnostic(const char *name, const uint32_t hw[32][32], const uint32_t sw[32][32],
                                     unsigned *differing, unsigned *worst)
{
    unsigned diff = 0, max = 0;
    for (unsigned y = 0; y < 32; ++y) for (unsigned x = 0; x < 32; ++x) {
        unsigned d = 0;
        for (unsigned sh = 0; sh < 24; sh += 8) {
            int a = hw[y][x] >> sh & 255, b = sw[y][x] >> sh & 255;
            if (abs(a - b) > (int)d) d = abs(a - b);
        }
        if (d > 8) ++diff;
        if (d > max) max = d;
    }
    printf("  diagnostic %-28s: %u of 1024 pixels differ by more than 8, worst channel delta %u (edge rules and rounding)\n",
           name, diff, max);
    *differing += diff; if (max > *worst) *worst = max;
}
static void trident_i1_scene_gl_tests(const struct __DriverAPIRec *api, __DRIscreenPrivate *screen,
                                      const __GLcontextModes *input)
{
    tridentScreenPtr s = screen->private;
    tridentScreenRec old = *s;
    __DRIscreenPrivate old_screen = *screen;
    TRIDENTDRIPtr record = screen->pDevPriv;
    unsigned old_chip = record->deviceID;
    unsigned baseline = live, total_diff = 0, worst = 0;
    for (unsigned cpp = 2; cpp <= 4; cpp += 2) {
        const unsigned depth = cpp == 2 ? 16 : 24;
        __GLcontextModes vis = *input;
        vis.redBits = vis.blueBits = cpp == 2 ? 5 : 8;
        vis.greenBits = cpp == 2 ? 6 : 8;
        vis.alphaBits = cpp == 2 ? 0 : 8;
        vis.rgbBits = cpp * 8; vis.depthBits = depth; vis.stencilBits = 8; /* as the fallback fixture: Mesa pairs Z with a software stencil */
        vis.haveDepthBuffer = GL_TRUE; vis.haveStencilBuffer = GL_TRUE; /* else glClear skips the Z buffer */
        vis.doubleBufferMode = GL_TRUE;
        s->cpp = cpp; s->frontPitch = s->backPitch = s->depthPitch = 48;
        s->frontOffset = 128; s->backOffset = 8192; s->depthOffset = 16384;
        record->deviceID = 0x8500;
        uint32_t memory[7168]; memset(memory, 0, sizeof(memory));
        screen->pFB = (void *)memory; screen->fbSize = sizeof(memory);
        struct gpuhist_pair pairs[96];
        struct gpuhist_trident_capture sink = {pairs, 0, 96, 0};
        s->mmio.map = (void *)&sink;
        struct trident_cpu_model owner = {.sink = &sink, .framebuffer = memory,
            .pitch = 48, .offset = 8192, .chip = 0x8500, .vram_bytes = sizeof(memory)};
        __DRIcontextPrivate context = {.driScreenPriv = screen, .hHWContext = 1};
        drm_clip_rect_t clip = {0, 0, 32, 32};
        __DRIdrawablePrivate draw = {.driScreenPriv = screen, .driContextPriv = &context,
            .w = 32, .h = 32, .numClipRects = 1, .pClipRects = &clip,
            .numBackClipRects = 1, .pBackClipRects = &clip};
        assert(api->CreateContext(&vis, &context, NULL));
        assert(api->CreateBuffer(screen, &draw, &vis, GL_FALSE));
        assert(api->MakeCurrent(&context, &draw, &draw));
        tridentContextPtr t = context.driverPrivate;
        scene_sink_debug = &sink; scene_ctx_debug = t;
        t->gpuhist_cpu = (struct gpuhist_trident_cpu_access){.begin = trident_cpu_begin,
            .end = trident_cpu_end, .owner = &owner, .texture_offset = 22528, .texture_bytes = 2048};
        glDrawBuffer(GL_BACK); glReadBuffer(GL_BACK);
        const GLubyte red[4] = {255, 0, 0, 255}, green[4] = {0, 255, 0, 255}, blue[4] = {0, 0, 255, 255},
                      half_red[4] = {255, 0, 0, 128}, clear_alpha[4] = {0, 255, 0, 0};
        uint32_t hw[32][32], sw[32][32];
        /* ---- Z: the near triangle wins whatever the order, LESS keeps it. */
        for (unsigned pass = 0; pass < 2; ++pass) {
            scene_stage = pass ? "Z software" : "Z hardware";
            record->deviceID = pass ? 0 : 0x8500;
            glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LESS); /* Mesa's clear honours the depth enable */
            glClearColor(0, 0, 0, 1); glClearDepth(1);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            /* fx-tridentxp round 4: the colour clear is a queued Blade fill; a Z the engine does not fill (24-bit
             * slot) is cleared by Mesa, whose CPU access replays the queued fill first */
            const unsigned replayed_after_clear = owner.replayed;
            trident_scene_triangle(.5f, red, 0);
            trident_scene_triangle(-.5f, green, 0);
            trident_scene_triangle(0, blue, 0);
            glFlush();
            if (!pass) assert(sink.count && !sink.error && owner.replayed == replayed_after_clear);
            trident_scene_pixels(pass ? sw : hw);
            if (!pass) assert(owner.replayed > 0 && !sink.count);
            glDisable(GL_DEPTH_TEST);
        }
        assert(((hw[4][4] >> 8) & 255) >= 250 && !(hw[4][4] >> 16 & 255)); /* (4,4) from the bottom */
        trident_scene_diagnostic("Z LESS, three triangles", hw, sw, &total_diff, &worst);
        /* ---- depth write mask off: a farther GREATER draw changes colour only where it passes. */
        record->deviceID = 0x8500;
        glEnable(GL_DEPTH_TEST);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glDepthFunc(GL_ALWAYS); glDepthMask(GL_FALSE);
        trident_scene_triangle(.25f, red, 0);
        glDepthFunc(GL_LESS);
        trident_scene_triangle(.5f, green, 0); /* depth buffer untouched: still 1.0 */
        trident_sample(4, 4, 0, 255, 0, 0);
        glDepthMask(GL_TRUE); glDisable(GL_DEPTH_TEST);
        /* ---- blending (and alpha test) */
        for (unsigned pass = 0; pass < 2; ++pass) {
            scene_stage = pass ? "blend software" : "blend hardware";
            record->deviceID = pass ? 0 : 0x8500;
            glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            trident_scene_triangle(0, half_red, 0);
            glDisable(GL_BLEND);
            glFlush();
            trident_scene_pixels(pass ? sw : hw);
            if (!pass) trident_sample(4, 4, 128, 0, 127, cpp == 2 ? 6 : 3);
        }
        trident_scene_diagnostic("blend SRC_ALPHA/ONE_MINUS", hw, sw, &total_diff, &worst);
        record->deviceID = 0x8500;
        glClearColor(0, 0, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
        glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, .75f);
        trident_scene_triangle(0, clear_alpha, 0);
        trident_sample(4, 4, 0, 0, 255, 0);
        trident_scene_triangle(0, green, 0);
        trident_sample(4, 4, 0, 255, 0, 0);
        glDisable(GL_ALPHA_TEST);
        /* ---- texture: residency, upload and the unit-0 state mapping */
        GLuint texture; glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
        const GLubyte texels[16] = {255,0,0,255, 0,255,0,255, 0,0,255,255, 255,255,0,255};
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, texels);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
        glEnable(GL_TEXTURE_2D);
        for (unsigned pass = 0; pass < 2; ++pass) {
            scene_stage = pass ? "texture software" : "texture hardware";
            record->deviceID = pass ? 0 : 0x8500;
            glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            const GLubyte white[4] = {255, 255, 255, 255};
            trident_scene_triangle(0, white, 1);
            glFlush();
            trident_scene_pixels(pass ? sw : hw);
        }
        /* (4,4) lies in the lower-left corner of the triangle: texel (0,0) is red. */
        assert((hw[4][4] >> 16) > 200 && ((hw[4][4] >> 8) & 255) < 60);
        trident_scene_diagnostic("texture REPLACE nearest", hw, sw, &total_diff, &worst);
        unsigned uploads_before = t->gpuhist_tex.version;
        const GLubyte sub[4] = {0, 0, 255, 255};
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, sub);
        assert(t->gpuhist_tex.version == uploads_before + 1); /* residency marked stale */
        record->deviceID = 0x8500;
        glClear(GL_COLOR_BUFFER_BIT);
        const GLubyte white[4] = {255, 255, 255, 255};
        trident_scene_triangle(0, white, 1);
        trident_sample(4, 4, 0, 0, 255, 0); /* the re-uploaded texel */
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glClear(GL_COLOR_BUFFER_BIT);
        const GLubyte grey[4] = {128, 128, 128, 255};
        trident_scene_triangle(0, grey, 1);
        trident_sample(4, 4, 0, 0, 128, cpp == 2 ? 6 : 3);
        /* fx-tridentxp round 3: GL_DECAL is the vendor ICD's colour function 3, a hardware record now; an opaque
         * texel shows the texel colour */
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_DECAL);
        glClear(GL_COLOR_BUFFER_BIT);
        unsigned replayed = owner.replayed;
        trident_scene_triangle(0, grey, 1);
        glFlush(); trident_sample(4, 4, 0, 0, 255, 0);
        assert(owner.replayed > replayed);
        glDisable(GL_TEXTURE_2D); glDeleteTextures(1, &texture);
        assert(!sink.error && !owner.held && owner.begins == owner.ends);
        assert(api->MakeCurrent(NULL, NULL, NULL));
        api->DestroyBuffer(&draw); api->DestroyContext(&context);
        assert(live == baseline);
        printf("Trident i1 scene GL %u-bpp Z%u: Z test/write, blending, alpha test, texture residency/upload/replace/modulate/decal (hardware) PASS\n", cpp * 8, depth);
    }
    printf("Trident i1 scene vs Mesa software: %u differing pixels (> 8 levels) over all scenes, worst delta %u -- diagnostic, not a gate\n",
           total_diff, worst);
    *s = old; *screen = old_screen; record->deviceID = old_chip;
}
