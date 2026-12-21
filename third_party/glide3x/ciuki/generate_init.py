#!/usr/bin/env python3
"""Whole original SST-1/CVG initialization functions on checked owner services.

No input bytes change. Register offsets come from the original declarations,
not a second offset table. Every adaptation is recorded in PATCHES.md.
"""
import re
import sys
from generate_ini import ROOT, read, replace

COMMON = {
    'sst1init.c': ('sst1InitRegisters', 'sst1InitRenderingRegisters', 'sst1InitShutdown'),
    'dac.c': ('sst1InitCalcGrxClk', 'sst1InitGrxClk', 'sst1InitComputeClkParams'),
    'info.c': ('readAndSum4x4', 'drawTriangle', 'initSumTables', 'unDither',
               'getTmuConfigData', 'sense', 'sst1InitGetTmuMemory',
               'sst1InitGetTmuInfo', 'fbiMemSize', 'sst1InitGetFbiInfo',
               'sst1InitGetDeviceInfo', 'sst1InitFillDeviceInfo'),
    'util.c': ('sst1InitIdle', 'sst1InitIdleLoop', 'sst1InitIdleFBI',
               'sst1InitIdleFBINoNOP', 'sst1InitReturnStatus',
               'sst1InitClearSwapPending', 'sst1InitVgaPassCtrl', 'sst1InitResetTmus'),
    'video.c': ('sst1InitSetResolution', 'sst1InitSetVidMode',
                'sst1InitSetVidClk', 'sst1InitSetGrxClk', 'sst1InitVideo',
                'sst1InitFindVideoTimingStruct'),
    'gamma.c': ('sst1InitGammaTable', 'sst1InitGamma', 'sst1InitGammaRGB'),
    'sli.c': ('sst1InitSliDetect', 'sst1InitSli', 'sst1InitShutdownSli'),
}
CVG = {
    'dac.c': ('sst1InitComputeClkParamsATT', 'sst1InitComputeClkParamsTI'),
    'canopus.c': ('sst1InitComputeClkParamsATT_Int', 'sst1SetGrxClk_Canopus'),
    'util.c': ('sst1InitIdleNoNOP', 'sst1InitPciFifoIdleLoop', 'sst1InitResetFbi',
               'sst1InitIdleWithTimeoutLoop', 'sst1InitIdleFBIWithTimeout',
               'sst1InitCmdFifo', 'sst1InitCmdFifoDirect',
               'sst1InitLfbLock', 'sst1InitLfbLockDirect',
               'sst1InitLfbUnlock', 'sst1InitLfbUnlockDirect',
               'sst1InitMeasureSiProcess', 'sst1InitCalcTClkDelay',
               'sst1InitCheckTmuMemConst', 'sst1InitDrawRectUsingTris'),
    'video.c': ('sst1InitVideoShutdown', 'sst1InitSetClkDelays', 'sst1InitMonitorDetect',
                'sst1InitAllocBuffersDirect', 'sst1InitAllocBuffers',
                'sst1InitVideoBuffers', 'sst1InitVideoBorder', 'sst1InitConvertRefreshRate'),
    'sli.c': ('sst1InitSliPaired',),
}
FIELDS = {
    'tmuInit0': 'tmu_init0', 'tmuInit1': 'tmu_init1',
    'vgaPassthruEnable': 'pass_enable', 'vgaPassthruDisable': 'pass_disable',
    'fbiInit6': 'fbi_init6', 'fbiLfbLocked': 'lfb_locked',
    'fbiCmdFifoEn': 'cmdfifo', 'fbiMemSize': 'fbi_mem_mb',
    'fbiNandTree': 'nand_tree', 'fbiNorTree': 'nor_tree', 'numberTmus': 'tmus',
    'fbiBoardID': 'board_id', 'fbiGrxClkFreq': 'grx_mhz', 'monitorDetected': 'monitor',
    'fbiRevision': 'revision', 'fbiConfig': 'fbi_config', 'tmuConfig': 'tmu_config',
    'tmuRevision': 'tmu_revision', 'tmuFab': 'tmu_fab', 'tmuMemSize': 'tmu_mem_mb',
    'fbiMemSpeed': 'fbi_mem_speed', 'sstSliDetect': 'sli_detected',
    'sliDetected': 'sli_detected', 'sliPaired': 'sli_paired',
    'initGrxClkDone': 'grx_done', 'fbiInitEnable': 'init_enable',
    'fbiDacType': 'original_dac', 'fbiVideoDacType': 'original_dac',
    'tmuClkFixed': 'tmu_clock_fixed', 'tmuMemSpeed': 'tmu_mem_speed',
    'grxClkFreq': 'grx_mhz', 'tmuGrxClkFreq': 'tmu_grx_mhz',
    'fbiVideo16BPP': 'video16', 'fbiVideoWidth': 'video_width',
    'fbiVideoHeight': 'video_height', 'fbiVideoRefresh': 'video_refresh',
    'fbiVideoColBuffs': 'ncol', 'fbiVideoAuxBuffs': 'naux',
    'fbiVideoMemOffset': 'video_memoffset', 'fbiVideoTilesInX': 'video_tiles',
    'fbiMemoryFifoEn': 'memory_fifo', 'memFifoStatusLwm': 'memfifo_status_lwm',
    'fbiTripleBufferingEnabled': 'triple_buffer', 'fbiInitGammaDone': 'init_gamma_done',
    'fbiGammaRed': 'gamma_values[0]', 'fbiGammaGreen': 'gamma_values[1]',
    'fbiGammaBlue': 'gamma_values[2]',
}


