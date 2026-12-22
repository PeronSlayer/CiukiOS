/*
 * Copyright 2003 Red Hat, Inc. All Rights Reserved.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sub license,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice (including the
 * next paragraph) shall be included in all copies or substantial portions
 * of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NON-INFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

#ifdef HAVE_CONFIG_H
#include "config.h"
#endif
#include <sys/mman.h>
#include <limits.h>

#include "xf86.h"
#include "xf86_OSproc.h"
#include "xf86fbman.h"

#ifdef HAVE_DRI
#include "xf86drm.h"
#endif

#include "drm_fourcc.h"
#include "via_driver.h"
#include "via_screen.h"
#include "xddx.h"
#ifdef HAVE_DRI
#include "via_drm.h"
#else
#include "drm_fourcc.h"
#endif

/*
 *	Isolate the wonders of X memory allocation and DRI memory allocation
 *	and 4.3 or 4.4 differences in one abstraction.
 *
 *	The pool code indicates who provided the memory:
 *	0  -  nobody
 *	1  -  xf86 linear
 *	2  -  DRM
 */
int
viaOffScreenLinear(struct buffer_object *obj, ScrnInfoPtr pScrn,
                   unsigned long size, unsigned int alignment)
{
    int depth = pScrn->bitsPerPixel >> 3;
    unsigned int granularity = 32, divisor;
    unsigned long pixels;
    FBLinearPtr linear;

    if (pScrn->bitsPerPixel < 8 || pScrn->bitsPerPixel > 32 ||
        (pScrn->bitsPerPixel & 7) || !size)
        return BadAlloc;
    pixels = size / depth + !!(size % depth);
    if (pixels > INT_MAX) return BadAlloc;
    /* alignment is a power of two; depth may be three bytes. */
    divisor = depth & -depth;
    if (alignment / divisor > granularity) granularity = alignment / divisor;

    linear = xf86AllocateOffscreenLinear(pScrn->pScreen,
                                        pixels,
                                        granularity, NULL, NULL, NULL);
    if (!linear)
        return BadAlloc;
    obj->offset = (unsigned long) linear->offset * depth;
    obj->handle = (unsigned long) linear;
    obj->domain = TTM_PL_FLAG_VRAM;
    obj->size = size;
    return Success;
}

struct buffer_object *
drm_bo_alloc_surface(ScrnInfoPtr pScrn, unsigned int width, unsigned int height,
                    int format, unsigned int alignment, int domain)
{
    struct buffer_object *obj = NULL;
    unsigned int pitch, cpp;

    if (!width || !height || !alignment || (alignment & (alignment - 1)) || alignment > INT_MAX)
        return NULL;
    switch (format) {
    case DRM_FORMAT_C8:
        cpp = 1;
        break;

    case DRM_FORMAT_XRGB1555:
    case DRM_FORMAT_RGB565:
        cpp = 2;
        break;

    case DRM_FORMAT_RGB888:
        cpp = 3;
        break;

    case DRM_FORMAT_XRGB2101010:
    case DRM_FORMAT_XRGB8888:
        cpp = 4;
        break;
    default:
        return NULL;
    }

    if (width > (INT_MAX - (alignment - 1)) / cpp) return NULL;
    /* RGB888 rows must also contain complete pixels (LCM(alignment, 3)). */
    if (cpp == 3) {
        if (alignment > INT_MAX / 3 || width > INT_MAX / 3 - (alignment - 1)) return NULL;
        pitch = ALIGN_TO(width, alignment) * 3;
    } else {
        pitch = ALIGN_TO(width * cpp, alignment);
    }
    if (height > UINT_MAX / pitch) return NULL;
    VIAPtr via=VIAPTR(pScrn);
    const struct xddx_services *sv=xddx_current ? xddx_current->sv : NULL;
    if (via->directRenderingType==DRI_1 && via->native_dri_borrowed &&
        sv && sv->vram_claim && !via->drmmode.front_bo &&
        width==(unsigned)pScrn->virtualX && height==(unsigned)pScrn->virtualY &&
        domain==TTM_PL_FLAG_VRAM)
        obj=viaNativeFrontBo(pScrn,pitch*height);
    else
        obj = drm_bo_alloc(pScrn, pitch * height, alignment, domain);
    if (obj && !obj->pitch)
        obj->pitch = pitch;
    return obj;
}

