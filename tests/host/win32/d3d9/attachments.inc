/* Mock attachment bytes for application-requested readback, not GPU pixels.
 * Attachment access outside the explicit API scope remains an error.
 * SPDX-License-Identifier: MIT */
static unsigned attachment_access, attachment_depth_bits;
/* fx-d3dsav round 14 (B8 98d1f8bb): a scope in which DirectDraw's own
 * front-buffer update (Wine's swapchain route for GDI's front buffer) may
 * read and write the front attachment; bytes counted, contents not modelled. */
static unsigned attachment_front_update;
/* fx-d3d89 round 3: the scope of a Flip presented by Wine's blit without a
 * selected plane (mesa_common.inc d3d_native_flip_scope): the drawable's
 * planes are read and written back (glDrawPixels where the target has no GL
 * texture, W10); bytes counted, contents not modelled. */
static unsigned attachment_flip_blit;
static uint64_t attachment_read_bytes, attachment_write_bytes;
static uint64_t application_read_spans;
/* fx-d3d89 round 4: also the bpp of every modelled screen (fb_device), the mode's depth as fbdev publishes
 * it: drm.c refuses a drawable of another depth at OPEN (drm_depth_matches), and a screen without one. */
unsigned d3d_native_color_bits(void);
extern unsigned d3d_mode_w,d3d_mode_h;

static int attachment_transfer(uint32_t region,uint32_t at,void *data,uint32_t bytes,bool write)
{
    assert(attachment_access || attachment_front_update || attachment_flip_blit);
    assert(region>=CIUKI_DRM_FRONT && region<=CIUKI_DRM_DEPTH);
    if((attachment_front_update || attachment_flip_blit) && !attachment_access) {
        if(write)attachment_write_bytes+=bytes;else { memset(data,0,bytes);attachment_read_bytes+=bytes; }
        return 0;
    }
    unsigned bpp=region==CIUKI_DRM_DEPTH?(attachment_depth_bits==16?2:4):d3d_native_color_bits()/8;
    unsigned size=d3d_mode_w*d3d_mode_h*bpp;
    assert(at<=size && bytes<=size-at);
    /* Constant pixels make the transport oracle independent of GL's row
     * orientation and padding. They do not simulate rasterization. */
    uint32_t value=region==CIUKI_DRM_DEPTH?0x12345678:d3d_native_color_bits()==16?0x5a3c:0x0013579b;
    unsigned char *p=data;
    for(unsigned i=0;i<bytes;i++) {
        unsigned char expected=value>>(((at+i)%bpp)*8);
        if(write)assert(p[i]==expected); /* Read-only access must preserve it. */
        else p[i]=expected;
    }
    if(write)attachment_write_bytes+=bytes;
    else attachment_read_bytes+=bytes;
    return 0;
}