def body(source, name):
    match = re.search(r'(?m)^(?:(?:static|FX_ENTRY|FX_EXPORT)\s+)*'
                      r'(?:void|int|FxBool|FxU32|sst1VideoTimingStruct\s*\*)\s*(?:(?:FX_CSTYLE|FX_CALL)\s+)?' +
                      name + r'\s*\([^;]*?\)\s*\{', source)
    if not match:
        raise ValueError('missing original function: ' + name)
    return source[match.start():source.index('\n}', match.end()) + 2] + '\n'


def render(chip):
    directory = 'glide3x/cvg/init' if chip == 'cvg' else 'glide3x/sst1/init/initvg'
    header_paths = ('glide3x/cvg/incsrc/cvgdefs.h', 'glide3x/cvg/init/sst1init.h') if chip == 'cvg' else (
        'glide3x/sst1/incsrc/sst.h', 'glide3x/sst1/init/sst1init.h')
    definitions = {}
    for path in (*header_paths, 'glide3x/cvg/incsrc/sst1vid.h', 'glide3x/cvg/init/canopus.h'):
        for line in read(path).replace('\\\n', ' ').splitlines():
            match = re.match(r'#\s*define\s+(\w+)(.*)', line)
            if match:
                definitions[match[1]] = '#define ' + match[1] + match[2]
    definitions.update({
        'SST1_PCI_INIT_ENABLE': '#define SST1_PCI_INIT_ENABLE 0x40u',
        'SST1_PCI_VCLK_ENABLE': '#define SST1_PCI_VCLK_ENABLE 0xc0u',
        'SST1_PCI_SIPROCESS': '#define SST1_PCI_SIPROCESS 0x54u',
        'SST1_PCI_VCLK_DISABLE': '#define SST1_PCI_VCLK_DISABLE 0xe0u',
        'SST1_PCI_BUS_SNOOP0': '#define SST1_PCI_BUS_SNOOP0 0x44u',
        'SST1_PCI_BUS_SNOOP1': '#define SST1_PCI_BUS_SNOOP1 0x48u',
        'SST1_PCI_BUS_SNOOP_0': '#define SST1_PCI_BUS_SNOOP_0 0x44u',
        'SST1_PCI_BUS_SNOOP_1': '#define SST1_PCI_BUS_SNOOP_1 0x48u',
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
    if chip == 'cvg':
        units['canopus.c'] = CVG['canopus.c']
    else:
        units['sli.c'] += ('sst1InitSliPciOwner',)
        units['video.c'] += ('sst1InitSetTripleBuffering',)
    names = tuple(name for group in units.values() for name in group)
    bodies = []
    notices = []
    for file, group in units.items():
        source = read(directory + '/' + file)
        for line in source.replace('\\\n', ' ').splitlines():
            match = re.match(r'#\s*define\s+(\w+)(.*)', line)
            if match:
                definitions[match[1]] = '#define ' + match[1] + match[2]
        notice_end = min(source.index(marker) for marker in
                         ('#undef FX_DLL_ENABLE', '#define FX_DLL_DEFINITION', '#include') if marker in source)
        notices.append('/* Original source: ' + directory + '/' + file + ' */\n' + source[:notice_end])
        for name in group:
            b = body(source, name)
            if name == 'sst1InitComputeClkParams' and chip == 'cvg':
                # The original info.c identity also includes strap bit 0
                # of init7. Dropping it here makes CANOPUS_ID unreachable.
                line = '  sst1CurrentBoard->fbiBoardID = ((IGET(sst1CurrentBoard->virtAddr[0]->fbiInit5) >> 0x05UL) & 0x0FUL);'
                b = replace(b, line, line + '\n  if (vinit_read(u, vinit_current_token(u), VINIT_OFFSET(fbiInit7)) & 1u)\n    sst1CurrentBoard->fbiBoardID |= 0x10u;')
            b = b.replace('IGET(sst1CurrentBoard->virtAddr[0]->fbiInit5)',
                          'vinit_read(u, vinit_current_token(u), VINIT_OFFSET(fbiInit5))')
            if re.search(r'\bFxU32 u;', b):
                # The local u collides with the explicit context. Rename
                # code tokens only: %u scanf formats are part of the API.
                b = re.sub(r'(?P<keep>/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*")|\bu\b',
                           lambda m: m[0] if m['keep'] else 'config_value', b, flags=re.S)
            b = re.sub(r'^(?:(?:static|FX_ENTRY|FX_EXPORT)\s+)*', 'static __attribute__((unused, noinline)) ', b)
            b = re.sub(r'\b(?:FX_CSTYLE|FX_CALL)\s+', '', b)
            if name in ('sst1InitSli', 'sst1InitShutdownSli', 'sst1InitShutdown'):
                b = re.sub(r'(?:volatile )?Sst[Rr]egs \*sstMaster = \(Sst[Rr]egs \*\) (sstbase[0]?);',
                           r'void *sstMaster = \1;', b)
                b = re.sub(r'(?:volatile )?Sst[Rr]egs \*sstSlave = \(Sst[Rr]egs \*\) sstbase1;',
                           'void *sstSlave = sstbase1;', b)
                b = re.sub(r'(?:volatile )?Sst[Rr]egs \*sstSlave(?: = [^;]*)?;',
                           'void *sstSlave = u->slave;', b)
                b = re.sub(r'(?:volatile )?Sst[Rr]egs \*sstPtr;', 'void *sstPtr;', b)
                b = b.replace('sstSlave = (SstRegs *) sst1CurrentBoard->sliSlaveVirtAddr;',
                              'sstSlave = u->slave;')
                b = b.replace('(FxU32 *) sstPtr', 'sstPtr')
                b = b.replace('pciClose();', '/* PCI authority is released by the owner after shutdown. */')
                b = re.sub(r'pciUnmapPhysical\([^;]+;',
                           '/* BAR authority is released by the owner after shutdown. */', b)
                b = b.replace('clearBoardInfo = FXTRUE;', 'u->b->sli_checked = false;')
            if name == 'sst1InitSliPciOwner':
                b = b.replace('static FxU32 masterIsOwner = 1;', '')
                b = re.sub(r'\bmasterIsOwner\b', 'u->master_pci_owner', b)
                b = b.replace('FxU32 j, n;', 'FxU32 j;')
            if name in ('sst1InitSli', 'sst1InitShutdownSli'):
                b = b.replace('FxU32 n, j, cntr;', 'FxU32 j, cntr;')
                b = b.replace('FxU32 j, n, MasterPhysAddr, cntr;', 'FxU32 j, MasterPhysAddr, cntr;')
                if chip == 'cvg':
                    b = b.replace('FxU32 memOffsetOrig, tilesInXOrig;',
                                  'FxU32 memOffsetOrig __attribute__((unused)), tilesInXOrig;')
                b = b.replace('sst1CurrentBoard->physAddr[0]', 'u->b->phys_addr')
                b = b.replace('sst1CurrentBoard->physAddr', 'u->b->phys_addr')
            if name in ('sst1InitSliPaired', 'sst1InitSliDetect'):
                b = b.replace('SstRegs* sst = (SstRegs *) sstbase;', '')
                b = b.replace('volatile Sstregs *sst;', '')
                b = b.replace('sst = (Sstregs *) sstbase;', '')
                b = b.replace('boardsInSystem', 'u->board_count')
                b = b.replace('PCI_REVISION_ID', 'VINIT_PCI_REVISION')
                b = b.replace('static int firstTime = 1;', '')
                b = b.replace('if(firstTime)', 'if(!u->b->sli_checked)')
                b = b.replace('firstTime = 0;', 'u->b->sli_checked = true;')
                field = 'sliPaired' if chip == 'cvg' else 'sliDetected'
                b = b.replace('static FxU32 ' + field + ' = 0;', '')
                if chip == 'sst1' or name == 'sst1InitSliPaired':
                    b = re.sub(r'\b' + field + r'\b', 'u->b->' + ('sli_paired' if chip == 'cvg' else 'sli_detected'), b)
            if name == 'drawTriangle':
                b = re.sub(r'(?:volatile )?Sst[Rr]egs \*sst', 'void *sstbase', b)
            b = b.replace('drawTriangle(sst,', 'drawTriangle(sstbase,')
            b = re.sub(r'(?m)^\s*(?:volatile )?Sst[Rr]egs\s*\*\s*sst = \(Sst[Rr]egs \*\) sstbase;', '', b)
            b = re.sub(r'(?m)^\s*SstRegs \*slaveSst = \(SstRegs \*\) sst1CurrentBoard->sliSlaveVirtAddr;', '', b)
            # Preserve the original NULL false-return (not an access
            # error). AllocBuffers deliberately tries its not-yet-selected
            # SLI slave during initial video setup and ignores that false.
            # Non-NULL accesses still resolve through checked callbacks.
            b = b.replace('if(!sst)', 'if(!sstbase)')
            b = b.replace('sst1InitCheckBoard(', 'vinit_check(u, ')
            b = b.replace('sst1InitSliSlaveVirtAddr', 'u->slave').replace('sst1InitSliEnabled', 'u->sli')
            b = b.replace('sst1CurrentBoard->sliSlaveVirtAddr', 'u->slave')
            if name == 'sst1InitAllocBuffers':
                b = b.replace('sst1InitAllocBuffersDirect(u->slave,',
                              'sst1InitAllocBuffersDirect(vinit_optional_slave(u),')
            b = b.replace('sst1CurrentBoard->set32', 'u->set32')
            for old, new in sorted(FIELDS.items(), key=lambda entry: -len(entry[0])):
                b = re.sub(r'\b(sst1CurrentBoard|info|sst1M|sst1S|infoMaster|infoSlave)->' + old + r'\b',
                           r'\1->' + new, b)
            b = b.replace('PCI_BASE_ADDRESS_0', 'VINIT_PCI_BAR0')
            if name == 'sst1InitSli':
                b = b.replace('->fbiVideoStruct', '->init_timing')
            b = b.replace('sst1DeviceInfoStruct', 'struct voodoo_board')
            b = b.replace('sst1InitUseVoodooFile', '(voodoo_ini_has_dac(u->b->ini))')
            b = re.sub(r'\biniDac\b', '(u->b->ini ? u->b->ini->iniDac : NULL)', b)
            b = re.sub(r'\b(rb_tbl|g_tbl)\b', r'u->b->\1', b)
            b = b.replace('sst1ClkTimingStruct', 'struct voodoo_init_clock')
            b = b.replace('struct voodoo_init_clock sstGrxClk;', 'struct voodoo_init_clock sstGrxClk = {0};')
            b = b.replace('struct voodoo_init_clock vidClk;', 'struct voodoo_init_clock vidClk = {0};')
            b = b.replace('sst1InitDacDetect(sstbase)', '(!dac_detect(u->b))')
            b = b.replace('sst1InitSetVidClkINI(', 'vinit_video_ini(u, ')
            for operation, kind in (('GrxClk', 'CG_INI_MEMCLOCK'), ('VidClk', 'CG_INI_VIDEO')):
                for variant in ('INI', 'ATT', 'ICS'):
                    b = b.replace('sst1InitSet' + operation + variant + '(sstbase,',
                                  'vinit_program(u, ' + kind + ',')
            for variant in ('INI', 'ATT', 'ICS'):
                b = b.replace('sst1InitSetVidMode' + variant + '(sstbase, video16BPP)',
                              'vinit_mode(u, video16BPP)')
            b = b.replace('boardsInSystem', 'u->board_count')
            b = b.replace('(FxU32 *)sst1BoardInfo[i-1].virtAddr[0]', 'vinit_board_token(u, i-1)')
            b = b.replace('&sst1BoardInfo[i-1]', 'vinit_board_info(u, i-1)')
            b = b.replace('&sst1BoardInfo[i]', 'vinit_board_info(u, i)')
            b = b.replace('pciOpen();', '/* PCI authority is already held by the owner. */')
            b = re.sub(r'&SST_VREZ_(\w+)', r'vinit_timing(u, &vinit_' + chip + r'_timing_\1)', b)
            b = re.sub(r'(?m)^\s*volatile unsigned short \*lfbptr = \(unsigned short \*\) sstbase;', '', b)
            b = b.replace('LFB_PUTPIXEL(', 'vinit_lfb_put(u, ')
            b = b.replace('LFB_GETPIXEL(', 'vinit_lfb_get(u, ')
            b = re.sub(r'IGET\(sstbase\[(.*)\]\)', r'vinit_read(u, sstbase, (\1) * 4u)', b)
            b = b.replace('FxU32 *texAddr = (tmu<<(21-2)) + (FxU32 *)SST_TEX_ADDRESS(sst);',
                          'uint32_t texAddr = 0x800000u + (tmu << 21);')
            b = re.sub(r'texAddr\[0\] = (SENSE[012]);', r'vinit_write(u, sstbase, texAddr, \1);', b)
            if name == 'sst1InitGetTmuInfo':
                b = b.replace('FxU32 trev;', 'FxU32 trev __attribute__((unused));')
            b = b.replace('initIdleEnabled', 'u->idle_enabled')
            b = b.replace('GETENV(', 'vinit_getenv(u, ')
            b = b.replace('SSCANF(', 'ini_scan(')
            b = re.sub(r'\b(?:ATOI|atoi)\(', 'vinit_atoi(u, ', b)
            b = b.replace('sst1CurrentBoard->fbiVideoStruct', 'u->selected')
            b = b.replace('u->selected->', 'vinit_current_timing(u)->')
            b = re.sub(r'\bsst1CurrentBoard\b', 'u->b', b)
            b = b.replace('volatile FxU32 *texAddr;', 'uint32_t texAddr;')
            b = re.sub(r'\(([012])<<\(21-2\)\) \+ \(FxU32 \*\) SST_TEX_ADDRESS\(sst\)',
                       r'(0x800000u + (\1u << 21))', b)
            b = b.replace('ISET(texAddr[0],', 'vinit_write(u, sstbase, texAddr,')
            # MMIO operands become offsets within the already owned BAR.
            b = re.sub(r'SST_TREX\((sst|sstMaster|sstSlave),([^)]*)\)->(\w+)',
                       lambda m: 'VINIT_TMU_' + m[1] + '(' + m[2] + ', ' + m[3] + ')', b)
            operand = r'(?:sst|slaveSst|sstMaster|sstSlave|sstPtr)->([\w.]+)(\[[^]]+\])?'
            def token(operand):
                if operand.startswith('slaveSst'): return 'u->slave'
                if operand.startswith('sstSlave'): return 'sstSlave'
                if operand.startswith('sstMaster'): return 'sstMaster'
                if operand.startswith('sstPtr'): return 'sstPtr'
                return 'sstbase'
            b = re.sub(r'IGET\((' + operand + r')\)',
                       lambda m: 'vinit_read(u, ' + token(m[1]) +
                       ', VINIT_OFFSET(' + m[2] + ')'+ (' + sizeof(FxU32)*(' + m[3][1:-1] + ')' if m[3] else '') + ')', b)
            b = re.sub(r'ISET\((' + operand + r'),',
                       lambda m: 'vinit_write(u, ' + token(m[1]) +
                       ', VINIT_OFFSET(' + m[2] + ')' + (' + sizeof(FxU32)*(' + m[3][1:-1] + ')' if m[3] else '') + ',', b)
            b = re.sub(r'ISET\(VINIT_TMU_(sst|sstMaster|sstSlave)\(([^,]+), ([^)]+)\),',
                       lambda m: 'vinit_write(u, ' + token(m[1]) + ', VINIT_TMU(' + m[2] + ', ' + m[3] + '),', b)
            b = b.replace('ISET(*(FxI32 *) (0xf00000 + (long) sstbase),', 'vinit_write(u, sstbase, 0xf00000u,')
            b = b.replace('ISET(*(long *) (0xf00000 + (long) sstbase),', 'vinit_write(u, sstbase, 0xf00000u,')
            b = b.replace('PCICFG_WR(', 'vinit_config_write(u, ')
            b = re.sub(r'PCICFG_RD\(([^,]+), ([^)]+)\)', r'\2 = vinit_config_read(u, \1)', b)
            b = b.replace('sst1VideoTimingStruct', 'struct voodoo_init_timing')
            b = b.replace('GrScreenResolution_t', 'int32_t').replace('GrScreenRefresh_t', 'int32_t')
            b = b.replace('sst1InitSetVidClkINI(', 'vinit_video_ini(u, ')
            b = b.replace('ATOF(', 'vinit_atof(u, ')
            b = b.replace('ini_scan(envp, "%f", &vidClkFreq)', 'vinit_scan_float(u, envp, &vidClkFreq)')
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
            if name in ('sst1InitGamma', 'sst1InitGammaRGB'):
                b = re.sub(r'static FxBool\s+calledBefore = FXFALSE;', '', b)
                b = b.replace('calledBefore', 'u->b->gamma_called[' + ('0' if name == 'sst1InitGamma' else '1') + ']')
                b = re.sub(r'static FxBool (overRide[RGB]) = FXFALSE;', '', b)
                b = re.sub(r'static double\s+userGammaR = kDefaultVoodoo2Gamma,\s*userGammaG = kDefaultVoodoo2Gamma,\s*userGammaB = kDefaultVoodoo2Gamma;', '', b)
                b = b.replace('static double gammaR, gammaG, gammaB;', '')
                for i, channel in enumerate('RGB'):
                    b = re.sub(r'\boverRide' + channel + r'\b', 'u->b->gamma_override[' + str(i) + ']', b)
                    b = re.sub(r'\buserGamma' + channel + r'\b', 'u->b->user_gamma[' + str(i) + ']', b)
                    if name == 'sst1InitGamma' and chip == 'sst1':
                        b = re.sub(r'\bgamma' + channel + r'\b', 'u->b->gamma_values[' + str(i) + ']', b)
                # Check the numeric conversion before the original unsigned
                # cast. Nonfinite/out-of-range arithmetic cannot become UB.
                b = b.replace('FTOL (', 'vinit_ftol(u, ')
                b = b.replace('FxU32 x, n;', 'FxU32 x;')
                if name == 'sst1InitGammaRGB':
                    # Pure CPU arithmetic consumes no device wait budget.
                    # Conversion failure remains latched; never renew it.
                    marker = ('  // Store gamma values in board info structure' if chip == 'cvg' else
                              '    /* SST-1 video reset must be inactive to load gamma tables */')
                    b = replace(b, marker, '    vinit_after_service(u, !u->b->fault);\n' + marker)
                    if chip == 'cvg':
                        # Listed original bugs: the endpoint predicate is
                        # inverted, and G/B accidentally use the red shift.
                        b = replace(b, '#define GAMMA_COMP_FLOOR(__val) (~(((__val) == 0x00UL) - 0x01UL) & 0xFFUL)',
                                    '#define GAMMA_COMP_FLOOR(__val) ((__val) ? 0xFFu : 0u)')
                        b = b.replace('GAMMA_COMP_FLOOR(gammaTableG[255]) << SST_CLUTDATA_RED_SHIFT',
                                      'GAMMA_COMP_FLOOR(gammaTableG[255]) << SST_CLUTDATA_GREEN_SHIFT')
                        b = b.replace('GAMMA_COMP_FLOOR(gammaTableB[255]) << SST_CLUTDATA_RED_SHIFT',
                                      'GAMMA_COMP_FLOOR(gammaTableB[255]) << SST_CLUTDATA_BLUE_SHIFT')
                    b = b.replace('    return(FXTRUE);',
                        '    if (!u->b->fault) vinit_gamma_record(u, gammaTableR, gammaTableG, gammaTableB);\n    return(FXTRUE);')
                    b = b.replace('  return FXTRUE;',
                        '  if (!u->b->fault) vinit_gamma_record(u, gammaTableR, gammaTableG, gammaTableB);\n  return FXTRUE;')
            b = b.replace('POW(', 'pow(')
            b = re.sub(r'\benvval\s*<<', '(uint32_t)envval <<', b)
            b = re.sub(r'\bmemFifoEntries\s*<<', '(uint32_t)memFifoEntries <<', b)
            if name in ('sst1InitVideo', 'sst1InitVideoBuffers'):
                if chip == 'cvg' and name == 'sst1InitVideo':
                    pass  # The legacy wrapper delegates to VideoBuffers.
                else:
                    counts = 'nCol, nAux' if chip == 'cvg' else 'u->b->ncol, u->b->naux'
                    b = b.replace('    vinit_write(u, sstbase, VINIT_OFFSET(videoDimensions),',
                        '    if (!vinit_video_extent(u, sstVideoRez, ' + counts + ')) return FXFALSE;\n    vinit_write(u, sstbase, VINIT_OFFSET(videoDimensions),')
                    b = b.replace('    // Update info structure',
                        '    if (!vinit_video_extent(u, sstVideoRez, ' + counts + ')) return FXFALSE;\n    // Update info structure', 1)
                    if chip == 'sst1':
                        b = b.replace('    /* Setup SST memory mapper',
                            '    if (!vinit_video_extent(u, sstVideoRez, ' + counts + ')) return FXFALSE;\n    /* Setup SST memory mapper', 1)
                b = re.sub(r'(for\(n=0; n<200000; n\+\+\)\s*sst1InitReturnStatus\(sstbase\);)',
                           r'vinit_settle_begin(u);\n    \1\n    vinit_after_service(u, !u->b->fault);', b)
            if name == 'sst1InitVideo' and chip == 'sst1':
                # The add-in owner switches the monitor after its separate
                # frame/qualification transaction, as for CVG switchPassThru.
                b = b.replace('    sst1InitVgaPassCtrl(sstbase, 0);',
                              '    if (u->switch_pass) sst1InitVgaPassCtrl(sstbase, 0);')
                # The original low-memory branch reserves two slots. A
                # caller requesting triple buffering owns three instead.
                b = replace(b, '(2*sstVideoRez->memOffset)',
                            '((u->b->ncol + u->b->naux)*sstVideoRez->memOffset)')
            if name in ('sst1InitVideo', 'sst1InitSli') and chip == 'sst1':
                # Keep the complete original clear, but clear the third
                # color too: triple mode has no auxiliary attachment.
                # Rotate through the original back-buffer clear and
                # return to the initial front without changing its mode.
                token = 'sstMaster' if name == 'sst1InitSli' else 'sst'
                base = 'sstbase0' if name == 'sst1InitSli' else 'sstbase'
                target = token if name == 'sst1InitSli' else base
                marker = '        vinit_write(u, ' + target + ', VINIT_OFFSET(nopCMD), 0x1);'
                extra = ('        if (u->b->ncol == 3u) {\n'
                         '            sst1InitIdle(' + base + ');\n'
                         '            vinit_write(u, ' + target + ', VINIT_OFFSET(swapbufferCMD), 0x1);\n'
                         '            sst1InitIdle(' + base + ');\n'
                         '            vinit_write(u, ' + target + ', VINIT_OFFSET(fastfillCMD), 0x0);\n'
                         '            sst1InitIdle(' + base + ');\n'
                         '            vinit_write(u, ' + target + ', VINIT_OFFSET(swapbufferCMD), 0x1);\n'
                         '            sst1InitIdle(' + base + ');\n'
                         '            vinit_write(u, ' + target + ', VINIT_OFFSET(swapbufferCMD), 0x1);\n'
                         '            sst1InitIdle(' + base + ');\n'
                         '        }\n')
                b = replace(b, marker, extra + marker)
            if name == 'sst1InitComputeClkParamsATT_Int':
                b = b.replace('lBestErr, lBestFreq;', 'lBestErr, lBestFreq __attribute__((unused));')
            # The prior owner supplies a 100 us platform delay for these
            # processor-speed-dependent spins. Keep every original delay site.
            b = re.sub(r'for\(delay=0;delay<10000;\)\s*delay\+\+;', 'vinit_delay(u);', b)
            if not re.search(r'\bdelay\b', re.sub(r'/\*.*?\*/|//[^\n]*', '', b, flags=re.S).replace('volatile int delay;', '')):
                b = b.replace('volatile int delay;', '')
            b = b.replace('while(1)', 'while(vinit_poll(u))')
            b = b.replace('while(++loop < timeout)', 'while(vinit_poll(u) && ++loop < timeout)')
            b = b.replace('}while( delay == 50000 );', '}while(vinit_reset_retry(u, delay == 50000));')
            b = b.replace('while( sst1InitReturnStatus', 'while(vinit_poll(u) && sst1InitReturnStatus')
            b = b.replace('while(!(sst1InitReturnStatus', 'while(vinit_poll(u) && !(sst1InitReturnStatus')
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
            b = b.replace('vinit_' + chip + '_' + name + '(u, ',
                          'vinit_' + chip + '_' + name + '(struct voodoo_init *u, ', 1)
            b = re.sub(r'FxU32\s*\*\s*sstbase', 'void *sstbase', b)
            if re.search(r'\bsstbase\b', b[:b.index('{')]):
                b = b.replace('{', '{\n    (void)sstbase;', 1)
            # Ensure no original MMIO expression silently bypassed the seam.
            code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"', '', b, flags=re.S)
            if re.search(r'\b(?:ISET|IGET|PCICFG_\w+|sst1CurrentBoard|sst1BoardInfo|SST_TREX|sst|slaveSst)\b|'
                         r'\b(?:sstMaster|sstSlave|sstPtr)\s*->', code):
                raise ValueError('unadapted access in ' + name)
            bodies.append(b)
    code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"', '', '\n'.join(bodies), flags=re.S)
    constants = []
    def constant(name):
        if name in constants:
            return
        if name not in definitions:
            if name.startswith('GR_RESOLUTION_') and name.endswith('_AUTOFLIPPED'):
                # The original optional H3D SDK has separate enum headers;
                # these references remain under its original #ifdef H3D.
                return
            raise ValueError('missing constant ' + name)
        constants.append(name)
        for dependency in re.findall(r'\b(?:SST\w+|COLOR\w+|SENSE\d|XY_ONE|GR_\w+|CANOPUS_ID|CLOCK_MULTIPLIER|kDefaultVoodoo2Gamma)\b', definitions[name].split(name, 1)[1]):
            constant(dependency)
    for name in sorted(set(re.findall(r'\b(?:SST\w+|COLOR\w+|SENSE\d|XY_ONE|GR_\w+|CANOPUS_ID|CLOCK_MULTIPLIER|kDefaultVoodoo2Gamma)\b', code))):
        constant(name)
    # Register masks are unsigned bit patterns, including bit 31. Upstream
    # uses signed literals in several defaults (e.g. 0x1ff << 23).
    for name in constants:
        definitions[name] = re.sub(r'\b(0x[0-9a-fA-F]+|[0-9]+)(?=\s*<<)', r'\1u', definitions[name])
    prefix = 'vinit_' + chip
    # Keep every selected original initializer, named fields and float
    # literals. Each selection is copied before mutable override handling.
    timing_header = read(header_paths[1])
    timing_type = read('glide3x/cvg/incsrc/cvginfo.h') if chip == 'cvg' else timing_header
    timing_type = timing_type[:timing_type.index('} sst1VideoTimingStruct;')]
    timing_type = timing_type[timing_type.rindex('typedef struct'):]
    fields = re.findall(r'\b(?:FxU32|FxBool|float)\s+(\w+)\s*;', timing_type)
    tables = []
    for name in sorted(set(re.findall(r'vinit_' + chip + r'_timing_(\w+)', '\n'.join(bodies)))):
        matches = re.findall(r'sst1VideoTimingStruct SST_VREZ_' + name + r'\s*=\s*\{(.*?)\};', timing_header, re.S)
        # CVG has a disabled old 512x384_60 table, followed by its replacement.
        values = re.sub(r'/\*.*?\*/|//[^\n]*', '', matches[-1], flags=re.S).strip().rstrip(',').split(',')
        if len(values) != len(fields):
            raise ValueError('timing initializer shape: ' + name)
        tables.append('static const struct voodoo_init_timing ' + prefix + '_timing_' + name + ' = {\n' +
                      '\n'.join('    .' + field + ' = ' + value.strip() + ',' for field, value in zip(fields, values)) + '\n};')
    parts = [*notices,
             '/* MODIFIED by CiukiOS on 2026-12-21, GLIDE license 3.2(d):\n'
             ' * complete original initialization bodies and register declarations;\n'
             ' * checked owned accesses, explicit board state and bounded waits.\n'
             ' * See ciuki/PATCHES.md; original vendored bytes are unchanged. */',
             '#define BIT(n) (1u << (n))', '#define FXBIT(n) (1u << (n))', vertex, declaration,
             '#define VINIT_OFFSET(field) ((uint32_t)offsetof(' + prefix + '_registers, field))',
             '#define VINIT_TMU(n, field) ((0x800u << (n)) + VINIT_OFFSET(field))',
             *['#pragma push_macro("' + name + '")\n#undef ' + name + '\n' + definitions[name] for name in constants], *tables,
             *[b[:b.index('{')].rstrip() + ';' for b in bodies], *bodies,
             *['#undef ' + name + '\n#pragma pop_macro("' + name + '")' for name in constants],
             '#undef BIT\n#undef FXBIT\n#undef VINIT_OFFSET\n#undef VINIT_TMU']
    return '\n'.join(line.rstrip() for line in '\n'.join(parts).splitlines()) + '\n'


def video_settings():
    # Include the full original initialization closure: discovery and SLI
    # consume settings before/after the video entry itself.
    # Use their original spelling (including CVG's mixed-case resolutions).
    names = set()
    for base in ('glide3x/cvg/init/', 'glide3x/sst1/init/initvg/'):
        for unit in ('video.c', 'sst1init.c', 'info.c', 'util.c', 'dac.c', 'gamma.c', 'sli.c'):
            source = read(base + unit)
            names.update(re.findall(r'GETENV\(\s*\(*\s*"([^"]+)"', source))
    return ('/* Generated from hash-checked original Glide initialization units. */\n'
            '#ifndef CIUKI_VOODOO_VIDEO_SETTINGS_H\n#define CIUKI_VOODOO_VIDEO_SETTINGS_H\n'
            '#define CM_VOODOO_VIDEO_SETTINGS ' + str(len(names)) + 'u\n'
            'static const char *const cm_voodoo_video_settings[CM_VOODOO_VIDEO_SETTINGS] '
            '__attribute__((unused)) = {\n' +
            ''.join('    "' + name + '",\n' for name in sorted(names)) + '};\n#endif\n')


if __name__ == '__main__':
    for chip in ('sst1', 'cvg'):
        path = ROOT / ('ciuki/gen/init_' + chip + '_upstream.h')
        result = render(chip)
        if '--check' in sys.argv:
            if not path.exists() or path.read_text() != result:
                raise SystemExit('stale ' + str(path))
        else:
            path.write_text(result)
    path = ROOT / 'ciuki/gen/video_settings.h'
    result = video_settings()
    if '--check' in sys.argv:
        if not path.exists() or path.read_text() != result:
            raise SystemExit('stale ' + str(path))
    else:
        path.write_text(result)
