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
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
HEADERS = ROOT / 'third_party/xorg-server-headers'
XSERVER = HEADERS
INCLUDE = re.compile(r'(?m)^([ \t]*#[ \t]*include\b[^\n]*)$')

SOURCES = {
    'pixman-region.c': (ROOT / 'third_party/pixman/pixman-region.c', 'pixman-0.46.4/pixman/pixman-region.c'),
    'shpacked.c': (HEADERS / 'src/shpacked.c', 'xorg-server-1.7.7/miext/shadow/shpacked.c'),
    'damage.c': (HEADERS / 'src/damage.c', 'xorg-server-1.7.7/miext/damage/damage.c'),
    'xf86Cursors.c': (HEADERS / 'src/xf86Cursors.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Cursors.c'),
    'rrtransform.c': (HEADERS / 'src/rrtransform.c', 'xorg-server-1.7.7/randr/rrtransform.c'),
    'randr.c': (HEADERS / 'src/randr.c', 'xorg-server-1.7.7/randr/randr.c'),
    'rrcrtc.c': (HEADERS / 'src/rrcrtc.c', 'xorg-server-1.7.7/randr/rrcrtc.c'),
    'xf86RandR12.c': (HEADERS / 'src/xf86RandR12.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86RandR12.c'),
    'xf86Mode.c': (HEADERS / 'src/xf86Mode.c', 'xorg-server-1.7.7/hw/xfree86/common/xf86Mode.c'),
    'rrproperty.c': (HEADERS / 'src/rrproperty.c', 'xorg-server-1.7.7/randr/rrproperty.c'),
    'xf86EdidModes.c': (HEADERS / 'src/xf86EdidModes.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86EdidModes.c'),
    'xf86gtf.c': (HEADERS / 'src/xf86gtf.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86gtf.c'),
    'WaitFor.c': (HEADERS / 'src/WaitFor.c', 'xorg-server-1.7.7/os/WaitFor.c'),
    'fi1236.c': (HEADERS / 'src/fi1236.c', 'xorg-server-1.7.7/hw/xfree86/i2c/fi1236.c'),
    'msp3430.c': (HEADERS / 'src/msp3430.c', 'xorg-server-1.7.7/hw/xfree86/i2c/msp3430.c'),
    'tda9885.c': (HEADERS / 'src/tda9885.c', 'xorg-server-1.7.7/hw/xfree86/i2c/tda9885.c'),
    'uda1380.c': (HEADERS / 'src/uda1380.c', 'xorg-server-1.7.7/hw/xfree86/i2c/uda1380.c'),

    'xf86Crtc.c': (HEADERS / 'src/xf86Crtc.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Crtc.c'),
    'xf86Modes.c': (HEADERS / 'src/xf86Modes.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86Modes.c'),
    'ddc.c': (HEADERS / 'src/ddc.c', 'xorg-server-1.7.7/hw/xfree86/ddc/ddc.c'),
    'xf86i2c.c': (HEADERS / 'src/xf86i2c.c', 'xorg-server-1.7.7/hw/xfree86/i2c/xf86i2c.c'),
    'xf86cvt.c': (HEADERS / 'src/xf86cvt.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86cvt.c'),
    'interpret_edid.c': (HEADERS / 'src/interpret_edid.c', 'xorg-server-1.7.7/hw/xfree86/ddc/interpret_edid.c'),
    'vbe.h': (HEADERS / 'include/vbe.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.h'),
    'vbeModes.h': (HEADERS / 'include/vbeModes.h', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.h'),
    'vbe.c': (HEADERS / 'src/vbe.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbe.c'),
    'vbeModes.c': (HEADERS / 'src/vbeModes.c', 'xorg-server-1.7.7/hw/xfree86/vbe/vbeModes.c'),
}
# Standalone mode utilities consumed by the native DDX ABI. The server's
# command-line/configuration parser and global mode database are not imported.
# Extract whole function definitions, including their original return types;
# the unmodified complete file remains in the hashed inventory.
SELECT = {'damage.c': ('static void\ndamageReportDamage', 'void\nDamageEmpty', 'RegionPtr\nDamageRegion', 'RegionPtr\nDamagePendingRegion', 'void\nDamageDamageRegion', 'void\nDamageSetReportAfterOp'), 'xf86Cursors.c': ('static int\ncursor_bitpos', 'static CARD8\nget_bit', 'static void\nset_bit', 'static void\nxf86_crtc_rotate_coord', 'static void\nxf86_crtc_convert_cursor_to_argb', 'static void\nxf86_set_cursor_colors', 'static void\nxf86_crtc_hide_cursor', 'void\nxf86_hide_cursors', 'static void\nxf86_crtc_show_cursor', 'void\nxf86_show_cursors', 'static void\nxf86_crtc_set_cursor_position', 'static void\nxf86_set_cursor_position', 'static void\nxf86_crtc_load_cursor_image', 'static void\nxf86_load_cursor_image', 'static void\nxf86_crtc_load_cursor_argb', 'static void\nxf86_load_cursor_argb', 'Bool\nxf86_cursors_init'), 'rrtransform.c': ('void\nRRTransformInit', 'void\nRRTransformFini', 'Bool\nRRTransformEqual', 'Bool\nRRTransformSetFilter', 'Bool\nRRTransformCopy'), 'randr.c': ('RROutputPtr\nRRFirstOutput',),
    'rrcrtc.c': ('Bool\nRRCrtcGammaSet',),
    'xf86RandR12.c': ('static Bool\nxf86RandR12CrtcSetGamma', 'Bool\nxf86RandR12PreInit'),
    'xf86Mode.c': ('const char *\nxf86ModeStatusToString', 'void\nxf86DeleteMode',), 'rrproperty.c': (
    'static void\nRRInitOutputPropertyValue', 'static RRPropertyPtr\nRRCreateOutputProperty',
    'static void\nRRDestroyOutputProperty', 'void\nRRDeleteAllOutputProperties',
    'void\nRRDeleteOutputProperty', 'RRPropertyPtr\nRRQueryOutputProperty',
    'RRPropertyValuePtr\nRRGetOutputProperty', 'int\nRRConfigureOutputProperty',
    'int\nRRChangeOutputProperty', 'Bool\nRRPostPendingProperties',
), 'WaitFor.c': (
    'static void\nDoTimer', 'OsTimerPtr\nTimerSet', 'Bool\nTimerForce',
    'void\nTimerCancel', 'void\nTimerFree', 'void\nTimerCheck',
), 'xf86Crtc.c': (
    'void\nxf86CrtcConfigInit', 'void\nxf86CrtcSetSizeRange',
    'xf86CrtcPtr\nxf86CrtcCreate', 'void\nxf86CrtcDestroy',
    'Bool\nxf86CrtcInUse', 'void\nxf86DPMSSet', 'void\nxf86CrtcSetScreenSubpixelOrder',
    'Bool\nxf86CrtcSetModeTransform', 'Bool\nxf86CrtcSetMode',
    'static void\nxf86PrepareOutputs', 'static void\nxf86PrepareCrtcs',
    'void\nxf86DisableUnusedFunctions', 'DisplayModePtr\nxf86OutputFindClosestMode',
    'Bool\nxf86SetDesiredModes', 'Bool\nxf86SetSingleMode',
    'static Bool\nxf86OutputIgnored', 'xf86OutputPtr\nxf86OutputCreate',
    'void\nxf86OutputDestroy', 'static void\nxf86OutputSetEDIDProperty', 'void\nxf86OutputSetEDID',
    'DisplayModePtr\nxf86OutputGetEDIDModes', 'xf86MonPtr\nxf86OutputGetEDID',
), 'xf86Modes.c': (
    'double\nxf86ModeHSync', 'double\nxf86ModeVRefresh',
    'int\nxf86ModeWidth', 'int\nxf86ModeHeight',
    'unsigned int\nxf86ModeBandwidth', 'DisplayModePtr\nxf86DuplicateMode',
    'void\nxf86SetModeDefaultName',
    'Bool\nxf86ModesEqual', 'DisplayModePtr\nxf86ModesAdd',
    'DisplayModePtr\nxf86DuplicateModes',
    'void\nxf86ValidateModesFlags', 'void\nxf86ValidateModesSize',
    'void\nxf86ValidateModesSync', 'void\nxf86ValidateModesClocks',
    'void\nxf86ValidateModesReducedBlanking', 'void\nxf86PruneInvalidModes',
    'Bool\nxf86ModeIsReduced', 'DisplayModePtr\nxf86PruneDuplicateModes',
    'static void\nadd', 'void\nxf86PrintModeline',
)}
SOURCES['exa.c'] = (HEADERS / 'src/exa.c', 'xorg-server-1.7.7/exa/exa.c')
SELECT['exa.c'] = ('ExaDriverPtr\nexaDriverAlloc', 'unsigned long\nexaGetPixmapPitch')
SOURCES['dri.c'] = (HEADERS / 'src/dri.c', 'xorg-server-1.7.7/hw/xfree86/dri/dri.c')
SELECT['dri.c'] = ('DRIInfoPtr\nDRICreateInfoRec', 'void\nDRIDestroyInfoRec', 'void\nDRIQueryVersion',
                   'void\nDRIMoveBuffersHelper', 'char *\nDRICreatePCIBusID')
SOURCES['xf86xvmc.c'] = (HEADERS / 'src/xf86xvmc.c', 'xorg-server-1.7.7/hw/xfree86/common/xf86xvmc.c')
SELECT['xf86xvmc.c'] = ('XF86MCAdaptorPtr xf86XvMCCreateAdaptorRec', 'void xf86XvMCDestroyAdaptorRec')
SOURCES['xf86DiDGA.c'] = (HEADERS / 'src/xf86DiDGA.c', 'xorg-server-1.7.7/hw/xfree86/modes/xf86DiDGA.c')
SELECT['xf86DiDGA.c'] = ('static Bool\nxf86_dga_get_modes', 'Bool\n_xf86_di_dga_reinit_internal', 'Bool\nxf86DiDGAInit', 'Bool\nxf86DiDGAReInit')
SOURCES['xf86Initial.c'] = SOURCES['xf86Crtc.c']
SELECT['xf86Initial.c'] = (
    'Bool\nxf86_crtc_supports_gamma',
    'static Bool\nxf86OutputEnabled',
    'static Rotation\nxf86OutputInitialRotation',
    'static DisplayModePtr\nxf86DefaultMode',
    'static DisplayModePtr\nxf86ClosestMode',
    'static DisplayModePtr\nxf86OutputHasPreferredMode',
    'static DisplayModePtr\nxf86OutputHasUserPreferredMode',
    'static int\nxf86PickCrtcs',
    'static void\nxf86DefaultScreenLimits',
    'static Bool\nxf86UserConfiguredOutputs',
    'static Bool\nxf86InitialOutputPositions',
    'static void\nxf86InitialPanning',
    'static int\nxf86ModeCompare',
    'static DisplayModePtr\nxf86SortModes',
    'static char *\npreferredMode',
    'static void\nGuessRangeFromModes',
    'void\nxf86ProbeOutputModes',
    'static DisplayModePtr\nbiggestMode',
    'static xf86OutputPtr\nSetCompatOutput',
    'void\nxf86SetScrnInfoModes',
    'static void\nxf86CollectEnabledOutputs',
    'static Bool\nnextEnabledOutput',
    'static Bool\naspectMatch',
    'static DisplayModePtr\nnextAspectMode',
    'static DisplayModePtr\nbestModeForAspect',
    'static Bool\nxf86TargetPreferred',
    'static Bool\nxf86TargetAspect',
    'static Bool\nxf86TargetFallback',
    'static Bool\nxf86TargetUserpref',
    'static Bool\nxf86CrtcSetInitialGamma',
    'static Bool\nxf86OutputSetInitialGamma',
    'Bool\nxf86InitialConfiguration',
)
# (id, file, upstream text, replacement); explained in
# third_party/xorg-server-headers/PATCHES.md
PATCHES = [('S1',
  'xf86Crtc.c',
  'xf86CrtcSetModeTransform (xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation,',
  'xddx_crtc_mode_core (xf86CrtcPtr crtc, DisplayModePtr mode, Rotation rotation,'),
 ('S2',
  'xf86Crtc.c',
  '    adjusted_mode = xf86DuplicateMode(mode);',
  '    adjusted_mode = xf86DuplicateMode(mode);\n    if (!adjusted_mode) return FALSE;'),
 ('S3',
  'xf86Crtc.c',
  'if (!output->funcs->mode_fixup(output, mode, adjusted_mode))',
  'if (!output->funcs->mode_fixup(output, mode, adjusted_mode) || xddx_current->fault)'),
 ('S4',
  'xf86Crtc.c',
  'if (!crtc->funcs->mode_fixup(crtc, mode, adjusted_mode))',
  'if (!crtc->funcs->mode_fixup(crtc, mode, adjusted_mode) || xddx_current->fault)'),
 ('S5',
  'xf86Crtc.c',
  '    didLock = crtc->funcs->lock (crtc);',
  '    didLock = crtc->funcs->lock (crtc);\n    if (xddx_current->fault) goto done;'),
 ('S6', 'xf86Crtc.c', 'xf86CrtcRotate (crtc)', 'xddx_crtc_identity (crtc)'),
 ('S7',
  'xf86Crtc.c',
  'output->funcs->prepare(output);',
  '{ xddx_current->mode_effects++; output->funcs->prepare(output); if (xddx_current->fault) goto '
  'done; }'),
 ('S8',
  'xf86Crtc.c',
  'crtc->funcs->prepare(crtc);',
  '{ xddx_current->mode_effects++; crtc->funcs->prepare(crtc); if (xddx_current->fault) goto done; '
  '}'),
 ('S9',
  'xf86Crtc.c',
  'crtc->funcs->mode_set(crtc, mode, adjusted_mode, crtc->x, crtc->y);',
  '{ xddx_current->mode_effects++; crtc->funcs->mode_set(crtc, mode, adjusted_mode, crtc->x, '
  'crtc->y); if (xddx_current->fault) goto done; }'),
 ('S10',
  'xf86Crtc.c',
  'output->funcs->mode_set(output, mode, adjusted_mode);',
  '{ xddx_current->mode_effects++; output->funcs->mode_set(output, mode, adjusted_mode); if '
  '(xddx_current->fault) goto done; }'),
 ('S11',
  'xf86Crtc.c',
  'crtc->funcs->commit(crtc);',
  '{ xddx_current->mode_effects++; crtc->funcs->commit(crtc); if (xddx_current->fault) goto done; '
  '}'),
 ('S12',
  'xf86Crtc.c',
  'output->funcs->commit(output);',
  '{ xddx_current->mode_effects++; output->funcs->commit(output); if (xddx_current->fault) goto '
  'done; }'),
 ('S13',
  'xf86Crtc.c',
  '    if (!crtc->active)\n'
  '\tcrtc->funcs->gamma_set(crtc, crtc->gamma_red, crtc->gamma_green,\n'
  '                                            crtc->gamma_blue, crtc->gamma_size);',
  '    if (!crtc->active) {\n'
  '        xddx_current->mode_effects++;\n'
  '        crtc->funcs->gamma_set(crtc, crtc->gamma_red, crtc->gamma_green, crtc->gamma_blue, '
  'crtc->gamma_size);\n'
  '        if (xddx_current->fault) goto done;\n'
  '    }'),
 ('S14',
  'xf86Crtc.c',
  '    if (ret) {\n\tcrtc->active',
  '    ret = ret && !xddx_current->fault;\n    if (ret) {\n\tcrtc->active'),
 ('S15',
  'xf86Crtc.c',
  '    return ret;',
  '    if (saved_transform_present) RRTransformFini(&saved_transform);\n'
  '    return ret && !xddx_current->fault;'),
 ('S16',
  'xf86Crtc.c',
  '    crtc->gamma_blue = crtc->gamma_green + crtc->gamma_size;',
  '    crtc->gamma_blue = crtc->gamma_green + crtc->gamma_size;\n'
  '    for (int g = 0; g < crtc->gamma_size; g++)\n'
  '        crtc->gamma_red[g] = crtc->gamma_green[g] = crtc->gamma_blue[g] = (CARD16)(g * 256);'),
 ('S17',
  'xf86Crtc.c',
  'xf86SetDesiredModes (ScrnInfoPtr scrn)',
  'xddx_desired_modes_core (ScrnInfoPtr scrn)'),
 ('S18',
  'xf86Crtc.c',
  "\t/* Mark that we'll need to re-set the mode for sure */\n"
  '\tmemset(&crtc->mode, 0, sizeof(crtc->mode));',
  '\t/* No skip-equal test exists here; retain the old record for rollback. */'),
 ('S19',
  'xf86Crtc.c',
  'xf86SetSingleMode (ScrnInfoPtr pScrn, DisplayModePtr desired, Rotation rotation)',
  'xddx_single_mode_core (ScrnInfoPtr pScrn, DisplayModePtr desired, Rotation rotation)'),
 ('S20', 'xf86Crtc.c', '\t    ok = FALSE;', '            { ok = FALSE; break; }'),
 ('S21',
  'xf86Crtc.c',
  '\t    xf86RotateDestroy(crtc);',
  '        /* Identity-only native dispatch allocates no rotation shadow. */'),
 ('S22', 'xf86Crtc.c', '\txf86_crtc_notify(pScrn->pScreen);', '        xddx_mode_notify(pScrn);'),
 ('S23',
  'xf86Crtc.c',
  '    xf86RandR12TellChanged (pScrn->pScreen);',
  '    if (ok) xddx_mode_notify(pScrn);'),
 ('S24',
  'xf86Crtc.c',
  '(*output->funcs->dpms)(output, DPMSModeOff);',
  '{ xddx_current->mode_effects++; (*output->funcs->dpms)(output, DPMSModeOff); if '
  '(xddx_current->fault) return; }',
  2),
 ('S25',
  'xf86Crtc.c',
  '(*crtc->funcs->dpms)(crtc, DPMSModeOff);',
  '{ xddx_current->mode_effects++; (*crtc->funcs->dpms)(crtc, DPMSModeOff); if '
  '(xddx_current->fault) return; }',
  2),
 ('S26',
  'xf86Crtc.c',
  '    for (c = 0; c < config->num_crtc; c++)\n    {\n\txf86OutputPtr\toutput = NULL;',
  '    if (xddx_current->fault) return FALSE;\n'
  '    for (c = 0; c < config->num_crtc; c++)\n'
  '    {\n'
  '\txf86OutputPtr\toutput = NULL;'),
 ('S27',
  'rrtransform.c',
  '    if (transform->params)\n\txfree (transform->params);',
  '    if (transform->params) xfree(transform->params);\n'
  '    transform->params = NULL; transform->nparams = 0;'),
 ('S28',
  'rrtransform.c',
  '    xFixed  *new_params;',
  '    xFixed *new_params;\n'
  '    if (!dst || nparams < 0 || nparams > 65536 || (nparams && !params)) return FALSE;'),
 ('S29',
  'xf86Crtc.c',
  '\t    crtc->funcs->dpms(crtc, DPMSModeOff);',
  '            { xddx_current->mode_effects++; crtc->funcs->dpms(crtc, DPMSModeOff); if '
  '(xddx_current->fault) return; }')] + [('S30', 'xf86Crtc.c', '#if RANDR_GET_CRTC_INTERFACE\n\txf86CrtcPtr\tcrtc = config->crtc[c];', '        xf86CrtcPtr crtc = config->crtc[c];\n#if RANDR_GET_CRTC_INTERFACE'),
('N21',
  'randr.c',
  '    rrScrPriv(pScreen);',
  '    rrScrPriv(pScreen);\n    if (!pScrPriv) return NULL;'),
 ('N22',
  'rrcrtc.c',
  '    Bool\tret = TRUE;',
  '    if (!crtc || crtc->gammaSize <= 0 || crtc->gammaSize > 65536 ||\n'
  '        !crtc->gammaRed || !crtc->gammaGreen || !crtc->gammaBlue || !red || !green || !blue) '
  'return FALSE;\n'
  '    Bool\tret = TRUE;'),
 ('N23',
  'rrcrtc.c',
  '\tif (pScrPriv->rrCrtcSetGamma)',
  '\tif (!pScrPriv || !pScrPriv->rrCrtcSetGamma) return FALSE;\n\tif (pScrPriv->rrCrtcSetGamma)'),
 ('N24',
  'rrcrtc.c',
  '    return ret;',
  '    return ret && !(xddx_current && xddx_current->fault);'),
 ('N25',
  'xf86RandR12.c',
  '    if (crtc->funcs->gamma_set == NULL)',
  '    if (!crtc || crtc->funcs->gamma_set == NULL)'),
 ('N26',
  'xf86RandR12.c',
  'realloc(crtc->gamma_red, 3 * crtc->gamma_size * sizeof (CARD16))',
  'xddx_realloc(crtc->gamma_red, 3 * randr_crtc->gammaSize * sizeof (CARD16))'),
 ('N27',
  'xf86RandR12.c',
  'crtc->gamma_green = crtc->gamma_red + crtc->gamma_size;',
  'crtc->gamma_green = crtc->gamma_red + randr_crtc->gammaSize;'),
 ('N28',
  'xf86RandR12.c',
  'crtc->gamma_blue = crtc->gamma_green + crtc->gamma_size;',
  'crtc->gamma_blue = crtc->gamma_green + randr_crtc->gammaSize;'),
 ('U3',
  'xf86Modes.c',
  '    *p = xnfrealloc(*p, strlen(*p) + strlen(new) + 2);',
  '    char *next = xnfrealloc(*p, strlen(*p) + strlen(new) + 2);\n'
  '    if (!next) return;\n'
  '    *p = next;'),
 ('U4',
  'xf86Modes.c',
  '    char *flags = xnfcalloc(1, 1);',
  '    char *flags = xnfcalloc(1, 1);\n    if (!flags) return;'),
 ('N1', 'rrproperty.c', '    xRROutputPropertyNotifyEvent    event;\n', '', 3),
 ('N2',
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
 ('N3',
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
 ('N4',
  'rrproperty.c',
  '    if (prop->valid_values)\n\txfree(prop->valid_values);\n    xfree(prop);',
  '    xfree(prop);',
  1),
 ('N5',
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
 ('N6', 'rrproperty.c', '    rrScrPrivPtr    pScrPriv = rrGetScrPriv(output->pScreen);\n', '', 1),
 ('N7',
  'rrproperty.c',
  '    rrScrPrivPtr\t\t    pScrPriv = rrGetScrPriv(output->pScreen);\n',
  '',
  1),
 ('N8',
  'rrproperty.c',
  '\tif (pScrPriv->rrOutputGetProperty)\n'
  '\t    pScrPriv->rrOutputGetProperty(output->pScreen, output,\n'
  '\t\t\t\t\t  prop->propertyName);',
  '        xddx_rr_get_property(output->pScreen, output, prop->propertyName);',
  1),
 ('N9',
  'rrproperty.c',
  '\tif (pending && pScrPriv->rrOutputSetProperty &&\n'
  '\t    !pScrPriv->rrOutputSetProperty(output->pScreen, output,',
  '\tif (pending &&\n\t    !xddx_rr_set_property(output->pScreen, output,',
  1),
 ('N10',
  'rrproperty.c',
  '\t    if (new_value.data)\n\t\txfree (new_value.data);\n\t    return (BadValue);',
  '\t    if (new_value.data)\n'
  '\t\txfree (new_value.data);\n'
  '            if (add) RRDestroyOutputProperty(prop);\n'
  '\t    return (BadValue);',
  1),
 ('N11',
  'rrproperty.c',
  '    size_in_bytes = format >> 3;',
  '    if (!output || (format != 8 && format != 16 && format != 32) ||\n'
  '        (mode != PropModeReplace && mode != PropModeAppend && mode != PropModePrepend) ||\n'
  '        (len && !value) || len > 0x1000000ul / (unsigned)(format >> 3)) return BadValue;\n'
  '    size_in_bytes = format >> 3;',
  1),
 ('N12',
  'rrproperty.c',
  '    if (mode == PropModeReplace || len > 0)',
  '    if (total_len > 0x1000000ul / (unsigned)size_in_bytes) {\n'
  '        if (add) RRDestroyOutputProperty(prop);\n'
  '        return BadAlloc;\n'
  '    }\n'
  '    if (mode == PropModeReplace || len > 0)',
  1),
 ('N13', 'rrproperty.c', '\tnew_value.size = len;', '\tnew_value.size = total_len;', 1),
 ('N14',
  'rrproperty.c',
  'old_data = (pointer) (((char *) new_value.data) + \n'
  '\t\t\t\t  (prop_value->size * size_in_bytes));',
  'old_data = (pointer) (((char *) new_value.data) +\n'
  '                                  (len * size_in_bytes));',
  1),
 ('N15',
  'rrproperty.c',
  '\t\t     pending_value->size))',
  '\t\t     pending_value->size * (pending_value->format >> 3)))',
  1),
 ('N20',
  'rrproperty.c',
  '\t    !memcmp (pending_value->data, current_value->data,\n'
  '\t\t     pending_value->size * (pending_value->format >> 3)))',
  '\t    (!pending_value->size || !memcmp (pending_value->data, current_value->data,\n'
  '\t\t     pending_value->size * (pending_value->format >> 3))))'),
 ('N16',
  'rrproperty.c',
  '    if (!prop)\n    {\n        prop = RRCreateOutputProperty (property);',
  '    if (!output || num_values < 0 || num_values > 0x1000000 / (int)sizeof(INT32) ||\n'
  '        (num_values && !values)) return BadValue;\n'
  '    if (range && (num_values & 1)) return BadMatch;\n'
  '    if (!prop)\n'
  '    {\n'
  '        prop = RRCreateOutputProperty (property);',
  1),
 ('N17',
  'rrproperty.c',
  '    if (!new_values && num_values)\n\treturn BadAlloc;',
  '    if (!new_values && num_values) {\n'
  '        if (add) RRDestroyOutputProperty(prop);\n'
  '        return BadAlloc;\n'
  '    }',
  1),
 ('N18',
  'rrproperty.c',
  '\t    ret = FALSE;\n    }\n    return ret;',
  '            ret = FALSE;\n    }\n    output->pendingProperties = !ret;\n    return ret;',
  1),
 ('N19',
  'rrproperty.c',
  '    for (prop = output->properties; prop; prop = prop->next)',
  '    if (!output) return NULL;\n    for (prop = output->properties; prop; prop = prop->next)',
  1),
 ('E6',
  'xf86EdidModes.c',
  'xf86DDCGetModes(int scrnIndex, xf86MonPtr DDC)\n{',
  'xddx_ddc_get_modes_core(int scrnIndex, xf86MonPtr DDC)\n{'),
 ('E1',
  'xf86EdidModes.c',
  '    Mode = xnfcalloc(1, sizeof(DisplayModeRec));',
  '    Mode = xnfcalloc(1, sizeof(DisplayModeRec));\n    if (!Mode) return NULL;'),
 ('E2',
  'xf86EdidModes.c',
  '    xf86SetModeDefaultName(Mode);',
  '    xf86SetModeDefaultName(Mode);\n    if (!Mode->name) { xfree(Mode); return NULL; }'),
 ('E3',
  'xf86EdidModes.c',
  '\t    Mode->HDisplay = 1366;',
  '\t    if (!Mode) continue;\n\t    Mode->HDisplay = 1366;'),
 ('E4', 'xf86EdidModes.c', 'for (j = 7; j > 0; j--)', 'for (j = 7; j >= 0; j--)'),
 ('E5',
  'xf86EdidModes.c',
  '\t\tm = (i * 8) + (7 - j);',
  '\t\tm = (i * 8) + (7 - j);\n'
  '                if ((unsigned)m >= sizeof(EstIIIModes) / sizeof(EstIIIModes[0])) continue;'),
 ('G1',
  'xf86gtf.c',
  '    DisplayModeRec *mode = xnfcalloc(1, sizeof(DisplayModeRec));',
  '    DisplayModeRec *mode;\n'
  '    if (h_pixels < 8 || h_pixels > 8192 || v_lines < 2 || v_lines > 8192 ||\n'
  '        !(freq >= 1 && freq <= 240)) return NULL;\n'
  '    mode = xnfcalloc(1, sizeof(DisplayModeRec));\n'
  '    if (!mode) return NULL;'),
 ('G2',
  'xf86gtf.c',
  '    xf86SetModeDefaultName(mode);',
  '    xf86SetModeDefaultName(mode);\n    if (!mode->name) { xfree(mode); return NULL; }'),
 ('C5',
  'xf86Crtc.c',
  '\txf86OutputSetMonitor (output);',
  '        if (!xddx_output_options(output)) { xfree(output); return NULL; }'),
 ('C6',
  'xf86Crtc.c',
  '\t    xfree (output);\n\t    return FALSE;',
  '\t    xfree(output->options); xfree (output);\n\t    return NULL;'),
 ('C7',
  'xf86Crtc.c',
  '    if (!outputs)\n    {\n\txfree (output);',
  '    if (!outputs)\n    {\n        xfree(output->options);\n\txfree (output);'),
 ('C8',
  'xf86Crtc.c',
  '    (*output->funcs->destroy) (output);',
  '    if (output->funcs->destroy) (*output->funcs->destroy) (output);\n'
  '    xf86OutputSetEDID(output, NULL);\n'
  '    xfree(output->options);'),
 ('C9',
  'xf86Crtc.c',
  '    if (output->MonInfo != NULL)\n\txfree(output->MonInfo);',
  '    if (output->MonInfo != edid_mon && output->MonInfo != NULL) {\n'
  '        xfree(output->MonInfo->rawData); xfree(output->MonInfo);\n'
  '    }\n'
  '    output->mm_width = output->mm_height = 0;'),
 ('C10',
  'xf86Crtc.c',
  '    if (output == xf86CompatOutput(scrn))',
  '    if (config->compat_output >= 0 && config->compat_output < config->num_output &&\n'
  '        output == xf86CompatOutput(scrn))'),
 ('C11', 'xf86Crtc.c', '\txf86PrintEDID(edid_mon);', '\tif (edid_mon) xf86PrintEDID(edid_mon);'),
 ('O7',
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
 ('C1',
  'xf86Crtc.c',
  '    config->funcs = funcs;',
  '    if (!config) { FatalError("CRTC config allocation failed\\n"); return; }\n'
  '    config->funcs = funcs;'),
 ('C2',
  'xf86Crtc.c',
  '    config = xnfcalloc (1, sizeof (xf86CrtcConfigRec));',
  '    if (xf86CrtcConfigPrivateIndex < 0) { FatalError("CRTC private index exhausted\\n"); '
  'return; }\n'
  '    config = xnfcalloc (1, sizeof (xf86CrtcConfigRec));'),
 ('C3',
  'xf86Crtc.c',
  '    if (!crtcs)\n    {\n\txfree (crtc);',
  '    if (!crtcs)\n    {\n        xfree(crtc->gamma_red);\n\txfree (crtc);'),
 ('C4',
  'xf86Crtc.c',
  '    (*crtc->funcs->destroy) (crtc);',
  '    if (crtc->funcs->destroy) (*crtc->funcs->destroy) (crtc);'),
 ('U1', 'xf86Modes.c', '    *pNew = *pMode;', '    if (!pNew) return NULL;\n    *pNew = *pMode;'),
 ('U2',
  'xf86Modes.c',
  '    return pNew;',
  '    if (!pNew->name) { xfree(pNew); return NULL; }\n    return pNew;'),
 ('D1',
  'ddc.c',
  '    s_start = find_start(s_ptr);',
  '    if (!s_ptr) return NULL;\n    s_start = find_start(s_ptr);'),
 ('D2',
  'ddc.c',
  '    if (s_start==-1) return NULL;',
  '    if (s_start==-1) { xfree(s_ptr); return NULL; }'),
 ('D3',
  'ddc.c',
  '    if (!d_block) return NULL;',
  '    if (!d_block) { xfree(s_ptr); return NULL; }'),
 ('D4',
  'ddc.c',
  '    for (i=0;i<EDID1_LEN;i++) {',
  '    for (i=0;i<EDID1_LEN;i++) {\n        *d_pos = 0;'),
 ('D5',
  'ddc.c',
  '    if (d_block && DDC_checksum(d_block,EDID1_LEN)) return NULL;',
  '    if (DDC_checksum(d_block,EDID1_LEN)) { xfree(d_block); return NULL; }'),
 ('D6',
  'ddc.c',
  '    if (!d_new) return NULL;',
  '    if (!d_new) { xfree(s_block); return NULL; }'),
 ('D7',
  'ddc.c',
  '    s_ptr = find_header(s_block);\n    if (!s_ptr) return NULL;',
  '    s_ptr = find_header(s_block);\n'
  '    if (!s_ptr) { xfree(s_block); xfree(d_new); return NULL; }'),
 ('D8',
  'ddc.c',
  '    options = xnfalloc(sizeof(DDCOptions));',
  '    options = xnfalloc(sizeof(DDCOptions));\n    if (!options) return NULL;'),
 ('D9',
  'ddc.c',
  '\ttmp = xf86InterpretEDID(scrnIndex,EDID_block);',
  '\ttmp = xf86InterpretEDID(scrnIndex,EDID_block);\n        if (!tmp) xfree(EDID_block);'),
 ('D10',
  'ddc.c',
  '\tdev = xf86CreateI2CDevRec();',
  '\tdev = xf86CreateI2CDevRec();\n        if (!dev) return NULL;'),
 ('D11',
  'ddc.c',
  '\t    xf86DrvMsg(pBus->scrnIndex, X_PROBED, "No DDC2 device\\n");',
  '\t    xf86DrvMsg(pBus->scrnIndex, X_PROBED, "No DDC2 device\\n");\n'
  '            xf86DestroyI2CDevRec(dev, TRUE);'),
 ('D12',
  'ddc.c',
  '\t    EDID_block = xrealloc(EDID_block, EDID1_LEN * (1+n));\n'
  '\n'
  '\t    for (i = 0; i < n; i++)\n'
  '\t\tDDC2Read(dev, i+1, EDID_block + (EDID1_LEN * (1+i)));',
  '            unsigned char *full = xrealloc(EDID_block, EDID1_LEN * (1+n));\n'
  '            if (!full) { xfree(EDID_block); return NULL; }\n'
  '            EDID_block = full;\n'
  '\t    for (i = 0; i < n; i++)\n'
  '                if (!DDC2Read(dev, i+1, EDID_block + EDID1_LEN * (1+i))) {\n'
  '                    xfree(EDID_block); return NULL;\n'
  '                }'),
 ('D13',
  'ddc.c',
  '    if (tmp && complete)\n',
  '    if (!tmp) xfree(EDID_block);\n\n    if (tmp && complete)\n'),
 ('R2',
  'xf86i2c.c',
  '  struct timeval begin, cur;\n'
  '  long d_secs, d_usecs;\n'
  '  long diff;\n'
  '\n'
  '  if (usec > 0) {\n'
  '    X_GETTIMEOFDAY(&begin);\n'
  '    do {\n'
  '      /* It would be nice to use {xf86}usleep, \n'
  '       * but usleep (1) takes >10000 usec !\n'
  '       */\n'
  '      X_GETTIMEOFDAY(&cur);\n'
  '      d_secs  = (cur.tv_sec - begin.tv_sec);\n'
  '      d_usecs = (cur.tv_usec - begin.tv_usec);\n'
  '      diff = d_secs*1000000 + d_usecs;\n'
  '    } while (diff>=0 && diff< (usec + 1));\n'
  '  }',
  '  if (usec > 0) xddx_usleep((unsigned)usec);'),
 ('R1',
  'xf86i2c.c',
  'static I2CBusPtr I2CBusList;',
  '#define I2CBusList (xddx_current->i2c_buses)'),
 ('R3',
  'xf86cvt.c',
  '    DisplayModeRec  *Mode = xnfcalloc(1, sizeof(DisplayModeRec));\n',
  '    DisplayModeRec *Mode;\n'
  '    if (HDisplay < 8 || HDisplay > 8192 || VDisplay < 1 || VDisplay > 8192 ||\n'
  '        (Interlaced && VDisplay < 2) || !(VRefresh >= 0 && VRefresh <= 240) ||\n'
  '        (VRefresh > 0 && VRefresh < 1)) return NULL;\n'
  '    Mode = xnfcalloc(1, sizeof(DisplayModeRec));\n'
  '    if (!Mode) return NULL;\n'),
 ('R4',
  'xf86cvt.c',
  '        memcpy(Mode->name, Name, strlen(Name) + 1);',
  '        if (!Mode->name) { xfree(Mode); return NULL; }\n'
  '        memcpy(Mode->name, Name, strlen(Name) + 1);'),
 ('R5',
  'interpret_edid.c',
  '    m->no_sections = (int)*(char *)SECTION(NO_EDID,block);',
  '    m->no_sections = (int)*(unsigned char *)SECTION(NO_EDID,block);'),
 ('R6',
  'interpret_edid.c',
  '    if (version < 3 || offset < 4)',
  '    if (version < 3 || offset < 4 || offset > 127)'),
 ('R7',
  'interpret_edid.c',
  '       if ((x[0] & 0xe0) >> 5 == 0x03) {',
  '       if (i + 1 + (x[0] & 0x1f) > offset) return FALSE;\n'
  '       if (((x[0] & 0xe0) >> 5) == 0x03 && (x[0] & 0x1f) >= 3) {'),
 ('R8',
  'xf86i2c.c',
  '    if (b->HoldTime < 2) b->HoldTime = 5;',
  '    if (b->RiseFallTime <= 0) b->RiseFallTime = RISEFALLTIME;\n'
  '    if (b->HoldTime < 2) b->HoldTime = 5;'),
 ('R9',
  'xf86i2c.c',
  '        *pppI2CBus = xnfrealloc(*pppI2CBus, n * sizeof(I2CBusPtr));\n'
  '\t(*pppI2CBus)[n - 1] = pI2CBus;',
  '        I2CBusPtr *array = xnfrealloc(*pppI2CBus, n * sizeof(I2CBusPtr));\n'
  '        if (!array) { xfree(*pppI2CBus); *pppI2CBus = NULL; return 0; }\n'
  '        *pppI2CBus = array;\n'
  '\t(*pppI2CBus)[n - 1] = pI2CBus;'),
 ('B1',
  'vbe.c',
  '    while (modes[i] != 0xffff)\n'
  '\ti++;\n'
  '    block->VideoModePtr = xalloc(sizeof(CARD16) * i + 1);\n',
  '    while (i < XDDX_VBE_MODE_LIMIT && modes[i] != 0xffff)\n'
  '\ti++;\n'
  '    block->VideoModePtr = xalloc(sizeof(CARD16) * (i + 1));\n'),
 ('B2',
  'vbe.c',
  '    mode = xf86CVTMode(data->hsize, data->vsize, PANEL_HZ, 1, 0);\n'
  '\n'
  '    pScrn->monitor->nHsync = 1;\n'
  '    pScrn->monitor->hsync[0].lo = 31.5;\n'
  '    pScrn->monitor->hsync[0].hi = (float)mode->Clock / (float)mode->HTotal;\n'
  '    pScrn->monitor->nVrefresh = 1;\n'
  '    pScrn->monitor->vrefresh[0].lo = 56.0;\n'
  '    pScrn->monitor->vrefresh[0].hi =\n'
  '\t(float)mode->Clock*1000.0 / (float)mode->HTotal / (float)mode->VTotal;\n'
  '\n'
  '    xfree(mode);\n',
  '    xddx_panel_ranges(pScrn, data->hsize, data->vsize); /* CiukiOS: PATCHES.md B2 */\n'),
 ('B3', 'vbe.c', '    const float PANEL_HZ = 60.0;\n', ''),
 ('B5',
  'vbe.c',
  '    block = xcalloc(sizeof(VbeModeInfoBlock), 1);\n',
  '    block = xcalloc(sizeof(VbeModeInfoBlock) + 1, 1);\n'),
 ('B6',
  'vbe.c',
  '\t    block->MaxPixelClock = *(CARD32*)(((char*)pVbe->memory) + 62);\n',
  '\t    memcpy(&block->MaxPixelClock, ((char*)pVbe->memory) + 62, sizeof(CARD32));\n'),
 ('B4',
  'vbe.c',
  '            ((*(CARD16*)(x)) | (*(((CARD16*)(x) + 1))) << 16)\n',
  '            ((*(CARD16*)(x)) | (CARD32)(*(((CARD16*)(x) + 1))) << 16)\n'),
 ('M1',
  'vbeModes.c',
  '\t    pMode->HSync = (float)best->Clock * 1000.0 / best->HTotal + 0.5;\n'
  '\t    pMode->VRefresh = pMode->HSync / best->VTotal + 0.5;\n',
  '\t    pMode->HSync = (best->Clock * 1000 + best->HTotal / 2) / best->HTotal;\n'
  '\t    pMode->VRefresh = (pMode->HSync + best->VTotal / 2) / best->VTotal;\n'),
 ('M2',
  'vbeModes.c',
  '\t    data->block->RefreshRate = ((double)(data->block->PixelClock) /\n'
  '                       (double)(best->HTotal * best->VTotal)) * 100;\n',
  '\t    data->block->RefreshRate = (CARD16)(((unsigned long long)data->block->PixelClock * 100) '
  '/\n'
  '                       (unsigned long long)(best->HTotal * best->VTotal));\n')]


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


PATCHES += [('S31',
  'xf86Crtc.c',
  '    crtc = xcalloc (sizeof (xf86CrtcRec), 1);',
  '    if (scrn->pScreen && scrn->pScreen->randr_private) return NULL;\n'
  '    crtc = xcalloc (sizeof (xf86CrtcRec), 1);'),
 ('S32',
  'xf86Crtc.c',
  '    output = xcalloc (sizeof (xf86OutputRec) + len, 1);',
  '    if (scrn->pScreen && scrn->pScreen->randr_private) return NULL;\n'
  '    output = xcalloc (sizeof (xf86OutputRec) + len, 1);'),
 ('S33',
  'xf86Crtc.c',
  '    if (crtc->funcs->destroy) (*crtc->funcs->destroy) (crtc);',
  '    xddx_randr_detach(crtc->scrn->pScreen);\n'
  '    if (crtc->funcs->destroy) (*crtc->funcs->destroy) (crtc);'),
 ('S34',
  'xf86Crtc.c',
  '    if (output->funcs->destroy) (*output->funcs->destroy) (output);',
  '    xddx_randr_detach(output->scrn->pScreen);\n'
  '    if (output->funcs->destroy) (*output->funcs->destroy) (output);')]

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
  '    /* Native preflight rejects transforms/rotation. */\n'
  '    x -= crtc->x;\n'
  '    y -= crtc->y;\n'),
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
  '    cursor_info->UseHWCursor = NULL; /* no X cursor resource registry */'),
 ('H12',
  'xf86Cursors.c',
  '\tcursor_info->UseHWCursorARGB = xf86_use_hw_cursor_argb;',
  '        cursor_info->UseHWCursorARGB = NULL; /* borrowed native ARGB view */'),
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
  6)]

PATCHES += [('H21', 'xf86Crtc.c', '    xddx_randr_detach(crtc->scrn->pScreen);',
             '    xddx_cursors_detach(crtc->scrn);\n    xddx_randr_detach(crtc->scrn->pScreen);')]

PATCHES += [('H22', 'xf86Cursors.c', '    ScreenPtr\t\tscreen = scrn->pScreen;\n', '')]

PATCHES += [('S35', 'xf86Crtc.c', 'xf86DisableUnusedFunctions(ScrnInfoPtr pScrn)',
             'xddx_disable_unused_core(ScrnInfoPtr pScrn)')]

PATCHES += [('H23', 'xf86Cursors.c',
             'cursor_image[y * image_width + x] = bits;\n\t}\n    \n    { crtc->funcs->load_cursor_argb (crtc, cursor_image); if (xddx_current->fault) return; }',
             'cursor_image[y * image_width + x] = bits;\n\t}\n    \n    { crtc->funcs->load_cursor_argb (crtc, cursor_image); if (xddx_current->fault) return; }\n    crtc->cursor_argb = TRUE;')]

PATCHES += [('S36', 'xf86Crtc.c', '\tret = crtc->funcs->set_mode_major(crtc, mode, rotation, x, y);',
             '        xddx_current->mode_effects++;\n\tret = crtc->funcs->set_mode_major(crtc, mode, rotation, x, y);')]

# The region core is already vendored, pristine, for the compositor. Omit
# only diagnostic printing and the bitmap-converter endpoint that this native
# server does not expose. All integer region algorithms remain unmodified.
for ident, anchor in [('W1', 'int\nPREFIX (_print)'),
                      ('W2', 'PIXMAN_EXPORT void\nPREFIX (_init_from_image)')]:
    original = (ROOT / 'third_party/pixman/pixman-region.c').read_text()
    begin = original.index('\n' + anchor) + 1
    end = original.index('\n}\n', begin) + 3
    PATCHES.append((ident, 'pixman-region.c', original[begin:end], ''))
PATCHES += [
    ('W3', 'shpacked.c', '    fbGetDrawable (&pShadow->drawable, shaBase, shaStride, shaBpp, shaXoff, shaYoff);',
     '    shaBase = pShadow->devPrivate.ptr; shaStride = pShadow->devKind / sizeof(FbBits);\n    shaBpp = pShadow->drawable.bitsPerPixel; shaXoff = shaYoff = 0;'),
    ('W4', 'shpacked.c', 'if(!winBase)\n\t\t\treturn;',
     'if (!winBase || xddx_current->fault || winSize < sizeof(FbBits) ||\n                        winSize % sizeof(FbBits) || (uintptr_t)winBase % sizeof(FbBits)) {\n                        if (!xddx_current->fault) xddx_current->fault = "shadow_window_failed";\n                        return;\n                    }'),
    ('W6', 'shpacked.c', 'shadowUpdatePacked (ScreenPtr', 'xddx_shadow_update_core (ScreenPtr'),
    ('W5', 'damage.c', '(*pDamage->damageReport) (',
     'if (!xddx_current->fault) (*pDamage->damageReport) (', 4),
]

# Initial output discovery: pinned algorithms with bounded native failure.
PATCHES += [('J1',
  'xf86Initial.c',
  'xf86InitialConfiguration (ScrnInfoPtr scrn, Bool canGrow)',
  'xddx_initial_configuration_core (ScrnInfoPtr scrn, Bool canGrow)'),
 ('J2',
  'xf86Initial.c',
  'xf86ProbeOutputModes (ScrnInfoPtr scrn, int maxX, int maxY)',
  'xddx_probe_output_modes_core (ScrnInfoPtr scrn, int maxX, int maxY)'),
 ('J3',
  'xf86Initial.c',
  '    xf86ProbeOutputModes (scrn, width, height);',
  '    xddx_probe_output_modes_core (scrn, width, height);\n'
  '    if (!xddx_discovery_ok()) return FALSE;'),
 ('J4',
  'xf86Initial.c',
  '    memcpy (config->options, xf86DeviceOptions, sizeof (xf86DeviceOptions));',
  '    if (!config->options) return FALSE;\n'
  '    memcpy (config->options, xf86DeviceOptions, sizeof (xf86DeviceOptions));'),
 ('J5',
  'xf86Initial.c',
  '    enabled = xnfcalloc (config->num_output, sizeof (Bool));',
  '    enabled = xnfcalloc (config->num_output, sizeof (Bool));\n'
  '    Bool result = FALSE;\n'
  '    if (!crtcs || !modes || !enabled) goto discovery_done;'),
 ('J6',
  'xf86Initial.c',
  '    xf86CollectEnabledOutputs(scrn, config, enabled);',
  '    xf86CollectEnabledOutputs(scrn, config, enabled);\n'
  '    if (!xddx_discovery_ok()) goto discovery_done;'),
 ('J7', 'xf86Initial.c', '\txf86DrvMsg(i, X_WARNING, "Unable to find initial modes\\n");', '\txf86DrvMsg(i, X_WARNING, "Unable to find initial modes\\n");\n    if (!xddx_discovery_ok()) goto discovery_done;'),
 ('J8',
  'xf86Initial.c',
  '\txfree (crtcs);\n\txfree (modes);\n\treturn FALSE;',
  '        goto discovery_done;',
  2),
 ('J9',
  'xf86Initial.c',
  '    /* XXX override xf86 common frame computation code */',
  '    if (!xddx_discovery_ok()) goto discovery_done;\n'
  '    /* XXX override xf86 common frame computation code */'),
 ('J10',
  'xf86Initial.c',
  '\txf86CrtcSetInitialGamma(crtc, 1.0, 1.0, 1.0);',
  '        if (!xf86CrtcSetInitialGamma(crtc, 1.0, 1.0, 1.0)) goto discovery_done;'),
 ('J11',
  'xf86Initial.c',
  '    if (width < config->minWidth || height < config->minHeight)\n\treturn FALSE;',
  '    if (width < config->minWidth || height < config->minHeight)\n        goto discovery_done;'),
 ('J12',
  'xf86Initial.c',
  '    xfree (crtcs);\n    xfree (modes);\n    return TRUE;',
  '    result = xddx_discovery_ok();\n'
  'discovery_done:\n'
  '    xfree (crtcs);\n'
  '    xfree (modes);\n'
  '    xfree (enabled);\n'
  '    return result;'),
 ('J13',
  'xf86Initial.c',
  '    if (n == config->num_output)\n\treturn 0;',
  '    if (!xddx_discovery_ok() || n == config->num_output)\n        return 0;'),
 ('J14',
  'xf86Initial.c',
  '    preferred_match = xnfcalloc(config->num_output, sizeof(DisplayModePtr));',
  '    preferred_match = xnfcalloc(config->num_output, sizeof(DisplayModePtr));\n'
  '    if (!preferred || !preferred_match) { xfree(preferred); xfree(preferred_match); return '
  'FALSE; }'),
 ('J15',
  'xf86Initial.c',
  '    aspects = xnfcalloc(config->num_output, sizeof(float));',
  '    aspects = xnfcalloc(config->num_output, sizeof(float));\n    if (!aspects) return FALSE;'),
 ('J16',
  'xf86Initial.c',
  '    DisplayModePtr target_mode = NULL;\n    Rotation target_rotation',
  '    if (!xddx_discovery_ok()) return FALSE;\n'
  '    DisplayModePtr target_mode = NULL;\n'
  '    Rotation target_rotation'),
 ('J17',
  'xf86Initial.c',
  '    int o;\n\n    if (xf86UserConfiguredOutputs',
  '    int o;\n    if (!xddx_discovery_ok()) return FALSE;\n\n    if (xf86UserConfiguredOutputs'),
 ('J18',
  'xf86Initial.c',
  '    green = red + size;',
  '    if (!red) return FALSE;\n    green = red + size;'),
 ('J19',
  'xf86Initial.c',
  '    /* Probe the list of modes for each output. */',
  '    if (!xddx_discovery_ok()) return;\n    /* Probe the list of modes for each output. */'),
 ('J20',
  'xf86Initial.c',
  '\toutput->status = (*output->funcs->detect)(output);',
  '        output->status = (*output->funcs->detect)(output);\n'
  '        if (!xddx_discovery_ok()) return;'),
 ('J21',
  'xf86Initial.c',
  '\toutput_modes = (*output->funcs->get_modes) (output);',
  '        output_modes = (*output->funcs->get_modes) (output);\n'
  '        if (!xddx_discovery_modes(output_modes)) {\n'
  '            output->probed_modes = output_modes; return;\n'
  '        }'),
 ('J22',
  'xf86Initial.c',
  '\t\tmode->status = (*output->funcs->mode_valid)(output, mode);',
  '        {\n'
  '            if (xddx_discovery_ok()) mode->status = (*output->funcs->mode_valid)(output, '
  'mode);\n'
  '        }'),
 ('J23',
  'xf86Initial.c',
  '    output = SetCompatOutput(config);',
  '    if (!xddx_discovery_ok()) return;\n    output = SetCompatOutput(config);'),
 ('J24',
  'xf86Initial.c',
  '    } else {\n'
  "\t/* Don't change the compat output when no valid outputs found */\n"
  '\toutput = config->output[config->compat_output];',
  '    } else {\n'
  '        /* A native screen may have no compatibility output. */\n'
  '        output = config->compat_output >= 0 && config->compat_output < config->num_output ?\n'
  '            config->output[config->compat_output] : NULL;'),
 ('J25',
  'xf86Modes.c',
  '\tnew = xf86DuplicateMode(mode);',
  '        new = xf86DuplicateMode(mode);\n'
  '        if (!new) { while (first) xf86DeleteMode(&first, first); return NULL; }'),
 ('J26',
  'xf86Crtc.c',
  '    crtc = xcalloc (sizeof (xf86CrtcRec), 1);',
  '    if (xddx_current->discovery_dispatch) { FatalError("discovery record mutation\\n"); return '
  'NULL; }\n'
  '    crtc = xcalloc (sizeof (xf86CrtcRec), 1);'),
 ('J27',
  'xf86Crtc.c',
  '    output = xcalloc (sizeof (xf86OutputRec) + len, 1);',
  '    if (xddx_current->discovery_dispatch) { FatalError("discovery record mutation\\n"); return '
  'NULL; }\n'
  '    output = xcalloc (sizeof (xf86OutputRec) + len, 1);'),
 ('J28',
  'xf86Crtc.c',
  '    xddx_cursors_detach(crtc->scrn);',
  '    if (xddx_current->discovery_dispatch) { FatalError("discovery record mutation\\n"); return; '
  '}\n'
  '    xddx_cursors_detach(crtc->scrn);'),
 ('J29',
  'xf86Crtc.c',
  '    if (output->funcs->destroy) (*output->funcs->destroy) (output);',
  '    if (xddx_current->discovery_dispatch) { FatalError("discovery record mutation\\n"); return; '
  '}\n'
  '    if (output->funcs->destroy) (*output->funcs->destroy) (output);')]

PATCHES += [('J30',
  'xf86Initial.c',
  '    for (o = 0; o < config->num_output; o++) \n    {',
  '    for (o = 0; o < config->num_output; o++) \n'
  '    {\n'
  '        if (!xddx_discovery_ok()) return;'),
 ('J31', 'xf86Initial.c', '(*output->funcs->detect)(output)', 'discovery_detect(output)'),
 ('J32', 'xf86Initial.c', '(*output->funcs->get_modes) (output)', 'discovery_get_modes(output)'),
 ('J33',
  'xf86Initial.c',
  '(*output->funcs->mode_valid)(output, mode)',
  'discovery_mode_valid(output, mode)')]

PATCHES += [('J34',
  'xf86Initial.c',
  '\t    _xf86_di_dga_reinit_internal(scrn->pScreen);',
  '            if (!_xf86_di_dga_reinit_internal(scrn->pScreen))\n'
  '                FatalError("DGA mode publication failed\\n");'),
 ('J35',
  'xf86DiDGA.c',
  '_xf86_di_dga_reinit_internal (ScreenPtr pScreen)',
  'xddx_dga_reinit_core (ScreenPtr pScreen)')]

PATCHES += [('J36',
  'xf86Initial.c',
  'crtc_width = crtc->x + xf86ModeWidth (&crtc->desiredMode',
  'crtc_width = crtc->desiredX + xf86ModeWidth (&crtc->desiredMode'),
 ('J37',
  'xf86Initial.c',
  'crtc_height = crtc->y + xf86ModeHeight (&crtc->desiredMode',
  'crtc_height = crtc->desiredY + xf86ModeHeight (&crtc->desiredMode')]

PATCHES += [('J38',
  'xf86Initial.c',
  '    preferred = xnfcalloc(config->num_output, sizeof(DisplayModePtr));',
  '    if (!xddx_discovery_ok()) return FALSE;\n'
  '    preferred = xnfcalloc(config->num_output, sizeof(DisplayModePtr));'),
 ('J39',
  'xf86Initial.c',
  '    aspects = xnfcalloc(config->num_output, sizeof(float));',
  '    if (!xddx_discovery_ok()) return FALSE;\n'
  '    aspects = xnfcalloc(config->num_output, sizeof(float));')]
# Native DRI info is not an X tree-hook registration. Defaults stay absent
# until an actual context/drawable/GLX provider is bound.
PATCHES += [('L1', 'dri.c',
    '    /* Wrapped function defaults */\n' +
    ''.join('    inforec->wrap.' + line + '\n' for line in (
        'WakeupHandler         = DRIDoWakeupHandler;',
        'BlockHandler          = DRIDoBlockHandler;',
        'WindowExposures       = DRIWindowExposures;',
        'CopyWindow            = DRICopyWindow;',
        'ValidateTree          = DRIValidateTree;',
        'PostValidateTree      = DRIPostValidateTree;',
        'ClipNotify            = DRIClipNotify;',
        'AdjustFrame           = DRIAdjustFrame;')),
    '    /* Native provider absent: no X tree hooks are installed. */'),
    ('L2', 'dri.c', '    if (DRIInfo->busIdString)', '    if (!DRIInfo) return;\n    if (DRIInfo->busIdString)')]


def files(tree):
    """Imported files: everything except the port's own records and code."""
    return sorted(str(p.relative_to(tree)) for p in tree.rglob('*')
                  if p.is_file() and p.name not in SKIP and 'ciuki' not in p.relative_to(tree).parts)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def verify(tree, rewrite=False):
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
        if name in SELECT:
            fragments = [text[:text.index('*/') + 2]]
            if name in ('xf86Crtc.c', 'xf86Initial.c'):
                start = text.index('typedef enum {\n    OPTION_PREFERRED_MODE,')
                end = text.index('\nstatic void\nxf86OutputSetMonitor', start)
                fragments.append('#line %d "%s"\n' % (text.count('\n', 0, start) + 1, label) + text[start:end])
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
        head = ('/* Generated by generate.py from %s (sha256 %s).\n'
                ' * Patches applied: %s. See PATCHES.md. Do not edit. */\n#line 1 "%s"\n'
                % (label, digest(path), ' '.join(applied) or 'none', label))
        out[name] = (head + text).encode('latin-1')
    return out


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


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    trees = [(ROOT / a) if not Path(a).is_absolute() else Path(a) for a in args] or [XSERVER, ROOT / 'third_party/xf86-video-vesa-2.3.0', ROOT / 'third_party/xf86-video-s3virge-1.10.4']
    counted = [(t.name, verify(t, '--sums' in sys.argv)) for t in trees]
    write(HERE / 'gen', render(SOURCES, PATCHES), '--check' in sys.argv)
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
