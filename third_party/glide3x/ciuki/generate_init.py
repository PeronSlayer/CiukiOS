#!/usr/bin/env python3
"""Whole original SST-1/CVG initialization functions on checked owner services.

No input bytes change. Register offsets come from the original declarations,
not a second offset table. Every adaptation is recorded in PATCHES.md.
"""
import re
import sys
from generate_ini import ROOT, read, replace

COMMON = {
    'sst1init.c': ('sst1InitRenderingRegisters',),
    'util.c': ('sst1InitIdle', 'sst1InitIdleLoop', 'sst1InitIdleFBI',
               'sst1InitIdleFBINoNOP', 'sst1InitReturnStatus',
               'sst1InitClearSwapPending', 'sst1InitVgaPassCtrl', 'sst1InitResetTmus'),
    'video.c': ('sst1InitSetResolution',),
    'gamma.c': ('sst1InitGammaTable',),
}
CVG = {
    'util.c': ('sst1InitIdleNoNOP', 'sst1InitPciFifoIdleLoop', 'sst1InitResetFbi',
               'sst1InitIdleWithTimeoutLoop', 'sst1InitIdleFBIWithTimeout',
               'sst1InitCmdFifo', 'sst1InitCmdFifoDirect',
               'sst1InitLfbLock', 'sst1InitLfbLockDirect',
               'sst1InitLfbUnlock', 'sst1InitLfbUnlockDirect',
               'sst1InitMeasureSiProcess', 'sst1InitCalcTClkDelay',
               'sst1InitCheckTmuMemConst', 'sst1InitDrawRectUsingTris'),
    'video.c': ('sst1InitVideoShutdown', 'sst1InitSetClkDelays', 'sst1InitMonitorDetect'),
}
FIELDS = {
    'tmuInit0': 'tmu_init0', 'tmuInit1': 'tmu_init1',
    'vgaPassthruEnable': 'pass_enable', 'vgaPassthruDisable': 'pass_disable',
    'fbiInit6': 'fbi_init6', 'fbiLfbLocked': 'lfb_locked',
    'fbiCmdFifoEn': 'cmdfifo', 'fbiMemSize': 'fbi_mem_mb',
    'fbiNandTree': 'nand_tree', 'fbiNorTree': 'nor_tree', 'numberTmus': 'tmus',
    'fbiBoardID': 'board_id', 'fbiGrxClkFreq': 'grx_mhz', 'monitorDetected': 'monitor',
}


def body(source, name):
    match = re.search(r'(?m)^(?:(?:static|FX_ENTRY|FX_EXPORT)\s+)*'
                      r'(?:void|FxBool|FxU32)\s+(?:(?:FX_CSTYLE|FX_CALL)\s+)?' +
                      name + r'\s*\([^;]*?\)\s*\{', source)
    if not match:
        raise ValueError('missing original function: ' + name)
    return source[match.start():source.index('\n}', match.end()) + 2] + '\n'


