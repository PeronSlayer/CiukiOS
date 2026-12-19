"""Local-only authenticated HTTPS double for the report form; no mail/config.

The production hostname remains the TLS reference identity. Only QEMU's
restricted guestfwd reaches this listener; the disposable guest HOSTS file and
profile trust store provide routing/trust without changing the collector.
"""
# SPDX-License-Identifier: MIT
import email.parser
import email.policy
import datetime
import hashlib
import http.server
import io
from pathlib import Path
import re
import ssl
import subprocess
import runner_lifetime as lifetime
import threading
import zipfile
import zlib

MAX_ZIP = 32 * 1024**2
MAX_REQUEST = 36 * 1024**2
CODE = 'C10C2026'
FIELDS = {'log', 'client', 'version', 'lang', 'description'}


def zip_members(data):
    """Independent bounded CRC/decompression oracle, including duplicate names."""
    if not 22 <= len(data) <= MAX_ZIP or data[:4] != b'PK\x03\x04':
        raise ValueError('not_zip')
    with zipfile.ZipFile(io.BytesIO(data)) as archive:
        entries = archive.infolist()
        names = [e.filename for e in entries]
        if not 1 <= len(entries) <= 10000 or len(set(n.upper() for n in names)) != len(names):
            raise ValueError('duplicate or excessive ZIP members')
        if (sum(e.file_size for e in entries) > 64 * 1024**2 or
                any(e.file_size > 16 * 1024**2 or e.flag_bits & 1 or e.is_dir() or
                    not re.fullmatch(r'[A-Za-z0-9_./-]{1,96}', e.filename) or
                    e.filename.startswith('/') or '..' in e.filename.split('/') for e in entries)):
            raise ValueError('unsafe ZIP member or expansion limit')
        # read() verifies each CRC and raises on truncated/overlapping data.
        result = {e.filename.upper(): archive.read(e) for e in entries}
    if 'MANIFEST.TXT' not in result:
        raise ValueError('not_ciukilog')
    return result


def multipart(path, headers, body):
    """Validate the public upload.php contract, never accept a honeypot field."""
    if path not in ('/report/upload.php?client=ciukios&lang=en',
                    '/report/upload.php?client=ciukios&lang=it'):
        raise ValueError('request path')
    if headers.get('Host') != 'ciukios.com' or len(body) > MAX_REQUEST:
        raise ValueError('Host or request limit')
    content_type = headers.get('Content-Type', '')
    if not content_type.startswith('multipart/form-data;') or '\r' in content_type or '\n' in content_type:
        raise ValueError('multipart Content-Type')
    message = email.parser.BytesParser(policy=email.policy.default).parsebytes(
        ('Content-Type: ' + content_type + '\r\nMIME-Version: 1.0\r\n\r\n').encode('ascii') + body)
    if not message.is_multipart() or message.defects:
        raise ValueError('multipart framing')
    parts = {}
    for part in message.iter_parts():
        name = part.get_param('name', header='Content-Disposition')
        if name in parts or name not in FIELDS or part.defects or part.get_content_disposition() != 'form-data':
            raise ValueError('multipart field names')
        parts[name] = part
    if not FIELDS - {'description'} <= set(parts) <= FIELDS:
        raise ValueError('missing multipart field')
    upload = parts['log']
    if upload.get_filename() != 'CIUKILOG.ZIP' or upload.get_content_type() != 'application/zip':
        raise ValueError('file field')
    text = {name: part.get_payload(decode=True).decode('utf-8') for name, part in parts.items() if name != 'log'}
    if (text['client'] != 'ciukios' or text['lang'] not in ('en', 'it') or
            not path.endswith('lang=' + text['lang']) or not 1 <= len(text['version']) <= 100 or
            len(text.get('description', '')) > 4000):
        raise ValueError('text fields')
    data = upload.get_payload(decode=True)
    zip_members(data)
    return data, text


