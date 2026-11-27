import copy
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path
import sys
import unittest
import zlib

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'scripts/test'))
import loader_model as model
from loader_parser_machine import LoaderParserMachine, SYMBOLS


def layout_selector(sequence=1, layout=0, state=1):
    """Independent CLAY fixture, using the revision-1 contract's byte offsets."""
    data = bytearray(512)
    struct.pack_into('<4sHHIIQQQQ', data, 0, b'CLAY', 1, 64, 512, 0,
                     sequence, 0x1234567800000800, 1, 1)
    struct.pack_into('<I', data, 52, 288)
    direction = 1 if state in (3, 4, 5) else 2 if state in (8, 9) else 0
    struct.pack_into('<IIIIQQ', data, 64, layout, 1, state, direction, 1, 0)
    data[96:224] = bytes(range(128))
    for offset, path in ((224, b'/System/VMM.ELF'),
                         (288, b'/System/Rollback/System/VMM.ELF')):
        data[offset:offset + len(path)] = path
    return seal_selector(data)


def seal_selector(data):
    data = bytearray(data)
    struct.pack_into('<I', data, 48, 0)
    struct.pack_into('<I', data, 48, zlib.crc32(data))
    return bytes(data)


@unittest.skipUnless(shutil.which('nasm') and shutil.which('ndisasm'), 'requires NASM')
class LayoutSelectorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.symbols = (*SYMBOLS, 'layout_floor_check', 'layout_no_fallback',
                       'layout_selected', 'update_fallback', 'rollback_kernel',
                       'elf_load', 'print', 'cv_crc', 'dosboot_select',
                       'dosboot_selected')
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        cls.folder = tempfile.TemporaryDirectory(prefix='layout-selector-', dir=out)
        asm, binary = Path(cls.folder.name) / 'loader.asm', Path(cls.folder.name) / 'loader.bin'
        asm.write_text('%include "src/boot/ciukldr.asm"\nsection .parser_symbols align=1\ndw '
                       + ','.join(cls.symbols) + '\n')
        subprocess.run(['nasm', '-f', 'bin', str(asm), '-o', str(binary)], cwd=ROOT, check=True)
        cls.machine = LoaderParserMachine(binary, cls.symbols)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def probe(self, slots=(None, None), update=16, anchor=16):
        m = self.machine
        m.reset()
        m.var('system_cluster', 7, 32)
        # Exercise initialization even on a second/warm probe.
        m.var('layout_no_fallback', 1, 8)
        self.lookups, self.reads = [], []
        opened = None

        def find():
            nonlocal opened
            at = m.read('si') + 0x20000
            name = bytes(m.mem[at:at + 11])
            self.lookups.append((m.read('eax'), name))
            if name in (b'UPDATE     ', b'NLAY       '):
                parent, cluster, attr = (7, 10, update) if name == b'UPDATE     ' else (10, 11, anchor)
                self.assertEqual(m.read('eax'), parent)
                m.carry = attr is None
                m.write('eax', cluster, 32)
                m.var('found_attr', attr or 0, 8)
                return
            self.assertEqual(m.read('eax'), 11)
            self.assertIn(name, (b'SELECT  0  ', b'SELECT  1  '))
            index = int(chr(name[8]))
            item = slots[index]
            m.carry = item is None
            if item is not None:
                attr, opened = item if isinstance(item, tuple) else (0x26, item)
                m.var('found_attr', attr, 8)
                m.var('found_size', len(opened), 32)
                m.write('eax', 20 + index, 32)

        def read():
            self.assertEqual(m.read('cx'), 512)
            self.assertEqual(m.read('es'), 0x2000)
            self.assertEqual(len(opened), 512)
            at = m.read('es') * 16 + m.read('di')
            m.mem[at:at + 512] = opened
            self.reads.append(opened)

        m.hooks[m.symbols['directory_find']] = find
        m.hooks[m.symbols['file_read']] = read
        registers = m.regs.copy()
        ok = m.run('layout_floor_check')
        if ok:
            self.assertEqual(m.regs, registers)
        else:
            at = 0x20000 + m.read('si')
            message = b'L:LAYOUT_RECOVERY\0'
            self.assertEqual(bytes(m.mem[at:at + len(message)]), message)
        return ok

    def selected(self):
        m = self.machine
        at = 0x20000 + m.symbols['layout_selected']
        return bytes(m.mem[at:at + 512])

    def test_absent_journal_and_malformed_anchors(self):
        for update, anchor, ok in ((None, None, True), (16, None, True),
                                    (0x20, None, False), (16, 0x20, False),
                                    (16, 16, False)):
            with self.subTest(update=update, anchor=anchor):
                self.assertEqual(self.probe(update=update, anchor=anchor), ok)
                self.assertEqual(self.reads, [])
                if ok:
                    self.assertEqual(self.machine.var('layout_no_fallback', bits=8), 0)

    def test_each_slot_and_duplicate_records(self):
        record = layout_selector(0x123456789abcdef0, 1, 6)
        for slots in ((record, None), (None, record), (record, record)):
            with self.subTest(slots=tuple(x is not None for x in slots)):
                self.assertTrue(self.probe(slots))
                self.assertEqual(self.selected(), record)
                self.assertEqual(self.machine.var('layout_no_fallback', bits=8), 1)
                self.assertEqual([name for _, name in self.lookups][-2:],
                                 [b'SELECT  0  ', b'SELECT  1  '])

    def test_unsigned_64_bit_newest_sequence_wins_in_either_slot(self):
        for low, high in ((1, 2), (0x7fffffff, 0x80000000),
                          (0xffffffff, 0x100000000),
                          (0x7fffffffffffffff, 0x8000000000000000),
                          (0xffffffff00000001, 0xffffffff00000002),
                          (0xfffffffffffffffe, 0xffffffffffffffff)):
            old, new = layout_selector(low), layout_selector(high, 1, 7)
            for slots in ((old, new), (new, old)):
                with self.subTest(sequences=(low, high), reversed=slots[0] == new):
                    self.assertTrue(self.probe(slots))
                    self.assertEqual(self.selected(), new)
                    self.assertEqual(self.machine.var('layout_no_fallback', bits=8), 1)
        # A newer complete inverse restores OLD and lifts the restriction.
        self.assertTrue(self.probe((layout_selector(10, 1, 7), layout_selector(11))))
        self.assertEqual(self.machine.var('layout_no_fallback', bits=8), 0)

    def test_corrupt_slots_never_override_a_valid_older_record(self):
        valid = layout_selector(1)
        newer = layout_selector(2, 1, 6)
        invalid = []
        # Reseal each format error so the header checks are independent of CRC.
        for at, form, value in ((0, '4s', b'CJCP'), (4, 'H', 2), (6, 'H', 63),
                                (8, 'I', 511), (8, 'I', 513)):
            data = bytearray(newer)
            struct.pack_into('<' + form, data, at, value)
            invalid.append(seal_selector(data))
        # Cover envelope, body, checksum and final byte with actual torn bytes.
        for at in (16, 20, 48, 51, 64, 72, 96, 224, 351, 511):
            data = bytearray(newer)
            data[at] ^= 0x80
            invalid.append(bytes(data))
        invalid.extend((newer[:511], newer + b'\0', (0x10, newer)))
        for index, bad in enumerate(invalid):
            for slots in ((valid, bad), (bad, valid)):
                with self.subTest(corruption=index, reversed=slots[0] != valid):
                    self.assertTrue(self.probe(slots))
                    self.assertEqual(self.selected(), valid)
                    self.assertEqual(self.machine.var('layout_no_fallback', bits=8), 0)
            with self.subTest(both_bad=index):
                self.assertFalse(self.probe((bad, bad)))

    def test_equal_sequence_conflicts_require_recovery(self):
        for at in (24, 64, 72, 96, 224, 511):
            record = layout_selector(3)
            changed = bytearray(record)
            changed[at] ^= 1
            with self.subTest(offset=at):
                self.assertFalse(self.probe((record, seal_selector(changed))))

    def test_all_states_boot_the_primary_and_fence_rollback(self):
        m = self.machine
        for state in range(1, 11):
            for layout in (0, 1):
                with self.subTest(state=state, layout=layout):
                    self.assertTrue(self.probe((layout_selector(layout=layout, state=state), None)))
                    allowed = state == 1 and layout == 0
                    self.assertEqual(m.var('layout_no_fallback', bits=8), int(not allowed))
                    seen = []

                    def find():
                        at = m.read('si') + 0x20000
                        seen.append((m.read('eax'), bytes(m.mem[at:at + 11])))
                        m.var('found_attr', 0, 8)
                        m.var('found_size', 52, 32)
                        m.write('eax', 25, 32)
                        m.carry = False

                    m.hooks[m.symbols['directory_find']] = find
                    m.hooks[m.symbols['print']] = lambda: None
                    self.assertTrue(m.run('elf_load', stop=m.symbols['file_open']))
                    self.assertEqual(seen, [(7, b'VMM     ELF')])
                    m.write('esp', 0x7c00)
                    if allowed:
                        continue
                    # An inherited request cannot force an older kernel, and
                    # a missing primary cannot enter the automatic fallback.
                    m.var('update_fallback', 1, 8)
                    seen.clear()
                    self.assertTrue(m.run('elf_load', stop=m.symbols['file_open']))
                    self.assertEqual(seen, [(7, b'VMM     ELF')])
                    m.write('esp', 0x7c00)
                    self.assertEqual(m.var('update_fallback', bits=8), 0)
                    seen.clear()
                    self.assertTrue(m.run('rollback_kernel'))
                    self.assertTrue(m.carry)
                    self.assertEqual(seen, [])
                    m.hooks[m.symbols['directory_find']] = lambda: setattr(m, 'carry', True)
                    self.assertFalse(m.run('elf_load'))
                    self.assertEqual(m.var('update_fallback', bits=8), 0)

    def test_protected_generation_cannot_enter_physical_dos_before_replay(self):
        for state, layout in ((2, 0), (3, 0), (4, 0), (5, 0), (6, 1),
                              (7, 1), (8, 1), (9, 1), (10, 1)):
            with self.subTest(state=state):
                self.assertTrue(self.probe((layout_selector(layout=layout, state=state), None)))
                m = self.machine
                m.var('dosboot_selected', 1, 8)
                lookups = list(self.lookups)
                self.assertTrue(m.run('dosboot_select'))
                self.assertEqual(m.var('dosboot_selected', bits=8), 0)
                self.assertEqual(self.lookups, lookups)

    def test_old_selector_keeps_explicit_and_automatic_fallback(self):
        for requested in (False, True):
            with self.subTest(requested=requested):
                self.assertTrue(self.probe((layout_selector(), None)))
                m = self.machine
                m.var('update_fallback', int(requested), 8)
                seen = []

                def find():
                    at = m.read('si') + 0x20000
                    name = bytes(m.mem[at:at + 11])
                    seen.append((m.read('eax'), name))
                    if name == b'VMM     ELF' and m.read('eax') == 7:
                        m.carry = True  # missing primary, automatic fallback
                        return
                    parent, cluster, attr = {
                        b'ROLLBACK   ': (7, 30, 16),
                        b'SYSTEM     ': (30, 31, 16),
                        b'VMM     ELF': (31, 32, 0),
                    }[name]
                    self.assertEqual(m.read('eax'), parent)
                    m.var('found_attr', attr, 8)
                    m.var('found_size', 52, 32)
                    m.write('eax', cluster, 32)
                    m.carry = False

                m.hooks[m.symbols['directory_find']] = find
                m.hooks[m.symbols['print']] = lambda: None
                self.assertTrue(m.run('elf_load', stop=m.symbols['file_open']))
                self.assertEqual(seen, ([] if requested else [(7, b'VMM     ELF')]) +
                                 [(7, b'ROLLBACK   '), (30, b'SYSTEM     '), (31, b'VMM     ELF')])
                self.assertEqual(m.read('eax'), 32)
                self.assertEqual(m.var('update_fallback', bits=8), 1)


