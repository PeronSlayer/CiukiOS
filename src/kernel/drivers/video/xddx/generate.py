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
import runpy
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
    ('E11', 'xf86cvt.c',
     '        /* 4) Minimum time of vertical sync + back porch interval (µs) ',
     '        /* 4) Minimum time of vertical sync + back porch interval (µs)'),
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
    ('I7', 'xf86i2c.c',
     '    int i, scl;\n',
     '    if (!xddx_i2c_ready()) return FALSE;\n    int i, scl;\n'),
    ('I7', 'xf86i2c.c',
     '\tb->I2CGetBits(b, &scl, &sda);\n\tif (scl) break;',
     '\tb->I2CGetBits(b, &scl, &sda);\n'
     '\tif (!xddx_i2c_ready()) return FALSE;\n\tif (scl) break;'),
    ('I7', 'xf86i2c.c',
     '    int r;\n    I2CDevRec d;\n',
     '    if (!xddx_i2c_ready() || !b || !b->I2CAddress || !b->I2CStop) return FALSE;\n'
     '    int r;\n    I2CDevRec d;\n'),
    ('I7', 'xf86i2c.c',
     '    if (r) b->I2CStop(&d);\n\n    return r;',
     '    if (r) b->I2CStop(&d);\n\n    return r && xddx_i2c_ready();'),
    ('I7', 'xf86i2c.c',
     '    Bool r = TRUE;\n    I2CBusPtr b = d->pI2CBus;',
     '    if (!xddx_i2c_ready() || !d || !d->pI2CBus || nWrite < 0 || nRead < 0 ||\n'
     '        (nWrite && !WriteBuffer) || (nRead && !ReadBuffer)) return FALSE;\n'
     '    Bool r = TRUE;\n    I2CBusPtr b = d->pI2CBus;'),
    ('I7', 'xf86i2c.c', 'r = b->I2CAddress(d, d->SlaveAddr & ~1);',
     'r = b->I2CAddress(d, d->SlaveAddr & ~1) && xddx_i2c_ready();', 2),
    ('I7', 'xf86i2c.c', 'r = b->I2CAddress(d, d->SlaveAddr | 1);',
     'r = b->I2CAddress(d, d->SlaveAddr | 1) && xddx_i2c_ready();'),
    ('I7', 'xf86i2c.c', 'if (!(r = b->I2CPutByte(d, *WriteBuffer))) \n',
     'if (!(r = b->I2CPutByte(d, *WriteBuffer) && xddx_i2c_ready()))\n', 2),
    ('I7', 'xf86i2c.c', 'if (!(r = b->I2CGetByte(d, ReadBuffer, nRead == 1))) \n',
     'if (!(r = b->I2CGetByte(d, ReadBuffer, nRead == 1) && xddx_i2c_ready()))\n'),
    ('I7', 'xf86i2c.c', '    if (s) b->I2CStop(d);\n\n    return r;',
     '    if (s) b->I2CStop(d);\n\n    return r && xddx_i2c_ready();'),
    ('I7', 'xf86i2c.c',
     '    I2CBusPtr b = d->pI2CBus;\n    return b->I2CWriteRead(d,WriteBuffer,nWrite,ReadBuffer,nRead);',
     '    if (!d || !d->pI2CBus || !d->pI2CBus->I2CWriteRead || nWrite < 0 || nRead < 0 ||\n'
     '        (nWrite && !WriteBuffer) || (nRead && !ReadBuffer)) return FALSE;\n'
     '    I2CBusPtr b = d->pI2CBus;\n    return b->I2CWriteRead(d,WriteBuffer,nWrite,ReadBuffer,nRead);'),
    ('I7', 'xf86i2c.c',
     '    return b->I2CWriteRead(d,WriteBuffer,nWrite,ReadBuffer,nRead);',
     '    return xddx_i2c_ready() &&\n'
     '        b->I2CWriteRead(d,WriteBuffer,nWrite,ReadBuffer,nRead) && xddx_i2c_ready();'),
    ('I7', 'xf86i2c.c',
     'xf86I2CWriteBytes(I2CDevPtr d, I2CByte subaddr, \n'
     '\t\t  I2CByte *WriteBuffer, int nWrite)\n{\n',
     'xf86I2CWriteBytes(I2CDevPtr d, I2CByte subaddr, \n'
     '\t\t  I2CByte *WriteBuffer, int nWrite)\n{\n'
     '    if (!xddx_i2c_ready() || !d || !d->pI2CBus || nWrite < 0 ||\n'
     '        (nWrite && !WriteBuffer)) return FALSE;\n'),
    ('I7', 'xf86i2c.c', 'if ((r = b->I2CPutByte(d, subaddr)))',
     'if ((r = b->I2CPutByte(d, subaddr) && xddx_i2c_ready()))'),
    ('I7', 'xf86i2c.c',
     '    return r;\n}\n\n/* Write a word (high byte, then low byte)',
     '    return r && xddx_i2c_ready();\n}\n\n/* Write a word (high byte, then low byte)'),
    ('I7', 'xf86i2c.c', 'xf86I2CWriteVec(I2CDevPtr d, I2CByte *vec, int nValues)\n{\n',
     'xf86I2CWriteVec(I2CDevPtr d, I2CByte *vec, int nValues)\n{\n'
     '    if (!xddx_i2c_ready() || !d || !d->pI2CBus || nValues < 0 ||\n'
     '        (nValues && !vec)) return FALSE;\n'),
    ('I7', 'xf86i2c.c', 'if (!(r = b->I2CAddress(d, d->SlaveAddr & ~1)))',
     'if (!(r = b->I2CAddress(d, d->SlaveAddr & ~1) && xddx_i2c_ready()))'),
    ('I7', 'xf86i2c.c', 'if (!(r = b->I2CPutByte(d, vec[0])))',
     'if (!(r = b->I2CPutByte(d, vec[0]) && xddx_i2c_ready()))'),
    ('I7', 'xf86i2c.c', 'if (!(r = b->I2CPutByte(d, vec[1]))) \n',
     'if (!(r = b->I2CPutByte(d, vec[1]) && xddx_i2c_ready()))\n'),
    ('I7', 'xf86i2c.c',
     '    return r;\n}\n\n/* Administrative functions.',
     '    return r && xddx_i2c_ready();\n}\n\n/* Administrative functions.'),
    ('I8', 'xf86i2c.c',
     '    if (!xddx_driver_i2c() || !b) return FALSE; /* CiukiOS I5 */\n',
     '    if (!xddx_driver_i2c() || !b) return FALSE; /* CiukiOS I5 */\n'
     '    if (!xddx_i2c_ready() || (!b->I2CUDelay &&\n'
     '        (!xddx_current->sv || !xddx_current->sv->delay_us))) return FALSE; /* I8 */\n'),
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

# Optional native server services consumed by ATI, shared once.
SOURCES.update({
    'WaitFor.c': (HEADERS / 'src' / 'WaitFor.c', 'xorg-server-1.7.7/os/WaitFor.c'),
    # fx-intelops round 5: the DRI1 screen whole (DRIScreenInit and the
    # wrapped screen procedures), its XFree86-DRI protocol extension and
    # the module's data, xorg-server 1.7.7 hw/xfree86/dri.
    'dri.c': (HEADERS / 'src' / 'dri.c', 'xorg-server-1.7.7/hw/xfree86/dri/dri.c'),
    'xf86dri.c': (HEADERS / 'src' / 'xf86dri.c', 'xorg-server-1.7.7/hw/xfree86/dri/xf86dri.c'),
    'drimodule.c': (HEADERS / 'src' / 'drimodule.c', 'xorg-server-1.7.7/hw/xfree86/dri/drimodule.c'),
    'fi1236.c': (HEADERS / 'src' / 'fi1236.c', 'xorg-server-1.7.7/hw/xfree86/i2c/fi1236.c'),
    'msp3430.c': (HEADERS / 'src' / 'msp3430.c', 'xorg-server-1.7.7/hw/xfree86/i2c/msp3430.c'),
    'tda9885.c': (HEADERS / 'src' / 'tda9885.c', 'xorg-server-1.7.7/hw/xfree86/i2c/tda9885.c'),
    'uda1380.c': (HEADERS / 'src' / 'uda1380.c', 'xorg-server-1.7.7/hw/xfree86/i2c/uda1380.c'),
    'xf86xvmc.c': (HEADERS / 'src' / 'xf86xvmc.c', 'xorg-server-1.7.7/hw/xfree86/common/xf86xvmc.c'),
    # fx-intelops round 6 (R5-3): xf86ValidateModes' line pitch selection
    # (xf86Mode.c 1366-1378, 1610-1628) calls miScanLineWidth.
    'mibank.c': (HEADERS / 'src' / 'mibank.c', 'xorg-server-1.7.7/mi/mibank.c'),
})
SELECT = {'WaitFor.c': ('static void\nDoTimer',
               'OsTimerPtr\nTimerSet',
               'Bool\nTimerForce',
               'void\nTimerCancel',
               'void\nTimerFree',
               'void\nTimerCheck'),
 'xf86xvmc.c': ('XF86MCAdaptorPtr xf86XvMCCreateAdaptorRec', 'void xf86XvMCDestroyAdaptorRec'),
 'mibank.c': ('static unsigned int\nmiLCM', 'int\nmiScanLineWidth')}
