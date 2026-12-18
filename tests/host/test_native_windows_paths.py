"""fx-f9update item 3: native programs open the Windows paths an administrator types in the Terminal.

QEMU run bf180dbc (image of ca3fc9272): PREP.BAT's `ciuki-update trust add E:\\FIXTURE.CER > E:\\TRUST.TXT`
wrote "root=- / result=invalid error=22". The Terminal passes a native program its arguments as typed
(apps/terminal/native_commands.c term_run_command, as cmd.exe does), the program fopen()s the argument
(apps/update/update_main.c trust_command -> sdk/netsurf/port/trust_store.h ciuki_trust_read), and the native
C runtime handed "E:\\FIXTURE.CER" to the kernel, whose public path parser refuses ':' and '\\' with EINVAL
(src/kernel/proc/posixpath.c px_validate). The fix is in the common layer: the C runtime's file calls
respell a Windows path with the system drive mapping (sdk/private/windows_path.h, posix.c NATIVE_PATH).

Round 2 (review r1 findings 1, 3, 5): only a string that starts with a drive prefix is respelled; any
other backslash spelling (/mnt/e\\x, ..\\up, \\rest, a received name joined under a folder) reaches the
kernel unchanged and fails with EINVAL, the F2 contract's safety guarantee; ".." stops at the drive root;
`ciuki-update stage E:\\PKG.CUP` hands the kernel /mnt/e/PKG.CUP (update_main.c stage_argument). The
'/'-only name checks the review named refuse '\\' and ':' themselves (test_name_checks_refuse_windows_separators).

The C test (tests/host/update/windows_path_test.c) compiles the wrappers taken from posix.c and the
trust_command taken from update_main.c with the real trust store and BearSSL, against a recording kernel
with px_validate's character rule; the certificate is the run's CA made by the scenario's own code
(https_fixture.update_certificates, DER), stored where drive E maps. Red on ca3fc9272: posix.c has no
NATIVE_PATH and windows_path.h does not exist. SPDX-License-Identifier: MIT"""
import hashlib
import os
from pathlib import Path
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'scripts/test'))
import https_fixture  # noqa: E402

POSIX = ROOT / 'sdk/libciuki/posix.c'
WRAPPERS = ('#define NATIVE_PATH(', 'int _open_r(', 'int _stat_r(', 'int mkdir(', 'int rmdir(',
            'int _rename_r(', 'int _unlink_r(', 'int _mkdir_r(', 'int chdir(')
PATH_CALLS = re.compile(r'CU_CALL\((OPEN|STAT|MKDIR|RMDIR|RENAME|UNLINK|CHDIR),')


def posix_paths():
    """The path wrappers of posix.c, verbatim (one line each; NATIVE_PATH has a continuation line)."""
    lines = POSIX.read_text().split('\n')
    out = []
    for prefix in WRAPPERS:
        found = [i for i, line in enumerate(lines) if line.startswith(prefix)]
        if len(found) != 1:
            raise AssertionError('posix.c: expected one line starting %r, found %d' % (prefix, len(found)))
        i = found[0]
        out.append('#line %d "%s"' % (i + 1, POSIX))
        out.append(lines[i])
        while lines[i].endswith('\\'):
            i += 1
            out.append(lines[i])
    return '\n'.join(out) + '\n'


def stage_argument():
    source = (ROOT / 'apps/update/update_main.c').read_text()
    begin = source.index('static const char *stage_argument(int argc, char **argv, char *native, size_t cap)')
    end = source.index('int main(int argc, char **argv)', begin)
    line = source.count('\n', 0, begin) + 1
    return '#line %d "%s"\n%s' % (line, ROOT / 'apps/update/update_main.c', source[begin:end])


