"""Transport/service tests, separate from actual compiled PE flow evidence."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import ctypes as C
import errno
import os
import socket
import struct
import subprocess
import tempfile
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import Mock, patch

from . import host_services as h
OUT = h.ROOT / 'build/host/win32/installers/services'


def wire(op, fields, strings=(), buffer=b''):
    sizes = {h.FILE: 18, h.PROCESS: 18, h.OBJECT: 18, h.WAIT: 14, h.SYSTEM: 12}
    values = [0] * sizes[op]
    values[:4] = [1, len(values) * 4, op, 0]
    for index, value in fields.items(): values[index] = value
    tail = bytearray()
    for index, text in strings:
        values[index] = len(values) * 4 + len(tail)
        tail += text.encode() + b'\0'
    if buffer:
        values[8 if op == h.FILE else 4] = len(values) * 4 + len(tail)
        tail += buffer
    return struct.pack('<' + 'I' * len(values), *values) + tail


def call(session, op, fields, strings=(), buffer=b''):
    status, raw = session.dispatch(1, wire(op, fields, strings, buffer), h.LIMIT)
    if status: raise RuntimeError(status)
    return struct.unpack_from('<' + 'I' * ({h.FILE: 18, h.PROCESS: 18, h.OBJECT: 18,
        h.WAIT: 14, h.SYSTEM: 12}[op]), raw), raw


class HostServiceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.library, cls.flags, cls.sources = h.build_bridge(OUT)
        cls.child = OUT / 'native-transport-child'
        subprocess.run([*cls.flags, '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        h.HERE / 'service_child.c', '-o', cls.child], check=True)

    def setUp(self):
        self.directory = tempfile.TemporaryDirectory(dir=OUT)
        self.service = h.Services(self.directory.name, self.library, self.child)
        self.session = self.service.session()

    def tearDown(self):
        self.service.close()
        self.directory.cleanup()

    def test_files_errors_case_spaces_bounds_and_find(self):
        s = self.session
        created, _ = call(s, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 1},
                          [(6, 'C:\\WINDOWS\\TEMP\\Long name.txt')])
        self.assertEqual(created[17], 0)
        handle = created[16]
        wrote, _ = call(s, h.FILE, {4: 3, 5: handle, 9: 7}, buffer=b'Ciuki\r\n')
        self.assertEqual(wrote[16:18], (7, 0))
        seek, _ = call(s, h.FILE, {4: 4, 5: handle})
        self.assertEqual(seek[14:18], (0, 0, 0, 0))
        read, raw = call(s, h.FILE, {4: 2, 5: handle, 9: 16}, buffer=bytes(16))
        self.assertEqual(read[16:18], (7, 0))
        self.assertEqual(raw[read[8]:read[8] + 7], b'Ciuki\r\n')
        # ReadFile(h, p, 0, &n): success with 0 bytes and no copied buffer
        # (NSIS 2.51 MoveFileOnReboot reads a freshly created empty file).
        empty, _ = call(s, h.FILE, {4: 2, 5: handle, 9: 0})
        self.assertEqual(empty[16:18], (0, 0))
        duplicate, _ = call(s, h.FILE, {4: 1, 10: 0x40000000, 11: 7, 12: 1},
                            [(6, 'c:\\windows\\temp\\LONG NAME.TXT')])
        self.assertEqual(duplicate[17], 80)
        # fx-wormsauto: a subdirectory lists "." and ".." first, as FAT does.
        first, raw = call(s, h.FILE, {4: 17, 9: 832}, [(6, 'C:\\WINDOWS\\TEMP\\*.*')], bytes(832))
        self.assertEqual(first[17], 0)
        self.assertEqual(raw[first[8] + 24:first[8] + 26], b'.\0')
        names = []
        while True:
            entry, raw = call(s, h.FILE, {4: 18, 5: first[16], 9: 832}, buffer=bytes(832))
            if entry[17]:
                self.assertEqual(entry[17], 18)
                break
            names.append(raw[entry[8] + 24:].split(b'\0')[0])
        self.assertEqual(names, [b'..', b'Long name.txt'])
        empty_dir = s.path('C:\\WINDOWS\\SYSTEM32', True)
        empty_dir.mkdir(parents=True, exist_ok=True)
        dots, raw = call(s, h.FILE, {4: 17, 9: 832}, [(6, 'C:\\WINDOWS\\SYSTEM32\\*.*')], bytes(832))
        self.assertEqual(dots[17], 0)  # an empty subdirectory still has "."
        root, raw = call(s, h.FILE, {4: 17, 9: 832}, [(6, 'C:\\*.*')], bytes(832))
        self.assertNotEqual(raw[root[8] + 24:root[8] + 26], b'.\0')  # a drive root has none
        self.service.disk_full = True
        self.assertEqual(call(s, h.FILE, {4: 3, 5: handle, 9: 1}, buffer=b'x')[0][17], 112)
        ro, _ = call(s, h.FILE, {4: 1, 10: 0x40000000, 12: 2}, [(6, 'D:\\ro.txt')])
        self.assertEqual(ro[17], 5)
        bad, _ = call(s, h.FILE, {4: 2, 5: handle, 8: 9000, 9: 10})
        self.assertEqual(bad[17], 87)
        self.assertEqual(call(s, h.OBJECT, {4: 3, 6: handle})[0][15], 0)
        self.assertEqual(call(s, h.OBJECT, {4: 3, 6: handle})[0][15], 6)

    def test_cd_write_errors_and_read_open_always(self):
        disc = self.service.root / 'D'
        (disc / 'existing.txt').write_bytes(b'Ciuki')
        s = self.session
        for disposition in range(1, 6):
            for name in ('existing.txt', 'new.txt'):
                with self.subTest(disposition=disposition, name=name):
                    opened, _ = call(s, h.FILE, {4: 1, 10: 0x40000000, 11: 7, 12: disposition},
                                     [(6, 'D:\\' + name)])
                    self.assertEqual(opened[17], 5)
        for access, flags in ((0x10000, 0), (0x80000000, 0x04000000)):
            self.assertEqual(call(s, h.FILE, {4: 1, 10: access, 11: 7, 12: 3, 13: flags},
                                  [(6, 'D:\\existing.txt')])[0][17], 5)
        opened, _ = call(s, h.FILE, {4: 1, 10: 0x80000000, 11: 7, 12: 4}, [(6, 'D:\\existing.txt')])
        self.assertEqual(opened[17], 183)
        handle = opened[16]
        read, raw = call(s, h.FILE, {4: 2, 5: handle, 9: 5}, buffer=bytes(5))
        self.assertEqual(read[17], 0)
        self.assertEqual(raw[read[8]:read[8]+5], b'Ciuki')
        for action in (3, 5, 9):
            self.assertEqual(call(s, h.FILE, {4: action, 5: handle, 9: 40}, buffer=bytes(40))[0][17], 5)
        for action in (8, 10, 12, 13):
            self.assertEqual(call(s, h.FILE, {4: action}, [(6, 'D:\\existing.txt')])[0][17], 5)
        for source, target in (('D:\\existing.txt', 'D:\\renamed.txt'),
                               ('C:\\WINDOWS\\TEMP\\file', 'D:\\new.txt')):
            self.assertEqual(call(s, h.FILE, {4: 11}, [(6, source), (7, target)])[0][17], 5)
        self.assertEqual((disc / 'existing.txt').read_bytes(), b'Ciuki')
        self.assertEqual(sorted(p.name for p in disc.iterdir()), ['existing.txt'])
        # Generic host media write protection remains distinct from CD admission.
        self.assertEqual(h.winerror(OSError(errno.EROFS, 'write-protected FAT')), 19)

    def test_fixture_root_isolation_and_share_delete(self):
        s = self.session
        self.assertEqual(s.path('C:\\..\\..\\inside').parent, self.service.root / 'C')
        (self.service.root / 'C/escape').symlink_to(self.service.root.parent, target_is_directory=True)
        with self.assertRaises(PermissionError): s.path('C:\\escape\\outside')
        with self.assertRaises(PermissionError): s.path('\\\\host\\outside')
        with self.assertRaises(PermissionError): s.path('C:\\System\\Win32\\evil.dll', True)
        a, _ = call(s, h.FILE, {4: 1, 10: 0x40000000, 11: 0, 12: 2}, [(6, 'C:\\WINDOWS\\TEMP\\locked')])
        self.assertEqual(call(s, h.FILE, {4: 10}, [(6, 'C:\\WINDOWS\\TEMP\\locked')])[0][17], 32)
        call(s, h.OBJECT, {4: 3, 6: a[16]})
        self.assertEqual(call(s, h.FILE, {4: 10}, [(6, 'C:\\WINDOWS\\TEMP\\locked')])[0][17], 0)

    def test_create_directory_error_codes_follow_the_kernel(self):
        """fx-inst-engines: W32_F_MKDIR on a missing parent is ERROR_PATH_NOT_FOUND (3, files.c), an existing
        name ERROR_ALREADY_EXISTS (183). The host answered 2, and the RollerCoaster Tycoon demo setup,
        which creates the parent on 3 and retries, ended with "a file or files could not be copied"."""
        s = self.session
        self.assertEqual(call(s, h.FILE, {4: 12}, [(6, 'C:\\WINDOWS\\TEMP\\Parent\\Child')])[0][17], 3)
        self.assertEqual(call(s, h.FILE, {4: 12}, [(6, 'C:\\WINDOWS\\TEMP\\Parent')])[0][17], 0)
        self.assertEqual(call(s, h.FILE, {4: 12}, [(6, 'C:\\WINDOWS\\TEMP\\Parent\\Child')])[0][17], 0)
        self.assertEqual(call(s, h.FILE, {4: 12}, [(6, 'C:\\WINDOWS\\TEMP\\Parent\\Child')])[0][17], 183)

    def test_directory_opens_follow_the_kernel(self):
        """fx-inst-engines: CreateFile of a directory is ERROR_ACCESS_DENIED (5) unless it passes
        FILE_FLAG_BACKUP_SEMANTICS with OPEN_EXISTING and no write access (files.c W32_F_OPEN). The host opened
        the CD root for every caller and the Blizzard setup (Diablo shareware) then failed its ReadFile with 31."""
        s = self.session
        folder = [(6, 'C:\\WINDOWS\\TEMP')]
        self.assertEqual(call(s, h.FILE, {4: 1, 10: 0x80000000, 11: 3, 12: 3}, folder)[0][17], 5)
        self.assertEqual(call(s, h.FILE, {4: 1, 10: 0x80000000, 11: 3, 12: 4}, folder)[0][17], 5)
        self.assertEqual(call(s, h.FILE, {4: 1, 10: 0xc0000000, 11: 3, 12: 3, 13: 0x02000000}, folder)[0][17], 5)
        self.assertEqual(call(s, h.FILE, {4: 1, 10: 0x80000000, 11: 3, 12: 3, 13: 0x02000000}, folder)[0][17], 0)

    def test_protected_roots_renames_and_handle_metadata(self):
        s = self.session
        for path in ('C:\\System', 'C:\\System\\Win32', 'C:\\', 'D:\\'):
            with self.subTest(path=path):
                self.assertEqual(call(s, h.FILE, {4: 11}, [(6, path), (7, 'C:\\WINDOWS\\TEMP\\moved')])[0][17], 5)
                self.assertEqual(call(s, h.FILE, {4: 13}, [(6, path)])[0][17], 5)
        protected = s.path('C:\\System\\locked')
        protected.write_bytes(b'unchanged')
        opened, _ = call(s, h.FILE, {4: 1, 10: 0x80000000, 11: 7, 12: 3}, [(6, 'C:\\System\\locked')])
        self.assertEqual(opened[17], 0)
        for action in (8, 9):
            reply, _ = call(s, h.FILE, {4: action, 5: opened[16], 9: 832, 13: 7}, buffer=bytes(832))
            self.assertEqual(reply[17], 5)
        # Open an ordinary object, then move it into the protected store as
        # privileged fixture setup. The saved handle name must confer no right.
        ordinary, _ = call(s, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 2}, [(6, 'C:\\WINDOWS\\TEMP\\ordinary')])
        s.path('C:\\WINDOWS\\TEMP\\ordinary').rename(s.path('C:\\System\\relocated'))
        self.assertEqual(call(s, h.FILE, {4: 3, 5: ordinary[16], 9: 1}, buffer=b'x')[0][17], 5)
        self.assertEqual(call(s, h.FILE, {4: 8, 5: ordinary[16], 13: 1})[0][17], 5)
        s.path('C:\\System\\relocated').unlink()
        # Authority still comes from the relocated object after unlink;
        # stripping the Linux diagnostic suffix must not restore write access.
        for action in (8, 9):
            self.assertEqual(call(s, h.FILE, {4: action, 5: ordinary[16], 13: 7, 9: 832}, buffer=bytes(832))[0][17], 5)
        attempted, _ = call(s, h.FILE, {4: 1, 10: 0x40000000, 12: 2}, [(6, 'C:\\WINDOWS\\TEMP\\moved\\locked')])
        self.assertEqual(attempted[17], 2)
        self.assertEqual(protected.read_bytes(), b'unchanged')

    def test_metadata_uses_open_descriptor_after_share_delete_unlink(self):
        s = self.session
        name = 'C:\\WINDOWS\\TEMP\\metadata'
        opened, _ = call(s, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 1}, [(6, name)])
        handle = opened[16]
        self.assertEqual(opened[17], 0)
        self.assertEqual(call(s, h.FILE, {4: 3, 5: handle, 9: 5}, buffer=b'Ciuki')[0][17], 0)
        timestamps = bytearray(832)
        dates = (33, 0, 34, 35, 1)
        struct.pack_into('<5H', timestamps, 12, *dates)
        self.assertEqual(call(s, h.FILE, {4: 9, 5: handle, 13: 7, 9: 832}, buffer=timestamps)[0][17], 0)
        self.assertEqual(call(s, h.FILE, {4: 10}, [(6, name)])[0][17], 0)
        self.assertFalse(s.path(name).exists())
        for replacement in (False, True):
            with self.subTest(replacement=replacement):
                if replacement:
                    s.path(name).write_bytes(b'new object at the same name')
                info, raw = call(s, h.FILE, {4: 7, 5: handle, 9: 832}, buffer=bytes(832))
                self.assertEqual(info[17], 0)
                self.assertEqual(struct.unpack_from('<II', raw, info[8] + 4), (5, 0))
                self.assertEqual(struct.unpack_from('<5H', raw, info[8] + 12), dates)
                # Attribute changes affect the descriptor, even if the old
                # pathname is absent or now names an unrelated replacement.
                self.assertEqual(call(s, h.FILE, {4: 8, 5: handle, 13: 1})[0][17], 0)
                self.assertFalse(os.fstat(s.handles[handle].value).st_mode & 0o222)
                if replacement:
                    self.assertTrue(s.path(name).stat().st_mode & 0o222)
                    self.assertEqual(s.path(name).read_bytes(), b'new object at the same name')
                self.assertEqual(call(s, h.FILE, {4: 8, 5: handle, 13: 128})[0][17], 0)
        dates = (36, 1, 37, 38, 2)
        struct.pack_into('<5H', timestamps, 12, *dates)
        self.assertEqual(call(s, h.FILE, {4: 9, 5: handle, 13: 7, 9: 832}, buffer=timestamps)[0][17], 0)
        info, raw = call(s, h.FILE, {4: 7, 5: handle, 9: 832}, buffer=bytes(832))
        self.assertEqual(info[17], 0)
        self.assertEqual(struct.unpack_from('<5H', raw, info[8] + 12), dates)
        self.assertEqual(call(s, h.OBJECT, {4: 3, 6: handle})[0][15], 0)

    def test_metadata_keeps_literal_deleted_suffix_on_linked_names(self):
        s = self.session
        opened, _ = call(s, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 1},
                         [(6, 'C:\\WINDOWS\\TEMP\\literal (deleted)')])
        self.assertEqual(opened[17], 0)
        self.assertEqual(call(s, h.FILE, {4: 8, 5: opened[16], 13: 1})[0][17], 0)
        self.assertFalse(s.path('C:\\WINDOWS\\TEMP\\literal (deleted)').stat().st_mode & 0o222)

    def test_delete_on_close_removes_the_file_with_its_last_handle(self):
        # fx-instcensus: as the kernel (files.c delete_on_close); NSIS 2.x
        # opens its unpacked data block this way.
        reply, _ = call(self.session, h.FILE, {4: 1, 10: 0xc0000000, 12: 2, 13: 0x04000000},
                        [(6, 'C:\\WINDOWS\\TEMP\\delete-on-close')])
        self.assertEqual(reply[17], 0)
        path = self.session.path('C:\\WINDOWS\\TEMP\\delete-on-close')
        self.assertTrue(path.exists())
        self.assertEqual(call(self.session, h.OBJECT, {4: 3, 6: reply[16]})[0][15], 0)
        self.assertFalse(path.exists())
        self.assertFalse(self.session.handles)

    def test_named_semaphore_counts_like_the_kernel(self):
        # fx-wormsauto: the Visual Basic 5 runtime creates its App.PrevInstance
        # semaphore at start-up and quits ("Unexpected error; quitting") without it.
        s = self.session
        created, _ = call(s, h.OBJECT, {4: 1, 5: 5, 12: 0, 13: 0x7fffffff}, [(11, 'D:?SETUP.NOW.EXE')])
        self.assertEqual(created[15], 0)
        again, _ = call(s, h.OBJECT, {4: 1, 5: 5, 12: 0, 13: 0x7fffffff}, [(11, 'd:?setup.now.exe')])
        self.assertEqual(again[15], 183)  # ERROR_ALREADY_EXISTS: the previous instance
        self.assertEqual(call(s, h.OBJECT, {4: 1, 5: 5, 12: 3, 13: 2})[0][15], 87)
        released, _ = call(s, h.OBJECT, {4: 8, 6: created[14], 12: 2})
        self.assertEqual((released[15], released[14]), (0, 0))
        self.assertEqual(call(s, h.OBJECT, {4: 8, 6: created[14], 12: 0x7fffffff})[0][15], 298)
        for handle in (created[14], again[14]):
            self.assertEqual(call(s, h.OBJECT, {4: 3, 6: handle})[0][15], 0)

    def test_byte_range_locks_of_a_description(self):
        # fx-inst-msi: W32_F_LOCK/W32_F_UNLOCK (20/21) as the kernel keeps them.
        name = [(6, 'C:\\WINDOWS\\TEMP\\locked')]
        first, _ = call(self.session, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 2}, name)
        second, _ = call(self.session, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 3}, name)
        self.assertEqual((first[17], second[17]), (0, 0))
        lock = lambda handle, action, flags, start, length: call(
            self.session, h.FILE, {4: action, 5: handle, 9: length, 13: flags, 14: start})[0][17]
        self.assertEqual(lock(first[16], 20, 3, 100, 10), 0)      # exclusive
        self.assertEqual(lock(second[16], 20, 1, 105, 1), 33)     # shared over it: ERROR_LOCK_VIOLATION
        self.assertEqual(lock(second[16], 20, 1, 110, 5), 0)      # adjacent: allowed
        self.assertEqual(lock(second[16], 21, 0, 110, 4), 158)    # not the locked range: ERROR_NOT_LOCKED
        self.assertEqual(lock(first[16], 21, 0, 100, 10), 0)
        self.assertEqual(lock(second[16], 20, 1, 105, 1), 0)
        self.session.close_handle(second[16])                     # closing releases its locks
        self.assertEqual(lock(first[16], 20, 3, 100, 20), 0)
        self.session.close_handle(first[16])

    def test_teardown_continues_after_child_and_tree_cleanup_errors(self):
        child_path = self.session.path('C:/WINDOWS/TEMP/child.exe')
        child_path.write_bytes(b'native transport child')
        child = self.service.start('C:/WINDOWS/TEMP/child.exe', '"C:/WINDOWS/TEMP/child.exe"')
        broken = SimpleNamespace(process=Mock(poll=lambda: 0),
                                 finish=Mock(side_effect=[RuntimeError('first child cleanup'), (0, '')]))
        self.service.children.insert(0, broken)
        first, second = (self.session.path('C:/WINDOWS/TEMP/' + name) for name in ('first', 'second'))
        for path in (first, second): path.mkdir(); (path / 'partial').write_bytes(b'partial')
        remove = h.shutil.rmtree
        def cleanup(path):
            if path == first: raise OSError('first tree cleanup')
            return remove(path)
        with patch.object(h.shutil, 'rmtree', side_effect=cleanup) as attempted:
            with self.assertRaisesRegex(RuntimeError, 'first child cleanup.*first tree cleanup'):
                self.service.close()
        self.assertIsNotNone(child.process.poll())
        self.assertFalse(child.worker.is_alive())
        self.assertFalse(second.exists())
        self.assertEqual({call.args[0] for call in attempted.call_args_list}, {first, second})
        self.assertIsNone(self.service.registry.ctx)

    def test_actual_child_wait_query_close_and_transport(self):
        # Native protocol unit fixture: genuine process exit 23, not PE evidence.
        (self.service.root / 'C/WINDOWS/TEMP/child.exe').write_bytes(b'authored transport unit marker')
        # DEBUG_PROCESS (1) stays refused; CREATE_SUSPENDED (4) and the priority classes are accepted since
        # fx-inst-engines (Jazz Jackrabbit 2's uninstaller passes 0x44).
        refused, _ = call(self.session, h.PROCESS, {10: 1}, [(4, 'C:\\WINDOWS\\TEMP\\child.exe'),
            (5, '"C:\\WINDOWS\\TEMP\\child.exe"'), (6, 'C:\\WINDOWS\\TEMP')])
        self.assertEqual(refused[15], 87)
        self.assertFalse(self.service.children)
        # Exact flags used by Wine advpack's launch_exe, with real side effects.
        a, _ = call(self.session, h.PROCESS, {10: 0x04000200}, [(4, 'C:\\WINDOWS\\TEMP\\child.exe'),
            (5, '"C:\\WINDOWS\\TEMP\\child.exe"'), (6, 'C:\\WINDOWS\\TEMP')])
        self.assertEqual(a[15], 0)
        self.assertEqual(os.getpgid(a[13]), a[13])
        process, thread = a[11:13]
        self.assertNotEqual(process, thread)
        query, _ = call(self.session, h.OBJECT, {4: 9, 6: process})
        self.assertEqual(query[5], 1)
        self.assertEqual(query[14], 259)
        poll, _ = call(self.session, h.WAIT, {5: 1, 8: 0}, buffer=struct.pack('<I', process))
        self.assertEqual(poll[11], 258)
        (self.service.root / 'C/WINDOWS/TEMP/transport-child.release').write_bytes(b'continue')
        waited, _ = call(self.session, h.WAIT, {5: 1, 8: 30000}, buffer=struct.pack('<I', process))
        self.assertEqual(waited[11:13], (0, 0))
        self.assertEqual(call(self.session, h.OBJECT, {4: 9, 6: process})[0][14], 23)
        self.assertEqual((self.service.root / 'C/WINDOWS/TEMP/transport-child.done').read_bytes(), b'child\n')
        self.assertEqual(call(self.session, h.OBJECT, {4: 9, 6: thread})[0][5], 2)
        for handle in (process, thread): self.assertEqual(call(self.session, h.OBJECT, {4: 3, 6: handle})[0][15], 0)
        self.assertEqual(self.service.children[-1].finish(10)[0], 23)

    def test_explicit_image_without_extension_gets_exe(self):
        """fx-inst-engines: an explicit image path whose last component has no extension is looked up with .exe
        appended (kernel process.c executable()), so KERNEL32's split search of an unquoted command line
        ("C:\\WINDOWS\\TEMP\\child /x" -> C:\\WINDOWS\\TEMP\\child.exe) starts the program. The host used the name as
        given and answered ERROR_FILE_NOT_FOUND; a name with an extension stays as given."""
        root = self.service.root / 'C/WINDOWS/TEMP'
        (root / 'child.exe').write_bytes(b'authored transport unit marker')
        self.assertEqual(self.session.search('C:\\WINDOWS\\TEMP\\child'), 'C:\\WINDOWS\\TEMP\\child.exe')
        self.assertEqual(self.session.search('C:\\Dir.v2\\tool'), 'C:\\Dir.v2\\tool.exe')
        self.assertEqual(self.session.search('C:\\WINDOWS\\TEMP\\child.com'), 'C:\\WINDOWS\\TEMP\\child.com')
        a, _ = call(self.session, h.PROCESS, {9: 0, 10: 0}, [(4, 'C:\\WINDOWS\\TEMP\\child'),
                                                         (5, 'C:\\WINDOWS\\TEMP\\child /x'), (6, 'C:\\WINDOWS\\TEMP')])
        self.assertEqual(a[15], 0)
        self.assertTrue(self.service.children)
        (root / 'transport-child.release').write_bytes(b'continue')
        self.assertEqual(self.service.children[-1].finish(10)[0], 23)

    def test_native_program_launch_gets_a_stand_in(self):
        """fx-inst-engines: ShellExecute of a readme runs the txtfile association ("/Programs/ciuknote" "%1",
        apps/w32srv/defaults.c), a native program the image ships (scripts/build_image.py). H1 has no native
        programs: the host answered ERROR_FILE_NOT_FOUND and Setup Factory 5 looped on "Setup can not execute the
        following program" (Retry). The launch now gets a stand-in that has exited with 0; other names stay 2."""
        self.assertEqual(self.session.search('/Programs/ciuknote'), '/Programs/ciuknote')
        line = '"/Programs/ciuknote" "C:\\Program Files\\X\\readme.txt"'
        a, _ = call(self.session, h.PROCESS, {9: 0, 10: 0}, [(4, '/Programs/ciuknote'), (5, line), (6, 'C:\\')])
        self.assertEqual(a[15], 0)
        self.assertEqual(self.service.native_launches, [('/Programs/ciuknote', line)])
        self.assertFalse(self.service.children)
        waited, _ = call(self.session, h.WAIT, {5: 1, 8: 1000}, buffer=struct.pack('<I', a[11]))
        self.assertEqual(waited[11:13], (0, 0))
        self.assertEqual(call(self.session, h.OBJECT, {4: 9, 6: a[11]})[0][14], 0)
        missing, _ = call(self.session, h.PROCESS, {9: 0, 10: 0}, [(4, '/Programs/nothere'), (5, '"/Programs/nothere"'),
                                                                  (6, 'C:\\')])
        self.assertEqual(missing[15], 2)

    def test_inherited_handles_follow_bInheritHandles(self):
        """fx-inst-engines: bInheritHandles = TRUE hands the child every inheritable handle under the same number
        (process.c w32_handles_inherit; files opened with flag 0x10000). The host refused it, and the Gentee
        uninstaller, which re-launches a copy of itself with TRUE, ended in "Can't run process"."""
        root = self.service.root / 'C/WINDOWS/TEMP'
        (root / 'child.exe').write_bytes(b'authored transport unit marker')
        (root / 'data.bin').write_bytes(b'inherited bytes')
        image = [(4, 'C:\\WINDOWS\\TEMP\\child.exe'), (5, '"C:\\WINDOWS\\TEMP\\child.exe"'), (6, 'C:\\WINDOWS\\TEMP')]
        inheritable = call(self.session, h.FILE, {4: 1, 10: 0x80000000, 11: 7, 12: 3, 13: 0x10000},
                           [(6, 'C:\\WINDOWS\\TEMP\\data.bin')])[0][16]
        private = call(self.session, h.FILE, {4: 1, 10: 0x80000000, 11: 7, 12: 3, 13: 0},
                       [(6, 'C:\\WINDOWS\\TEMP\\data.bin')])[0][16]
        self.assertEqual(call(self.session, h.PROCESS, {9: 2, 10: 0}, image)[0][15], 87)
        self.assertFalse(self.service.children)
        a, _ = call(self.session, h.PROCESS, {9: 1, 10: 0}, image)
        self.assertEqual(a[15], 0)
        child = self.service.children[-1].session
        self.assertEqual(sorted(child.handles), [inheritable])
        self.assertEqual(child.handles[inheritable].kind, 7)
        self.assertNotIn(private, child.handles)
        self.assertIn(private, self.session.handles)
        (root / 'transport-child.release').write_bytes(b'continue')
        self.assertEqual(self.service.children[-1].finish(10)[0], 23)

    def test_timeout_then_termination_reaps_real_child(self):
        (self.service.root / 'C/WINDOWS/TEMP/child.exe').write_bytes(b'native transport child')
        a, _ = call(self.session, h.PROCESS, {}, [(4, 'C:/WINDOWS/TEMP/child.exe'),
                    (5, '"C:/WINDOWS/TEMP/child.exe"')])
        self.assertEqual(a[15], 0)
        self.service.wait_timeout_once = True
        wait = {5: 1, 8: 30000}
        handles = struct.pack('<I', a[11])
        self.assertEqual(call(self.session, h.WAIT, wait, buffer=handles)[0][11], 258)
        self.assertEqual(call(self.session, h.SYSTEM, {4: 3, 5: a[11], 6: 1})[0][10:12], (1, 0))
        self.assertEqual(call(self.session, h.WAIT, wait, buffer=handles)[0][11:13], (0, 0))
        child = self.service.children[-1]
        self.assertLess(child.finish(10)[0], 0)
        self.assertFalse(child.worker.is_alive())
        self.assertFalse(self.service.failures)

    def test_socket_framing_short_io_and_registry_production_model(self):
        parent, peer = socket.socketpair()
        worker = threading.Thread(target=self.session.serve, args=(parent,))
        worker.start()
        try:
            # W32R_OPEN HKLM/Software, by the same model used by the desktop.
            from .registry_wire import request, OPEN, CLOSE
            raw = request(OPEN, 0x80000002, 'Software')
            frame = struct.pack('<4I', h.MAGIC, 2, len(raw), 1024) + raw
            for byte in frame: h.send(peer, bytes([byte]))
            error, count = struct.unpack('<iI', h.receive(peer, 8))
            self.assertEqual(error, 0)
            reply = h.receive(peer, count)
            key = struct.unpack_from('<I', reply, 8)[0]
            self.assertNotEqual(key, 0)
            self.assertEqual(struct.unpack_from('<I', reply, 4)[0], 0)
            error, _ = self.service.registry.exchange(self.session.pid, request(CLOSE, key), 1024)
            self.assertEqual(error, 0)
        finally:
            peer.close(); worker.join(10)
        self.assertFalse(worker.is_alive())
        self.assertFalse(self.service.failures)

    def test_named_mutex_lifetime_and_missing_cmd_child(self):
        a, _ = call(self.session, h.OBJECT, {4: 1, 5: 4}, [(11, 'CiukiInstallerFixture')])
        other = self.service.session()
        b, _ = call(other, h.OBJECT, {4: 1, 5: 4}, [(11, 'ciukiinstallerfixture')])
        self.assertEqual(b[15], 183)
        call(self.session, h.OBJECT, {4: 3, 6: a[14]})
        call(other, h.OBJECT, {4: 3, 6: b[14]})
        c, _ = call(self.session, h.OBJECT, {4: 1, 5: 4}, [(11, 'CiukiInstallerFixture')])
        self.assertEqual(c[15], 0)
        # Cmd-less batch deletion is unsupported; never invoke a host shell.
        refused, _ = call(self.session, h.PROCESS, {}, [(4, 'C:\\WINDOWS\\COMMAND\\cmd.exe'),
                                                      (5, 'cmd.exe /c del self.exe')])
        self.assertEqual(refused[15], 2)
        self.assertFalse(self.service.children)

    def test_production_probe_reads_fixture_bytes_and_refuses_incomplete_publication(self):
        registry = self.service.registry
        directory = self.service.root / 'C/Program Files/Ciuki Installer Fixture'
        directory.mkdir()
        payload = directory / 'payload.txt'
        expected = (h.ROOT / 'tests/win32/fixtures/nsis/payload.txt').read_bytes()
        for content, mask in ((b'corrupt fixture', '0'), (expected, '1')):
            payload.write_bytes(content)
            out = C.create_string_buffer(4096)
            registry._probe_reset()
            self.assertEqual(registry._probe_checkpoint(registry.ctx, 1, 1, out, len(out)), 1)
            fields = dict(word.split('=', 1) for word in out.value.decode().split() if '=' in word)
            self.assertEqual(fields['contents'], mask)
            used = registry._probe_publish(out, len(out))
            self.assertGreater(used, 0)
            self.assertNotIn(b'errors=0 manifest=1', out.value)
            self.assertEqual(out.value.count(b'manifest=0'), 4)

    def test_restart_resolves_wininit_spelling_case_insensitively(self):
        # The engine of an original uninstaller creates "wininit.ini" in its
        # own spelling; the production restart service opens WININIT.INI. The
        # fixture disk resolves both to one file, as FAT does. A NUL line
        # naming a directory is logged and skipped, never fatal.
        windows = self.service.root / 'C/WINDOWS'
        temporary = windows / 'TEMP'
        (temporary / '~nsu.tmp').mkdir()
        (temporary / '~nsu.tmp/Au_.exe').write_bytes(b'copy')
        ini = b'[Rename]\r\nNUL=C:\\WINDOWS\\TEMP\\~nsu.tmp\\Au_.exe\r\nNUL=C:\\WINDOWS\\TEMP\\~nsu.tmp\r\n'
        (windows / 'wininit.ini').write_bytes(ini)
        self.service.restart()
        self.assertFalse((temporary / '~nsu.tmp/Au_.exe').exists())
        self.assertTrue((temporary / '~nsu.tmp').is_dir())
        self.assertEqual(sorted(p.name for p in windows.iterdir() if p.name.casefold().startswith('wininit')),
                         ['WININIT.BAK'])
        self.assertEqual((windows / 'WININIT.BAK').read_bytes(), ini)

    def test_restart_journal_checkpoint_precedes_runonce_consumption_only(self):
        # Registry timing on the actual restart service, not PE-flow evidence.
        from . import registry_wire as r
        registry = self.service.registry
        def rpc(op, key, path='', name='', text=''):
            error, raw = registry.exchange(self.session.pid, r.request(op, key, path, name,
                (text + '\0').encode('utf-16le') if op == r.SET else b'', 1 if op == r.SET else 0), 4096)
            self.assertEqual(error, 0)
            reply = struct.unpack_from('<10I', raw)
            self.assertEqual(reply[1], 0)
            return reply[2]
        directory = 'C:\\Program Files\\Ciuki Installer Fixture'
        uninstall = 'Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\CiukiInstallerFixture'
        key = rpc(r.CREATE, r.HKLM, uninstall)
        for name, text in {'DisplayName': 'Ciuki Installer Fixture', 'DisplayVersion': '1.0',
                           'Publisher': 'CiukiOS', 'InstallLocation': directory,
                           'UninstallString': '"' + directory + '\\uninstall.exe"'}.items():
            rpc(r.SET, key, name=name, text=text)
        rpc(r.CLOSE, key)
        key = rpc(r.CREATE, r.HKLM, 'Software\\Microsoft\\Windows\\CurrentVersion\\RunOnce')
        command = '"' + directory + '\\child.exe" /restart-child'
        rpc(r.SET, key, name='CiukiInstallerFixture', text=command)
        rpc(r.CLOSE, key)
        self.assertEqual(registry.observe(3), 0)
        self.assertEqual(registry._restart_begin(registry.ctx), 0)
        self.assertTrue((self.service.root / 'C/WINDOWS/CIUKIRST.LOG').is_file())
        self.assertEqual(registry.observe(4), 0)
        self.assertGreater(registry.observe(5), 0)  # premature completion
        for _ in range(1024):
            if registry._restart_phase(registry.ctx) != 1:
                break
            registry._restart_tick(registry.ctx)
        self.assertEqual(registry._restart_phase(registry.ctx), 2)
        self.assertEqual(registry.observe(4), 0)
        out = C.create_string_buffer(2048)
        self.assertEqual(registry._restart_next(registry.ctx, out, len(out)), 0)
        self.assertEqual(out.value.decode(), command)
        self.assertGreater(registry.observe(4), 0)  # consumed at handoff
        self.assertEqual(registry.observe(5), 0)
        self.assertEqual(registry._restart_next(registry.ctx, out, len(out)), 259)
        self.assertEqual(registry._restart_end(registry.ctx), 0)
        self.assertEqual(registry.observe(5), 0)

    def test_copied_record_validation_and_metadata_roundtrip(self):
        self.assertEqual(self.session.dispatch(1, b'short', 4096), (-22, b''))
        malformed = wire(h.FILE, {4: 7, 6: 999999})
        with self.assertRaises(ValueError): self.session.dispatch(1, malformed, 4096)
        a, _ = call(self.session, h.FILE, {4: 1, 10: 0xc0000000, 11: 7, 12: 2},
                    [(6, 'C:\\WINDOWS\\TEMP\\metadata')])
        dates = (33, 0, 34, 35, 1)
        info = struct.pack('<III5HBB768s40s', 128, 0, 0, *dates, 0, 0, b'', b'')
        set_, _ = call(self.session, h.FILE, {4: 9, 5: a[16], 9: 832, 13: 7}, buffer=info)
        self.assertEqual(set_[17], 0)
        result, raw = call(self.session, h.FILE, {4: 7, 5: a[16], 9: 832}, buffer=bytes(832))
        self.assertEqual(struct.unpack_from('<5H', raw, result[8] + 12), dates)

    def test_native_h1_memory_and_inf_mapping_endpoint(self):
        binary = OUT / 'h1-endpoint-ubsan'
        subprocess.run([*self.flags, '-DW32_HOST_MODEL', '-no-pie', '-pthread',
            '-fsanitize=undefined', '-fno-sanitize-recover=all',
            '-I' + str(h.ROOT / 'tests/host/win32/adapter'),
            h.HERE / 'h1_endpoint_test.c', h.HERE / 'h1_services.c',
            h.ROOT / 'sdk/win32/services/bytes.c', '-o', binary], check=True)
        (self.service.root / 'C/WINDOWS/TEMP/endpoint.inf').write_bytes(
            b'[Version]\r\nSignature="$CHICAGO$"\r\n')
        self.service.program = binary
        code, output = self.service.run('C:\\WINDOWS\\TEMP\\endpoint.inf')
        self.assertEqual(code, 0, output)
        self.assertIn('PASS native H1 VM records and INF read-only view', output)
        self.assertIn('PASS fx-oopcom native H1 builtin image paths', output)
        self.assertIn('PASS fx-inst-engines native H1 pagefile sections: named, shared views, copy-on-write, 183/487/5/87', output)
        print(output, end='')


