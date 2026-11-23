"""fx-mail round 2: the Mail and News message view (netsurf --mail-view).

Real NetSurf (the isolated host build, ram frontend) renders an HTML message
served over the hosted-view store protocol (sdk/win32/help/help_bridge.h):
mid: is the message, cid: its inline image (RFC 2392). The view must run no
script, fetch nothing remote (a local HTTP listener must see no connection),
read no local file, report the blocked content once (CIUKI_HELP_BLOCKED) and
hand an automatic navigation to the host (CIUKI_HELP_OPEN) instead of
following it. Build the host browser first; this test never builds it.
"""
# SPDX-License-Identifier: MIT
import array
import os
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
FETCH, BODY, BLOCKED, OPEN = 1, 2, 6, 7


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
    def serve(self, resources, *extra):
        binary = BROWSER / "stage/Programs/netsurf"
        self.assertTrue(binary.is_file(), "build the host browser first: python3 sdk/netsurf/build.py --host")
        parent = ROOT / "build/host"; parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(prefix="mail-view-", dir=parent) as directory:
            out = Path(directory)
            server, client = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
            server.settimeout(0.2)
            stop = threading.Event(); errors = []; requested = []; notices = []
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
                    "--ciuki-resources=" + str(BROWSER / "stage/system/netsurf"), "--ciuki-capture=" + str(capture),
                    "--mail-view", "--help-store-fd=" + str(client.fileno()), *extra, "mid:fixture"],
                    pass_fds=(client.fileno(),), capture_output=True, text=True, timeout=60)
            finally:
                client.close(); stop.set(); thread.join(timeout=3); server.close()
            self.assertFalse(thread.is_alive())
            self.assertEqual(errors, [], str(errors))
            self.assertEqual(completed.returncode, 0, completed.stdout + completed.stderr)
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


if __name__ == "__main__":
    unittest.main()
