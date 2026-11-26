#!/usr/bin/env python3
"""Compilation views of pristine X.Org sources for the DDX ports.

Shared by every lane. Imported files under third_party are never edited:
a view is the upstream text with every #include directive turned into a
comment on its line (I1: the firmware profile supplies the server vocabulary;
the including unit includes xddx/include/xserver.h and the views in dependency
order), with the listed replacements (each must match exactly once) and a
#line directive naming the upstream file.

Run directly, this module writes or checks (--check) the views of the X
server parts the layer itself owns in xddx/gen/: the vendored headers of
third_party/xorg-server-headers (PATCHES.md), plus defmodes.inc from its
vesamodes/extramodes following upstream modeline2c.awk. verify(tree) accepts
both flat and upstream/ inventories, so driver generators use the same API.
--sums deliberately rewrites the named trees' manifests. Without tree
arguments, verify the server, VESA and ViRGE trees. --check never writes.
"""
from pathlib import Path
import hashlib
import json
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
HEADERS = ROOT / 'third_party/xorg-server-headers'
XSERVER = HEADERS
INCLUDE = re.compile(r'(?m)^([ \t]*#[ \t]*include\b[^\n]*)$')

SOURCES = {
    **{n: (HEADERS / 'src' / n, 'xorg-server-1.7.7/hw/xfree86/modes/' + n)
       for n in ('xf86EdidModes.c', 'xf86cvt.c', 'xf86gtf.c')},
    'vbe.h': (HEADERS / 'include/vbe.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.h'),
    'vbeModes.h': (HEADERS / 'include/vbeModes.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.h'),
    'vbe.c': (HEADERS / 'src/vbe.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.c'),
    'vbeModes.c': (HEADERS / 'src/vbeModes.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.c'),
    'xf86i2c.c': (HEADERS / 'src/xf86i2c.c', 'xorg-server-1.7.7/hw/xfree86/i2c/xf86i2c.c'),
    **{n: (HEADERS / ('include/' if n.endswith('.h') else 'src/') / n,
           'xorg-server-1.7.7/hw/xfree86/ddc/' + n)
       for n in ('edid.h', 'ddc.c', 'interpret_edid.c', 'print_edid.c', 'ddcProperty.c')},
}
# (id, file, upstream text, replacement); explained in
# third_party/xorg-server-headers/PATCHES.md
PATCHES = [
    ('E5', 'xf86EdidModes.c',
     'DDCModesFromStandardTiming(struct std_timings *timing, ddc_quirk_t quirks,\n'
     '\t\t\t   int timing_level, Bool rb)',
     'DDCModesFromStandardTiming(struct std_timings *timing, ddc_quirk_t quirks,\n'
     '\t\t\t   int timing_level, Bool rb, int count)'),
    ('E5', 'xf86EdidModes.c', '    for (i = 0; i < STD_TIMINGS; i++) {',
     '    for (i = 0; i < count; i++) {'),
    ('E5', 'xf86EdidModes.c', '\t\t\t\t\t      quirks, timing_level, rb);',
     '\t\t\t\t\t      quirks, timing_level, rb, 5);'),
    ('E5', 'xf86EdidModes.c',
     'DDCModesFromStandardTiming(DDC->timings2, quirks, timing_level, rb);',
     'DDCModesFromStandardTiming(DDC->timings2, quirks, timing_level, rb, STD_TIMINGS);'),

    ('P1', 'ddcProperty.c',
     '    if (!(atom_data = xalloc(size*sizeof(CARD8))))\n\treturn;',
     '    if (!(atom_data = xalloc(size*sizeof(CARD8)))) {\n'
     '        property_stage->failed = true; return; /* CiukiOS P1 */\n    }'),
    ('P1', 'ddcProperty.c', 'xf86SetDDCproperties(ScrnInfoPtr pScrn, xf86MonPtr DDC)',
     'set_ddc_properties(ScrnInfoPtr pScrn, xf86MonPtr DDC)'),

    ('E2',
     'xf86cvt.c',
     '    DisplayModeRec  *Mode = xnfcalloc(1, sizeof(DisplayModeRec));',
     '    DisplayModeRec  *Mode = mode_alloc(sizeof(DisplayModeRec), TRUE);\n'
     '    if (!Mode) return NULL;'),
    ('E2',
     'xf86cvt.c',
     '        Mode->name = xnfalloc(strlen(Name) + 1);',
     '        Mode->name = mode_alloc(strlen(Name) + 1, FALSE);\n'
     '        if (!Mode->name) { xfree(Mode); return NULL; }'),
    ('E2',
     'xf86gtf.c',
     '    DisplayModeRec *mode = xnfcalloc(1, sizeof(DisplayModeRec));',
     '    DisplayModeRec *mode = mode_alloc(sizeof(DisplayModeRec), TRUE);\n'
     '    if (!mode) return NULL;'),
    ('E2',
     'xf86gtf.c',
     '    xf86SetModeDefaultName(mode);',
     '    xf86SetModeDefaultName(mode);\n    if (!mode->name) { xfree(mode); return NULL; }'),
    ('E2',
     'xf86EdidModes.c',
     '    Mode = xnfcalloc(1, sizeof(DisplayModeRec));',
     '    Mode = mode_alloc(sizeof(DisplayModeRec), TRUE);\n    if (!Mode) return NULL;'),
    ('E2',
     'xf86EdidModes.c',
     '    xf86SetModeDefaultName(Mode);',
     '    xf86SetModeDefaultName(Mode);\n    if (!Mode->name) { xfree(Mode); return NULL; }'),
    ('E2',
     'xf86EdidModes.c',
     '\t    Mode->HDisplay = 1366;',
     '            if (!Mode) continue; /* CiukiOS E2 */\n\t    Mode->HDisplay = 1366;'),
    ('E3',
     'xf86EdidModes.c',
     'xf86EdidMonitorSet(int scrnIndex, MonPtr Monitor, xf86MonPtr DDC)',
     'edid_monitor_set(int scrnIndex, MonPtr Monitor, xf86MonPtr DDC)'),
    ('E4',
     'xf86EdidModes.c',
     '    for (i = 0; i < 6; i++) {\n\tfor (j = 7; j > 0; j--) {',
     '    for (i = 0; i < 6; i++) {\n\tfor (j = 7; j >= 0; j--) {'),
    ('E4',
     'xf86EdidModes.c',
     '\t\tm = (i * 8) + (7 - j);',
     '\t\tm = (i * 8) + (7 - j);\n'
     '                if ((unsigned)m >= sizeof(EstIIIModes) / sizeof(*EstIIIModes)) continue;'),
    ('D1',
     'ddc.c',
     'xf86DoEDID_DDC1(\n'
     '    int scrnIndex, DDC1SetSpeedProc DDC1SetSpeed, \n'
     '    unsigned int (*DDC1Read)(ScrnInfoPtr)\n'
     ')\n'
     '{\n',
     'xf86DoEDID_DDC1(\n'
     '    int scrnIndex, DDC1SetSpeedProc DDC1SetSpeed, \n'
     '    unsigned int (*DDC1Read)(ScrnInfoPtr)\n'
     ')\n'
     '{\n'
     '    if (!xddx_ddc_screen_valid(scrnIndex)) return NULL; /* CiukiOS D1 */\n'),
    ('D1',
     'ddc.c',
     'xf86DoEEDID(int scrnIndex, I2CBusPtr pBus, Bool complete)\n{\n',
     'xf86DoEEDID(int scrnIndex, I2CBusPtr pBus, Bool complete)\n'
     '{\n'
     '    if (!xddx_ddc_screen_valid(scrnIndex) || !pBus || !pBus->I2CWriteRead || !pBus->I2CStop '
     '|| !pBus->I2CAddress) return NULL; /* CiukiOS D1 */\n'),
    ('D1',
     'ddc.c',
     'xf86DoDisplayID(int scrnIndex, I2CBusPtr pBus)\n{\n',
     'xf86DoDisplayID(int scrnIndex, I2CBusPtr pBus)\n'
     '{\n'
     '    if (!xddx_ddc_screen_valid(scrnIndex) || !pBus || !pBus->I2CWriteRead || !pBus->I2CStop '
     '|| !pBus->I2CAddress) return NULL; /* CiukiOS D1 */\n'),
    ('D2',
     'ddc.c',
     '    if (!d_new) return NULL;',
     '    if (!d_new) { xfree(s_block); return NULL; }'),
    ('D2',
     'ddc.c',
     '    if (!s_ptr) return NULL;',
     '    if (!s_ptr) { xfree(s_block); xfree(d_new); return NULL; }'),
    ('D2',
     'ddc.c',
     '    s_start = find_start(s_ptr);\n    if (s_start==-1) return NULL;',
     '    if (!s_ptr) return NULL; /* CiukiOS D2 */\n'
     '    s_start = find_start(s_ptr);\n'
     '    if (s_start==-1) { xfree(s_ptr); return NULL; }'),
    ('D2',
     'ddc.c',
     '    d_block=xalloc(EDID1_LEN);\n    if (!d_block) return NULL;',
     '    d_block=xcalloc(1, EDID1_LEN);\n    if (!d_block) { xfree(s_ptr); return NULL; }'),
    ('D2',
     'ddc.c',
     '    if (d_block && DDC_checksum(d_block,EDID1_LEN)) return NULL;',
     '    if (DDC_checksum(d_block,EDID1_LEN)) { xfree(d_block); return NULL; }'),
    ('D2',
     'ddc.c',
     '    options = xnfalloc(sizeof(DDCOptions));',
     '    options = xalloc(sizeof(DDCOptions));\n    if (!options) return NULL; /* CiukiOS D2 */'),
    ('D2',
     'ddc.c',
     '\tdev = xf86CreateI2CDevRec();\n\tdev->DevName',
     '\tdev = xf86CreateI2CDevRec();\n\tif (!dev) return NULL; /* CiukiOS D2 */\n\tdev->DevName'),
    ('D2',
     'ddc.c',
     '\t    xf86DrvMsg(pBus->scrnIndex, X_PROBED, "No DDC2 device\\n");\n\t    return NULL;',
     '\t    xf86DrvMsg(pBus->scrnIndex, X_PROBED, "No DDC2 device\\n");\n'
     '\t    xf86DestroyI2CDevRec(dev, TRUE); /* CiukiOS D2 */\n'
     '\t    return NULL;'),
    ('D2',
     'ddc.c',
     '\ttmp = xf86InterpretEDID(scrnIndex,EDID_block);',
     '\ttmp = xf86InterpretEDID(scrnIndex,EDID_block);\n'
     '\tif (!tmp) xfree(EDID_block); /* CiukiOS D2 */'),
    ('D3',
     'interpret_edid.c',
     '    if (!block) return NULL;',
     '    if (!block || !xddx_edid_base_valid(block)) return NULL; /* CiukiOS D3 */'),
    ('D3',
     'interpret_edid.c',
     '    if (! (m = xnfcalloc(sizeof(xf86Monitor),1))) return NULL;',
     '    if (! (m = xcalloc(sizeof(xf86Monitor),1))) return NULL;'),
    ('D4',
     'ddc.c',
     '\t    EDID_block = xrealloc(EDID_block, EDID1_LEN * (1+n));\n'
     '\n'
     '\t    for (i = 0; i < n; i++)\n'
     '\t\tDDC2Read(dev, i+1, EDID_block + (EDID1_LEN * (1+i)));',
     '            unsigned char *grown = xrealloc(EDID_block, EDID1_LEN * (1+n));\n'
     '            if (!grown) { xfree(EDID_block); return NULL; } /* CiukiOS D4 */\n'
     '            EDID_block = grown;\n'
     '            for (i = 0; i < n; i++) {\n'
     '                if (!DDC2Read(dev, i+1, EDID_block + (EDID1_LEN * (1+i)))) {\n'
     '                    xfree(EDID_block);\n'
     '                    return NULL;\n'
     '                }\n'
     '            }'),
    ('D4',
     'ddc.c',
     '    if (DDC2Read(dev, 0, EDID_block)) {',
     '    if (DDC2Read(dev, 0, EDID_block) && xddx_edid_base_valid(EDID_block)) {'),
    ('D2',
     'ddc.c',
     '    if (tmp && complete)\n',
     '    if (!tmp) xfree(EDID_block); /* CiukiOS D2 */\n    if (tmp && complete)\n'),
    ('D5',
     'ddc.c',
     '    sigio = xf86BlockSIGIO();',
     '    sigio = 0; /* CiukiOS D5: no SIGIO handlers in the kernel. */'),
    ('D5', 'ddc.c', '    xf86UnblockSIGIO(sigio);', '    (void)sigio; /* CiukiOS D5 */'),
    ('D6', 'edid.h', '(x[3] << 24)', '((Uint)x[3] << 24)'),
    ('D6',
     'interpret_edid.c',
     '    m->no_sections = (int)*(char *)SECTION(NO_EDID,block);',
     '    m->no_sections = (int)*SECTION(NO_EDID,block); /* CiukiOS D6 */'),
    ('D6', 'interpret_edid.c', '    char *edid = NULL;', '    unsigned char *edid = NULL;'),
    ('D6', 'interpret_edid.c', '    edid = (char *)mon->rawData;', '    edid = mon->rawData;'),
    ('D6',
     'interpret_edid.c',
     '    if (!mon->no_sections)',
     '    if (mon->no_sections <= 0 || mon->no_sections > 255)'),
    ('D6',
     'interpret_edid.c',
     '    if (version < 3 || offset < 4)',
     '    if (version < 3 || offset < 4 || offset > 127)'),
    ('D6',
     'interpret_edid.c',
     '       char *x = edid + i;',
     '       unsigned char *x = edid + i;\n'
     '       int length = x[0] & 0x1f;\n'
     '       if (i + 1 + length > offset) return FALSE; /* CiukiOS D6 */'),
    ('D6',
     'interpret_edid.c',
     '       if ((x[0] & 0xe0) >> 5 == 0x03) {',
     '       if ((x[0] & 0xe0) >> 5 == 0x03 && length >= 3) {'),
    ('I5', 'xf86i2c.c',
     'xf86I2CBusInit(I2CBusPtr b) \n{\n',
     'xf86I2CBusInit(I2CBusPtr b) \n{\n'
     '    if (!xddx_driver_i2c() || !b) return FALSE; /* CiukiOS I5 */\n'),
    ('I6', 'xf86i2c.c',
     '    if (b->I2CWriteRead == NULL) \n',
     '    if (b->I2CWriteRead == NULL || b->I2CWriteRead == I2CWriteRead) /* CiukiOS I6 */\n'),
    ('I2', 'xf86i2c.c',
     '  struct timeval begin, cur;\n  long d_secs, d_usecs;\n  long diff;\n\n'
     '  if (usec > 0) {\n    X_GETTIMEOFDAY(&begin);\n    do {\n'
     '      /* It would be nice to use {xf86}usleep, \n'
     '       * but usleep (1) takes >10000 usec !\n       */\n'
     '      X_GETTIMEOFDAY(&cur);\n      d_secs  = (cur.tv_sec - begin.tv_sec);\n'
     '      d_usecs = (cur.tv_usec - begin.tv_usec);\n'
     '      diff = d_secs*1000000 + d_usecs;\n'
     '    } while (diff>=0 && diff< (usec + 1));\n  }\n',
     '  /* CiukiOS I2: platform delay terminates even if now_us is frozen. */\n'
     '  if (usec > 0) xddx_usleep((unsigned int)usec + 1);\n'),
    ('I3', 'xf86i2c.c',
     '    if (b->HoldTime < 2) b->HoldTime = 5;\n',
     '    if (b->HoldTime < 2) b->HoldTime = 5;\n'
     '    if (b->RiseFallTime <= 0) b->RiseFallTime = RISEFALLTIME; /* CiukiOS I3 */\n'),
    ('I4', 'xf86i2c.c',
     '        *pppI2CBus = xnfrealloc(*pppI2CBus, n * sizeof(I2CBusPtr));\n'
     '\t(*pppI2CBus)[n - 1] = pI2CBus;\n',
     '        I2CBusPtr *next = xrealloc(*pppI2CBus, n * sizeof(I2CBusPtr));\n'
     '        if (!next) { /* CiukiOS I4: no fatal allocator in the kernel. */\n'
     '            xfree(*pppI2CBus);\n'
     '            *pppI2CBus = NULL;\n'
     '            return -1;\n'
     '        }\n'
     '        *pppI2CBus = next;\n'
     '\t(*pppI2CBus)[n - 1] = pI2CBus;\n'),
    ('E7', 'xf86cvt.c',
     '\t    Bool Interlaced)\n{\n',
     '\t    Bool Interlaced)\n{\n'
     '    if (!xddx_cvt_valid(HDisplay, VDisplay, VRefresh)) return NULL; /* CiukiOS E7 */\n'),
    ('E7', 'xf86gtf.c',
     'xf86GTFMode(int h_pixels, int v_lines, float freq, int interlaced, int margins)\n{\n',
     'xf86GTFMode(int h_pixels, int v_lines, float freq, int interlaced, int margins)\n{\n'
     '    if (!xddx_cvt_valid(h_pixels, v_lines, freq) || !freq) return NULL; /* CiukiOS E7 */\n'),
    ('E8', 'xf86EdidModes.c',
     '    xf86DrvMsg (scrnIndex, X_INFO, "EDID vendor',
     '    if (!DDC) return NULL; /* CiukiOS E8 */\n    xf86DrvMsg (scrnIndex, X_INFO, "EDID vendor'),
    ('B1', 'vbe.c',
     '    while (modes[i] != 0xffff)\n\ti++;\n    block->VideoModePtr = xalloc(sizeof(CARD16) * i + 1);\n',
     '    while (i < XDDX_VBE_MODE_LIMIT && modes[i] != 0xffff)\n\ti++;\n'
     '    block->VideoModePtr = xalloc(sizeof(CARD16) * (i + 1));\n'),
    ('B2', 'vbe.c',
     '    mode = xf86CVTMode(data->hsize, data->vsize, PANEL_HZ, 1, 0);\n\n'
     '    pScrn->monitor->nHsync = 1;\n'
     '    pScrn->monitor->hsync[0].lo = 31.5;\n'
     '    pScrn->monitor->hsync[0].hi = (float)mode->Clock / (float)mode->HTotal;\n'
     '    pScrn->monitor->nVrefresh = 1;\n'
     '    pScrn->monitor->vrefresh[0].lo = 56.0;\n'
     '    pScrn->monitor->vrefresh[0].hi =\n'
     '\t(float)mode->Clock*1000.0 / (float)mode->HTotal / (float)mode->VTotal;\n\n'
     '    xfree(mode);\n',
     '    xddx_panel_ranges(pScrn, data->hsize, data->vsize); /* CiukiOS: PATCHES.md B2 */\n'),
    ('B3', 'vbe.c', '    const float PANEL_HZ = 60.0;\n', ''),
    ('B5', 'vbe.c',
     '    block = xcalloc(sizeof(VbeModeInfoBlock), 1);\n',
     '    block = xcalloc(sizeof(VbeModeInfoBlock) + 1, 1);\n'),
    ('B6', 'vbe.c',
     '\t    block->MaxPixelClock = *(CARD32*)(((char*)pVbe->memory) + 62);\n',
     '\t    memcpy(&block->MaxPixelClock, ((char*)pVbe->memory) + 62, sizeof(CARD32));\n'),
    ('B4', 'vbe.c',
     '            ((*(CARD16*)(x)) | (*(((CARD16*)(x) + 1))) << 16)\n',
     '            ((*(CARD16*)(x)) | (CARD32)(*(((CARD16*)(x) + 1))) << 16)\n'),
    ('M1', 'vbeModes.c',
     '\t    pMode->HSync = (float)best->Clock * 1000.0 / best->HTotal + 0.5;\n'
     '\t    pMode->VRefresh = pMode->HSync / best->VTotal + 0.5;\n',
     '\t    pMode->HSync = (best->Clock * 1000 + best->HTotal / 2) / best->HTotal;\n'
     '\t    pMode->VRefresh = (pMode->HSync + best->VTotal / 2) / best->VTotal;\n'),
    ('M2', 'vbeModes.c',
     '\t    data->block->RefreshRate = ((double)(data->block->PixelClock) /\n'
     '                       (double)(best->HTotal * best->VTotal)) * 100;\n',
     '\t    data->block->RefreshRate = (CARD16)(((unsigned long long)data->block->PixelClock * 100) /\n'
     '                       (unsigned long long)(best->HTotal * best->VTotal));\n'),
    # fx-ddxintel (shared since fx-xddxinteg): CVT 3-byte code descriptor
    # (F8h) of the VESA E-EDID layout: byte 5 is the version, the four codes
    # are bytes 6-17; 12-bit line count (byte 1 bits 7:4 are the high nibble);
    # aspect in byte 1 bits 3:2; an all-zero code is unused and the next one is
    # still read (the bit layout and the skipped empty code as in Linux v6.1
    # drm_cvt_modes). Rates and the mode formulas are unchanged.
    ('D7', 'interpret_edid.c',
     'get_cvt_timing_section(Uchar *c, struct cvt_timings *r)\n{\n    int i;\n',
     'get_cvt_timing_section(Uchar *c, struct cvt_timings *r)\n{\n    int i;\n    c += 6; /* CiukiOS D7 */\n'),
    ('D7', 'interpret_edid.c', '\tif (c[0] && c[1] && c[2]) {', '\tif (c[0] || c[1] || c[2]) {'),
    ('D7', 'interpret_edid.c', '((c[1] & 0xF0) << 8)', '((c[1] & 0xF0) << 4)'),
    ('D7', 'interpret_edid.c', '\t    switch (c[1] & 0xc0) {', '\t    switch (c[1] & 0x0c) {'),
    ('D7', 'interpret_edid.c', '\t\tcase 0x40: r[i].width', '\t\tcase 0x04: r[i].width'),
    ('D7', 'interpret_edid.c', '\t\tcase 0x80: r[i].width', '\t\tcase 0x08: r[i].width'),
    ('D7', 'interpret_edid.c', '\t\tcase 0xc0: r[i].width', '\t\tcase 0x0c: r[i].width'),
    ('D7', 'interpret_edid.c', '\t} else {\n\t    return;\n\t}\n\tc += 3;', '\t}\n\tc += 3;'),
    # fx-ddxintel: a standard timing identifier descriptor (0xFA) holds six
    # timings; the pinned record keeps five and decodes unused 0x0101 entries.
    # ddc.c decodes all six from the raw descriptor with the pinned base
    # decoder (xddx_decode_standard_timings); EDID 1.x layout only.
    ('E9', 'xf86EdidModes.c',
     '            Mode = DDCModesFromStandardTiming(det_mon->section.std_t,\n'
     '\t\t\t\t\t      quirks, timing_level, rb, 5);',
     '            if (DDC->rawData && DDC->ver.version == 1) { /* CiukiOS E9 */\n'
     '                struct std_timings timings[6];\n'
     '                xddx_decode_standard_timings(DDC->rawData + 54 + i * 18 + 5, timings, &DDC->ver, 6);\n'
     '                Mode = DDCModesFromStandardTiming(timings, quirks, timing_level, rb, 6);\n'
     '            } else\n'
     '            Mode = DDCModesFromStandardTiming(det_mon->section.std_t,\n'
     '\t\t\t\t\t      quirks, timing_level, rb, 5);'),
    # fx-ddxintel: every CVT code is read (an empty one does not end the list)
    # and the monitor's CVT modes are driver modes like its detailed,
    # standard and DMT modes (M_T_DRIVER).
    ('E10', 'xf86EdidModes.c',
     '\t} else break;\n    }\n\n    return modes;\n}',
     '\t}\n    }\n    for (DisplayModePtr m = modes; m; m = m->next) m->type |= M_T_DRIVER; /* CiukiOS E10 */\n\n    return modes;\n}'),
]