PATCHES += [('O7',
  'WaitFor.c',
  '\t\tif (flags & TimerForceOld)\n\t\t    (void)(*timer->callback)(timer, now, timer->arg);',
  '                if (flags & TimerForceOld) {\n'
  '                    unsigned long saved_owner = xddx_current->alloc_owner;\n'
  '                    xddx_current->alloc_owner = timer->owner;\n'
  '                    (void)(*timer->callback)(timer, now, timer->arg);\n'
  '                    xddx_current->alloc_owner = saved_owner;\n'
  '                }'),
 ('O5',
  'WaitFor.c',
  '    newTime = (*timer->callback)(timer, now, timer->arg);',
  '    unsigned long saved_owner = xddx_current->alloc_owner;\n'
  '    xddx_current->alloc_owner = timer->owner;\n'
  '    newTime = (*timer->callback)(timer, now, timer->arg);'),
 ('O6',
  'WaitFor.c',
  '\tTimerSet(timer, 0, newTime, timer->callback, timer->arg);',
  '\tTimerSet(timer, 0, newTime, timer->callback, timer->arg);\n'
  '    xddx_current->alloc_owner = saved_owner;'),
 ('T6',
  'fi1236.c',
  '\tTimerSet(NULL, 0, 300, AFC_TimerCallback, f);',
  '\tif (!TimerSet(NULL, 0, 300, AFC_TimerCallback, f)) f->afc_timer_installed = FALSE;'),
 ('T7', 'msp3430.c', '   I2CByte  receive[2];', '   I2CByte  receive[2] = {0, 0};'),
 ('T8',
  'tda9885.c',
  'I2C_WriteRead(&(t->d), NULL, 0, &value, 1);',
  'if (!I2C_WriteRead(&(t->d), NULL, 0, &value, 1)) return;'),
 ('O1',
  'WaitFor.c',
  'timer = xalloc(sizeof(struct _OsTimerRec));',
  'timer = xcalloc(1, sizeof(struct _OsTimerRec));'),
 ('O3',
  'WaitFor.c',
  '\tif (!timer)\n\t    return NULL;\n    }',
  '\tif (!timer)\n\t    return NULL;\n        timer->owner = xddx_current->alloc_owner;\n    }'),
 ('O8',
  'WaitFor.c',
  '\tmillis = (*timer->callback)(timer, now, timer->arg);',
  '        unsigned long saved_owner = xddx_current->alloc_owner;\n'
  '        xddx_current->alloc_owner = timer->owner;\n'
  '\tmillis = (*timer->callback)(timer, now, timer->arg);\n'
  '        xddx_current->alloc_owner = saved_owner;'),
 ('O4',
  'WaitFor.c',
  '\tif (!millis)\n\t    return timer;\n    }',
  '\tif (!millis)\n'
  '\t    return timer;\n'
  '        timer->delta = millis;\n'
  '        millis += now;\n'
  '        timer->expires = millis;\n'
  '    }'),
 ('T1',
  'fi1236.c',
  '   f->d.DevName = strdup("FI12xx Tuner");',
  '   f->d.DevName = xstrdup("FI12xx Tuner");\n   if (!f->d.DevName) { xfree(f); return NULL; }'),
 ('T2', 'fi1236.c', '   \tfree(f);', '        xfree(f->d.DevName); xfree(f);'),
 ('T3', 'fi1236.c', '       free(f);', '       xfree(f->d.DevName); xfree(f);'),
 ('T4',
  'msp3430.c',
  '   m->d.DevName = strdup("MSP34xx");',
  '   m->d.DevName = xstrdup("MSP34xx");\n   if (!m->d.DevName) { xfree(m); return NULL; }'),
 ('T5',
  'fi1236.c',
  'while(1) {\n\tusleep(15000);',
  'unsigned xok_attempts = 0;\n'
  'while(1) {\n'
  '    if (++xok_attempts > 16) { FatalError("MT2032 XOK timeout\\n"); return; }\n'
  '\tusleep(15000);'),
 ('L2', 'dri.c', '    if (DRIInfo->busIdString)', '    if (!DRIInfo) return;\n    if (DRIInfo->busIdString)'),
 # fx-intelops round 5: dri.c whole. drmSIGIOHandler reads and ioctls a
 # libdrm descriptor of the server (xddx/drm.c): its read is the DRM
 # file's read (Linux drm_read) and its ioctl libdrm's drmIoctl; the
 # freestanding server has no other descriptors and no ssize_t.
 ('L3', 'dri.c', '    ssize_t       count;', '    long          count; /* CiukiOS L3 */'),
 ('L4', 'dri.c', '\t    if ((count = read(entry->fd, buf, sizeof(buf) - 1)) > 0) {',
  '\t    if ((count = xddx_drm_read(entry->fd, buf, sizeof(buf) - 1)) > 0) { /* CiukiOS L4 */'),
 ('L5', 'dri.c', '\t\tioctl(entry->fd, DRM_IOCTL_NEW_CTX, &ctx);',
  '\t\tdrmIoctl(entry->fd, DRM_IOCTL_NEW_CTX, &ctx); /* CiukiOS L5 */'),
 # drimodule.c and dri.c both carry the tentative definition
 # `drmServerInfo DRIDRMServerInfo;`; upstream links them into one
 # libdri.so with the -fcommon of its compilers, the kernel build uses
 # -fno-common: drimodule.c's becomes the declaration of dri.c's object.
 ('L6', 'drimodule.c', 'drmServerInfo DRIDRMServerInfo;',
  'extern drmServerInfo DRIDRMServerInfo; /* CiukiOS L6 */'),
 # The shared ScreenRec (xddx_dix.h) carries one SetCursorPosition type,
 # the one the historical 2003 DRI server calls (ScreenPtr, x, y,
 # generateEvent); 1.7.7 added the pointer device first. DRIAdjustFrame's
 # call is in the fullscreen branch, which 1.7.7 never enters (nothing
 # sets pDRIPriv->fullscreen since XF86DRIOpenFullScreen was removed).
 ('L7', 'dri.c', '\tpScreen->SetCursorPosition(inputInfo.pointer, pScreen, px, py, TRUE);',
  '\tif (pScreen->SetCursorPosition) pScreen->SetCursorPosition(pScreen, px, py, TRUE); /* CiukiOS L7 */'),
 ('L8', 'dri.c', '    entry     = drmGetEntry(fd);\n    entry->f  = f;',
  '    entry     = drmGetEntry(fd);\n    if (!entry) return 0; /* CiukiOS L8: allocation failure */\n    entry->f  = f;'),
 ('L9', 'dri.c', '    drmHashEntry     *entry = drmGetEntry(fd);\n\n    entry->f = NULL;',
  '    drmHashEntry     *entry = drmGetEntry(fd);\n    if (!entry) return 0; /* CiukiOS L9: allocation failure */\n\n    entry->f = NULL;'),
 ('L10', 'dri.c', '    AddResource(context, DRIContextPrivResType, (pointer)pDRIContextPriv);',
  '    if (!AddResource(context, DRIContextPrivResType, (pointer)pDRIContextPriv)) {\n'
  '        return FALSE; /* CiukiOS L10: AddResource consumed the value */\n    }'),
 ('L11', 'dri.c', '    if (!(pDRIContextPriv = xcalloc(1, contextPrivSize))) {\n\treturn NULL;\n    }',
  '    if (!(pDRIContextPriv = xcalloc(1, contextPrivSize))) {\n'
  '        if (!(flags & DRI_CONTEXT_RESERVED))\n'
  '            drmDestroyContext(pDRIPriv->drmFD, hHWContext); /* CiukiOS L11 */\n'
  '\treturn NULL;\n    }'),
 ('L12', 'dri.c', '\tAddResource(FakeClientID(client->index), DRIDrawablePrivResType,\n\t\t    (pointer)pDrawable->id);',
  '\tif (!AddResource(FakeClientID(client->index), DRIDrawablePrivResType,\n'
  '\t\t    (pointer)pDrawable->id)) {\n'
  '            return FALSE; /* CiukiOS L12: AddResource consumed the value */\n        }'),
 # fx-vialand: the DRI-N1 adaptations of fx-chromeops/fx-chromefin
 # (formerly xddx/dri_generate.py and a second view, gen/dri_native.c.inc)
 # on this one view. dri.c's dri_lent() is the VIA platform's lent master
 # (services->dri1_authorize: its existing file, context and SAREA);
 # dri_native_authorized() is a valid screen index, and on a lent master
 # also the platform's authority over the server's own screen record.
 # Behaviour of the X server's own master (Intel i810) changes only where
 # upstream dereferences an absent record or can wait without bound.
 ('L13', 'dri.c', '    if (noXFree86DRIExtension) {',
  '    if (!dri_native_authorized(pScreen) ||\n'
  '        (dri_lent() && pDRIInfo->driverSwapMethod != DRI_KERNEL_SWAP)) return FALSE; /* CiukiOS L13 */\n'
  '    if (DRI_SCREEN_PRIV(pScreen)) return FALSE;\n'
  '    if (noXFree86DRIExtension) {'),
 # Both native compile profiles share the server's real Xinerama flag
 # (xserver.c noPanoramiXExtension, TRUE).
 ('L14', 'dri.c', '#ifdef PANORAMIX', '/* CiukiOS L14: both native compile profiles share the real Xinerama enable flag. */'),
 ('L14', 'dri.c', '#endif\n\n    if (!DRIOpenDRMMaster', '\n    if (!DRIOpenDRMMaster'),
 # The lent master's existing SAREA carries live client data: not zeroed.
 ('L15', 'dri.c', '    memset(tmp.pLSAREA, 0, sAreaSize);',
  '    if (!dri_lent()) memset(tmp.pLSAREA, 0, sAreaSize);\n'
  '    /* CiukiOS L15: a lent master owns and initialized this live SAREA. */\n'
  '    tmp.sAreaSize = sAreaSize;'),
 # A closed master is -1 (DRIOpenDRMMaster's test), not descriptor 0;
 # allocation fails without exiting the server.
 ('L16', 'dri.c', '\tpDRIEntPriv->drmFD = 0;', '\tpDRIEntPriv->drmFD = -1; /* CiukiOS L16 */'),
 ('L16', 'dri.c', '    if (!pDRIEntPriv)\n\tpDRIEntPriv = xnfcalloc(sizeof(*pDRIEntPriv), 1);',
  '    if (!pDRIEntPriv)\n\tpDRIEntPriv = xcalloc(sizeof(*pDRIEntPriv), 1); /* CiukiOS L16 */'),
 # A failed screen private allocation or registration releases the master.
 ('L17', 'dri.c', '    if (!pDRIPriv) {\n\tdixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, NULL);\n        return FALSE;',
  '    if (!pDRIPriv) {\n        DRIOpenDRMCleanup(pDRIEntPriv); /* CiukiOS L17 */\n        return FALSE;'),
 ('L17', 'dri.c', '    dixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, pDRIPriv);',
  '    dixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, pDRIPriv);\n'
  '    if (DRI_SCREEN_PRIV(pScreen) != pDRIPriv) { xfree(pDRIPriv); DRIOpenDRMCleanup(pDRIEntPriv); return FALSE; } /* L17 */'),
 # XIDs and DRM handles are 32-bit on both native profiles; host pointers
 # are 64-bit: the original value goes through uintptr_t.
 ('L18', 'dri.c', '(drm_handle_t)pDRIPriv->pDriverInfo->frameBufferPhysicalAddress',
  '(drm_handle_t)(uintptr_t)pDRIPriv->pDriverInfo->frameBufferPhysicalAddress'),
 ('L18', 'dri.c', '(pointer)pDrawable->id', '(pointer)(uintptr_t)pDrawable->id', 2),
 ('L18', 'dri.c', '(XID)pResource', '(XID)(uintptr_t)pResource'),
 ('L18', 'dri.c', '*pDRIPriv->pLockingContext != pDRIPriv->myContext',
  '(drm_context_t)*pDRIPriv->pLockingContext != pDRIPriv->myContext'),
 ('L18', 'dri.c', 'pDRIPriv->myContext != *pDRIPriv->pLockingContext',
  'pDRIPriv->myContext != (drm_context_t)*pDRIPriv->pLockingContext'),
 # A lent master's refused lock fails the initialization (L24).
 ('L19', 'dri.c', '    DRILock(pScreen, 0);\n    pDRIPriv->grabbedDRILock = TRUE;',
  '    DRILock(pScreen, 0);\n    if (dri_lent() && xddx_current->fault) return FALSE; /* CiukiOS L19 */\n'
  '    pDRIPriv->grabbedDRILock = TRUE;'),
 # Upstream dereferences an absent screen record; a bounded refusal.
 ('L20', 'dri.c', '    DRIScreenPrivPtr  pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n    DRIInfoPtr        pDRIInfo = pDRIPriv->pDriverInfo;',
  '    DRIScreenPrivPtr  pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n'
  '    if (!pDRIPriv || !dri_native_authorized(pScreen)) { dri_native_fault("dri1_screen_absent"); return FALSE; } /* L20 */\n'
  '    DRIInfoPtr        pDRIInfo = pDRIPriv->pDriverInfo;'),
 ('L20', 'dri.c', 'DRIFinishScreenInit(ScreenPtr pScreen)\n{',
  'DRIFinishScreenInit(ScreenPtr pScreen)\n{\n'
  '    if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS) {\n'
  '        dri_native_fault("dri1_screen_absent"); return FALSE; /* CiukiOS L20 */\n    }'),
 ('L20', 'dri.c', '                 void** pDevPrivate)\n{\n    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);',
  '                 void** pDevPrivate)\n{\n'
  '    if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS) {\n'
  '        dri_native_fault("dri1_screen_absent"); return FALSE; /* CiukiOS L20 */\n    }\n'
  '    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n'
  '    if (!pDRIPriv || !dri_native_authorized(pScreen) || !pDRIPriv->pDriverInfo ||\n'
  '        !hFrameBuffer || !fbOrigin || !fbSize || !fbStride || !devPrivateSize || !pDevPrivate) {\n'
  '        dri_native_fault("dri1_screen_absent"); return FALSE;\n    }'),
 # DRICloseScreen: a screen outside the tables or without a record is a
 # no-op; a lent master without authority, or one whose earlier close
 # failed part-way (quarantined), keeps everything. DestroyWindow is
 # restored even when the wrapped one was NULL. On a lent master a failed
 # unlock, context destroy, unmap or close stops the close (retained, not
 # freed); the X server's own master keeps upstream's best effort.
 ('L21', 'dri.c', 'DRICloseScreen(ScreenPtr pScreen)\n{\n    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);',
  'DRICloseScreen(ScreenPtr pScreen)\n{\n'
  '    if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS) return; /* CiukiOS L21 */\n'
  '    DRIScreenPrivPtr pDRIPriv = DRI_SCREEN_PRIV(pScreen);\n'
  '    if (!pDRIPriv) return;\n'
  '    if (!dri_native_authorized(pScreen) || !xf86Screens[pScreen->myNum] ||\n'
  '        !xddx_screen(xf86Screens[pScreen->myNum])) { dri_native_fault("dri1_close_authority"); return; }'),
 ('L21', 'dri.c', '    if (pDRIPriv) {\n\n        pDRIInfo = pDRIPriv->pDriverInfo;',
  '    if (pDRIPriv) {\n'
  '        if (!dri_native_authorized(pScreen) || xddx_screen(xf86Screens[pScreen->myNum])->dri1_quarantined) {\n'
  '            dri_native_fault("dri1_close_authority"); return;\n        }\n'
  '        pDRIInfo = pDRIPriv->pDriverInfo;'),
 ('L21', 'dri.c', '\t    if (pDRIPriv->DestroyWindow) {', '\t    { /* CiukiOS L21 */'),
 ('L21', 'dri.c', '\t\t      "failed to destroy server context\\n");\n\t}',
  '\t\t      "failed to destroy server context\\n");\n'
  '            if (dri_lent()) { dri_native_fault("dri1_close_context"); return; } /* L21 */\n\t}'),
 ('L21', 'dri.c', '\tdrmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext);',
  '\tif (!dri_lent()) drmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext);\n'
  '\telse { /* CiukiOS L21 */\n'
  '            if (*pDRIPriv->pLockRefCount > 0 && drmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext)) {\n'
  '                dri_native_fault("dri1_close_unlock"); return;\n            }\n'
  '            *pDRIPriv->pLockRefCount = 0;\n        }'),
 ('L21', 'dri.c', '\t\t  pDRIPriv->pSAREA);\n\t    }\n\t} else {',
  '\t\t  pDRIPriv->pSAREA);\n'
  '                if (dri_lent()) { dri_native_fault("dri1_close_unmap"); return; } /* L21 */\n'
  '\t    }\n\t} else {'),
 ('L21', 'dri.c', '\t    drmClose(pDRIPriv->drmFD);\n\t    if (pDRIEntPriv->drmFD',
  '\t    if (drmClose(pDRIPriv->drmFD) && dri_lent()) { dri_native_fault("dri1_close_file"); return; } /* L21 */\n'
  '\t    if (pDRIEntPriv->drmFD'),
 ('L21', 'dri.c', '\txfree(pDRIPriv);\n\tdixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, NULL);',
  '\txfree(pDRIPriv);\n\tdixSetPrivate(&pScreen->devPrivates, DRIScreenPrivKey, NULL);\n'
  '        xddx_current->screens[pScreen->myNum].dri1_live=false; /* CiukiOS L21 */'),
 # Context records: a lent master's authority; a bounded record size; a
 # refused tag releases the record and, as L11, a non-reserved context.
 ('L22', 'dri.c', '    if (drmCreateContext(pDRIPriv->drmFD, pHWContext)) {',
  '    if (!dri_native_authorized(pScreen)) return NULL; /* CiukiOS L22 */\n'
  '    if (drmCreateContext(pDRIPriv->drmFD, pHWContext)) {'),
 ('L22', 'dri.c', '    contextPrivSize = sizeof(DRIContextPrivRec) +',
  '    if (pDRIPriv->pDriverInfo->contextSize < 0 ||\n'
  '        pDRIPriv->pDriverInfo->contextSize > (long)(INT_MAX - sizeof(DRIContextPrivRec))) {\n'
  '        if (!(flags & DRI_CONTEXT_RESERVED))\n'
  '            drmDestroyContext(pDRIPriv->drmFD, hHWContext); /* CiukiOS L22 */\n'
  '        return NULL;\n    }\n'
  '    contextPrivSize = sizeof(DRIContextPrivRec) +'),
 ('L22', 'dri.c', '    drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv);',
  '    if (drmAddContextTag(pDRIPriv->drmFD, hHWContext, pDRIContextPriv)) {\n'
  '        xfree(pDRIContextPriv);\n'
  '        if (!(flags & DRI_CONTEXT_RESERVED))\n'
  '            drmDestroyContext(pDRIPriv->drmFD, hHWContext); /* CiukiOS L22 */\n'
  '        return NULL;\n    }'),
 # The drawable lock keeps upstream's clock budget, shortened from 10 s to
 # the server's engine bound (XDDX_ENGINE_BUDGET_US). The attempt count
 # only detects a frozen clock: it restarts whenever the millisecond clock
 # advances (fx-chromefin part 9, as the XvMC waits), so it never ends a
 # running budget early. A lent master faults instead of stealing the
 # lock; the X server's own master takes it as upstream does.
 ('L23', 'dri.c', '    long prev  = 0;', '    long prev  = 0;\n    long last = 0;\n    unsigned attempts = 0; /* CiukiOS L23 */'),
 ('L23', 'dri.c', '\tif (msecs - prev < 250) count *= 2; /* Not more than 0.5S */',
  '        if (msecs != last) { last = msecs; attempts = 0; }\n'
  '        if (++attempts >= 256 || msecs >= (long)(XDDX_ENGINE_BUDGET_US / 1000u)) break; /* CiukiOS L23 */\n'
  '        if (msecs - prev < 250 && count < (1 << 20)) count *= 2;'),
 ('L23', 'dri.c', '} while (msecs < timeout);', '} while (msecs >= 0 && (unsigned long)msecs < timeout);'),
 ('L23', 'dri.c', '    DRM_SPINLOCK_TAKE(lock, val);',
  '    if (dri_lent()) { dri_native_fault("dri1_drawable_lock_timeout"); return; } /* CiukiOS L23 */\n'
  '    DRM_SPINLOCK_TAKE(lock, val);'),
 ('L23', 'dri.c', '    DRISpinLockTimeout(&pDRIPriv->pSAREA->drawable_lock, 1, 10000); /*10 secs*/',
  '    DRISpinLockTimeout(&pDRIPriv->pSAREA->drawable_lock, 1, 10000);\n'
  '    if (dri_lent() && xddx_current->fault) return; /* CiukiOS L23 */'),
 ('L23', 'dri.c', '            DRILockTree(pScreen);',
  '            DRILockTree(pScreen);\n            if (dri_lent() && xddx_current->fault) return; /* CiukiOS L23 */'),
 # DRILock/DRIUnlock: a screen outside the tables is a no-op. A lent
 # master locks through the kernel's DRM_IOCTL_LOCK/UNLOCK (drmGetLock,
 # drmUnlock), without the client-side compare-and-swap, and faults on a
 # refusal (a refused unlock keeps the count); the X server's own master
 # keeps DRM_LOCK/DRM_UNLOCK.
 ('L24', 'dri.c', 'DRILock(ScreenPtr pScreen, int flags)\n{',
  'DRILock(ScreenPtr pScreen, int flags)\n{\n'
  '    if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS) return; /* CiukiOS L24 */'),
 ('L24', 'dri.c', 'DRIUnlock(ScreenPtr pScreen)\n{',
  'DRIUnlock(ScreenPtr pScreen)\n{\n'
  '    if (!pScreen || pScreen->myNum < 0 || pScreen->myNum >= (int)XDDX_MAX_SCREENS) return; /* CiukiOS L24 */'),
 ('L24', 'dri.c', '    if (!*pDRIPriv->pLockRefCount) {\n        DRM_LOCK(pDRIPriv->drmFD, pDRIPriv->pLSAREA, pDRIPriv->myContext, flags);',
  '    if (!dri_native_authorized(pScreen)) { dri_native_fault("dri1_lock_authority"); return; } /* CiukiOS L24 */\n'
  '    if (!*pDRIPriv->pLockRefCount) {\n'
  '        if (!dri_lent()) {\n'
  '            DRM_LOCK(pDRIPriv->drmFD, pDRIPriv->pLSAREA, pDRIPriv->myContext, flags);\n'
  '        } else if (drmGetLock(pDRIPriv->drmFD, pDRIPriv->myContext, flags)) {\n'
  '            dri_native_fault("dri1_lock_failed"); return;\n        }'),
 ('L24', 'dri.c', '    if (*pDRIPriv->pLockRefCount > 0) {',
  '    if (!dri_native_authorized(pScreen)) { dri_native_fault("dri1_unlock_authority"); return; } /* CiukiOS L24 */\n'
  '    if (*pDRIPriv->pLockRefCount > 0) {'),
 ('L24', 'dri.c', '    if (! *pDRIPriv->pLockRefCount)\n        DRM_UNLOCK(pDRIPriv->drmFD, pDRIPriv->pLSAREA, pDRIPriv->myContext);',
  '    if (! *pDRIPriv->pLockRefCount) {\n'
  '        if (!dri_lent()) {\n'
  '            DRM_UNLOCK(pDRIPriv->drmFD, pDRIPriv->pLSAREA, pDRIPriv->myContext);\n'
  '        } else if (drmUnlock(pDRIPriv->drmFD, pDRIPriv->myContext)) {\n'
  '            ++*pDRIPriv->pLockRefCount; dri_native_fault("dri1_unlock_failed"); /* CiukiOS L24 */\n'
  '        }\n    }'),
 # Accessors: a screen outside the tables (or a lent master without
 # authority) has no SAREA private and no context.
 ('L25', 'dri.c', 'DRIGetSAREAPrivate(ScreenPtr pScreen)\n{',
  'DRIGetSAREAPrivate(ScreenPtr pScreen)\n{\n    if (!pScreen || !dri_native_authorized(pScreen)) return NULL; /* CiukiOS L25 */'),
 ('L25', 'dri.c', 'DRIGetContext(ScreenPtr pScreen)\n{',
  'DRIGetContext(ScreenPtr pScreen)\n{\n    if (!pScreen || !dri_native_authorized(pScreen)) return 0; /* CiukiOS L25 */'),
 # A lent master's owner brackets its own requests (xddx_dri1_lent_resume/
 # pause): the select loop's unlock/lock pass is not registered for it.
 ('L26', 'dri.c', '    RegisterBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL);',
  '    if (!dri_lent()) /* CiukiOS L26 */\n'
  '        RegisterBlockAndWakeupHandlers(DRIBlockHandler, DRIWakeupHandler, NULL);'),
 # DRIScreenInit's failure paths after the server context exists destroy it
 # and free the context stores but leave their pointers in the record; the
 # native wrapper (xddx/dri.c) closes a failed screen's record, whose
 # DRICloseScreen destroys pDRIPriv->myContextPriv again (fx-vialand).
 ('L27', 'dri.c', '"failed to allocate hidden context\\n");\n\t    DRIDestroyContextPriv(pDRIContextPriv);\n',
  '"failed to allocate hidden context\\n");\n\t    DRIDestroyContextPriv(pDRIContextPriv);\n'
  '\t    pDRIPriv->myContextPriv = NULL; /* CiukiOS L27 */\n'),
 ('L27', 'dri.c', '\t    xfree(pDRIPriv->hiddenContextStore);\n\t    DRIDestroyContextPriv(pDRIContextPriv);\n',
  '\t    xfree(pDRIPriv->hiddenContextStore);\n\t    DRIDestroyContextPriv(pDRIContextPriv);\n'
  '\t    pDRIPriv->hiddenContextStore = NULL; /* CiukiOS L27 */\n'
  '\t    pDRIPriv->myContextPriv = NULL;\n'),
 ('L27', 'dri.c', '\t\txfree(pDRIPriv->partial3DContextStore);\n\t    DRIDestroyContextPriv(pDRIContextPriv);\n',
  '\t\txfree(pDRIPriv->partial3DContextStore);\n\t    DRIDestroyContextPriv(pDRIContextPriv);\n'
  '\t    pDRIPriv->hiddenContextStore = NULL; /* CiukiOS L27 */\n'
  '\t    pDRIPriv->partial3DContextStore = NULL;\n'
  '\t    pDRIPriv->myContextPriv = NULL;\n'),
 # fx-chromerec Part 7 (review r4 finding 1), ported by fx-recland from the
 # retired second view: Linux v6.1.100 registers DRM_IOCTL_UNLOCK as
 # DRM_AUTH only (drm_legacy_unlock). On a lent master the server's own
 # release of the lock it holds needs the holder's identity (its screen
 # record and the DRM provider), never the display generation
 # (dri1_authorize) that taking the lock needs (L24). The X server's own
 # master keeps L24's screen-index rule (dri.c dri_native_holder).
 ('L28', 'dri.c',
  '    if (!dri_native_authorized(pScreen)) { dri_native_fault("dri1_unlock_authority"); return; } /* CiukiOS L24 */',
  '    if (!dri_native_holder(pScreen)) { dri_native_fault("dri1_unlock_authority"); return; } /* CiukiOS L24 L28 */')]