def function(path, signature, end_marker='\n}\n'):
    """One C function of a source file, verbatim, with its #line."""
    source = (ROOT / path).read_text()
    begin = source.index(signature)
    end = source.index(end_marker, begin) + len(end_marker)
    return '#line %d "%s"\n%s' % (source.count('\n', 0, begin) + 1, ROOT / path, source[begin:end])


def trust_command():
    source = (ROOT / 'apps/update/update_main.c').read_text()
    begin = source.index('static int trust_command(int argc, char **argv)')
    end = source.index('/* ciuki-update config', begin)
    line = source.count('\n', 0, begin) + 1
    return '#line %d "%s"\n%s' % (line, ROOT / 'apps/update/update_main.c', source[begin:end])


@unittest.skipUnless(shutil.which('clang') and shutil.which('openssl'), 'needs clang and openssl')
class NativeWindowsPathTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        parent = ROOT / 'build/host'
        parent.mkdir(parents=True, exist_ok=True)
        cls.work = Path(tempfile.mkdtemp(prefix='native-winpath-', dir=parent))
        try:
            cls.build()
        except BaseException:
            shutil.rmtree(cls.work, ignore_errors=True)   # tearDownClass does not run after a failed setUpClass
            raise

    @classmethod
    def build(cls):
        (cls.work / 'posix_paths.inc').write_text(posix_paths())
        (cls.work / 'trust_command.inc').write_text(trust_command())
        (cls.work / 'stage_argument.inc').write_text(stage_argument())
        crypto = runpy.run_path(str(ROOT / 'apps/control/certificate_sources.py'))['CRYPTO']
        cls.binary = cls.work / 'windows-path'
        subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-D_POSIX_C_SOURCE=200809L', '-DCIUKI_HOST', '-O1', '-g',
                        '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter', '-fsanitize=address,undefined',
                        '-fno-sanitize-recover=all', '-I', str(cls.work), '-I', str(ROOT / 'sdk/private'),
                        '-I', str(ROOT / 'sdk/netsurf/port'), '-I', str(ROOT), '-I', str(ROOT / 'third_party/bearssl/inc'),
                        '-I', str(ROOT / 'third_party/bearssl/src'),
                        str(ROOT / 'tests/host/update/windows_path_test.c'), str(ROOT / 'tests/host/update/native_path_wrappers.c'),
                        *[str(ROOT / c) for c in crypto], '-o', str(cls.binary)],
                       check=True, timeout=600, stdout=subprocess.DEVNULL)

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.work, ignore_errors=True)

    def run_binary(self, *args, env=None):
        return subprocess.run([str(self.binary), *args], capture_output=True, text=True, timeout=120,
                              env={**os.environ, **(env or {})})

    def test_every_path_call_is_respelled(self):
        """Every path system call of posix.c goes through NATIVE_PATH (a new wrapper cannot skip it)."""
        for line in POSIX.read_text().split('\n'):
            if PATH_CALLS.search(line):
                self.assertIn('NATIVE_PATH(', line, line)
        self.assertNotIn('NATIVE_PATH', (ROOT / 'src/kernel/proc/posixpath.c').read_text())   # the kernel parser stays POSIX

    def test_table_and_wrappers(self):
        out = self.run_binary('table')
        self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
        self.assertIn('PASS windows path table', out.stdout)
        self.assertIn('PASS C runtime path wrappers (8 wrappers + rename target)', out.stdout)

    def test_trust_add_drive_path(self):
        """The QEMU failure and its fix: trust add E:\\FIXTURE.CER with the run's CA (DER) on drive E."""
        kernel = self.work / 'kernel'
        stick = kernel / 'mnt/e'
        stick.mkdir(parents=True)
        (kernel / 'c').mkdir()
        certs = self.work / 'certs'
        ca_id = https_fixture.update_certificates(certs)
        shutil.copyfile(certs / 'FIXTURE.CER', stick / 'FIXTURE.CER')
        self.assertEqual(hashlib.sha256((stick / 'FIXTURE.CER').read_bytes()).hexdigest(), ca_id)
        self.assertEqual((stick / 'FIXTURE.CER').read_bytes()[:1], b'\x30')                    # DER, as on the stick
        for mode, store in (('base', 'store-base'), ('fixed', 'store-fixed')):
            env = {'CIUKI_HOST_MACHINE_TRUST_DIR': str(self.work / store)}
            out = self.run_binary(mode, str(kernel), 'E:\\FIXTURE.CER', env=env)
            if mode == 'base':   # ca3fc9272: TRUST.TXT of bf180dbc
                self.assertEqual(out.returncode, 1, out.stdout + out.stderr)
                self.assertEqual(out.stdout, 'root=-\nresult=invalid error=22\n')
                self.assertFalse((self.work / store).exists() and any((self.work / store).iterdir()))
            else:
                self.assertEqual(out.returncode, 0, out.stdout + out.stderr)
                self.assertEqual(out.stdout, 'root=%s\nresult=ok error=0\n' % ca_id)
                self.assertEqual(sorted(p.name for p in (self.work / store).iterdir()), [ca_id + '.cer'])
        # The same certificate in PEM (the trust store's other accepted form), by the POSIX spelling.
        pem = subprocess.run(['openssl', 'x509', '-inform', 'DER', '-in', str(stick / 'FIXTURE.CER'), '-outform', 'PEM'],
                             capture_output=True, check=True, timeout=60).stdout
        (stick / 'FIXTURE.PEM').write_bytes(pem)
        out = self.run_binary('fixed', str(kernel), '/mnt/e/FIXTURE.PEM', env={'CIUKI_HOST_MACHINE_TRUST_DIR': str(self.work / 'store-pem')})
        self.assertEqual(out.stdout, 'root=%s\nresult=ok error=0\n' % ca_id, out.stderr)
        # Lower-case drive and forward slashes, as cmd.exe accepts.
        out = self.run_binary('fixed', str(kernel), 'e:/FIXTURE.CER', env={'CIUKI_HOST_MACHINE_TRUST_DIR': str(self.work / 'store-lower')})
        self.assertEqual(out.stdout, 'root=%s\nresult=ok error=0\n' % ca_id, out.stderr)

    def test_stage_drive_path(self):
        """Round 2 (finding 5): ciuki-update stage E:\\PKG.CUP (and the bare form) reach the kernel's UPDATE stage
        call as the native path; other spellings are passed unchanged, so the kernel's refusal stays the answer."""
        rows = ((['stage', 'E:\\PKG.CUP'], '/mnt/e/PKG.CUP'), (['E:\\PKG.CUP'], '/mnt/e/PKG.CUP'),
                (['stage', 'e:/updates/pkg.cup'], '/mnt/e/updates/pkg.cup'), (['C:\\..\\u.cup'], '/u.cup'),
                (['/System/Update/u.cup'], '/System/Update/u.cup'), (['stage', '/mnt/e/PKG.CUP'], '/mnt/e/PKG.CUP'),
                (['stage', 'E:PKG.CUP'], 'E:PKG.CUP'), (['stage', 'PKG.CUP'], 'PKG.CUP'),
                (['PKG.CUP'], '(usage)'), (['E:PKG.CUP'], '(usage)'), (['status'], '(usage)'))
        for arguments, kernel in rows:
            out = self.run_binary('stage', *arguments)
            self.assertEqual((out.returncode, out.stdout), (0, kernel + '\n'), (arguments, out.stderr))

    def test_name_checks_refuse_windows_separators(self):
        """Round 2 (finding 1 b): the name checks that guarded joined paths with '/' and '..' only refuse '\\' and
        ':' themselves, whatever the C runtime and the kernel do: File > Send's path (and the desktop's matching
        admission), Files' fm_join. Mail's received names (round 3: Save Attachments, round 4: Open Attachment)
        are cleaned instead; round 5 (review r4 finding 2) removed the strict check no code used, so the Mail
        rows check the live cleaner: no separator, ':' or control character survives and "." or ".." is never
        the result (tests/host/desktop/mail_test.c has the whole-message rows). Dropbear's scp sink
        (ciuki_scp_name_allowed) already refuses them (tests/host/sshd/port_test.c)."""
        harness = self.work / 'names.c'
        harness.write_text('\n'.join([
            '#include <errno.h>', '#include <stdio.h>', '#include <string.h>',
            '#define ACC_SEND_PATH_MAX 150', '#define FM_PATH 1040', '#define FM_NAME 766',
            '#include <strings.h>',
            function('apps/files/reserved_name.h', 'static inline int ciuki_reserved_device_name(const char *name)'),
            function('apps/mail/attachment_open.h', 'static inline void mail_attachment_clean_name(const char *name, char *out, size_t capacity)'),
            function('apps/accessories/send.c', 'static int send_path_ok(const char *p)'),
            function('apps/desktop/client.c', 'static int desk_mail_attach_argument(const char *argument)'),
            function('apps/files/model.c', 'int fm_join(char *out, const char *parent, const char *name)'),
            'int main(int argc, char **argv) {',
            '    char out[FM_PATH], arg[400]; snprintf(arg, sizeof(arg), "--attach=%s", argv[2]);',
            '    if (!strcmp(argv[1], "save")) { char clean[128]; mail_attachment_clean_name(argv[2], clean, sizeof(clean));',
            '        if (strpbrk(clean, "/\\\\:") || !strcmp(clean, ".") || !strcmp(clean, "..")) return 1;',
            '        for (const char *p = clean; *p; p++) if ((unsigned char)*p < 32 || *p == 127) return 1;',
            '        return strcmp(clean, argv[2]) ? 3 : 0; }',
            '    if (!strcmp(argv[1], "send")) return !send_path_ok(argv[2]);',
            '    if (!strcmp(argv[1], "attach")) return !desk_mail_attach_argument(arg);',
            '    if (!strcmp(argv[1], "join")) return fm_join(out, "/Documents", argv[2]) ? 1 : 0;',
            '    (void)argc; return 2; }', '']))
        binary = self.work / 'names'
        subprocess.run(['clang', '-std=c17', '-D_DEFAULT_SOURCE', '-O1', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', str(harness), '-o', str(binary)],
                       check=True, timeout=300, stdout=subprocess.DEVNULL)
        def run(kind, value):
            got = subprocess.run([str(binary), kind, value], capture_output=True, timeout=60)
            self.assertIn(got.returncode, (0, 1, 3), got.stderr)
            return got.returncode
        def ok(kind, value):
            return run(kind, value) == 0
        for name in ('lake.png', 'notes v2 (final).txt'):
            self.assertTrue(ok('save', name) and ok('join', name), name)
        # Saved under a cleaned name (3: changed, never unsafe) or, for '.hidden', unchanged.
        for name in ('\\..\\..\\Startup\\x.txt', '..\\up.txt', 'C:x.txt', 'E:\\x.txt', 'a\x01b', '..', 'a/b'):
            self.assertEqual(run('save', name), 3, name)
        self.assertEqual(run('save', '.hidden'), 0)
        for name in ('\\..\\..\\x', '..\\up', 'E:\\x', 'C:x', 'a:b', 'a/b', '..'):
            self.assertFalse(ok('join', name), name)
        for path in ('/Documents/Letter.wri', '/mnt/e/Scans/page 1.bmp'):
            self.assertTrue(ok('send', path) and ok('attach', path), path)
        for path in ('/Documents/\\..\\..\\System\\x', '/Documents/a\\b', '/mnt/e/x:y', 'E:\\x', '/Documents/../x'):
            self.assertFalse(ok('send', path), path)
            self.assertFalse(ok('attach', path), path)


if __name__ == '__main__':
    unittest.main()
