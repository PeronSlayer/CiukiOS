"""fx-resizeowner: a resized system volume keeps its OWNER store and accounts.

Real FAT32 images only (mkfs.fat, mtools, fsck.fat), no QEMU and no OS image.
C: is provisioned exactly as on the canonical image's first boot: the ready
seed and UNPROVISIONED bootstrap state of scripts/build_image.py, then the
production ACCOUNT service with the production kernel OWNER (H15 harness,
tests/host/security/system_owner_test.c, `retry:allocation`). The resize is
GNU parted 3.6's resizer with the CiukiOS journal and the production record
services (tests/host/fs/fatresize_tool.c, fs/resize_records.c). After it the
H15 harness mounts the partition through the kernel's partition view and
must open the OWNER store (policy bound, every profile verified) and the
account database (`resize:reopen`).

Cases: C: extended so that its FAT grows and every cluster is renumbered (the
acc-disk-resize lock-out); C: shrunk with relocation; a power cut after each
device write of the extend (cache lost, kept, torn command), each followed
by the start-up replay; directory defragmentation with the OWNER pin; the
refusals for records that cannot follow (an unsettled OWNER store, a pending
defragmentation redo, a layout-migration journal, a pending FAT conversion,
the boot partition's start). Negative controls run the resizer without its
record services and the defragmenter without the pin, i.e. the code before
this fix, and require the old lock-out (EIO).
SPDX-License-Identifier: GPL-2.0-only
"""
import hashlib
import importlib.util
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/security/resize-owner'
FAST = os.environ.get('RESIZEOWNER_FAST') == '1'


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    sys.dont_write_bytecode = True
    spec.loader.exec_module(module)
    return module


fr = load('resize_owner_fatresize', ROOT / 'tests/host/fs/test_fatresize.py')
so = load('resize_owner_system_owner', ROOT / 'tests/host/security/test_system_owner.py')

SECTORS = 700 << 11            # 700 MiB disk
C_END = 300 << 11              # C: 300 MiB from LBA 2048 (4 KiB clusters: libparted's FAT32 floor)
C_COUNT = C_END - 2048
GROWN = (620 << 11) - 2048     # extended: the FAT grows, the data area moves
SHRUNK = (270 << 11) - 2048


