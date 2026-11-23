"""Internet certificate management with the actual BearSSL/TLS consumers."""
# SPDX-License-Identifier: MIT
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
import importlib.util
import shutil
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[3]
BASE=ROOT/'build/external/netsurf-host'
import runpy
CRYPTO=runpy.run_path(str(ROOT/'apps/control/certificate_sources.py'))['CRYPTO']

def setUpModule():
    """fx-redsc: hold the shared NetSurf host-folder lock (sdk/netsurf/build.py,
    fx-redsb) for the whole module. Without it a parallel module's cache-miss
    rebuild deleted build/external/netsurf-host while this one linked against
    it (hostfull6 2026-11-23: missing prefix/lib/libbearssl.a)."""
    import importlib.util
    spec=importlib.util.spec_from_file_location('certificates_netsurf',ROOT/'sdk/netsurf/build.py')
    recipe=importlib.util.module_from_spec(spec);spec.loader.exec_module(recipe)
    recipe.build(host=True)


def fixtures(work,algorithm="ec"):
    def run(*args):subprocess.run(['openssl',*map(str,args)],check=True,capture_output=True)
    run('req','-x509','-newkey','ec','-pkeyopt','ec_paramgen_curve:P-256','-nodes','-sha256',
        '-keyout',work/'ca.key','-out',work/'ca.pem','-subj','/CN=Ciuki Test CA','-days','3650',
        '-addext','basicConstraints=critical,CA:TRUE','-addext','keyUsage=critical,keyCertSign,cRLSign')
    run('req','-new',*(['-newkey','rsa:2048'] if algorithm=='rsa' else ['-newkey','ec','-pkeyopt','ec_paramgen_curve:P-256']),'-nodes',
        '-keyout',work/'leaf.key','-out',work/'leaf.csr','-subj','/CN=fixture.example')
    (work/'leaf.ext').write_text('basicConstraints=critical,CA:FALSE\nkeyUsage=critical,digitalSignature\nsubjectAltName=DNS:fixture.example\n')
    run('x509','-req','-in',work/'leaf.csr','-CA',work/'ca.pem','-CAkey',work/'ca.key','-CAcreateserial',
        '-out',work/'leaf.der','-outform','DER','-days','365','-extfile',work/'leaf.ext')

