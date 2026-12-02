#!/usr/bin/env python3
"""Exact-match UMS/no-X-DRI compilation views; upstream is never modified."""
from pathlib import Path
import hashlib
import json
import re
import sys

ROOT = Path(__file__).resolve().parent.parent
SRC = ROOT / 'upstream/src'
# These references to X DRI members are outside upstream's XF86DRI guards.
# The corresponding functionality cannot run in the no-X-DRI build.
PATCHES = [
('radeon_kms.c', '#include "shadow.h"', '#include "shadow.h"\n#include "radeon_shadow.h"'),
('radeon_kms.c', 'static void *\nradeonShadowWindow(', 'void *\nradeon_ddx_shadow_window('),
('radeon_kms.c', '''    return ((uint8_t *)info->front_bo->ptr + row * stride + offset);''',
 '''    if (!info->front_bo || !info->front_bo->ptr || stride <= 0 || row >= (CARD32)pScrn->virtualY ||
        offset >= (CARD32)stride || (uint64_t)row * stride + stride > info->front_bo->size) {
        *size = 0; FatalError("Shadow window out of bounds\\n"); return NULL;
    }
    *size = (CARD32)stride - offset;
    return ((uint8_t *)info->front_bo->ptr + row * stride + offset);'''),
('radeon_kms.c', '''		       radeonShadowWindow, 0, NULL))
	    return FALSE;''', '''		       radeon_ddx_shadow_window, 0, NULL))
	    return FALSE;
        if (!radeon_ddx_shadow_access(pScreen)) return FALSE;'''),
('radeon_kms.c', '''        if (info->r600_shadow_fb == TRUE) {
            if (radeon_bo_map(info->front_bo, 1)) {
                ErrorF("Failed to map cursor buffer memory\\n");
            }
        }''', '''        if (!info->front_bo) {
            ErrorF("Failed to allocate front buffer memory\\n"); return FALSE;
        }
        /* Shadow views exist only during each packed upload. */'''),
('drmmode_display.c', '''		if (radeon_bo_map(info->front_bo, 1))
			goto fail;
		fb_shadow = calloc(1, screen_size);''',
 '''                /* The registered shadow access pair maps per upload. */
		fb_shadow = calloc(1, screen_size);'''),
('drmmode_display.c', '\tuint32_t *output_ids;', '\tuint32_t *output_ids = NULL;'),
('drmmode_display.c', '\tif (radeon_bo_map(info->front_bo, 1))\n\t\treturn;\n\n\tmemset(info->front_bo->ptr, 0x00, info->front_bo->size);\n\tradeon_bo_unmap(info->front_bo);',
 '        if (radeon_bo_map(info->front_bo, 1)) {\n'
 '            FatalError("Front clear map failed\\n"); return;\n        }\n'
 '\tmemset(info->front_bo->ptr, 0x00, info->front_bo->size);\n'
 '        if (radeon_bo_unmap(info->front_bo)) FatalError("Front clear unmap failed\\n");'),
('drmmode_display.c', '\tdrmmode_copy_fb(pScrn, drmmode);',
 '\tdrmmode_copy_fb(pScrn, drmmode);\n        if (ciuki_radeon_faulted()) return FALSE;'),
('drmmode_display.c', '''			drmModeSetCrtc(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id,
				       0, 0, 0, NULL, 0, NULL);
			continue;''', '''                        if (drmModeSetCrtc(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id,
                                           0, 0, 0, NULL, 0, NULL)) return FALSE;
			continue;'''),
('drmmode_display.c', '\tBool ret = TRUE;\n\tint i;\n\tint fb_id;',
 '\tBool ret = FALSE;\n\tint i;\n\tint fb_id;'),
('drmmode_display.c', '\t\tcrtc->funcs->gamma_set(crtc, crtc->gamma_red, crtc->gamma_green,\n\t\t\t\t       crtc->gamma_blue, crtc->gamma_size);',
 '\t\tcrtc->funcs->gamma_set(crtc, crtc->gamma_red, crtc->gamma_green,\n\t\t\t\t       crtc->gamma_blue, crtc->gamma_size);\n'
 '                if (ciuki_radeon_faulted()) goto done;'),
('drmmode_display.c', '''		ret = drmModeSetCrtc(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id,
				     fb_id, x, y, output_ids, output_count, &kmode);
		if (ret)
			xf86DrvMsg(crtc->scrn->scrnIndex, X_ERROR,
				   "failed to set mode: %s", strerror(-ret));
		else
			ret = TRUE;''', '''                if (drmModeSetCrtc(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id,
                                     fb_id, x, y, output_ids, output_count, &kmode)) {
                    xf86DrvMsg(crtc->scrn->scrnIndex, X_ERROR,
                               "failed to set mode: %s", strerror(errno));
                    goto done;
                }
                ret = TRUE;'''),
('drmmode_display.c', '\t\t\toutput->funcs->dpms(output, DPMSModeOn);',
 '\t\t\toutput->funcs->dpms(output, DPMSModeOn);\n'
 '                        if (ciuki_radeon_faulted()) { ret = FALSE; goto done; }'),
('drmmode_display.c', 'done:\n\tif (!ret) {',
 'done:\n        free(output_ids);\n        if (ciuki_radeon_faulted()) ret = FALSE;\n\tif (!ret) {'),
('drmmode_display.c', '\tdrmModeCrtcSetGamma(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id,\n\t\t\t    size, red, green, blue);',
 '        if (!ciuki_radeon_faulted() &&\n'
 '            drmModeCrtcSetGamma(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, size, red, green, blue))\n'
 '            FatalError("CRTC gamma update failed\\n");'),
('drmmode_display.c', '\tdrmModeConnectorSetProperty(drmmode->fd, koutput->connector_id,\n\t\t\t\t    drmmode_output->dpms_enum_id, mode);',
 '        if (!ciuki_radeon_faulted() &&\n'
 '            drmModeConnectorSetProperty(drmmode->fd, koutput->connector_id,\n'
 '                                       drmmode_output->dpms_enum_id, mode))\n'
 '            FatalError("Connector DPMS update failed\\n");'),
('radeon_dri2.c', '#include <sys/stat.h>', '/* Unused POSIX stat header; native DRM has no host device files. */'),
('radeon_dri2.c', '    if (!driver_priv ||\n\t(radeon_gem_get_kernel_name(driver_priv->bo, &buffers->name) != 0))',
 '    if (!driver_priv || !driver_priv->bo ||\n\t(radeon_gem_get_kernel_name(driver_priv->bo, &buffers->name) != 0))'),
('radeon_dri2.c', '    gc = GetScratchGC(dst_drawable->depth, pScreen);',
 '    gc = GetScratchGC(dst_drawable->depth, pScreen);\n    if (!gc) { FatalError("DRI2 scratch GC unavailable\\n"); return; }'),
('radeon_dri2.c', '    REGION_COPY(pScreen, copy_clip, region);',
 '    if (!copy_clip || !REGION_COPY(pScreen, copy_clip, region)) {\n        if (copy_clip) REGION_DESTROY(pScreen, copy_clip);\n        FreeScratchGC(gc); FatalError("DRI2 clip allocation failed\\n"); return;\n    }'),
('radeon_dri2.c', '\t\tif (exa_priv && exa_priv->bo)\n\t\t    radeon_bo_wait(exa_priv->bo);',
 '\t\tif (exa_priv && exa_priv->bo)\n                    if (radeon_bo_wait(exa_priv->bo)) {\n                        FreeScratchGC(gc); FatalError("DRI2 front buffer wait failed\\n"); return;\n                    }'),
('radeon_kms.c', '    radeon_cs_emit(info->cs);',
 '    if (radeon_cs_emit(info->cs)) {\n        FatalError("DDX command submission failed\\n"); return;\n    }'),
('radeon_kms.c', '    if (ret)\n\tErrorF("Unable to retrieve master\\n");',
 '    if (ret) {\n        ErrorF("Unable to retrieve master\\n"); return FALSE;\n    }'),
('radeon_kms.c', '    drmDropMaster(info->dri->drmFD);\n\n#ifdef HAVE_FREE_SHADOW',
 '    /* Cursor ioctls require master on Linux 6.1. Hide before dropping it. */\n'
 '    xf86_hide_cursors(pScrn);\n    if (ciuki_radeon_faulted()) return;\n'
 '    if (drmDropMaster(info->dri->drmFD)) {\n'
 '        FatalError("DRM master release failed\\n"); return;\n    }\n\n#ifdef HAVE_FREE_SHADOW'),
('radeon_kms.c', '    xf86_hide_cursors (pScrn);',
 '    /* Cursors were hidden while this file still held master. */'),
('radeon_kms.c', '''                if (radeon_bo_map(info->cursor_bo[c], 1)) {
                    ErrorF("Failed to map cursor buffer memory\\n");
                }

''', '''                /* Native TTM views cannot follow a later KMS migration.
                 * Map only inside drmmode_load_cursor_argb's upload. */
'''),
('drmmode_display.c', '''	/* cursor should be mapped already */
	ptr = (uint32_t *)(drmmode_crtc->cursor_bo->ptr);''', '''	/* A native kernel view is valid only for this serialized upload. */
        if (ciuki_radeon_faulted()) return;
        if (!drmmode_crtc->cursor_bo || drmmode_crtc->cursor_bo->size < 64 * 64 * 4 || !image ||
            radeon_bo_map(drmmode_crtc->cursor_bo, 1)) {
            FatalError("Cursor upload map failed\\n"); return;
        }
	ptr = (uint32_t *)(drmmode_crtc->cursor_bo->ptr);'''),
('drmmode_display.c', '''	for (i = 0; i < 64 * 64; i++)
		ptr[i] = cpu_to_le32(image[i]);''', '''	for (i = 0; i < 64 * 64; i++)
		ptr[i] = cpu_to_le32(image[i]);
        if (radeon_bo_unmap(drmmode_crtc->cursor_bo))
            FatalError("Cursor upload unmap failed\\n");'''),
('drmmode_display.c', '\tdrmModeMoveCursor(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, x, y);',
 '        if (!ciuki_radeon_faulted() &&\n'
 '            drmModeMoveCursor(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, x, y))\n'
 '            FatalError("Cursor move failed\\n");'),
('drmmode_display.c', '\tdrmModeSetCursor(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, 0, 64, 64);',
 '        if (!ciuki_radeon_faulted() &&\n'
 '            drmModeSetCursor(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, 0, 64, 64))\n'
 '            FatalError("Cursor hide failed\\n");'),
('drmmode_display.c', '\tdrmModeSetCursor(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, handle, 64, 64);',
 '        if (!ciuki_radeon_faulted() &&\n'
 '            drmModeSetCursor(drmmode->fd, drmmode_crtc->mode_crtc->crtc_id, handle, 64, 64))\n'
 '            FatalError("Cursor show failed\\n");'),
('drmmode_display.c', '#include <sys/ioctl.h>', '#include "xddx_events.h" /* native descriptor tokens */'),
('drmmode_display.c', 'fd_set *read_mask = p;', 'struct xddx_fd_set *read_mask = p;'),
('drmmode_display.c', 'FD_ISSET(drmmode->fd, read_mask)', 'xddx_fd_isset(drmmode->fd, read_mask)'),
('drmmode_display.c', '\t\tdrmHandleEvent(drmmode->fd, &drmmode->event_context);',
 '        if (drmHandleEvent(drmmode->fd, &drmmode->event_context) &&\n'
 '            errno != EAGAIN && errno != EINTR)\n'
 '            FatalError("DRM event dispatch failed\\n");'),
('drmmode_display.c', '\t\tRegisterBlockAndWakeupHandlers((BlockHandlerProcPtr)NoopDDA,\n\t\t\t\tdrm_wakeup_handler, drmmode);',
 '\t\tif (!RegisterBlockAndWakeupHandlers(xddx_noop_block,\n\t\t\t\tdrm_wakeup_handler, drmmode)) {\n                    RemoveGeneralSocket(drmmode->fd);\n                    FatalError("DRM wakeup registration failed\\n"); return;\n                }'),
('drmmode_display.c', 'ioctl(drmmode->fd, DRM_IOCTL_GEM_FLINK, &flink)', 'drmIoctl(drmmode->fd, DRM_IOCTL_GEM_FLINK, &flink)'),
('drmmode_display.c', 'strdup(kmode->name)', 'xstrdup(kmode->name)'),
('radeon_exa.c', '#include "radeon_exa_funcs.c"', '#include "radeon_exa_funcs.c" /* checked included-C view */', 2),
('radeon_exa_funcs.c', '\tfree(info->accel_state->exa);\n\treturn FALSE;',
 '\tfree(info->accel_state->exa);\n        info->accel_state->exa = NULL;\n\treturn FALSE;'),
('radeon_exa_shared.c', 'PixmapPtr pPix = pScreen->CreatePixmap(pScreen, 1, 1, 32, 0);',
 'PixmapPtr pPix = pScreen->CreatePixmap(pScreen, 1, 1, 32, 0);\n    if (!pPix) return NULL;'),
('legacy_crtc.c', '#include <sys/ioctl.h>', '/* Native DRM uses the libdrm entry point, never a host ioctl. */'),
('legacy_crtc.c', '    ioctl(info->dri->drmFD, DRM_IOCTL_MODESET_CTL, &modeset);',
 '    drmIoctl(info->dri->drmFD, DRM_IOCTL_MODESET_CTL, &modeset);'),
('radeon_dri.c', 'busId = malloc(64);', 'busId = malloc(64);\n        if (!busId) return FALSE;'),
('radeon_dri.c', '    /* Low level DRM open */', '    if (!busId) return FALSE;\n    /* Low level DRM open */'),
('radeon_dri.c', 'pDRIInfo->busIdString            = malloc(64);',
 'pDRIInfo->busIdString            = malloc(64);\n        if (!pDRIInfo->busIdString) { DRIDestroyInfoRec(pDRIInfo); info->dri->pDRIInfo = NULL; return FALSE; }'),
('radeon_dri.c', '    pDRIInfo->ddxDriverMajorVersion      = info->allowColorTiling ? 5 : 4;',
 '    if (!pDRIInfo->busIdString) { DRIDestroyInfoRec(pDRIInfo); info->dri->pDRIInfo = NULL; return FALSE; }\n    pDRIInfo->ddxDriverMajorVersion      = info->allowColorTiling ? 5 : 4;'),
('radeon_dri.c', 'ErrorF("Data does not fit in SAREA\\n");',
 'ErrorF("Data does not fit in SAREA\\n");\n        DRIDestroyInfoRec(pDRIInfo); info->dri->pDRIInfo = NULL;'),
('radeon_dri.c', '\tpDRIInfo = NULL;\n\treturn FALSE;',
 '\tpDRIInfo = NULL;\n        info->dri->pDRIInfo = NULL;\n\treturn FALSE;'),
('radeon_video.c',
    '    if(!xf86XvMCScreenInit(pScreen, 1, &xvmcAdaptor))\n\t\txf86DrvMsg(pScrn->scrnIndex, X_ERROR, "[XvMC] Failed to initialize extension.\\n");',
    '    if(!xf86XvMCScreenInit(pScreen, 1, &xvmcAdaptor)) {\n\t\txf86DrvMsg(pScrn->scrnIndex, X_ERROR, "[XvMC] Failed to initialize extension.\\n");\n        xf86XvMCDestroyAdaptorRec(xvmcAdaptor);\n    }'),
('theatre.c', 'RTREGMAP RT_RegMap[regRT_MAX_REGS]=', 'static RTREGMAP RT_RegMap[regRT_MAX_REGS]='),
 ('theatre.c', 'uint32_t RT_RegDef[regRT_MAX_REGS]=', 'static uint32_t RT_RegDef[regRT_MAX_REGS]='),
 ('theatre.c', '} a;', '};'),
 ('theatre200.c',
  'RTREGMAP RT_RegMap[regRT_MAX_REGS]=',
  'static RTREGMAP RT_RegMap[regRT_MAX_REGS]='),
 ('theatre200.c',
  'uint32_t RT_RegDef[regRT_MAX_REGS]=',
  'static uint32_t RT_RegDef[regRT_MAX_REGS]='),
 ('theatre200.c', '} a;', '};'),
 ('theatre200.c',
  '\tint i;\n\n\tif (micro_path == NULL)',
  '\tint i;\n    unsigned total_bytes = 0;\n\n\tif (micro_path == NULL)',
  1),
 ('theatre200.c',
  'if (microc_headp->num_seg == 0)',
  'if (microc_headp->num_seg == 0 || microc_headp->num_seg > 64)',
  2),
 ('theatre200.c',
  'curr_seg = (struct rt200_microc_seg*)malloc(sizeof(struct rt200_microc_seg));',
  'curr_seg = (struct rt200_microc_seg*)calloc(1, sizeof(struct rt200_microc_seg));',
  2),
 ('theatre200.c',
  '\t\t\tif (curr_seg == NULL)\n'
  '\t\t\t{\n'
  '\t\t\t\tERROR_0("Cannot allocate memory\\n");\n'
  '\t\t\t\tgoto fail_exit;\n'
  '\t\t\t}',
  '\t\t\tif (curr_seg == NULL)\n'
  '\t\t\t{\n'
  '\t\t\t\tERROR_0("Cannot allocate memory\\n");\n'
  '\t\t\t\tgoto fail_exit;\n'
  '\t\t\t}\n'
  '            if (prev_seg) prev_seg->next = curr_seg;\n'
  '            else seg_list = curr_seg;\n'
  '            prev_seg = curr_seg;',
  2),
 ('theatre200.c',
  '\t\t\tif (seg_list)\n'
  '\t\t\t{\n'
  '\t\t\t\tprev_seg->next = curr_seg;\n'
  '\t\t\t\tcurr_seg->next = NULL;\n'
  '\t\t\t\tprev_seg = curr_seg;\n'
  '\t\t\t}\n'
  '\t\t\telse\n'
  '\t\t\t\tseg_list = prev_seg = curr_seg;',
  '            /* Already linked for failure cleanup. */',
  1),
 ('theatre200.c',
  '\t\t\tif (seg_list)\n'
  '\t\t\t{\n'
  '\t\t\t\tcurr_seg->next = NULL;\n'
  '\t\t\t\tprev_seg->next = curr_seg;\n'
  '\t\t\t\tprev_seg = curr_seg;\n'
  '\t\t\t}\n'
  '\t\t\telse\n'
  '\t\t\t\tseg_list = prev_seg = curr_seg;',
  '            /* Already linked for failure cleanup. */',
  1),
 ('theatre200.c',
  'curr_seg->data = (unsigned char*)malloc(curr_seg->num_bytes);',
  'if (!curr_seg->num_bytes || curr_seg->num_bytes > 1048576u - total_bytes ||\n'
  '                (!strcmp(micro_type, "ASCII") && (curr_seg->num_bytes & 3))) goto fail_exit;\n'
  '            total_bytes += curr_seg->num_bytes;\n'
  '            curr_seg->data = (unsigned char*)malloc(curr_seg->num_bytes);',
  2),
 ('theatre200.c',
  'ERROR("File type %s unknown\\n", micro_type);',
  'ERROR("File type %s unknown\\n", micro_type);\n        goto fail_exit;',
  1),
 ('theatre200.c',
  '   if(t->theatre_num<0)return FALSE;\n'
  '   return t->VIP->fifo_read(t->VIP, ((t->theatre_num & 0x3)<<14) | fifo,1, (uint8_t *) data);',
  '   *data = 0;\n'
  '   if(t->theatre_num<0 || ciuki_radeon_faulted()) return FALSE;\n'
  '   if (!t->VIP->fifo_read || !t->VIP->fifo_read(t->VIP, ((t->theatre_num & 0x3)<<14) | '
  'fifo,1,data)) {\n'
  '       FatalError("Theatre VIP FIFO read failed\\n"); return FALSE;\n'
  '   }\n'
  '   return TRUE;',
  1),
 ('theatre200.c',
  '   if(t->theatre_num<0)return FALSE;\n'
  '   return t->VIP->fifo_write(t->VIP,((t->theatre_num & 0x03)<<14) | fifo,count, (uint8_t '
  '*)buffer);',
  '   if(t->theatre_num<0 || ciuki_radeon_faulted()) return FALSE;\n'
  '   if (!t->VIP->fifo_write || !t->VIP->fifo_write(t->VIP,((t->theatre_num & 0x03)<<14) | '
  'fifo,count,buffer)) {\n'
  '       FatalError("Theatre VIP FIFO write failed\\n"); return FALSE;\n'
  '   }\n'
  '   return TRUE;',
  1),
 ('radeon_modes.c',
  '\tif (sscanf(ppModeName[i], "%dx%d", &width, &height) != 2) continue;',
  '\tif (xddx_scan_integers(ppModeName[i], "%dx%d", &width, &height) != 2) continue;'),
 ('legacy_output.c',
  '\tif (sscanf (s, "%dx%d", &native_mode->PanelXRes, &native_mode->PanelYRes) != 2) {',
  '\tif (xddx_scan_integers (s, "%dx%d", &native_mode->PanelXRes, &native_mode->PanelYRes) != 2) {'),
 ('radeon_output.c',
  '\tif (sscanf(optstr, "%u,%u,%u,%u,%u,%u,%u,%u",',
  '\tif (xddx_scan_integers(optstr, "%u,%u,%u,%u,%u,%u,%u,%u",'),
 ('radeon_output.c',
  'unsigned char* edid = xnfcalloc(128, 1);',
  'unsigned char* edid = xnfcalloc(128, 1);\n        if (!edid) return;'),
 ('radeon_output.c',
  'fd = open (outputEDID, O_RDONLY);',
  'fd = xddx_file_open(outputEDID, O_RDONLY);'),
 ('radeon_output.c',
  '\t\tread(fd, edid, 128);\n\t\tclose(fd);\n\t\tif (edid[1] == 0xff) {',
  '                long got = xddx_file_read(fd, edid, 128);\n'
  '                xddx_file_close(fd);\n'
  '                unsigned sum = 0;\n'
  '                for (unsigned k = 0; k < 128; k++) sum += edid[k];\n'
  '                static const unsigned char magic[8] = {0,255,255,255,255,255,255,0};\n'
  '                if (got == 128 && !(sum & 255) && !memcmp(edid, magic, 8)) {'),
 ('radeon_output.c',
  'radeon_output->custom_edid = TRUE;',
  'radeon_output->custom_edid = radeon_output->custom_mon != NULL;\n'
  '                    if (!radeon_output->custom_mon) { xfree(edid); return; }'),
 ('radeon_output.c',
  '    }\n}\n\n\nstatic RADEONMonitorType\nradeon_ddc_connected',
  '        if (!radeon_output->custom_edid) xfree(edid);\n'
  '    }\n'
  '}\n'
  '\n'
  '\n'
  'static RADEONMonitorType\n'
  'radeon_ddc_connected'),
 ('radeon_output.c',
  'FILE *f = fopen ("/proc/acpi/button/lid/LID/state", "r");',
  'struct xddx_file *f = xddx_fopen("/proc/acpi/button/lid/LID/state", "r");'),
 ('radeon_output.c',
  'while (fgets(lidline, sizeof lidline, f))',
  'while (xddx_fgets(lidline, sizeof lidline, f))'),
 ('radeon_output.c',
  '\t\t    fclose(f);\n\t\t    ErrorF("proc lid open',
  '\t\t    xddx_fclose(f);\n\t\t    ErrorF("proc lid open'),
 ('radeon_output.c',
  '\t\t    fclose(f);\n\t\t    ErrorF("proc lid closed',
  '\t\t    xddx_fclose(f);\n\t\t    ErrorF("proc lid closed'),
 ('radeon_output.c', '\tfclose(f);', '\txddx_fclose(f);'),
 ('theatre.c',
  '#include "config.h"',
  '#include "config.h"\n#include <math.h>\n#include <stdio.h>\n#define usleep xddx_usleep'),
 ('theatre.c',
  '   if(t->theatre_num<0)return FALSE;\n'
  '   return t->VIP->read(t->VIP, ((t->theatre_num & 0x3)<<14) | reg,4, (uint8_t *) data);',
  '   *data = 0;\n'
  '   if(t->theatre_num<0 || ciuki_radeon_faulted()) return FALSE;\n'
  '   if (!t->VIP->read(t->VIP, ((t->theatre_num & 0x3)<<14) | reg,4, (uint8_t *)data)) {\n'
  '       FatalError("Theatre VIP read failed\\n"); return FALSE;\n'
  '   }\n'
  '   return TRUE;'),
 ('theatre.c',
  '   if(t->theatre_num<0)return FALSE;\n'
  '   return t->VIP->write(t->VIP,((t->theatre_num & 0x03)<<14) | reg,4, (uint8_t *) &data);',
  '   if(t->theatre_num<0 || ciuki_radeon_faulted()) return FALSE;\n'
  '   if (!t->VIP->write(t->VIP,((t->theatre_num & 0x03)<<14) | reg,4, (uint8_t *)&data)) {\n'
  '       FatalError("Theatre VIP write failed\\n"); return FALSE;\n'
  '   }\n'
  '   return TRUE;'),
 ('theatre200.c',
  '\n#include "config.h"',
  '\n#include "config.h"\n#include <math.h>\n#include <stdio.h>\n#define usleep xddx_usleep'),
 ('theatre200.c',
  '   if(t->theatre_num<0)return FALSE;\n'
  '   return t->VIP->read(t->VIP, ((t->theatre_num & 0x3)<<14) | reg,4, (uint8_t *) data);',
  '   *data = 0;\n'
  '   if(t->theatre_num<0 || ciuki_radeon_faulted()) return FALSE;\n'
  '   if (!t->VIP->read(t->VIP, ((t->theatre_num & 0x3)<<14) | reg,4, (uint8_t *)data)) {\n'
  '       FatalError("Theatre VIP read failed\\n"); return FALSE;\n'
  '   }\n'
  '   return TRUE;'),
 ('theatre200.c',
  '   if(t->theatre_num<0)return FALSE;\n'
  '   return t->VIP->write(t->VIP,((t->theatre_num & 0x03)<<14) | reg,4, (uint8_t *) &data);',
  '   if(t->theatre_num<0 || ciuki_radeon_faulted()) return FALSE;\n'
  '   if (!t->VIP->write(t->VIP,((t->theatre_num & 0x03)<<14) | reg,4, (uint8_t *)&data)) {\n'
  '       FatalError("Theatre VIP write failed\\n"); return FALSE;\n'
  '   }\n'
  '   return TRUE;'),
 ('theatre_detect.c',
  '   t = calloc(1,sizeof(TheatreRec));',
  '   t = calloc(1,sizeof(TheatreRec));\n   if (!t) return NULL;'),
 ('theatre_detect.c',
  '   b->ioctl(b,GB_IOCTL_GET_TYPE,20,s);',
  '   memset(s, 0, sizeof(s));\n'
  '   if (!b->ioctl(b,GB_IOCTL_GET_TYPE,20,s)) return NULL;\n'
  '   s[sizeof(s)-1] = 0;'),
 ('theatre200.c', '\tFILE* file;', '\tstruct xddx_file *file;'),
 ('theatre200.c', '#include "theatre200.h"', '#include "theatre200.h"\n#define fopen xddx_fopen'),
 ('theatre200.c', '#define fopen xddx_fopen', '#define fopen xddx_fopen\n#define fread xddx_fread'),
 ('theatre200.c', '#define fread xddx_fread', '#define fread xddx_fread\n#define fgets xddx_fgets'),
 ('theatre200.c',
  '#define fgets xddx_fgets',
  '#define fgets xddx_fgets\n#define fclose xddx_fclose'),
 ('theatre200.c',
  '#define fclose xddx_fclose',
  '#define fclose xddx_fclose\n#define strtoul xddx_strtoul'),
 ('theatre200.c',
  'while((!(data & VIP_INT_CNTL__FB_INT0)) /*&& (i++ < 10000)*/)\n'
  '\t\tRT_regr(VIP_INT_CNTL, &data);',
  'while (!(data & VIP_INT_CNTL__FB_INT0) && i++ < 10000 && !ciuki_radeon_faulted())\n'
  '        RT_regr(VIP_INT_CNTL, &data);\n'
  '    if (!(data & VIP_INT_CNTL__FB_INT0) || ciuki_radeon_faulted()) {\n'
  '        FatalError("Theatre DSP timeout\\n"); return 0;\n'
  '    }'),
 ('radeon_atombios.c',
  '    AtomBiosResult ret = ATOM_FAILED;',
  '    if (id == ATOMBIOS_EXEC && ciuki_radeon_faulted()) return ATOM_FAILED;\n'
  '    AtomBiosResult ret = ATOM_FAILED;'),
 ('atombios_crtc.c',
  '\tatombios_crtc_set_dcpll(crtc);',
  '\tatombios_crtc_set_dcpll(crtc);\n    if (ciuki_radeon_faulted()) return;'),
 ('atombios_crtc.c',
  '    atombios_crtc_set_pll(crtc, adjusted_mode);',
  '    atombios_crtc_set_pll(crtc, adjusted_mode);\n    if (ciuki_radeon_faulted()) return;'),
 ('atombios_output.c',
  '    atombios_set_output_crtc_source(output);',
  '    atombios_set_output_crtc_source(output);\n    if (ciuki_radeon_faulted()) return;'),
 ('atombios_output.c',
  '\tatombios_output_digital_setup(output, PANEL_ENCODER_ACTION_ENABLE);',
  '\tatombios_output_digital_setup(output, PANEL_ENCODER_ACTION_ENABLE);\n'
  '        if (ciuki_radeon_faulted()) return;'),
 ('legacy_crtc.c',
  '#include "radeon.h"',
  '#include "radeon.h"\nextern int ciuki_radeon_wait_pll(ScrnInfoPtr, unsigned, uint32_t);'),
 ('legacy_crtc.c', 'static void\nRADEONPLLWriteUpdate', 'static Bool\nRADEONPLLWriteUpdate'),
 ('legacy_crtc.c', 'static void\nRADEONPLL2WriteUpdate', 'static Bool\nRADEONPLL2WriteUpdate'),
 ('legacy_crtc.c',
  '    while (INPLL(pScrn, RADEON_PPLL_REF_DIV) & RADEON_PPLL_ATOMIC_UPDATE_R);',
  '    if (!ciuki_radeon_wait_pll(pScrn, RADEON_PPLL_REF_DIV, RADEON_PPLL_ATOMIC_UPDATE_R)) return '
  'FALSE;'),
 ('legacy_crtc.c',
  '    while (INPLL(pScrn, RADEON_P2PLL_REF_DIV) & RADEON_P2PLL_ATOMIC_UPDATE_R);',
  '    if (!ciuki_radeon_wait_pll(pScrn, RADEON_P2PLL_REF_DIV, RADEON_P2PLL_ATOMIC_UPDATE_R)) '
  'return FALSE;'),
 ('legacy_crtc.c',
  '    ~(RADEON_PPLL_ATOMIC_UPDATE_W));\n}',
  '    ~(RADEON_PPLL_ATOMIC_UPDATE_W));\n    return TRUE;\n}'),
 ('legacy_crtc.c',
  '    ~(RADEON_P2PLL_ATOMIC_UPDATE_W));\n}',
  '    ~(RADEON_P2PLL_ATOMIC_UPDATE_W));\n    return TRUE;\n}'),
 ('legacy_crtc.c',
  '    RADEONPLLWriteUpdate(pScrn);',
  '    if (!RADEONPLLWriteUpdate(pScrn)) return;'),
 ('legacy_crtc.c',
  '    RADEONPLL2WriteUpdate(pScrn);',
  '    if (!RADEONPLL2WriteUpdate(pScrn)) return;'),
 ('radeon_accel.c',
  'void RADEONCopySwap(uint8_t *dst, uint8_t *src, unsigned int size, int swap)\n',
  '#endif /* XF86DRI: CPU byte-swap helper is also used by UMS Xv */\n'
  '\n'
  'void RADEONCopySwap(uint8_t *dst, uint8_t *src, unsigned int size, int swap)\n'),
 ('radeon_accel.c',
  '/* Copies a single pass worth of data for a hostdata blit set up by\n',
  '#ifdef XF86DRI\n/* Copies a single pass worth of data for a hostdata blit set up by\n'),
 ('radeon_textured_video.c',
  '    if (info->DMAForXv) {\n',
  '#ifdef XF86DRI\n    if (info->DMAForXv) {\n'),
 ('radeon_textured_video.c',
  '    } else {\n\tif (srcPitch == dstPitch)\n',
  '    } else\n#endif\n    {\n\tif (srcPitch == dstPitch)\n'),
 ('radeon_textured_video.c',
  '#include "radeon_textured_videofuncs.c"\n\n#undef ACCEL_MMIO',
  'extern uint32_t radeonGetPixmapOffset(PixmapPtr);\n'
  '#include "radeon_textured_videofuncs.c"\n'
  '\n'
  '#undef ACCEL_MMIO'),
 ('radeon_driver.c', '    if (info->cp) {\n', '#ifdef XF86DRI\n    if (info->cp) {\n'),
 ('radeon_driver.c',
  '    if (info->accel_state) {\n',
  '#endif /* XF86DRI */\n    if (info->accel_state) {\n'),
 ('radeon_driver.c',
  '    if (!info->directRenderingEnabled) {\n',
  '#ifdef XF86DRI\n    if (!info->directRenderingEnabled)\n#endif\n    {\n'),
 ('radeon_accel.c',
  'static int RADEONDRMGetNumPipes(ScrnInfoPtr pScrn, int *num_pipes)\n',
  '#ifdef XF86DRI\nstatic int RADEONDRMGetNumPipes(ScrnInfoPtr pScrn, int *num_pipes)\n'),
 ('radeon_accel.c',
  '/* Initialize the acceleration hardware */\n',
  '#endif /* XF86DRI: RADEONDRMGetNumPipes */\n\n/* Initialize the acceleration hardware */\n'),
 ('radeon_accel.c',
  '        return (info->cp->indirectBuffer->total - info->cp->indirectBuffer->used) / '
  '(int)sizeof(uint32_t);',
  '#ifdef XF86DRI\n'
  '        return (info->cp->indirectBuffer->total - info->cp->indirectBuffer->used) / '
  '(int)sizeof(uint32_t);\n'
  '#else\n'
  '        return 0; /* no X DRI command buffer */\n'
  '#endif'),
 ('radeon_crtc.c',
  '    if (((info->ChipFamily >= CHIP_FAMILY_R600) && !info->directRenderingEnabled) ||\n',
  '#ifdef XF86DRI\n'
  '    if (((info->ChipFamily >= CHIP_FAMILY_R600) && !info->directRenderingEnabled) ||\n'
  '#else\n'
  '    if ((info->ChipFamily >= CHIP_FAMILY_R600) ||\n'
  '#endif\n'),
 ('radeon_pm.c',
  '    if (info->cardType == CARD_PCIE)\n\tRADEONSetPCIELanes(pScrn, info->pm.mode[i].pcie_lanes);',
  '#ifdef XF86DRI\n'
  '    if (info->cardType == CARD_PCIE)\n'
  '\tRADEONSetPCIELanes(pScrn, info->pm.mode[i].pcie_lanes);\n'
  '#endif'),
 ('radeon_atombios.c',
  'uint8_t *temp = &Record->sucI2cId;',
  'uint8_t *temp = (uint8_t *)&Record->sucI2cId;')]