def entry_of(disk, path):
    """(first, parent, index, size) of a file as fs/fat.c names it: parent is
    the directory's first cluster (0 for the root), index the short entry's
    slot. A small independent FAT32 reader of the partition at LBA 2048."""
    b = disk.read(2048)
    spc, reserved, fats = b[13], struct.unpack_from('<H', b, 14)[0], b[16]
    fat_sectors, root = struct.unpack_from('<I', b, 36)[0], struct.unpack_from('<I', b, 44)[0]
    data = reserved + fats * fat_sectors

    def chain(c):
        while c < 0x0ffffff8:
            yield c
            c = struct.unpack_from('<I', disk.read(2048 + reserved + c // 128), (c % 128) * 4)[0] & 0x0fffffff

    def entries(directory):
        raw = b''.join(disk.read(2048 + data + (c - 2) * spc, spc) for c in chain(directory or root))
        lfn = []
        for i in range(len(raw) // 32):
            e = raw[i * 32:i * 32 + 32]
            if not e[0]:
                return
            if e[0] == 0xe5:
                lfn = []
                continue
            if e[11] == 0x0f:
                lfn.insert(0, e[1:11] + e[14:26] + e[28:32])
                continue
            name = b''.join(lfn).decode('utf-16le').split('\x00')[0] if lfn else None
            lfn = []
            short = e[0:8].decode('latin1').rstrip() + ('.' + e[8:11].decode('latin1').rstrip() if e[8:11].strip() else '')
            if not e[11] & 8:
                yield (name or short, short, e, i)

    directory = 0
    found = None
    for part in path.strip('/').split('/'):
        found = next(((e, i) for name, short, e, i in entries(directory)
                      if part.lower() in (name.lower(), short.lower())), None)
        assert found, path
        parent = directory
        directory = struct.unpack_from('<H', found[0], 26)[0] | struct.unpack_from('<H', found[0], 20)[0] << 16
    e, i = found
    return dict(first=directory, parent=parent, index=i, size=struct.unpack_from('<I', e, 28)[0],
                time=struct.unpack_from('<H', e, 22)[0], date=struct.unpack_from('<H', e, 24)[0])


def dos_stamp(disk, content):
    """UNIFIED.VFY for UNIFIED.IMG as vm/dosvm_image.c stamp_encode writes it."""
    e = entry_of(disk, '/System/DOS/UNIFIED.IMG')
    record = bytearray(128)
    record[0:8] = b'CIUVFY01'
    struct.pack_into('<IIIIHH', record, 8, e['size'], e['first'], e['parent'], e['index'], e['date'], e['time'])
    record[32:96] = hashlib.sha256(content).hexdigest().encode()
    record[96:128] = hashlib.sha256(bytes(record[:96])).digest()
    return bytes(record)


def stamp_matches(disk):
    """The kernel's stamp_matches fields that name the layout, and the seal."""
    e = entry_of(disk, '/System/DOS/UNIFIED.IMG')
    record = subprocess.run(['mtype', '-i', disk.mt(2048), '::/System/DOS/UNIFIED.VFY'], env=fr.ENV,
                            capture_output=True, check=True).stdout
    size, first, parent, index = struct.unpack_from('<IIII', record, 8)
    return (hashlib.sha256(record[:96]).digest() == record[96:128] and
            (size, first, parent, index) == (e['size'], e['first'], e['parent'], e['index']))


class ResizeOwnerTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        for name in ('mkfs.fat', 'fsck.fat', 'mcopy', 'mdir', 'mtype', 'mmd', 'mdel', 'clang'):
            if not shutil.which(name):
                raise unittest.SkipTest(f'missing {name}')
        OUT.mkdir(parents=True, exist_ok=True)
        fr.build()
        cls.program = so.build_program(OUT / 'harness')
        cls.template = cls.provision()

    @classmethod
    def tearDownClass(cls):
        for path in (cls.template, fr.OUT / 'rowner.img', OUT / 'harness' / 'system_owner'):
            Path(path).unlink(missing_ok=True)

    @classmethod
    def provision(cls):
        disk = fr.Disk('rowner', SECTORS)
        disk.set_entry(0, 0, 2048, C_COUNT, active=True)
        disk.format(2048, C_COUNT, fat=32, spc=8, reserved=160, label='CIUKIOS')
        # Low clusters freed after the first boot: directory defragmentation
        # then has room before every directory created by the provisioning.
        disk.put(2048, '::/HOLE.BIN', fr.content('hole', 256 << 10))
        build = so.builder()
        seed = build.ready_seed()
        serial = struct.unpack_from('<I', disk.read(2048), 67)[0]
        identity = 2048 << 32 | serial
        state = build.bootstrap_state(1, identity, hashlib.sha256(seed).digest())
        for directory in ('/System', '/System/Security', '/WINDOWS', '/WINDOWS/Profiles', '/System/DOS',
                          '/System/DOS/SAVES', '/Games', '/Documents'):
            disk.mkdir(2048, '::' + directory)
        disk.put(2048, '::/System/Security/provision.seed', seed)
        disk.put(2048, '::/System/Security/bootstrap.state', state)
        disk.put(2048, '::/System/DOS/SAVES/G1K1LEGACY.COW', bytes((i * 13) & 255 for i in range(4096)))
        fr.fill(disk, 2048, [('/Games/DATA/', 0)] + [(f'/Games/DATA/F{i:03d}.BIN', 3000 * i + 7) for i in range(80)])
        base = fr.content('unified', 300 << 10)
        disk.put(2048, '::/System/DOS/UNIFIED.IMG', base)
        disk.put(2048, '::/System/DOS/UNIFIED.VFY', dos_stamp(disk, base))
        assert stamp_matches(disk)
        result = cls.harness(disk, C_COUNT, 'retry:allocation')
        assert 'reboot clean PASS' in result.stdout and result.returncode == 0, result.stdout + result.stderr
        disk.delete(2048, '::/HOLE.BIN')
        disk.fsck(2048, C_COUNT)
        template = OUT / 'provisioned.img'
        subprocess.run(['cp', '--sparse=always', str(disk.path), str(template)], check=True)
        return template

    @classmethod
    def harness(cls, disk, count, mode):
        env = dict(os.environ, TMPDIR=str(OUT))
        return subprocess.run([str(cls.program), f'{disk.path}@2048@{count}', mode], capture_output=True, text=True,
                              env=env, timeout=600)

    def fresh(self):
        disk = fr.Disk('rowner', 1)
        subprocess.run(['cp', '--sparse=always', str(self.template), str(disk.path)], check=True)
        disk.sectors = SECTORS
        return disk

    def reopen(self, disk, count, mode='resize:reopen'):
        result = self.harness(disk, count, mode)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'fx-resizeowner {mode[7:]}:', result.stdout)
        self.assertIn('PASS', result.stdout)
        return result.stdout

    def test_extend_keeps_owner_store(self):
        # Negative control: the resizer without its record services (the code
        # of the acc-disk-resize run) locks the installation out.
        disk = self.fresh()
        r = fr.tool(disk.path, 'run', 0, 0, 2048, C_COUNT, 2048, GROWN, 'norecords')
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertGreater(disk.bpb(2048)['total'], C_COUNT)
        out = self.reopen(disk, GROWN, 'resize:stale')
        self.assertIn('lock-out reproduced', out)
        self.assertFalse(stamp_matches(disk))
        # The fix: the same resize keeps the store and the accounts.
        disk = self.fresh()
        r = fr.tool(disk.path, 'run', 0, 0, 2048, C_COUNT, 2048, GROWN)
        self.assertEqual(r['result'], '0', r['_text'])
        self.assertEqual(disk.entry(0, 0), (2048, GROWN))
        record = next(l for l in r['_text'].splitlines() if l.startswith('klog: [resize] records '))
        fields = dict(f.split('=') for f in record.split()[3:])
        self.assertEqual((fields['dos_stamp'], fields['result']), ('1', '0'), record)
        self.assertGreaterEqual(int(fields['owner_proofs']), 3, record)
        disk.fsck(2048, GROWN)
        self.reopen(disk, GROWN)
        self.assertTrue(stamp_matches(disk))
        print(record[6:])
        print(f"PASS extend C: {C_COUNT}->{GROWN} sectors: OWNER store and accounts open "
              f"(journal {r['journal']} sectors, {r['records']} records), DOS base stamp relocated; "
              "without the record services EIO and a stale stamp")
        disk.unlink()

    def test_shrink_keeps_owner_store(self):
        disk = self.fresh()
        r = fr.tool(disk.path, 'run', 0, 0, 2048, C_COUNT, 2048, SHRUNK)
        self.assertEqual(r['result'], '0', r['_text'])
        disk.fsck(2048, SHRUNK)
        self.reopen(disk, SHRUNK)
        self.assertTrue(stamp_matches(disk))
        print(f"PASS shrink C: {C_COUNT}->{SHRUNK} sectors: OWNER store and accounts open")
        disk.unlink()

    def test_power_cut_at_every_write(self):
        disk = self.fresh()
        clean = fr.tool(disk.path, 'run', 0, 0, 2048, C_COUNT, 2048, GROWN)
        self.assertEqual(clean['result'], '0', clean['_text'])
        total = int(clean['writes'])
        cuts = range(1, total + 1) if not FAST else range(1, total + 1, 5)
        outcomes = {'old': 0, 'new': 0}
        for mode in ('drop', 'keep', 'torn'):
            for cut in cuts:
                disk = self.fresh()
                r = fr.tool(disk.path, 'run', 0, 0, 2048, C_COUNT, 2048, GROWN, f'cut={cut}', mode)
                self.assertEqual(r['power_cut'], '1', (cut, mode))
                boot = fr.tool(disk.path, 'boot')
                self.assertEqual(boot['result'], '0', (cut, mode, boot['_text']))
                entry = disk.entry(0, 0)
                self.assertIn(entry, ((2048, C_COUNT), (2048, GROWN)), (cut, mode))
                state = 'new' if entry == (2048, GROWN) else 'old'
                outcomes[state] += 1
                self.reopen(disk, entry[1])
                self.assertTrue(stamp_matches(disk), (cut, mode, state))
                if state == 'old':
                    again = fr.tool(disk.path, 'run', 0, 0, 2048, C_COUNT, 2048, GROWN)
                    self.assertEqual(again['result'], '0', (cut, mode, again['_text']))
                    self.reopen(disk, GROWN)
        self.assertTrue(outcomes['old'] and outcomes['new'], outcomes)
        disk.unlink()
        print(f'PASS power cut after each of {total} writes extending C: (cache lost/kept/torn), '
              f'replay at start-up, OWNER store and accounts open every time: {outcomes}')

    def test_directory_defragmentation_keeps_owner_store(self):
        disk = self.fresh()
        out = self.reopen(disk, C_COUNT, 'resize:defrag-unpinned')
        self.assertIn('lock-out reproduced', out)
        disk = self.fresh()
        out = self.reopen(disk, C_COUNT, 'resize:defrag')
        moved = int(out.split('moved=')[1].split()[0])
        self.assertGreater(moved, 0, out)
        disk.fsck(2048, C_COUNT)
        print(f'PASS directory defragmentation moved {moved} chains, OWNER-bound directories pinned; unpinned EIO')
        disk.unlink()

    def refused(self, disk, args, text):
        before = disk.digest()
        r = fr.tool(disk.path, 'run', *args)
        self.assertNotEqual(r['result'], '0', r['_text'])
        self.assertIn(text, r['reason'])
        self.assertEqual(disk.digest(), before, args)
        return r

    def test_records_that_cannot_follow_refuse(self):
        grow = (0, 0, 2048, C_COUNT, 2048, GROWN)
        # The boot partition's start (the installation's volume identity).
        disk = self.fresh()
        self.refused(disk, (0, 0, 2048, C_COUNT, 4096, C_COUNT - 2048), 'start of the boot partition')
        # A pending defragmentation redo (CIUKIDF.LOG header written).
        disk.put(2048, '::/CIUKIDF.LOG', b'CFDLOG1\0' + bytes(2552))
        self.refused(disk, grow, 'defragmentation')
        disk.put(2048, '::/CIUKIDF.LOG', bytes(2560))   # the empty state does not refuse
        # A layout-migration journal.
        disk = self.fresh()
        disk.mkdir(2048, '::/System/Update')
        disk.mkdir(2048, '::/System/Update/NLAY')
        self.refused(disk, grow, 'layout')
        # A scheduled FAT conversion marker in the boot sector.
        disk = self.fresh()
        boot = bytearray(disk.read(2048)); boot[128:136] = b'CIUKINXT'; disk.write(2048, bytes(boot))
        self.refused(disk, grow, 'conversion')
        # An OWNER store that is not settled (a candidate checkpoint).
        disk = self.fresh()
        mt = disk.mt(2048)
        markers = {}
        for slot in (0, 1):
            m = subprocess.run(['mtype', '-i', mt, f'::/System/Security/Owner/commit.{slot}'], env=fr.ENV,
                               capture_output=True, check=True).stdout
            markers[slot] = m
        slot = max((0, 1), key=lambda s: struct.unpack_from('<Q', markers[s])[0])
        store = bytearray(subprocess.run(['mtype', '-i', mt, f'::/System/Security/Owner/store.{slot}'], env=fr.ENV,
                                         capture_output=True, check=True).stdout)
        struct.pack_into('<I', store, 120, 1)
        store[128:160] = bytes(32)
        store[128:160] = hashlib.sha256(store).digest()
        marker = bytearray(markers[slot]); marker[16:48] = hashlib.sha256(store).digest()
        disk.put(2048, f'::/System/Security/Owner/store.{slot}', bytes(store))
        disk.put(2048, f'::/System/Security/Owner/commit.{slot}', bytes(marker))
        self.refused(disk, grow, 'account changes')
        disk.unlink()
        print('PASS refusals with the disk unchanged: boot partition start, defragmentation redo, layout journal, '
              'FAT conversion, unsettled OWNER store')


if __name__ == '__main__':
    unittest.main(argv=[sys.argv[0], *sys.argv[1:]])