SOURCES['xf86Cursors.c'] = (HEADERS / 'src' / 'xf86Cursors.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Cursors.c')
# fx-r300 continuation 20 (f7-family-radeon-r300.md 21.31): the Render
# picture layer of the shared server (render.c includes these views; the
# patches K1-K4 are listed in PATCHES.md).
SOURCES.update({
    'picture.c': (HEADERS / 'src/picture.c', 'xorg-server-1.7.7/render/picture.c'),
    'filter.c': (HEADERS / 'src/filter.c', 'xorg-server-1.7.7/render/filter.c'),
    'mipict.c': (HEADERS / 'src/mipict.c', 'xorg-server-1.7.7/render/mipict.c'),
    'dixutils.c': (HEADERS / 'src/dixutils.c', 'xorg-server-1.7.7/dix/dixutils.c'),
})
SELECT['picture.c'] = ('void\nSetPictureToDefaults', 'PicturePtr\nCreatePicture',
    'static CARD32 xRenderColorToCard32', 'static PicturePtr createSourcePicture',
    'PicturePtr\nCreateSolidPicture', 'int\nChangePicture', 'static Bool\ntransformIsIdentity',
    'int\nSetPictureTransform', 'static void\nValidateOnePicture', 'void\nValidatePicture',
    'int\nFreePicture', 'static CARD8\nReduceCompositeOp', 'void\nCompositePicture',
    'PictFormatPtr\nPictureMatchFormat')