def certificates(directory):
    """Fresh synthetic keys, never production keys; only the CA DER enters USB."""
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True)
    def run(*args):
        lifetime.run(['openssl', *map(str, args)], check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.PIPE, timeout=30)
    # Valid from a day ago, as public CAs backdate notBefore: the guest reads the RTC as local time (the
    # Windows convention) while QEMU's RTC defaults to UTC, so a certificate made "now" is an hour or two
    # in the guest's future and the client's date check answers verdict=clock.
    now = datetime.datetime.now(datetime.timezone.utc).replace(microsecond=0)
    valid = ('-not_before', (now - datetime.timedelta(days=1)).strftime('%Y%m%d%H%M%SZ'),
             '-not_after', (now + datetime.timedelta(days=7)).strftime('%Y%m%d%H%M%SZ'))
    run('req', '-x509', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes',
        '-sha256', *valid, '-subj', '/CN=Ciuki ISO local fixture CA',
        '-addext', 'basicConstraints=critical,CA:TRUE', '-addext', 'keyUsage=critical,keyCertSign,cRLSign',
        '-addext', 'subjectKeyIdentifier=hash', '-addext', 'authorityKeyIdentifier=keyid:always',
        '-keyout', directory / 'ca.key', '-out', directory / 'ca.pem')
    run('req', '-new', '-newkey', 'ec', '-pkeyopt', 'ec_paramgen_curve:P-256', '-nodes',
        '-subj', '/CN=ciukios.com', '-keyout', directory / 'leaf.key', '-out', directory / 'leaf.csr')
    extension = directory / 'leaf.ext'
    extension.write_text('basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\n'
                         'subjectKeyIdentifier=hash\nauthorityKeyIdentifier=keyid:always\n'
                         'extendedKeyUsage=serverAuth\nsubjectAltName=DNS:ciukios.com\n')
    run('x509', '-req', '-in', directory / 'leaf.csr', '-CA', directory / 'ca.pem',
        '-CAkey', directory / 'ca.key', '-CAcreateserial', *valid, '-sha256',
        '-extfile', extension, '-out', directory / 'leaf.pem')
    run('x509', '-in', directory / 'ca.pem', '-outform', 'DER', '-out', directory / 'FIXTURE.CER')
    return hashlib.sha256((directory / 'FIXTURE.CER').read_bytes()).hexdigest()


class Server:
    """One loopback listener per boot; all requests (even refused) are evidence."""
    def __init__(self, directory, certs):
        self.directory = Path(directory)
        self.requests = []
        self.connection_attempts = 0
        owner = self

        class HTTPServer(http.server.ThreadingHTTPServer):
            def get_request(self):
                # Count failed handshakes as traffic too: an unchecked box
                # must not even open TLS, rather than merely omit a POST.
                owner.connection_attempts += 1
                sock, address = super().get_request()
                sock.settimeout(20)
                try:
                    return context.wrap_socket(sock, server_side=True), address
                except BaseException:
                    sock.close()
                    raise

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                row = {'status': 'fail'}
                owner.requests.append(row)
                code, reply = 400, b'ERR not_ciukilog\n'
                try:
                    self.connection.settimeout(20)
                    if self.headers.get('Transfer-Encoding') or len(self.headers.get_all('Content-Length', [])) != 1:
                        raise ValueError('Content-Length required')
                    length = int(self.headers['Content-Length'])
                    if not 0 < length <= MAX_REQUEST:
                        raise ValueError('request limit')
                    body = self.rfile.read(length)
                    if len(body) != length:
                        raise ValueError('truncated request')
                    data, fields = multipart(self.path, self.headers, body)
                    target = owner.directory / ('upload-%d.zip' % len(owner.requests))
                    target.write_bytes(data)
                    row.update(status='pass', sha256=hashlib.sha256(data).hexdigest(),
                               bytes=len(data), fields=fields, path=target.name, code=CODE)
                    code, reply = 200, ('OK ' + CODE + '\n').encode('ascii')
                except (OSError, ValueError, zipfile.BadZipFile, RuntimeError, zlib.error) as error:
                    row['error'] = str(error)
                self.send_response(code)
                self.send_header('Content-Type', 'text/plain; charset=US-ASCII')
                self.send_header('Content-Length', str(len(reply)))
                self.end_headers()
                self.wfile.write(reply)

            def log_message(self, *_):
                pass

            def do_GET(self):
                owner.requests.append({'status': 'fail', 'error': 'unexpected HTTP method'})
                self.send_error(405)

            do_PUT = do_GET
            do_HEAD = do_GET
            do_DELETE = do_GET

        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_2
        context.load_cert_chain(Path(certs) / 'leaf.pem', Path(certs) / 'leaf.key')
        self.httpd = HTTPServer(('127.0.0.1', 0), Handler)
        self.httpd.daemon_threads = False
        self.httpd.timeout = .2
        # get_request bounds handshakes before spawning a request thread;
        # accepted sockets retain the same bounded request-read timeout.
        self.port = self.httpd.server_port
        self.thread = threading.Thread(target=self.httpd.serve_forever, kwargs={'poll_interval': .1}, daemon=True)

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.httpd.shutdown()
        self.httpd.server_close()
        self.thread.join(timeout=25)
        if self.thread.is_alive():
            raise RuntimeError('HTTPS fixture did not stop')