struct buffer_object *
drm_bo_alloc(ScrnInfoPtr pScrn, unsigned int size, unsigned int alignment, int domain)
{
    struct buffer_object *obj = NULL;
    VIAPtr pVia = VIAPTR(pScrn);
    int ret = 0;

    if (!size || !alignment || (alignment & (alignment - 1)) || alignment > INT_MAX)
        return NULL;
#ifndef HAVE_DRI
    if (pVia->directRenderingType != DRI_NONE) return NULL;
#endif
    obj = xnfcalloc(1, sizeof(*obj));
    if (obj) {
        switch (domain) {
        case TTM_PL_FLAG_TT:
        case TTM_PL_FLAG_VRAM:
            if (pVia->directRenderingType == DRI_NONE) {
                if (Success != viaOffScreenLinear(obj, pScrn, size, alignment)) {
                    ErrorF("Linear memory allocation failed\n");
                    ret = -ENOMEM;
                } else
                    DEBUG(ErrorF("%lu bytes of Linear memory allocated at %lx, handle %lu\n", obj->size, obj->offset, obj->handle));
#ifdef HAVE_DRI
            } else if (pVia->directRenderingType == DRI_1) {
                drm_via_mem_t drm;

                /* The legacy module has no alignment argument. Reserve the
                 * leading alignment gap as well as the complete logical BO;
                 * rounding only its returned offset can overlap a neighbour. */
                if (size > UINT_MAX - 2 * (alignment - 1)) { free(obj); return NULL; }
                size = ALIGN_TO(size, alignment);
                unsigned int native_allocation = size + alignment - 1;
                drm.context = DRIGetContext(pScrn->pScreen);
                drm.size = native_allocation;
                drm.type = (domain == TTM_PL_FLAG_TT ? VIA_MEM_AGP : VIA_MEM_VIDEO);
                ret = drmCommandWriteRead(pVia->drmmode.fd, DRM_VIA_ALLOCMEM,
                                            &drm, sizeof(drm_via_mem_t));
                if (!ret && (native_allocation == drm.size)) {
                    /* Linux returns an absolute framebuffer offset. */
                    obj->offset = ALIGN_TO(drm.offset, alignment);
                    obj->handle = drm.index;
                    obj->domain = domain;
                    obj->size = size;
                    DEBUG(ErrorF("%lu bytes of DRI memory allocated at %lx, handle %lu\n",
                                obj->size, obj->offset, obj->handle));
                }
            } else if (pVia->directRenderingType == DRI_2) {
                struct drm_via_gem_object args;

                /* Some day this will be moved to libdrm. */
                args.domains = domain;
                args.alignment = alignment;
                args.pitch = 0;
                args.size = size;
                ret = drmCommandWriteRead(pVia->drmmode.fd, DRM_VIA_GEM_CREATE,
                                        &args, sizeof(struct drm_via_gem_object));
                if (!ret) {
                    /* Okay the X server expects to know the offset because
                     * of non-KMS. Once we have KMS working the offset
                     * will not be valid. */
                    obj->map_offset = args.map_handle;
                    obj->offset = args.offset;
                    obj->handle = args.handle;
                    obj->pitch = args.pitch;
                    obj->size = args.size;
                    obj->domain = domain;
                    DEBUG(ErrorF("%lu bytes of DRI2 memory allocated at %lx, handle %lu\n",
                                obj->size, obj->offset, obj->handle));
                }
#endif
            }
            break;

        case TTM_PL_FLAG_SYSTEM:
        default:
            ret = -ENXIO;
            break;
        }

        if (ret) {
            DEBUG(ErrorF("DRM memory allocation failed %d\n", ret));
            free(obj);
            obj = NULL;
        };
    }
    if (obj && obj->domain==TTM_PL_FLAG_VRAM && pVia->directRenderingType!=DRI_2) {
        if (viaNativeBoClaim(pScrn,obj)) obj->native_claimed=TRUE;
        else {
            /* Unpublished allocation. Keep backing if the actual allocator
             * refuses its release; a generic fault cannot make it reusable. */
            drm_bo_free(pScrn,obj);
            obj=NULL;
        }
    }
    return obj;
}

