"""Native TLS boundary proof of the runner's bounded malformed flight."""
import subprocess
from pathlib import Path
import sys
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT/'scripts/test'))
import https_fixture as fixture
from tests.host.netsurf.test_network import recipe


class CertificateFlightTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        recipe().build(host=True)

    def test_native_verifier_rejects_the_runner_flight(self):
        class Wire:
            hello=b'\x16\x03\x03\x00\x04\x01\x00\x00\x00'
            sent=b''
            def recv(self,n):part=self.hello[:n];self.hello=self.hello[n:];return part
            def sendall(self,data):self.sent+=data
        wire=Wire();fixture.malformed_chain(wire)
        base=ROOT/'build/external/netsurf-host'
        out=ROOT/'build/host/browser-wan';out.mkdir(parents=True,exist_ok=True)
        flight=out/'malformed.bin';flight.write_bytes(wire.sent)
        binary=out/'certificate-flight'
        subprocess.run(['clang','-std=c17','-D_DEFAULT_SOURCE','-DCIUKI_HOST','-O1','-Wall','-Wextra','-Werror',
                        '-I'+str(ROOT),'-I'+str(base/'prefix/include'),
                        '-I'+str(base/'source/netsurf/frontends/framebuffer/ciuki'),
                        str(ROOT/'tests/host/netsurf/certificate_flight_test.c'),
                        str(base/'prefix/lib/libbearssl.a'),'-o',str(binary)],check=True)
        result=subprocess.run([str(binary),str(flight)],capture_output=True,text=True,timeout=10)
        self.assertEqual(result.returncode,0,result.stdout+result.stderr)
        self.assertIn('PASS malformed runner flight',result.stdout)


if __name__ == "__main__":unittest.main()