SKIP = {'SHA256SUMS', 'UPSTREAM.json', 'PATCHES.md', 'NOTICE.txt', 'README.md'}
FLAGS = {
    '': '0',
    '+hsync +vsync': 'V_PHSYNC | V_PVSYNC',
    '+hsync -vsync': 'V_PHSYNC | V_NVSYNC',
    '-hsync +vsync': 'V_NHSYNC | V_PVSYNC',
    '-hsync -vsync': 'V_NHSYNC | V_NVSYNC',
    '+hsync +vsync interlace': 'V_PHSYNC | V_PVSYNC | V_INTERLACE',
    '+hsync -vsync interlace': 'V_PHSYNC | V_NVSYNC | V_INTERLACE',
    '-hsync +vsync interlace': 'V_NHSYNC | V_PVSYNC | V_INTERLACE',
    '-hsync -vsync interlace': 'V_NHSYNC | V_NVSYNC | V_INTERLACE',
}
MODELINE = re.compile(r'^[a-zA-Z]+[ \t]+[^ \t]+[ \t0-9.]+')


def files(tree):
    """Imported files: everything except the port's own records and code."""
    # The retained source archive is checked separately by verify(); it is
    # not itself a file extracted from that archive (original_paths).
    archive = tree / 'xorg-server-1.7.7.tar.bz2' if tree.resolve() == HEADERS.resolve() else None
    return sorted(str(p.relative_to(tree)) for p in tree.rglob('*')
                  if p.is_file() and p != archive and p.name not in SKIP and 'ciuki' not in p.relative_to(tree).parts)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify(tree, rewrite=False):
    if tree.resolve() == HEADERS.resolve():
        archive = tree / 'xorg-server-1.7.7.tar.bz2'
        record = json.loads((tree / 'UPSTREAM.json').read_text())
        if not archive.is_file() or digest(archive) != record['archive_sha256']:
            raise SystemExit('xorg-server-headers: retained archive missing or changed')
    sums = tree / 'SHA256SUMS'
    if rewrite:
        sums.write_text(''.join('%s  %s\n' % (digest(tree / n), n) for n in files(tree)))
    listed = dict(reversed(row.split('  ', 1)) for row in sums.read_text().splitlines())
    if sorted(listed) != files(tree):
        raise SystemExit('%s: imported file inventory changed: %s' % (tree.name, sorted(set(listed) ^ set(files(tree)))))
    for name, value in listed.items():
        if digest(tree / name) != value:
            raise SystemExit('%s: imported file changed: %s' % (tree.name, name))
    return len(listed)


