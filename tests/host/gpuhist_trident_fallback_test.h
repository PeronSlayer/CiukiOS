/* SPDX-License-Identifier: MIT
 * Actual matching Mesa GL and bounded Trident framebuffer fallbacks. Included
 * once in each complete Trident module test; never an i386/H1 executable. */
struct trident_cpu_model {
    unsigned begins;
    unsigned ends;
    unsigned held;
    int error;
    struct gpuhist_trident_capture *sink;
    uint32_t *framebuffer;
    unsigned pitch;
    unsigned offset;
    unsigned chip;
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
        unsigned words = m->chip == 0x8500 ? 15 : 23;
        assert(m->sink->count % words == 0);
        for (unsigned at = 0; at < m->sink->count; at += words) {
            struct gpuhist_trident_model_vertex v[3];
            for (unsigned i = 0; i < 3; ++i) {
                const struct gpuhist_pair *p = m->sink->pairs + at +
                    (m->chip == 0x8500 ? 6 + i * 3 : 11 + i * 4);
                memcpy(&v[i].x, &p[m->chip == 0x8500 ? 1 : 0].value, 4);
                memcpy(&v[i].y, &p[m->chip == 0x8500 ? 2 : 1].value, 4);
                v[i].colour = p[m->chip == 0x8500 ? 0 : 3].value;
            }
            uint32_t decoded[32][32] = {{0}};
            assert(gpuhist_trident_raster(v, decoded));
            for (unsigned y = 0; y < 32; ++y) for (unsigned x = 0; x < 32; ++x)
                if (decoded[y][x]) m->framebuffer[m->offset / 4 + y * m->pitch + x] = decoded[y][x];
        }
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
        record->deviceID = 0x8500;
        uint32_t memory[7168]; memset(memory, 0x5a, sizeof(memory));
        screen->pFB = (void *)memory; screen->fbSize = sizeof(memory);
        struct gpuhist_pair pairs[46];
        struct gpuhist_trident_capture sink = {pairs, 0, 46, 0};
        s->mmio.map = (void *)&sink;
        struct trident_cpu_model owner = {.sink = &sink, .framebuffer = memory,
            .pitch = 48, .offset = 8192, .chip = 0x8500};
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
        /* A gradient outside the i1 setup slope limit renders through Mesa's
         * original per-primitive fallback. The output remains real GL. */
        glBegin(GL_TRIANGLES);
        glColor3ub(255, 0, 0); glVertex3f(-1, -1, -1);
        glColor3ub(0, 255, 0); glVertex3f(1, -1, -1);
        glColor3ub(0, 0, 255); glVertex3f(-1, 1, -1);
        glEnd(); glFlush();
        assert(!sink.count && !sink.error);
        trident_sample(4, 4, 183, 36, 36, cpp == 2 ? 7 : 1);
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