PATCHES.extend([('radeon_output.c',
  'char *EDIDlist = (char *)xf86GetOptValString(info->Options, OPTION_CUSTOM_EDID);',
  'const char *edid_option = xf86GetOptValString(info->Options, OPTION_CUSTOM_EDID);\n'
  '    char *EDIDlist = edid_option ? xstrdup(edid_option) : NULL;'),
 ('radeon_output.c',
  '        if (!edid) return;',
  '        if (!edid) { xfree(EDIDlist); return; }'),
 ('radeon_output.c',
  'if (!radeon_output->custom_mon) { xfree(edid); return; }',
  'if (!radeon_output->custom_mon) { xfree(edid); xfree(EDIDlist); return; }'),
 ('radeon_output.c',
  '        if (!radeon_output->custom_edid) xfree(edid);',
  '        if (!radeon_output->custom_edid) xfree(edid);\n        xfree(EDIDlist);')])

PATCHES.extend([('radeon_bios.c',
  'mon = xf86InterpretEDID(output->scrn->scrnIndex, edid);',
  'mon = xddx_edid_copy(output->scrn->scrnIndex, edid, sizeof(edid));'),
 ('radeon_atombios.c',
  'mon = xf86InterpretEDID(output->scrn->scrnIndex, edid);',
  'mon = xddx_edid_copy(output->scrn->scrnIndex, edid, ATOM_EDID_RAW_DATASIZE);'),
 ('radeon_output.c',
  '\tMonInfo = xnfcalloc(sizeof(xf86Monitor), 1);\n\t*MonInfo = *radeon_output->custom_mon;',
  '\tMonInfo = xddx_edid_clone(radeon_output->custom_mon);\n        if (!MonInfo) return MT_NONE;'),
 ('radeon_output.c',
  '    radeon_output->custom_edid = FALSE;\n    radeon_output->custom_mon = NULL;',
  '    if (radeon_output->custom_mon) {\n'
  '        xfree(radeon_output->custom_mon->rawData); xfree(radeon_output->custom_mon);\n'
  '    }\n'
  '    radeon_output->custom_edid = FALSE;\n'
  '    radeon_output->custom_mon = NULL;'),
 ('radeon_output.c',
  '    if (output->driver_private)\n        free(output->driver_private);',
  '    if (output->driver_private) {\n'
  '        RADEONOutputPrivatePtr private = output->driver_private;\n'
  '        if (private->custom_mon) { xfree(private->custom_mon->rawData); '
  'xfree(private->custom_mon); }\n'
  '        xfree(private);\n'
  '    }')])

