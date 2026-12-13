"""Real Setup normal boot: canonical ISO, disposable blank disk and Welcome pixels.

Uses the canonical runner's scope, serial collector, deadlines and teardown.
No test selector, system-image overlay, build or optical-driver substitution.
"""
# SPDX-License-Identifier: MIT
import base64
import hashlib
import json
from functools import lru_cache
from pathlib import Path

from evidence import EvidenceError
import resources as res

KIND = 'setup-cd-real'
SIZE = 4096 * 1024**2
ISO = 'build/f0/ciukios-setup.iso'
REFERENCE = 'tests/suites/fixtures/setup-welcome.json'


def validate_case(case):
    allowed={'id','kind','probe','profile','timeout','iso','blank_disk_bytes','test_request',
             'boot_menu','expected','_run_id','_prune_keep','attempt'}
    extra=set(case)-allowed
    if extra:raise res.Refusal('real Setup refuses case keys: '+', '.join(sorted(extra)))
    if (case.get('kind') != KIND or case.get('probe') != KIND or case.get('iso') != ISO or
            case.get('blank_disk_bytes') != SIZE or case.get('test_request') is not None or
            any(k in case for k in ('selector', 'selector_source', 'fixtures', 'patches', 'fault', 'actions', 'boots'))):
        raise res.Refusal('real Setup requires the canonical ISO, blank 4 GiB disk and no test request or mutations')
    if case.get('boot_menu') != {'wait_serial':'SELECT_READY', 'key':'N'}:
        raise res.Refusal('real Setup must select normal N boot at SELECT_READY')
    expected = case.get('expected', {})
    if not isinstance(expected,dict) or set(expected)-{'serial_contains','serial_absent','screen','disks_unchanged','settle_seconds'}:
        raise res.Refusal('invalid real Setup evidence specification')
    for key in ('serial_contains','serial_absent'):
        if not isinstance(expected.get(key),list) or not all(isinstance(s,str) and s and s.isascii() for s in expected[key]):
            raise res.Refusal('real Setup serial assertions must be nonempty ASCII text')
    if (expected.get('screen') != {'reference':REFERENCE} or expected.get('disks_unchanged') != [0] or
            type(expected.get('settle_seconds')) not in (int,float) or not 0 < expected['settle_seconds'] <= 60 or
            type(case.get('timeout')) is not int or case['timeout'] <= expected['settle_seconds'] or
            '[setup] mode=interactive answers=none hardware=supported' not in expected.get('serial_contains',[]) or
            '[setup] status=stopped' not in expected.get('serial_absent',[])):
        raise res.Refusal('real Setup requires interactive serial, Welcome pixels and unchanged disk checks')
    return KIND


def optical_args(case, root):
    # Separate frontend pins the boot optical device to secondary master.
    name=str((Path(root)/case['iso']).resolve()).replace(',', ',,')
    return ['-boot','order=d', '-drive',f'file={name},format=raw,if=none,id=setup-iso,readonly=on,media=cdrom',
            '-device','ide-cd,drive=setup-iso,bus=ide.1,unit=0']


@lru_cache(maxsize=4)
def zero_sha(size):
    digest=hashlib.sha256();block=bytes(1024**2)
    while size:
        count=min(size,len(block));digest.update(block[:count]);size-=count
    return digest.hexdigest()


def verify_disk(host, overlay, directory, size, qemu_img, sha):
    # Map only after verified teardown. Fully zero extents prove the logical
    # bytes without a 4 GiB image copy/export. Otherwise hash the read-only
    # logical view, so an actual write has its exact digest in the evidence.
    mapped=host.checker([qemu_img,'map','--output=json','-f','qcow2',str(overlay)],directory)
    if mapped['returncode']:raise EvidenceError('Setup blank disk map failed')
    entries=json.loads(mapped['output']);offset=0;zero=True
    if not isinstance(entries,list):raise EvidenceError('invalid Setup disk map')
    for entry in entries:
        length=entry.get('length')
        if entry.get('start') != offset or type(length) is not int or length<=0:
            raise EvidenceError('incomplete Setup disk map')
        offset+=length;zero=zero and entry.get('zero') is True
    if offset != size:raise EvidenceError('Setup disk map size differs from fixture')
    before=zero_sha(size)
    if zero:after=before
    else:
        with host.export_readonly(overlay,directory,0,size) as target:after=sha(target)
    return {'index':0,'virtual_size':size,'sha256_before':before,'sha256_after':after,
            'unchanged':before==after,'method':'zero extent map' if zero else 'read-only logical SHA-256',
            'map':entries}


