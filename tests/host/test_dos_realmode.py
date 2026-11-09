"""Physical DOS boot: execute assembled loader selection; no QEMU/images."""
import importlib.util
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

from loader_parser_machine import LoaderParserMachine, SYMBOLS

ROOT = Path(__file__).resolve().parents[2]
DOS_SYMBOLS = SYMBOLS + ('dosboot_select', 'dosboot_selected', 'fat_type', 'cv_active',
                       'cluster_read', 'cluster', 'cluster_sectors', 'data_lba',
                       'disk_read', 'disk_op', 'disk_status', 'fat_lba', 'sector')


class DOSBootMachine(LoaderParserMachine):
    def select(self, record=b'CDOSB0011DOSBOOT'+bytes(496), *, size=512, attr=0,
               missing=False, fat=32, converted=0, write_error=False, torn=False, clean=0x0fffffff):
        self.reset()
        self.var('fat_type', fat, 8)
        self.var('cv_active', converted, 8)
        self.var('cluster_sectors', 8, 8)
        self.var('data_lba', 100, 32)
        self.var('fat_lba', 99, 32)
        self.disk = record
        self.writes = 0

        def find():
            self.carry = missing
            self.write('eax', 5, 32)
            self.var('found_attr', attr, 8)
            self.var('found_size', size, 32)

        def cluster():
            at = 0x20000+self.symbols['cluster']
            self.mem[at:at+512] = self.disk

        def disk():
            self.assert_lba = self.read('eax')
            if self.assert_lba == 99:
                assert not self.var('disk_op', bits=8)
                at=0x20000+self.symbols['sector']
                struct.pack_into('<I', self.mem, at+4, clean)
                return
            assert self.assert_lba == 124
            assert self.read('bx') == self.symbols['cluster']
            if self.var('disk_op', bits=8):
                self.writes += 1
                self.var('disk_status', int(write_error), 8)
                if not write_error and not torn:
                    at = 0x20000+self.symbols['cluster']
                    self.disk = bytes(self.mem[at:at+512])
            else:
                cluster()

        self.hooks = {self.symbols['directory_find']: find,
                      self.symbols['cluster_read']: cluster,
                      self.symbols['disk_read']: disk}
        assert self.run('dosboot_select')
        return self.var('dosboot_selected', bits=8)