PATCHES.extend([('radeon_output.c',
  '\tif (MonType != MT_NONE) {\n'
  '\t    if (!xf86ReturnOptValBool(info->Options, OPTION_IGNORE_EDID, FALSE))\n'
  '\t\txf86OutputSetEDID(output, MonInfo);\n'
  '\t} else\n'
  '\t    free(MonInfo);',
  '        if (MonType != MT_NONE && !xf86ReturnOptValBool(info->Options, OPTION_IGNORE_EDID, '
  'FALSE))\n'
  '            xf86OutputSetEDID(output, MonInfo);\n'
  '        else { xfree(MonInfo->rawData); xfree(MonInfo); }'),
 ('radeon_atombios.c',
  '\t\toffset += ((ATOM_FAKE_EDID_PATCH_RECORD*)record)->ucFakeEDIDLength\n'
  '\t\t    - sizeof(UCHAR);',
  '                if (((ATOM_FAKE_EDID_PATCH_RECORD*)record)->ucFakeEDIDLength < 128) return '
  'NULL;\n'
  '\t\toffset += ((ATOM_FAKE_EDID_PATCH_RECORD*)record)->ucFakeEDIDLength\n'
  '\t\t    - sizeof(UCHAR);'),
 ('radeon_modes.c',
  '\t\t\toutput->MonInfo = xf86InterpretEDID(pScrn->scrnIndex,\n'
  '\t\t\t\t\t\t\t    atomBiosArg.EDIDBlock);',
  '                        xf86MonPtr panel = xf86InterpretEDID(pScrn->scrnIndex, '
  'atomBiosArg.EDIDBlock);\n'
  '                        if (panel) xf86OutputSetEDID(output, panel);\n'
  '                        else xfree(atomBiosArg.EDIDBlock);')])