def defmodes():
    out = ['/* Generated by xddx/generate.py from data/vesamodes and data/extramodes of\n'
           ' * third_party/xorg-server-headers (xorg-server 1.7.7), following the\n'
           ' * server\'s modeline2c.awk. Do not edit. Fields: name, clock kHz, H display/\n'
           ' * sync start/sync end/total, V display/sync start/sync end/total, flags. */\n']
    row = '    {"%s", %d, {%d, %d, %d, %d}, {%d, %d, %d, %d}, %s},\n'
    for source in ('vesamodes', 'extramodes'):
        for line in (XSERVER / 'data' / source).read_text().splitlines():
            if line[:8].lower() != 'modeline':
                continue
            f = line.split()
            flags = FLAGS[MODELINE.sub('', line).lower().strip()]
            clock = float(f[2])
            h = [float(v) for v in f[3:7]]
            v = [float(x) for x in f[7:11]]
            # awk prints %d of a number by truncation toward zero
            out.append(row % (f[1].strip('"'), int(clock * 1000), *map(int, h), *map(int, v), flags))
            out.append(row % ('%dx%d' % (int(h[0] / 2), int(v[0] / 2)), int(clock * 500),
                              *(int(x / 2) for x in h), *(int(x / 2) for x in v), flags + ' | V_DBLSCAN'))
    return ''.join(out)



