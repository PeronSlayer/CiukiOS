/* SPDX-License-Identifier: GPL-2.0-only
 * Platform access to intel_fbdev's private allocation state. Included once
 * by listed patch 0003. The candidate never replaces dev->fb_helper until
 * its KMS commit succeeds. */
void ciuki_i915_fb_discard(struct drm_device *dev, void *candidate);
int ciuki_i915_fb_prepare(struct drm_device *dev, u32 width, u32 height, u32 bpp, void **out)
{
    struct intel_fbdev *next = kzalloc(sizeof(*next), GFP_KERNEL);
    int ret;
    *out = NULL;
    if (!next) return -ENOMEM;
    mutex_init(&next->hpd_lock);
    drm_fb_helper_prepare(dev, &next->helper, &intel_fb_helper_funcs);
    ret = drm_client_init(dev, &next->helper.client, "ciuki-console-mode", NULL);
    if (ret) { kfree(next); return ret; }
    struct drm_fb_helper_surface_size sizes = {
        .fb_width = width, .fb_height = height,
        .surface_width = width, .surface_height = height,
        .surface_bpp = bpp ? bpp : 32, .surface_depth = bpp == 16 ? 16 : 24,
    };
    struct drm_framebuffer *old = dev->fb_helper->fb;
    if (width <= old->width && height <= old->height && (!bpp || bpp == old->format->cpp[0]*8u)) {
        drm_framebuffer_get(old);
        next->fb = to_intel_framebuffer(old);
    }
    ret = intelfb_create(&next->helper, &sizes);
    if (ret) {
        ciuki_i915_fb_discard(dev,next);
        return ret;
    }
    *out = next;
    return 0;
}
struct drm_fb_helper *ciuki_i915_fb_helper(void *candidate)
{ return &((struct intel_fbdev *)candidate)->helper; }

/* Retain the live helper's identity (hotplug/lastclose callbacks name it).
 * Move all allocation and modeset state together. The discarded candidate
 * then owns the old view, which is released only after publication. */
struct fb_info *ciuki_i915_fb_adopt(struct drm_device *dev, void *candidate)
{
    struct intel_fbdev *live = to_i915(dev)->display.fbdev.fbdev;
    struct intel_fbdev *next = candidate;
#define FB_SWAP(member) do { typeof(live->member) old = live->member; live->member = next->member; next->member = old; } while (0)
    FB_SWAP(fb);
    FB_SWAP(vma);
    FB_SWAP(vma_flags);
    FB_SWAP(helper.fb);
    FB_SWAP(helper.fbdev);
    FB_SWAP(helper.client.modesets);
#undef FB_SWAP
    live->helper.fbdev->par = &live->helper;
    next->helper.fbdev->par = &next->helper;
    live->helper.fbdev->state = FBINFO_STATE_RUNNING;
    return live->helper.fbdev;
}
void ciuki_i915_fb_discard(struct drm_device *dev, void *candidate)
{
    struct drm_fb_helper *live = dev->fb_helper;
    struct intel_fbdev *fbdev=candidate;
    drm_fb_helper_fini(&fbdev->helper);
    if (fbdev->vma) {
        i915_vma_unpin_iomap(fbdev->vma);
        intel_unpin_fb_vma(fbdev->vma,fbdev->vma_flags);
    }
    /* This reference can name the still-active live framebuffer (a mode
     * change within the same allocation). RMFB would disable that plane. */
    if (fbdev->fb) drm_framebuffer_put(&fbdev->fb->base);
    kfree(fbdev);
    dev->fb_helper = live;
}