# Upstream exits its X server process on an unknown ATOM version. In the
# kernel, latch failure and return immediately; never continue after exit.
for _file, _function, _return, _expected in (
    ('atombios_crtc.c', 'atombios_crtc_set_dcpll', 'return;', 2),
    ('atombios_crtc.c', 'atombios_crtc_set_pll', 'return;', 2),
    ('atombios_output.c', 'atombios_output_digital_setup', 'return ATOM_FAILED;', 2),
    ('atombios_output.c', 'atombios_set_output_crtc_source', 'return;', 1),
):
    _text = (SRC / _file).read_text()
    _start = _text.index('\n' + _function + '(')
    _end = _text.index('\n}\n', _start) + 3
    _fragment = _text[_start:_end]
    assert _fragment.count('exit(-1);') == _expected
    PATCHES.append((_file, _fragment, _fragment.replace('exit(-1);',
                   'FatalError("Unsupported ATOM command table\\n"); ' + _return)))


THEATRE_EXPORTS = ('InitTheatre', 'RT_SetTint', 'RT_SetSaturation', 'RT_SetBrightness', 'RT_SetSharpness', 'RT_SetContrast', 'RT_SetInterlace', 'RT_SetStandard', 'RT_SetOutputVideoSize', 'RT_SetConnector', 'ResetTheatreRegsForNoTVout', 'ResetTheatreRegsForTVout', 'DumpRageTheatreRegs', 'DumpRageTheatreRegsByName', 'ShutdownTheatre')