def render(sources, patches):
    out = {}
    for name, (path, label) in sources.items():
        text = path.read_text(encoding='latin-1')
        applied = []
        for ident, target, old, new in patches:
            if target != name:
                continue
            if text.count(old) != 1:
                raise ValueError('patch %s does not match exactly once' % ident)
            text = text.replace(old, new)
            applied.append(ident)
        text, includes = INCLUDE.subn(lambda m: '/* CiukiOS I1: ' + m.group(1).strip() + ' */', text)
        if includes:
            applied.insert(0, 'I1(%d)' % includes)
        head = ('/* Generated by generate.py from %s (sha256 %s).\n'
                ' * Patches applied: %s. See PATCHES.md. Do not edit. */\n#line 1 "%s"\n'
                % (label, digest(path), ' '.join(applied) or 'none', label))
        # Kernel sources are UTF-8 (tests/host/record_scope_test.py reads them
        # so). A UTF-8 upstream file round-trips byte for byte through the
        # latin-1 reading; a Latin-1 one (xf86cvt.c: the micro sign in two
        # comments) is written as the same characters in UTF-8.
        try:
            path.read_bytes().decode('utf-8')
            out[name] = (head + text).encode('latin-1')
        except UnicodeDecodeError:
            out[name] = (head + text).encode('utf-8')
    return out