SELECT['filter.c'] = ('int\nPictureGetFilterId', 'static Bool\nPictureSetDefaultIds',
    'char *\nPictureGetFilterName', 'static void\nPictureFreeFilterIds', 'int\nPictureAddFilter',
    'Bool\nPictureSetFilterAlias', 'PictFilterPtr\nPictureFindFilter',
    'static Bool\nconvolutionFilterValidateParams', 'Bool\nPictureSetDefaultFilters',
    'void\nPictureResetFilters', 'int\nSetPictureFilter', 'int\nSetPicturePictFilter')
# miDestroyPictureClip ends with '}    ' (trailing blanks): its selected
# span runs on through miChangePictureClip, which is therefore not named.
SELECT['mipict.c'] = ('int\nmiCreatePicture', 'void\nmiDestroyPicture', 'void\nmiDestroyPictureClip',
    'void\nmiChangePicture', 'void\nmiValidatePicture',
    'int\nmiChangePictureTransform', 'int\nmiChangePictureFilter',
    'static inline pixman_bool_t\nmiClipPictureReg', 'static __inline Bool\nmiClipPictureSrc',
    'void\nmiCompositeSourceValidate', 'Bool\nmiComputeCompositeRegion')
SOURCES['exa_render.c'] = (HEADERS / 'src/exa_render.c', 'xorg-server-1.7.7/exa/exa_render.c')
SELECT['exa_render.c'] = ('Bool\nexaOpReadsDestination', 'static Bool\nexaGetPixelFromRGBA',
    'static Bool\nexaGetRGBAFromPixel')
SELECT['dixutils.c'] = ('static unsigned char\nISOLatin1ToLower', 'int\nCompareISOLatin1Lowered')
PATCHES += [
    # K1: the native server has no windows; a picture is created on a pixmap.
    ('K1', 'picture.c',
     '    PictureScreenPtr\tps = GetPictureScreen(pDrawable->pScreen);\n\n    pPicture = (PicturePtr)xalloc(sizeof(PictureRec));',
     '    PictureScreenPtr\tps = GetPictureScreen(pDrawable->pScreen);\n\n'
     '    if (pDrawable->type != DRAWABLE_PIXMAP || !ps) { /* CiukiOS K1 */\n'
     '\t*error = BadMatch;\n\treturn 0;\n    }\n    pPicture = (PicturePtr)xalloc(sizeof(PictureRec));'),
    ('K2', 'picture.c',
     '    else\n    {\n\tpPicture->pNext = GetPictureWindow(((WindowPtr) pDrawable));\n'
     '\tSetPictureWindow(((WindowPtr) pDrawable), pPicture);\n    }\n',
     ''),
    ('K2', 'picture.c',
     '            if (pPicture->pDrawable->type == DRAWABLE_WINDOW)\n            {\n'
     '                WindowPtr\tpWindow = (WindowPtr) pPicture->pDrawable;\n'
     '                PicturePtr\t*pPrev;\n\n'
     '                for (pPrev = (PicturePtr *)dixLookupPrivateAddr\n'
     '\t\t\t (&pWindow->devPrivates, PictureWindowPrivateKey);\n'
     '                     *pPrev;\n                     pPrev = &(*pPrev)->pNext)\n                {\n'
     '                    if (*pPrev == pPicture)\n                    {\n'
     '                        *pPrev = pPicture->pNext;\n                        break;\n'
     '                    }\n                }\n            }\n            else if',
     '            if'),
    # K3: a picture's filter parameters are freed with it (later upstream
    # FreePicture; 1.7.7 leaks them).
    ('K3', 'picture.c',
     '\tif (pPicture->transform)\n\t    xfree (pPicture->transform);\n',
     '\tif (pPicture->transform)\n\t    xfree (pPicture->transform);\n'
     '\txfree (pPicture->filter_params); /* CiukiOS K3 */\n'),
    # K5: the 16-bit alpha is converted to CARD32 before the shift into bit
    # 31 (an int shift there is undefined, C99 6.5.7); the value is unchanged.
    ('K5', 'picture.c', '        (c.alpha >> 8 << 24) |\n',
     '        ((CARD32)c.alpha >> 8 << 24) | /* CiukiOS K5 */\n'),
    # K4: no window drawables reach the composite clip (K1).
    ('K4', 'mipict.c',
     '\tif (pDrawable->type == DRAWABLE_WINDOW)\n\t{',
     '#if 0 /* CiukiOS K4: pixmaps only (K1) */\n\tif (pDrawable->type == DRAWABLE_WINDOW)\n\t{'),
    ('K4', 'mipict.c',
     '\t}\t/* end of composite clip for a window */\n\telse\n',
     '\t}\t/* end of composite clip for a window */\n\telse\n#endif /* CiukiOS K4 */\n'),
]
# fx-r300 continuation 20, pixman step 4 (f7-family-radeon-r300.md 21.32):
# the CRTC rotation shadow of xf86Rotate.c on the shared server (rotate.c
# includes this view; patches X1-X5 are listed in PATCHES.md).
SOURCES['xf86Rotate.c'] = (HEADERS / 'src/xf86Rotate.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Rotate.c')
SELECT['xf86Rotate.c'] = ('static void\nxf86RotateCrtcRedisplay', 'static void\nxf86CrtcDamageShadow',
    'static void\nxf86RotatePrepare', 'static Bool\nxf86RotateRedisplay', 'static void\nxf86RotateBlockHandler',
    'void\nxf86RotateDestroy', 'void\nxf86RotateFreeShadow', 'void\nxf86RotateCloseScreen',
    'static Bool\nxf86CrtcFitsScreen', 'Bool\nxf86CrtcRotate')