LEGACY_DRM = '''drmAddMap drmAddBufs drmMap drmUnmap drmMapBufs drmUnmapBufs drmDMA
drmAgpAcquire drmAgpRelease drmAgpEnable drmAgpAlloc drmAgpFree drmAgpBind drmAgpUnbind
drmAgpGetMode drmAgpBase drmAgpVendorId drmAgpDeviceId drmScatterGatherAlloc
drmScatterGatherFree drmCtlInstHandler drmCtlUninstHandler drmGetInterruptFromBusID'''.split()


def legacy_drm_view():
    path = ROOT.parent / 'libdrm-2.4.110/xf86drm.c'
    text = path.read_text()
    parts = ['/* GENERATED by ciuki/generate.py; see PATCHES.md. */\n',
             text[:text.index('*/') + 2], '\n#include "radeon_drm_platform.h"\n',
             '#include "xf86drm.h"\n#include "libdrm_macros.h"\n#include <limits.h>\n',
             '#define memclear(s) memset(&(s), 0, sizeof(s))\n#define DRM_DMA_RETRY 16\n']
    for name in LEGACY_DRM:
        matches = list(re.finditer(r'(?m)^drm_public [^\n]*\b' + name + r'\([^;{]*\)\s*\{.*?^}', text, re.S))
        if len(matches) != 1:
            raise ValueError('libdrm legacy function changed: ' + name)
        match = matches[0]
        body = match.group()
        replacements = []
        if name == 'drmMap':
            replacements = [('    if (fd < 0)', '    if (fd < 0 || !address || !size || size > (drmSize)-1 - 4095UL)'),
                            ('getpagesize() - 1', '4095UL /* native page size, no host syscall */')]
        elif name == 'drmMapBufs':
            replacements = [('    if (!bufs.count)', '    if (bufs.count <= 0 || (unsigned)bufs.count > INT_MAX / sizeof(*bufs.list) ||\n        (unsigned)bufs.count > INT_MAX / sizeof(*retval->list))'),
                ('    if (drmIoctl(fd, DRM_IOCTL_MAP_BUFS, &bufs)) {',
                 '    int capacity = bufs.count;\n    if (drmIoctl(fd, DRM_IOCTL_MAP_BUFS, &bufs) || bufs.count < 0 || bufs.count > capacity) {'),
                ('    retval->count = bufs.count;',
                 '    if (!retval) { drmFree(bufs.list); return NULL; }\n    retval->count = bufs.count;'),
                ('    for (i = 0; i < bufs.count; i++) {',
                 '    if (!retval->list) { drmFree(retval); drmFree(bufs.list); return NULL; }\n    for (i = 0; i < bufs.count; i++) {')]
        elif name == 'drmUnmapBufs':
            replacements = [('    for (i = 0; i < bufs->count; i++) {',
                             '    if (!bufs || bufs->count < 0 || (bufs->count && !bufs->list)) return -EINVAL;\n    for (i = 0; i < bufs->count; i++) {'),
                ('        drm_munmap(bufs->list[i].address, bufs->list[i].total);',
                 '        if (bufs->list[i].address &&\n            drm_munmap(bufs->list[i].address, bufs->list[i].total)) return -errno;\n        bufs->list[i].address = NULL;')]
        elif name == 'drmDMA':
            replacements = [('    dma.context', '    if (!request) return -EINVAL;\n    memset(&dma, 0, sizeof(dma));\n    dma.context'),
                            ('ioctl( fd, DRM_IOCTL_DMA, &dma )', 'drmIoctl(fd, DRM_IOCTL_DMA, &dma)')]
        elif name in ('drmAgpAlloc', 'drmScatterGatherAlloc'):
            replacements = [('    memclear(', '    if (!handle) return -EINVAL;\n    memclear(')]
        for old, new in replacements:
            if body.count(old) != 1:
                raise ValueError('legacy libdrm adaptation changed: ' + name + ': ' + old)
            body = body.replace(old, new)
        parts.append('#line %d "libdrm-2.4.110/xf86drm.c"\n%s\n' %
                     (text.count('\n', 0, match.start()) + 1, body))
    return '\n'.join(parts)


