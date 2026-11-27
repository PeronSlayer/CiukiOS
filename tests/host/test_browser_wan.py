"""WAN operator evidence and candidate refusal wiring. Never starts QEMU."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/'scripts/test'))
import browser_wan as wan
import https_fixture as fixture
import run as runner
import acceptance
from evidence import Parser, EvidenceError


class WanEvidenceTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.urls = ['https://private-site.example/', 'http://second.example/']
        self.image = self.base/'candidate.img';self.image.write_bytes(b'candidate')
        self.ca = wan.digest(ROOT/'third_party/cacert/CACERT.PEM')
        self.data = wan.template(self.urls, wan.digest(self.image), self.ca)
        for row in self.data['observations']:
            row.update(observed_utc='2026-11-03T20:00:00Z', operator='operator', status='pass',
                       normal_boot=True, test_anchors=False, resolver_override=False, tls_proxy=False,
                       nic='i82559er' if row['environment']=='qemu-t23' else 'e100',
                       rtc_mode='utc', utc_offset_minutes=0, latency_ms=40,
                       http_status=200, final_scheme='https', tls='TLS1.2')
            for check in row['checks'].values():
                check.update(status='pass', detail='Observed on candidate; details in private capture')
            row['checks']['forms'] = {'status':'not_applicable', 'detail':'No form on this page'}
            for kind in ('serial','screen','disk-log'):
                path=self.base/(kind+str(row['site'])+row['environment'])
                path.write_bytes(b'normal boot evidence')
                row['artifacts'].append({'kind':kind,'path':path.name,'sha256':wan.digest(path)})

    def evaluate(self, data=None):
        return wan.evaluate(self.urls, data or self.data, wan.digest(self.image), self.ca, self.base)

    def test_complete_operator_evidence_and_private_summary(self):
        self.assertTrue(all(r['outcome']=='pass' for r in self.evaluate()))
        sites=self.base/'sites.json';sites.write_text(json.dumps(self.urls))
        proof=self.base/'proof.json';proof.write_text(json.dumps(self.data))
        row=wan.acceptance_row(self.image, {'CIUKI_WAN_SITES':str(sites),'CIUKI_WAN_EVIDENCE':str(proof)})
        self.assertEqual(row['outcome'],'pass')
        self.assertNotIn('private-site',json.dumps(row))
        self.assertNotIn(str(self.base),json.dumps(row))
        self.assertEqual(acceptance.verdict([row])[0],'ACCEPTED')

    def test_missing_duplicate_changed_or_fixture_evidence_is_not_pass(self):
        incomplete=wan.template(self.urls,wan.digest(self.image),self.ca)
        self.assertTrue(all(r['outcome']=='not_run' for r in self.evaluate(incomplete)))
        self.assertEqual(wan.acceptance_row(self.image,{})['outcome'],'not_run')
        missing=copy.deepcopy(self.data);missing['observations'].pop()
        self.assertIn('not_run',[r['outcome'] for r in self.evaluate(missing)])
        duplicate=copy.deepcopy(self.data);duplicate['observations'].append(duplicate['observations'][0])
        with self.assertRaises(ValueError):self.evaluate(duplicate)
        for key in ('image_sha256','production_ca_sha256','sites_sha256'):
            changed=copy.deepcopy(self.data);changed[key]='0'*64
            with self.subTest(key=key),self.assertRaises(ValueError):self.evaluate(changed)
        path=self.base/self.data['observations'][0]['artifacts'][0]['path']
        path.write_text('CIUKI_TEST probe=browser fixture.test')
        self.assertEqual(self.evaluate()[0]['outcome'],'fail')
        self.data['observations'][0]['artifacts'][0]['sha256']=wan.digest(path)
        self.assertIn('fixture serial',self.evaluate()[0]['reason'])

    def test_every_check_is_required_and_limitations_block(self):
        for name in wan.CHECKS:
            data=copy.deepcopy(self.data);data['observations'][0]['checks'][name]={'status':'fail','detail':'observed failure'}
            with self.subTest(check=name):self.assertEqual(self.evaluate(data)[0]['outcome'],'fail')
        for field,value in [('normal_boot',False),('test_anchors',True),('resolver_override',True),
                            ('tls_proxy',True),('operator',''),('rtc_mode',''),('latency_ms',None),
                            ('utc_offset_minutes',60),('http_status',403),('tls','TLS1.3'),('final_scheme','http')]:
            data=copy.deepcopy(self.data);data['observations'][0][field]=value
            with self.subTest(field=field):self.assertEqual(self.evaluate(data)[0]['outcome'],'fail')
        data=copy.deepcopy(self.data)
        data['observations'][0].update(status='limited',limitations=[{'kind':'tls','detail':'Server requires a protocol not offered by candidate'}])
        report=self.evaluate(data)[0]
        self.assertEqual((report['outcome'],report['limitation_kinds']),('fail',['tls']))

    def test_prepare_never_overwrites_and_never_runs_a_guest(self):
        sites=self.base/'sites.json';sites.write_text(json.dumps(self.urls))
        output=self.base/'proof.json'
        args=['prepare','--sites',str(sites),'--image',str(self.image),'--evidence',str(output)]
        with patch.object(subprocess,'Popen',side_effect=AssertionError('guest forbidden')):
            self.assertEqual(wan.main(args),0)
            with self.assertRaises(FileExistsError):wan.main(args)
        self.assertEqual(output.stat().st_mode & 0o777,0o600)
        for urls in ([],['https://fixture.test/'],['https://user:password@example.com/'],['file:///x']):
            sites.write_text(json.dumps(urls))
            with self.subTest(urls=urls),self.assertRaises(ValueError):wan.sites(sites)

    def test_candidate_qemu_gate_does_not_claim_physical_qualification(self):
        for row in self.data['observations']:
            if row['environment']=='t23':row['status']='not_run'
        qemu=wan.evaluate(self.urls,self.data,wan.digest(self.image),self.ca,self.base,('qemu-t23',))
        self.assertTrue(all(r['outcome']=='pass' for r in qemu))
        self.assertEqual({r['outcome'] for r in self.evaluate()},{'pass','not_run'})


class CertificateCandidateTests(unittest.TestCase):
    def setUp(self):
        self.cases=[c for c in runner.load_suite('acc-t23')['cases'] if 'browser_certificate' in c]

    def test_candidate_matrix_uses_native_fetcher_and_strict_predicates(self):
        self.assertEqual({c['browser_certificate'] for c in self.cases},set(fixture.CERTIFICATE_MODES))
        suite=runner.load_suite('acc-t23')
        self.assertTrue(suite['browser_wan']['required'])
        profile=json.loads((ROOT/'tests/profiles/qemu-t23.json').read_text())
        for case in self.cases:
            fixture.validate_certificate_case(case)
            args,request=runner.qemu_args('qemu-test',profile,{**case,'_browser_ports':(40080,40443)},'12345678',Path('overlay'),Path('bios'))
            self.assertIn('i82559er,netdev=ciuknet0,mac=52:54:00:12:34:56,romfile=',args)
            self.assertLessEqual(len(request),64)
            page=next(p for p in case['expected']['predicates'] if p['where'].get('case')=='page')
            if case['browser_certificate']!='trusted':
                self.assertEqual(page['fields']['bytes'],{'eq':0})
                self.assertEqual(page['fields']['status'],{'eq':0})
                self.assertEqual(page['fields']['url'],'about:query/fetcherror')
            bad=copy.deepcopy(case);bad['selector']='f6:browser run={run_id} url=http://fixture.test/page'
            with self.assertRaises(ValueError):fixture.validate_certificate_case(bad)

    def test_transmission_observations_fail_closed(self):
        for mode in fixture.CERTIFICATE_MODES:
            records=[] if mode in ('bad-clock','entropy-unready') else [{'connection':True,'scheme':'https'}]
            if mode=='trusted':records.append({'method':'GET'})
            result={'outcome':'pass','browser_fixture':{'requests':records,'observations_complete':True}}
            fixture.certificate_refusal_report(result,mode)
            self.assertEqual(result['outcome'],'pass')
            if mode!='trusted':
                records.append({'method':'GET','path':'/page'})
                fixture.certificate_refusal_report(result,mode)
                self.assertEqual(result['outcome'],'fail')
            result={'outcome':'pass','browser_fixture':{'requests':records,'observations_complete':False}}
            fixture.certificate_refusal_report(result,mode)
            self.assertEqual(result['outcome'],'fail')

    def test_negative_predicates_reject_body_success_or_wrong_verdict(self):
        def parse(case, changes):
            rows=[{'event':'BEGIN'}]
            for predicate in case['expected']['predicates']:
                row=dict(predicate['where'])
                row.update({k:next(iter(v.values())) if isinstance(v,dict) else v
                            for k,v in predicate.get('fields',{}).items()})
                if row.get('case')=='page':row.update(changes)
                rows.append(row)
            rows.append({'event':'END','status':'PASS'})
            parser=Parser('12345678','browser')
            for seq,row in enumerate(rows,1):
                fields=' '.join('%s=%s'%(k,v) for k,v in row.items())
                parser.feed(('CIUKI_TEST v=1 run=12345678 seq=%06d probe=browser '%seq+fields).encode())
            parser.check(case['expected'])
        for case in self.cases:
            parse(case,{})
            if case['browser_certificate']=='trusted':continue
            for changes in ({'bytes':1},{'status':200},{'tls':'ok'},
                            {'url':'https://fixture.test/page'}):
                with self.subTest(case=case['id'],changes=changes),self.assertRaises(EvidenceError):parse(case,changes)

    def test_malformed_flight_is_bounded_and_contains_truncated_der(self):
        class Wire:
            def __init__(self,hello):self.hello=hello;self.sent=b''
            def recv(self,n):part=self.hello[:n];self.hello=self.hello[n:];return part
            def sendall(self,data):self.sent+=data
        wire=Wire(b'\x16\x03\x03\x00\x04\x01\x00\x00\x00')
        fixture.malformed_chain(wire)
        self.assertLess(len(wire.sent),128)
        self.assertEqual(wire.sent[-4:],b'\x30\x03\x02\x01')
        for hello in (b'',b'\x16\x03\x03\xff\xff',b'\x17\x03\x03\x00\x04xxxx'):
            with self.subTest(hello=hello),self.assertRaises(OSError):fixture.malformed_chain(Wire(hello))



if __name__=='__main__':unittest.main()