def render(chip):
    directory = 'glide3x/cvg/init' if chip == 'cvg' else 'glide3x/sst1/init/initvg'
    header_paths = ('glide3x/cvg/incsrc/cvgdefs.h', 'glide3x/cvg/init/sst1init.h') if chip == 'cvg' else (
        'glide3x/sst1/incsrc/sst.h', 'glide3x/sst1/init/sst1init.h')
    definitions = {}
    for path in header_paths:
        for line in read(path).replace('\\\n', ' ').splitlines():
            match = re.match(r'#\s*define\s+(\w+)(.*)', line)
            if match:
                definitions[match[1]] = '#define ' + match[1] + match[2]
    definitions.update({
        'SST1_PCI_INIT_ENABLE': '#define SST1_PCI_INIT_ENABLE 0x40u',
        'SST1_PCI_VCLK_ENABLE': '#define SST1_PCI_VCLK_ENABLE 0xc0u',
        'SST1_PCI_SIPROCESS': '#define SST1_PCI_SIPROCESS 0x54u',
    })
    regs = read('glide3x/cvg/incsrc/cvgregs.h' if chip == 'cvg' else header_paths[0])
    vertex = regs[regs.index('typedef struct vertex_Rec'):regs.index('} vtxRec;') + len('} vtxRec;')]
    start = 'typedef volatile struct sstregs' if chip == 'cvg' else 'typedef struct sstregs'
    regtype = 'SstRegs' if chip == 'cvg' else 'Sstregs'
    declaration = regs[regs.index(start):regs.index('} ' + regtype + ';') + len(regtype) + 3]
    declaration = declaration.replace('struct sstregs', 'struct vinit_' + chip + '_registers')
    declaration = declaration.replace(regtype, 'vinit_' + chip + '_registers')
    declaration = declaration.replace('vtxRec', 'vinit_' + chip + '_vertex')
    vertex = vertex.replace('vertex_Rec', 'vinit_' + chip + '_vertex_tag').replace('vtxRec', 'vinit_' + chip + '_vertex')
    units = {file: names + (CVG.get(file, ()) if chip == 'cvg' else ()) for file, names in COMMON.items()}
    names = tuple(name for group in units.values() for name in group)
    bodies = []
    notices = []
    for file, group in units.items():
        source = read(directory + '/' + file)
        for line in source.replace('\\\n', ' ').splitlines():
            match = re.match(r'#\s*define\s+(\w+)(.*)', line)
            if match:
                definitions[match[1]] = '#define ' + match[1] + match[2]
        notices.append('/* Original source: ' + directory + '/' + file + ' */\n' + source[:source.index('#undef FX_DLL_ENABLE')])
        for name in group:
            b = body(source, name)
            b = re.sub(r'^(?:(?:static|FX_ENTRY|FX_EXPORT)\s+)*', 'static __attribute__((unused, noinline)) ', b)
            b = b.replace('FX_CSTYLE ', '').replace('FX_CALL ', '')
            b = re.sub(r'(?m)^\s*(?:volatile )?Sst[Rr]egs \*sst = \(Sst[Rr]egs \*\) sstbase;', '', b)
            b = re.sub(r'(?m)^\s*SstRegs \*slaveSst = \(SstRegs \*\) sst1CurrentBoard->sliSlaveVirtAddr;', '', b)
            b = b.replace('if(!sst)', 'if(!sstbase)')
            b = b.replace('sst1InitCheckBoard(', 'vinit_check(u, ')
            b = b.replace('sst1InitSliSlaveVirtAddr', 'u->slave').replace('sst1InitSliEnabled', 'u->sli')
            b = b.replace('sst1CurrentBoard->sliSlaveVirtAddr', 'u->slave')
            b = b.replace('sst1CurrentBoard->set32', 'u->set32')
            for old, new in FIELDS.items():
                b = b.replace('sst1CurrentBoard->' + old, 'u->b->' + new)
            b = b.replace('initIdleEnabled', 'u->idle_enabled')
            b = b.replace('GETENV(', 'vinit_getenv(u, ')
            b = b.replace('SSCANF(', 'ini_scan(')
            b = re.sub(r'\b(?:ATOI|atoi)\(', 'vinit_atoi(u, ', b)
            b = b.replace('sst1CurrentBoard->fbiVideoRefresh', 'u->b->mode->refresh')
            b = b.replace('sst1CurrentBoard->fbiVideoHeight', 'u->b->mode->height')
            b = b.replace('sst1CurrentBoard->fbiVideoWidth', 'u->b->mode->width')
            for old, new in (('vBackPorch', 'vback'), ('hBackPorch', 'hback'), ('hSyncOn', 'hsync_on')):
                b = b.replace('sst1CurrentBoard->fbiVideoStruct->' + old, 'u->b->mode->' + new)
            b = b.replace('volatile FxU32 *texAddr;', 'uint32_t texAddr;')
            b = re.sub(r'\(([012])<<\(21-2\)\) \+ \(FxU32 \*\) SST_TEX_ADDRESS\(sst\)',
                       r'(0x800000u + (\1u << 21))', b)
            b = b.replace('ISET(texAddr[0],', 'vinit_write(u, sstbase, texAddr,')
            # MMIO operands become offsets within the already owned BAR.
            b = re.sub(r'SST_TREX\(sst,([^)]*)\)->(\w+)',
                       lambda m: 'VINIT_TMU(' + m[1] + ', ' + m[2] + ')', b)
            operand = r'(?:sst|slaveSst)->([\w.]+)(\[[^]]+\])?'
            b = re.sub(r'IGET\((' + operand + r')\)',
                       lambda m: 'vinit_read(u, ' + ('u->slave' if m[1].startswith('slaveSst') else 'sstbase') +
                       ', VINIT_OFFSET(' + m[2] + ')'+ (' + sizeof(FxU32)*(' + m[3][1:-1] + ')' if m[3] else '') + ')', b)
            b = re.sub(r'ISET\((' + operand + r'),',
                       lambda m: 'vinit_write(u, ' + ('u->slave' if m[1].startswith('slaveSst') else 'sstbase') +
                       ', VINIT_OFFSET(' + m[2] + ')' + (' + sizeof(FxU32)*(' + m[3][1:-1] + ')' if m[3] else '') + ',', b)
            b = re.sub(r'ISET\(VINIT_TMU\(([^,]+), ([^)]+)\),', r'vinit_write(u, sstbase, VINIT_TMU(\1, \2),', b)
            b = b.replace('ISET(*(FxI32 *) (0xf00000 + (long) sstbase),', 'vinit_write(u, sstbase, 0xf00000u,')
            b = b.replace('PCICFG_WR(', 'vinit_config_write(u, ')
            b = re.sub(r'PCICFG_RD\(([^,]+), ([^)]+)\)', r'\2 = vinit_config_read(u, \1)', b)
            b = b.replace('sst1VideoTimingStruct', 'struct voodoo_init_timing')
            b = b.replace('SLI_DRIVEOK()', '(!u->sli)')
            if name == 'sst1InitIdle' and chip == 'sst1':
                b = b.replace('FxU32 j, n;', 'FxU32 j;')
            if name == 'sst1InitCmdFifoDirect':
                b = b.replace('FxU32 fbiInit7, initEnable, n;', 'FxU32 fbiInit7, initEnable;')
                b = b.replace('(void)sstbase;', '(void)sstbase; (void)which;')
            if name == 'sst1InitMeasureSiProcess':
                b = b.replace('FxU32 n, siProcess, nandOsc, norOsc;', 'FxU32 siProcess, nandOsc, norOsc;')
                b = b.replace('FxU32 cntr;', 'FxU32 cntr __attribute__((unused));')
                b = b.replace('while(siProcess & SST_SIPROCESS_PCI_CNTR)',
                              'while(vinit_poll(u) && (siProcess & SST_SIPROCESS_PCI_CNTR))')
            if name == 'sst1InitMonitorDetect':
                b = b.replace('while(!(j & SST_VRETRACE))', 'while(vinit_poll(u) && !(j & SST_VRETRACE))')
                b = b.replace('while(j & SST_VRETRACE)', 'while(vinit_poll(u) && (j & SST_VRETRACE))')
            if name == 'sst1InitSetClkDelays':
                # Publish diagnostic outputs of the original calculation.
                b = replace(b, '   return(FXTRUE);',
                            '   if (!u->b->fault) {\n'
                            '       u->b->ft_clkdel = ft_clkdel;\n'
                            '       u->b->tf_clkdel[0] = tf0_clkdel;\n'
                            '       u->b->tf_clkdel[1] = tf1_clkdel;\n'
                            '       u->b->tf_clkdel[2] = tf2_clkdel;\n'
                            '   }\n   return(FXTRUE);')
            if name == 'sst1InitIdle' and chip == 'cvg':
                # The kernel owns the physical ring. Its transport has
                # already queued/drained the NOP before this register poll.
                b = b.replace('sst1InitIdleLoop(sstbase, FXTRUE)',
                              'sst1InitIdleLoop(sstbase, !u->b->cmdfifo)')
            if name == 'sst1InitGammaTable':
                b = b.replace('static FxBool calledBefore = FXFALSE;', '')
                b = b.replace('calledBefore', 'u->b->init_gamma_called')
                b = b.replace('FxU32 x, n;', 'FxU32 x;')
            # The prior owner supplies a 100 us platform delay for these
            # processor-speed-dependent spins. Keep every original delay site.
            b = re.sub(r'for\(delay=0;delay<10000;\)\s*delay\+\+;', 'vinit_delay(u);', b)
            if not re.search(r'\bdelay\b', re.sub(r'/\*.*?\*/|//[^\n]*', '', b, flags=re.S).replace('volatile int delay;', '')):
                b = b.replace('volatile int delay;', '')
            b = b.replace('while(1)', 'while(vinit_poll(u))')
            b = b.replace('while(++loop < timeout)', 'while(vinit_poll(u) && ++loop < timeout)')
            b = b.replace('}while( delay == 50000 );', '}while(vinit_reset_retry(u, delay == 50000));')
            b = b.replace('while( sst1InitReturnStatus', 'while(vinit_poll(u) && sst1InitReturnStatus')
            b = b.replace('while(!(vinit_read', 'while(vinit_poll(u) && (!(vinit_read')
            # The vsync loop above needs its entire disjunction guarded.
            if name == 'sst1InitClearSwapPending':
                b = replace(b, '< 10))\n', '< 10)))\n')
            b = re.sub(r'for\(([^;]*);([^;]+);', r'for(\1;!u->b->fault && (\2);', b)
            # Rename code only. Diagnostic strings and original commentary
            # must not acquire artificial context parameters.
            namespace = (r'(?P<keep>/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*")|'
                         r'\b(?P<name>' + '|'.join(names) + r')\s*\(')
            b = re.sub(namespace, lambda m: m[0] if m['keep'] else
                       'vinit_' + chip + '_' + m['name'] + '(u, ', b, flags=re.S)
            b = replace(b, 'vinit_' + chip + '_' + name + '(u, ',
                        'vinit_' + chip + '_' + name + '(struct voodoo_init *u, ')
            b = re.sub(r'FxU32\s*\*\s*sstbase', 'void *sstbase', b)
            b = b.replace('{', '{\n    (void)sstbase;', 1)
            # Ensure no original MMIO expression silently bypassed the seam.
            code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"', '', b, flags=re.S)
            if re.search(r'\b(?:ISET|IGET|PCICFG_\w+|sst1CurrentBoard|sst|slaveSst)\b', code):
                raise ValueError('unadapted access in ' + name)
            bodies.append(b)
    code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"', '', '\n'.join(bodies), flags=re.S)
    constants = []
    def constant(name):
        if name in constants:
            return
        if name not in definitions:
            raise ValueError('missing constant ' + name)
        constants.append(name)
        for dependency in re.findall(r'\b(?:SST\w+|COLOR\w+)\b', definitions[name].split(name, 1)[1]):
            constant(dependency)
    for name in sorted(set(re.findall(r'\b(?:SST\w+|COLOR\w+)\b', code))):
        constant(name)
    prefix = 'vinit_' + chip
    parts = [*notices,
             '/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):\n'
             ' * complete original initialization bodies and register declarations;\n'
             ' * checked owned accesses, explicit board state and bounded waits.\n'
             ' * See ciuki/PATCHES.md; original vendored bytes are unchanged. */',
             '#define BIT(n) (1u << (n))', vertex, declaration,
             '#define VINIT_OFFSET(field) ((uint32_t)offsetof(' + prefix + '_registers, field))',
             '#define VINIT_TMU(n, field) ((0x800u << (n)) + VINIT_OFFSET(field))',
             *[definitions[name] for name in constants],
             *[b[:b.index('{')].rstrip() + ';' for b in bodies], *bodies,
             *['#undef ' + name for name in constants],
             '#undef BIT\n#undef VINIT_OFFSET\n#undef VINIT_TMU']
    return '\n'.join(line.rstrip() for line in '\n'.join(parts).splitlines()) + '\n'


if __name__ == '__main__':
    for chip in ('sst1', 'cvg'):
        path = ROOT / ('ciuki/gen/init_' + chip + '_upstream.h')
        result = render(chip)
        if '--check' in sys.argv:
            if not path.exists() or path.read_text() != result:
                raise SystemExit('stale ' + str(path))
        else:
            path.write_text(result)
