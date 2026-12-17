"""fx-mail round 2: the Mail and News message view (netsurf --mail-view).

Real NetSurf (the isolated host build, ram frontend) renders an HTML message
served over the hosted-view store protocol (sdk/win32/help/help_bridge.h):
mid: is the message, cid: its inline image (RFC 2392). The view must run no
script, fetch nothing remote (a local HTTP listener must see no connection),
read no local file, report the blocked content once (CIUKI_HELP_BLOCKED) and
hand an automatic navigation to the host (CIUKI_HELP_OPEN) instead of
following it. Build the host browser first; this test never builds it.

fx-mail round 3: Content-Location references (RFC 2557): the URIs the host
lists (CIUKI_HELP_PARTS, sent before anything else on the store channel) are
fetched from the host even when they are http(s), relative references resolve
against the document URI (an http one, or thismessage:/), and an http(s) URI
the message does not carry stays blocked. Each run prints the view's peak
resident memory (decision D9 asks for the child's footprint).

fx-mail round 4 (lead decision D12): the message is shown at its own
thismessage: URI; the HTML part's Content-Location only travels as the base of
its relative references (CIUKI_HELP_BASE, "<document URI> <base>"), is never
fetched as the document, keeps a fragment of itself inside the message and
gives way to a <base> element in the document.
"""
# SPDX-License-Identifier: MIT
import array
import os
import resource
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import threading
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[3]
BROWSER = ROOT / "build/external/netsurf-host"
MAGIC = 0x48575031
FETCH, BODY, BLOCKED, OPEN, PARTS, BASE = 1, 2, 6, 7, 8, 9


def png(rgb):
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 1, 1, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(b"\0" + bytes(rgb))) + chunk(b"IEND", b""))


class Listener:
    """A local HTTP server that counts connections; the view must never connect."""
    def __init__(self):
        self.sock = socket.socket(); self.sock.bind(("127.0.0.1", 0)); self.sock.listen(8); self.sock.settimeout(0.2)
        self.port = self.sock.getsockname()[1]; self.connections = 0; self.stop = threading.Event()
        self.thread = threading.Thread(target=self.run, daemon=True); self.thread.start()

    def run(self):
        while not self.stop.is_set():
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            self.connections += 1
            conn.close()

    def close(self):
        self.stop.set(); self.thread.join(timeout=3); self.sock.close()