class Parser:
    """The normal-boot collector protocol, judged on real Setup serial only."""
    def __init__(self,run_id,probe,expected):
        self.run_id=run_id;self.probe=probe;self.expected=expected
        self.records=[];self.milestones={};self.failure=None;self.terminal=None
        self.not_run_subcases=[];self.lines=0;self.clock=None
        self.seen=set();self.menu_ready=False;self.menu_sent=False
    def feed(self,raw):
        self.lines+=1;text=raw.rstrip(b'\r\n').decode('ascii','backslashreplace')
        self.menu_ready |= 'SELECT_READY' in text
        negative=next((s for s in [*self.expected['serial_absent'],'CIUKI_TEST ', '[PANIC]'] if s.lower() in text.lower()),None)
        hits=[s for s in self.expected['serial_contains'] if s in text]
        if not hits and not negative and 'SELECT_SOURCE=menu' not in text:return None
        self.seen.update(hits)
        row={'event':'NEGATIVE' if negative else 'MILESTONE','name':negative or 'setup',
             'serial_line':self.lines,'text':text[:400],
             'host_elapsed_seconds':round(self.clock(),3) if self.clock else 0}
        self.records.append(row)
        if negative and self.failure is None:self.failure=row
        if 'SELECT_SOURCE=menu' in text:self.milestones['loader_source']=row
        return row
    def select_menu(self,qmp):
        if self.menu_ready and not self.menu_sent:
            qmp.command('send-key',{'keys':[{'type':'qcode','data':'n'}], 'hold-time':100})
            self.menu_sent=True
    @property
    def desktop_seen(self):return self.menu_sent and len(self.seen)==len(self.expected['serial_contains'])
    def failure_reason(self):return 'Setup normal boot: '+self.failure['text']
    def check(self,expected=None):
        if self.failure:raise EvidenceError(self.failure_reason())
        missing=set(self.expected['serial_contains'])-self.seen
        if missing or not self.menu_sent:raise EvidenceError('Setup missing normal boot evidence: '+repr(sorted(missing)))
        return True
    def summary(self):return {'normal_menu_sent':self.menu_sent,'serial_required':self.expected['serial_contains'],
                              'serial_matched':sorted(self.seen),'ciuki_test_records':0}


def screen_mask(width,height,pixels,box):
    x,y,w,h=box;dx=(width-640)//2;dy=(height-480)//2
    return bytes(int(max(pixels[3*((dy+y+j)*width+dx+x+i):3*((dy+y+j)*width+dx+x+i)+3])<96) for j in range(h) for i in range(w))


def observe_screen(path,spec,root,read_ppm):
    width,height,pixels=read_ppm(path)
    reference=json.loads((Path(root)/spec['reference']).read_text())
    result={'artifact':Path(path).name,'width':width,'height':height,'heuristic':'setup-welcome-text-mask-1',
            'reference_sha256':hashlib.sha256((Path(root)/spec['reference']).read_bytes()).hexdigest(),
            'text':reference['text'],'failures':[]}
    if not 640<=width<=2048 or not 480<=height<=2048:
        result['failures'].append('Setup design geometry');return result
    actual=screen_mask(width,height,pixels,reference['box'])
    expected=base64.b64decode(reference['mask'])
    if len(actual)!=len(expected) or sum(expected)<50:raise EvidenceError('invalid Welcome text reference')
    mismatch=sum(a!=b for a,b in zip(actual,expected))/len(expected)
    result['mismatch_fraction']=mismatch
    if mismatch>0.005:result['failures'].append('Welcome heading text')
    return result