MODE_HELPERS = ('xf86ModeHSync', 'xf86ModeVRefresh', 'xf86DuplicateMode',
                'xf86ModesEqual', 'xf86ModeIsReduced', 'xf86ModesAdd',
                'xf86PruneDuplicateModes', 'xf86ValidateModesSync',
                'xf86ModeWidth', 'xf86ModeHeight')


def mode_helpers():
    parts = ['/* Generated by generate.py from pinned mode helper inputs.\n'
             ' * Patches applied: E1 E2 E6. See PATCHES.md. Do not edit. */\n']
    for source, names in (('xf86Modes.c', MODE_HELPERS), ('xf86Mode.c', ('xf86DeleteMode', 'xf86ModeStatusToString'))):
        path = HEADERS / 'src' / source
        text = path.read_text(encoding='latin-1')
        label = 'xorg-server-1.7.7/hw/xfree86/' + ('common/' if source == 'xf86Mode.c' else 'modes/') + source
        parts.append('/* Generated helper selection E1 from %s sha256 %s. See PATCHES.md. */\n' % (label, digest(path)))
        parts.append(text[:text.index('*/') + 2] + '\n')
        for name in names:
            matches = list(re.finditer(r'(?m)^(?:DisplayModePtr|Bool|double|void|int|const char \*)\n' + name + r' ?\(.*?^}', text, re.S))
            if len(matches) != 1:
                raise ValueError('helper selection does not match once: ' + name)
            match = matches[0]
            body = match.group()
            if name == 'xf86DuplicateMode':
                for old, new in (
                    ('    pNew = xnfalloc(sizeof(DisplayModeRec));',
                     '    pNew = mode_alloc(sizeof(DisplayModeRec), FALSE);\n    if (!pNew) return NULL;'),
                    ('xnfstrdup(pMode->name)', 'mode_strdup(pMode->name)'),
                    ('    return pNew;', '    if (!pNew->name) { xfree(pNew); return NULL; }\n    return pNew;'),
                ):
                    if body.count(old) != 1:
                        raise ValueError('helper E2 does not match exactly once')
                    body = body.replace(old, new)
            if name == 'xf86DeleteMode':
                old = '    xfree(mode->name);\n    xfree(mode);'
                if body.count(old) != 1:
                    raise ValueError('helper E6 does not match exactly once')
                body = body.replace(old, '    xddx_free_tracked(mode->name); /* CiukiOS E6 */\n    xddx_free_tracked(mode);')
            parts.append('#line %d "%s"\n%s\n' % (text.count('\n', 0, match.start()) + 1, label, body))
    return ''.join(parts).encode('latin-1')