def render():
    views = {}
    for name in sorted({p[0] for p in PATCHES}):
        text = (SRC / name).read_text()
        for patch in PATCHES:
            file, old, new = patch[:3]
            count = patch[3] if len(patch) == 4 else 1
            if file != name:
                continue
            if text.count(old) != count:
                raise ValueError(f'{file}: anchor must occur once: {old!r}')
            text = text.replace(old, new)
        prefix = ''
        if name in ('theatre.c', 'theatre200.c'):
            family = '100' if name == 'theatre.c' else '200'
            for symbol in THEATRE_EXPORTS:
                prefix += '#define ' + symbol + ' xddx_rt' + family + '_' + symbol + '\n'
        views[name] = '/* GENERATED by ciuki/generate.py; see ../../PATCHES.md. */\n' + prefix + text
    # Keep all original mode ioctl bodies. Device lookup and event reads
    # use the native primary-file transport instead of POSIX/sysfs.
    text = (ROOT.parent / 'libdrm-2.4.110/xf86drmMode.c').read_text()
    for name in ('drmCheckModesettingSupported', 'drmHandleEvent'):
        begin = text.index('drm_public int ' + name + '(')
        end = text.index('\ndrm_public ', begin + 1)
        text = text[:begin] + text[end:]
    for header in ('dirent.h', 'unistd.h'):
        text = text.replace('#include <' + header + '>', '/* Native transport, no ' + header + '. */')
    views['libdrm_mode.c'] = '/* GENERATED by ciuki/generate.py; see ../../PATCHES.md. */\n' + text
    views['libdrm_legacy.c'] = legacy_drm_view()
    text = (ROOT.parent / 'libdrm-2.4.110/radeon/radeon_bo_gem.c').read_text()
    begin = text.index('static int bo_map(')
    end = text.index('\nstatic int bo_wait(', begin)
    old = text[begin:end]
    replacements = [
        ('    if (bo_gem->map_count++ != 0)',
         '    if (bo_gem->map_count < 0 || bo_gem->map_count == 0x7fffffff) return -EINVAL;\n'
         '    if (bo_gem->map_count++ != 0)'),
        ('        return r;\n    }\n    ptr = drm_mmap',
         '        bo_gem->map_count = 0;\n        return r;\n    }\n    ptr = drm_mmap'),
        ('    if (ptr == MAP_FAILED)\n        return -errno;',
         '    if (ptr == MAP_FAILED) {\n        bo_gem->map_count = 0;\n        return -errno;\n    }'),
        ('    if (r)\n        return r;\n    return 0;',
         '    if (r) {\n        bo_unmap(boi);\n        return r;\n    }\n    return 0;')]
    new = old
    for anchor, replacement in replacements:
        if new.count(anchor) != 1:
            raise ValueError('native libdrm BO map anchor changed: ' + anchor)
        new = new.replace(anchor, replacement)
    anchor = '''    if (--bo_gem->map_count > 0) {
        return 0;
    }
    //drm_munmap(bo->ptr, bo->size);
    boi->ptr = NULL;'''
    replacement = '''    if (bo_gem->map_count <= 0) return -EINVAL;
    if (--bo_gem->map_count > 0) {
        return 0;
    }
    /* A native kernel view is not a faultable process mmap. */
    if (bo_gem->priv_ptr && drm_munmap(bo_gem->priv_ptr, boi->size)) {
        bo_gem->map_count = 1;
        return -errno;
    }
    bo_gem->priv_ptr = NULL;
    boi->ptr = NULL;'''
    if old.count(anchor) != 1 or new == old:
        raise ValueError('native libdrm BO map/unmap anchors changed')
    new = new.replace(anchor, replacement)
    text = text[:begin] + 'static int bo_unmap(struct radeon_bo_int *boi);\n\n' + new + text[end:]
    for anchor, replacement in (
        ('    void                    *priv_ptr;',
         '    void                    *priv_ptr;\n    void                    *native_view;'),
        ('    ptr = drm_mmap(0, args.size, PROT_READ|PROT_WRITE, MAP_SHARED, boi->bom->fd, args.addr_ptr);',
         '    ptr = xddx_drm_map_view(boi->bom->fd, args.addr_ptr, args.size, &bo_gem->native_view);'),
        ('        drm_munmap(bo_gem->priv_ptr, boi->size);',
         '        if (xddx_drm_unmap_view(bo_gem->native_view, bo_gem->priv_ptr, boi->size)) {\n'
         '            boi->cref = 1; FatalError("BO view release failed\\n"); return (struct radeon_bo *)boi;\n        }'),
        ('    if (bo_gem->priv_ptr && drm_munmap(bo_gem->priv_ptr, boi->size)) {',
         '    if (bo_gem->priv_ptr && xddx_drm_unmap_view(bo_gem->native_view, bo_gem->priv_ptr, boi->size)) {'),
        ('    bo_gem->priv_ptr = NULL;\n    boi->ptr = NULL;',
         '    bo_gem->priv_ptr = NULL;\n    bo_gem->native_view = NULL;\n    boi->ptr = NULL;'),
    ):
        if text.count(anchor) != 1:
            raise ValueError('native BO lease anchor changed: ' + anchor)
        text = text.replace(anchor, replacement)
    views['libdrm_bo_gem.c'] = '/* GENERATED by ciuki/generate.py; see ../../PATCHES.md. */\n' + text
    # fx-gpumerge round 6: only libdrm_radeon's names are private to the
    # composition (RADEON.CKM also links the kernel radeon module); the
    # libdrm core names (core-symbols.txt) resolve to the server's one core.
    symbols = (ROOT.parent / 'libdrm-2.4.110/radeon/radeon-symbols.txt').read_text().split()
    views['radeon_drm_namespace.h'] = ('/* GENERATED: private DDX libdrm_radeon symbols; see PATCHES.md. */\n' +
        ''.join('#define ' + n + ' ciuki_ddx_libdrm_' + n + '\n' for n in symbols))
    return views


def verify():
    record = json.loads((ROOT / 'UPSTREAM.json').read_text())
    actual = {str(p.relative_to(ROOT)) for p in (ROOT / 'upstream').rglob('*') if p.is_file()}
    if actual != set(record['files']):
        raise ValueError('release inventory differs')
    expected = {record['archive']: record['archive_sha256'], **record['files']}
    lines = dict(reversed(line.split('  ', 1)) for line in (ROOT / 'SHA256SUMS').read_text().splitlines())
    if lines != expected:
        raise ValueError('SHA256SUMS differs from UPSTREAM.json')
    for name, digest in expected.items():
        if hashlib.sha256((ROOT / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f'hash mismatch: {name}')


def main():
    if sys.argv[1:] not in ([], ['--check']):
        raise SystemExit('usage: generate.py [--check]')
    verify()
    for name, text in render().items():
        out = ROOT / 'ciuki/gen' / name
        if '--check' in sys.argv:
            if not out.exists() or out.read_text() != text:
                raise SystemExit(f'stale view: {out}')
        else:
            out.parent.mkdir(parents=True, exist_ok=True)
            out.write_text(text)


if __name__ == '__main__':
    main()
