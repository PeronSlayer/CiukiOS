#!/usr/bin/env python3
"""Complete original DAC transaction bodies, with checked platform accesses."""
from pathlib import Path
import re
import sys
from generate_ini import ROOT, read, function, replace

FUNCTIONS = ('sst1InitDacRd', 'sst1InitDacWr', 'sst1InitDacDetect',
             'sst1InitDacDetectATT', 'sst1InitDacDetectTI', 'sst1InitDacDetectICS',
             'sst1InitSetVidClkINI', 'sst1InitSetGrxClkINI', 'sst1InitSetVidModeINI',
             'sst1InitDacIndexedEnable', 'sst1InitSetVidClkATT', 'sst1InitSetVidClkICS',
             'sst1InitSetGrxClkATT', 'sst1InitSetGrxClkICS', 'sst1InitSetVidModeATT',
             'sst1InitSetVidModeICS')


def render(chip):
    directory = 'glide3x/cvg/init' if chip == 'cvg' else 'glide3x/sst1/init/initvg'
    source = read(directory + '/dac.c')
    # Each chip uses its own original definitions, with dependency closure.
    definitions = {}
    headers = ('glide3x/cvg/incsrc/cvgdefs.h', 'glide3x/cvg/init/sst1init.h') if chip == 'cvg' else (
        'glide3x/sst1/incsrc/sst.h', 'glide3x/sst1/init/sst1init.h')
    for path in headers:
        header = read(path)
        header = header.replace('\\\n', ' ')
        for line in header.splitlines():
            m = re.match(r'#define\s+(\w+)\s+(.+)', line)
            if m:
                definitions[m[1]] = line
    definitions['SST1_PCI_INIT_ENABLE'] = '#define SST1_PCI_INIT_ENABLE 0x40u'
    bodies = []
    for name in FUNCTIONS:
        b = function(source, name)
        b = re.sub(r'^(?:(?:static|__inline|FX_ENTRY|FX_EXPORT)\s+)*', 'static ', b)
        b = b.replace('FX_CSTYLE ', '')
        b = re.sub(r'(?m)^\s*(?:volatile )?Sst[Rr]egs \*sst = \(Sst[Rr]egs \*\) sstbase;', '', b)
        b = b.replace('if(!sst)', 'if(!c)')
        b = b.replace('sst1InitCheckBoard(sstbase)', '(!c->error)')
        b = b.replace('sst1InitUseVoodooFile', '(c->dacStructBase != NULL)')
        b = re.sub(r'sst1CurrentBoard->fbi(?:Video)?DacType', 'c->detected_type', b)
        b = b.replace('sst1InitIdleFBINoNOP(sstbase)', 'ini_hw_idle(c)')
        b = b.replace('sst1InitReturnStatus(sstbase)', 'ini_hw_read(c, 0)')
        b = re.sub(r'IGET\(sst->(fbiInit[012])\)',
                   lambda m: 'ini_hw_read(c, 0x%xu)' % (0x210 + 4 * int(m[1][-1])), b)
        b = re.sub(r'ISET\(sst->(fbiInit[012]|dacData),',
                   lambda m: 'ini_hw_write(c, 0x%xu,' %
                   (0x22c if m[1] == 'dacData' else 0x210 + 4 * int(m[1][-1])), b)
        b = b.replace('PCICFG_WR(', 'ini_hw_config_write(c, ')
        b = re.sub(r'PCICFG_RD\(([^,]+), ([^)]+)\)', r'\2 = ini_hw_config_read(c, \1)', b)
        b = b.replace('DAC_INDEXWRADDR(', 'sst1InitDacWr(sstbase, SST_DACREG_INDEXADDR, ')
        b = b.replace('DAC_INDEXRD()', 'sst1InitDacRd(sstbase, SST_DACREG_INDEXDATA)')
        b = b.replace('DAC_INDEXWR(', 'sst1InitDacWr(sstbase, SST_DACREG_INDEXDATA, ')
        if name == 'sst1InitDacIndexedEnable':
            # Upstream globals persist only across this operation's enable /
            # disable pair. Keep them in its explicit instance, never shared
            # between boards, processes or interleaved transactions.
            b = re.sub(r'    static FxU32 (?:fbiInit[12]_save = 0|cfgInitEnable);\n', '', b)
            for field in ('fbiInit1_save', 'fbiInit2_save', 'cfgInitEnable'):
                b = re.sub(r'\b' + field + r'\b', 'c->indexed_' + field, b)
            # Zero is valid saved state too. This private entry always pairs
            # enable/disable, and an access fault suppresses all later writes.
            b = re.sub(r'if\(c->indexed_fbiInit[12]_save\)\s*/\* Have we previously enabled indexed addressing\? \*/', '', b)
        # Debug-only first-pass caches share no device state. Keep them local.
        b = b.replace('static FxBool firstPass', 'FxBool firstPass').replace('static int helper;', 'int helper = 0;')
        if name in ('sst1InitSetVidClkINI', 'sst1InitSetVidModeINI', 'sst1InitSetVidModeICS'):
            b = b.replace('FxU32 n, fbiInit1_save', 'FxU32 fbiInit1_save')
        if name == 'sst1InitDacDetect':
            b = b.replace('    FxU32 n;\n', '')
        # An inaccessible DAC must not repeat its 100-attempt search or the
        # 200000-read settling loop after the access failure was latched.
        b = b.replace('while(1)', 'while(!c->error)')
        b = b.replace('while(setVideo)', 'while(setVideo && !c->error)')
        b = b.replace('while(setMemClk)', 'while(setMemClk && !c->error)')
        b = b.replace('while(setVideoMode)', 'while(setVideoMode && !c->error)')
        b = b.replace('n<200000', 'n<200000 && !c->error')
        b = b.replace('sst1ClkTimingStruct', 'struct ini_hw_clock')
        if name == 'sst1InitSetVidClkICS':
            b = b.replace('FxU32 n, fbiInit1_save', 'FxU32 fbiInit1_save')
        b = re.sub(r'\biniDac\b', 'c->iniDac', b)
        for symbol in FUNCTIONS + ('sst1InitExecuteDacRdWr', 'sst1InitDacDetectINI'):
            target = ('ini_' + chip + '_' + symbol) if symbol in FUNCTIONS else symbol
            b = re.sub(r'\b' + symbol + r'\s*\(', target + '(c, ', b)
        b = replace(b, 'ini_' + chip + '_' + name + '(c, ',
                    'ini_' + chip + '_' + name + '(struct cg_ini *c, ')
        b = b.replace('FxU32 *sstbase', 'void *sstbase').replace('FxU32 * sstbase', 'void *sstbase')
        b = b.replace('{', '{\n    (void)sstbase;', 1)
        bodies.append(b)
    code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"', '', '\n'.join(bodies), flags=re.S)
    wanted = set(re.findall(r'\bSST\w+\b', code))
    constants = []
    def constant(name):
        if name in constants:
            return
        if name not in definitions:
            raise ValueError('missing constant ' + name)
        for dependency in re.findall(r'\bSST\w+\b', definitions[name].split(name, 1)[1]):
            constant(dependency)
        constants.append(name)
    for name in sorted(wanted):
        constant(name)
    parts = [source[:source.index('#undef FX_DLL_ENABLE')],
             '/* MODIFIED by CiukiOS on 2026-12-03, GLIDE license 3.2(d):\n'
             ' * complete original DAC detect and INI clock/mode transactions;\n'
             ' * explicit instance and checked owned register/config/idle access.\n'
             ' * No original vendored byte is changed. See ciuki/PATCHES.md. */\n',
             '/* MODIFIED by CiukiOS on 2026-12-20, GLIDE license 3.2(d):\n'
             ' * complete original built-in indexed DAC/PLL/video-mode bodies;\n'
             ' * instance-owned indexed state and checked integer clock inputs. */\n',
             '#define BIT(n) (1u << (n))\n',
             *[definitions[name] for name in constants],
             *[b[:b.index('{')].rstrip() + ';' for b in bodies], *bodies,
             *['#undef ' + name for name in constants], '#undef BIT\n']
    return '\n'.join(line.rstrip() for line in '\n'.join(parts).splitlines()) + '\n'


def main():
    for chip in ('sst1', 'cvg'):
        path = ROOT / ('ciuki/gen/ini_' + chip + '_hardware.h')
        result = render(chip)
        if '--check' in sys.argv:
            if not path.exists() or path.read_text() != result:
                raise SystemExit('stale ' + str(path))
        else:
            path.write_text(result)


if __name__ == '__main__':
    main()