PATCHES += [
    # X1: the composite source is the screen pixmap with the root visual's
    # format; the native server has no windows (K1).
    ('X1', 'xf86Rotate.c',
     '    WindowPtr\t\troot = WindowTable[screen->myNum];\n',
     '    PixmapPtr\t\troot = (*screen->GetScreenPixmap)(screen); /* CiukiOS X1 */\n'),
    ('X1', 'xf86Rotate.c',
     '    PictFormatPtr\tformat = compWindowFormat (WindowTable[screen->myNum]);\n',
     '    PictFormatPtr\tformat = xddx_root_picture_format (screen); /* CiukiOS X1 */\n'),
    # X2: no shadow pixmap (shadow_create failed) or no root format: skip.
    ('X2', 'xf86Rotate.c',
     '    XID\t\t\tinclude_inferiors = IncludeInferiors;\n    \n    src = CreatePicture (None,',
     '    XID\t\t\tinclude_inferiors = IncludeInferiors;\n    \n'
     '    if (!dst_pixmap || !format) /* CiukiOS X2 */\n\treturn;\n    src = CreatePicture (None,'),
    # X3: the source picture is freed on the later failures.
    ('X3', 'xf86Rotate.c',
     '    if (!dst)\n\treturn;\n\n    error = SetPictureTransform (src, &crtc->crtc_to_framebuffer);\n'
     '    if (error)\n\treturn;\n',
     '    if (!dst) {\n\tFreePicture (src, None); /* CiukiOS X3 */\n\treturn;\n    }\n\n'
     '    error = SetPictureTransform (src, &crtc->crtc_to_framebuffer);\n'
     '    if (error) {\n\tFreePicture (src, None); /* CiukiOS X3 */\n\tFreePicture (dst, None);\n\treturn;\n    }\n'),
    # X4: the upstream body behind rotate.c's checked xf86CrtcRotate.
    ('X4', 'xf86Rotate.c', 'Bool\nxf86CrtcRotate (xf86CrtcPtr crtc)',
     'static Bool\nxddx_xf86CrtcRotate_core (xf86CrtcPtr crtc) /* CiukiOS X4 */'),
    # X7: the upstream xf86RotateFreeShadow behind rotate.c's configuration check.
    ('X7', 'xf86Rotate.c', 'void\nxf86RotateFreeShadow(ScrnInfoPtr pScrn)',
     'static void\nxddx_xf86RotateFreeShadow_core(ScrnInfoPtr pScrn) /* CiukiOS X7 */'),
    # X5: pixman's bounds helpers under the server's private names.
    ('X5', 'xf86Rotate.c', 'pixman_f_transform_bounds (', 'xddx_f_transform_bounds (', 3),
    ('X5', 'xf86Rotate.c', 'pixman_transform_bounds (', 'xddx_transform_bounds (', 1),
    # X6: closing the screen releases the rotation damage and unwraps the
    # block handler even while a CRTC is still transformed (1.7.7's
    # xf86RotateDestroy returns early then, leaving both to a later
    # generation as a dangling damage and a stale wrap).
    ('X6', 'xf86Rotate.c',
     '    for (c = 0; c < xf86_config->num_crtc; c++)\n\txf86RotateDestroy (xf86_config->crtc[c]);\n}',
     '    for (c = 0; c < xf86_config->num_crtc; c++)\n\txf86RotateDestroy (xf86_config->crtc[c]);\n'
     '    if (xf86_config->rotation_damage) /* CiukiOS X6 */\n    {\n'
     '\tif (xf86_config->rotation_damage_registered)\n\t{\n'
     '\t    DamageUnregister (&(*screen->GetScreenPixmap)(screen)->drawable,\n'
     '\t\t\t      xf86_config->rotation_damage);\n'
     '\t    xf86_config->rotation_damage_registered = FALSE;\n'
     '\t    DisableLimitedSchedulingLatency();\n\t}\n'
     '\tDamageDestroy (xf86_config->rotation_damage);\n'
     '\txf86_config->rotation_damage = NULL;\n    }\n'
     '    if (xf86_config->BlockHandler) /* CiukiOS X6 */\n    {\n'
     '\tif (screen->BlockHandler == xf86RotateBlockHandler)\n'
     '\t    screen->BlockHandler = xf86_config->BlockHandler;\n'
     '\txf86_config->BlockHandler = NULL;\n    }\n}'),
    # X8: backport of the xf86RotateDestroy hunk of xserver 245cb8e94fd1
    # (2011-10-03, first in 1.12.0): the damage cleanup keys on a remaining
    # shadow (rotatedData), not on transform_in_use, which xf86CrtcRotate's
    # identity branch clears only after calling xf86RotateDestroy; the damage
    # and the block-handler work no longer outlive an unrotation until close.
    # The commit's driverIsPerformingTransform member (XF86_CRTC_VERSION 4) is
    # not carried: the pinned 1.7.7 xf86CrtcRec and ati 6.14.6 do not have it.
    ('X8', 'xf86Rotate.c',
     '\tif (xf86_config->crtc[c]->transform_in_use)\n\t    return;\n',
     '\tif (xf86_config->crtc[c]->rotatedData) /* CiukiOS X8 */\n\t    return;\n'),
]
SELECT['xf86Cursors.c'] = ('static int\ncursor_bitpos',
 'static CARD8\nget_bit',
 'static void\nset_bit',
 'static void\nxf86_crtc_rotate_coord',
 'static void\nxf86_crtc_rotate_coord_back',
 'static void\nxf86_crtc_convert_cursor_to_argb',
 'static void\nxf86_set_cursor_colors',
 'static void\nxf86_crtc_hide_cursor',
 'void\nxf86_hide_cursors',
 'static void\nxf86_crtc_show_cursor',
 'void\nxf86_show_cursors',
 'static void\nxf86_crtc_set_cursor_position',
 'static void\nxf86_set_cursor_position',
 'static void\nxf86_crtc_load_cursor_image',
 'static void\nxf86_load_cursor_image',
 'static void\nxf86_crtc_load_cursor_argb',
 'static void\nxf86_load_cursor_argb',
 'Bool\nxf86_cursors_init')
PATCHES += [('H1',
  'xf86Cursors.c',
  '    CursorPtr\t\tcursor = xf86_config->cursor;\n'
  '    int\t\t\tc;\n'
  '    CARD8\t\t*bits = cursor ?\n'
  '#if XORG_VERSION_CURRENT < XORG_VERSION_NUMERIC(7,0,0,0,0)\n'
  '        dixLookupPrivate(&cursor->devPrivates, CursorScreenKey(screen))\n'
  '#else\n'
  '        cursor->devPriv[screen->myNum]\n'
  '#endif\n'
  '      : NULL;\n'
  '\n',
  '    int c;\n    CARD8 *bits = xddx_saved_cursor_mono(scrn);\n\n'),
 ('H2',
  'xf86Cursors.c',
  '    if (crtc->transform_in_use)\n'
  '    {\n'
  '\tScreenPtr\tscreen = scrn->pScreen;\n'
  '\txf86CursorScreenPtr ScreenPriv =\n'
  '\t    (xf86CursorScreenPtr)dixLookupPrivate(&screen->devPrivates,\n'
  '\t\t\t\t\t\t  xf86CursorScreenKey);\n'
  '\tstruct pict_f_vector   v;\n'
  '\n'
  '\tv.v[0] = x + ScreenPriv->HotX; v.v[1] = y + ScreenPriv->HotY; v.v[2] = 1;\n'
  '\tpixman_f_transform_point (&crtc->f_framebuffer_to_crtc, &v);\n'
  '\tx = floor (v.v[0] + 0.5);\n'
  '\ty = floor (v.v[1] + 0.5);\n'
  '\t/*\n'
  '\t * Transform position of cursor upper left corner\n'
  '\t */\n'
  '\txf86_crtc_rotate_coord_back (crtc->rotation,\n'
  '\t\t\t\t     cursor_info->MaxWidth,\n'
  '\t\t\t\t     cursor_info->MaxHeight,\n'
  '\t\t\t\t     ScreenPriv->HotX, ScreenPriv->HotY, &dx, &dy);\n'
  '\tx -= dx;\n'
  '\ty -= dy;\n'
  '   }\n'
  '    else\n'
  '    {\n'
  '\tx -= crtc->x;\n'
  '\ty -= crtc->y;\n'
  '    }\n',
  '    /* Pinned position transform with native retained hotspot. */\n'
  '    if (!xddx_crtc_position(crtc, &x, &y)) {\n'
  '        crtc->cursor_in_range = FALSE;\n'
  '        xf86_crtc_hide_cursor(crtc);\n'
  '        return;\n'
  '    }\n'),
 ('H3', 'xf86Cursors.c', '    int\t\t\tdx, dy;', ''),
 ('H4', 'xf86Cursors.c', '\nxf86_set_cursor_colors (', '\nxddx_xf86_set_cursor_colors_core ('),
 ('H5', 'xf86Cursors.c', '\nxf86_hide_cursors (', '\nxddx_xf86_hide_cursors_core ('),
 ('H6', 'xf86Cursors.c', '\nxf86_show_cursors (', '\nxddx_xf86_show_cursors_core ('),
 ('H7', 'xf86Cursors.c', '\nxf86_set_cursor_position (', '\nxddx_xf86_set_cursor_position_core ('),
 ('H8', 'xf86Cursors.c', '\nxf86_load_cursor_image (', '\nxddx_xf86_load_cursor_image_core ('),
 ('H9', 'xf86Cursors.c', '\nxf86_load_cursor_argb (', '\nxddx_xf86_load_cursor_argb_core ('),
 ('H10', 'xf86Cursors.c', '\nxf86_cursors_init (', '\nxddx_xf86_cursors_init_core ('),
 ('H11',
  'xf86Cursors.c',
  '    cursor_info->UseHWCursor = xf86_use_hw_cursor;',
  '    cursor_info->UseHWCursor = xddx_crtc_use_cursor; /* borrowed native preflight */'),
 ('H12',
  'xf86Cursors.c',
  '\tcursor_info->UseHWCursorARGB = xf86_use_hw_cursor_argb;',
  '        cursor_info->UseHWCursorARGB = xddx_crtc_use_argb; /* borrowed native preflight */'),
 ('H13',
  'xf86Cursors.c',
  '    if (!crtc->cursor_shown && crtc->cursor_in_range)',
  '    if (!crtc->cursor_shown && crtc->cursor_in_range &&\n'
  '        XF86_CRTC_CONFIG_PTR(crtc->scrn)->cursor_on)'),
 ('H14',
  'xf86Cursors.c',
  'crtc->funcs->load_cursor_argb (crtc, cursor_image);',
  '{ crtc->funcs->load_cursor_argb (crtc, cursor_image); if (xddx_current->fault) return; }',
  2),
 ('H15',
  'xf86Cursors.c',
  'crtc->funcs->set_cursor_colors (crtc, bg, fg);',
  '{ crtc->funcs->set_cursor_colors (crtc, bg, fg); if (xddx_current->fault) return; }'),
 ('H16',
  'xf86Cursors.c',
  'crtc->funcs->hide_cursor (crtc);',
  '{ crtc->funcs->hide_cursor (crtc); if (xddx_current->fault) return; }'),
 ('H17',
  'xf86Cursors.c',
  'crtc->funcs->show_cursor (crtc);',
  '{ crtc->funcs->show_cursor (crtc); if (xddx_current->fault) return; }'),
 ('H18',
  'xf86Cursors.c',
  'crtc->funcs->set_cursor_position (crtc, x, y);',
  '{ crtc->funcs->set_cursor_position (crtc, x, y); if (xddx_current->fault) return; }'),
 ('H19',
  'xf86Cursors.c',
  'crtc->funcs->load_cursor_image (crtc, cursor_image);',
  '{ crtc->funcs->load_cursor_image (crtc, cursor_image); if (xddx_current->fault) return; }'),
 ('H20',
  'xf86Cursors.c',
  '\txf86CrtcPtr crtc = xf86_config->crtc[c];',
  '        if (xddx_current->fault) return;\n\txf86CrtcPtr crtc = xf86_config->crtc[c];',
  6),
 ('H22', 'xf86Cursors.c', '    ScreenPtr\t\tscreen = scrn->pScreen;\n', ''),
 ('H23',
  'xf86Cursors.c',
  'cursor_image[y * image_width + x] = bits;\n'
  '\t}\n'
  '    \n'
  '    { crtc->funcs->load_cursor_argb (crtc, cursor_image); if (xddx_current->fault) return; }',
  'cursor_image[y * image_width + x] = bits;\n'
  '\t}\n'
  '    \n'
  '    { crtc->funcs->load_cursor_argb (crtc, cursor_image); if (xddx_current->fault) return; }\n'
  '    crtc->cursor_argb = TRUE;')]

# Native RandR property and gamma records; one registry for the unified CRTC objects.
SOURCES['randr.c'] = (HEADERS / 'src' / 'randr.c', 'xorg-server-1.7.7/randr/randr.c')
SELECT['randr.c'] = ('RROutputPtr\nRRFirstOutput',)
SOURCES['rrcrtc.c'] = (HEADERS / 'src' / 'rrcrtc.c', 'xorg-server-1.7.7/randr/rrcrtc.c')
SELECT['rrcrtc.c'] = ('Bool\nRRCrtcGammaSet',)
SOURCES['rrproperty.c'] = (HEADERS / 'src' / 'rrproperty.c', 'xorg-server-1.7.7/randr/rrproperty.c')
SELECT['rrproperty.c'] = ('static void\nRRInitOutputPropertyValue',
 'static RRPropertyPtr\nRRCreateOutputProperty',
 'static void\nRRDestroyOutputProperty',
 'void\nRRDeleteAllOutputProperties',
 'void\nRRDeleteOutputProperty',
 'RRPropertyPtr\nRRQueryOutputProperty',
 'RRPropertyValuePtr\nRRGetOutputProperty',
 'int\nRRConfigureOutputProperty',
 'int\nRRChangeOutputProperty',
 'Bool\nRRPostPendingProperties')