class LoaderModelTests(unittest.TestCase):
    @unittest.skipUnless(shutil.which('nasm') and shutil.which('ndisasm'), 'requires NASM')
    def test_native_layout_floor_assembled_before_all_boot_choices(self):
        symbols = (*SYMBOLS, 'layout_floor_check')
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='layout-loader-', dir=out) as folder:
            asm, binary = Path(folder) / 'loader.asm', Path(folder) / 'loader.bin'
            asm.write_text('%include "src/boot/ciukldr.asm"\nsection .parser_symbols align=1\ndw '
                           + ','.join(symbols) + '\n')
            subprocess.run(['nasm', '-f', 'bin', str(asm), '-o', str(binary)], cwd=ROOT, check=True)
            self.assertEqual(binary.stat().st_size - 2 * len(symbols), 48 * 512)
            machine = LoaderParserMachine(binary, symbols)
            for update, directory, anchor in ((False, True, False), (True, True, False),
                                               (True, True, True), (True, False, False)):
                with self.subTest(update=update, directory=directory, anchor=anchor):
                    machine.reset()
                    machine.var('system_cluster', 7, 32)
                    calls = []

                    def directory_find():
                        si = machine.read('si') + 0x20000
                        name = bytes(machine.mem[si:si + 11])
                        calls.append(name)
                        if name == b'UPDATE     ':
                            self.assertEqual(machine.read('eax'), 7)
                            machine.carry = not update
                            machine.write('eax', 10, 32)
                            machine.var('found_attr', 16 if directory else 0, 8)
                        elif name == b'NLAY       ':
                            self.assertEqual(machine.read('eax'), 10)
                            machine.carry = not anchor
                            machine.write('eax', 11, 32)
                        else:
                            self.assertIn(name, (b'SELECT  0  ', b'SELECT  1  '))
                            self.assertEqual(machine.read('eax'), 11)
                            machine.carry = True

                    machine.hooks[machine.symbols['directory_find']] = directory_find
                    self.assertEqual(machine.run('layout_floor_check'), not update or (directory and not anchor))
                    self.assertEqual(len(calls), (4 if anchor else 2) if update and directory else 1)
        # The executed guard is called before config/startup/DOS/menu choices.
        disk = (ROOT / 'src/boot/ciukldr/disk.inc').read_text()
        mount = disk.split('fat_mount:', 1)[1].split('fat_error:', 1)[0]
        self.assertIn('mov [system_cluster], eax\n    call layout_floor_check\n    ret', mount)
        loader = (ROOT / 'src/boot/ciukldr.asm').read_text()
        for consumer in ('config_read', 'dosboot_select', 'boot_menu', 'elf_load'):
            self.assertLess(loader.index('call fat_mount'), loader.index('call ' + consumer))

    @unittest.skipUnless(shutil.which('nasm') and shutil.which('ndisasm'), 'requires NASM')
    def test_usbscan_option_assembled_allowlist(self):
        # f0-54 parser: usbscan=0 is one exact entry of the BOOT.CFG option list
        # without a loader action; the kernel reads it from the copied options.
        menu=(ROOT/'src/boot/ciukldr/menu.inc').read_text()
        options=menu.split('option_tokens db',1)[1].split('\n',1)[0]
        self.assertIn("'usbscan=0',0",options)
        out=ROOT/'build/host';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='usbscan-loader-',dir=out) as folder:
            asm=Path(folder)/'loader.asm';binary=Path(folder)/'loader.bin'
            asm.write_text('%include "src/boot/ciukldr.asm"\nsection .parser_symbols align=1\ndw '
                           +','.join(SYMBOLS)+'\n')
            subprocess.run(['nasm','-f','bin',str(asm),'-o',str(binary)],cwd=ROOT,check=True)
            machine=LoaderParserMachine(binary)
            for token in ('usbscan=0','usbscan=1','usbscan=00','xusbscan=0','USBscan=0','usbscan=0\r\n'):
                with self.subTest(token=token):
                    self.assertEqual(machine.config(token),token.strip()=='usbscan=0')
                    if token.strip()=='usbscan=0':self.assertEqual(machine.field(8)&3,2)
            self.assertTrue(machine.config('serial=0 usbscan=0\r\nsafe=1 mode=0x0118'))
            self.assertEqual((machine.field(8)&3,machine.var('preferred_mode')),(1,0x118))
        self.assertEqual(model.boot_options('serial=0 usbscan=0\r\nsafe=1 mode=0x0118'),
                         {'safe':True,'serial':False,'mode':0x118})
        for token in ('usbscan=1','usbscan=00','xusbscan=0','USBscan=0'):
            with self.assertRaises(ValueError):model.boot_options(token)

    @unittest.skipUnless(shutil.which('nasm') and shutil.which('ndisasm'), 'requires NASM')
    def test_ecpoll_option_assembled_allowlist(self):
        # f1-100: ecpoll=0 and ecpoll=1 are exact BOOT.CFG options without a
        # loader action; the kernel keeps the ThinkPad EC volume poll off unless
        # ecpoll=1 (and ecpoll=0 wins). Both fit the loader's byte budget.
        menu=(ROOT/'src/boot/ciukldr/menu.inc').read_text()
        options=menu.split('option_tokens db',1)[1].split('\n',1)[0]
        self.assertIn("'ecpoll=0',0",options)
        self.assertIn("'ecpoll=1',0",options)
        out=ROOT/'build/host';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='ecpoll-loader-',dir=out) as folder:
            asm=Path(folder)/'loader.asm';binary=Path(folder)/'loader.bin'
            asm.write_text('%include "src/boot/ciukldr.asm"\nsection .parser_symbols align=1\ndw '
                           +','.join(SYMBOLS)+'\n')
            subprocess.run(['nasm','-f','bin',str(asm),'-o',str(binary)],cwd=ROOT,check=True)
            machine=LoaderParserMachine(binary)
            for token in ('ecpoll=0','ecpoll=1','ecpoll=00','ecpoll=11','ecpoll=2','xecpoll=0','ECpoll=1',
                          'ecpoll=','ecpoll=0\r\n','ecpoll=1\r\n'):
                with self.subTest(token=token):
                    valid=token.strip() in ('ecpoll=0','ecpoll=1')
                    self.assertEqual(machine.config(token),valid)
                    if valid:self.assertEqual(machine.field(8)&3,2)
            self.assertTrue(machine.config('serial=0 ecpoll=1 usbscan=0\r\nsafe=1 mode=0x0118 ecpoll=0'))
            self.assertEqual((machine.field(8)&3,machine.var('preferred_mode')),(1,0x118))
        self.assertEqual(model.boot_options('serial=0 ecpoll=1 usbscan=0\r\nsafe=1 mode=0x0118 ecpoll=0'),
                         {'safe':True,'serial':False,'mode':0x118})
        self.assertEqual(model.boot_options('ecpoll=1'),{'safe':False,'serial':True,'mode':None})
        for token in ('ecpoll=00','ecpoll=11','ecpoll=2','xecpoll=0','ECpoll=1','ecpoll='):
            with self.assertRaises(ValueError):model.boot_options(token)

    def test_uart_outcomes_and_disable(self):
        for options, state in (({}, 1), ({'bda': 0}, 2), ({'bda': 0x2f8}, 2),
                               ({'scratch': False}, 3), ({'lsr': 0xff}, 4),
                               ({'divisor_low': 0}, 5), ({'divisor_high': 1}, 5)):
            with self.subTest(options=options):
                uart = model.LoaderUART(flags=0x2003, **options)
                self.assertEqual(uart.state, state)
                self.assertEqual((uart.base, uart.divisor, uart.flags),
                                 (0x3f8, 3, 0x2003) if state == 1 else (0, 0, 0x2001))
        uart = model.LoaderUART()
        for _ in range(16384):
            uart.putc(65)
        self.assertEqual((uart.state, uart.budget, len(uart.sent)), (1, 0, 16384))
        uart.putc(66)
        self.assertEqual((uart.state, uart.base, uart.divisor, uart.flags), (7, 0, 0, 0))
        uart.putc(67)
        self.assertEqual(len(uart.sent), 16384)
        for lsr in (0, 0xff):
            uart = model.LoaderUART(flags=0x2003)
            uart.putc(65, lsr)
            self.assertEqual((uart.state, uart.base, uart.divisor, uart.flags), (6, 0, 0, 0x2001))

    def test_cpu_minimum_features_and_signatures(self):
        for signature,expected in ((0x652,(6,5,2)), (0x623,(6,2,3)),
                                   (0xf29,(15,2,9)), (0x000106a5,(6,26,5)),
                                   (0x00230f12,(17,49,2))):
            with self.subTest(signature=hex(signature)):
                result=model.cpu_minimum(True,1,signature,1<<15)
                self.assertEqual((result['family'],result['model'],result['stepping']),expected)
                self.assertEqual(result['signature'],signature)
        # No FXSR or SSE is necessary; neither compensates for absent CMOV.
        for present,leaf,features in ((False,1,1<<15),(True,0,1<<15),
                                     (True,1,0),(True,1,(1<<24)|(1<<25))):
            with self.subTest(present=present,leaf=leaf,features=features):
                with self.assertRaisesRegex(ValueError,'i686 CPU with CMOV'):
                    model.cpu_minimum(present,leaf,0x543,features)

    def test_pre_disk_firmware_minimum_and_recovery(self):
        cpu=dict(cpuid_present=True,max_basic_leaf=1,signature=0x652,features_edx=1<<15)
        memory=[dict(base=0x100000,length=127*1024**2,type=1)]
        for version in (0x200,0x300):
            result=model.boot_minimum(cpu,memory,dict(signature='VESA',version=version))
            self.assertTrue(result['vbe_present'])
            self.assertEqual(result['memory'],model.normalize_e820(memory))
        for controller in (None,dict(query_ax=0x14f,signature='VESA',version=0x100)):
            self.assertFalse(model.boot_minimum(cpu,memory,controller)['vbe_present'])
        for controller in (dict(signature='VESA',version=0x102),dict(signature='bad',version=0x300)):
            with self.assertRaisesRegex(ValueError,'VBE 2.0'):
                model.boot_minimum(cpu,memory,controller)
        for entries,options in (([],{}),(memory,{'complete':False}),(memory,{'signature':'bad'}),
                                ([dict(base=2**64-1,length=2,type=1)],{})):
            with self.assertRaisesRegex(ValueError,'BIOS E820 memory map'):
                model.boot_minimum(cpu,entries,**options)
        # Refusal order matches assembly: no VBE/disk work after a CPU/map failure.
        with self.assertRaisesRegex(ValueError,'i686 CPU'):
            model.boot_minimum(dict(cpuid_present=False),[],dict(version=0x100))

    def test_production_minimum_gate_precedes_disk_and_halts(self):
        loader=(ROOT/'src/boot/ciukldr.asm').read_text()
        entry=loader.split('entry:',1)[1].split('; All errors',1)[0]
        calls=['call uart_init','call cpu_minimum','call memory_collect','call vbe_minimum',
               'call platform_collect','call fat_mount','call config_read','call elf_load']
        self.assertEqual([entry.index(c) for c in calls],sorted(entry.index(c) for c in calls))
        platform=(ROOT/'src/boot/ciukldr/platform.inc').read_text()
        halt=platform.split('minimum_halt:',1)[1].split('; Optional firmware',1)[0]
        self.assertIn('cli',halt);self.assertIn('hlt',halt)
        self.assertNotIn('int 0x16',halt);self.assertNotIn('int 0x13',halt)
        # minimum_halt prints the shared prefix, then the caller's message tail.
        prefix='CIUKI: this PC needs '
        self.assertIn("minimum_prefix db '"+prefix+"',0",platform)
        self.assertIn('mov si, minimum_prefix',halt)
        memory=(ROOT/'src/boot/ciukldr/memory.inc').read_text()
        for message,source in ((model.CPU_MINIMUM_ERROR,platform),(model.VBE_MINIMUM_ERROR,platform),
                               (model.E820_MINIMUM_ERROR,memory)):
            self.assertTrue(message.startswith(prefix),message)
            self.assertIn("db '"+message[len(prefix):]+"',0",source)

    def test_menu_safe_sources_are_monotonic(self):
        config = model.boot_options('safe=1 safe=0')
        self.assertTrue(model.menu_choice('N', config['safe']))
        fw_cfg = model.selector('f1:safe run=12345678 safe=1', 'fw_cfg', True)
        self.assertTrue(model.menu_choice('n', fw_cfg['safe']))
        self.assertTrue(model.menu_choice('S'))
        self.assertFalse(model.menu_choice('N'))

    @unittest.skipUnless(shutil.which('nasm') and shutil.which('ndisasm'), 'requires NASM')
    def test_setup_cd_assembled_option_and_budget(self):
        out = ROOT / 'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='setup-loader-', dir=out) as folder:
            asm = Path(folder) / 'loader.asm'
            binary = Path(folder) / 'loader.bin'
            asm.write_text('%include "src/boot/ciukldr.asm"\nsection .parser_symbols align=1\ndw '
                           + ','.join(SYMBOLS) + '\n')
            subprocess.run(['nasm', '-f', 'bin', str(asm), '-o', str(binary)], cwd=ROOT, check=True)
            self.assertEqual(binary.stat().st_size - 2 * len(SYMBOLS), 48 * 512)
            machine = LoaderParserMachine(binary)
            for token in ('setup=1', 'setup=1\r\n', 'setup=0', 'setup=10', 'setup=',
                          'setup=1x', 'xsetup=1', 'SETUP=1'):
                with self.subTest(token=token):
                    self.assertEqual(machine.config(token), token.strip() == 'setup=1')
                    if token.strip() == 'setup=1':
                        self.assertEqual(machine.field(8) & 3, 2)
            self.assertTrue(machine.config('serial=0 usbscan=0 ecpoll=1 setup=1\r\nsafe=1 mode=0x0118'))
            self.assertEqual((machine.field(8) & 3, machine.var('preferred_mode')), (1, 0x118))

    def test_setup_cd_boot_option(self):
        # f9-01 (O2): the Setup CD's BOOT.CFG; the token only passes through.
        self.assertEqual(model.boot_options('safe=0 serial=1 setup=1\n'),
                         {'safe':False,'serial':True,'mode':None})
        for token in ('setup=0','setup=10','xsetup=1','setup=','setup=1x','SETUP=1'):
            with self.subTest(token=token), self.assertRaises(ValueError):
                model.boot_options(token)
        loader = (ROOT / 'src/boot/ciukldr/menu.inc').read_text()
        self.assertIn("'setup=1',0", loader)

    def test_software_acceleration_boot_option(self):
        self.assertEqual(model.boot_options('safe=0\r\naccel=0 serial=1'),
                         {'safe':False,'serial':True,'mode':None})
        for token in ('accel=1','accel=00','xaccel=0','accel=0x','accel='):
            with self.subTest(token=token), self.assertRaises(ValueError):
                model.boot_options(token)

    def test_hardware_replay(self):
        for machine in ('t23','e500'):
            data=json.loads((ROOT/'tests/fixtures/hardware'/machine/'replay.json').read_text())
            self.assertEqual(model.input_policy(data['pci'],data['pci_bios_ok']),data['expected_input_policy'])
            for memory in data['memory_maps']:
                self.assertEqual(model.normalize_e820(memory['entries']),memory['expected']['normalized'])
                self.assertEqual(sum((b-a)//4096 for a,b in model.page_candidates(memory['entries'])),memory['expected']['candidate_pages'])
            for video in data['video_sets']:
                for safe,key in ((False,'normal'),(True,'safe')):
                    self.assertEqual(model.select_video(video['controller'],video['modes'],safe=safe),video['expected'][key])

    def test_t23_malformed_scanline_is_not_repaired(self):
        data=json.loads((ROOT/'tests/fixtures/hardware/t23/replay.json').read_text())
        bad=data['video_sets'][0]
        self.assertEqual(model.mode_eligibility(bad['controller'],bad['modes'][0]),'scanline')
        self.assertTrue(model.select_video(bad['controller'],bad['modes'])['text'])

    def test_twenty_byte_ext_and_overlap_rounding(self):
        records=[dict(base=1,length=0x6fff,type=1,record_size=20,ext=0),dict(base=0x2800,length=0x100,type=4)]
        self.assertEqual(model.normalize_e820(records),[
            dict(base=0x1000,length=0x1000,type=1,ext=1),dict(base=0x2800,length=0x100,type=4,ext=1),dict(base=0x3000,length=0x4000,type=1,ext=1)])
        # Splitting the same usable span at unaligned overlap boundaries must
        # not discard a complete page before inward rounding.
        records=[dict(base=0,length=8192,type=1),dict(base=17,length=3000,type=1)]
        self.assertEqual(model.normalize_e820(records),[dict(base=0,length=8192,type=1,ext=1)])

    def test_e820_rejection_and_disabled_entries(self):
        good=dict(base=0x100000,length=0x10000,type=1)
        for records in ([],[dict(base=2**64-1,length=2,type=1)],[dict(base=0,length=0,type=1)],[dict(base=0,length=4096,type=1,record_size=21)],[dict(base=0,length=4096,type=1,ext=0)],[good]*129):
            with self.subTest(records=records[:1]),self.assertRaises(ValueError):model.normalize_e820(records)
        with self.assertRaises(ValueError):model.normalize_e820([good],complete=False)
        self.assertEqual(model.normalize_e820([good,dict(base=0,length=4096,type=1,ext=0)]),[dict(**good,ext=1)])

    def test_unknown_type_is_reserved_and_clipped_allocations(self):
        records=[dict(base=0,length=1024**3,type=1),dict(base=0x200000,length=4096,type=99)]
        normalized=model.normalize_e820(records)
        self.assertEqual(normalized[1]['type'],99)
        ranges=model.page_candidates(records)
        self.assertEqual(ranges[0][0],0x100000);self.assertEqual(ranges[-1][1],768*1024**2)

    def video(self):
        data=json.loads((ROOT/'tests/fixtures/hardware/t23/replay.json').read_text())
        return copy.deepcopy(data['video_sets'][1])

    def test_windowed_inventory_only_without_a_linear_mode(self):
        # fx-vesaddx: the rule of mode_validate with validate_windowed set.
        data=self.video();c=data['controller'];linear=data['modes'][0]
        banked=copy.deepcopy(linear);banked['mode']=0x103;banked['attributes']=0x1b;banked['physical_base']=0
        banked['bpp']=8;banked['memory_model']=4;banked['width']=800;banked['height']=600;banked['banked_pitch']=800
        banked['window']={'a_attributes':7,'a_segment':0xa000,'granularity':64,'size':64}
        self.assertEqual(model.mode_eligibility(c,banked,allow_low_bpp=True),'attributes')
        self.assertIsNone(model.windowed_eligibility(c,banked))
        # Desktop window candidates are unnecessary with a linear mode;
        # the independent DOS inventory retains both firmware IDs.
        self.assertEqual(model.windowed_inventory(c,[linear,banked]),[])
        self.assertEqual([m['id'] for m in model.display_inventory(c,[linear,banked])['modes']],
                         [linear['mode'],banked['mode']])
        self.assertEqual(model.windowed_inventory(c,[banked]),[0x103])
        for key,value,reason in [('attributes',0x5b,'attributes'),('attributes',0x0b,'attributes'),
                                 ('banked_pitch',799,'scanline'),('memory_model',6,'geometry_or_memory_model')]:
            bad=copy.deepcopy(banked);bad[key]=value;self.assertEqual(model.windowed_eligibility(c,bad),reason)
        for key,value in [('a_attributes',3),('a_segment',0xb000),('granularity',0),('size',32),('size',128)]:
            bad=copy.deepcopy(banked);bad['window'][key]=value;self.assertEqual(model.windowed_eligibility(c,bad),'window')
        small=copy.deepcopy(c);small['total_memory_64k']=4;self.assertEqual(model.windowed_eligibility(small,banked),'capacity')
        source=(ROOT/'src/boot/ciukldr/video.inc').read_text()
        for text in ('.windowed:','mov byte [validate_windowed], 1','and ax, 0x51','cmp word [mode_buffer+8], 0xa000',
                     'cmp byte [desktop_linear], 0', 'mov byte [desktop_linear], 1'):
            self.assertIn(text,source)

    def test_inventory_green_mask_size(self):
        # fx-hlplay round 5: each inventory entry carries the mode's green mask
        # size (the kernel tells a 1:5:5:5 16-bit mode from a 5:6:5 one before
        # setting it): the linear masks for a VBE 3.0 LFB mode, the banked
        # ones otherwise, 0 for an indexed mode.
        data=self.video();c=copy.deepcopy(data['controller']);base=data['modes'][0]
        def mode(number,green,linear_green,bpp=16,attributes=None):
            m=copy.deepcopy(base);m.update(mode=number,width=640,height=480,bpp=bpp,banked_pitch=640*((bpp+7)//8),
                                           linear_pitch=640*((bpp+7)//8),memory_model=4 if bpp==8 else 6)
            if attributes is not None: m['attributes']=attributes
            m['masks']={'red':[5,10 if green==5 else 11],'green':[green,5],'blue':[5,0],'reserved':[1 if green==5 else 0,15]}
            m['linear_masks']={'red':[5,10],'green':[linear_green,5],'blue':[5,0],'reserved':[1,15]}
            return m
        modes=[mode(0x110,5,5),mode(0x111,6,6),mode(0x101,0,0,bpp=8)]
        c['version']=0x200
        inv=model.display_inventory(c,modes)
        self.assertEqual([(m['id'],m['green_size']) for m in inv['modes']],[(0x110,5),(0x111,6),(0x101,0)])
        c['version']=0x300
        modes[1]['linear_masks']['green']=[5,5]   # VBE 3.0 LFB layout comes from the Lin fields
        banked=mode(0x113,6,0,attributes=base['attributes']&~0x80)
        inv=model.display_inventory(c,modes+[banked])
        self.assertEqual([(m['id'],m['green_size']) for m in inv['modes']],[(0x110,5),(0x111,5),(0x101,0),(0x113,6)])
        packed=model.pack_display_inventory(inv)
        self.assertEqual(packed[212+11],5)                # 0x110 entry (after the 212-byte header), byte 11
        self.assertEqual(packed[212+12*2+11],0)           # the indexed entry
        source=(ROOT/'src/boot/ciukldr/video.inc').read_text()
        for text in ('    cmp byte [mode_buffer+27], 6\n    jne .done\n    mov bx, 33\n','    mov bx, 56\n.green:\n',
                     '    mov al, [mode_buffer+bx]\n    mov [di+11], al\n'):
            self.assertIn(text,source)

    def test_vbe_version_masks_capacity_address_and_flags(self):
        data=self.video();c=data['controller'];m=data['modes'][0]
        m['linear_pitch']=1
        self.assertIsNone(model.mode_eligibility(c,m)) # VBE2 ignores linear fields
        c['version']=0x300;self.assertEqual(model.mode_eligibility(c,m),'scanline')
        m['linear_pitch']=4096;m['linear_masks']=copy.deepcopy(m['masks'])
        self.assertIsNone(model.mode_eligibility(c,m))
        for key,value,reason in [('physical_base',0,'address'),('physical_base',0xfffff000,'address'),('attributes',0x11,'attributes'),('memory_model',4,'geometry_or_memory_model')]:
            bad=copy.deepcopy(m);bad[key]=value;self.assertEqual(model.mode_eligibility(c,bad),reason)
        bad=copy.deepcopy(m);bad['linear_masks']['green']=[8,16];self.assertEqual(model.mode_eligibility(c,bad),'masks')
        c['total_memory_64k']=1;self.assertEqual(model.mode_eligibility(c,m),'capacity')

    def test_preference_safe_and_readback_failure(self):
        d=self.video();c=d['controller'];m=d['modes'][0]
        small=copy.deepcopy(m);small.update(mode=0x112,width=640,height=480,banked_pitch=2560)
        self.assertEqual(model.select_video(c,[small,m])['mode'],m['mode'])
        self.assertEqual(model.select_video(c,[small,m],configured=small['mode'])['mode'],small['mode'])
        self.assertEqual(model.select_video(c,[small,m],safe=True)['mode'],small['mode'])
        self.assertEqual((m['width'],m['height']),(1024,768))
        self.assertEqual(model.select_video(c,[small,m],configured=m['mode'],safe=True)['mode'],small['mode'])
        m['readback_mode']=0x115;self.assertEqual(model.select_video(c,[small,m])['mode'],small['mode'])
        small['set_ok']=False;self.assertTrue(model.select_video(c,[small,m])['text'])

    def test_selector_trust_and_explicit_input_policy(self):
        for bad in ('f0:nope run=12345678','f0:boot run=1234','f0:boot  run=12345678','f0:boot run=12345678\n','f0:boot run=12345678 platform=t23','é'*65):
            with self.assertRaises(ValueError):model.selector(bad)
        override='f0:boot run=12ab34cd platform=e500'
        with self.assertRaises(ValueError):model.selector(override)
        forced = {'policy': 1, 'forced': True, 'detected': False}
        self.assertEqual(model.input_policy([],request=override,validated_fw_cfg=True),forced)
        d=json.loads((ROOT/'tests/fixtures/hardware/e500/replay.json').read_text())
        self.assertEqual(model.input_policy(d['pci'],request=override,validated_fw_cfg=True),forced)

    def test_e500_platform_match_records_detected_input_policy(self):
        d=json.loads((ROOT/'tests/fixtures/hardware/e500/replay.json').read_text())
        native = {'policy': 0, 'forced': False, 'detected': False}
        detected = {'policy': 1, 'forced': False, 'detected': True}
        self.assertEqual(model.input_policy(d['pci']),detected)
        self.assertEqual(model.input_policy(d['pci'],request='f0:boot run=12345678'),detected)
        self.assertEqual(model.input_policy(d['pci'],False),native)
        self.assertEqual(model.input_policy([]),native)
        # Every part of the exact match is required; ordinary requests do not
        # force firmware or suppress detection, and partial profiles stay native.
        for index in range(2):
            self.assertEqual(model.input_policy(d['pci'][index:index+1]),native)
            for field in d['pci'][index]:
                with self.subTest(device=index,field=field):
                    pci=copy.deepcopy(d['pci'])
                    pci[index][field]=0
                    self.assertEqual(model.input_policy(pci),native)
        for field in ('subsystem_vendor','subsystem_device'):
            pci=copy.deepcopy(d['pci'])
            del pci[1][field]
            self.assertEqual(model.input_policy(pci),native)