def write(folder, views, check):
    for name, content in views.items():
        path = folder / (name + '.inc')  # .inc: never picked up as a kernel source
        if check:
            if not path.exists() or path.read_bytes() != content:
                raise ValueError('stale generated view: ' + str(path))
        else:
            path.write_bytes(content)
    if check:
        extra = {p.name for p in folder.iterdir()} - {name + '.inc' for name in views}
        if extra:
            raise ValueError('unexpected files in ' + str(folder) + ': ' + ', '.join(sorted(extra)))


def native_views(check):
    """Whole-file native view (the #include lines stay) of the vgaHW unit the
    shared layer compiles once for every native port; PATCHES.md N1, N4, N5.
    (The I2C protocol is the gen/xf86i2c.c.inc view, patches I2-I6.)"""
    def patch(text, ident, old, new):
        if text.count(old) != 1:
            raise SystemExit('%s: patch anchor changed' % ident)
        return text.replace(old, new)
    def emit(text, ids, label, target):
        text = ('/* Generated by xddx/generate.py, %s; see PATCHES.md. */\n#line 1 "%s"\n' % (ids, label)) + text
        if check:
            if not target.is_file() or target.read_text() != text:
                raise SystemExit('stale native view: %s' % target)
        else:
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_text(text)
    text = (XSERVER / 'src/vgaHW.c').read_text()
    old = '    hwp = VGAHWPTRLVAL(scrp) = xnfcalloc(sizeof(vgaHWRec), 1);\n'
    text = patch(text, 'N1', old, old + '    if (!hwp) return FALSE; /* CiukiOS N1: allocation can fail without exiting the server. */\n')
    text = patch(text, 'N4', '        xfree(hwp);\n\treturn FALSE;',
                 '        vgaHWFreeRegs(&hwp->SavedReg); /* CiukiOS N4 */\n        vgaHWFreeRegs(&hwp->ModeReg);\n'
                 '        VGAHWPTRLVAL(scrp) = NULL;\n        xfree(hwp);\n\treturn FALSE;')
    text = patch(text, 'N5', '    if (!vgaHWAllocRegs(dst))\n\treturn FALSE;',
                 '    if (!vgaHWAllocRegs(dst)) {\n        memset(dst, 0, sizeof(*dst)); /* CiukiOS N5 */\n        return FALSE;\n    }')
    emit(text, 'N1/N4/N5', 'xorg-server-1.7.7/hw/xfree86/vgahw/vgaHW.c', XSERVER / 'ciuki/gen/vgaHW.c')


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    trees = [(ROOT / a) if not Path(a).is_absolute() else Path(a) for a in args] or [XSERVER, ROOT / 'third_party/xf86-video-vesa-2.3.0', ROOT / 'third_party/xf86-video-s3virge-1.10.4']
    native_views('--check' in sys.argv)
    counted = [(t.name, verify(t, '--sums' in sys.argv)) for t in trees]
    views = render(SOURCES, PATCHES)
    views['mode_helpers.c'] = mode_helpers()
    write(HERE / 'gen', views, '--check' in sys.argv)
    target = HERE / 'defmodes.inc'
    text = defmodes()
    if '--check' in sys.argv:
        if not target.exists() or target.read_text() != text:
            raise SystemExit('stale generated file: xddx/defmodes.inc')
    else:
        target.write_text(text)
    print('xddx: ' + ', '.join('%s %d files verified' % c for c in counted) + '; default modes current')


if __name__ == '__main__':
    main()