SOURCES['xf86RandR12.c'] = (HEADERS / 'src' / 'xf86RandR12.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86RandR12.c')
SELECT['xf86RandR12.c'] = ('static Bool\nxf86RandR12CrtcSetGamma',)
SOURCES['xf86Crtc.c'] = (HEADERS / 'src/xf86Crtc.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Crtc.c')
SELECT['xf86Crtc.c'] = ('void\nxf86CrtcSetScreenSubpixelOrder',
                      # fx-intelops round 5: dri.c's dri_crtc_notify chain.
                      'xf86_crtc_notify_proc_ptr\nxf86_wrap_crtc_notify',
                      'void\nxf86_unwrap_crtc_notify', 'void\nxf86_crtc_notify',
                      'static Rotation\nxf86OutputInitialRotation',
                      'static int\nxf86ModeCompare', 'static DisplayModePtr\nxf86SortModes',
                      'static char *\npreferredMode', 'static void\nGuessRangeFromModes',
                      'void\nxf86ProbeOutputModes',
                      'static void\nxf86PrepareOutputs', 'static void\nxf86PrepareCrtcs',
                      'Bool\nxf86SetDesiredModes',
                      'DisplayModePtr\nxf86OutputFindClosestMode',
                      'static void\nx86_crtc_box_intersect', 'static void\nx86_crtc_box',
                      'static int\nxf86_crtc_box_area', 'static xf86CrtcPtr\nxf86_covering_crtc',
                      'Bool\nxf86_crtc_clip_video_helper')
SOURCES['Monitor.c'] = (HEADERS / 'src/Monitor.c', 'xorg-server-1.7.7/hw/xfree86/parser/Monitor.c')
SELECT['Monitor.c'] = ('XF86ConfModesPtr\nxf86findModes',)
PATCHES += [
    ('DN1', 'xf86Crtc.c', '    if (config->xf86_crtc_notify)',
     '    if (config && config->xf86_crtc_notify)')]
PATCHES += [('C11', 'Monitor.c', 'xf86nameCompare', 'xf86NameCmp'),
            ('C12', 'xf86Crtc.c',
             'i < sizeof (edid_monitor->det_mon) / sizeof (edid_monitor->det_mon[0])',
             '(unsigned)i < sizeof (edid_monitor->det_mon) / sizeof (edid_monitor->det_mon[0])'),
            ('C9', 'xf86Crtc.c', 'xf86nameCompare (direction[i]', 'xf86NameCmp (direction[i]'),
            ('C10', 'xf86Crtc.c', '    /* Probe the list of modes for each output. */',
             '''    if (!scrn || !config_for(scrn) || !scrn->display) return;
    /* Probe the list of modes for each output. */'''),
            ('C10', 'xf86Crtc.c', '\toutput->status = (*output->funcs->detect)(output);',
             '''        if (!output->funcs || !output->funcs->detect || !output->funcs->get_modes ||
            !output->funcs->mode_valid) {
            xddx_current->fault = "output_probe_callbacks_missing";
            return;
        }
\toutput->status = (*output->funcs->detect)(output);
        if (xddx_current->fault) return;'''),
            ('C10', 'xf86Crtc.c', '\toutput_modes = (*output->funcs->get_modes) (output);',
             '\toutput_modes = (*output->funcs->get_modes) (output);\n        if (xddx_current->fault) { xddx_edid_modes_free(config_modes); xddx_edid_modes_free(output_modes); return; }'),
            ('C10', 'xf86Crtc.c', '\t\tmode->status = (*output->funcs->mode_valid)(output, mode);',
             '''            {
\t\tmode->status = (*output->funcs->mode_valid)(output, mode);
                if (xddx_current->fault) return;
            }'''),
            ('C10', 'xf86Crtc.c', 'void\nxf86ProbeOutputModes (ScrnInfoPtr scrn, int maxX, int maxY)',
             'static void\nxddx_ProbeOutputModes_core (ScrnInfoPtr scrn, int maxX, int maxY)')]
PATCHES += [('C1', 'xf86Crtc.c', '    for (scan = output->probed_modes;',
             '    if (!output || !desired || !config_for(output->scrn)) return NULL;\n    for (scan = output->probed_modes;'),
            ('C2', 'xf86Crtc.c', '    Bool\tret;\n    RegionRec',
             '    if (!config_for(pScrn) || !dst || !xa || !xb || !ya || !yb || !reg ||\n'
             '        width <= 0 || height <= 0) return FALSE;\n    Bool\tret;\n    RegionRec'),
            ('C3', 'xf86Crtc.c', '\t    REGION_INTERSECT (pScreen, crtc_region, crtc_region, reg);',
             '        if (!REGION_INTERSECT(pScreen, crtc_region, crtc_region, reg)) {\n'
             '            REGION_UNINIT(pScreen, &crtc_region_local); return FALSE;\n        }'),
            ('C4', 'xf86Crtc.c', '    int\t\t\tsubpixel_order = SubPixelUnknown;',
             '    if (!xddx_current || !pScreen || pScreen->myNum < 0 ||\n'
             '        pScreen->myNum >= (int)XDDX_MAX_SCREENS ||\n'
             '        &xddx_current->screens[pScreen->myNum].screen != pScreen ||\n'
             '        !config_for(xf86Screens[pScreen->myNum])) return;\n'
             '    int\t\t\tsubpixel_order = SubPixelUnknown;')]
PATCHES += [
    ('C6', 'xf86Crtc.c', 'Bool\nxf86SetDesiredModes (ScrnInfoPtr scrn)',
     'static Bool\nxddx_SetDesiredModes_core (ScrnInfoPtr scrn)'),
    ('C6', 'xf86Crtc.c',
     '\tif (xf86CompatOutput(scrn) && xf86CompatCrtc(scrn) == crtc)',
     '\tif (config->compat_output >= 0 && config->compat_output < config->num_output &&\n'
     '\t    xf86CompatOutput(scrn) && xf86CompatCrtc(scrn) == crtc)'),
    ('C7', 'xf86Crtc.c',
     '\txf86PrepareOutputs(scrn);\n\txf86PrepareCrtcs(scrn);',
     '\txf86PrepareOutputs(scrn);\n\tif (!healthy()) return FALSE;\n'
     '\txf86PrepareCrtcs(scrn);\n\tif (!healthy()) return FALSE;'),
    ('C7', 'xf86Crtc.c',
     '\t    (*output->funcs->dpms)(output, DPMSModeOff);\n',
     '\t    (*output->funcs->dpms)(output, DPMSModeOff);\n'
     '\tif (!healthy()) return; /* stop after checked transport failure */\n'),
    ('C7', 'xf86Crtc.c',
     '\t(*crtc->funcs->dpms)(crtc, DPMSModeOff);\n#endif\n',
     '\t(*crtc->funcs->dpms)(crtc, DPMSModeOff);\n#endif\n'
     '\tif (!healthy()) return;\n'),
    ('C7', 'xf86Crtc.c',
     '    xf86DisableUnusedFunctions(scrn);\n    return TRUE;\n',
     '    xf86DisableUnusedFunctions(scrn);\n    return healthy();\n'),
    ('C8', 'xf86Crtc.c',
     '    for (c = 0; c < config->num_crtc; c++) {\n#if RANDR_GET_CRTC_INTERFACE\n\txf86CrtcPtr\tcrtc = config->crtc[c];',
     '    for (c = 0; c < config->num_crtc; c++) {\n'
     '\txf86CrtcPtr\tcrtc = config->crtc[c];\n#if RANDR_GET_CRTC_INTERFACE'),
    ('C8', 'xf86Crtc.c', '(1<<o)', '(1u<<o)', 2),
]
PATCHES += [('Q21',
  'randr.c',
  '    rrScrPriv(pScreen);',
  '    rrScrPriv(pScreen);\n    if (!pScrPriv) return NULL;'),
 ('Q22',
  'rrcrtc.c',
  '    Bool\tret = TRUE;',
  '    if (!crtc || crtc->gammaSize <= 0 || crtc->gammaSize > 65536 ||\n'
  '        !crtc->gammaRed || !crtc->gammaGreen || !crtc->gammaBlue || !red || !green || !blue) '
  'return FALSE;\n'
  '    Bool\tret = TRUE;'),
 ('Q23',
  'rrcrtc.c',
  '\tif (pScrPriv->rrCrtcSetGamma)',
  '\tif (!pScrPriv || !pScrPriv->rrCrtcSetGamma) return FALSE;\n\tif (pScrPriv->rrCrtcSetGamma)'),
 ('Q24',
  'rrcrtc.c',
  '    return ret;',
  '    return ret && !(xddx_current && xddx_current->fault);'),
 ('Q25',
  'xf86RandR12.c',
  '    if (crtc->funcs->gamma_set == NULL)',
  '    if (!crtc || crtc->funcs->gamma_set == NULL)'),
 ('Q26',
  'xf86RandR12.c',
  'realloc(crtc->gamma_red, 3 * crtc->gamma_size * sizeof (CARD16))',
  'xddx_realloc(crtc->gamma_red, 3 * randr_crtc->gammaSize * sizeof (CARD16))'),
 ('Q27',
  'xf86RandR12.c',
  'crtc->gamma_green = crtc->gamma_red + crtc->gamma_size;',
  'crtc->gamma_green = crtc->gamma_red + randr_crtc->gammaSize;'),
 ('Q28',
  'xf86RandR12.c',
  'crtc->gamma_blue = crtc->gamma_green + crtc->gamma_size;',
  'crtc->gamma_blue = crtc->gamma_green + randr_crtc->gammaSize;'),
 ('Q1', 'rrproperty.c', '    xRROutputPropertyNotifyEvent    event;\n', '', 3),
 ('Q2',
  'rrproperty.c',
  '\tevent.type = RREventBase + RRNotify;\n'
  '\tevent.subCode = RRNotify_OutputProperty;\n'
  '\tevent.output = output->id;\n'
  '\tevent.state = PropertyDelete;\n'
  '\tevent.atom = prop->propertyName;\n'
  '\tevent.timestamp = currentTime.milliseconds;\n'
  '\tRRDeliverPropertyEvent (output->pScreen, (xEvent *)&event);',
  '        output->property_serial++;',
  2),
 ('Q3',
  'rrproperty.c',
  '\tevent.type = RREventBase + RRNotify;\n'
  '\tevent.subCode = RRNotify_OutputProperty;\n'
  '\tevent.output = output->id;\n'
  '\tevent.state = PropertyNewValue;\n'
  '\tevent.atom = prop->propertyName;\n'
  '\tevent.timestamp = currentTime.milliseconds;\n'
  '\tRRDeliverPropertyEvent (output->pScreen, (xEvent *)&event);',
  '        output->property_serial++;',
  1),
 ('Q4',
  'rrproperty.c',
  '    if (prop->valid_values)\n\txfree(prop->valid_values);\n    xfree(prop);',
  '    xfree(prop);',
  1),
 ('Q5',
  'rrproperty.c',
  '\tif (prop->current.data)\n'
  '\t    xfree(prop->current.data);\n'
  '\tif (prop->pending.data)\n'
  '\t    xfree(prop->pending.data);\n'
  '\txfree(prop);\n'
  '    }',
  '        RRDestroyOutputProperty(prop);\n'
  '    }\n'
  '    output->properties = NULL;\n'
  '    output->pendingProperties = FALSE;',
  1),
 ('Q6', 'rrproperty.c', '    rrScrPrivPtr    pScrPriv = rrGetScrPriv(output->pScreen);\n', '', 1),
 ('Q7',
  'rrproperty.c',
  '    rrScrPrivPtr\t\t    pScrPriv = rrGetScrPriv(output->pScreen);\n',
  '',
  1),
 ('Q8',
  'rrproperty.c',
  '\tif (pScrPriv->rrOutputGetProperty)\n'
  '\t    pScrPriv->rrOutputGetProperty(output->pScreen, output,\n'
  '\t\t\t\t\t  prop->propertyName);',
  '        xddx_rr_get_property(output->pScreen, output, prop->propertyName);',
  1),
 ('Q9',
  'rrproperty.c',
  '\tif (pending && pScrPriv->rrOutputSetProperty &&\n'
  '\t    !pScrPriv->rrOutputSetProperty(output->pScreen, output,',
  '\tif (pending &&\n\t    !xddx_rr_set_property(output->pScreen, output,',
  1),
 ('Q10',
  'rrproperty.c',
  '\t    if (new_value.data)\n\t\txfree (new_value.data);\n\t    return (BadValue);',
  '\t    if (new_value.data)\n'
  '\t\txfree (new_value.data);\n'
  '            if (add) RRDestroyOutputProperty(prop);\n'
  '\t    return (BadValue);',
  1),
 ('Q11',
  'rrproperty.c',
  '    size_in_bytes = format >> 3;',
  '    if (!output || (format != 8 && format != 16 && format != 32) ||\n'
  '        (mode != PropModeReplace && mode != PropModeAppend && mode != PropModePrepend) ||\n'
  '        (len && !value) || len > 0x1000000ul / (unsigned)(format >> 3)) return BadValue;\n'
  '    size_in_bytes = format >> 3;',
  1),
 ('Q12',
  'rrproperty.c',
  '    if (mode == PropModeReplace || len > 0)',
  '    if (total_len > 0x1000000ul / (unsigned)size_in_bytes) {\n'
  '        if (add) RRDestroyOutputProperty(prop);\n'
  '        return BadAlloc;\n'
  '    }\n'
  '    if (mode == PropModeReplace || len > 0)',
  1),
 ('Q13', 'rrproperty.c', '\tnew_value.size = len;', '\tnew_value.size = total_len;', 1),
 ('Q14',
  'rrproperty.c',
  'old_data = (pointer) (((char *) new_value.data) + \n'
  '\t\t\t\t  (prop_value->size * size_in_bytes));',
  'old_data = (pointer) (((char *) new_value.data) +\n'
  '                                  (len * size_in_bytes));',
  1),
 ('Q15',
  'rrproperty.c',
  '\t\t     pending_value->size))',
  '\t\t     pending_value->size * (pending_value->format >> 3)))',
  1),
 ('Q20',
  'rrproperty.c',
  '\t    !memcmp (pending_value->data, current_value->data,\n'
  '\t\t     pending_value->size * (pending_value->format >> 3)))',
  '\t    (!pending_value->size || !memcmp (pending_value->data, current_value->data,\n'
  '\t\t     pending_value->size * (pending_value->format >> 3))))'),
 ('Q16',
  'rrproperty.c',
  '    if (!prop)\n    {\n        prop = RRCreateOutputProperty (property);',
  '    if (!output || num_values < 0 || num_values > 0x1000000 / (int)sizeof(INT32) ||\n'
  '        (num_values && !values)) return BadValue;\n'
  '    if (range && (num_values & 1)) return BadMatch;\n'
  '    if (!prop)\n'
  '    {\n'
  '        prop = RRCreateOutputProperty (property);',
  1),
 ('Q17',
  'rrproperty.c',
  '    if (!new_values && num_values)\n\treturn BadAlloc;',
  '    if (!new_values && num_values) {\n'
  '        if (add) RRDestroyOutputProperty(prop);\n'
  '        return BadAlloc;\n'
  '    }',
  1),
 ('Q18',
  'rrproperty.c',
  '\t    ret = FALSE;\n    }\n    return ret;',
  '            ret = FALSE;\n    }\n    output->pendingProperties = !ret;\n    return ret;',
  1),
 ('Q19',
  'rrproperty.c',
  '    for (prop = output->properties; prop; prop = prop->next)',
  '    if (!output) return NULL;\n    for (prop = output->properties; prop; prop = prop->next)',
  1)]