class DOSRealModeTests(unittest.TestCase):
    def test_loader_consumes_exactly_one_boot_and_refuses_failed_consume(self):
        out = ROOT/'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='dosboot-', dir=out) as tmp:
            folder = Path(tmp)
            asm, binary = folder/'loader.asm', folder/'loader.bin'
            asm.write_text('%include "src/boot/ciukldr.asm"\nsection .symbols align=1\ndw '
                           + ','.join(DOS_SYMBOLS)+'\n')
            subprocess.run(['nasm', '-f', 'bin', str(asm), '-o', str(binary)], cwd=ROOT, check=True)
            self.assertEqual(binary.stat().st_size-2*len(DOS_SYMBOLS), 24576)
            m = DOSBootMachine(binary, DOS_SYMBOLS)
            self.assertEqual(m.select(), 1)
            self.assertEqual(m.writes, 1)
            consumed = m.disk
            self.assertEqual(consumed[:16], b'CDOSB0010DOSBOOT')
            self.assertEqual(m.select(consumed), 0)
            self.assertEqual(m.writes, 0)
            for kwargs in ({'missing': True}, {'size': 511}, {'size': 513}, {'attr': 16},
                           {'attr': 8}, {'fat': 16}, {'converted': 1},
                           {'record': b'INVALID!1DOSBOOT'+bytes(496)},
                           {'write_error': True}, {'torn': True}, {'clean': 0x07ffffff}, {'clean': 0x0bffffff}):
                with self.subTest(kwargs=kwargs):
                    self.assertEqual(m.select(**kwargs), 0)

    def test_assembled_real_mode_entry_and_segment_crossing(self):
        out=ROOT/'build/host';out.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='dos-relocate-',dir=out) as tmp:
            folder=Path(tmp);asm=folder/'loader.asm';binary=folder/'loader.bin';test=folder/'test'
            asm.write_text('%include "src/boot/ciukldr.asm"\nsection .symbols align=1\ndw '+
                           'dosboot_enter,directory_find,file_open,file_getc,found_attr,found_size,file_size,boot_info,fatal\n')
            subprocess.run(['nasm','-f','bin',str(asm),'-o',str(binary)],cwd=ROOT,check=True)
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                            '-I',str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/dos/realmode_loader_test.c'),
                            '-lx86emu','-o',str(test)],check=True)
            subprocess.run([test,binary],check=True)

    def test_actual_startup_files_and_assembled_shell_return(self):
        out = ROOT/'build/host'
        out.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='dos-real-', dir=out) as tmp:
            folder = Path(tmp)
            (folder/'system/dos').mkdir(parents=True)
            (folder/'prefs').mkdir()
            for name in ('KERNEL.SYS', 'COMMAND.COM', 'REALDOS.COM', 'WIN.COM'):
                (folder/'system/dos'/name).write_bytes(b'fixture')
            binary = folder/'real-test'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-O1', '-g',
                            '-Wall', '-Wextra', '-Werror', '-include', str(ROOT/'tests/host/desktop/replay_base.h'), '-fsanitize=address,undefined',
                            '-fno-sanitize-recover=all', '-I', str(ROOT/'src/kernel/include'),
                            '-DDOSBOX_REAL_ROOT="'+str(folder)+'"',
                            '-DDOSBOX_SETTINGS_DIR="'+str(folder/'prefs')+'"',
                            str(ROOT/'tests/host/dos/realmode_test.c'), '-lx86emu', '-o', str(binary)], check=True)
            shell, win = folder/'REALDOS.COM', folder/'WIN.COM'
            subprocess.run(['nasm', '-f', 'bin', str(ROOT/'src/com/realmode.asm'), '-o', str(shell)], check=True)
            subprocess.run(['nasm', '-f', 'bin', '-dCIUKI_DOS_RETURN_ONLY=1',
                            str(ROOT/'src/com/realmode.asm'), '-o', str(win)], check=True)
            subprocess.run([binary, shell, win], check=True)

    def test_actual_fork_discriminator_rejects_an_ordinary_bh_value(self):
        import sys
        sys.path.insert(0,str(ROOT/'scripts'))
        import unified_fork
        source=unified_fork.fork_sources()['kernel/kernel.asm'].decode('latin1')
        code=source.split('ciuki_physical_boot:',1)[1].split('ciuki_physical_boot_end:',1)[0]
        with tempfile.TemporaryDirectory(prefix='dos-discriminator-',dir=ROOT/'build/host') as tmp:
            folder=Path(tmp);asm=folder/'mode.asm';binary=folder/'mode.com';test=folder/'test'
            asm.write_text('bits 16\norg 0x100\n%define _CiukiRealMode mode\nstart:\n'+code+
                           '\nmov dx,0xe9\nmov al,[mode]\nout dx,al\nhlt\nmode db 0xff\n')
            subprocess.run(['nasm','-f','bin',str(asm),'-o',str(binary)],check=True)
            subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
                            '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                            str(ROOT/'tests/host/dos/realmode_flag_test.c'),'-lx86emu','-o',str(test)],check=True)
            subprocess.run([test,binary],check=True)

    def test_payload_adapter_reuses_unified_bytes(self):
        spec = importlib.util.spec_from_file_location('dos_real_builder', ROOT/'scripts/build_image.py')
        builder = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(builder)

        class Reader:
            @staticmethod
            def reference_offset(data):
                assert data == b'nested-fixture'
                return 123

            @staticmethod
            def read_file(stream, path, offset):
                assert stream.read() == b'nested-fixture' and offset == 123
                return ('exact unified '+path).encode()

        with tempfile.TemporaryDirectory(dir=ROOT/'build/host') as tmp:
            folder = Path(tmp)
            nested = folder/'fixture'
            nested.write_bytes(b'nested-fixture')
            sources = builder.dos_realmode_payloads(nested, folder, Reader)
            self.assertEqual(len(sources), 5)
            for name in ('KERNEL.SYS', 'COMMAND.COM', 'IT/COMMAND.COM'):   # fx-l10n: CiukiDOS mode's Italian FreeCOM
                self.assertEqual(sources['/system/dos/'+name].read_bytes(), ('exact unified /'+name).encode())


if __name__ == '__main__':
    unittest.main()
