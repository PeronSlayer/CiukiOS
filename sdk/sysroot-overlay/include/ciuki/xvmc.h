/* Authenticated copied XvMC application channel. SPDX-License-Identifier: MIT */
#ifndef CIUKI_SDK_XVMC_H
#define CIUKI_SDK_XVMC_H
#include <ciuki/abi.h>
/* fd is /dev/dri/card0; channel supplies the live display token/generation,
 * drawable dimensions and colour format. No raw device map is returned.
 * A refused close leaves channel intact for retry. close ends the logical
 * channel; the caller retains ownership of fd. Native errno convention.
 *
 * Request field roles (all object names belong to this logical channel):
 * CREATE_CONTEXT: format=surface type, width/height, flags=original flags,
 *   src_x/src_y=adaptor/port. object must be zero and receives the new name.
 * CREATE_SURFACE/SUBPICTURE: context=parent, object zero/out; subpictures
 *   also supply format and width/height. DESTROY selects object by type.
 * DECODE: object=target, past/future=reference surfaces, count=slice count;
 *   payload is ciuki_xvmc_mpeg, count ciuki_xvmc_slice records, then data.
 * MATRIX: context and one ciuki_xvmc_matrix payload.
 * CLEAR: object=subpicture, destination rectangle, flags=fill colour.
 * COMPOSITE: object=subpicture; payload=image bytes; format, width/height
 *   describe that image, flags=byte pitch, source rectangle/destination x/y.
 * PALETTE: object=subpicture, payload=16 three-byte YUV palette entries.
 * BLEND: object=destination surface, past=subpicture (zero removes it),
 *   future=optional source surface; source rectangle is the subpicture's,
 *   destination rectangle is the surface's. Source zero uses Blend1.
 * PRESENT/HIDE: object=surface, past=associated subpicture or zero;
 *   PRESENT supplies source/destination rectangles and original field flags.
 * STATUS: object=child, format=0 surface/1 subpicture; result=status bits.
 * ATTRIBUTES: context, payload capacity for six ciuki_xvmc_attribute records;
 *   count receives the number copied. SET/GET_ATTRIBUTE: context, flags=atom,
 *   result=value in/out. COPY: object=child, count=0 surface/1 subpicture,
 *   flags=logical byte offset, format=0 read/1 write, payload=bytes.
 * Discovery returns complete padded videoproto 2.3.2 replies, selecting the
 *   adaptor/port with src_x/src_y; LIST_SUBPICTURES also supplies format.
 * bytes always equals payload extent. No payload address is retained. */
int ciuki_xvmc_open(int fd, struct ciuki_w32_render3d_args *channel, struct ciuki_drm_info *);
int ciuki_xvmc_call(int fd, const struct ciuki_w32_render3d_args *channel,
                    struct ciuki_drm_xvmc *, void *payload);
int ciuki_xvmc_close(int fd, struct ciuki_w32_render3d_args *channel);
#endif
