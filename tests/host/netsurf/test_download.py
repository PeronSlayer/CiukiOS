"""fx-beta-download production framing/storage and independent hash readback."""
from pathlib import Path
import errno
import hashlib
import io
import json
import os
import subprocess
import tempfile
import unittest
from unittest.mock import patch
ROOT = Path(__file__).resolve().parents[3]
OUT = ROOT / 'build/host/beta-download'


class Downloads(unittest.TestCase):
    def test_storage_requests_and_throughput(self):
        self.storage_requests_and_throughput('address,undefined')

    def test_storage_requests_and_throughput_ubsan(self):
        self.storage_requests_and_throughput('undefined')

    def storage_requests_and_throughput(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='throughput-', dir=OUT) as folder:
            folder = Path(folder)
            image, binary = folder / 'fat32.img', folder / 'throughput'
            with image.open('wb') as stream:
                stream.truncate(288 * 1024 * 1024)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image)], check=True)
            sources = ['tests/host/netsurf/download_throughput_test.c',
                       'sdk/netsurf/port/download_store.c', 'sdk/netsurf/port/http.c',
                       *['src/kernel/fs/' + p + '.c' for p in
                         ('fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro')]]
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE',
                            '-DFS_HOST', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                            *[str(ROOT / p) for p in sources], '-lz', '-pthread',
                            '-Wl,--wrap=write,--wrap=read,--wrap=lseek,--wrap=fsync,--wrap=close',
                            '-o', str(binary)], check=True)
            result = subprocess.run([binary, image, folder], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'), timeout=120)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            subprocess.run(['fsck.fat', '-n', str(image)], check=True)

    def test_modal_save_ui_loop(self):
        self.modal_save('address,undefined')

    def test_modal_save_ui_loop_ubsan(self):
        self.modal_save('undefined')

    @staticmethod
    def framebuffer_run(folder):
        """framebuffer_run from the pinned gui.c after every patch's gui.c hunks."""
        import re
        import tarfile
        pin = json.loads((ROOT / 'config/netsurf.json').read_text())['archive']
        archive = ROOT / pin['file']
        if archive.stat().st_size != pin['size'] or hashlib.sha256(archive.read_bytes()).hexdigest() != pin['sha256']:
            raise ValueError('changed pinned NetSurf archive')
        name = 'netsurf/frontends/framebuffer/gui.c'
        tree = folder / 'source'
        (tree / name).parent.mkdir(parents=True)
        with tarfile.open(archive) as stream:
            (tree / name).write_bytes(stream.extractfile('netsurf-all-3.11/' + name).read())
        for patch_file in sorted((ROOT / 'sdk/netsurf/patches').glob('*.patch')):
            lines = patch_file.read_text().splitlines(keepends=True)
            starts = [i for i in range(len(lines) - 1)
                      if lines[i].startswith('--- a/') and lines[i + 1].startswith('+++ b/')]
            picked = ''.join(''.join(lines[s:(starts + [len(lines)])[k + 1]])
                             for k, s in enumerate(starts) if lines[s].strip() == '--- a/' + name)
            if picked:
                subprocess.run(['patch', '--batch', '--fuzz=0', '-p1'], input=picked, text=True,
                               cwd=tree, check=True, capture_output=True)
        source = (tree / name).read_text()
        match = re.search(r'^static void framebuffer_run\(void\)\n\{', source, re.M)
        if not match:
            raise ValueError('framebuffer_run not found')
        end, depth = match.end(), 1
        while depth:
            depth += (source[end] == '{') - (source[end] == '}')
            end += 1
        (folder / 'framebuffer_run.inc').write_text(source[match.start():end] + '\n')

    def modal_save(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='modal-save-', dir=OUT) as folder:
            folder = Path(folder)
            self.framebuffer_run(folder)
            image, binary, files = folder / 'fat32.img', folder / 'modal-save', folder / 'files'
            files.mkdir()
            with image.open('wb') as stream:
                stream.truncate(288 * 1024 * 1024)
            subprocess.run(['mkfs.fat', '--invariant', '-F', '32', '-s', '8', str(image)], check=True,
                           capture_output=True)
            sources = ['tests/host/netsurf/modal_save_test.c', 'sdk/netsurf/port/download_store.c',
                       *['src/kernel/fs/' + p + '.c' for p in
                         ('fs_port', 'blkreq', 'cache', 'path', 'fat', 'vfs', 'fs_ro')]]
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE',
                            '-DFS_HOST', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=' + sanitizer, '-fno-sanitize-recover=all',
                            '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                            '-I' + str(folder), '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                            *[str(ROOT / p) for p in sources], '-pthread',
                            '-Wl,--wrap=write,--wrap=read,--wrap=lseek,--wrap=fsync,--wrap=close',
                            '-o', str(binary)], check=True)
            result = subprocess.run([binary, image, files], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'), timeout=300)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(list(files.iterdir()), [])
            subprocess.run(['fsck.fat', '-n', str(image)], check=True, capture_output=True)

    def test_native_space_query(self):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'native-space'
        subprocess.run(['clang', '-std=c17', '-D__ciuki__', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE',
                        '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-I' + str(ROOT), '-I' + str(ROOT / 'src/kernel/include'),
                        '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                        str(ROOT / 'tests/host/netsurf/download_space_test.c'), '-pthread', '-Wl,--wrap=open', '-o', str(binary)], check=True)
        subprocess.run([binary], check=True)
        print('PASS native free-space query, C:/D:/E: mapping, counting/EIO/reserve/ENOSPC')

    def test_worker(self):
        self.worker('address,undefined')

    def test_worker_ubsan(self):
        self.worker('undefined')

    def worker(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('worker-' + sanitizer.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE',
                        '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + sanitizer,
                        '-fno-sanitize-recover=all', '-I' + str(ROOT),
                        str(ROOT / 'tests/host/netsurf/download_worker_test.c'),
                        str(ROOT / 'sdk/netsurf/port/download_store.c'), '-pthread',
                        '-Wl,--wrap=read,--wrap=fsync,--wrap=pthread_create', '-o', str(binary)], check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            result = subprocess.run([binary, folder], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'), timeout=30)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(list(Path(folder).iterdir()), [])

    def test_stream_and_storage(self):
        self.stream_and_storage('address,undefined')

    def test_stream_and_storage_ubsan(self):
        self.stream_and_storage('undefined')

    def stream_and_storage(self, sanitizer):
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / ('download-' + sanitizer.replace(',', '-'))
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE',
                        '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=' + sanitizer,
                        '-fno-sanitize-recover=all', '-I' + str(ROOT),
                        str(ROOT / 'tests/host/netsurf/download_test.c'),
                        str(ROOT / 'sdk/netsurf/port/http.c'), str(ROOT / 'sdk/netsurf/port/download_store.c'),
                        '-Wl,--wrap=write,--wrap=read,--wrap=fsync,--wrap=statvfs,--wrap=open,--wrap=close', '-lz', '-pthread', '-o', str(binary)], check=True)
        with tempfile.TemporaryDirectory(dir=OUT) as folder:
            result = subprocess.run([binary, folder], capture_output=True, text=True,
                                    env=dict(os.environ, ASAN_OPTIONS='detect_leaks=1'), timeout=120)
            print(result.stdout, end='')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            pattern = bytes((i * 17 + 3) & 255 for i in range(4096))
            for size in (8388608, 8388609, 33554432):
                expected = hashlib.sha256()
                left = size
                while left:
                    piece = pattern[:min(left, 4096)]
                    expected.update(piece)
                    left -= len(piece)
                for chunk in (0, 1):
                    actual = hashlib.sha256()
                    path = Path(folder) / f'{size}-{chunk}.bin'
                    with path.open('rb') as stream:
                        while piece := stream.read(16384):
                            actual.update(piece)
                    self.assertEqual(path.stat().st_size, size)
                    self.assertEqual(actual.digest(), expected.digest())
            self.assertEqual(len(list(Path(folder).iterdir())), 6)
            print('PASS independent SHA-256 readback of all six streamed files; no temporary leftovers')


class BrowserDownloads(unittest.TestCase):
    def test_acceptance_response_replay(self):
        with patch.dict(os.environ, CIUKI_DOWNLOAD_REPLAY='1'):
            self.browser_downloads()

    def test_offline_callbacks_and_dialogs(self):
        # Discover the callback audit independently of the HTTPS fixture.
        self.browser_downloads(offline_callbacks=True)

    def test_real_https_callbacks_and_dialogs(self):
        self.browser_downloads()

    def browser_downloads(self, *, offline_callbacks=False):
        import importlib.util
        import sys
        sys.path.insert(0, str(ROOT / 'scripts/test'))
        import https_fixture
        import browser_download
        spec = importlib.util.spec_from_file_location('beta_download_recipe', ROOT / 'sdk/netsurf/build.py')
        recipe = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(recipe)
        recipe.build(host=True)
        base = ROOT / 'build/external/netsurf-host'
        source = base / 'source/netsurf'
        OUT.mkdir(parents=True, exist_ok=True)
        binary = OUT / 'browser'
        objects = [p for p in sorted((source / 'build/Linux-framebuffer').glob('*.o'))
                   if p.name != 'frontends_framebuffer_ciuki_chrome.o']
        link_command = ['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-DCIUKI_HOST',
                        '-DCIUKI_NETSURF', '-Dnsframebuffer', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                        '-I' + str(ROOT), '-I' + str(base / 'native-headers'), '-I' + str(base / 'prefix/include'),
                        '-I' + str(source), '-I' + str(source / 'include'), '-I' + str(source / 'frontends'),
                        '-I' + str(source / 'content/handlers'), '-I' + str(source / 'frontends/framebuffer/ciuki'),
                        '-include', str(ROOT / 'sdk/netsurf/port/host_network.h'),
                        str(ROOT / 'tests/host/netsurf/download_browser_test.c'), *map(str, objects),
                        '-L' + str(base / 'prefix/lib'), '-Wl,--start-group',
                        *[str(p) for p in sorted((base / 'prefix/lib').glob('*.a')) if p.name != 'libnsfb.a'],
                        '-Wl,--end-group', '-Wl,--whole-archive', '-lnsfb', '-Wl,--no-whole-archive', '-ldeskui', '-lm', '-pthread',
                        '-Wl,--wrap=main,--wrap=ciuki_net_start,--wrap=ciuki_net_poll,--wrap=browser_window_navigate,--wrap=open,--wrap=read,--wrap=write,--wrap=fsync,--wrap=nsfb_event,--wrap=ciuki_browser_present,--wrap=getaddrinfo,--wrap=realloc,--wrap=fetch_send_callback,--wrap=download_context_get_filename,--wrap=download_context_get_url,--wrap=download_context_get_total_length,--wrap=download_context_abort,--wrap=download_context_destroy', '-o', str(binary)]
        subprocess.run(link_command, check=True)
        if os.environ.get('CIUKI_DOWNLOAD_REPLAY') == '1':
            native_store = OUT / 'native-store.o'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-D__ciuki__',
                            '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-I' + str(ROOT / 'src/kernel/include'),
                            '-idirafter', str(ROOT / 'sdk/sysroot-overlay/include'),
                            '-c', str(ROOT / 'sdk/netsurf/port/download_store.c'), '-o', str(native_store)], check=True)
            native_binary = OUT / 'browser-native-store'
            native_link = [str(native_store) if arg.endswith('/frontends_framebuffer_ciuki_download_store.o') else
                           str(native_binary) if arg == str(binary) else arg for arg in link_command]
            subprocess.run(native_link, check=True)
            # Use the acceptance case's actual stimulus and fixture handler,
            # rather than a hand-written approximation of its response.
            case = next(c for c in json.loads(
                (ROOT / 'tests/suites/acc-t23.json').read_text())['cases']
                        if c['id'] == 'beta-download-small')
            request = browser_download.selector(case).format(run_id='12345678')
            url = request.split(' url=', 1)[1]
            records = []
            handler = https_fixture.Handler.__new__(https_fixture.Handler)
            class Server:
                scheme = 'https'
                observe = staticmethod(records.append)
            handler.server = Server()
            handler.connection = object()
            handler.request_version = 'HTTP/1.1'
            handler.requestline = 'GET /dl/small HTTP/1.1'
            handler.command = 'GET'
            handler.path = '/dl/small'
            handler.wfile = io.BytesIO()
            handler.do_GET()
            wire = handler.wfile.getvalue()
            self.assertIn(b'Content-Type: text/plain\r\n', wire)
            self.assertIn(b'Content-Disposition: attachment; filename="beta-small.txt"\r\n', wire)
            self.assertIn(b'Content-Length: 1024\r\n', wire)
            self.assertEqual(records[0]['bytes'], 1024)
            disposition = b'Content-Disposition: attachment; filename="beta-small.txt"\r\n'
            variants = (
                ('fixture-small', wire), ('fixture-small-fragmented', wire),
                ('fixture-unknown', wire.replace(b'attachment;', b'x-ciuki;')),
                ('fixture-binary', wire.replace(disposition, b'').replace(b'text/plain', b'application/octet-stream')),
                ('document-inline', wire.replace(b'attachment;', b'inline;')),
                ('document-normal', wire.replace(disposition, b'')),
            )
            for replay_binary, mode, response_wire in ((b, m, w) for b in (binary, native_binary) for m, w in variants):
                with self.subTest(binary=replay_binary.name, mode=mode), tempfile.TemporaryDirectory(dir=OUT) as folder:
                    response = Path(folder) / 'response.http'
                    response.write_bytes(response_wire)
                    result = subprocess.run([replay_binary, '-w', '640', '-h', '480', '-f', 'ram', '--test=browser',
                                             '--ciuki-resources=' + str(base / 'stage/system/netsurf'),
                                             '--ciuki-profile=' + folder, url],
                                            capture_output=True, text=True, timeout=90,
                                            env=dict(os.environ, CIUKI_TEST_REQUEST=request,
                                                     CIUKI_DOWNLOAD_DIRECTORY=folder,
                                                     CIUKI_DOWNLOAD_TEST=mode, CIUKI_DOWNLOAD_WIRE=str(response)))
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    if mode.startswith('document-'):
                        self.assertNotIn('download event=create', result.stderr)
                        self.assertFalse((Path(folder) / 'result.txt').exists())
                        self.assertFalse(list(Path(folder).glob('.netsurf-*')))
                        print(replay_binary.name + ': ' + result.stdout, end='')
                        continue
                    for event in ('create quota=268435456', 'complete bytes=1024', 'saved bytes=1024'):
                        self.assertIn('[netsurf] download event=' + event, result.stderr)
                    if replay_binary == native_binary:
                        self.assertIn('[host] MEDIA_GET_SPACE drive=2 status=OK', result.stderr)
                    saved = Path(folder) / 'result.txt'
                    self.assertEqual(saved.stat().st_size, case['disk']['files'][0]['size'])
                    self.assertEqual(hashlib.sha256(saved.read_bytes()).hexdigest(), case['disk']['files'][0]['sha256'])
                    self.assertFalse(list(Path(folder).glob('.netsurf-*')))
                    print(replay_binary.name + ': ' + result.stdout, end='')
            for mode in ('large', 'chunked', 'explicit-large', 'explicit-chunked', 'explicit-queued', 'empty', 'empty-chunked', 'empty-cancel', 'empty-chunked-cancel'):
                with self.subTest(mode=mode), tempfile.TemporaryDirectory(dir=OUT) as folder:
                    result = subprocess.run([binary, '-w', '640', '-h', '480', '-f', 'ram',
                                             '--ciuki-resources=' + str(base / 'stage/system/netsurf'),
                                             '--ciuki-profile=' + folder, 'http://fixture.test/dl/' + mode],
                                            capture_output=True, text=True, timeout=60,
                                            env=dict(os.environ, CIUKI_DOWNLOAD_DIRECTORY=folder, CIUKI_DOWNLOAD_TEST=mode))
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    saved = Path(folder) / 'result.txt'
                    if mode.endswith('-cancel'):
                        self.assertFalse(saved.exists())
                    else:
                        size = 0 if 'empty' in mode else 32 * 1024 * 1024
                        h = hashlib.sha256()
                        with saved.open('rb') as stream:
                            while piece := stream.read(16384):h.update(piece)
                        expected = hashlib.sha256()
                        for _ in range(size // 4096):expected.update(b'C' * 4096)
                        self.assertEqual((saved.stat().st_size, h.digest()), (size, expected.digest()))
                    self.assertIn('download event=create', result.stderr)
                    self.assertFalse(list(Path(folder).glob('.netsurf-*')))
                    print(result.stdout, end='')
            return
        if offline_callbacks:
            with tempfile.TemporaryDirectory(dir=OUT) as folder:
                page = Path(folder) / 'page.html'
                page.write_text('<!doctype html><title>Download callbacks</title><p>Ciuki</p>')
                result = subprocess.run([binary, '-w', '640', '-h', '480', '-f', 'ram',
                                         '--ciuki-resources=' + str(base / 'stage/system/netsurf'),
                                         '--ciuki-profile=' + folder, page.as_uri()], capture_output=True, text=True, timeout=45,
                                        env=dict(os.environ, CIUKI_DOWNLOAD_DIRECTORY=folder, CIUKI_DOWNLOAD_TEST='callbacks'))
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual((Path(folder) / 'result.txt').read_bytes(), b'Ciuki')
                self.assertIn('PASS real file-dialog default name, proxy username/cancel and Open payload after dialog close', result.stdout)
                # fx-dlcancel: the keyboard's stream (each make followed by its TEXT) through every key that opens a dialog.
                self.assertIn('PASS a key that opens or closes a dialog keeps its character out of the dialog\'s text field', result.stdout)
                self.assertIn('PASS drive-spelled Save with content readback', result.stdout)
                self.assertIn('PASS process teardown reaps cancelled copy', result.stdout)
                print(result.stdout, end='')
            return
        if os.environ.get('CIUKI_DOWNLOAD_LOCAL_FILE') == '1':
            for mode in ('small', 'duplicate', 'denied', 'cancel-save', 'cancel'):
                with self.subTest(mode=mode), tempfile.TemporaryDirectory(dir=OUT) as folder:
                    page = Path(folder) / 'payload.txt'
                    size = 1024 if mode != 'cancel' else 1024*1024
                    with page.open('wb') as stream:
                        left=size
                        while left:
                            piece=browser_download.BLOCK[:min(left,len(browser_download.BLOCK))]
                            stream.write(piece);left-=len(piece)
                    result = subprocess.run([binary, '-w', '640', '-h', '480', '-f', 'ram',
                                             '--ciuki-resources=' + str(base / 'stage/system/netsurf'),
                                             '--ciuki-profile=' + folder, page.as_uri()], capture_output=True, text=True, timeout=45,
                                            env=dict(os.environ, CIUKI_DOWNLOAD_DIRECTORY=folder, CIUKI_DOWNLOAD_TEST=mode))
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    saved=Path(folder)/'result.txt'
                    if mode in ('cancel', 'cancel-save'):self.assertFalse(saved.exists())
                    else:self.assertEqual(hashlib.sha256(saved.read_bytes()).hexdigest(),browser_download.digest(size))
                    print(result.stdout,end='')
            return
        fixture = https_fixture.FixtureServer(ROOT / 'tests/suites/fixtures/f6-browser').start()
        self.addCleanup(fixture.stop)
        for mode in ('small', 'large', 'chunked', 'explicit-large', 'explicit-chunked', 'empty', 'empty-chunked', 'empty-cancel', 'empty-chunked-cancel', 'duplicate', 'denied', 'cancel-save', 'cancel', 'truncated'):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory(dir=OUT) as folder:
                route = 'small' if mode == 'cancel-save' else mode.removeprefix('explicit-').removesuffix('-cancel')
                url = f'https://fixture.test:{fixture.https_port}/dl/{route}'
                result = subprocess.run([binary, '-w', '640', '-h', '480', '-f', 'ram', '--test=browser',
                                         '--ciuki-resources=' + str(base / 'stage/system/netsurf'),
                                         '--ciuki-profile=' + folder, url], capture_output=True, text=True, timeout=90,
                                        env=dict(os.environ, CIUKI_TEST_REQUEST='f6:browser run=12345678 url=https://fixture.test/dl/small',
                                                 CIUKI_DOWNLOAD_DIRECTORY=folder, CIUKI_DOWNLOAD_TEST=mode))
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn('PASS production download callbacks/dialogs', result.stdout)
                # Every mode starts from a real HTTPS fetch of the attachment.
                self.assertIn(f'fetch url=https://fixture.test/dl/{route} stage=response code=200', result.stderr)
                self.assertIn('download event=create', result.stderr)
                if mode == 'denied':
                    self.assertIn('download event=save-error errno=%d' % errno.EACCES, result.stderr)
                if mode == 'duplicate':
                    self.assertIn('download event=save-error errno=%d' % errno.EEXIST, result.stderr)
                saved = Path(folder) / 'result.txt'
                if mode in ('cancel', 'cancel-save', 'truncated', 'empty-cancel', 'empty-chunked-cancel'):
                    self.assertFalse(saved.exists())
                else:
                    size = browser_download.ROUTES[route]
                    h = hashlib.sha256()
                    with saved.open('rb') as stream:
                        while piece := stream.read(16384):h.update(piece)
                    self.assertEqual(saved.stat().st_size, size)
                    self.assertEqual(h.hexdigest(), browser_download.digest(size))
                self.assertFalse(list(Path(folder).glob('.netsurf-*')))
                print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