class SessionViewTests(unittest.TestCase):
    """fx-instexit round 2: the logon session's view of C:\\WINDOWS\\TEMP in the H1 services, as the
    kernel resolves it (src/kernel/fs/native_namespace.inc "/Windows/TEMP" ->
    "{profile}/AppData/Local/Temp"; nl_namespace_map). Pure path resolution: no bridge, no PE."""

    def setUp(self):
        OUT.mkdir(parents=True, exist_ok=True)
        self.directory = tempfile.TemporaryDirectory(dir=OUT)
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name).resolve()
        (self.root / 'C/WINDOWS/TEMP').mkdir(parents=True)
        self.service = SimpleNamespace(root=self.root, views=(), environment=None,
                                       registry=SimpleNamespace(select_profile=lambda name, root: 0))

    def test_native_session_reads_windows_temp_as_the_private_temp(self):
        from . import test_is5boot
        machine = h.Session(self.service, 1, 'C:\\').path('C:\\WINDOWS\\TEMP\\X.LOG', True)
        self.assertEqual(machine, self.root / 'C/WINDOWS/TEMP/X.LOG')        # no session: the machine tree
        profile = test_is5boot.native_session(self.service)
        self.assertEqual(profile, self.root / 'C/CiukiOS/Users/CiukiUser')
        private = profile / 'AppData/Local/Temp'
        self.assertTrue(private.is_dir())
        # The Win32 program's environment: Windows 98's value, never the long private spelling.
        block = self.service.environment.split(b'\0')
        self.assertIn(b'TEMP=C:\\WINDOWS\\TEMP', block)
        self.assertIn(b'TMP=C:\\WINDOWS\\TEMP', block)
        self.assertIn(b'USERPROFILE=C:\\CiukiOS\\Users\\CiukiUser', block)
        self.assertFalse([e for e in block if e.upper().startswith((b'TEMP=', b'TMP=')) and b'CiukiOS' in e])
        s = h.Session(self.service, 2, 'C:\\WINDOWS\\TEMP')
        # The directory itself, a file, a nested path, any case, a relative name from that directory,
        # an 8.3 alias of a long entry inside it.
        self.assertEqual(s.path('C:\\WINDOWS\\TEMP'), private)
        self.assertEqual(s.path('c:\\windows\\temp\\X.LOG', True), private / 'X.LOG')
        self.assertEqual(s.path('C:\\Windows\\Temp\\_ISTMP1.DIR\\SETUP.INS', True), private / '_ISTMP1.DIR/SETUP.INS')
        self.assertEqual(s.path('DIRPROBE.LOG', True), private / 'DIRPROBE.LOG')
        (private / 'Long setup name.tmp').write_bytes(b'x')
        self.assertEqual(s.path('C:\\WINDOWS\\TEMP\\LONGSE~1.TMP'), private / 'Long setup name.tmp')
        # Complete components only; every other C:\WINDOWS name is the machine tree.
        self.assertEqual(s.path('C:\\WINDOWS\\TEMPLATES\\A'), self.root / 'C/WINDOWS/TEMPLATES/A')
        self.assertEqual(s.path('C:\\WINDOWS\\TEMP2'), self.root / 'C/WINDOWS/TEMP2')
        self.assertEqual(s.path('C:\\WINDOWS\\WIN.INI'), self.root / 'C/WINDOWS/WIN.INI')
        # The long spelling names the same directory; ".." leaves the view by the logical parent.
        self.assertEqual(s.path('C:\\CiukiOS\\Users\\CiukiUser\\AppData\\Local\\Temp\\X.LOG'), private / 'X.LOG')
        self.assertEqual(s.path('C:\\WINDOWS\\TEMP\\..\\SYSTEM\\A.DLL'), self.root / 'C/WINDOWS/SYSTEM/A.DLL')
        # Nothing was created in the machine directory by resolving.
        self.assertEqual(list((self.root / 'C/WINDOWS/TEMP').iterdir()), [])


class NativeBridgeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        _, flags, sources = h.build_bridge(OUT)
        cls.binaries = {}
        for name, sanitizer in (('ubsan', 'undefined'), ('asan', 'address,undefined')):
            binary = OUT / ('service-bridge-' + name)
            subprocess.run([*flags, '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                            *sources, h.HERE / 'service_bridge_test.c', '-o', binary], check=True)
            cls.binaries[name] = binary

    def run_bridge(self, name):
        with tempfile.TemporaryDirectory(dir=OUT) as root:
            result = subprocess.run([self.binaries[name], root], capture_output=True, text=True, timeout=30)
        (OUT / ('bridge-' + name + '.log')).write_text(result.stdout + result.stderr)
        if name == 'asan' and 'LeakSanitizer has encountered a fatal error' in result.stderr:
            self.skipTest('LeakSanitizer cannot inspect threads in this sandbox; leak detection remains enabled')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS production bridge', result.stdout)

    def test_native_production_bridge_undefined_sanitizer(self):
        self.run_bridge('ubsan')

    def test_native_production_bridge_address_and_leak_sanitizers(self):
        self.run_bridge('asan')


class SendRelayTests(unittest.TestCase):
    """fx-winerecord: the kernel's send records between two H1 processes (src/kernel/proc/win32/message.c
    message_call), on real Linux thread IDs: this process sends, a live child process's thread receives."""
    WM_SETTEXT, WM_GETTEXT, WM_SETTINGCHANGE, WM_COPYDATA, WM_NCCREATE, WM_USER = 0xc, 0xd, 0x1a, 0x4a, 0x81, 0x400

    def setUp(self):
        self.peer = subprocess.Popen(['sleep', '60'])
        self.addCleanup(lambda: (self.peer.kill(), self.peer.wait()))
        me = SimpleNamespace(pid=os.getpid(), closed=False, terminating=False)
        self.other = SimpleNamespace(pid=self.peer.pid, closed=False, terminating=False)
        self.relay = h.SendRelay(SimpleNamespace(sessions=[me, self.other]))
        self.me, self.tid = os.getpid(), threading.get_native_id()
        self.rtid = self.peer.pid   # the child's main thread

    def call(self, pid, op, tid, peer=0, token=0, flags=0, bytes_=0, value=0, message=(0,) * 7, data=b'',
             cap=h.LIMIT):
        status, raw = self.relay.call(pid, h.RELAY.pack(op, tid, peer, token, flags, bytes_, value, 0, *message) + data,
                                      cap)
        self.assertEqual(status, 0)
        fields = h.RELAY.unpack_from(raw)
        return dict(zip(('op', 'tid', 'peer', 'token', 'flags', 'bytes', 'value', 'error'), fields[:8]),
                    message=fields[8:], data=raw[h.RELAY.size:])

    def start(self, message, data=b'', bytes_=None, flags=0, lparam=0, peer=None):
        return self.call(self.me, h.RELAY_START, self.tid, self.rtid if peer is None else peer, flags=flags,
                         bytes_=len(data) if bytes_ is None else bytes_, message=(0x1234, message, 7, lparam, 0, 0, 0),
                         data=data)

    def test_copied_send_get_reply_poll(self):
        sent = self.start(self.WM_COPYDATA, b'\x01\0\0\0\x04\0\0\0data')
        self.assertEqual(sent['error'], 0)
        token = sent['token']
        self.assertTrue(token & h.RELAY_TOKEN)
        pending = self.call(self.peer.pid, h.RELAY_PENDING, self.rtid)
        self.assertEqual((pending['value'], pending['token']), (1, token))   # the newest, so new input is marked
        later = self.start(self.WM_USER + 7, flags=h.RELAY_NOTIFY)['token']
        pending = self.call(self.peer.pid, h.RELAY_PENDING, self.rtid)
        self.assertEqual((pending['value'], pending['token']), (2, later))
        first = self.call(self.peer.pid, h.RELAY_GET, self.rtid, bytes_=0)   # oldest first: the 12-byte copy
        self.assertEqual((first['token'], first['error'], first['bytes']), (0, 122, 12))
        self.assertEqual(self.call(self.peer.pid, h.RELAY_CANCEL, self.rtid, token=later)['error'], 6)   # not its own
        self.assertEqual(self.call(self.me, h.RELAY_CANCEL, self.tid, token=later)['error'], 0)
        self.assertEqual(self.call(self.peer.pid, h.RELAY_PENDING, self.rtid + 1)['value'], 0)   # another thread
        short = self.call(self.peer.pid, h.RELAY_GET, self.rtid, bytes_=4)
        self.assertEqual((short['error'], short['bytes'], short['token']), (122, 12, 0))   # not taken
        self.assertEqual(self.call(self.me, h.RELAY_POLL, self.tid, token=token)['flags'], 0)   # pending
        got = self.call(self.peer.pid, h.RELAY_GET, self.rtid, bytes_=64)
        self.assertEqual((got['token'], got['bytes'], got['data']), (token, 12, b'\x01\0\0\0\x04\0\0\0data'))
        self.assertEqual(got['message'], (0x1234, self.WM_COPYDATA, 7, 0, 0, 0, 0))
        self.assertEqual(self.call(self.peer.pid, h.RELAY_PENDING, self.rtid)['value'], 0)
        self.assertEqual(self.call(self.peer.pid, h.RELAY_GET, self.rtid, bytes_=64)['token'], 0)   # delivered once
        self.assertEqual(self.call(self.me, h.RELAY_REPLY, self.tid, token=token, value=5)['error'], 6)   # not the receiver
        self.assertEqual(self.call(self.peer.pid, h.RELAY_REPLY, self.rtid, token=token, value=5)['error'], 0)
        self.assertEqual(self.call(self.peer.pid, h.RELAY_REPLY, self.rtid, token=token, value=6)['error'], 6)   # once
        self.assertEqual(self.call(self.peer.pid, h.RELAY_POLL, self.rtid, token=token)['error'], 6)   # not the sender
        done = self.call(self.me, h.RELAY_POLL, self.tid, token=token)
        self.assertEqual((done['flags'], done['value'], done['error'], done['data']), (h.RELAY_REPLIED, 5, 0, b''))
        self.assertEqual(self.call(self.me, h.RELAY_POLL, self.tid, token=token)['error'], 6)   # collected

    def test_text_output_returns_the_receivers_buffer(self):
        token = self.start(self.WM_GETTEXT, bytes_=16)['token']
        got = self.call(self.peer.pid, h.RELAY_GET, self.rtid, bytes_=16)
        self.assertEqual(got['data'], bytes(16))
        self.assertEqual(self.call(self.peer.pid, h.RELAY_REPLY, self.rtid, token=token, value=3,
                                   data=bytes(17))['error'], 87)   # more than the sender's buffer
        self.assertEqual(self.call(self.peer.pid, h.RELAY_REPLY, self.rtid, token=token, value=3, data=b'abc\0')['error'], 0)
        done = self.call(self.me, h.RELAY_POLL, self.tid, token=token)
        self.assertEqual((done['value'], done['data']), (3, b'abc\0' + bytes(12)))

    def test_notify_needs_no_poll_and_strings_stay_synchronous(self):
        token = self.start(self.WM_USER + 5, flags=h.RELAY_NOTIFY)['token']
        self.assertTrue(token)
        self.assertEqual(self.call(self.peer.pid, h.RELAY_GET, self.rtid, bytes_=0)['token'], token)
        self.assertEqual(self.call(self.peer.pid, h.RELAY_REPLY, self.rtid, token=token)['error'], 0)
        self.assertEqual(self.relay.sends, {})   # a notify ends with its reply
        self.assertEqual(self.start(self.WM_SETTINGCHANGE, b'Policy\0', flags=h.RELAY_NOTIFY)['error'], 1159)
        self.assertEqual(self.start(self.WM_SETTINGCHANGE, flags=h.RELAY_NOTIFY, lparam=0x1000)['error'], 1159)
        self.assertEqual(self.start(self.WM_SETTINGCHANGE, b'ShellState\0')['error'], 0)   # a send copies it

    def test_refusals_follow_the_kernel(self):
        self.assertEqual(self.start(self.WM_USER, peer=0x7ffffff0)['error'], 1444)    # no such thread
        self.assertEqual(self.start(self.WM_USER, peer=self.tid)['error'], 1444)      # the sender's own process
        self.assertEqual(self.start(self.WM_COPYDATA)['error'], 87)                   # pointer without its copy
        self.assertEqual(self.start(self.WM_USER, b'raw')['error'], 87)               # bytes for a scalar message
        self.assertEqual(self.start(self.WM_SETTINGCHANGE, lparam=0x1000)['error'], 87)   # a raw string pointer
        self.assertEqual(self.start(self.WM_SETTINGCHANGE, b'Policy')['error'], 87)   # unterminated copy
        self.assertEqual(self.start(self.WM_NCCREATE)['error'], 87)                   # pointer-bearing system message
        self.assertEqual(self.start(self.WM_SETTEXT, bytes(h.RELAY_BYTES + 1))['error'], 87)
        self.assertEqual(self.relay.sends, {})
        status, _ = self.relay.call(self.me, b'short', h.LIMIT)
        self.assertEqual(status, -22)
        status, _ = self.relay.call(self.me, h.RELAY.pack(h.RELAY_START, self.tid, self.rtid, 0, 0, 9, 0, 0,
                                                          0, self.WM_SETTEXT, 0, 0, 0, 0, 0) + b'abc', h.LIMIT)
        self.assertEqual(status, -22)   # the copy is not as long as the record says
        self.other.closed = True
        self.assertEqual(self.start(self.WM_USER)['error'], 1444)                     # an ended process

    def test_cancel_and_process_exit(self):
        token = self.start(self.WM_USER)['token']
        self.assertEqual(self.call(self.peer.pid, h.RELAY_CANCEL, self.rtid, token=token)['error'], 6)   # not its own
        self.assertEqual(self.call(self.me, h.RELAY_CANCEL, self.tid, token=token)['error'], 0)
        self.assertEqual(self.relay.sends, {})
        waiting = self.start(self.WM_USER)['token']
        self.start(self.WM_USER + 1, flags=h.RELAY_NOTIFY)
        self.relay.exited(self.peer.pid)   # the receiver's process ends: the send fails, the notify is dropped
        self.assertEqual(len(self.relay.sends), 1)
        done = self.call(self.me, h.RELAY_POLL, self.tid, token=waiting)
        self.assertEqual((done['flags'], done['error']), (h.RELAY_REPLIED, 1062))
        self.start(self.WM_USER)
        self.relay.exited(self.me)         # the sender's process ends: its sends go
        self.assertEqual(self.relay.sends, {})

    def post(self, message, lparam=0, peer=None):
        return self.call(self.me, h.RELAY_POST, self.tid, self.rtid if peer is None else peer,
                         message=(0x1234, message, 9, lparam, 77, 1, 2))

    def test_posted_messages_fetched_in_order(self):
        """fx-xprocwin: PostMessage to a thread of another process (the kernel's W32_MSG_POST): queued for the
        receiving thread, seen through PENDING, taken in order by FETCH, with the kernel's refusals."""
        WM_CLOSE = 0x10
        self.assertEqual(self.post(WM_CLOSE)['error'], 0)
        self.assertEqual(self.post(self.WM_USER + 3)['error'], 0)
        pending = self.call(self.peer.pid, h.RELAY_PENDING, self.rtid)
        self.assertEqual((pending['value'], pending['bytes']), (0, 2))   # no send waits; two posted messages
        self.assertEqual(self.call(self.peer.pid, h.RELAY_PENDING, self.rtid + 1)['bytes'], 0)   # another thread
        first = self.call(self.peer.pid, h.RELAY_FETCH, self.rtid, bytes_=h.POSTED.size)
        self.assertEqual((first['value'], first['bytes']), (1, 28))
        self.assertEqual(h.POSTED.unpack(first['data']), (0x1234, WM_CLOSE, 9, 0, 77, 1, 2))
        rest = self.call(self.peer.pid, h.RELAY_FETCH, self.rtid, bytes_=64 * h.POSTED.size)
        self.assertEqual((rest['value'], h.POSTED.unpack(rest['data'])[1]), (1, self.WM_USER + 3))
        self.assertEqual(self.call(self.peer.pid, h.RELAY_PENDING, self.rtid)['bytes'], 0)
        # The kernel's refusals: a pointer message, a string message with a string, no such thread.
        self.assertEqual(self.post(self.WM_SETTEXT, lparam=0x1000)['error'], 87)
        self.assertEqual(self.post(self.WM_COPYDATA)['error'], 87)
        self.assertEqual(self.post(self.WM_SETTINGCHANGE, lparam=0x1000)['error'], 1159)
        self.assertEqual(self.post(self.WM_SETTINGCHANGE)['error'], 0)   # lParam NULL: no string
        self.assertEqual(self.post(self.WM_USER, peer=self.tid)['error'], 1444)   # this process: not relayed
        self.assertEqual(self.post(self.WM_USER, peer=0x7ffffff0)['error'], 1444)
        # A dead receiver's queue goes with it.
        self.relay.exited(self.peer.pid)
        self.assertEqual(self.relay.posted, {})


if __name__ == '__main__': unittest.main()