void*
drm_bo_map(ScrnInfoPtr pScrn, struct buffer_object *obj)
{
    VIAPtr pVia = VIAPTR(pScrn);

#ifndef HAVE_DRI
    if (pVia->directRenderingType != DRI_NONE) return NULL;
#endif
    if (!obj || !obj->size || obj->native_allocator_released) return NULL;
    if (obj->ptr) return obj->ptr;
    if (pVia->directRenderingType == DRI_2) {
        obj->ptr = mmap(0, obj->size, PROT_READ | PROT_WRITE,
                        MAP_SHARED, pVia->drmmode.fd, obj->map_offset);
        if (obj->ptr == MAP_FAILED) {
            DEBUG(ErrorF("mmap failed with error %d\n", -errno));
            obj->ptr = NULL;
        }
    } else {
        switch (obj->domain) {
#ifdef HAVE_DRI
        case TTM_PL_FLAG_TT:
            obj->ptr = (pVia->agpMappedAddr + obj->offset);
            break;
#endif
        case TTM_PL_FLAG_VRAM:
            if (!pVia->FBBase || obj->offset > pVia->videoRambytes ||
                obj->size > pVia->videoRambytes - obj->offset)
                return NULL;
            obj->ptr = (pVia->FBBase + obj->offset);
            break;
        default:
            obj->ptr = NULL;
            break;
        }
    }
    return obj->ptr;
}

void
drm_bo_unmap(ScrnInfoPtr pScrn, struct buffer_object *obj)
{
    VIAPtr pVia = VIAPTR(pScrn);

    if (!obj || !obj->ptr) return;
    if (pVia->directRenderingType == DRI_2) {
        munmap(obj->ptr, obj->size);
    }

    obj->ptr = NULL;
}

void
drm_bo_free(ScrnInfoPtr pScrn, struct buffer_object *obj)
{
    VIAPtr pVia = VIAPTR(pScrn);

    if (obj) {
        if (obj->native_claimed && (obj->native_front || pVia->directRenderingType!=DRI_1)) {
            if (!viaNativeBoRelease(pScrn,obj)) return;
            obj->native_claimed=FALSE;
        } else if (obj->native_claimed && !viaNativeBoIdle(pScrn)) return;
        drm_bo_unmap(pScrn, obj);
        DEBUG(ErrorF("Freed %lu (pool %d)\n", obj->offset, obj->domain));
        if (obj->native_front) { pVia->native_bo_frees++; free(obj); return; }
        switch (obj->domain) {
        case TTM_PL_FLAG_VRAM:
        case TTM_PL_FLAG_TT:
            if (pVia->directRenderingType == DRI_NONE) {
                FBLinearPtr linear = (FBLinearPtr) obj->handle;

                xf86FreeOffscreenLinear(linear);
#ifdef HAVE_DRI
            } else if (pVia->directRenderingType == DRI_1) {
                drm_via_mem_t drm;

                if (!obj->native_allocator_released) {
                drm.index = obj->handle;
                if (drmCommandWrite(pVia->drmmode.fd, DRM_VIA_FREEMEM,
                                    &drm, sizeof(drm_via_mem_t)) < 0)
                {
                    if (xddx_current && !xddx_current->fault)
                        xddx_current->fault="openchrome_bo_free_failed";
                    pVia->native_vt_failed=TRUE;
                    return;
                }
                obj->native_allocator_released=TRUE;
                }
            } else  if (pVia->directRenderingType == DRI_2) {
                struct drm_gem_close close;

                close.handle = obj->handle;
                if (drmIoctl(pVia->drmmode.fd, DRM_IOCTL_GEM_CLOSE, &close) < 0)
                {
                    if (xddx_current && !xddx_current->fault)
                        xddx_current->fault="openchrome_bo_free_failed";
                    pVia->native_vt_failed=TRUE;
                    return;
                }
#endif
            }
            break;

        default:
            break;
        }
        if (obj->native_claimed) {
            if (!viaNativeBoRelease(pScrn,obj)) return;
            obj->native_claimed=FALSE;
        }
        pVia->native_bo_frees++;
        free(obj);
    }
}

Bool
drm_bo_manager_init(ScrnInfoPtr pScrn)
{
    VIAPtr pVia = VIAPTR(pScrn);
    Bool ret = TRUE;

#ifndef HAVE_DRI
    if (pVia->directRenderingType != DRI_NONE) return FALSE;
#endif
    if (pVia->directRenderingType == DRI_2)
        return ret;
    ret = umsCreate(pScrn);
#ifdef HAVE_DRI
    if (pVia->directRenderingType == DRI_1)
        ret = VIADRIKernelInit(pScrn);
#endif
    return ret;
}