class CertificateTests(unittest.TestCase):
    def test_toolkit(self):
        spec=importlib.util.spec_from_file_location('cert_completion',ROOT/'tests/host/desktop/test_control_completion.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        module.RECORD=os.environ.get('CIUKI_RECORD_CERT_GOLDENS')=='1'
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-cert-ui-',dir=parent) as directory:
            work=Path(directory);shutil.copyfile(ROOT/'tests/suites/fixtures/f6-browser/ca.pem',work/'ca.pem')
            with patch.dict(os.environ,CP_CERT_FIXTURE=str(work/'ca.pem')):
                module.ControlCompletionTests().harness('certificates','tests/host/desktop/certificates_control_test.c',
                    ['apps/control/certificates.c','src/kernel/lib/sha256.c',*CRYPTO],['-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'third_party/bearssl/src')])
    def test_secret_lifecycle_review_regression(self):
        spec=importlib.util.spec_from_file_location('cert_lifecycle_completion',ROOT/'tests/host/desktop/test_control_completion.py')
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-cert-lifecycle-',dir=parent) as directory:
            work=Path(directory);baseline=work/'app.c'
            source=(ROOT/'apps/control/app.c').read_text()
            needle='#include "certificates.inc"';self.assertEqual(source.count(needle),1)
            captured=ROOT/'tests/host/desktop/fixtures/certificates_lifecycle_review_baseline.inc'
            baseline.write_text(source.replace(needle,'#include "'+str(captured)+'"'))
            original_run=subprocess.run
            for case,marker in [('cancel','cancelled_certificate_chooser_erases_password'),('start','failed_certificate_callback_erases_password')]:
                executions=[]
                def run(command,*args,**kwargs):
                    command=[str(baseline) if str(value)==str(ROOT/'apps/control/app.c') else value for value in command]
                    result=original_run(command,*args,**kwargs)
                    if command and Path(command[0]).name=='certificates-lifecycle':executions.append(result)
                    return result
                with patch.dict(os.environ,CIUKI_CERT_LIFECYCLE_CASE=case),patch.object(subprocess,'run',side_effect=run):
                    with self.assertRaises(AssertionError):
                        module.ControlCompletionTests().harness('certificates-lifecycle','tests/host/desktop/certificates_control_test.c',
                            ['apps/control/certificates.c',*CRYPTO],['-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'third_party/bearssl/src')])
                self.assertEqual(len(executions),1);self.assertNotEqual(executions[0].returncode,0);self.assertIn(marker,executions[0].stderr)
                print('PASS exact review baseline:',marker)
            with patch.dict(os.environ,CIUKI_CERT_LIFECYCLE_CASE='all'):
                module.ControlCompletionTests().harness('certificates-lifecycle','tests/host/desktop/certificates_control_test.c',
                    ['apps/control/certificates.c',*CRYPTO],['-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'third_party/bearssl/src')])
    def test_secret_worker_start_review_regression(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        source=(ROOT/'apps/control/main.c').read_text();start=source.index('static int certificate_start(');end=source.index('\nstatic int certificate_result(',start)
        with tempfile.TemporaryDirectory(prefix='cp-cert-worker-',dir=parent) as directory:
            work=Path(directory)
            for name,body in [('baseline',(ROOT/'tests/host/desktop/fixtures/certificate_start_review_baseline.inc').read_text()),('current',source[start:end])]:
                (work/'certificate_start.inc').write_text(body+'\n');binary=work/name
                subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(work),
                    ROOT/'tests/host/desktop/certificate_start_failure_test.c','-o',binary],check=True)
                result=subprocess.run([binary],capture_output=True,text=True,env=os.environ)
                if name=='baseline':
                    self.assertNotEqual(result.returncode,0);self.assertIn('failed_certificate_worker_start_erases_password',result.stderr)
                    print('PASS exact review baseline: failed worker creation retains the copied password')
                else:
                    print(result.stdout,end='');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    def test_import_work_review_regression(self):
        import hashlib,hmac
        def tlv(tag,value):
            n=len(value);length=bytes([n]) if n<128 else bytes([128+(n.bit_length()+7)//8])+n.to_bytes((n.bit_length()+7)//8,'big')
            return bytes([tag])+length+value
        def sequence(*parts):return tlv(0x30,b''.join(parts))
        def oid(hexadecimal):return tlv(6,bytes.fromhex(hexadecimal))
        def bag(kind,value):return sequence(oid('2a864886f70d010c0a01'+format(kind,'02x')),tlv(0xa0,value))
        def content(value):return sequence(oid('2a864886f70d010701'),tlv(0xa0,tlv(4,value)))
        def get(value,offset=0):
            at=offset+2;n=value[offset+1]
            if n&128:
                size=n&127;n=int.from_bytes(value[at:at+size],'big');at+=size
            return value[at:at+n],at+n
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-import-work-',dir=parent) as directory:
            work=Path(directory);fixtures(work)
            def openssl(*args):return subprocess.run(['openssl',*map(str,args)],check=True,capture_output=True)
            openssl('x509','-inform','DER','-in',work/'leaf.der','-out',work/'leaf.pem')
            openssl('pkcs8','-topk8','-nocrypt','-in',work/'leaf.key','-outform','DER','-out',work/'plain.der')
            openssl('pkcs8','-topk8','-in',work/'leaf.key','-outform','DER','-out',work/'encrypted.der','-v2','aes-128-cbc','-iter','7','-passout','pass:pw')
            encrypted=(work/'encrypted.der').read_bytes();inside,_=get(encrypted);algorithm,_=get(inside);(work/'algorithm.bin').write_bytes(algorithm)
            first=bag(1,(work/'plain.der').read_bytes());second=bag(2,encrypted)
            (work/'duplicate.der').write_bytes(sequence(first,second));(work/'nested.der').write_bytes(sequence(first,bag(6,sequence(second))))
            auth=sequence(content(sequence(first)),content(sequence(second)));salt=b'budget-review'
            # RFC7292 AppendixB, one output block/one iteration for this test
            # container. OpenSSL independently verifies its generated MAC.
            password='pw'.encode('utf-16-be')+b'\0\0'
            repeated=lambda value:(value*((64+len(value)-1)//len(value)))[:64]
            key=hashlib.sha256(bytes([3])*64+repeated(salt)+repeated(password)).digest()
            digest=hmac.new(key,auth,hashlib.sha256).digest()
            mac=sequence(sequence(sequence(oid('608648016503040201'),tlv(5,b'')),tlv(4,digest)),tlv(4,salt),tlv(2,b'\1'))
            (work/'two-safes.p12').write_bytes(sequence(tlv(2,b'\3'),content(auth),mac))
            openssl('pkcs12','-info','-in',work/'two-safes.p12','-passin','pass:pw','-noout')
            openssl('pkcs12','-export','-in',work/'leaf.pem','-inkey',work/'leaf.key','-out',work/'million.p12','-passout','pass:pw',
                    '-iter','1000000','-keypbe','AES-256-CBC','-certpbe','AES-256-CBC','-macalg','sha256')
            failures=[]
            for version in ('baseline','current'):
                binary=work/version
                header=ROOT/'tests/host/desktop/fixtures/identity_budget_review/client_identity.h' if version=='baseline' else ROOT/'sdk/netsurf/port/client_identity.h'
                subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-DCIUKI_IDENTITY_SOURCE="'+str(header)+'"',
                    '-I'+str(ROOT/'sdk/netsurf/port'),'-I'+str(ROOT/'third_party/bearssl/inc'),
                    ROOT/'tests/host/desktop/identity_budget_test.c',BASE/'prefix/lib/libbearssl.a','-o',binary],check=True)
                modes=['cipher','duplicate','budget','crosssafe'] if version=='baseline' else ['cipher','duplicate','nested','budget','crosssafe','million']
                markers={'cipher':'malformed_cipher_rejected_before_kdf','duplicate':'duplicate_private_key_refused_before_kdf',
                         'budget':'aggregate_budget_refused_before_kdf','crosssafe':'authenticated_safes_share_duplicate_key_budget'}
                for mode in modes:
                    result=subprocess.run([binary,work,mode],capture_output=True,text=True,env=os.environ)
                    if version=='baseline':
                        self.assertNotEqual(result.returncode,0);self.assertIn(markers[mode],result.stderr);print('PASS exact review baseline:',mode)
                    else:
                        print(result.stdout,end='')
                        if result.returncode:failures.append((mode,result.stdout+result.stderr))
            self.assertEqual(failures,[],str(failures))
    def test_actual_mutual_tls(self):
        self.mutual_tls('ec')
    def test_actual_mutual_tls_rsa(self):
        self.mutual_tls('rsa')
    def mutual_tls(self,algorithm):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-mutual-tls-',dir=parent) as directory:
            work=Path(directory);fixtures(work,algorithm)
            subprocess.run(['openssl','x509','-inform','DER','-in',work/'leaf.der','-out',work/'server.pem'],check=True)
            (work/'identity.pem').write_bytes((work/'server.pem').read_bytes()+(work/'ca.pem').read_bytes()+(work/'leaf.key').read_bytes())
            (work/'wrong.pem').write_bytes((work/'server.pem').read_bytes()+(work/'ca.key').read_bytes())
            flags=['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(ROOT/'apps/control'),'-I'+str(ROOT/'third_party/bearssl/inc'),
                '-I'+str(ROOT/'sdk/netsurf/port'),'-I'+str(BASE/'source/netsurf/frontends/framebuffer/ciuki')]
            baseline=os.environ.get('CIUKI_CP_REVIEW_BASELINE')
            cert=ROOT/'apps/control/certificates.c'
            if baseline:
                base=Path(baseline)
                if os.environ.get('CIUKI_CP_BASELINE_PART')=='tls':flags+=['-DCP_TLS_SOURCE="'+str(base/'tls.c')+'"']
                else:cert=base/'certificates.c'
            subprocess.run([*flags,ROOT/'tests/host/desktop/client_identity_test.c',cert,BASE/'prefix/lib/libbearssl.a','-lssl','-lcrypto','-o',work/'test'],check=True)
            result=subprocess.run([work/'test',work],capture_output=True,text=True,env=os.environ)
            if baseline:
                self.assertNotEqual(result.returncode,0)
                self.assertIn('success==authenticated' if os.environ.get('CIUKI_CP_BASELINE_PART')=='tls' else '!cp_cert_run(root,&q,&view)',result.stderr)
                print('PASS review baseline fails new mutual-TLS assertion:',os.environ.get('CIUKI_CP_BASELINE_PART','store'))
            else:
                print(result.stdout,end='');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    def test_encrypted_identity_and_intermediate(self):
        self.encrypted_identity_and_intermediate('ec')
    def test_encrypted_identity_and_intermediate_rsa(self):
        self.encrypted_identity_and_intermediate('rsa')
    def encrypted_identity_and_intermediate(self,algorithm):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-identity-import-',dir=parent) as directory:
            work=Path(directory);fixtures(work,algorithm)
            def run(*args):subprocess.run(['openssl',*map(str,args)],check=True,capture_output=True)
            run('req','-new','-newkey','ec','-pkeyopt','ec_paramgen_curve:P-256','-nodes',
                '-keyout',work/'intermediate.key','-out',work/'intermediate.csr','-subj','/CN=Ciuki Intermediate')
            (work/'intermediate.ext').write_text('basicConstraints=critical,CA:TRUE,pathlen:0\nkeyUsage=critical,keyCertSign,cRLSign\n')
            run('x509','-req','-in',work/'intermediate.csr','-CA',work/'ca.pem','-CAkey',work/'ca.key',
                '-CAcreateserial','-out',work/'intermediate.pem','-days','365','-extfile',work/'intermediate.ext')
            run('req','-new','-newkey','ec','-pkeyopt','ec_paramgen_curve:P-256','-nodes',
                '-keyout',work/'impostor.key','-out',work/'impostor.csr','-subj','/CN=Ciuki Intermediate')
            run('x509','-req','-in',work/'impostor.csr','-CA',work/'ca.pem','-CAkey',work/'ca.key',
                '-CAcreateserial','-out',work/'impostor.pem','-days','365','-extfile',work/'intermediate.ext')
            run('x509','-req','-in',work/'leaf.csr','-CA',work/'intermediate.pem','-CAkey',work/'intermediate.key',
                '-CAcreateserial','-out',work/'server.pem','-days','365','-extfile',work/'leaf.ext')
            for name,prf in [('encrypted.pem','hmacWithSHA256'),('sha1-aes.pem','hmacWithSHA1')]:
                run('pkcs8','-topk8','-in',work/'leaf.key','-out',work/'enc.key','-v2','aes-256-cbc',
                    '-v2prf',prf,'-passout','pass:woof-secret')
                (work/name).write_bytes((work/'server.pem').read_bytes()+(work/'enc.key').read_bytes())
            for name,extra in [('modern.p12',[]),('legacy.p12',['-legacy']),
                               ('triple-des.p12',['-keypbe','PBE-SHA1-3DES','-certpbe','PBE-SHA1-3DES','-macalg','sha1'])]:
                run('pkcs12','-export','-in',work/'server.pem','-inkey',work/'leaf.key','-out',work/name,
                    '-passout','pass:woof-secret',*extra)
            (work/'unordered.pem').write_bytes((work/'ca.pem').read_bytes()+(work/'server.pem').read_bytes()+(work/'intermediate.pem').read_bytes()+(work/'leaf.key').read_bytes())
            tampered=bytearray((work/'modern.p12').read_bytes());tampered[len(tampered)//2]^=1;(work/'tampered.p12').write_bytes(tampered)
            flags=['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(ROOT/'apps/control'),'-I'+str(ROOT/'third_party/bearssl/inc'),'-I'+str(ROOT/'sdk/netsurf/port'),
                '-I'+str(BASE/'source/netsurf/frontends/framebuffer/ciuki')]
            baseline=os.environ.get('CIUKI_CP_IDENTITY_BASELINE');cert=ROOT/'apps/control/certificates.c'
            if baseline:
                if os.environ.get('CIUKI_CP_BASELINE_PART')=='tls':flags+=['-DCP_TLS_SOURCE="'+str(Path(baseline)/'tls.c')+'"']
                else:
                    cert=work/'baseline-certificates.c'
                    source=(Path(baseline)/'certificates.c').read_text()
                    for header in ['trust_store.h','client_identity.h']:
                        source=source.replace('../../sdk/netsurf/port/'+header,str(Path(baseline)/header))
                    cert.write_text(source)
            subprocess.run([*flags,ROOT/'tests/host/desktop/client_identity_import_test.c',cert,
                BASE/'prefix/lib/libbearssl.a','-lssl','-lcrypto','-o',work/'test'],check=True)
            result=subprocess.run([work/'test',work],capture_output=True,text=True,env=os.environ)
            if baseline:
                self.assertNotEqual(result.returncode,0)
                self.assertIn('success==authenticated' if os.environ.get('CIUKI_CP_BASELINE_PART')=='tls' else '!cp_cert_run(root,&q,&view)',result.stderr)
                print('PASS old-code encrypted identity / auxiliary chain regression:',os.environ.get('CIUKI_CP_BASELINE_PART','store'))
            else:
                print(result.stdout,end='');self.assertEqual(result.returncode,0,result.stdout+result.stderr)
    def test_actual_tls(self):
        parent=ROOT/'build/host';parent.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='cp-certs-',dir=parent) as directory:
            work=Path(directory);fixtures(work);binary=work/'test'
            original=work/'tls-original.c'
            # The regression baseline is TLS without personal roots. HEAD stops
            # being that baseline once fx-bc-cp is committed (integration
            # branches): name an older revision in CIUKI_CP_TLS_BASELINE then.
            revision=os.environ.get('CIUKI_CP_TLS_BASELINE','HEAD')
            original.write_bytes(subprocess.check_output(['git','show',revision+':sdk/netsurf/port/tls.c'],cwd=ROOT))
            baseline=original.read_bytes()!=(ROOT/'sdk/netsurf/port/tls.c').read_bytes()
            flags=['clang','-std=c17','-D_DEFAULT_SOURCE','-D_POSIX_C_SOURCE=200809L','-DCIUKI_HOST',
                '-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I'+str(ROOT/'apps/control'),'-I'+str(ROOT/'third_party/bearssl/inc'),
                '-I'+str(ROOT/'sdk/netsurf/port'),
                '-I'+str(BASE/'source/netsurf/frontends/framebuffer/ciuki'),
                str(ROOT/'tests/host/desktop/certificates_test.c'),str(ROOT/'apps/control/certificates.c'),
                str(BASE/'prefix/lib/libbearssl.a'),'-o',str(binary)]
            if baseline:
                subprocess.run([*flags,'-DCP_TLS_SOURCE="'+str(original)+'"'],check=True)
                result=subprocess.run([binary,work],capture_output=True,text=True,env=os.environ)
                self.assertNotEqual(result.returncode,0)
                self.assertIn('validate(tls,leaf,"fixture.example")==0',result.stderr)
                print('PASS baseline: original TLS ignores an imported personal root and fails the real verifier assertion')
            else:
                print('NOTE baseline: '+revision+' already carries this tls.c; set CIUKI_CP_TLS_BASELINE to a pre-fx-bc-cp revision')
            shutil.rmtree(work/'roots',ignore_errors=True)
            subprocess.run(flags,check=True)
            subprocess.run([binary,work],check=True,env=os.environ)

if __name__=='__main__':unittest.main()
