"""fx-netsurf2 browser integration; fixtures only, sequential host execution."""
import importlib.util
import os
from pathlib import Path
import re
import socket
import ssl
import subprocess
import tempfile
import threading
import unittest

ROOT = Path(__file__).resolve().parents[3]
BASE = ROOT / 'build/external/netsurf-host'
OUT = ROOT / 'build/host/netsurf2'


class BrowserGaps(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        spec = importlib.util.spec_from_file_location('netsurf2_recipe', ROOT / 'sdk/netsurf/build.py')
        cls.recipe = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(cls.recipe)
        cls.recipe.build(host=True)
        OUT.mkdir(parents=True, exist_ok=True)

    def browser(self, page, *args, binary=None):
        return subprocess.run([str(binary or BASE / 'stage/Programs/netsurf'), '-w', '640', '-h', '480', '-f', 'ram',
            '--ciuki-resources=' + str(BASE / 'stage/system/netsurf'),
            '--ciuki-capture=' + str(OUT / 'capture.xrgb'), *map(str, args), page],
            capture_output=True, text=True, timeout=45)

    def test_native_window_policy_and_auth_prompt(self):
        source = BASE / 'source/netsurf'
        objects = [p for p in sorted((source / 'build/Linux-framebuffer').glob('*.o'))
                   if p.name != 'frontends_framebuffer_ciuki_chrome.o']
        self.assertTrue(objects)
        self.assertFalse(any(p.name.endswith('_chrome.o') for p in objects))
        binary = OUT / 'browser-windows'
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-DCIUKI_HOST',
            '-DCIUKI_NETSURF', '-Dnsframebuffer', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-I' + str(ROOT), '-I' + str(BASE / 'native-headers'), '-I' + str(BASE / 'prefix/include'),
            '-I' + str(source), '-I' + str(source / 'include'), '-I' + str(source / 'frontends'),
            '-I' + str(source / 'content/handlers'), '-I' + str(source / 'frontends/framebuffer/ciuki'),
            '-include', str(ROOT / 'sdk/netsurf/port/host_network.h'),
            str(ROOT / 'tests/host/netsurf/netsurf2_browser_test.c'), *map(str, objects),
            '-L' + str(BASE / 'prefix/lib'), '-Wl,--start-group',
            *[str(p) for p in sorted((BASE / 'prefix/lib').glob('*.a')) if p.name != 'libnsfb.a'],
            '-Wl,--end-group', '-Wl,--whole-archive', '-lnsfb', '-Wl,--no-whole-archive', '-ldeskui', '-lm', '-pthread',
            '-Wl,--wrap=main,--wrap=nsfb_event,--wrap=du3_request', '-o', str(binary)], check=True)
        page = OUT / 'windows.html'
        page.write_text('<!doctype html><title>Window fixture</title>'
                        '<button id="open-window" type="button" style="display:block;width:200px;height:40px" '
                        'onclick="window.open(\'https://target.example/clicked\',\'\',\'width=400,height=300\')">Open window</button>'
                        '<p>Opener retained</p>'
                        '<form method="post" target="_blank" action="https://target.example/submit">'
                        '<input name="dog" value="Ciuki"><input name="value" value="one two"></form>'
                        '<script>window.open("https://popup.example/onload","","width=400,height=300");'
                        'document.getElementById("open-window").onclick=function(){'
                        'window.open("https://target.example/clicked","","width=400,height=300");};</script>')
        with tempfile.TemporaryDirectory(dir=OUT) as profile:
            result = self.browser(page.as_uri(), '--ciuki-profile=' + profile, binary=binary)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-netsurf2 real browser', result.stdout)
        self.assertNotIn('open sesame', result.stderr)
        self.assertNotIn('QWxhZGRpbjpvcGVuIHNlc2FtZQ', result.stderr)
        print(result.stdout, end='')

    def test_named_windows_across_processes(self):
        """fx-bc-nw5: target names and window.open(url, name) reach a browser
        window of another process through the profile's window registry; the
        returned WindowProxy acts on it (old code: a new window every time
        and window.open returned null)."""
        source = BASE / 'source/netsurf'
        objects = [p for p in sorted((source / 'build/Linux-framebuffer').glob('*.o'))
                   if p.name != 'frontends_framebuffer_ciuki_chrome.o']
        binary = OUT / 'browser-named-windows'
        subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-DCIUKI_HOST',
            '-DCIUKI_NETSURF', '-Dnsframebuffer', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
            '-I' + str(ROOT), '-I' + str(BASE / 'native-headers'), '-I' + str(BASE / 'prefix/include'),
            '-I' + str(source), '-I' + str(source / 'include'), '-I' + str(source / 'frontends'),
            '-I' + str(source / 'content/handlers'), '-I' + str(source / 'frontends/framebuffer/ciuki'),
            '-include', str(ROOT / 'sdk/netsurf/port/host_network.h'),
            str(ROOT / 'tests/host/netsurf/nw5_windows_test.c'), *map(str, objects),
            '-L' + str(BASE / 'prefix/lib'), '-Wl,--start-group',
            *[str(p) for p in sorted((BASE / 'prefix/lib').glob('*.a')) if p.name != 'libnsfb.a'],
            '-Wl,--end-group', '-Wl,--whole-archive', '-lnsfb', '-Wl,--no-whole-archive', '-ldeskui', '-lm', '-pthread',
            '-Wl,--wrap=main,--wrap=nsfb_event,--wrap=du3_request', '-o', str(binary)], check=True)
        page = OUT / 'named-windows.html'
        button = '<button id="{0}" type="button" style="display:block;width:200px;height:24px">{0}</button>'
        page.write_text('<!doctype html><title>Named windows</title>'
            '<form method="post" action="https://target.example/form"><input name="dog" value="Ciuki"></form>'
            + ''.join(button.format(n) for n in ('use_reports', 'peek_reports', 'check_closed', 'open_script', 'open_tab', 'open_quiet', 'rename', 'counter')) +
            '<script>var keep=null;'
            'function use_reports(){var w=window.open("https://target.example/x","reports");'
            'var s=(w&&!w.closed)?"proxy":"null";s+=" "+w.name;w.location="https://target.example/y";w.focus();w.close();'
            'keep=w;window.name=s+(w.closed?" closed":" open");}'
            'function peek_reports(){var w=window.open("","reports");window.name="peek "+w.name;}'
            'function check_closed(){window.name="closed "+keep.closed;}'
            'function open_script(){var t=window.open("/tool.html","tool","width=300,height=200");window.name=t?"script window":"null";}'
            'function open_tab(){var t=window.open("about:blank","jstab");window.name=t?("tab "+t.name+(t.closed?" closed":" open")):"null";}'
            'function open_quiet(){var t=window.open("about:blank","quiet","noopener");window.name=t===null?"quiet null":"quiet proxy";}'
            'function rename(){window.name="renamed";}'
            'var clicks=0;function counter(){clicks++;window.name="clicks "+clicks;}'
            'var ids=["use_reports","peek_reports","check_closed","open_script","open_tab","open_quiet","rename","counter"];'
            'for(var i=0;i<ids.length;i++)document.getElementById(ids[i].replace("_","-")).onclick=window[ids[i]];</script>')
        html = page.read_text().replace('id="use_reports"', 'id="use-reports"').replace('id="peek_reports"', 'id="peek-reports"')
        html = html.replace('id="check_closed"', 'id="check-closed"').replace('id="open_script"', 'id="open-script"')
        html = html.replace('id="open_tab"', 'id="open-tab"').replace('id="open_quiet"', 'id="open-quiet"')
        page.write_text(html)
        with tempfile.TemporaryDirectory(dir=OUT) as profile:
            result = self.browser(page.as_uri(), '--ciuki-profile=' + profile, binary=binary)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('PASS fx-bc-nw5 named windows', result.stdout)
        print(result.stdout, end='')

    def test_print_media_full_document(self):
        page = OUT / 'long-print.html'
        (OUT / 'print-only.css').write_text('.sheet{border-left:8px solid #00ff00}')
        page.write_text('<!doctype html><title>Print fixture</title><style>'
            'body{margin:0;background:white}.sheet{height:240px;background:red}'
            '@media print{.sheet{background:blue}.screen{display:none}}'
            '@media screen{.print{display:none}}</style>'
            '<link rel="stylesheet" media="print" href="print-only.css">'
            '<div class="screen" style="height:2000px;background:red">Screen only</div>'
            + '<div class="print sheet">Print page</div>' * 3)
        sink = OUT / 'document.ps'
        result = self.browser(page.as_uri(), '--ciuki-print-sink=' + str(sink))
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('NetSurf print sink: result=0', result.stderr)
        output = sink.read_text()
        pages = re.findall(r'^%%Page: (\d+) \d+$', output, re.M)
        self.assertEqual(pages, ['1', '2', '3'], result.stderr)
        pixels = [row[i:i+6] for row in output.splitlines() if re.fullmatch('[0-9a-f]{720}', row)
                  for i in range(0, len(row), 6)]
        self.assertGreater(pixels.count('0000ff'), 50000)
        self.assertGreater(pixels.count('00ff00'), 2000)
        self.assertEqual(pixels.count('ff0000'), 0)
        print('PASS real NetSurf DOM snapshot, print CSS selection and three complete PS pages')

    def test_https_connect_fixture(self):
        from tests.host.netsurf.test_network import certificates
        with tempfile.TemporaryDirectory(dir=OUT) as directory:
            folder = Path(directory)
            certificates(folder)
            with (OUT / 'proxy-anchors.h').open('w') as out:
                subprocess.run([str(BASE / 'ca-generator'), str(folder / 'ca.pem')], stdout=out, check=True)
            client = OUT / 'proxy-client'
            subprocess.run(['clang', '-std=c17', '-D_POSIX_C_SOURCE=200809L', '-D_DEFAULT_SOURCE', '-DCIUKI_HOST',
                '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                '-include', str(ROOT / 'sdk/netsurf/port/host_network.h'), '-I' + str(ROOT), '-I' + str(OUT),
                '-I' + str(BASE / 'prefix/include'), '-I' + str(BASE / 'native-headers'),
                '-I' + str(BASE / 'source/netsurf/frontends/framebuffer/ciuki'),
                str(ROOT / 'tests/host/netsurf/proxy_fixture_client.c'),
                *[str(ROOT / ('sdk/netsurf/port/' + name + '.c')) for name in ('http', 'net', 'tls', 'dns')],
                str(BASE / 'prefix/lib/libbearssl.a'), str(BASE / 'prefix/lib/libz.a'), '-pthread',
                '-Wl,--wrap=socket,--wrap=connect,--wrap=getsockopt,--wrap=send,--wrap=recv', '-o', str(client)], check=True)
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_2
            context.load_cert_chain(folder / 'valid.pem', folder / 'valid.key')
            for mode in ('challenge', 'authenticated'):
                with self.subTest(mode=mode):
                    endpoint, peer = socket.socketpair()
                    failures = []

                    def proxy():
                        try:
                            with peer:
                                peer.setblocking(True)
                                request = b''
                                while not request.endswith(b'\r\n\r\n'):
                                    part = os.read(peer.fileno(), 1)
                                    assert part, 'client closed before CONNECT headers'
                                    request += part
                                    assert len(request) < 4096
                                assert request.startswith(b'CONNECT fixture.example:443 HTTP/1.1\r\n')
                                if mode == 'challenge':
                                    assert b'Proxy-Authorization:' not in request
                                    os.write(peer.fileno(), b'HTTP/1.1 407 Proxy Authentication Required\r\nProxy-Authenticate: Basic realm="fixture"\r\nContent-Length: 0\r\n\r\n')
                                    return
                                assert b'Proxy-Authorization: Basic QWxhZGRpbjpvcGVuIHNlc2FtZQ==\r\n' in request
                                response = b'HTTP/1.1 200 Connection Established\r\n\r\n'
                                for offset in range(0, len(response), 3):
                                    os.write(peer.fileno(), response[offset:offset + 3])
                                incoming, outgoing = ssl.MemoryBIO(), ssl.MemoryBIO()
                                tls = context.wrap_bio(incoming, outgoing, server_side=True)

                                def drain():
                                    while outgoing.pending:
                                        pending = outgoing.read()
                                        while pending:
                                            pending = pending[os.write(peer.fileno(), pending):]

                                def pull():
                                    drain()
                                    part = os.read(peer.fileno(), 16384)
                                    assert part, 'client closed TLS stream'
                                    incoming.write(part)

                                while True:
                                    try:
                                        tls.do_handshake()
                                        drain()
                                        break
                                    except ssl.SSLWantReadError:
                                        pull()
                                origin = b''
                                while not origin.endswith(b'\r\n\r\n'):
                                    try:
                                        origin += tls.read(1)
                                        assert len(origin) < 32768
                                    except ssl.SSLWantReadError:
                                        pull()
                                assert origin.startswith(b'GET /secure?fixture=1 HTTP/1.1\r\nHost: fixture.example\r\n')
                                assert b'Proxy-Authorization' not in origin and b'Aladdin' not in origin
                                tls.write(b'HTTP/1.1 200 OK\r\nContent-Length: 5\r\nConnection: close\r\n\r\nCiuki')
                                drain()
                        except BaseException as exc:
                            failures.append(exc)

                    worker = threading.Thread(target=proxy)
                    worker.start()
                    result = subprocess.run([client, '3128', mode], capture_output=True, text=True, timeout=20,
                        pass_fds=(endpoint.fileno(),), env={**os.environ, 'CIUKI_PROXY_FD': str(endpoint.fileno())})
                    endpoint.close()
                    worker.join(15)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertFalse(worker.is_alive())
                    self.assertFalse(failures, failures)
                    self.assertNotIn('open sesame', result.stderr)
                    self.assertNotIn('QWxhZGRpbjpvcGVuIHNlc2FtZQ', result.stderr)
                    print(result.stdout, end='')


if __name__ == '__main__':
    unittest.main()