# Checked damage reports and packed copies over the one shared region core.
SOURCES['damage.c'] = (HEADERS / 'src' / 'damage.c', 'xorg-server-1.7.7/miext/damage/damage.c')
SELECT['damage.c'] = ('static void\ndamageReportDamage',
 'void\nDamageEmpty',
 'RegionPtr\nDamageRegion',
 'RegionPtr\nDamagePendingRegion',
 'void\nDamageDamageRegion',
 'void\nDamageSetReportAfterOp')
SOURCES['shpacked.c'] = (HEADERS / 'src' / 'shpacked.c', 'xorg-server-1.7.7/miext/shadow/shpacked.c')
SOURCES['shrotate.c'] = (HEADERS / 'src' / 'shrotate.c', 'xorg-server-1.7.7/miext/shadow/shrotate.c')
PATCHES += [
 ('W7', 'shrotate.c',
  '    fbGetDrawable (&pShadow->drawable, shaBits, shaStride, shaBpp, shaXoff, shaYoff);',
  '    shaBits = pShadow->devPrivate.ptr; shaStride = pShadow->devKind / sizeof(FbBits);\n'
  '    shaBpp = pShadow->drawable.bitsPerPixel; shaXoff = shaYoff = 0;'),
 ('W8', 'shrotate.c', 'shadowUpdateRotatePacked (ScreenPtr', 'xddx_shadow_rotate_core (ScreenPtr'),
 ('W9', 'shrotate.c', '    FbBits\t*shaLine, *sha;', '    int64_t shaLine, sha; /* signed word indices, including padding */'),
 ('W10', 'shrotate.c',
  '\tshaLine = (shaBits + \n\t\t   sha_y1 * shaStride + \n\t\t   ((sha_x1 * shaBpp) >> FB_SHIFT));',
  '\tshaLine = sha_y1 * shaStride + ((sha_x1 * shaBpp) >> FB_SHIFT);'),
 ('W11', 'shrotate.c', '\t\ti = (winSize >> 2);',
  '\t\tif (!win || xddx_current->fault || winSize < sizeof(FbBits) ||\n'
  '                    winSize % sizeof(FbBits) || (uintptr_t)win % sizeof(FbBits)) {\n'
  '                    if (!xddx_current->fault) xddx_current->fault = "shadow_window_failed";\n'
  '                    return;\n'
  '                }\n'
  '\t\ti = (winSize >> 2);'),
 ('W12', 'shrotate.c', '\t\twhile (i--)\n',
  '                int output_x = (scr_x - i) * pixelsPerBits;\n\t\twhile (i--)\n'),
 ('W13', 'shrotate.c',
  '\t\t\tbits = FbScrLeft(bits, shaBpp);\n\t\t\tbits |= FbScrRight (*sha, shaShift) & shaMask;',
  '\t\t\tbits = shaBpp == FB_UNIT ? 0 : FbScrLeft(bits, shaBpp);\n'
  '                        /* Word-rounded output padding has no source pixel. */\n'
  '                        if (output_x < ((x_dir == LEFT_TO_RIGHT || x_dir == RIGHT_TO_LEFT) ? shaWidth : shaHeight))\n'
  '\t\t\t    bits |= FbScrRight (shaBits[sha], shaShift) & shaMask;\n'
  '                        output_x++;'),
 ('W14', 'shrotate.c', '\t\twin = (FbBits *) (*pBuf->window)',
  '\t\twinSize = 0; /* A callback must publish its range on every call. */\n'
  '\t\twin = (FbBits *) (*pBuf->window)')]
PATCHES += [('W3',
  'shpacked.c',
  '    fbGetDrawable (&pShadow->drawable, shaBase, shaStride, shaBpp, shaXoff, shaYoff);',
  '    shaBase = pShadow->devPrivate.ptr; shaStride = pShadow->devKind / sizeof(FbBits);\n'
  '    shaBpp = pShadow->drawable.bitsPerPixel; shaXoff = shaYoff = 0;'),
 ('W4',
  'shpacked.c',
  'if(!winBase)\n\t\t\treturn;',
  'if (!winBase || xddx_current->fault || winSize < sizeof(FbBits) ||\n'
  '                        winSize % sizeof(FbBits) || (uintptr_t)winBase % sizeof(FbBits)) {\n'
  '                        if (!xddx_current->fault) xddx_current->fault = '
  '"shadow_window_failed";\n'
  '                        return;\n'
  '                    }'),
 ('W6', 'shpacked.c', 'shadowUpdatePacked (ScreenPtr', 'xddx_shadow_update_core (ScreenPtr'),
 ('W5',
  'damage.c',
  '(*pDamage->damageReport) (',
  'if (!xddx_current->fault) (*pDamage->damageReport) (',
  4)]

PATCHES += [('H24', 'xf86Cursors.c',
    'xf86_config->cursor_image = xalloc (max_width * max_height * 4);',
    'xf86_config->cursor_image = xalloc (xddx_cursor_scratch_bytes(scrn, max_width, max_height, flags));')]

PATCHES += [('H25', 'xf86Cursors.c',
    'get_bit (src, stride, flags, xin, yin, ',
    'xddx_cursor_get_bit (src, stride, flags, cursor_info->MaxHeight, xin, yin, ', 2)]