class MailViewTests(unittest.TestCase):
    def serve(self, resources, *extra, parts=None, base=None, start="mid:fixture"):
        binary = BROWSER / "stage/Programs/netsurf"
        self.assertTrue(binary.is_file(), "build the host browser first: python3 sdk/netsurf/build.py --host")
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="mail-view-", dir=parent) as directory:
            out = Path(directory)
            # NetSurf opens its own default.css by realpath, and the mail view
            # reads only below the resource root it was given. CiukiOS has no
            # symbolic links, so both spell one path there; a build tree
            # reached through a link must be spelled the same way here, or the
            # base stylesheet is refused and no page ever completes.
            resource_root = (BROWSER / "stage/system/netsurf").resolve(strict=True)
            server, client = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
            self.addCleanup(server.close)
            self.addCleanup(client.close)
            server.settimeout(0.2)
            stop = threading.Event(); errors = []; requested = []; notices = []
            def message(op, token, text):
                data = text.encode() + b"\0"
                assert len(data) <= 236
                packet = bytearray(288); payload = struct.pack("<5I", MAGIC, op, token, len(data), 0) + data
                struct.pack_into("<II", packet, 0, len(payload), 0); packet[32:32 + len(payload)] = payload
                return bytes(packet)
            for index, text in enumerate(parts or []):              # round 3: the list precedes everything
                server.send(message(PARTS, 100 + index, text))
                if index == 0 and base:                             # round 4: BASE after the empty PARTS, as Mail sends it
                    server.send(message(BASE, 99, start + " " + base))
            def serve():
                state = {}
                try:
                    while not stop.is_set():
                        try:
                            raw = server.recv(288)
                        except socket.timeout:
                            continue
                        if not raw:
                            break
                        self.assertEqual(len(raw), 288)
                        length, count = struct.unpack_from("<II", raw)
                        self.assertEqual(count, 0)
                        magic, op, token, total, offset = struct.unpack_from("<5I", raw, 32)
                        self.assertEqual(magic, MAGIC); self.assertIn(op, (FETCH, BLOCKED, OPEN))
                        text = state.setdefault(op, bytearray())
                        if not offset:
                            text.clear()
                        self.assertEqual(offset, len(text))
                        text += raw[52:32 + length]
                        if len(text) != total:
                            continue
                        self.assertEqual(text[-1], 0)
                        url = text[:-1].decode("utf-8")
                        if op != FETCH:
                            notices.append((op, url)); continue
                        requested.append(url)
                        data, mime = resources.get(url, (b"", "application/octet-stream"))
                        payload = struct.pack("<7I", MAGIC, BODY, token, 0, 0, int(not data), len(data)) + mime.encode() + b"\0"
                        response = bytearray(288); struct.pack_into("<II", response, 0, len(payload), int(bool(data)))
                        response[32:32 + len(payload)] = payload
                        if data:
                            fd = os.memfd_create("mail-view-fixture", 0)
                            try:
                                os.write(fd, data)
                                server.sendmsg([response], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [fd]))])
                            finally:
                                os.close(fd)
                        else:
                            server.send(response)
                except BaseException as error:
                    errors.append(error)
            thread = threading.Thread(target=serve, daemon=True); thread.start()
            capture = out / "page.xrgb"
            try:
                completed = subprocess.run(["nice", "-n", "19", binary, "-w", "320", "-h", "200", "-f", "ram",
                    "--ciuki-resources=" + str(resource_root), "--ciuki-capture=" + str(capture),
                    "--mail-view", "--help-store-fd=" + str(client.fileno()), *extra, start],
                    pass_fds=(client.fileno(),), capture_output=True, text=True, timeout=60)
            except subprocess.TimeoutExpired as error:
                # Keep the deadline, but expose FETCH/BODY progress and the
                # child's diagnostics (their last 4 KB) instead of an opaque
                # subprocess timeout.
                self.fail(f"mail view exceeded 60 seconds; requested={requested!r} "
                          f"notices={notices!r} server_errors={errors!r}; "
                          f"stdout={(error.stdout or '')[-4096:]!r}; stderr={(error.stderr or '')[-4096:]!r}")
            finally:
                client.close(); stop.set(); thread.join(timeout=3); server.close()
            self.assertFalse(thread.is_alive())
            self.assertEqual(errors, [], str(errors))
            self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
            peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
            print(f"mail view peak resident memory so far: {peak} KiB (host build, 320x200)")
            raw = capture.read_bytes(); self.assertEqual(len(raw), 320 * 200 * 4)
            pixel = lambda x, y: struct.unpack_from("<I", raw, (y * 320 + x) * 4)[0] & 0xffffff
            return completed, requested, notices, pixel

    def test_message_html_without_script_remote_or_local_fetches(self):
        listener = Listener()
        try:
            remote = f"http://127.0.0.1:{listener.port}"
            html = ("<html><head><title>Mail view acceptance</title>"
                    f'<style>@import url("{remote}/fonts.css");html,body{{margin:0;padding:0;background:#123456}}'
                    "#js{position:absolute;left:80px;top:10px;width:16px;height:16px;background:#00ff00}"
                    "img{position:absolute;top:10px;width:16px;height:16px}</style>"
                    f'<link rel="stylesheet" href="{remote}/remote.css"></head><body>'
                    '<img src="cid:logo.123@fixture.test" style="left:10px">'
                    f'<img src="{remote}/beacon.png?id=reader" style="left:40px">'
                    '<img src="file:///etc/hostname" style="left:120px">'
                    '<div id="js"></div>'
                    "<script>document.getElementById('js').style.background='#ff0000';"
                    "document.body.style.background='#ff00ff'</script></body></html>").encode()
            completed, requested, notices, pixel = self.serve({
                "mid:fixture": (html, "text/html; charset=utf-8"),
                "cid:logo.123@fixture.test": (png((255, 0, 0)), "image/png")})
        finally:
            listener.close()
        self.assertIn("NetSurf local title: Mail view acceptance", completed.stderr)
        self.assertEqual(requested, ["mid:fixture", "cid:logo.123@fixture.test"])
        self.assertEqual(listener.connections, 0)                   # no web beacon, no remote style sheet
        self.assertEqual(pixel(14, 14), 0xff0000)                   # the inline cid: image
        self.assertEqual(pixel(88, 18), 0x00ff00)                   # the script did not run
        self.assertEqual(pixel(200, 100), 0x123456)                 # no script, no remote CSS
        blocked = [url for op, url in notices if op == BLOCKED]
        self.assertEqual(len(blocked), 1, notices)                  # reported once per message
        self.assertTrue(blocked[0].startswith(remote) or blocked[0].startswith("file:"), blocked)
        self.assertFalse([url for op, url in notices if op == OPEN])
        print("PASS mail view: cid image, no script, no remote or file fetch, one blocked-content report")

    def test_navigation_goes_to_the_host(self):
        html = (b'<html><head><title>Refresh</title><meta http-equiv="refresh" content="0;url=https://example.test/landing">'
                b"<style>body{margin:0;background:#224466}</style></head><body>x</body></html>")
        completed, requested, notices, pixel = self.serve({"mid:fixture": (html, "text/html; charset=utf-8")},
                                                          "--ciuki-capture-wait=1500")
        self.assertEqual(requested, ["mid:fixture"])
        self.assertIn((OPEN, "https://example.test/landing"), notices)
        self.assertFalse([url for op, url in notices if op == BLOCKED])   # a navigation is not blocked content
        self.assertEqual(pixel(300, 100), 0x224466)                 # the message stays in the view
        print("PASS mail view: a navigation is handed to the host, the message stays")

    def test_content_location_parts_come_from_the_message(self):
        listener = Listener()
        document = "thismessage:/ciuki-mail-1"
        try:
            base = f"http://127.0.0.1:{listener.port}/news/"
            html = ("<html><head><title>Located</title><style>html,body{margin:0;padding:0;background:#203040}"
                    "img{position:absolute;top:10px;width:16px;height:16px}</style></head><body>"
                    '<img src="img/logo.png" style="left:10px">'
                    '<img src="../shared/badge.png" style="left:40px">'
                    '<img src="img/not-in-the-message.png" style="left:70px">'
                    "</body></html>").encode()
            completed, requested, notices, pixel = self.serve({
                document: (html, "text/html; charset=utf-8"),
                base + "index.html": (b"<html><head><title>Site</title></head></html>", "text/html; charset=utf-8"),
                base + "img/logo.png": (png((0, 255, 0)), "image/png"),
                f"http://127.0.0.1:{listener.port}/shared/badge.png": (png((0, 0, 255)), "image/png")},
                parts=["", document, base + "img/logo.png", f"http://127.0.0.1:{listener.port}/shared/badge.png"],
                base=base + "index.html", start=document)
        finally:
            listener.close()
        self.assertIn("NetSurf local title: Located", completed.stderr)
        # D12: the document is fetched at its thismessage: URI only, never at its location.
        self.assertEqual(sorted(requested), sorted([document, base + "img/logo.png", f"http://127.0.0.1:{listener.port}/shared/badge.png"]))
        self.assertEqual(listener.connections, 0)                   # the listed URIs came from the host, the other stayed blocked
        self.assertEqual(pixel(14, 14), 0x00ff00)                   # img/logo.png, relative to the message's base
        self.assertEqual(pixel(44, 14), 0x0000ff)                   # ../shared/badge.png
        self.assertEqual(pixel(74, 14), 0x203040)                   # not in the message: not loaded
        blocked = [url for op, url in notices if op == BLOCKED]
        self.assertEqual(blocked, [base + "img/not-in-the-message.png"])
        print("PASS mail view: Content-Location parts served by the host, an unlisted URI blocked, "
              "the message shown at its thismessage: URI (D12)")

    def test_base_fragment_stays_in_the_message(self):
        """D12: a fragment of the message's base is a place in the message: no fetch, nothing opened.
        Any other address of the base's site is handed to the host like every navigation."""
        listener = Listener()
        document = "thismessage:/ciuki-mail-2"
        try:
            base = f"http://127.0.0.1:{listener.port}/news/index.html"
            html = (b'<html><head><title>Fragment</title><meta http-equiv="refresh" content="0;url=#later">'
                    b"<style>html,body{margin:0;background:#305070}</style></head><body><p id=later>x</p></body></html>")
            completed, requested, notices, pixel = self.serve({document: (html, "text/html; charset=utf-8")},
                "--ciuki-capture-wait=1500", parts=["", document], base=base, start=document)
            other = (b'<html><head><title>Away</title><meta http-equiv="refresh" content="0;url=other.html">'
                     b"<style>html,body{margin:0;background:#305070}</style></head><body>x</body></html>")
            away, away_requested, away_notices, _ = self.serve({document: (other, "text/html; charset=utf-8")},
                "--ciuki-capture-wait=1500", parts=["", document], base=base, start=document)
        finally:
            listener.close()
        self.assertEqual(listener.connections, 0)
        self.assertEqual(requested, [document])
        self.assertEqual([n for n in notices if n[0] in (OPEN, BLOCKED)], [])   # stayed in the message
        self.assertEqual(pixel(300, 100), 0x305070)
        self.assertEqual(away_requested, [document])
        self.assertIn((OPEN, f"http://127.0.0.1:{listener.port}/news/other.html"), away_notices)
        print("PASS mail view: a fragment of the base stays in the message, another page goes to the host (D12)")

    def test_base_element_in_the_document_wins(self):
        """RFC 2557 section 5 (a): a base inside the content comes before the part's Content-Location."""
        listener = Listener()
        document = "thismessage:/ciuki-mail-3"
        try:
            inner = f"http://127.0.0.1:{listener.port}/inner/"
            html = (f'<html><head><title>Inner</title><base href="{inner}">'
                    "<style>html,body{margin:0;padding:0;background:#102030}"
                    'img{position:absolute;top:10px;left:10px;width:16px;height:16px}</style></head><body>'
                    '<img src="a.png"></body></html>').encode()
            completed, requested, notices, pixel = self.serve({
                document: (html, "text/html; charset=utf-8"),
                inner + "a.png": (png((255, 0, 255)), "image/png")},
                parts=["", document, inner + "a.png", f"http://127.0.0.1:{listener.port}/outer/a.png"],
                base=f"http://127.0.0.1:{listener.port}/outer/index.html", start=document)
        finally:
            listener.close()
        self.assertIn("NetSurf local title: Inner", completed.stderr)
        self.assertEqual(requested, [document, inner + "a.png"])
        self.assertEqual(listener.connections, 0)
        self.assertEqual(pixel(14, 14), 0xff00ff)
        print("PASS mail view: a <base> element in the message replaces the Content-Location base")

    def test_relative_references_without_a_base_use_thismessage(self):
        html = ("<html><head><title>Bare</title><style>html,body{margin:0;padding:0;background:#102030}"
                "img{position:absolute;top:10px;left:10px;width:16px;height:16px}</style></head><body>"
                '<img src="pics/a.png"></body></html>').encode()
        completed, requested, notices, pixel = self.serve({
            "thismessage:/ciuki-mail-1": (html, "text/html; charset=utf-8"),
            "thismessage:/pics/a.png": (png((255, 255, 0)), "image/png")},
            parts=["", "thismessage:/ciuki-mail-1", "thismessage:/pics/a.png"], start="thismessage:/ciuki-mail-1")
        self.assertIn("NetSurf local title: Bare", completed.stderr)
        self.assertEqual(requested, ["thismessage:/ciuki-mail-1", "thismessage:/pics/a.png"])
        self.assertEqual(pixel(14, 14), 0xffff00)
        self.assertFalse([url for op, url in notices if op == BLOCKED])
        print("PASS mail view: thismessage: base (RFC 2557 section 5)")


if __name__ == "__main__":
    unittest.main()