PATCHES += [('H26', 'xf86Cursors.c',
    'get_bit(src, stride, flags, xin, yin, ',
    'xddx_cursor_get_bit(src, stride, flags, cursor_info->MaxHeight, xin, yin, ', 2),
    ('H27', 'xf86Cursors.c',
    'set_bit(cursor_image, stride, flags, x, y, ',
    'xddx_cursor_set_bit(cursor_image, stride, flags, cursor_info->MaxHeight, x, y, ', 2),
    ('H28', 'xf86Cursors.c', '    int t;\n    \n    if (rotation & RR_Reflect_X)',
     '    int t;\n\n    if (rotation & RR_Reflect_X)')]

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
    expected = files(tree)
    if tree.resolve() == HEADERS.resolve():
        # The archive is attested too, but is not an extracted source path.
        expected = sorted([*expected, archive.name])
    if rewrite:
        sums.write_text(''.join('%s  %s\n' % (digest(tree / n), n) for n in expected))
    listed = dict(reversed(row.split('  ', 1)) for row in sums.read_text().splitlines())
    if sorted(listed) != expected:
        raise SystemExit('%s: imported file inventory changed: %s' % (tree.name, sorted(set(listed) ^ set(expected))))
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
        if name in SELECT:
            fragments = [text[:text.index('*/') + 2]]
            for function in SELECT[name]:
                anchor = '\n' + function + '(' if '\n' + function + '(' in text else '\n' + function + ' ('
                if text.count(anchor) != 1:
                    raise ValueError('function must match exactly once: ' + function)
                start = text.index(anchor) + 1
                end = text.index('\n}\n', start) + 3
                line = text.count('\n', 0, start) + 1
                fragments.append('#line %d "%s"\n' % (line, label) + text[start:end])
            text = '\n\n'.join(fragments) + '\n'
            applied.append('U0(selected-whole-definitions)')
        for patch in patches:
            ident, target, old, new = patch[:4]
            count = patch[4] if len(patch) == 5 else 1
            if target != name:
                continue
            if text.count(old) != count:
                raise ValueError('patch %s does not match exactly %d times' % (ident, count))
            text = text.replace(old, new)
            applied.append(ident)
        text, includes = INCLUDE.subn(lambda m: '/* CiukiOS I1: ' + m.group(1).strip() + ' */', text)
        if includes:
            applied.insert(0, 'I1(%d)' % includes)
        if name in ('xvmc.c', 'xf86xvmc.c', 'xvdix.h'):
            # MC views preserve pristine inventory bytes separately. Normalize
            # whitespace only; tabs in mixed indentation use their C columns.
            text = '\n'.join(re.sub(r'^[ \t]+', lambda m: m.group().expandtabs(8), line).rstrip()
                             for line in text.splitlines()).rstrip() + '\n'
        if name in ('xf86Crtc.c', 'rrtransform.c'):
            text = '\n'.join(line.rstrip() for line in text.splitlines()).rstrip() + '\n'
            if name == 'rrtransform.c':
                applied.append('R4(trailing-whitespace)')
            applied.append('C5(trailing-whitespace)')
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
                'xf86ModeWidth', 'xf86ModeHeight', 'xf86ModeBandwidth',
                'xf86ValidateModesFlags', 'xf86ValidateModesSize',
                'xf86ValidateModesClocks', 'xf86ValidateModesReducedBlanking',
                'xf86GetConfigModes', 'xf86GetMonitorModes')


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
            matches = list(re.finditer(r'(?m)^(?:static )?(?:DisplayModePtr|Bool|double|void|int|unsigned int|const char \*)\n' + name + r' ?\(.*?^}', text, re.S))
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
            body='\n'.join(line.rstrip() for line in body.split('\n'))
            parts.append('#line %d "%s"\n%s\n' % (text.count('\n', 0, match.start()) + 1, label, body))
    return ''.join(parts).encode('latin-1')


# R1-R4 (RandR transform): labelled T1-T4 until fx-r300 continuation 14;
# T1-T8 already identify the fi1236/msp3430/tda9885 rows of PATCHES.md.
SOURCES['rrtransform.c'] = (HEADERS / 'src/rrtransform.c', 'xorg-server-1.7.7/randr/rrtransform.c')
PATCHES += [
    ('R1', 'rrtransform.c', 'struct pixman_f_transform', 'struct pict_f_transform', 5),
    ('R2', 'rrtransform.c', 'abs (f_transform->m[j][i])', 'fabs (f_transform->m[j][i])'),
    # All exported upstream entries get checked wrappers in transform.c.
    *[('R3', 'rrtransform.c', '\n' + name + ' (', '\nxddx_' + name + '_core (')
      for name in ('RRTransformInit', 'RRTransformFini', 'RRTransformEqual',
                   'RRTransformSetFilter', 'RRTransformCopy', 'RRTransformCompute')],
    ('R3', 'rrtransform.c', 'void\nxddx_', 'static void\nxddx_', 2),
    ('R3', 'rrtransform.c', 'Bool\nxddx_', 'static Bool\nxddx_', 4),
    ('R3', 'rrtransform.c', 'RRTransformSetFilter (dst', 'xddx_RRTransformSetFilter_core (dst', 2),
    # R5: backport of xserver 80d1a548d6ce (2010-06-22, first in 1.9.0,
    # "rotation: fix cursor and overlap of one pixel"): rotations and
    # reflections translate by the whole width/height, not width-1/height-1,
    # so a rotated CRTC no longer shows the frame shifted by one pixel. The
    # same commit's cursor rounding change lives in cursors.c's native
    # position glue (H2). fx-r300 c21, design 21.32.
    *[('R5', 'rrtransform.c', old, new) for old, new in (
        ('\t    f_rot_dx  = height-1;   f_rot_dy  = 0;\n',
         '\t    f_rot_dx  = height;\t    f_rot_dy  = 0; /* CiukiOS R5 */\n'),
        ('\t    rot_dx =  F (height-1); rot_dy  = F (0);\n',
         '\t    rot_dx =  F ( height);  rot_dy  = F (0);\n'),
        ('\t    f_rot_dx  = width - 1;  f_rot_dy  = height - 1;\n',
         '\t    f_rot_dx  = width;\t    f_rot_dy  = height; /* CiukiOS R5 */\n'),
        ('\t    rot_dx  = F (width-1);  rot_dy  = F ( height-1);\n',
         '\t    rot_dx  = F (width);   rot_dy  = F ( height);\n'),
        ('\t    f_rot_dx  = 0;\t    f_rot_dy  = width-1;\n',
         '\t    f_rot_dx  = 0;\t    f_rot_dy  = width; /* CiukiOS R5 */\n'),
        ('\t    rot_dx  = F ( 0);\t    rot_dy  = F ( width-1);\n',
         '\t    rot_dx  = F ( 0);\t    rot_dy  = F ( width);\n'),
        ('\t\tf_scale_dx = width-1;\n\t\tscale_dx = F(width-1);\n',
         '\t\tf_scale_dx = width; /* CiukiOS R5 */\n\t\tscale_dx = F(width);\n'),
        ('\t\tf_scale_dx = height-1;\n\t\tscale_dx = F(height-1);\n',
         '\t\tf_scale_dx = height; /* CiukiOS R5 */\n\t\tscale_dx = F(height);\n'),
        ('\t\tf_scale_dy = height-1;\n\t\tscale_dy = F(height-1);\n',
         '\t\tf_scale_dy = height; /* CiukiOS R5 */\n\t\tscale_dy = F(height);\n'),
        ('\t\tf_scale_dy = width-1;\n\t\tscale_dy = F(width-1);\n',
         '\t\tf_scale_dy = width; /* CiukiOS R5 */\n\t\tscale_dy = F(width);\n'))],
]

def transform_helpers():
    """M1: selected point/composition helpers from pinned pixman 0.46.4.

    M1 supplies private linkage; M3 uses the native record vocabulary.
    M2/M4/M5 add finite row-sum, identity and conversion guards.
    The cursor uses the existing private soft-float runtime. No image or
    compositing implementation is compiled.
    """
    path = ROOT / 'third_party/pixman/pixman-matrix.c'
    if digest(path) != '3b15051488f396aa7c327b80eb60c119f78819582e0592820d329c80e2cf855f':
        raise ValueError('pinned pixman-matrix.c changed')
    text = path.read_text()
    names = ('count_leading_zeros', 'rounded_udiv_128_by_48',
             'rounded_sdiv_128_by_49', 'fixed_64_16_to_int128',
             'fixed_112_16_to_fixed_48_16', 'pixman_transform_point_31_16',
             'pixman_transform_point', 'pixman_f_transform_point',
             # fx-r300 continuation 20 (21.32, PATCHES.md X5): xf86Rotate.c's bounds.
             'pixman_transform_bounds', 'pixman_f_transform_bounds',
             'pixman_transform_init_identity', 'pixman_transform_multiply',
             'pixman_transform_init_scale', 'fixed_inverse', 'pixman_transform_scale',
             'pixman_transform_init_rotate', 'pixman_transform_rotate',
             'pixman_transform_init_translate', 'pixman_transform_translate',
             'within_epsilon', 'pixman_transform_is_identity',
             'pixman_f_transform_from_pixman_transform', 'pixman_transform_from_pixman_f_transform',
             'pixman_f_transform_invert', 'pixman_f_transform_multiply',
             'pixman_f_transform_init_scale', 'pixman_f_transform_scale',
             'pixman_f_transform_init_rotate', 'pixman_f_transform_rotate',
             'pixman_f_transform_init_translate', 'pixman_f_transform_translate',
             'pixman_f_transform_init_identity')
    parts = ['/* Generated by xddx/generate.py, M1-M5; see pixman/PATCHES.md.\n'
             ' * Source sha256 ' + digest(path) + '. Do not edit. */\n',
             text[:text.index('*/') + 2] + '\n',
             '#define F(x) ((pixman_fixed_t)((x) * 65536))\n'
             '#define IS_SAME(a,b) within_epsilon(a,b,2)\n'
             '#define IS_ZERO(a) within_epsilon(a,0,2)\n']
    for name in names:
        pattern = (r'(?m)^(?:static (?:force_inline |inline )?(?:int|uint64_t|int64_t|void|pixman_fixed_48_16_t|pixman_fixed_t|pixman_bool_t)'
                   r'|PIXMAN_EXPORT (?:pixman_bool_t|void))\n' + name + r' \(.*?^}')
        matches = list(re.finditer(pattern, text, re.S))
        if len(matches) != 1:
            raise ValueError('M1 selection changed: ' + name)
        match = matches[0]
        body = match.group()
        # M3: one native record type at every call boundary; no alias casts.
        body = body.replace('struct pixman_transform', 'PictTransform')
        body = body.replace('struct pixman_f_transform', 'struct pict_f_transform')
        body = body.replace('struct pixman_box16', 'BoxRec')
        if name == 'within_epsilon':
            body = body.replace('    pixman_fixed_t t = a - b;', '    int64_t t = (int64_t)a - b; /* M4 */')
        if name == 'pixman_transform_from_pixman_f_transform':
            body = body.replace('if (d < -32767.0 || d > 32767.0)',
                                'if (!xddx_double_finite(d) || d < -32767.0 || d > 32767.0) /* M5 */')
        if name == 'pixman_f_transform_point':
            old = '    if (!result.v[2])'
            assert body.count(old) == 1
            body = body.replace(old, '    if (!result.v[2] || !xddx_double_finite(result.v[0]) ||\n'
                '        !xddx_double_finite(result.v[1]) || !xddx_double_finite(result.v[2]))')
        parts.append('#line %d "pixman-0.46.4/pixman/pixman-matrix.c"\n%s\n' %
                     (text.count('\n', 0, match.start()) + 1, body))
    parts.append('#undef F\n#undef IS_SAME\n#undef IS_ZERO\n')
    return ''.join(parts).encode()


OTHER_GENERATORS = frozenset({'libdrm_legacy.c.inc'})


def write(folder, views, check):
    for name, content in views.items():
        path = folder / (name + '.inc')  # .inc: never picked up as a kernel source
        if check:
            if not path.exists() or path.read_bytes() != content:
                raise ValueError('stale generated view: ' + str(path))
        else:
            path.write_bytes(content)
    if check:
        # gen/libdrm_legacy.c.inc is drm_legacy_generate.py's view (checked
        # there, test_xddx_drm_legacy.py); every other file is this script's.
        extra = {p.name for p in folder.iterdir()} - {name + '.inc' for name in views} - OTHER_GENERATORS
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


# Whole pinned XvMC bridge/extension; native lifetime adaptations only.
runpy.run_path(str(HERE / 'xvmc_generate.py'))['configure'](SOURCES, SELECT, PATCHES, HEADERS)


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    trees = [(ROOT / a) if not Path(a).is_absolute() else Path(a) for a in args] or [XSERVER, ROOT / 'third_party/xf86-video-vesa-2.3.0', ROOT / 'third_party/xf86-video-s3virge-1.10.4']
    native_views('--check' in sys.argv)
    counted = [(t.name, verify(t, '--sums' in sys.argv)) for t in trees]
    views = render(SOURCES, PATCHES)
    views['mode_helpers.c'] = mode_helpers()
    views['pixman-matrix.c'] = transform_helpers()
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
