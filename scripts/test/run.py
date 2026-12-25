#!/usr/bin/env python3
"""Canonical-image F0/F1 runner. Python standard library only; never builds images."""
import argparse
import errno
from datetime import datetime, timezone
import hashlib
import json
import os
import re
import struct
from contextlib import contextmanager
from pathlib import Path
import secrets
import select
import shutil
import signal
import subprocess
import sys
import time
import wave

sys.path.insert(0,str(Path(__file__).resolve().parent))
from evidence import Parser as EvidenceParser, ApplicationCapture, EvidenceError, EvidenceNotRun, f2_metadata
from evidence import Parser as RecordParser
from loader_model import selector as base_selector, F1_PROBES
from qmp import QMP, writes
import resources as res
import runner_lifetime as lifetime
import fat_fixtures
import iso_fixtures
import ntfs_fixtures
import dos_fixtures
import dos_titles
import win32_fixtures
import win32_play
import win32_runner
import win32_inventory
import https_fixture
import browser_wan
import acceptance
import acceptance_selftest
import dos_games
import quiesce
import setup_cd
import setup_install
import iso_selftest
import fault_arm
import fixture_lineage
from mount_fixtures import place_marker, WriteGate, classify_crash_checker, check_crash_files, check_recovered_fixture
# fx-hostprereq: scripts/release_gates.py selects the host-sweep record (acceptance
# already puts scripts/ on sys.path; appended here so no sibling shadows a module).
if str(Path(__file__).resolve().parents[1]) not in sys.path: sys.path.append(str(Path(__file__).resolve().parents[1]))
import release_gates

ROOT=Path(__file__).resolve().parents[2]
REGRESSION_SUITES = ('f0-smoke','f0-core','f0-panic','f0-runner',
                     'f1-input','f1-storage','f1-fat32','f1-safe')
F2_SUITES = ('f2-process','f2-runtime','f2-desktop','f2-app')


class Parser(EvidenceParser):
    """Accept supervisor captures with offsets scoped to (PID, stream).

    f2-09's generic live framing uses one cumulative offset. The production
    supervisor instead sends each console's bounded head/tail, after its byte
    count, complete-stream scan and digest. A discarded middle is legal only
    when the controller explicitly declared that capture truncated.
    """
    def __init__(self, run_id, probe):
        super().__init__(run_id, probe)
        self.bounded_captures = {}
        # F2-13 checker compatibility; keys and capture metadata mirror the
        # supervisor's byte PID/stream identities.
        self.captures = {}
        self.report_bytes = bytearray()
        self.report_offsets = {}

    def _check_captures(self):
        for capture in self.bounded_captures.values():
            # F2-13's parser fixtures exercise framing without a supervisor
            # END descriptor; production app-gate records always provide all.
            if 'final_ok' not in capture:
                continue
            if capture['next'] != capture['bytes'] or 'sha256' not in capture or 'final_ok' not in capture:
                raise EvidenceError('captured stream size/digest incomplete')
            if not capture['truncated']:
                if capture['digest'].hexdigest() != capture['sha256']:
                    raise EvidenceError('captured stream size/digest mismatch')
                if capture['scan'].final_success_indication != bool(capture['final_ok']) or capture['scan'].assertion_indications != capture['assertion_failures']:
                    raise EvidenceError('supervisor console scan mismatch')

    def capture_result(self):
        return [{'pid':pid, 'stream':stream,
                 **{k:c[k] for k in ('bytes','truncated','sha256','final_ok','assertion_failures') if k in c},
                 'retained_bytes':c['retained']}
                for (pid,stream),c in self.bounded_captures.items()]

    def capture_result(self):
        return [{'pid':pid, 'stream':stream,
                 **{k:c[k] for k in ('bytes','truncated','sha256','final_ok','assertion_failures') if k in c},
                 'retained_bytes':c['retained']}
                for (pid,stream),c in self.bounded_captures.items()]

    def feed(self, raw):
        # Generic f2-09 records keep their existing cumulative-offset parser.
        if self.probe not in ('app-gate','libc-smoke'):
            return super().feed(raw)
        line = raw.removesuffix(b'\n').removesuffix(b'\r')
        if b' group=app ' in line:
            try:
                fields = dict(token.split(b'=',1) for token in line.split(b' ')[1:])
                pid, stream = fields[b'pid'].decode('ascii'), fields[b'stream'].decode('ascii')
                if not re.fullmatch(rb'[0-9]+',fields[b'offset']):raise ValueError()
                offset = int(fields[b'offset']); data = bytes.fromhex(fields[b'data_hex'].decode('ascii'))
                if stream == 'report':
                    if offset != self.report_offsets.get(pid,0):raise ValueError()
                    self.report_offsets[pid] = offset + len(data)
                else:
                    capture = self.bounded_captures[(pid,stream)]
                    if offset != capture['next']:
                        if not (capture['truncated'] and capture['next'] == 1024 and offset == capture['bytes']-1024):raise ValueError()
                    if offset+len(data)>capture['bytes']:raise ValueError()
                    capture['next'] = offset+len(data); capture['retained'] += len(data)
                    if capture['retained']>2048:raise ValueError()
                    capture['end'] = capture['next']; capture['data'].extend(data)
                    capture['digest'].update(data); capture['scan'].feed(data)
                if stream == 'report': self.report_bytes.extend(data)
            except (KeyError, ValueError, UnicodeError) as error:
                raise EvidenceError('invalid captured stream offset/range') from error
            # The base parser still validates every framing field and length;
            # its aggregate digest describes delivered bytes, not the omitted
            # console middle. The full guest digests are retained separately.
            packed = re.sub(rb' offset=[0-9]+',b' offset='+str(self.application.total_bytes).encode(),line,count=1)
            return super().feed(packed)
        record = super().feed(raw)
        if record is None:return record
        group = record.get('group')
        if group in ('capture','capture_scan','capture_digest'):
            try:
                pid, stream = record['pid'], record['stream']; key = (pid,stream)
                if not re.fullmatch('[0-9]+',pid) or stream not in ('stdout','stderr'):raise ValueError()
                if group == 'capture':
                    size, truncated = int(record['bytes']), int(record['truncated'])
                    if key in self.bounded_captures or size<0 or truncated != int(size>2048):raise ValueError()
                    self.bounded_captures[key] = {'bytes':size, 'truncated':bool(truncated), 'next':0,
                                                 'retained':0, 'digest':hashlib.sha256(),
                                                 'scan':ApplicationCapture(retention=32),
                                                 'size':size, 'end':0, 'data':bytearray(), 'verified':False}
                    self.captures[(pid.encode(),stream.encode())] = self.bounded_captures[key]
                elif group == 'capture_scan':
                    capture = self.bounded_captures[key]
                    if 'final_ok' in capture:raise ValueError()
                    capture['final_ok'], capture['assertion_failures'] = int(record['final_ok']),int(record['assertion_failures'])
                    if min(capture['final_ok'],capture['assertion_failures'])<0:raise ValueError()
                else:
                    capture = self.bounded_captures[key]
                    if 'sha256' in capture or not re.fullmatch('[0-9a-f]{64}',record['sha256']):raise ValueError()
                    capture['sha256'] = record['sha256']
            except (KeyError, ValueError) as error:
                raise EvidenceError('invalid native capture retention declaration/descriptor') from error
        if record.get('event') == 'END':self._check_captures()
        return record

    def check(self, expected):
        self._check_captures()
        for capture in self.captures.values():
            capture['verified'] = False
        super().check(expected)
        for (pid, stream), capture in self.captures.items():
            records = [r for r in self.records if r.get('group') == 'capture_digest' and
                       r.get('pid') == pid.decode() and r.get('stream') == stream.decode()]
            if capture['end'] != capture['size'] or len(capture['data']) != min(capture['size'], 2048) or \
                    len(records) != 1 or not re.fullmatch('[0-9a-f]{64}', records[0].get('sha256', '')) or \
                    not capture['truncated'] and records[0]['sha256'] != capture['digest'].hexdigest():
                raise EvidenceError('native captured stream size/digest mismatch')
            capture['verified'] = not capture['truncated']
        for comparison in expected.get('comparisons', []):
            sides = []
            for where in (comparison['left'], comparison['right']):
                records = [r for r in self.records if all(r.get(k) == str(v) for k, v in where.items())]
                if len(records) != 1:
                    raise EvidenceError('missing or duplicate comparison evidence: ' + str(where))
                sides.append(records[0])
            for left, right in comparison['fields'].items():
                if left not in sides[0] or right not in sides[1] or sides[0][left] != sides[1][right]:
                    raise EvidenceError('record comparison failed: ' + left + '/' + right)
        if expected.get('clock_seed'):
            def one(case):
                matches = [r for r in self.records if r.get('event') == 'DATA' and r.get('case') == case]
                if len(matches) != 1:
                    raise EvidenceError('missing or duplicate clock evidence: ' + case)
                return matches[0]
            seed, offset, uname = one('clock-source'), one('clock-offset'), one('clock-uname')
            source = seed['realtime_source']
            if seed['source'] != ('rtc' if source == '1' else 'build') or \
                    source == '1' and (seed['qualified'], seed['valid']) != ('1', '1') or \
                    source == '0' and (seed['sample'] != '0' or (seed['qualified'], seed['valid']) == ('1', '1')) or \
                    source != uname['realtime_source'] or source != uname['clock_source'] or \
                    int(offset['expected_ms']) != int(seed['utc']) * 1000 - int(seed['sample']):
                raise EvidenceError('clock seed/provider/uname mismatch')
        # Frozen call-3 reports are framed application bytes. Check their
        # declared fields separately; never append them to self.records.
        reports = []
        for body in re.split(rb'(?=case=)', bytes(self.report_bytes) if expected.get('application_reports') else b''):
            if not body:
                continue
            try:
                fields = {}
                for token in body.decode('ascii').split():
                    key, value = token.split('=', 1)
                    if key in fields:
                        raise ValueError()
                    fields[key] = value
                reports.append(fields)
            except (UnicodeError, ValueError) as error:
                raise EvidenceError('invalid framed application report') from error
        application_checks = [(d, reports) for d in expected.get('application_reports', [])]
        stdout_cases = []
        for (_, stream), capture in self.captures.items():
            if stream != b'stdout' or not expected.get('stdout_cases'):
                continue
            data = bytes(capture['data'])
            if capture['truncated']:
                # Only complete lines from either window can satisfy a case.
                head, tail = data[:1024], data[1024:]
                data = head[:head.rfind(b'\n') + 1] + (tail.split(b'\n', 1)[1] if b'\n' in tail else b'')
            for line in data.splitlines():
                if line.startswith(b'case='):
                    try:
                        tokens = [token.split('=', 1) for token in line.decode('ascii').split()]
                        fields = dict(tokens)
                        if len(fields) != len(tokens):
                            raise ValueError()
                        stdout_cases.append(fields)
                    except (UnicodeError, ValueError) as error:
                        raise EvidenceError('invalid supplement output fields') from error
        application_checks.extend((d, stdout_cases) for d in expected.get('stdout_cases', []))
        for declaration, candidates in application_checks:
            matches = [r for r in candidates if r.get('case') == declaration['case']]
            if len(matches) != 1:
                raise EvidenceError('missing or duplicate application report: ' + declaration['case'])
            for field, rule in declaration['fields'].items():
                value = matches[0].get(field, '')
                if not isinstance(rule, dict):
                    if value != str(rule):
                        raise EvidenceError('application output value mismatch: ' + field)
                    continue
                if not re.fullmatch('-?[0-9]+', value):
                    raise EvidenceError('invalid application report field: ' + field)
                value = int(value)
                if any(op == 'eq' and value != bound or op == 'ge' and value < bound or
                       op == 'le' and value > bound or op not in ('eq', 'ge', 'le')
                       for op, bound in rule.items()):
                    raise EvidenceError('application report predicate failed: ' + field)
        return True



class SweepParser:
    """Live sweep boot: strict per-probe parsing plus cursor completion events."""
    def __init__(self, run_id, probe='sweep'):
        self.run_id = run_id; self.records = []; self.parsers = {}; self.seq = 0
        self.terminal = None; self.completed = False; self.not_run_subcases = []
        self.source_cfg = False
    def feed(self, line):
        from physical import wire_record
        if line.rstrip(b'\r\n') == b'L:SELECT_SOURCE=cfg': self.source_cfg = True
        r = wire_record(line)
        if r is None: return
        if r['run'] != self.run_id or int(r['seq']) <= self.seq:
            raise EvidenceError('sweep run/sequence mismatch')
        if self.terminal: raise EvidenceError('record after terminal sweep boot')
        self.seq = int(r['seq'])
        if r['probe'] == 'sweep' and r['event'] == 'BEGIN': pass
        elif r['event'] == 'SWEEP': self.completed = True
        elif r['event'] == 'SWEEP_END': self.terminal = r
        else:
            parser = self.parsers.setdefault(r['probe'], Parser(self.run_id, r['probe']))
            parser.feed(line)
            if r['event'] == 'PANIC': self.terminal = r
        self.records.append(r); return r
    def check(self, expected):
        if not self.source_cfg: raise EvidenceError('sweep boot lacks BOOT.CFG provenance')
        if self.terminal and self.terminal['event'] == 'PANIC':
            self.parsers['panic'].check({'terminal':'PANIC'})
            return True
        if not self.terminal or self.terminal['event'] != 'SWEEP_END':
            raise EvidenceError('missing sweep end')
        for key in ('passed', 'failed', 'not_run'):
            if int(self.terminal[key]) != expected[key]: raise EvidenceError('unexpected sweep total: ' + key)
        return True


def selector(request, source='menu', validated_fw_cfg=False):
    """Runner extension without altering the frozen F0/F1 loader model."""
    if source == 'cfg' or isinstance(request, str) and ':sweep' in request:
        from physical import cfg_selector
        return cfg_selector(request, source)
    # f5-17B/f5-15C Win32 title tiers: f5:win32-<workload> run=<id>. The runner
    # selects them through validated fw_cfg only (win32_session.selector); from
    # the menu or cfg the loader accepts the grammar like any registered probe
    # and the kernel refuses the C: write gate, so the loader model applies.
    if isinstance(request, str) and request.startswith('f5:win32-'):
        selected = base_selector(request, source, validated_fw_cfg)
        if source == 'fw_cfg' and validated_fw_cfg:
            try:
                return {**selected, **win32_runner.selector(request, source, validated_fw_cfg)}
            except ValueError:
                pass  # runner-only strictness (lowercase run id, no suffix): the loader still accepts it
        return selected
    server = re.search(r' server=(desktop-v3|desktop|standin)$',request) if isinstance(request,str) else None
    if not server:return base_selector(request,source,validated_fw_cfg)
    if source != 'fw_cfg' or not validated_fw_cfg:raise ValueError('server requires validated QEMU fw_cfg')
    if not request.isascii() or len(request)>64:raise ValueError('selector must be at most 64 ASCII bytes')
    selected = base_selector(request[:server.start()],source,validated_fw_cfg)
    if selected['phase'] != 2 or selected['probe'] != 'crash-isolation':
        raise ValueError('server selection requires f2:crash-isolation')
    return {**selected,'server':'desktop' if server[1]=='desktop-v3' else server[1], 'desktop_v3':server[1]=='desktop-v3'}


def load_suite(name):
    """Resolve runner aliases and prerequisites once, in declared order."""
    if name == 'sweep-smoke':
        return {'schema_version':1, 'image':'full', 'cases':[{
            'id':'sweep-smoke', 'probe':'sweep', 'profile':'qemu-t23',
            'selector':'f0:sweep run={run_id}', 'selector_source':'cfg',
            'timeout':300, 'sweep':True, 'max_boots':11,
            'expected':{'terminal':'SWEEP_END','passed':9,'failed':0,'not_run':1}}]}
    names = REGRESSION_SUITES if name == 'all' else (*REGRESSION_SUITES, *F2_SUITES) if name == 'f2-all' else (name,)
    suite = {'schema_version':1, 'image':'full', 'cases':[]}
    seen = set()
    def add(part_name, prerequisites=True):
        if part_name in seen:return
        part = load(ROOT/'tests/suites'/f'{part_name}.json')
        if part.get('image') != 'full':raise res.Refusal('only canonical full HDD suites are supported')
        if prerequisites:
            for required in part.get('prerequisites',[]):add(required)
        seen.add(part_name)
        additions = expand_cases(part)
        if part_name == 'f0-smoke':additions = [{**c, '_smoke':True} for c in additions]
        suite['cases'].extend(additions)
        # Preserve the existing physical import behavior: prerequisite physical
        # gates remain separate, while alias and requested-suite imports apply.
        if part_name in names:
            for flag in ('host_tests','physical_import_required','acceptance'):
                if part.get(flag):suite[flag] = True
            suite.setdefault('physical_cases',[]).extend(part.get('physical_cases',[]))
            if part.get('browser_wan'):
                suite['browser_wan'] = part['browser_wan']
    for part_name in names:add(part_name, name != 'all')
    for case in suite['cases']:
        case_kind(case)  # validate all case kinds and drain policies before any boot
        if operator_confirmation_case(case):case['operator_confirmation'] = True
    return suite


def operator_confirmation_case(case):
    """F0 panic without serial requires external screen evidence on any profile."""
    return (case.get('probe') == 'panic' and case.get('evidence_sink') == 'screen' and
            case.get('device_exceptions',{}).get('serial') == 'none')


def failed_prerequisite(case, result):
    return result['outcome'] != 'pass' and not (
        (operator_confirmation_case(case) or case.get('operator_confirmation') is True) and
        result.get('operator_confirmation') is True)


def record_dos_payloads(result, parser):
    """f3-04: hashes the guest measured on its DOS disk (DATA group=dos_payload
    path= size= sha256=) must equal the image manifest's dos.payloads."""
    records = [r for r in parser.records if r.get('event') == 'DATA' and r.get('group') == 'dos_payload']
    result['dos_payload_hash_comparisons'] = []
    if not records:
        return
    manifest_path = result['build_manifest'].get('path')
    manifest = json.loads(Path(manifest_path).read_text()) if manifest_path != 'unknown' else {}
    payloads = {p.get('path'):p for p in manifest.get('dos',{}).get('payloads',[])}
    seen = set()
    for record in records:
        path, actual = record.get('path'), record.get('sha256')
        if path in seen:raise EvidenceError('duplicate guest-measured DOS payload hash: '+str(path))
        seen.add(path)
        expected = payloads.get(path) or {}
        match = bool(expected and isinstance(actual,str) and re.fullmatch('[0-9a-fA-F]{64}',actual) and
                     actual.lower() == str(expected.get('sha256','')).lower() and record.get('size') == str(expected.get('size')))
        result['dos_payload_hash_comparisons'].append({'path':path,'guest_sha256':actual,
                                                      'host_sha256':expected.get('sha256','unknown'),'match':match})
        if not match:raise EvidenceError('guest-measured DOS payload hash differs from image manifest: '+str(path))


def record_f2_result(result, parser):
    empty = f2_metadata([])
    result.update({k:v for k,v in empty.items() if k != 'missing_fields'})
    result['missing_f2_fields'] = empty['missing_fields']
    result['application_output'] = parser.application.result()
    result['captured_streams'] = [{'pid':pid.decode(), 'stream':stream.decode(),
                                  'bytes':c['size'], 'captured_bytes':len(c['data']),
                                  'truncated':c['truncated'], 'full_digest_verified':c['verified']}
                                 for (pid, stream), c in getattr(parser, 'captures', {}).items()]
    metadata = f2_metadata(parser.records)
    result.update({k:v for k,v in metadata.items() if k != 'missing_fields'})
    result['missing_f2_fields'] = metadata['missing_fields']
    result['application_output'] = parser.application.result()
    if hasattr(parser,'capture_result'):
        result['application_output']['guest_console_captures'] = parser.capture_result()
    result['payload_hash_comparisons'] = []
    manifest_path = result['build_manifest'].get('path')
    manifest = json.loads(Path(manifest_path).read_text()) if manifest_path != 'unknown' else {}
    seeds = [r for r in parser.records if r.get('event') == 'DATA' and r.get('case') == 'clock-source']
    if seeds and result['outcome'] == 'pass':
        if len(seeds) != 1:
            raise EvidenceError('duplicate clock seed evidence')
        seed = seeds[0]
        result['clock_seed_comparison'] = {'source':seed.get('source'), 'guest_utc':seed.get('utc')}
        if seed.get('source') == 'build':
            epoch = manifest.get('build_epoch')
            match = type(epoch) is int and epoch >= 0 and seed.get('utc') == str(epoch)
            result['clock_seed_comparison'].update(host_utc=epoch, match=match)
            if not match:
                raise EvidenceError('guest build clock seed differs from image manifest')
    payloads = {p['path']:p['sha256'] for p in manifest.get('payloads',[])}
    measured = []
    for record in parser.records:
        if record.get('event') == 'DATA' and record.get('group') == 'payload':
            measured.append((record.get('path'), record.get('sha256')))
    if isinstance(metadata['elf_hashes'],dict):measured.extend(metadata['elf_hashes'].items())
    seen = set()
    for path,actual in measured:
        if path in seen:raise EvidenceError('duplicate guest-loaded payload hash: '+str(path))
        seen.add(path)
        expected = payloads.get(path)
        match = bool(expected and isinstance(actual,str) and re.fullmatch('[0-9a-fA-F]{64}',actual) and actual.lower() == expected.lower())
        result['payload_hash_comparisons'].append({'path':path,'guest_sha256':actual,
                                                  'host_sha256':expected or 'unknown','match':match})
        if not match:raise EvidenceError('guest-loaded payload hash differs from host manifest: '+str(path))
    result['missing_payload_hashes'] = sorted(set(payloads)-{r['path'] for r in result['payload_hash_comparisons']})
    if metadata['sdk_manifest_sha256'] != 'unknown' and manifest.get('sdk_manifest_sha256') != metadata['sdk_manifest_sha256']:
        raise EvidenceError('guest SDK hash differs from host manifest')
    archives = manifest.get('lua',{}).get('archives',{})
    for field,archive in (('application_source_sha256','source'),('application_tests_sha256','tests')):
        if metadata[field] != 'unknown' and metadata[field] != archives.get(archive,{}).get('sha256'):
            raise EvidenceError('guest application provenance differs from host manifest: '+field)
    if result['probe'] == 'app-gate' and result['outcome'] == 'pass':
        if result['missing_f2_fields']:raise EvidenceError('missing application provenance/setup fields')
        required = {'/Programs/lua','/system/tests/ciuki-f2.lua'} | {p for p in payloads if p.startswith('/system/tests/lua-5.4.8-tests/')}
        if required-seen:raise EvidenceError('missing guest-loaded application/test payload hashes')
        if metadata['abi_version'] != '1' or metadata['application_wait_status'] != '0':
            raise EvidenceError('application ABI or wait status mismatch')
        if metadata['argv'] != ['lua','-e','_U=true','all.lua'] or metadata['cwd'] != '/system/tests/lua-5.4.8-tests':
            raise EvidenceError('application argv/cwd mismatch')
        environment = metadata['env']
        if not isinstance(environment,dict) or any(environment.get(k)!=v for k,v in {'LC_ALL':'C','TZ':'UTC0','HOME':'/Documents','TMPDIR':'/tmp'}.items()):
            raise EvidenceError('application environment mismatch')
        fds = metadata['fd_setup']
        if not isinstance(fds,dict) or fds.get('inherited') != [0,1,2] or fds.get('stdin') not in ('fixture','/dev/null') or any(fds.get(s)!='bounded' for s in ('stdout','stderr')):
            raise EvidenceError('application fd setup mismatch')
        if not parser.application.final_success_indication or parser.application.assertion_indications:
            raise EvidenceError('upstream final output missing or assertion observed')


def utc(): return datetime.now(timezone.utc).isoformat()


def sha(path):
    digest=hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda:stream.read(1024*1024),b''):digest.update(block)
    return digest.hexdigest()


def git_identity(root):
    try:
        revision=lifetime.check_output(['git','rev-parse','HEAD'],cwd=root,text=True).strip()
        # Clean as scripts/push_release.py clean_tree defines it: no tracked change and no
        # untracked file outside .gitignore (ignored build outputs allowed); explicit, so a
        # status.showUntrackedFiles setting cannot hide an untracked source.
        dirty=bool(lifetime.check_output(['git','status','--porcelain','--untracked-files=normal'],cwd=root))
        return {'revision':revision,'dirty':dirty}
    except subprocess.CalledProcessError:
        return {'revision':'unknown','dirty':'unknown'}


HOST_DISCOVERY_TIMEOUT=2400  # host discovery: 530 tests took about 15 min alone (2026-10-14), more under load
HOST_SWEEP_ALTERNATIVE=('alternative: on a clean checkout of this commit run `nice -n 19 make test-host` once, record it with '
                        '`python3 scripts/release_gates.py record --gate host-sweep --result PASS ...`, then rerun the suite')


def git_hidden_state(root):
    """fx-hostprereq review: what git status cannot show. The run root must be
    the top of its own checkout, and no tracked file may be marked
    assume-unchanged (lowercase tag of ls-files -v) or skip-worktree (S),
    since an edit to such a file is invisible to the clean-tree check."""
    try:
        top=subprocess.run(['git','-C',str(root),'rev-parse','--show-toplevel'],capture_output=True,text=True,timeout=60)
        tags=subprocess.run(['git','-C',str(root),'ls-files','-v'],capture_output=True,text=True,timeout=300)
    except (OSError,subprocess.SubprocessError) as error:
        return 'git unavailable: '+str(error)
    if top.returncode or Path(top.stdout.strip()).resolve()!=Path(root).resolve():
        return 'the run root is not the top of its own git checkout'
    if tags.returncode or any(line[:1].islower() or line[:2]=='S ' for line in tags.stdout.splitlines()):
        return 'a tracked file is marked assume-unchanged or skip-worktree'
    return None


def host_sweep_evidence(root):
    """fx-hostprereq: host evidence from the PASS host-sweep record of a clean HEAD, or (None, reason).

    The release gate host-sweep (`nice -n 19 make test-host`, bound to the
    source commit) runs the same `unittest discover -s tests/host` and more.
    Only a clean checkout (git_identity) of a full commit qualifies; the record
    is the one scripts/release_gates.py report() selects for HEAD and the
    current gate definition, so a later FAIL/INCOMPLETE, another commit, a
    changed definition or any invalid record leaves the discovery path.
    """
    try:
        identity=git_identity(root)
    except OSError as error:
        return None,'git unavailable: '+str(error)
    commit=identity.get('revision')
    if identity.get('dirty') is not False:
        return None,'the checkout is not clean against HEAD (tracked change or untracked file)'
    hidden=git_hidden_state(root)
    if hidden:
        return None,hidden
    if not isinstance(commit,str) or not re.fullmatch('[0-9a-f]{40}',commit):
        return None,'HEAD is unknown'
    found,reason=release_gates.host_sweep_record(root,commit)
    if found is None:
        return None,reason
    carried=found.get('carried_to')
    if (carried or found['source_commit'])!=commit:
        return None,'host-sweep record names another commit'
    evidence={'outcome':'pass','source':'host-sweep record','record':found['path'],'record_sha256':found['sha256'],
              'source_commit':commit,'recorded_at':found['recorded_at'],
              'definition_sha256':found['definition_sha256']}
    if carried:
        # Owner decision 2026-12-25 (release_gates.CARRY): the PASS sweep of the
        # parent release commit stands for this one; the evidence says so.
        evidence.update(source='carried host-sweep record',swept_commit=found['source_commit'],
                        carry=found['carry'],approval=found['approval'])
    return evidence,None


def dosvm_constants():
    """Read the public MiB budget macros without evaluating source code."""
    source = (ROOT / 'src/kernel/include/ciuki/dosvm.h').read_text()
    values = {}
    for name in ('DOSVM_LOW_CAP', 'DOSVM_RESIDENT_CAP', 'DOSVM_HEADROOM'):
        match = re.search(r'^#define ' + name + r' \((\d+)u \* 1024u \* 1024u\)$', source, re.M)
        if not match:
            raise res.Refusal('unrecognized DOS VM budget macro: ' + name)
        values[name] = int(match[1]) * 1024 * 1024
    return values


def load(path):
    def constant(value):
        if set(value) != {'dosvm_constant'}:
            return value
        name = value['dosvm_constant']
        values = dosvm_constants()
        if not isinstance(name, str) or name not in values:
            raise res.Refusal('unknown DOS VM budget constant: ' + str(name))
        return values[name]
    with Path(path).open() as stream: data=json.load(stream, object_hook=constant)
    if data.get('schema_version')!=1: raise res.Refusal('unsupported JSON schema: '+str(path))
    input_devices({},data)
    for case in data.get('cases',[]):
        input_devices({},case)
        serial_patterns(case.get('expected',{}))
    return data


def digest_json(data):
    return hashlib.sha256(json.dumps(data,sort_keys=True,separators=(',',':')).encode()).hexdigest()


def expand_cases(suite):
    """An F1 all/core runner alias is always individual selectors across boots."""
    expanded=[]
    for case in suite['cases']:
        if case.get('probe') not in ('all','core'):
            expanded.append(case);continue
        templates=case.get('probe_cases')
        if not templates or [c['probe'] for c in templates]!=list(F1_PROBES):
            raise res.Refusal('F1 alias requires ordered individual probe_cases')
        for template in templates:
            selected={**case,**template};selected.pop('probe_cases',None)
            selected['selector']='f1:'+selected['probe']+' run={run_id}'
            expanded.append(selected)
    return expanded


def fixture_usb_disks(case):
    """F1-63: FAT USB media use a BOT frontend, never an IDE connector."""
    indices=[]
    for index,fixture in enumerate(case.get('fixtures',[])):
        transport=fixture.get('transport','ide')
        if transport not in ('ide','usb'):raise res.Refusal('unknown fixture transport')
        if transport=='usb':
            if fixture.get('generator')!='mkfs.fat':raise res.Refusal('USB fixture requires mkfs.fat')
            indices.append(index)
    if len(indices)>1:raise res.Refusal('one USB storage fixture per case')
    return indices


def fixture_disks(case):
    # Manifest ordinals also cover nondisk fixtures; IDE connector numbers
    # start after the boot disk and must agree with the kernel disk ledger.
    usb=fixture_usb_disks(case)
    indices=[index for index,fixture in enumerate(case.get('fixtures',[])) if index not in usb and (fixture.get('generator') in ('mkfs.fat','mkntfs','dos-local','dos-title') or win32_fixtures.is_disk(fixture))]
    if len(indices)>3:raise res.Refusal('too many IDE fixture disks')
    if sum(f.get('generator')=='mkntfs' for f in case.get('fixtures',[]))>1:raise res.Refusal('one NTFS fixture disk per case')
    optical=[f for f in case.get('fixtures',[]) if optical_fixture(f)]
    if len(optical)>1 or optical and len(indices)>2: raise res.Refusal('optical IDE index 3 collides with FAT fixture disks')
    return list(zip(indices,range(1,len(indices)+1)))


def optical_fixture(fixture):
    """A generated CD image attached as the secondary-slave ide-cd (index 3)."""
    return fixture.get('generator')=='xorriso' or win32_fixtures.is_optical(fixture)


def dos_image_identity(image):
    """f3-06: the DOS VM payload SHA-256 recorded for the canonical image."""
    try:
        data=json.loads((Path(image).parent/'build-manifest.json').read_text())
        return data.get('dos',{}).get('image_sha256')
    except (OSError,ValueError,TypeError):
        return None


def prepare_fixtures(host,case,directory,image=None,image_sha256=None):
    manifests=[]
    disks=dict(fixture_disks(case))
    # f3-06: an absent owner-local game directory is not_run before QEMU starts
    # (dos_fixtures.FixturesAbsent is an EvidenceNotRun); nothing is generated.
    for fixture in case.get('fixtures',[]):
        if fixture.get('generator')=='dos-local' and fixture.get('workload') in dos_fixtures.WORKLOADS:
            dos_fixtures.local_files(fixture['workload'],ROOT)
    for index,fixture in enumerate(case.get('fixtures',[])):
        item=dict(fixture)
        if fixture.get('generator')=='mkfs.fat':
            item.update(host.fat_fixture(fixture,directory,index))
            if fixture.get('transport')=='usb':item['transport']='usb'
            else:item['ide_index']=disks[index]
        elif fixture.get('generator')=='mkntfs':
            try:item.update(ntfs_fixtures.qemu_fixture(fixture,directory,index))
            except (ValueError,RuntimeError,OSError,subprocess.SubprocessError) as e:raise res.Refusal('NTFS fixture generation failed: '+str(e)) from e
            item['ide_index']=disks[index]
        elif fixture.get('generator')=='xorriso':
            item.update(iso_fixtures.generate(fixture,directory,index))
            item['ide_index']=3
        elif fixture.get('generator')=='dos-local':
            # f3-06 owner-local commercial payloads: only on this run's own
            # fixture disk, never the canonical image (dos_fixtures.py).
            try:item.update(dos_fixtures.generate(fixture,directory,index,ROOT,
                                                  expected_dos_sha256=dos_image_identity(image) if image else None))
            except dos_fixtures.FixturesAbsent:raise
            except (ValueError,RuntimeError,OSError,subprocess.SubprocessError) as e:raise res.Refusal('DOS workload fixture generation failed: '+str(e)) from e
            item['ide_index']=disks[index]
        elif fixture.get('generator')==dos_titles.GENERATOR:
            try:item.update(dos_titles.generate(fixture,directory,index,ROOT,
                                               expected_dos_sha256=dos_image_identity(image) if image else None))
            except EvidenceNotRun:raise
            except (ValueError,RuntimeError,OSError,subprocess.SubprocessError) as e:raise res.Refusal('DOS title fixture generation failed: '+str(e)) from e
            item['ide_index']=disks[index]
        elif fixture.get('generator')==win32_fixtures.GENERATOR:
            # f5-17B: the lead's local extraction of a verified title download,
            # on this run's own FAT disk or CD image only (win32_fixtures.py).
            # f5-15C: the installers tier's CD and run parameter disk carry the
            # run's identity (image hash, payload of the CD, scene, tier, probe).
            context={'image_sha256':image_sha256,'probe':case.get('probe'),'scene':case.get('win32',{}).get('scene'),
                     'tier':win32_runner.KINDS.get(case.get('kind')),'calibrate':case.get('_win32_calibrate'),
                     'payload_sha256':next((m.get('payload_sha256') for m in manifests if m.get('generator')==win32_fixtures.GENERATOR),None)}
            if context['tier']=='titles' and 'play_gate' in case.get('win32',{}):
                context['observer_parameters']=win32_play.observer_parameters(win32_runner.play_record(case,ROOT))
            try:item.update(win32_fixtures.generate(fixture,directory,index,ROOT,context))
            except EvidenceNotRun:raise
            except (ValueError,RuntimeError,OSError,subprocess.SubprocessError) as e:raise res.Refusal('Win32 workload fixture generation failed: '+str(e)) from e
            item['ide_index']=disks[index] if win32_fixtures.is_disk(fixture) else 3
        elif 'path' in fixture:
            path=(ROOT/fixture['path']).resolve()
            if not path.is_relative_to(ROOT) or not path.is_file():raise res.Refusal('fixture missing/outside worktree')
            actual=sha(path)
            if actual!=fixture.get('sha256'):raise res.Refusal('fixture SHA-256 mismatch')
            item.update(path=str(path),size=path.stat().st_size,sha256=actual)
        manifests.append(item)
    return {'sha256':digest_json(manifests),'declared':case.get('fixtures',[]),'manifest':manifests}


def boot_cfg_extent(image, details=False):
    """Locate existing short-name BOOT.CFG in the canonical FAT32 volume.
    No allocation/metadata changes: patch only its existing bounded contents.
    """
    with Path(image).open('rb') as stream:
        def read(offset,length):
            stream.seek(offset);data=stream.read(length)
            if len(data)!=length:raise res.Refusal('truncated BOOT.CFG fixture')
            return data
        mbr=read(0,512)
        if mbr[510:]!=b'\x55\xaa':raise res.Refusal('BOOT.CFG fixture lacks MBR signature')
        start,sectors=struct.unpack_from('<II',mbr,454);base=start*512
        bpb=read(base,512);sector=struct.unpack_from('<H',bpb,11)[0];spc=bpb[13]
        reserved=struct.unpack_from('<H',bpb,14)[0];fats=bpb[16];fat_sectors=struct.unpack_from('<I',bpb,36)[0]
        root_cluster=struct.unpack_from('<I',bpb,44)[0];cluster_size=sector*spc
        if sector!=512 or not spc or spc & (spc-1) or not reserved or not fats or not fat_sectors:
            raise res.Refusal('invalid FAT32 fixture geometry')
        data_base=base+(reserved+fats*fat_sectors)*sector
        cluster_count=(sectors-reserved-fats*fat_sectors)//spc
        def offset(cluster):
            if not 2<=cluster<cluster_count+2:raise res.Refusal('BOOT.CFG cluster out of range')
            return data_base+(cluster-2)*cluster_size
        def find(cluster,name):
            seen=set()
            while cluster<0x0ffffff8:
                if cluster in seen or len(seen)>=4096:raise res.Refusal('BOOT.CFG directory walk exceeds bound')
                seen.add(cluster);block=read(offset(cluster),cluster_size)
                for i in range(0,len(block),32):
                    entry=block[i:i+32]
                    if entry[0]==0:raise res.Refusal('BOOT.CFG fixture not found')
                    if entry[:11]==name and entry[11]!=15:
                        first=struct.unpack_from('<H',entry,26)[0] | struct.unpack_from('<H',entry,20)[0]<<16
                        return first,struct.unpack_from('<I',entry,28)[0],entry[11],offset(cluster)+i
                cluster=struct.unpack('<I',read(base+reserved*sector+cluster*4,4))[0]&0x0fffffff
            raise res.Refusal('BOOT.CFG fixture not found')
        system,_,attr,_=find(root_cluster,b'SYSTEM     ')
        if not attr & 16:raise res.Refusal('SYSTEM fixture is not a directory')
        cluster,size,attr,entry_offset=find(system,b'BOOT    CFG')
        if attr & 16 or not 1<=size<=127 or size>cluster_size:raise res.Refusal('invalid BOOT.CFG extent')
        return (offset(cluster),size,entry_offset) if details else (offset(cluster),size)


def patch_sweep_cfg(host, image, overlay, directory, request):
    """One allocated cluster, no FAT edits or image copy; record both preimages."""
    selector(request, 'cfg')
    base, size, entry = boot_cfg_extent(image, details=True)
    original = host.overlay_read(overlay, base, size)
    if b'probe=' in original: raise res.Refusal('sweep BOOT.CFG already contains a selector')
    after = original.rstrip(b'\r\n') + b'\nprobe=' + request.encode('ascii') + b'\n'
    if len(after) > 127: raise res.Refusal('sweep BOOT.CFG exceeds 127 bytes')
    manifest = []
    for index, (offset, payload) in enumerate(((base, after), (entry+28, struct.pack('<I', len(after))))):
        before = host.overlay_read(overlay, offset, len(payload))
        path = directory / f'sweep-patch-{index}.bin'; path.write_bytes(payload)
        host.overlay_write(overlay, offset, path, len(payload))
        if host.overlay_read(overlay, offset, len(payload)) != payload:
            raise res.Refusal('sweep BOOT.CFG patch readback mismatch')
        manifest.append({'file':'SYSTEM/BOOT.CFG','offset':offset,'before_hex':before.hex(),
                         'after_hex':payload.hex(),'sha256_after':hashlib.sha256(payload).hexdigest()})
    return manifest


def patch_overlay(host,image,overlay,directory,patches):
    manifest=[]
    for index,patch in enumerate(patches):
        if patch.get('file')!='SYSTEM/BOOT.CFG':raise res.Refusal('only BOOT.CFG preboot patches are allowed')
        base,size=boot_cfg_extent(image);relative=patch.get('offset',0)
        before=bytes.fromhex(patch['before_hex']);after=bytes.fromhex(patch['after_hex'])
        if type(relative) is not int or relative<0 or not before or len(before)!=len(after) or relative+len(after)>size:
            raise res.Refusal('BOOT.CFG patch must preserve size and remain inside file')
        offset=base+relative;actual=host.overlay_read(overlay,offset,len(before))
        if actual!=before:raise res.Refusal('BOOT.CFG patch preimage mismatch')
        payload=directory/f'patch-{index}.bin';payload.write_bytes(after)
        host.overlay_write(overlay,offset,payload,len(after))
        actual_after=host.overlay_read(overlay,offset,len(after))
        if actual_after!=after:raise res.Refusal('BOOT.CFG patch readback mismatch')
        manifest.append({'file':patch['file'],'offset':offset,'file_offset':relative,'length':len(after),
                         'before_hex':before.hex(),'after_hex':after.hex(),
                         'sha256_before':hashlib.sha256(actual).hexdigest(),'sha256_after':hashlib.sha256(actual_after).hexdigest()})
    (directory/'patch-manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    return manifest


def blkdebug_config(case,directory):
    fault=case.get('fault')
    if not fault:return None
    # fx-dosclose round 2: a fault armed after a serial marker is inserted by
    # QMP at that moment (fault_arm.py); no blkdebug rule exists at open.
    if fault_arm.armed(case):fault_arm.validate(case);return None
    if fault.get('layer')!='host-block-backend':raise res.Refusal('blkdebug fault layer must be host-block-backend')
    event=fault.get('event')
    if event not in ('read_aio','write_aio','flush_to_os','flush_to_disk') or type(fault.get('errno')) is not int or not 1<=fault['errno']<=4095:
        raise res.Refusal('invalid blkdebug event/errno')
    # read failures need a postboot sector filter to preserve loader prerequisites.
    if event=='read_aio' and 'sector' not in fault:raise res.Refusal('read fault requires a postboot fixture sector')
    # A read filter above qcow2 sees guest LBAs (including backing reads).
    # Activate at open, but restrict both sector and I/O type; no metadata offsets.
    # QEMU 9.2 block/blkdebug.c arms BLKDBG_NONE at open; preadv then checks
    # the read/sector rule. This filter receives no qcow2 read_aio event.
    # https://gitlab.com/qemu-project/qemu/-/blob/v9.2.0/block/blkdebug.c
    injected_event='none' if event=='read_aio' else event
    lines=['[inject-error]',f'event = "{injected_event}"',
           f'errno = "{fault["errno"]}"','once = "on"']
    if event=='read_aio':lines.append('iotype = "read"')
    if 'sector' in fault:
        if type(fault['sector']) is not int or fault['sector']<0:raise res.Refusal('invalid fault sector')
        lines.append(f'sector = "{fault["sector"]}"')
    path=directory/'blkdebug.conf';path.write_text('\n'.join(lines)+'\n');return path


class Actions:
    """Nonblocking paced stimuli; QMP success is recorded, guest evidence is required."""
    USB_CONSUMPTION_TIMEOUT = 10.0

    def __init__(self,declared,inputs=None):
        self.declared=declared;self.index=0;self.batch=0;self.repeat=0;self.due=0;self.observed=[]
        self.usb_mouse=any('mouse' in entry['devices'] for entry in (inputs or {}).get('usb',[]))
        self.input_pacing={'batches':0,'waits_ms':[]}
        self.barrier=None;self.baseline_wait=None
        self.counter_snapshot=None;self.counter_serial=0
        for action in declared:
            if action.get('after',{}).get('event') not in ('READY','ARM'):
                raise res.Refusal('actions require READY/ARM synchronization')
            # f3-61c: an action whose ARM the probe declares will not come.
            # Only an explicit guest DATA record releases it; a missing ARM
            # without that record still leaves the stimuli incomplete.
            unless=action.get('unless')
            if unless is not None and (not isinstance(unless,dict) or unless.get('event')!='DATA' or len(unless)<2 or
                                       not all(isinstance(v,(str,int)) for v in unless.values())):
                raise res.Refusal('action unless requires a guest DATA record match')
            if action.get('type') not in ('input','cut','media'):raise res.Refusal('unknown runner action')
            if action['type']=='input':
                if not 1<=action.get('repeat',1)<=1000 or not action.get('batches'):
                    raise res.Refusal('invalid input repetition/batches')
                for batch in action['batches']:
                    if not 1<=batch.get('pause_ms',0)<=100:raise res.Refusal('input pacing must be 1..100 ms')
            elif action['type']=='media':
                optical=action.get('device')=='ciuki-optical' and action.get('operation') in ('eject','change')
                usb=action.get('device')=='ciuki-usb-storage' and action.get('operation')=='detach'
                if not (optical or usb):
                    raise res.Refusal('invalid removable media action')
                if action['operation']=='change' and not re.fullmatch(r'fixture-[0-9]+\.iso',action.get('target','')):
                    raise res.Refusal('media change requires a generated optical fixture')
            elif action.get('mode') not in ('guest-termination',):
                raise res.Refusal('device power loss requires a driver-boundary fixture; guest termination is distinct')
        self.schedule=[self.usb_batches(a['batches']) if self.usb_mouse and a['type']=='input'
                       else a.get('batches',[]) for a in declared]

    @staticmethod
    def usb_batches(batches):
        """Keep axis pairs together; each QMP request fits one boot mouse report."""
        result=[]
        for index,batch in enumerate(batches):
            groups=[];group=[]
            for event in batch['events']:
                rel=event['type']=='rel'
                if group and (rel != (group[0]['type']=='rel') or
                              rel and any(e['data']['axis']==event['data']['axis'] for e in group) or
                              event['type']=='btn' or group[-1]['type']=='btn'):
                    groups.append(group);group=[]
                group.append(event)
            if group:groups.append(group)
            step=0
            for group in groups:
                count=max((abs(e['data']['value'])+126)//127 for e in group) if group[0]['type']=='rel' else 1
                count=max(1,count)
                for part in range(count):
                    events=[]
                    for event in group:
                        if event['type']!='rel':events.append(event);continue
                        value=event['data']['value'];sign=-1 if value<0 else 1
                        delta=sign*(abs(value)*(part+1)//count-abs(value)*part//count)
                        if delta or count==1:events.append({'type':'rel','data':{**event['data'],'value':delta}})
                    result.append({'events':events,'pause_ms':batch['pause_ms'],'batch':index,'step':step})
                    step+=1
        return result

    @staticmethod
    def counters(parser):
        for record in reversed(parser.records):
            if record.get('event')!='DATA' or record.get('group')=='app':continue
            if not (record.get('case') in ('gate','native-desktop','interaction') or record.get('group')=='input'):continue
            if all(re.fullmatch('[0-9]+',record.get(k,'')) for k in ('motion','buttons')):
                return {k:int(record[k]) for k in ('motion','buttons')},int(record['seq'])
        return None

    def observe(self,line,record):
        """Consume validated controller counters or anchored kernel input logs."""
        if not self.usb_mouse:return
        candidate=None
        if record and record.get('event')=='DATA' and record.get('group')!='app' and (
                record.get('case') in ('gate','native-desktop','interaction') or record.get('group')=='input'):
            candidate=record
        elif line.startswith((b'[input] ',b'[gate] ')):
            fields=re.findall(rb'(?:^| )(motion|buttons)=([^ \r\n]*)(?= |\r?\n?$)',line)
            if len({key for key,_ in fields})!=len(fields):return
            if any(not re.fullmatch(rb'[0-9]+',value) for _,value in fields):return
            candidate={key.decode('ascii'):value.decode('ascii') for key,value in fields}
        if candidate and all(re.fullmatch('[0-9]+',candidate.get(k,'')) for k in ('motion','buttons')):
            self.counter_serial+=1
            self.counter_snapshot=({k:int(candidate[k]) for k in ('motion','buttons')},self.counter_serial)

    def latest_counters(self,parser):
        return self.counter_snapshot or self.counters(parser)

    def wait_consumption(self,parser,now):
        if not self.barrier:return True
        barrier=self.barrier;latest=self.latest_counters(parser)
        if latest and latest[1]>barrier['seq'] and all(latest[0][k]>=v for k,v in barrier['target'].items()):
            self.input_pacing['waits_ms'].append(round((now-barrier['sent'])*1000,3))
            self.barrier=None;return True
        if now-barrier['sent']>=self.USB_CONSUMPTION_TIMEOUT:
            raise res.Refusal('USB input consumption stalled '+barrier['name'])
        return False
    @property
    def complete(self):return self.index==len(self.declared) and self.barrier is None
    def pending_stimulus(self,parser):
        if self.barrier:return {'consumption_barrier':self.barrier}
        if self.complete:return None
        action=self.declared[self.index]
        matched=any(all(r.get(k)==str(v) for k,v in action['after'].items()) for r in parser.records)
        return {'index':self.index,'action':action,'synchronization_observed':matched,
                'batch':self.batch,'repeat':self.repeat}
    def skip_declined(self,parser):
        """Release actions whose `unless` record arrived instead of their ARM."""
        while not self.complete and not self.batch and not self.repeat:
            action=self.declared[self.index]
            if 'unless' not in action:return
            if any(all(r.get(k)==str(v) for k,v in action['after'].items()) for r in parser.records):return
            declined=[r for r in parser.records if all(r.get(k)==str(v) for k,v in action['unless'].items())]
            if not declined:return
            self.observed.append({'type':'skipped','index':self.index,'unless_seq':declined[0]['seq']})
            self.index+=1
    def step(self,parser,qmp,now):
        if not self.wait_consumption(parser,now):return None
        self.skip_declined(parser)
        if self.complete or not qmp or now<self.due:return None
        action=self.declared[self.index]
        matches=[r for r in parser.records if all(r.get(k)==str(v) for k,v in action['after'].items())]
        if len(matches)>1:raise EvidenceError('duplicate action synchronization record')
        if not matches:return None
        if action['type']=='media':
            # QEMU 11 has no 'change' command (lead fix, 2026-10-11): the block
            # backend is addressed by id; 'eject' then 'blockdev-change-medium'.
            # The -drive id names the block backend; QMP addresses it with the
            # (deprecated but retained) 'device' member, not the frontend 'id'.
            if action['operation']=='detach':
                command='device_del'; args={'id':action['device']}
            elif action['operation']=='change':
                command='blockdev-change-medium'
                args={'device':action['device'],'filename':action['target'],'format':'raw','read-only-mode':'read-only'}
            else:
                command='eject'; args={'device':action['device'],'force':True}
            response=qmp.command(command,args)
            self.observed.append({'type':'media','operation':action['operation'],'arguments':args,
                                  'response':response,'host_monotonic':now,'sync_seq':matches[0]['seq']})
            self.index+=1;return None
        if action['type']=='cut':
            if parser.terminal:raise EvidenceError('cut point already passed before termination')
            self.observed.append({'type':'cut','mode':action['mode'],'record':matches[0]})
            self.index+=1;return action
        batch=self.schedule[self.index][self.batch]
        needed={'motion':sum(e['type']=='rel' and e['data']['value']!=0 for e in batch['events']),
                'buttons':sum(e['type']=='btn' and e['data']['button'] in ('left','middle','right') for e in batch['events'])}
        name=f"action={self.index} batch={batch.get('batch',self.batch)} repeat={self.repeat} step={batch.get('step',0)}"
        latest=self.latest_counters(parser) if self.usb_mouse and any(needed.values()) else None
        if self.usb_mouse and any(needed.values()) and latest is None:
            if self.baseline_wait is None:self.baseline_wait=now
            if now-self.baseline_wait>=self.USB_CONSUMPTION_TIMEOUT:
                raise res.Refusal('USB input consumption stalled '+name+' (missing counter baseline)')
            return None
        self.baseline_wait=None
        qmp.input_events(batch['events'])
        observed={'type':'input','batch':batch.get('batch',self.batch),'repeat':self.repeat,'events':batch['events'],
                  'host_monotonic':now,'sync_seq':matches[0]['seq']}
        if self.usb_mouse:
            observed['step']=batch['step'];self.input_pacing['batches']+=1
            if latest:
                self.barrier={'name':name,'seq':latest[1],'sent':now,
                              'target':{k:latest[0][k]+v for k,v in needed.items() if v}}
        self.observed.append(observed)
        self.due=now+batch['pause_ms']/1000
        self.batch+=1
        if self.batch==len(self.schedule[self.index]):
            self.batch=0;self.repeat+=1
            if self.repeat==action.get('repeat',1):self.index+=1;self.repeat=0
        return None


def desktop_stimulus():
    """QMP's ordered key/relative/button unions, paced for both F1 backends."""
    key = lambda down: {'type':'key','data':{'down':down,'key':{'type':'qcode','data':'a'}}}
    button = lambda down: {'type':'btn','data':{'down':down,'button':'left'}}
    return [{'type':'input','after':{'event':'ARM','action':'post_fault_input'},'batches':[
        {'events':[key(True)],'pause_ms':50},
        {'events':[key(False)],'pause_ms':50},
        {'events':[{'type':'rel','data':{'axis':'x','value':-160}},
                   {'type':'rel','data':{'axis':'y','value':120}}],'pause_ms':50},
        {'events':[button(True)],'pause_ms':50},
        {'events':[button(False)],'pause_ms':50}]}]


def read_ppm(path):
    """Read QMP's binary P6 output without treating pixel whitespace as header."""
    data = Path(path).read_bytes()
    tokens = []; offset = 0
    while len(tokens) < 4:
        while offset < len(data) and data[offset] in b' \t\r\n':offset += 1
        if offset < len(data) and data[offset] == ord('#'):
            end = data.find(b'\n',offset)
            if end < 0:raise EvidenceError('unterminated PPM comment')
            offset = end+1;continue
        end = offset
        while end < len(data) and data[end] not in b' \t\r\n':end += 1
        if end == offset:raise EvidenceError('short PPM header')
        tokens.append(data[offset:end]);offset = end
    if tokens[0] != b'P6' or tokens[3] != b'255':raise EvidenceError('expected 8-bit P6 screendump')
    try:width,height = map(int,tokens[1:3])
    except ValueError as error:raise EvidenceError('invalid PPM dimensions') from error
    if not 256 <= width <= 2048 or not 300 <= height <= 2048:raise EvidenceError('PPM geometry outside desktop bounds')
    if offset >= len(data) or data[offset] not in b' \t\r\n':raise EvidenceError('missing PPM separator')
    offset += 2 if data[offset:offset+2] == b'\r\n' else 1
    pixels = data[offset:]
    if len(pixels) != width*height*3:raise EvidenceError('PPM pixel length mismatch')
    return width,height,pixels


def desktop_orb_geometry(root=ROOT):
    """Generated alongside start-orb.h by the pinned portrait converter."""
    return json.loads((root/'apps/desktop/start-orb.json').read_text())


def desktop_portrait_region(shift=0, root=ROOT):
    geometry = desktop_orb_geometry(root)
    x, y, _, _ = geometry['orb_box']
    portrait = geometry['portrait']
    dx, dy = portrait['offset']
    size = portrait['size']
    return x+dx+shift, y+dy+shift, size, size


def desktop_portrait_model(root=ROOT):
    """Opaque source cells stay exact; transparent edges blend with the sphere.
    fx-t31-ui: only cells wholly inside the medallion's circular mask (the
    portrait's inscribed circle) are exact."""
    import importlib.util
    spec = importlib.util.spec_from_file_location('screen_portrait',root/'apps/desktop/convert_portrait.py')
    converter = importlib.util.module_from_spec(spec);spec.loader.exec_module(converter)
    portrait = converter.convert(root/'assets/brand/ciuki-logo.png')
    size = desktop_orb_geometry(root)['portrait']['size']
    cells = []
    for y in range(size):
        for x in range(size):
            block = [portrait[(yy*256+xx)*4:(yy*256+xx)*4+3]
                     for yy in range(y*256//size,(y+1)*256//size) for xx in range(x*256//size,(x+1)*256//size)]
            if any(b == bytes((0x64,0x55,0x37)) for b in block):continue
            if any((2*cx-size)**2+(2*cy-size)**2 > size*size for cx in (x,x+1) for cy in (y,y+1)):continue
            cells.append((x,y,bytes(sum(b[k] for b in block)//len(block) for k in range(3))[::-1]))
    if len(cells) <= 100:raise EvidenceError('portrait mark model has too few covered cells')
    return converter, cells


def desktop_mark_matches(pixels, width, cells, shift, root):
    x0, y0, _, _ = desktop_portrait_region(shift,root)
    return all(pixels[((y0+y)*width+x0+x)*3:((y0+y)*width+x0+x)*3+3] == rgb for x,y,rgb in cells)


def desktop_mark_visible(ppm, root=ROOT):
    """Bounded stall observer: require the approved orb portrait before input."""
    _, cells = desktop_portrait_model(root)
    width, _, pixels = read_ppm(ppm)
    shifts = (0,desktop_orb_geometry(root)['portrait']['pressed_shift'])
    return any(desktop_mark_matches(pixels,width,cells,s,root) for s in shifts)


def observe_desktop_screen(before, after, root=ROOT):
    """Pinned converter cells at shared orb geometry, plus cursor interaction.

    Every opaque portrait cell must match exactly in both frames, released
    or pressed. Theme gradients are tolerated outside those cells only.
    Clock changes cannot establish input: require the old cursor to change.
    """
    converter, cells = desktop_portrait_model(root)
    bw,bh,bp = read_ppm(before);width,height,pixels = read_ppm(after)
    if (bw,bh) != (width,height):raise EvidenceError('desktop screen geometry changed')
    states = (0,desktop_orb_geometry(root)['portrait']['pressed_shift'])
    shifts = [s for s in states if desktop_mark_matches(bp,width,cells,s,root)]
    if not shifts or not any(desktop_mark_matches(pixels,width,cells,s,root) for s in states):
        raise EvidenceError('approved Ciuki portrait region mismatch')
    region = desktop_portrait_region(shifts[0],root)
    changed = sum(bp[(y*width+x)*3:(y*width+x)*3+3] != pixels[(y*width+x)*3:(y*width+x)*3+3]
                  for y in range(height//2,height//2+16) for x in range(width//2,width//2+8))
    if changed < 16:raise EvidenceError('post-fault cursor footprint did not change')
    return {'before_ppm_sha256':sha(before),'ppm_sha256':sha(after),'width':width,'height':height,
            'portrait_array_sha256':converter.ARRAY_SHA256,'portrait_region':list(region),
            'portrait_pixels_checked':len(cells),'cursor_changed_pixels':changed}


def observe_fullscreen_screen(before, after):
    """Exact whole-screen equality after a paused hardware round trip."""
    width, height, pixels = read_ppm(before)
    width2, height2, pixels2 = read_ppm(after)
    if (width, height) != (width2, height2) or pixels != pixels2:
        raise EvidenceError('full-screen VGA return changed the desktop screendump')
    if not any(pixels):
        raise EvidenceError('full-screen VGA return is an empty/black desktop')
    return {'equal': True, 'width': width, 'height': height,
            'pixels_sha256': hashlib.sha256(pixels).hexdigest()}


def observe_fullscreen_demo(before, after):
    width, height, pixels = read_ppm(before)
    width2, height2, pixels2 = read_ppm(after)
    if (width, height) != (width2, height2) or pixels == pixels2 or not any(pixels) or not any(pixels2):
        raise EvidenceError('full-screen DOOM demo did not produce changing VGA frames')
    return {'changed': True, 'width': width, 'height': height,
            'before_sha256': hashlib.sha256(pixels).hexdigest(),
            'after_sha256': hashlib.sha256(pixels2).hexdigest()}


def observe_window_demo(before, after, seconds, attempt):
    """f3-61d: the DOS window of a game whose full screen was refused. The
    two desktop screendumps (>= 5 s apart) must differ, and every changed
    pixel must fit one 640x480 DOS window client (the desktop clock is fixed
    under --test=vm-fullscreen; nothing else animates)."""
    width, height, pixels = read_ppm(before)
    width2, height2, pixels2 = read_ppm(after)
    if (width, height) != (width2, height2):raise EvidenceError('windowed DOS game screen geometry changed')
    changed = [i // 3 for i in range(0, len(pixels), 3) if pixels[i:i+3] != pixels2[i:i+3]]
    box = None
    if changed:
        xs = [i % width for i in changed]; ys = [i // width for i in changed]
        box = [min(xs), min(ys), max(xs) - min(xs) + 1, max(ys) - min(ys) + 1]
    inside = bool(box) and box[2] <= 640 and box[3] <= 480
    return {'changed': inside, 'changed_pixels': len(changed), 'box': box, 'seconds': round(seconds, 3),
            'attempt': attempt, 'width': width, 'height': height,
            'before_sha256': hashlib.sha256(pixels).hexdigest(), 'after_sha256': hashlib.sha256(pixels2).hexdigest()}


class WindowDemo:
    """f3-61d: `case=fullscreen continuation=windowed` (full screen refused,
    the game stays in its window). The full-screen demo pair is reported
    skipped; from the demo start ARM until the probe's verdict the runner
    compares a first desktop screendump with one taken every 5 s after it
    and stops at the first change inside a DOS window client."""
    INTERVAL = 5.0

    def __init__(self, directory):
        self.directory = directory; self.arm_at = None; self.base = None; self.base_at = None
        self.attempts = 0; self.result = None

    @staticmethod
    def windowed(parser):
        return any(r.get('event') == 'DATA' and r.get('case') == 'fullscreen' and r.get('continuation') == 'windowed'
                   for r in parser.records)

    def step(self, parser, qmp, now):
        if self.result and self.result['changed']:return
        if any(r.get('event') == 'DATA' and r.get('case') == 'verdict' for r in parser.records):return
        if not any(r.get('event') == 'ARM' and r.get('action') == 'fullscreen_demo_start' for r in parser.records):return
        if self.arm_at is None:self.arm_at = now
        if self.base is None:
            if now - self.arm_at < 1.0:return
            self.base = self.directory / 'window-demo-0.ppm'
            qmp.command('screendump', {'filename': str(self.base)}); self.base_at = now
            return
        if now - self.base_at < self.INTERVAL * (self.attempts + 1):return
        self.attempts += 1
        shot = self.directory / f'window-demo-{self.attempts}.ppm'
        qmp.command('screendump', {'filename': str(shot)})
        self.result = observe_window_demo(self.base, shot, now - self.base_at, self.attempts)


def observe_window_screen(path, spec, arm):
    """f3-02 DOS window: the composited 640x480 client region of a QMP
    screendump, as little-endian XRGB rows, must hash to the suite's golden
    frame and to the frame the controller reported in its ARM record."""
    width,height,pixels = read_ppm(path)
    try:
        x0,y0 = (int(v) for v in spec['origin']);w,h = (int(v) for v in spec.get('size',(640,480)))
        golden = spec['digest']
    except (KeyError,TypeError,ValueError) as error:raise EvidenceError('invalid window_screen specification') from error
    if x0 < 0 or y0 < 0 or x0+w > width or y0+h > height:raise EvidenceError('DOS window region outside the screen')
    digest = hashlib.sha256()
    for y in range(y0,y0+h):
        row = pixels[((y*width)+x0)*3:((y*width)+x0+w)*3]
        xrgb = bytearray(w*4)
        xrgb[0::4] = row[2::3];xrgb[1::4] = row[1::3];xrgb[2::4] = row[0::3]
        digest.update(xrgb)
    observed = digest.hexdigest()
    if observed != golden or observed != arm.get('digest'):raise EvidenceError('DOS window region mismatch')
    return {'ppm_sha256':sha(path),'width':width,'height':height,'region':[x0,y0,w,h],'digest':observed}


# Normal boot (test-architecture.md, "Normal boot cases"): QEMU starts without
# the fw_cfg item, so the loader's menu times out and the kernel takes the
# production path (drivers, storage, files, audio, supervisor -> /Programs/desktop)
# instead of probes_main's probe path. No CIUKI_TEST records are expected; the
# evidence is the ordered serial milestones, the absence of the negative lines
# and one screendump. Every pattern is anchored at the start of a line (CR/LF
# removed), so text in the middle of a line never matches.
NORMAL_BOOT_KIND = 'normal-boot'
# Host deadline of a normal boot (2026-10-25, QEMU fb12caae): the case
# timeout counts from the loader's source selection (L:SELECT_SOURCE=menu),
# not from QEMU launch; the phase before it has its own bound. The loader's
# 3 s boot menu (src/boot/ciukldr/menu.inc deadline_start/deadline_expired)
# busy-polls INT 16h AH=01, the COM1 LSR and the BIOS tick at 0:046Ch with
# no HLT. Under the profiles' -icount shift=1,sleep=on virtual time advances
# 2 ns per executed instruction and at real speed only while the CPU sleeps
# (https://www.qemu.org/docs/master/system/qemu-manpage.html, -icount), so
# the 3 s wait is ~1.5e9 instructions, which TCG with -d nochain executes in
# 270.1-273.9 host seconds (f0-smoke 5b7cef8b, 9948c446, fb12caae). Counted
# from launch, the 300 s case budget left 2.8 s after the 8 s settle, and a
# 3.7 s slower menu failed fb12caae 7.9 s after the desktop started.
NORMAL_BOOT_LOADER_SECONDS = 600
NORMAL_BOOT_MILESTONES = (
    ('loader_banner', re.compile(rb'L:CPU signature=')),
    ('loader_source', re.compile(rb'L:SELECT_SOURCE=menu$')),
    ('kernel_banner', re.compile(rb'Ciuki VMM F0 build ([!-~]+) - CiukiOS$')),
    # sec-user-06: on images with the trusted LOGON service PID 1 starts LOGON
    # (supervisor.c "trusted logon pid=") and LOGON's SESSION_LAUNCH publishes
    # the desktop (security.c "[security] session S desktop pid="); the
    # autologon of the ready image's CiukiUser reaches it without input.
    ('desktop_spawn', re.compile(rb'\[supervisor\] bootstrap: (?:spawning /Programs/desktop|trusted logon pid=[0-9]+)(?: |$)')),
    ('desktop_pid', re.compile(rb'(?:\[supervisor\]|\[security\] session [0-9]+) desktop pid=([0-9]+) pgid=([0-9]+)(?: |$)')),
)
# On a LOGON image the desktop composes concealed; LOGON shows it (console
# leave) and logs "session S running" (apps/logon/coordinator.c). The screen
# settles from that line there, not from the desktop pid.
NORMAL_BOOT_SESSION = re.compile(rb'\[user [0-9]+\] \[logon\] session [0-9]+ running uid=[0-9]+(?: |$)')
NORMAL_BOOT_NEGATIVE = (
    ('panic', re.compile(rb'Ciuki VMM (?:panic|double fault)')),
    ('panic', re.compile(rb'CIUKI_TEST .* (?:probe=panic|event=PANIC)(?: |$)')),
    ('test_record', re.compile(rb'CIUKI_TEST ')),
    ('test_request_source', re.compile(rb'L:SELECT_SOURCE=(?!menu$)')),
    ('loader_refusal', re.compile(rb'(?:CIUKI: |L:SELECT_ERROR)')),
    ('safe_mode', re.compile(rb'L:SAFE=1')),
    ('desktop_unavailable', re.compile(rb'\[supervisor\] desktop unavailable')),
    ('desktop_stopped', re.compile(rb'\[supervisor\] desktop stopped')),
)
NORMAL_BOOT_CASE_KEYS = {'id','kind','probe','profile','timeout','expected','attempt','boot_kind','_smoke','_run_id','usb','i8042'}
NORMAL_BOOT_EXPECTED_KEYS = {'evidence_kind','settle_seconds','screen'}
# Colours drawn by apps/desktop in its default theme (start-orb.h
# DESK_TOPBAR_BASE/DESK_TASKBAR_BASE/DESK_START_*; theme.c "Ciuki Blue" topbar,
# topbar_edge, taskbar, start, desktop, painted by compositor.c desk_composite
# and desk_shell_draw and by shell.c draw_start, the Start tab at the left end
# of the top bar: a soft gradient within the tolerance of its base colour)
# and by the kernel console (src/kernel/core/console.c fg/bg, output.c panic
# background). test_normal_boot.py checks these literals against those
# sources. A persisted non-default theme (/system/settings/desktop.cfg) is
# outside this heuristic: test images carry no settings file.
# fx-startbar: the top bar is 24 rows, the bottom taskbar 32 (its minimum).
DESK_BAR_ROWS = desktop_orb_geometry()['bar_height']
DESK_TASKBAR_ROWS = desktop_orb_geometry()['taskbar_height']
DESK_TOP_BAR = 0x203a50
DESK_TOP_BAR_EDGE = 0x0f1e2a
DESK_TASKBAR = 0xb8c9d9
DESK_START = 0x3b6a9c
DESK_MENU_FACE = 0xdce4ec


def desk_mix(a, b, alpha):
    """apps/desktop/theme.c desk_mix: a over b with alpha/255, rounded."""
    if alpha >= 255: return a & 0xffffff
    if not alpha: return b & 0xffffff
    out = 0
    for shift in (0, 8, 16):
        out |= ((((a >> shift) & 255) * alpha + ((b >> shift) & 255) * (255 - alpha) + 127) // 255) << shift
    return out


def bar_surface_rows(base, rows, outline=None):
    """The 32-bpp row colours of a shell bar painted by theme.c desk_paint_bar
    (f2-83): a two-stop gradient between base+20 % white and base+20 % black,
    a 28 % light top edge, a 28 % dark bottom edge and two inner shadow rows.
    The top bar's bottom row is its outline (theme.c desk_paint_topbar).
    The RGB565 framebuffer dithers each row around these values within the
    per-channel tolerance."""
    top, bottom = desk_mix(0xffffff, base, 20), desk_mix(0, base, 20)
    out = []
    for row in range(rows):
        face = desk_mix(bottom, top, row * 255 // (rows - 1) if rows > 1 else 0)
        if row == 0: face = desk_mix(0xffffff, face, 28)
        elif row == rows - 1: face = outline if outline is not None else desk_mix(0, face, 28)
        elif row <= 2: face = desk_mix(0, face, 8 if row == 1 else 4)
        out.append(face)
    return tuple(out)


DESK_TOP_BAR_SURFACE = bar_surface_rows(DESK_TOP_BAR, DESK_BAR_ROWS, DESK_TOP_BAR_EDGE)
DESK_TASKBAR_SURFACE = bar_surface_rows(DESK_TASKBAR, DESK_TASKBAR_ROWS)
DESK_START_BOX = tuple(desktop_orb_geometry()['orb_box'])
def start_button_rows():
    """fx-startbar: the Start tab's face rows (apps/desktop/shell.c start_face
    and draw_start): closed, a gradient from base+52/255 white to base+48/255
    black with a gloss (white, 30/255 at the top) fading over the upper half;
    open, the Start menu's surface (desk_paint_bar's top colour over the
    menu base, HILITE 60/255 over FACE) darkened 28/255 at the top and pressed
    in by 80, 48, 26, 12, 4/255 black over the first five rows."""
    h = DESK_START_BOX[3]; out = []
    top, bottom = desk_mix(0xffffff, DESK_START, 52), desk_mix(0, DESK_START, 48)
    for y in range(h):
        face = desk_mix(bottom, top, y*255//(h-1))
        if y < h//2: face = desk_mix(0xffffff, face, 30*(h//2-y)//(h//2))
        out.append(face)
    menu = desk_mix(0xffffff, desk_mix(0xffffff, DESK_MENU_FACE, 60), 20)
    top = desk_mix(0, menu, 28)
    for y in range(h):
        face = desk_mix(menu, top, y*255//(h-1))
        if y < 5: face = desk_mix(0, face, (80, 48, 26, 12, 4)[y])
        out.append(face)
    return tuple(out)


# Representative mid-row faces, menu closed / open.
DESK_START_BUTTON = (start_button_rows()[DESK_START_BOX[3]//2], start_button_rows()[DESK_START_BOX[3] + DESK_START_BOX[3]//2])
DESK_START_GRADIENT = start_button_rows()


DESK_BACKGROUND = 0x2b4a63
CONSOLE_COLOURS = (0x10243c, 0xe8e8e8, 0x800000)  # console bg, fg, panic bg
SCREEN_TOLERANCE = 8  # per channel: also accepts a 16-bpp (565) framebuffer


def case_kind(case):
    """'probe' (fw_cfg request, CIUKI_TEST evidence) or 'normal-boot'.

    Probe cases are unchanged: they carry no 'kind' and every existing check
    applies to them. A normal-boot case is an allowlist of keys: no selector,
    stimulus, fixture, patch, fault, reboot sequence or device exception.
    Input topology (usb/i8042) may be declared as on a profile.
    """
    # This must precede the ordinary probe return and every kind's validator:
    # probe schemas otherwise allow arbitrary keys, including drain_policy.
    quiesce.validate_drain_policy(case)
    kind = case.get('kind')
    if kind is None and case.get('probe') != NORMAL_BOOT_KIND:return 'probe'
    if kind == setup_cd.KIND:return setup_cd.validate_case(case)
    if kind == setup_install.KIND:return setup_install.validate_case(case)
    if kind == iso_selftest.KIND:return iso_selftest.validate_case(case)
    if kind == acceptance.KIND:
        # fx-accept: a normal boot driven like a user, judged on serial lines.
        if 'update' in case:
            # fx-updatedist round 3: the CiukiOS Update scenarios (steps generated from the signed inputs).
            import update_scenario
            return update_scenario.validate_case(case,ROOT)
        if '_dos_gameplay' in case:
            import dos_gameplay
            return dos_gameplay.validate_case(case,ROOT)
        if '_dos_calibrate' in case:
            # fx-calibrate-tool: an installer exploration (dos_calibrate.py explore).
            import dos_calibrate
            return dos_calibrate.validate_case(case,ROOT)
        return acceptance.validate_case(case,ROOT)
    if kind in win32_runner.KINDS:
        # f5-17B installers/titles tiers: structural validation here, the
        # screen pins and probe registration at boot time (not_run, never pass).
        win32_runner.validate_case(case,ROOT);return kind
    if kind != NORMAL_BOOT_KIND or case.get('probe') != NORMAL_BOOT_KIND:
        raise res.Refusal('normal-boot case needs kind and probe "normal-boot"; unknown case kind: '+str(kind))
    extra = sorted(set(case)-NORMAL_BOOT_CASE_KEYS)
    if extra:raise res.Refusal('normal-boot case refuses keys: '+', '.join(extra))
    if case.get('boot_kind','cold') != 'cold':raise res.Refusal('normal-boot case is a cold boot')
    expected = case.get('expected')
    if not isinstance(expected,dict) or set(expected)-NORMAL_BOOT_EXPECTED_KEYS or expected.get('evidence_kind') != NORMAL_BOOT_KIND:
        raise res.Refusal('normal-boot expected declares only evidence_kind "normal-boot", settle_seconds and screen')
    settle = expected.get('settle_seconds')
    if type(settle) not in (int,float) or not 0 < settle <= 60:raise res.Refusal('normal-boot settle_seconds must be in (0, 60]')
    if type(case.get('timeout')) is not int or case['timeout'] <= settle:raise res.Refusal('normal-boot timeout must exceed the settle time')
    screen = expected.get('screen',{})
    geometry = screen.get('geometry') if isinstance(screen,dict) else None
    if not isinstance(screen,dict) or set(screen)-{'geometry'} or geometry is not None and (
            not isinstance(geometry,list) or len(geometry) != 2 or any(type(v) is not int for v in geometry) or
            not 256 <= geometry[0] <= 2048 or not 300 <= geometry[1] <= 2048):
        raise res.Refusal('normal-boot screen declares only geometry [width, height]')
    return NORMAL_BOOT_KIND


class NormalBootParser:
    """Serial evidence of a boot without a test request.

    Milestones must appear once each, in declared order. A negative line is
    recorded as the failure at once; the runner raises it after a short grace
    so the lines that follow it (a PANIC record's reason) reach serial.log.
    """
    def __init__(self, run_id, probe=NORMAL_BOOT_KIND, clock=None):
        self.run_id = run_id; self.probe = probe; self.clock = clock
        self.records = []; self.milestones = {}; self.failure = None
        self.terminal = None; self.not_run_subcases = []; self.lines = 0
    def feed(self, raw):
        self.lines += 1
        line = raw.removesuffix(b'\n').removesuffix(b'\r')
        def record(event, name, **fields):
            row = {'event':event, 'name':name, 'serial_line':self.lines,
                   'text':line[:240].decode('ascii','backslashreplace'), **fields}
            if self.clock:row['host_elapsed_seconds'] = round(self.clock(),3)
            self.records.append(row);return row
        for name, pattern in NORMAL_BOOT_NEGATIVE:
            if pattern.match(line):
                row = record('NEGATIVE', name)
                if self.failure is None:self.failure = row
                return row
        for name, pattern in NORMAL_BOOT_MILESTONES:
            match = pattern.match(line)
            if not match:continue
            if name in self.milestones:
                row = record('NEGATIVE', 'repeated_milestone', milestone=name)
                if self.failure is None:self.failure = row
                return row
            fields = {'build_id':match[1].decode('ascii')} if name == 'kernel_banner' else \
                     {'pid':int(match[1]), 'pgid':int(match[2])} if name == 'desktop_pid' else {}
            self.milestones[name] = row = record('MILESTONE', name, **fields)
            return row
        if NORMAL_BOOT_SESSION.match(line) and 'session_running' not in self.milestones:
            self.milestones['session_running'] = row = record('MILESTONE', 'session_running')
            return row
        return None
    @property
    def logon(self):return 'trusted logon' in self.milestones.get('desktop_spawn',{}).get('text','')
    @property
    def desktop_seen(self):
        return 'desktop_pid' in self.milestones and (not self.logon or 'session_running' in self.milestones)
    def failure_reason(self):
        f = self.failure
        return f"normal boot: {f['name']} at serial line {f['serial_line']}: {f['text']}"
    def check(self, expected=None):
        if self.failure:raise EvidenceError(self.failure_reason())
        previous = 0
        for name, _ in NORMAL_BOOT_MILESTONES:
            row = self.milestones.get(name)
            if row is None:raise EvidenceError('missing normal-boot milestone: '+name)
            if row['serial_line'] <= previous:raise EvidenceError('normal-boot milestone out of order: '+name)
            previous = row['serial_line']
        if self.logon:
            row = self.milestones.get('session_running')
            if row is None:raise EvidenceError('missing normal-boot milestone: session_running')
            if row['serial_line'] <= previous:raise EvidenceError('normal-boot milestone out of order: session_running')
        return True
    def summary(self):
        desktop = self.milestones.get('desktop_pid',{})
        return {'milestones':{name:{k:v for k,v in row.items() if k not in ('event','name')}
                              for name,row in self.milestones.items()},
                'negative_lines':[r for r in self.records if r['event'] == 'NEGATIVE'],
                'kernel_build_id':self.milestones.get('kernel_banner',{}).get('build_id'),
                'desktop_pid':desktop.get('pid'), 'desktop_pgid':desktop.get('pgid'),
                'ciuki_test_records':sum(r['name'] in ('panic','test_record') and r['text'].startswith('CIUKI_TEST ')
                                         for r in self.records)}


def normal_boot_regions(width, height):
    """(name, box, colours, bound, limit, step): cheap layout facts of the
    shell desktop, never a full-frame digest (the taskbar clock changes).
    The top bar regions start right of the Ciuki button, which has its own."""
    x, y, w, h = DESK_START_BOX
    left = x+w+4; top = max(min(width,256),left+64)
    return (('top_bar',(left,0,top-left,DESK_BAR_ROWS),DESK_TOP_BAR_SURFACE,'min',0.5,1),
            ('console_absent',(left,0,top-left,DESK_BAR_ROWS),CONSOLE_COLOURS,'max',0.02,1),
            ('taskbar',(0,height-DESK_TASKBAR_ROWS,width,DESK_TASKBAR_ROWS),DESK_TASKBAR_SURFACE,'min',0.5,1),
            ('start_button',DESK_START_BOX,DESK_START_BUTTON+DESK_START_GRADIENT,'min',0.4,1),
            # Heuristic 3: the default wallpaper is the owner's Ciuk2 scene, so the
            # work area is only required to be free of the kernel console colours.
            ('background',(0,DESK_BAR_ROWS,width,height-DESK_BAR_ROWS-DESK_TASKBAR_ROWS),CONSOLE_COLOURS,'max',0.02,2))


def colour_fraction(pixels, width, box, colours, step=1, tolerance=SCREEN_TOLERANCE, exclude=()):
    def near(cs):
        return {(r,g,b) for c in cs
                for r in range(max(0,(c>>16&255)-tolerance),min(255,(c>>16&255)+tolerance)+1)
                for g in range(max(0,(c>>8&255)-tolerance),min(255,(c>>8&255)+tolerance)+1)
                for b in range(max(0,(c&255)-tolerance),min(255,(c&255)+tolerance)+1)}
    accepted = near(colours) - near(exclude)
    x0, y0, w, h = box; matched = total = 0
    for y in range(y0,y0+h,step):
        row = pixels[(y*width+x0)*3:(y*width+x0+w)*3]
        for pixel in zip(row[0::3*step],row[1::3*step],row[2::3*step]):
            total += 1; matched += pixel in accepted
    return matched/total if total else 0.0


def observe_normal_boot_screen(path, spec):
    """Taskbar, Ciuki button (top-left), top bar and background colours of
    the shell desktop; the top bar must not show the kernel console colours.
    Heuristic 2: the Ciuki button moved from the taskbar to the top bar;
    3: the work area shows the default wallpaper (Ciuk2), not the desktop colour."""
    width, height, pixels = read_ppm(path)
    observed = {'artifact':Path(path).name, 'ppm_sha256':sha(path), 'width':width, 'height':height,
                'heuristic':'normal-boot-desktop-3', 'colour_tolerance':SCREEN_TOLERANCE,
                'regions':{}, 'failures':[]}
    geometry = spec.get('geometry')
    if geometry is not None and [width,height] != list(geometry):
        observed['failures'].append(f'geometry {width}x{height} differs from declared {geometry[0]}x{geometry[1]}')
        return observed
    for name, box, colours, bound, limit, step in normal_boot_regions(width,height):
        # fx-startbar: the open Start tab is the light menu surface; pixels
        # that could equally be console text never count for it.
        fraction = colour_fraction(pixels,width,box,colours,step,exclude=CONSOLE_COLOURS if name == 'start_button' else ())
        observed['regions'][name] = {'box':list(box), 'colours':['%06x'%c for c in colours],
                                     bound:limit, 'fraction':round(fraction,4), 'sample_step':step}
        if bound == 'min' and fraction < limit or bound == 'max' and fraction > limit:
            observed['failures'].append(name)
    return observed


def desktop_interaction(records):
    """Cross-record checks bind the guest interaction to its stimulus ARM."""
    def one(event, **fields):
        rows=[r for r in records if r.get('event')==event and r.get('server')=='desktop'
              and all(r.get(k)==v for k,v in fields.items())]
        if len(rows)!=1:raise EvidenceError('missing/duplicate desktop interaction record')
        return rows[0]
    arm=one('ARM',action='post_fault_input')
    before=one('DATA',case='interaction',stage='before')
    after=one('DATA',case='interaction',stage='after')
    # Field parsing only: a contract failure below must keep its own message
    # (EvidenceError is a ValueError, so it may not be raised inside this try).
    try:
        baseline={k:(arm[k],before[k]) for k in ('presents','input_events','pixel_digest')}
        counts={k:(int(before[k]),int(after[k])) for k in ('presents','input_events')}
        digests=(before['pixel_digest'],after['pixel_digest'])
        kinds={k:int(after[k]) for k in ('keys','motion','buttons')}
    except (KeyError,ValueError) as error:raise EvidenceError('invalid desktop interaction fields') from error
    for key,(armed,base) in baseline.items():
        if armed!=base:raise EvidenceError(f'desktop interaction baseline differs from ARM: {key}')
    for key,(old,new) in counts.items():
        if new<=old:raise EvidenceError(f'desktop interaction counter did not increase: {key} {old}->{new}')
    if digests[0]==digests[1]:raise EvidenceError('desktop interaction digest did not change')
    if kinds['keys']<2 or kinds['motion']<1 or kinds['buttons']<2:
        raise EvidenceError('desktop did not consume every input kind: '+' '.join(f'{k}={v}' for k,v in kinds.items()))
    return {'before':{k:before[k] for k in ('presents','input_events','pixel_digest')},
            'after':{k:after[k] for k in ('presents','input_events','pixel_digest','keys','motion','buttons')}}


def atomic_write(path,text):
    """Write-then-rename so concurrent slots never expose a torn summary.json."""
    path=Path(path);tmp=path.with_name(f'.{path.name}.{os.getpid()}.tmp')
    tmp.write_text(text);os.replace(tmp,path)


# fx-acc10: the FUSE export's teardown. qemu-storage-daemon unmounts only in
# its export delete, which runs after every in-flight FUSE request has dropped
# its reference (block/export/fuse.c fuse_export_delete; the mount options
# carry no auto_unmount). A daemon killed before that, or one that dies,
# leaves the mountpoint mounted with a dead connection (ENOTCONN), and
# unlinking a mountpoint is EBUSY (unlink(2)). On beta-img9/img10 three DOS
# cases (duke3d 888119d6, cosmo 503167f9, keen4 3adb48f7) ended 2.4-2.5 s
# after the export started: the old 2 s SIGTERM grace expired, SIGKILL left
# the mount, and the run failed on EBUSY after its checks had all passed.
# The grace is longer; a mount still present after the daemon is gone is
# detached lazily (fusermount3 -u -z, as libfuse itself unmounts for an
# unprivileged user) and recorded in export.log, never a failure of the case.
FUSE_STOP_GRACE=10.0
FUSE_UNLINK_RETRY=2.0


def _daemon_state(pid):
    """Thread states and wait channels of a daemon that ignored SIGTERM."""
    states=[]
    for task in sorted(Path(f'/proc/{pid}/task').glob('*')):
        try:
            stat=(task/'stat').read_text();state=stat[stat.rindex(')')+2:].split(' ',1)[0]
            wchan=(task/'wchan').read_text().strip() or '-'
        except (OSError,ValueError):continue
        states.append(f'{task.name}:{state}:{wchan}')
    return ' '.join(states) or 'unknown'


def stop_fuse_export(process,target,log,grace=None,retry=None,clock=time.monotonic,sleep=time.sleep):
    """Stop the export daemon and remove its mountpoint file; returns the record."""
    grace=FUSE_STOP_GRACE if grace is None else grace
    retry=FUSE_UNLINK_RETRY if retry is None else retry
    record={'killed':False,'detached':False}
    def note(text):
        try:log.write(('[runner] '+text+'\n').encode());log.flush()
        except (OSError,ValueError):pass
    start=clock()
    if process.poll() is None:process.terminate()
    try:process.wait(timeout=grace)
    except subprocess.TimeoutExpired:
        note('qemu-storage-daemon pid %d ignored SIGTERM for %.1f s (threads %s); SIGKILL'%(process.pid,grace,_daemon_state(process.pid)))
        process.kill();process.wait(timeout=5);record['killed']=True
    record['stop_seconds']=round(clock()-start,3)
    if res.fuse_mounted(target):
        record['detached']=res.fuse_detach(target)
        note('FUSE mount left on %s after the daemon exited (status %s); lazy unmount %s'%(
            target.name,process.returncode,'done' if record['detached'] else 'FAILED'))
    until=clock()+retry
    while True:
        try:target.unlink(missing_ok=True);break
        except OSError as error:
            if error.errno!=errno.EBUSY or clock()>=until:
                raise res.Refusal('runner cleanup: %s stays mounted after the export daemon exited (%s)'%(target,error)) from error
            if res.fuse_mounted(target):res.fuse_detach(target)
            sleep(.05)
    return record


class Host:
    """Production boundary; host tests substitute only this boundary."""
    def preflight(self,root): return res.preflight(root)
    def launch(self,args,cwd):
        return lifetime.spawn(args,cwd=cwd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    def verify(self,unit): return res.verify_scope(unit)
    def connect_qmp(self,path,log): return QMP(path,log)
    def unowned_qemu_count(self): return res.qemu_count()
    def own_qemu_count(self,unit): return res.qemu_count(unit)
    def kill_scope(self,unit,sig):
        lifetime.run(['systemctl','--user','kill','--kill-whom=all','--signal='+sig,unit],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,timeout=3,_cleanup=True)
    def scope_pids(self,path):
        if path is None or not path.exists(): return []
        result=[]
        for p in [path/'cgroup.procs',*path.glob('**/cgroup.procs')]:
            try:result.extend(int(v) for v in p.read_text().split())
            except OSError as error:
                # A scope may vanish between lookup/open/read after QEMU's
                # self-reset. kernfs reports ENODEV for an inactive node:
                # https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/fs/kernfs/file.c
                if error.errno not in (errno.ENOENT,errno.ENODEV): raise
                continue
        return sorted(set(result))

    def fat_fixture(self,fixture,directory,index):
        kind=fixture['fat_type'];sizes={12:4*1024**2,16:32*1024**2,32:64*1024**2}
        if kind not in sizes or fixture.get('seed')!=1:raise res.Refusal('unsupported FAT fixture type/seed')
        image=directory/f'fixture-{index}.img'
        with image.open('wb') as stream:stream.truncate(sizes[kind])
        geometry=self.checker(['mkfs.fat','--invariant','-v','-F',str(kind),'-i','00000001',str(image)],directory)
        if geometry['returncode']:raise res.Refusal('mkfs.fat fixture generation failed')
        source=directory/f'fixture-{index}.txt';source.write_bytes(b'Ciuki F1 independent fixture seed=1\n'*128)
        os.utime(source,(946684800,946684800))
        copied=self.checker(['mcopy','-i',str(image),str(source),'::/Ciuki long fixture.txt'],directory)
        if copied['returncode']:raise res.Refusal('mtools fixture copy failed')
        # f1-78/f2-79: a populated volume (root files and named sub-directories)
        # reproduces the AutoPlay scan of a real stick; deterministic names,
        # contents and timestamps keep the fixture reproducible.
        populate={'': fixture.get('files',0), **fixture.get('subdirs',{})}
        for folder,count in populate.items():
            if type(count) is not int or count<0 or count>2048 or (folder and not re.fullmatch(r'[A-Z0-9]{1,8}',folder)):
                raise res.Refusal('fixture files/subdirs: counts 0..2048, 8.3 upper-case folder names')
            if not count:continue
            # mtools: a sub-directory is copied recursively from a host tree
            # (a trailing-slash target silently copies nothing).
            batch=directory/f'fixture-{index}-tree'/(folder or 'ROOT');batch.mkdir(parents=True,exist_ok=True)
            names=[]
            for n in range(count):
                ext={'MUSIC':'MP3','PICTURES':'BMP'}.get(folder,'TXT')
                name=batch/f'F{n:05d}.{ext}';name.write_bytes(f'Ciuki fixture {folder or "root"} file {n}\n'.encode()*4)
                os.utime(name,(946684800,946684800));names.append(str(name))
            os.utime(batch,(946684800,946684800))
            if folder:copied=self.checker(['mcopy','-s','-i',str(image),str(batch),'::/'],directory)
            else:
                copied={'returncode':0}
                for start in range(0,len(names),256):
                    copied=self.checker(['mcopy','-i',str(image),*names[start:start+256],'::/'],directory)
                    if copied['returncode']:break
            if copied['returncode']:raise res.Refusal('mtools fixture population failed')
        fat_fixtures.normalize_seed(image, fixture.get('corruption')=='torn-sector')
        listing=self.checker(['mdir','-i',str(image),'::/'],directory)
        if listing['returncode']:raise res.Refusal('mtools fixture listing failed')
        checked=self.checker(['fsck.fat','-n',str(image)],directory)
        if checked['returncode']:raise res.Refusal('independent fixture fsck failed')
        manifest={'path':str(image),'size':image.stat().st_size,'geometry':geometry,
                  'listing':listing,'checker':checked,'seed_sha256':sha(image)}
        if fixture.get('corruption'):
            manifest['corruption']=fat_fixtures.corrupt(image,fixture['corruption'])
            manifest['patched_sectors']=manifest['corruption']['patched_sectors']
            manifest['corruption_checker']=self.checker(['fsck.fat','-n',str(image)],directory)
            manifest['checker_classification']=fat_fixtures.validate_checker(fixture['corruption'],manifest['corruption_checker'])
        manifest['sha256']=sha(image)
        return manifest
    def sector_digest(self,image,directory,lba,count,fmt):
        # qemu-img dd opens its input read-only; export only the measured sectors.
        if type(lba) is not int or type(count) is not int or lba<0 or not 1<=count<=128:
            raise res.Refusal('invalid digest sector range')
        info=json.loads(lifetime.check_output(['qemu-img','info','-f',fmt,'--output=json',str(image)],timeout=10))
        if (lba+count)*512>info['virtual-size']:raise res.Refusal('digest sector range outside image')
        target=directory/'digest-sectors.raw'
        try:
            view={'driver':'raw','offset':lba*512,'size':count*512,
                  'file':{'driver':fmt,'file':{'driver':'file','filename':str(image)}}}
            lifetime.run(['qemu-img','dd','bs=512',f'count={count}',
                            'if=json:'+json.dumps(view,separators=(',',':')),'of='+str(target)],
                           check=True,capture_output=True,timeout=10)
            if target.stat().st_size!=count*512:raise res.Refusal('short digest sector export')
            return {'size':target.stat().st_size,'sha256':sha(target)}
        finally:target.unlink(missing_ok=True)
    def file_digest(self,volume,directory,path):
        # Hash bytes, including NUL/non-UTF8, without decoding or logging content.
        # Streamed into the hash (no host copy), bounded at 256 MiB: acc-disk-resize plants
        # a 32 MiB file, which the former 16 MiB RLIMIT_FSIZE copy reported as missing.
        import hashlib
        cap=256*1024**2; digest=hashlib.sha256(); size=0
        with lifetime.managed_process(['mtype','-i',str(volume),'::'+path],stdout=subprocess.PIPE,stderr=subprocess.DEVNULL) as proc:
            while True:
                chunk=proc.stdout.read(1<<20)
                if not chunk:break
                size+=len(chunk)
                if size>cap:raise res.Refusal('digest file exceeds 256 MiB')
                digest.update(chunk)
            if proc.wait(timeout=30)!=0:raise subprocess.CalledProcessError(proc.returncode,'mtype')
        return {'size':size,'sha256':digest.hexdigest()}
    def overlay_read(self,overlay,offset,length):
        output=lifetime.check_output(['qemu-io','-r','-f','qcow2','-c',f'read -v {offset} {length}',str(overlay)],text=True,timeout=10)
        data=bytearray()
        for line in output.splitlines():
            if re.match(r'^[0-9a-fA-F]+:',line):
                data.extend(bytes.fromhex(line.split(':',1)[1].lstrip().split('  ',1)[0].strip()))
        if len(data)!=length:raise res.Refusal('qemu-io readback length mismatch')
        return bytes(data)
    def overlay_write(self,overlay,offset,payload,length):
        # qemu-io parses its -c string itself; use relative generated payload names.
        lifetime.run(['qemu-io','-f','qcow2','-c',f'write -s {payload.name} {offset} {length}','-c','flush',str(overlay)],
                       cwd=payload.parent,check=True,stdout=subprocess.DEVNULL,timeout=10)
    @contextmanager
    def export_readonly(self,overlay,directory,offset,size):
        """A FUSE raw slice, never an image conversion or writable mount."""
        with self._export_volume(overlay,directory,offset,size,False) as target:
            yield target
    @contextmanager
    def export_writable(self,overlay,directory,offset,size):
        """Offline fixture staging in this run's qcow2 overlay only."""
        directory=Path(directory).resolve();overlay=Path(overlay).resolve()
        if not overlay.is_relative_to(directory) or overlay.suffix!='.qcow2':
            raise res.Refusal('writable export requires a run overlay')
        dos_fixtures.check_output(directory,ROOT)
        with self._export_volume(overlay,directory,offset,size,True) as target:
            yield target
    @contextmanager
    def _export_volume(self,overlay,directory,offset,size,writable):
        if type(offset) is not int or type(size) is not int or offset<0 or size<=0 or offset%512 or size%512:
            raise res.Refusal('invalid export extent')
        target=directory/'check-volume.raw';target.touch(exist_ok=False)
        args=['qemu-storage-daemon','--blockdev',json.dumps({'driver':'qcow2','node-name':'overlay','read-only':not writable,
              'file':{'driver':'file','filename':str(overlay)}}),'--blockdev',json.dumps({'driver':'raw','node-name':'volume',
              'file':'overlay','offset':offset,'size':size,'read-only':not writable}),
              '--export',f'type=fuse,id=checker,node-name=volume,mountpoint={target},writable={"on,writethrough=on" if writable else "off"},allow-other=off']
        with (directory/'export.log').open('wb') as log:
            process=lifetime.spawn(args,stdout=log,stderr=subprocess.STDOUT)
            try:
                deadline=time.monotonic()+5
                while target.stat().st_size!=size:
                    if process.poll() is not None or time.monotonic()>=deadline:raise res.Refusal('FUSE export unavailable')
                    time.sleep(.025)
                yield target
            finally:
                stop_fuse_export(process,target,log)
    def checker(self,args,directory,timeout=30):
        # Bound output on disk, using the same cap as the guest collector.
        # fx-accextend: fsck.fat -n of a 64 GiB FAT32 volume needs more than the default 30 s.
        import resource
        def limits():resource.setrlimit(resource.RLIMIT_FSIZE,(res.LOG_CAP,res.LOG_CAP))
        with (directory/'checker.log').open('wb') as log:
            checked=lifetime.run(args,stdout=log,stderr=subprocess.STDOUT,timeout=timeout,preexec_fn=limits)
        output=(directory/'checker.log').read_text(errors='replace')
        return {'arguments':args,'returncode':checked.returncode,'output':output,'output_sha256':sha(directory/'checker.log')}


def teardown(host,unit,process,qmp,cgroup):
    result={'qmp_quit':False,'terminated_scope':False,'killed_scope':False,'remaining_children':[], 'clean':False}
    if process is None:
        result['clean']=True;return result
    result['returncode_before_quit']=process.poll()
    if qmp and result['returncode_before_quit'] is None:
        result['qmp_quit_requested']=True
        try:qmp.command('quit');result['qmp_quit']=True
        except (OSError,RuntimeError,ValueError):pass
    def scope_pids():
        try:return host.scope_pids(cgroup)
        except (OSError,ValueError,RuntimeError) as error:
            message=str(error) or type(error).__name__
            errors=result.setdefault('pid_inspection_errors',[])
            if message not in errors:errors.append(message)
            return None  # Unknown ownership must fail closed and trigger kills.
    def finished(): return process.poll() is not None and scope_pids()==[]
    def wait_for(seconds):
        until=time.monotonic()+seconds
        while time.monotonic()<until:
            if finished(): return True
            time.sleep(.025)
        return finished()
    if not wait_for(2):
        try:host.kill_scope(unit,'SIGTERM')
        except (OSError,subprocess.SubprocessError) as error:result.setdefault('kill_errors',[]).append(str(error))
        result['terminated_scope']=True
        # Also reap the systemd-run wrapper we own (not another launcher).
        if process.poll() is None:
            try:os.killpg(process.pid,signal.SIGTERM)
            except ProcessLookupError:pass
        if not wait_for(2):
            try:host.kill_scope(unit,'SIGKILL')
            except (OSError,subprocess.SubprocessError) as error:result.setdefault('kill_errors',[]).append(str(error))
            result['killed_scope']=True
            try:os.killpg(process.pid,signal.SIGKILL)
            except ProcessLookupError:pass
            wait_for(2)
    try:process.wait(timeout=1)
    except subprocess.TimeoutExpired:pass
    result['remaining_children']=scope_pids()
    result['wrapper_returncode']=process.poll()
    result['clean']=finished() and not result.get('pid_inspection_errors')
    return result


def early_exit_reason(returncode):
    """Popen uses negative POSIX signal numbers; preserve the numeric status.

    https://docs.python.org/3/library/subprocess.html#subprocess.Popen.returncode
    The owned scope wrapper's status is the available QEMU exit evidence.
    """
    if returncode < 0:
        number = -returncode
        try: name = signal.Signals(number).name
        except ValueError: name = str(number)
        return f'QEMU/scope exited with signal {name} ({number}), status {returncode} before runner quit'
    return f'QEMU/scope exited with code {returncode} before runner quit'


def check_audio_wav(path, expected):
    """Bounded PCM16 stereo waveform evidence; no third-party FFT dependency."""
    import array
    import math
    if path.stat().st_size > 16 * 1024 * 1024:
        raise EvidenceError('audio capture exceeds 16 MiB')
    header_finalized = True
    try:
        with wave.open(str(path), 'rb') as capture:
            rate, count = capture.getframerate(), capture.getnframes()
            if capture.getnchannels() != 2 or capture.getsampwidth() != 2 or capture.getcomptype() != 'NONE':
                raise EvidenceError('audio capture must be uncompressed PCM16 stereo')
            if rate < 8000 or rate > 96000 or count > rate * 30:
                raise EvidenceError('audio capture rate/duration exceeds bounds')
            samples = array.array('h', capture.readframes(count))
    except wave.Error:
        # QEMU's wav audiodev leaves the RIFF/data sizes at zero when the
        # capture was not finalized (observed with QEMU 11 after a clean QMP
        # quit); the canonical 44-byte header is still complete, so the data
        # is the remainder of the file. Recorded as unfinalized evidence.
        raw = path.read_bytes()
        if len(raw) < 44 or raw[:4] != b'RIFF' or raw[8:16] != b'WAVEfmt ' or raw[36:40] != b'data':
            raise EvidenceError('not a WAVE file')
        fmt, channels, rate, bits = struct.unpack('<HHIxxxxxxH', raw[20:36])
        if fmt != 1 or channels != 2 or bits != 16: raise EvidenceError('audio capture must be uncompressed PCM16 stereo')
        header_finalized = False
        data = raw[44:len(raw) - (len(raw) - 44) % 4]
        count = len(data) // 4
        if rate < 8000 or rate > 96000 or count > rate * 30:
            raise EvidenceError('audio capture rate/duration exceeds bounds')
        samples = array.array('h', data)
    if sys.byteorder != 'little': samples.byteswap()
    if len(samples) != count * 2: raise EvidenceError('truncated audio capture')
    threshold = expected.get('silence_threshold', 16)
    first, last = None, None
    for i in range(count):
        if max(abs(samples[2*i]), abs(samples[2*i+1])) > threshold:
            if first is None: first = i
            last = i + 1
    if first is None: raise EvidenceError('audio capture is silent')
    duration = (last - first) / rate
    result = {'sample_rate':rate, 'capture_frames':count, 'first_active_frame':first,
              'active_frames':last-first, 'duration_seconds':duration, 'windows':[], 'header_finalized':header_finalized}
    failures = []
    if not expected['duration'][0] <= duration <= expected['duration'][1]: failures.append('duration')
    maximum = gap = 0
    for i in range(first, last):
        gap = gap + 1 if max(abs(samples[2*i]), abs(samples[2*i+1])) <= threshold else 0
        maximum = max(maximum, gap)
    result['max_stereo_gap_frames'] = maximum
    quantum = expected.get('quantum_frames', 256) * rate / 48000
    if maximum > quantum: failures.append('stereo gap')
    if len(expected['windows']) > 16: raise EvidenceError('too many audio analysis windows')
    for declaration in expected['windows']:
        if declaration['channel'] not in (0, 1): raise EvidenceError('invalid audio channel')
        start, end = (first + round(t * rate) for t in declaration['seconds'])
        if not first <= start < end <= last: raise EvidenceError('audio analysis window outside active capture')
        values = samples[2*start + declaration['channel']:2*end:2]
        rms = math.sqrt(sum(v*v for v in values) / len(values))
        observed = {'channel':declaration['channel'], 'seconds':declaration['seconds'], 'rms':rms}
        if not declaration['rms'][0] <= rms <= declaration['rms'][1]: failures.append('channel RMS')
        if 'frequency' in declaration:
            # Downsample to about 3 kHz; scan a declared bounded band using DFT.
            stride = max(1, rate // 3000)
            signal = values[::stride]
            low, high = declaration.get('dft_band', [300,1000])
            if not 1 <= low < high <= min(1200,rate/(2*stride)) or high-low > 1000:
                raise EvidenceError('invalid audio DFT band')
            power = []
            for frequency in range(low, high+1):
                angle = 2*math.pi*frequency*stride/rate
                re = sum(v*math.cos(angle*i) for i,v in enumerate(signal))
                im = sum(v*math.sin(angle*i) for i,v in enumerate(signal))
                power.append((re*re+im*im,frequency))
            dominant = max(power)[1]
            observed['dominant_hz'] = dominant
            if abs(dominant - declaration['frequency']) > declaration.get('frequency_tolerance',2): failures.append('frequency')
            gap = longest = 0
            for v in values:
                gap = gap+1 if abs(v) <= threshold else 0
                longest = max(longest,gap)
            observed['max_gap_frames'] = longest
            if longest > quantum: failures.append('channel gap')
        result['windows'].append(observed)
    result['failures'] = failures
    return result


def input_devices(profile,case):
    """Validate both declarations, then apply case overrides without merging lists."""
    for declaration in (profile,case):
        if 'i8042' in declaration and type(declaration['i8042']) is not bool:
            raise res.Refusal('i8042 must be a boolean')
        usb=declaration.get('usb',[])
        if not isinstance(usb,list):raise res.Refusal('usb must be a list of controllers')
        for entry in usb:
            if not isinstance(entry,dict) or set(entry)!={'controller','devices'}:
                raise res.Refusal('USB entries require only controller and devices')
            if entry['controller'] not in ('uhci','ohci'):
                raise res.Refusal('unknown USB controller: '+str(entry['controller']))
            devices=entry['devices']
            if not isinstance(devices,list) or any(d not in ('kbd','mouse','tablet') for d in devices):
                raise res.Refusal('USB devices must be a list of kbd, mouse or tablet')
    return {'i8042':case.get('i8042',profile.get('i8042',True)),
            'usb':case.get('usb',profile.get('usb',[]))}


def require_i8042_off(executable,machine):
    """Probe the installed executable's properties, without starting a VM."""
    try:
        help_result=lifetime.run([executable,'-machine',machine+',help'],
                                   capture_output=True,text=True,timeout=5,check=False)
    except (OSError,subprocess.SubprocessError) as error:
        raise res.Refusal('cannot check QEMU i8042=off support: '+str(error)) from error
    if help_result.returncode or not re.search(r'^\s*i8042\s*=\s*<bool>(?:\s|$)',
                                               help_result.stdout+'\n'+help_result.stderr,re.MULTILINE):
        raise res.Refusal('installed QEMU machine '+machine+' does not advertise i8042=off support')


def serial_patterns(expected):
    patterns=expected.get('serial_patterns',[])
    if not isinstance(patterns,list) or any(not isinstance(p,str) or not p.startswith('^') for p in patterns):
        raise res.Refusal('serial_patterns must be a list of line-anchored regular expressions')
    try:return [re.compile(p.encode('ascii'),re.MULTILINE) for p in patterns]
    except (UnicodeError,re.error) as error:
        raise res.Refusal('invalid serial pattern: '+str(error)) from error


def serial_absent_patterns(expected):
    patterns=expected.get('serial_absent_patterns',[])
    if not isinstance(patterns,list) or any(not isinstance(p,str) or not p.startswith('^') for p in patterns):
        raise res.Refusal('serial_absent_patterns must be a list of line-anchored regular expressions')
    try:return [re.compile(p.encode('ascii'),re.MULTILINE) for p in patterns]
    except (UnicodeError,re.error) as error:
        raise res.Refusal('invalid serial pattern: '+str(error)) from error


def check_serial_patterns(path,expected):
    patterns=serial_patterns(expected);absent=serial_absent_patterns(expected)
    if not patterns and not absent:return []
    data=path.read_bytes()  # The collector already enforces res.LOG_CAP.
    matches=[]
    for pattern in patterns:
        match=pattern.search(data)
        if not match:raise EvidenceError('missing expected serial pattern: '+pattern.pattern.decode('ascii'))
        matches.append({'pattern':pattern.pattern.decode('ascii'),
                        'matched':match.group().decode('ascii',errors='replace')})
    for pattern in absent:
        # f1-78: a line that must never appear (for example a desktop stall of a second or more).
        match=pattern.search(data)
        if match:raise EvidenceError('forbidden serial pattern present: '+match.group().decode('ascii',errors='replace'))
        matches.append({'pattern':pattern.pattern.decode('ascii'),'absent':True})
    return matches


def require_input_counter_source(inputs,profile,case,requested):
    """Only the explicitly selected native controller publishes paced counters."""
    if not any('mouse' in entry['devices'] for entry in inputs['usb']):return
    pointer=any(event['type']=='btn' or event['type']=='rel' and event['data']['value']!=0
                for action in case.get('actions',[]) if action.get('type')=='input'
                for batch in action['batches'] for event in batch['events'])
    if not pointer:return
    if not (requested and requested['phase']==2 and requested['probe']=='crash-isolation' and
            requested.get('server')=='desktop' and not requested['safe'] and
            case.get('device_exceptions',{}).get('vga',profile['vga'])!='none'):
        raise res.Refusal('USB pointer pacing has no counter record source: '
                          'requires f2:crash-isolation server=desktop, graphics and safe mode off')


def browser_case(case):
    """f6-18: a probe case selecting f6:browser (host HTTPS fixture, guestfwd)."""
    return 'browser_download' in case or case.get('probe')=='browser' and str(case.get('selector','')).startswith('f6:browser ')


def qemu_args(executable,profile,case,run_id,overlay,firmware,root=ROOT):
    if 'loader_options' in case:raise res.Refusal('loader_options are unsupported; use the selector')
    try:https_fixture.validate_certificate_case(case)
    except ValueError as e:raise res.Refusal(str(e)) from e
    inputs=input_devices(profile,case)
    serial_patterns(case.get('expected',{}))
    requested=None
    install=case_kind(case) in (setup_install.KIND,iso_selftest.KIND)
    if case_kind(case)==setup_install.KIND:setup_install.validate_profile(case,profile)
    accept=case_kind(case)==acceptance.KIND or install
    normal=(case_kind(case) in (NORMAL_BOOT_KIND,setup_cd.KIND) or accept) and 'browser_download' not in case
    if normal:
        # No fw_cfg item and no BOOT.CFG probe line: the loader menu times out
        # into a normal boot, as on a physical PC. A profile platform override
        # travels in the fw_cfg request, so such a profile cannot host it.
        if profile.get('platform'):raise res.Refusal('normal boot has no fw_cfg request; profile platform override unavailable')
        request=None;source='none'
    else:
        if 'browser_download' in case:
            import browser_download
            request=browser_download.selector(case).format(run_id=run_id)
        else:request=case.get('selector',f"f0:{case['probe']} run={{run_id}}").format(run_id=run_id)
        source = case.get('selector_source', 'fw_cfg')
        requested=selector(request,source,True)
        if requested['probe']!=case['probe'] and 'browser_download' not in case:raise res.Refusal('suite selector/probe mismatch')
        request=f"f{requested['phase']}:{requested['probe']} run={requested['run']}"
        # f3-61d: the vm-game DOS kernel precedes the ordinary suffixes (the
        # kernel selector, loader menu and model grammar); rebuilding the
        # request without it launched kernel=unified for the freedos case.
        if requested['probe']=='vm-game' and requested.get('kernel'):request+=' kernel='+requested['kernel']
        platform=None if source == 'cfg' else profile.get('platform') or requested['platform']
        if requested.get('title'):
            if platform:raise res.Refusal('DOS title selector does not accept a platform suffix')
            request+=' title='+requested['title']
        if requested.get('url') and platform:raise res.Refusal('browser selector does not accept a platform suffix (qemu-t23 profile only)')
        if platform:request+=' platform='+platform
        if requested['safe']:request+=' safe=1'
        if requested.get('server'):request+=' server='+('desktop-v3' if requested.get('desktop_v3') else requested['server'])
        if requested.get('url'):request+=' url='+requested['url']+(' now=1' if requested.get('now') else '')
    require_input_counter_source(inputs,profile,case,requested)
    machine=profile['machine']
    if not inputs['i8042']:
        require_i8042_off(executable,machine)
        machine+=',i8042=off'
    cache=case.get('disk_cache','writethrough' if install else 'writeback')
    if cache not in ('writeback','writethrough','none','directsync'):raise res.Refusal('unsafe/unknown disk cache mode forbidden')
    disk={'driver':'qcow2','file':{'driver':'file','filename':str(overlay)}}
    # fx-dosclose round 2: armed later by QMP (fault_arm.py), never at open.
    arm=fault_arm.validate(case) if fault_arm.armed(case) else None
    if arm and arm['target']=='usb' and not fixture_usb_disks(case):raise res.Refusal('armed USB fault needs a USB fixture')
    arm_boot=bool(arm) and arm['target']=='boot'
    read_fault=not arm and case.get('fault',{}).get('event')=='read_aio'
    if arm_boot:
        boot_fmt,boot_lower,_=fault_arm.NODES['boot']
        disk={'driver':'raw','node-name':boot_fmt,'file':{'driver':'qcow2','node-name':boot_lower,'file':disk['file']}}
    elif read_fault:
        disk={'driver':'raw','file':{'driver':'blkdebug','config':str(overlay.parent/'blkdebug.conf'),'image':disk}}
    elif case.get('fault') and not arm:
        disk['file']={'driver':'blkdebug','config':str(overlay.parent/'blkdebug.conf'),
                      'image':{'driver':'file','filename':str(overlay)}}
    disk_format='raw' if read_fault or arm_boot else 'qcow2'
    if case.get('crash_cut'):
        if cache!='writethrough' or case.get('fault'):raise res.Refusal('gated cut requires writethrough and no injected I/O error')
        disk={'driver':'blkdebug','node-name':'ciuki-cut','image':disk}
        disk_format='blkdebug'
    json_drive=(case.get('fault') and (not arm or arm_boot)) or case.get('crash_cut')
    drive='file='+('json:'+json.dumps(disk,separators=(',',':')) if json_drive else str(overlay))
    drive_id=',id=ciuki-cut-drive' if case.get('crash_cut') else ',id='+fault_arm.NODES['boot'][2] if arm_boot else ''
    if not normal:selector(request,source,True)
    devices=case.get('device_exceptions',{})
    nic = case.get('devices',{}).get('network') if 'browser_download' in case else devices.get('network')
    if nic not in (None, 'rtl8139', 'ne2k_pci', 'i82559er', 'e1000', 'pcnet', 'tulip'):
        raise res.Refusal('unknown network device exception')
    browser=browser_case(case)
    if nic and (normal or requested['phase'] != 6 or requested['probe'] not in ('net-arp','browser')):
        raise res.Refusal('user network backend requires f6:net-arp or f6:browser')
    if browser and not nic:raise res.Refusal('browser case requires a user network device exception')
    guestfwd=[]
    if browser:
        # f6-18: the host fixture of this run, reached as 10.0.2.100:80/443 through
        # libslirp's exec forwarding (one relay process per guest connection).
        ports=case.get('_browser_ports')
        if not ports:raise res.Refusal('browser case has no fixture ports: _run_boot starts the fixture first')
        guestfwd=https_fixture.guestfwd_options(*ports)
    args=[executable,'-machine',machine,'-cpu',profile['cpu'],'-accel',profile['accelerator'],
          '-m',str(profile['ram_mib']),'-smp','1','-bios',str(firmware),'-display','none',
          '-monitor','none','-nic','none','-no-shutdown','-S',
          '-drive',drive.replace(',',',,')+',format='+disk_format+',if=ide,index=0,media=disk,cache='+cache+',rerror=report,werror=report'+drive_id,
          '-vga',devices.get('vga',profile['vga']),'-qmp','unix:q,server=on,wait=off']
    if install:
        # The install runner owns the target frontend. AHCI must not leave
        # an implicit IDE system disk alongside the declared SATA disk.
        position = args.index('-drive')
        args[position:position + 2] = setup_install.target_args(case, drive, disk_format, cache)
    for index,usb in enumerate(inputs['usb']):
        controller='piix3-usb-uhci' if usb['controller']=='uhci' else 'pci-ohci'
        args+=['-device',f'{controller},id=usb{index}']
        for device in usb['devices']:
            args+=['-device',f'usb-{device},bus=usb{index}.0']
    if source not in ('cfg','none'):args+=['-fw_cfg','name=opt/it.alcybercloud.ciukios/test,string='+request]
    if nic:
        args += ['-netdev', ','.join(['user,id=ciuknet0,restrict=on',*guestfwd]),
                 '-device', nic+',netdev=ciuknet0,mac=52:54:00:12:34:56,romfile=']
    if source == 'cfg' and case.get('sweep'): args.remove('-no-shutdown')
    # -no-reboot turns a host system_reset into a shutdown (QEMU 'SHUTDOWN
    # reason=host-qmp-system-reset'), so warm-restart cases omit it; guest
    # resets are still caught by the RESET event count against expected_resets.
    # fx-accept: an acceptance case that restarts the guest (Start > Shut Down >
    # Restart) needs QEMU to reboot it; every other guest reset still fails it.
    if case.get('boot_kind')!='restart' and not (accept and case.get('resets',0)): args.append('-no-reboot')
    # Instruction counting makes guest time independent of host stalls and
    # TCG translation work (f0-acceptance.md, "Emulation profiles"); it is a
    # TCG-only option, so the fast KVM profile never sets it.
    if profile.get('icount'):
        if profile['accelerator']!='tcg':raise res.Refusal('icount requires the tcg accelerator')
        args+=['-icount',profile['icount']]
        # QEMU 10.2-11.1 (commit ebf7a5d2) keeps a stale last_tb across the synchronous
        # code-buffer flush of single-threaded TCG and crashes in tb_jmp_unlink when a
        # self-modifying guest (DOOM, Wolf3D) invalidates the first post-flush block.
        # Without direct block chaining the stale link is never made (lead, 2026-10-12;
        # docs/validation/2026-10-09-f0/README.md).
        args+=['-d','nochain']
    # A FIFO file backend keeps COM1 file output bounded by the host collector.
    args+=['-serial','none' if devices.get('serial')=='none' else 'file:serial.fifo']
    audio_exception = devices.get('audio')
    capture_devices = {'ac97': 'AC97', 'es1370': 'es1370', 'sb16': 'sb16'}
    if audio_exception not in (None, 'none', *capture_devices): raise res.Refusal('unknown audio device exception')
    if profile.get('audio') or audio_exception in capture_devices:
        args += ['-audiodev', 'none,id=silent']
    if case.get('dos_game'):
        args += ['-audiodev', 'wav,id=doscap,path=audio.fifo,out.frequency=48000,out.channels=2,out.format=s16',
                 '-device', 'AC97,audiodev=doscap']
    elif audio_exception in capture_devices:
        args += ['-audiodev', 'wav,id=cap,path=audio.wav', '-device', capture_devices[audio_exception]+',audiodev=cap']
    elif profile.get('audio') and audio_exception != 'none':
        args += ['-device', profile['audio']+',audiodev=silent']
    for index,disk in fixture_disks(case):
        # The NTFS fixture is named so QMP block statistics can prove it was only read.
        ident=',id=ciuki-ntfs' if case['fixtures'][index].get('generator')=='mkntfs' else ''
        args+=['-drive',f'file=fixture-{index}.img,format=raw,if=ide,index={disk},cache='+cache+ident]
    fixture_disks(case) # collision validation also for direct command construction
    for index in fixture_usb_disks(case):
        # QEMU USB documentation: explicitly named UHCI bus and if=none
        # backend keep this fixture independent of optical/IDE ordinals.
        # f1-78: throttle_iops models a slow full-speed stick (T23 Lexar: about
        # 28 ms per single-sector command) with QEMU block throttling.
        iops=case['fixtures'][index].get('throttle_iops')
        if iops is not None and (type(iops) is not int or iops<1 or iops>100000):raise res.Refusal('throttle_iops must be an integer 1..100000')
        throttle=f',throttling.iops-total={iops}' if iops else ''
        usb_drive=f'file=fixture-{index}.img,format=raw,if=none,id=ciuki-usb,cache='+cache
        if arm and arm['target']=='usb':usb_drive=fault_arm.drive_graph('usb',f'fixture-{index}.img',cache)
        args+=['-device','piix3-usb-uhci,id=ciuki-storage-usb',
               '-drive',usb_drive+throttle,
               '-device','usb-storage,id=ciuki-usb-storage,bus=ciuki-storage-usb.0,drive=ciuki-usb']
    for index,fixture in enumerate(case.get('fixtures',[])):
        if optical_fixture(fixture):
            # Secondary slave (IDE index 3) as an explicit ide-cd frontend. A
            # legacy if=ide CD-ROM let QEMU add its default empty CD-ROM at
            # index 2 whenever no fixture disk held it (system/vl.c
            # default_drive), an undeclared first packet device; an explicit
            # -device ide-cd clears default_cdrom (vl.c default_list). The
            # backend keeps the name QMP media actions address.
            args+=['-drive',f'file=fixture-{index}.iso,format=raw,if=none,readonly=on,id=ciuki-optical',
                   '-device','ide-cd,drive=ciuki-optical,bus=ide.1,unit=1']
    if accept and not install:args+=acceptance.qemu_args(case)
    if install:args+=(iso_selftest if case_kind(case)==iso_selftest.KIND else setup_install).qemu_args(case,root,overlay)
    if case_kind(case)==setup_cd.KIND:args+=setup_cd.optical_args(case,root)
    if case.get('crash_cut'):args=['stdbuf','-oL',*args]
    return args,request


def find_firmware(executable):
    base=Path(executable).resolve().parent.parent
    for p in (base/'share/qemu/bios-256k.bin',Path('/usr/share/qemu/bios-256k.bin'),Path('/usr/share/seabios/bios-256k.bin')):
        if p.is_file():return p.resolve()
    raise res.Refusal('SeaBIOS firmware not found; cannot record firmware hash')


def unexpected_resets(events,expected_host):
    """RESET events beyond the host-requested ones. After a host system_reset
    SeaBIOS performs one hard reboot of its own (QMP 'RESET reason=guest-reset'
    within the same second: 2026-10-09 f0-core evidence), so one guest reset
    within 3 s of each host reset is part of the warm restart; every other
    guest reset is unexpected."""
    def stamp(e):
        t=e.get('timestamp',{});return t.get('seconds',0)+t.get('microseconds',0)/1e6
    resets=[e for e in events if e.get('event')=='RESET']
    host=[stamp(e) for e in resets if e.get('data',{}).get('reason')=='host-qmp-system-reset']
    if len(host)>expected_host:return True
    used=set()
    for e in resets:
        if e.get('data',{}).get('reason')=='host-qmp-system-reset':continue
        ts=stamp(e);match=None
        for i,h in enumerate(host):
            if i not in used and 0<=ts-h<=3:match=i;break
        if match is None or e.get('data',{}).get('reason')!='guest-reset':return True
        used.add(match)
    return False


def host_loadavg():
    """1/5/15-minute host load at launch: under TCG a busy host inflates the
    guest's TSC-based critical-section and timer-gap measurements."""
    try:
        return [float(x) for x in Path('/proc/loadavg').read_text().split()[:3]]
    except (OSError,ValueError):
        return 'unknown'


def manifest_identity(image):
    for name in ('build-manifest.json','manifest.json'):
        p=image.parent/name
        if p.is_file():
            data=json.loads(p.read_text())
            return {'path':str(p),'sha256':sha(p),'revision':data.get('git_revision',data.get('revision','unknown')),
                    'dirty':data.get('git_dirty',data.get('dirty','unknown'))}
    return {'path':'unknown','sha256':'unknown','revision':'unknown','dirty':'unknown'}


@lifetime.protected_boot
def _run_boot(root,suite,case,profile,image,executable,firmware,host=None,keep=False,qemu_img='qemu-img',shared_overlay=None,retain_overlay=False,cancel_event=None,lan_sync=None,lan_index=0):
    """Caller holds the common lock. Every failure after creation has result.json."""
    if 'lan_fixture' in case and lan_sync is None:
        raise res.Refusal('authored LAN guest requires the group runner')
    case=json.loads(json.dumps(case))
    if case_kind(case) in (setup_cd.KIND,setup_install.KIND,iso_selftest.KIND) and image.resolve()!=(root/case['iso']).resolve():
        raise res.Refusal('Setup evidence must identify the canonical boot ISO')
    host=host or Host();runs=root/'build/test-runs';res.check_budget(runs)
    memory=host.preflight(runs)
    run_id=case.get('_run_id') or secrets.token_hex(4)
    directory=runs/suite/run_id
    if case.get('sweep'): directory /= 'boot-' + str(case.get('_sweep_boot', 1))
    if case.get('_install_phase'): directory /= 'boot-' + str(case['_install_boot'])
    if case.get('_iso_phase'): directory /= 'boot-' + str(case['_iso_boot'])
    overlay=shared_overlay or directory/'run.qcow2';fifo=directory/'serial.fifo';gate=directory/'gate'
    unit='ciuki-test-'+run_id+('-boot-'+str(case.get('_sweep_boot',1)) if case.get('sweep') else '')+'.scope';identity=git_identity(root)
    if case.get('_install_phase'):unit='ciuki-test-'+run_id+'-boot-'+str(case['_install_boot'])+'.scope'
    if case.get('_iso_phase'):unit='ciuki-test-'+run_id+'-boot-'+str(case['_iso_boot'])+'.scope'
    fixture_server=None;sites_absent=None
    if browser_case(case):
        # The fixture lives for this boot only; its ports enter the QEMU
        # arguments, its request log the result (browser_fixture).
        # fx-accept: browser_sites serves the owner's local site snapshots
        # (never committed); absent snapshots make the case not_run below.
        sites=None
        if case.get('browser_sites') is not None:
            try:sites=https_fixture.load_sites(case['browser_sites'],ROOT)
            except https_fixture.SitesAbsent as e:sites_absent=str(e)
        fixture_server=https_fixture.FixtureServer(ROOT/'tests/suites/fixtures/f6-browser',sites=sites,
                                                 certificate=case.get('browser_certificate','trusted')).start()
        lifetime.current_boot().close.append(fixture_server.stop)
        case={**case,'_browser_ports':(fixture_server.http_port,fixture_server.https_port)}
    try:
        args,request=qemu_args(executable,profile,case,run_id,overlay,firmware,root=root)
    except BaseException:
        if fixture_server:fixture_server.stop()
        raise
    # 2026-11-28: RuntimeMaxSec ends a guest whose runner died (five acc-t23 guests ran orphaned for 9 hours after
    # systemd-oomd killed the runner's parent); no single boot of any suite comes near 4 hours.
    scoped=['systemd-run','--user','--scope','--unit='+unit,'-p','MemoryMax=1500M','-p','MemorySwapMax=0',
            '-p','RuntimeMaxSec=14400','--',
            sys.executable,str(ROOT/'scripts/test/scope_exec.py'),str(gate),*args]
    result={'schema_version':1,'run_id':run_id,'suite':suite,'probe':case['probe'],'case':case.get('id',case['probe']),'attempt':case.get('attempt',1),'boot_kind':case.get('boot_kind','cold'),
            'utc_start':utc(),'utc_end':None,'outcome':'fail','reason':'incomplete',
            'image':{'path':str(image),'sha256':sha(image),'size':image.stat().st_size},
            'build_manifest':manifest_identity(image),'build_git_revision':'unknown','build_dirty':'unknown',
            'runner_revision':identity,'selector':request,'expected':case['expected'],'observed':[],
            'artifacts':{},'timeout':{'seconds':case['timeout'],'occurred':False},'cleanup':{},
            'host':{'mem_available':memory,'scope':unit,'loadavg':host_loadavg()},
            'qemu':{'version':'unknown','executable':executable,'executable_sha256':sha(executable),
                    'arguments':args,'scope_arguments':scoped,'machine':profile['machine'],'cpu':profile['cpu'],
                    'accelerator':profile['accelerator'],'ram_mib':profile['ram_mib'],'profile':profile,
                    'firmware_sha256':sha(firmware),'devices':{'ide':'PIIX',**input_devices(profile,case),'vga':case.get('device_exceptions',{}).get('vga',profile['vga']),
                        'com1':case.get('device_exceptions',{}).get('serial','file'),'audio':case.get('device_exceptions',{}).get('audio',profile.get('audio','none'))}}}
    if case.get('base_image'):
        fixture_lineage.attach(result['image'])
    result['build_git_revision']=result['build_manifest']['revision'];result['build_dirty']=result['build_manifest']['dirty']
    if case.get('sweep'):result['sweep_boot']=case.get('_sweep_boot',1)
    actions=Actions(case.get('actions',[]),input_devices(profile,case))
    write_gate=WriteGate(case['crash_cut']['index']) if case.get('crash_cut') else None
    fault_watch=None   # fx-dosclose round 2: fault armed after a serial marker (fault_arm.py)
    result.update(stimulus={'sha256':digest_json(case.get('actions',[])),'declared':case.get('actions',[]),'observed':[]},
                  fixtures={'sha256':digest_json(case.get('fixtures',[])),'declared':case.get('fixtures',[])},
                  fault=case.get('fault'),cut_point=None,disk_cache_mode=case.get('disk_cache','writeback'),
                  checkers=[],durability_observations=[],patch_manifest=[],marker_manifest=[],digests=[])
    result['operator_confirmation'] = False
    result['operator_confirmation_required'] = case.get('operator_confirmation',False)
    setup=case_kind(case)==setup_cd.KIND
    install=case_kind(case) in (setup_install.KIND,iso_selftest.KIND)
    normal=case_kind(case)==NORMAL_BOOT_KIND or setup
    accept=case_kind(case)==acceptance.KIND or install;accept_session=None
    win32=case_kind(case) in win32_runner.KINDS;session=None
    # Probe and sweep cases are judged on CIUKI_TEST records; a normal boot on
    # serial milestones and a screendump, with no test request at all.
    result['evidence_kind']=NORMAL_BOOT_KIND if normal else acceptance.KIND if accept else 'ciuki-test-records'
    if win32:result['win32']={'tier':win32_runner.KINDS[case['kind']],'workload':case['win32']['workload'],'scene':case['win32']['scene'],'verdict':None}
    if setup:result['evidence_kind']=setup_cd.KIND
    if install:
        result['evidence_kind']=case_kind(case)
        result['install_phase']=case.get('_iso_phase',case.get('_install_phase'))
        result['disk_cache_mode']='writethrough'
    if normal:
        result['normal_boot']={'fw_cfg_request':None,'ciuki_test_records_required':False,
                               'settle_seconds':case['expected']['settle_seconds'],
                               'milestones_required':[name for name,_ in NORMAL_BOOT_MILESTONES],
                               'negative_kinds':sorted({name for name,_ in NORMAL_BOOT_NEGATIVE}|{'repeated_milestone'})}
        if setup:
            result['normal_boot']['milestones_required']=case['expected']['serial_contains']
            result['normal_boot']['negative_kinds']=case['expected']['serial_absent']+['CIUKI_TEST ']
        # The case timeout runs from the loader's source selection.
        result['timeout'].update(basis='loader_source',loader_seconds=NORMAL_BOOT_LOADER_SECONDS,phase='loader')
    directory.mkdir(parents=True,exist_ok=False)
    owner=lifetime.current_boot();owner.result=result;owner.directory=directory
    launched=None
    dos_capture=None
    process=qmp=cgroup=None;parser=(SweepParser if case.get('sweep') else NormalBootParser if normal else Parser)(run_id,case['probe']);fd=None;dirfd=None;logs=[]
    if setup:parser=setup_cd.Parser(run_id,case['probe'],case['expected'])
    if accept:
        if install:
            accept_session=(iso_selftest if case_kind(case)==iso_selftest.KIND else setup_install).Session(case,run_id,directory,root,read_ppm=read_ppm,
                                                 observe_screen=observe_normal_boot_screen)
        elif '_update' in case:
            import update_scenario
            accept_session=update_scenario.Session(case,run_id,directory,root,read_ppm=read_ppm,
                                                   observe_screen=observe_normal_boot_screen)
        elif '_dos_gameplay' in case:
            import dos_gameplay
            accept_session=dos_gameplay.Session(case,run_id,directory,root,read_ppm=read_ppm,
                                                observe_screen=observe_normal_boot_screen,host=host,image=image,cancel_event=cancel_event)
        elif '_dos_calibrate' in case:
            # fx-calibrate-tool: the acceptance boot, then the explorer's own
            # nonfatal per-step settles, captures and the installed-tree copy.
            import dos_calibrate
            accept_session=dos_calibrate.Session(case,run_id,directory,root,read_ppm=read_ppm,
                                                 observe_screen=observe_normal_boot_screen,host=host,image=image)
        elif 'dos_install' in case:
            import dos_calibrate
            accept_session=dos_calibrate.InstallSession(case,run_id,directory,root,read_ppm=read_ppm,
                                                        observe_screen=observe_normal_boot_screen,host=host,image=image)
        elif 'lan_fixture' in case:
            import lan_live
            accept_session=lan_live.Session(case,run_id,directory,root,read_ppm=read_ppm,observe_screen=observe_normal_boot_screen,
                                           sync=lan_sync,guest_index=lan_index)
        else:
            accept_session=acceptance.Session(case,run_id,directory,root,read_ppm=read_ppm,observe_screen=observe_normal_boot_screen)
        parser=accept_session.parser
    serial_cap=case.get('serial_log_bytes',res.LOG_CAP) if accept else res.LOG_CAP
    pending=b'';panic_start=None;armed_stats=None;terminal_time=None
    screen_before = directory/'desktop-before.ppm'
    screen_after = directory/'desktop-after.ppm'
    screen_armed_at = screen_interaction_at = None
    screen_last_try = 0.0
    window_shot = directory/'window.ppm';window_armed_at = None
    fullscreen_shots = [directory/'fullscreen-before.ppm', directory/'fullscreen-after.ppm']
    fullscreen_demo_shots = [directory/'fullscreen-demo-start.ppm', directory/'fullscreen-demo-end.ppm']
    window_demo = WindowDemo(directory)
    fullscreen_arms = {}
    normal_shot = directory/'screen.ppm';desktop_at = failure_at = None
    restart_performed=False;expected_resets=0
    # Disk verdicts require writeback drain, or the explicitly declared media
    # refusal's absence of destination publication (scripts/test/quiesce.py).
    drain=quiesce.Drain(case)
    unexpected=False
    try:
        # f5-17B: pins still pending or an unregistered probe end the case as
        # not_run before an overlay or a fixture image is created.
        if win32:win32_runner.precheck(case,ROOT)
        # fx-accept: a pending item and absent site snapshots end as not_run
        # before an overlay or a generated image is created.
        if accept:accept_session.precheck()
        if case.get('dos_game'):
            if profile.get('name')!='qemu-t23':raise res.Refusal('DOS gameplay calibration requires qemu-t23')
            dos_games.precheck(case['dos_game'],root,result['image']['sha256'])
        if sites_absent:raise https_fixture.SitesAbsent(sites_absent)
        if case.get('probe')=='title':
            if len(case.get('fixtures',[]))!=1:raise res.Refusal('title requires one private fixture')
            title=case['fixtures'][0].get('title')
            dos_titles.validate({'schema_version':1,'titles':[title]})
            if request != 'f3:title run='+run_id+' title='+title['id']:raise res.Refusal('selector/title mismatch')
            dos_titles.ready(title,json.loads((ROOT/'config/dos-titles.json').read_text()),case['fixtures'][0].get('calibrate',False))
        if cancel_event is not None and cancel_event.is_set():raise EvidenceError('LAN peer failed before fixture staging')
        if install:
            if shared_overlay is None:
                setup_install.create_disk(qemu_img,overlay)
                if case.get('variant')=='second-disk':setup_install.create_disk(qemu_img,directory/'untouched.qcow2')
        elif setup:
            if shared_overlay is not None:raise res.Refusal('Setup cannot share an overlay')
            lifetime.run([qemu_img,'create','-f','qcow2',str(overlay),str(case['blank_disk_bytes'])],
                           check=True,stdout=subprocess.DEVNULL,timeout=10)
            result['blank_disk']={'index':0,'virtual_size':case['blank_disk_bytes'],'sha256_before':setup_cd.zero_sha(case['blank_disk_bytes'])}
        elif shared_overlay is None:
            lifetime.run([qemu_img,'create','-f','qcow2','-b',str(image),'-F','raw',str(overlay)],check=True,stdout=subprocess.DEVNULL,timeout=10)
        blkdebug_config(case,overlay.parent)
        if case.get('patches'):
            result['patch_manifest']=patch_overlay(host,image,overlay,directory,case['patches'])
        if case.get('sweep') and case.get('_sweep_boot', 1) == 1:
            result['patch_manifest']=patch_sweep_cfg(host,image,overlay,directory,request)
        if case.get('preboot_marker'):
            if shared_overlay is not None:raise res.Refusal('crash marker is placed only before the first boot')
            result['marker_manifest']=[place_marker(host,overlay,directory,image.stat().st_size,case['preboot_marker'])]
        result['overlay_path']=str(overlay)
        if install:
            result['installation_disk']={'path':str(overlay),'format':'qcow2','backing':None,
                                         'virtual_size':case['blank_disk_bytes'],'sha256_before':sha(overlay)}
        if '_dos_calibrate' in case or '_dos_gameplay' in case or 'dos_install' in case:
            result['dos_calibration_fixture']=accept_session.stage(overlay)
        if case.get('dos_batchpause'):
            import dos_batchpause
            result['dos_batchpause_fixture'] = dos_batchpause.stage(host,image,overlay,directory,root)
        if case.get('cfgloss'):
            import cfgloss_fixture   # fx-cfgloss: C:\\CFGLOSS program and Half-Life-like files
            result['cfgloss_fixture'] = cfgloss_fixture.stage(host,image,overlay,directory,root)
        if case.get('dos_extenders'):
            import dos_extender_matrix
            result['dos_extender_fixture']=dos_extender_matrix.stage(host,image,overlay,directory,root)
        if case.get('dos_game'):
            identity=bytes.fromhex(case['_lan']['identity']) if '_lan' in case else None
            result['dos_game_fixture']=dos_games.stage(host,case['dos_game'],image,overlay,directory,root,identity,cancel_event)
        if 'lan_fixture' in case:
            import lan_live
            result['lan_fixture']=lan_live.stage(host,case,image,overlay,directory,root,cancel_event)
        if 'winsock_probe' in case:
            import winsock_probe
            result['winsock_probe']=winsock_probe.stage(host,case,image,overlay,directory,root,cancel_event)
        if 'disk_resize' in case:
            import disk_resize
            result['disk_resize_fixture']=disk_resize.stage(host,case,image,overlay,directory,root,cancel_event)
        if 'disk_grow' in case:
            # fx-hlspace: the case's own larger disk (overlay grown, canonical C: extended by the
            # production resizer) before the first boot; never on a shared overlay.
            import disk_resize
            if shared_overlay is not None:raise res.Refusal('disk_grow stages a new run overlay only')
            result['disk_grow_fixture']=disk_resize.stage_grow(host,case,image,overlay,directory,root,cancel_event)
        result['fixtures']=prepare_fixtures(host,case,directory,image,result['image']['sha256'])
        if fault_arm.armed(case):
            spec=fault_arm.validate(case);sector=None
            if spec['file']:
                usb=fixture_usb_disks(case)
                sector=fault_arm.fat_file_sector(fault_arm.image_reader(directory/f'fixture-{usb[0]}.img'),spec['file'])
            fault_watch=fault_arm.FaultArm(spec,sector)
            result['fault_arm']=fault_watch.evidence()
        if 'browser_download' in case:
            import browser_download
            result['download_fixture']=browser_download.stage(host,case,image,overlay,directory)
        if accept:result['acceptance_media']=accept_session.prepare()
        if win32:
            # The session binds the parser to the image hash, the fixture's
            # payload identity and the scene; pins pending, a probe name the
            # kernel cannot hold or has not registered end here as not_run,
            # before any QEMU launch.
            session=win32_runner.Session(case,run_id,result['image']['sha256'],result['fixtures'],directory,ROOT,read_frame=read_ppm)
            parser=session.parser
        if case.get('dos_game'):
            import dos_output
            dos_capture = dos_output.Capture(directory/'audio.fifo')
            owner.close.append(dos_capture.close)
            accept_session.audio_capture = dos_capture
        os.mkfifo(fifo,0o600);fd=os.open(fifo,os.O_RDWR|os.O_NONBLOCK)
        owner.close.append(lambda:os.close(fd) if fd is not None else None)
        serial=(directory/'serial.log').open('wb');stderr=(directory/'stderr.log').open('wb');qlog=(directory/'qmp.log').open('wb');logs=[serial,stderr,qlog]
        owner.close.extend(log.close for log in logs)
        if cancel_event is not None and cancel_event.is_set():raise EvidenceError('LAN peer failed before launch')
        launched=time.monotonic()
        deadline=launched+(NORMAL_BOOT_LOADER_SECONDS if normal else case['timeout'])
        download_budget=browser_download.ProgressBudget() if case.get('browser_download') else None
        if download_budget:result['timeout']['policy']='download-payload-inactivity'
        host_ms=lambda:int((time.monotonic()-launched)*1000)
        if normal or accept or win32:parser.clock=lambda:time.monotonic()-launched
        if accept:
            accept_session.output_clock_origin=launched
            accept_session.launched=launched
            parser.guest_time.host_origin=launched
        if win32:
            parser.guest_time.host_origin=launched
        drain.guest_time.host_origin=launched
        scope=[host,unit,None]
        with lifetime.ownership():
            owner.scopes.append(scope)
            process=host.launch(scoped,directory)
            if process not in owner.processes:owner.processes.append(process)
        os.set_blocking(process.stdout.fileno(),False)
        # The wrapper cannot exec QEMU until both systemd properties and kernel
        # cgroup files are verified. No unrestricted fallback is possible.
        last_error=None
        while time.monotonic()<min(deadline,launched+5):
            if cancel_event is not None and cancel_event.is_set():raise EvidenceError('LAN peer failed during scope startup')
            if process.poll() is not None:break
            try:
                properties,cgroup=host.verify(unit);scope[2]=cgroup;result['host']['effective_limits']=properties;break
            except res.Refusal as e:last_error=e;time.sleep(.05)
        else:raise res.Refusal('scope verification deadline: '+str(last_error))
        if cgroup is None:raise res.Refusal('scope failed before limit verification')
        remaining=res.run_budget()-max(res.usage(runs).values())-32*1024**2
        if remaining <= 0:raise res.Refusal('insufficient remaining artifact budget')
        (directory/'file-limit').write_text(str(remaining))
        # The scope's waiter polls for the gate and reads it at once: publish it
        # complete (rename), never as an empty file that is still being written.
        staged=gate.with_name(gate.name+'.tmp');staged.write_text('verified');os.replace(staged,gate)
        dirfd=os.open(directory,os.O_RDONLY)
        owner.close.append(lambda:os.close(dirfd) if dirfd is not None else None)
        def collect(source, observe_qmp=True):
            nonlocal pending, armed_stats
            chunk=os.read(source,65536)
            if not chunk:return
            target=serial if source==fd else stderr
            if source==fd:
                pending+=chunk
                while b'\n' in pending:
                    line,pending=pending.split(b'\n',1);line+=b'\n'
                    # fx-hlacc3: a typed private input never reaches the timeline or serial.log.
                    if accept_session is not None and hasattr(accept_session,'redact'):line=accept_session.redact(line)
                    if drain.needed:drain.observe(line.rstrip(b'\r\n').decode('ascii','backslashreplace'),time.monotonic()-launched)
                    try:record=parser.feed(line)
                    except EvidenceError:
                        # Retain the first malformed controller line for
                        # diagnosis too; never silently repair its bytes.
                        serial.write(line[:max(0,serial_cap-serial.tell())]);serial.flush()
                        raise
                    actions.observe(line,record)
                    if fault_watch:fault_watch.observe(line.decode('ascii','backslashreplace'),time.monotonic()-launched)
                    if session:session.observe(line,record,host_ms())
                    # Application frames are hashed/scanned in full and
                    # retained as bounded head/tail in result.json. The
                    # serial log budget is reserved for controller evidence.
                    if not record or record.get('group') not in ('app','app_digest'):
                        if serial.tell()+len(line)>serial_cap:raise EvidenceError('serial log cap reached')
                        serial.write(line);serial.flush()
                    if observe_qmp and write_gate and qmp:write_gate.synchronize(record,qmp)
                    if observe_qmp and parser.records and parser.records[-1]['event']=='ARM' and armed_stats is None and qmp:
                        armed_stats=writes(qmp.command('query-blockstats'));result['observed_blockstats_armed']=armed_stats
                if len(pending)>res.LOG_CAP:
                    serial.write(pending[:max(0,serial_cap-serial.tell())]);serial.flush()
                    raise EvidenceError('unterminated serial line exceeds cap')
                if serial.tell()+len(pending)>serial_cap:
                    serial.write(pending[:max(0,serial_cap-serial.tell())]);serial.flush()
                    raise EvidenceError('serial log cap reached')
            else:
                remaining=res.LOG_CAP-target.tell()
                target.write(chunk[:remaining]);target.flush()
                if len(chunk)>remaining:raise EvidenceError('serial/stderr log cap reached')
                if write_gate:write_gate.feed(chunk,time.monotonic())

        def sweep_exit():
            # QMP can close before the final UART bytes are collected. Wait
            # for the wrapper, then drain the FIFO before judging the boot.
            if process.wait(timeout=1) != 0:
                raise EvidenceError('sweep QEMU/scope exited abnormally')
            while select.select([fd],[],[],0)[0]: collect(fd,observe_qmp=False)
            if pending: raise EvidenceError('incomplete serial line at sweep exit')
            if qmp is None: raise EvidenceError('sweep exit without QMP observation')
            if parser.terminal:
                if parser.terminal['event'] != 'SWEEP_END':
                    raise EvidenceError('QEMU exited before terminal observation completed')
                parser.check(case['expected'])
            elif parser.completed and parser.source_cfg:
                result['sweep_continue'] = True
            else:
                raise EvidenceError('QEMU exited before sweep step completed')

        guest_budget = accept or win32 and session.tier == 'titles'
        while True:
            lifetime.checkpoint()
            now=time.monotonic()
            if cancel_event is not None and cancel_event.is_set():raise EvidenceError('LAN peer failed; stopping guest')
            if download_budget:
                deadline=download_budget.observe(parser.lines,now,deadline,case['timeout'])
            # Give pending serial bytes one collection turn at the boundary;
            # only payload progress may renew a download's outer budget.
            if install:setup_install.check_deadline(case,now)
            if now>=deadline and not download_budget and not guest_budget and not drain.active:
                result['timeout']['occurred']=True;raise EvidenceError('host monotonic deadline exceeded')
            res.check_budget(runs)
            ready,_,_=select.select([fd,process.stdout.fileno()],[],[],.025)
            for source in ready:collect(source)
            if setup and qmp:parser.select_menu(qmp)
            if normal and result['timeout']['phase']=='loader' and 'loader_source' in parser.milestones:
                # NORMAL_BOOT_LOADER_SECONDS: the case budget starts here.
                loader_after=parser.milestones['loader_source']['host_elapsed_seconds']
                deadline=launched+loader_after+case['timeout'];result['timeout']['phase']='system'
                result['normal_boot']['loader_source_after_seconds']=loader_after
            if qmp is None and (directory/'q').exists():
                qmp=host.connect_qmp(Path('/proc/self/fd')/str(dirfd)/'q',qlog)
                owner.close.append(qmp.close)
                version=qmp.greeting['QMP']['version']
                result['qemu']['version']=version
                pinned=json.loads((ROOT/'config/toolchain.json').read_text())['qemu_major']
                if version['qemu']['major']!=pinned:raise res.Refusal('QEMU major version differs from pinned toolchain')
                if lan_sync is not None and lan_index == 0:lan_sync.listener.set()
                result['initial_blockstats']=writes(qmp.command('query-blockstats'))
                if case['probe']=='panic':
                    result['blockstats_baseline']='ARM receipt for all I/O; before CPU start for writes'
                if write_gate:
                    for record in parser.records:write_gate.synchronize(record,qmp)
                qmp.command('cont')
                # Catch ARM received in the same batch before QMP connected.
                if any(r['event']=='ARM' for r in parser.records) and armed_stats is None:
                    armed_stats=writes(qmp.command('query-blockstats'));result['observed_blockstats_armed']=armed_stats
            if fault_watch and qmp and fault_watch.step(qmp):result['fault_arm']=fault_watch.evidence()
            # During timeout diagnostics only collect serial; a query-status
            # reply can itself wait ten seconds and overrun the dump window.
            if qmp and not (accept and getattr(accept_session, 'timeout_dump', None) is not None) and not (case.get('sweep') and process.poll() is not None):
                try: status=qmp.command('query-status')
                except (OSError,RuntimeError):
                    # -no-reboot closes QMP at the reset. Only a completed
                    # cfg-sourced step and a clean process exit permit relaunch.
                    if not case.get('sweep'): raise
                    sweep_exit()
                    break
                # An acceptance session judges RESET/SHUTDOWN itself (armed by its steps).
                if not accept and (unexpected_resets(qmp.events,expected_resets) or not case.get('sweep') and any(e.get('event')=='SHUTDOWN' and e.get('data',{}).get('reason')=='guest-reset' for e in qmp.events)):
                    raise EvidenceError('unexpected reset')
                result['observed_qemu_status']=status
            now=time.monotonic()
            if download_budget:
                deadline=download_budget.observe(parser.lines,now,deadline,case['timeout'])
                result['timeout'].update(progress_bytes=dict(download_budget.bytes),deadline_after_seconds=deadline-launched)
            expired = (parser.guest_time.expired(deadline,case['timeout'],now)
                       if guest_budget else now>=deadline)
            if guest_budget:
                guest_time=parser.guest_time
                result['timeout'].update(basis='guest-serial-rate',guest_time=guest_time.summary(),
                    deadline_after_seconds=guest_time.deadline(deadline-case['timeout'],case['timeout'])-launched)
            if expired and not (accept and getattr(accept_session, 'timeout_dump', None) is not None) and not drain.active:
                result['timeout']['occurred']=True
                if accept and qmp and not accept_session.done and not accept_session.failed:
                    accept_session.case_timeout(now,qmp)
                else:
                    raise EvidenceError('guest-time deadline exceeded' if guest_budget else 'host monotonic deadline exceeded')
            if parser.terminal and parser.terminal.get('status')=='not_run':
                result['outcome']='not_run';raise EvidenceError('missing phase probe: not_run')
            if case.get('desktop_screen') and qmp:
                arms = [r for r in parser.records if r.get('event')=='ARM' and r.get('action')=='post_fault_input']
                if len(arms)>1:raise EvidenceError('duplicate desktop interaction ARM')
                if arms and screen_armed_at is None:screen_armed_at=now
                if arms and 'desktop_screen' not in result and not screen_before.exists() and now-screen_armed_at>=.1 and now-screen_last_try>=.1:
                    screen_last_try=now
                    qmp.command('screendump',{'filename':str(screen_before)})
                    # The desktop may still be repainting after the fault (2026-10-14, f2-50 pacing):
                    # wait, bounded to 3 s after ARM, for the Ciuki mark before accepting the pre-input screen.
                    if now-screen_armed_at<3.0 and not desktop_mark_visible(screen_before):screen_before.unlink()
                interactions=[r for r in parser.records if r.get('case')=='interaction' and r.get('stage')=='after']
                if interactions and screen_interaction_at is None:screen_interaction_at=now
                if interactions and actions.complete and 'desktop_screen' not in result and now-screen_interaction_at>=.1:
                    if not screen_before.exists():raise EvidenceError('desktop lacks pre-input screendump')
                    qmp.command('screendump',{'filename':str(screen_after)})
                    result['desktop_interaction']=desktop_interaction(parser.records)
                    result['desktop_screen']=observe_desktop_screen(screen_before,screen_after)
                    screen_before.unlink();screen_after.unlink()
            if normal:
                # A negative line fails the case after a 1 s grace (or at once
                # near the deadline) that collects the lines following it.
                if parser.failure:
                    if failure_at is None:failure_at=now
                    if now-failure_at>=1 or deadline-now<.2:raise EvidenceError(parser.failure_reason())
                elif parser.desktop_seen and qmp:
                    if desktop_at is None:
                        desktop_at=now;result['normal_boot']['desktop_seen_after_seconds']=round(now-launched,3)
                    if now-desktop_at>=case['expected']['settle_seconds']:
                        qmp.command('screendump',{'filename':str(normal_shot)})
                        while select.select([fd],[],[],0)[0]:collect(fd)
                        parser.check(case['expected'])
                        result['screen']=(setup_cd.observe_screen(normal_shot,case['expected']['screen'],root,read_ppm) if setup else
                                          observe_normal_boot_screen(normal_shot,case['expected'].get('screen',{})))
                        result['normal_boot']['screendump_after_seconds']=round(time.monotonic()-launched,3)
                        if result['screen']['failures']:
                            raise EvidenceError('normal-boot screen heuristic failed: '+', '.join(result['screen']['failures']))
                        break
            if accept:
                # A forbidden line fails the case after a 1 s grace (or at
                # once near the deadline) that collects the lines after it.
                if parser.failure:
                    if failure_at is None:failure_at=now
                    if now-failure_at>=1 or deadline-now<.2:
                        accept_session.abandon(parser.failure_reason());raise EvidenceError(parser.failure_reason())
                elif qmp:
                    accept_session.tick(now,qmp)
                    if install and accept_session.cut:
                        parser.check(case['expected'])
                        result['cut_point']=accept_session.cut
                        host.kill_scope(unit,'SIGKILL')
                        result['durability_observations'].append({'mode':'guest-termination','device_power_loss':False})
                        break
                    if accept_session.failed:
                        # DOS InstallSession has no per-step state list (as with timeout_dump)
                        if any(s.get('failure_kind')=='timeout' for s in (getattr(accept_session,'state',None) or [])):
                            result['timeout']['occurred']=True
                        raise EvidenceError('acceptance: '+accept_session.failed)
                    if accept_session.done:
                        while select.select([fd],[],[],0)[0]:collect(fd)
                        if parser.failure:raise EvidenceError(parser.failure_reason())
                        if drain.ready(now,qmp.events):break
            if case.get('window_screen') and qmp:
                spec = case['window_screen']
                arms = [r for r in parser.records if r.get('event')=='ARM' and r.get('action')==spec.get('action','window_screen')]
                if len(arms)>1:raise EvidenceError('duplicate DOS window screen ARM')
                if arms and window_armed_at is None:window_armed_at=now
                if arms and 'window_screen' not in result and now-window_armed_at>=spec.get('delay_ms',1500)/1000:
                    qmp.command('screendump',{'filename':str(window_shot)})
                    try:result['window_screen']=observe_window_screen(window_shot,spec,arms[0])
                    finally:window_shot.unlink(missing_ok=True)
            # f3-61: fullscreen_demo_screen takes only the changing-frames pair
            # (f3:vm-game) and keeps both screendumps as run evidence.
            # f3-61d: the guest decides the demo check. With a refused full
            # screen (continuation=windowed) the pair is skipped, not failed,
            # and the DOS window region is compared instead (WindowDemo).
            windowed_demo = case.get('fullscreen_demo_screen') and WindowDemo.windowed(parser)
            if windowed_demo and qmp:
                result['fullscreen_demo'] = {'skipped': True, 'reason': 'refused'}
                window_demo.step(parser, qmp, now)
                if window_demo.result:result['window_demo'] = window_demo.result
            if (case.get('fullscreen_screen') or case.get('fullscreen_demo_screen')) and qmp and not windowed_demo:
                demo_group = ('fullscreen_demo', ('fullscreen_demo_start', 'fullscreen_demo_end'), fullscreen_demo_shots, observe_fullscreen_demo)
                for group, actions2, shots, observe in ((
                    ('fullscreen_screen', ('fullscreen_before', 'fullscreen_after'), fullscreen_shots, observe_fullscreen_screen),
                    demo_group) if case.get('fullscreen_screen') else (demo_group,)):
                    for index, action in enumerate(actions2):
                        arms = [r for r in parser.records if r.get('event') == 'ARM' and r.get('action') == action]
                        if len(arms) > 1:raise EvidenceError('duplicate full-screen observation ARM')
                        if arms and action not in fullscreen_arms:fullscreen_arms[action] = now
                        if arms and not shots[index].exists() and group not in result and now-fullscreen_arms[action] >= 1.0:
                            if index and not shots[0].exists():raise EvidenceError('missing full-screen baseline screendump')
                            qmp.command('screendump', {'filename': str(shots[index])})
                            if index:
                                result[group] = observe(*shots)
                                if not case.get('fullscreen_demo_screen'):
                                    for shot in shots:shot.unlink()
            # A trace is serialized before the subsequent request can reach
            # blkdebug. Drain the FIFO before resuming that suspended request;
            # never select a prefix from a partially collected serial batch.
            serial_pending=write_gate and (pending or select.select([fd],[],[],0)[0])
            gate_ready=write_gate.step(parser,qmp,now) if write_gate and qmp and not serial_pending else not write_gate
            cut=None if not gate_ready or case.get('desktop_screen') and screen_armed_at is not None and not screen_before.exists() and 'desktop_screen' not in result else actions.step(parser,qmp,now)
            # f5-17B: keep polling screen checks after the terminal record, so a
            # check triggered by the last segment (the desktop after the
            # installer or the title exits) is judged on a live screendump.
            if session and qmp:session.tick(host_ms(),qmp)
            if cut:
                parser.check(case['expected']);result['cut_point']=actions.observed[-1]
                if write_gate:
                    start=case['checks']['offset']//512
                    result['cut_point']={'type':'cut',**write_gate.evidence(parser.records,start)}
                host.kill_scope(unit,'SIGKILL')
                result['durability_observations'].append({'mode':'guest-termination','device_power_loss':False})
                break
            if parser.terminal:
                if parser.terminal['event']=='NOT_RUN' or session and parser.outcome=='not_run':
                    result['outcome']='not_run';result['reason']='prerequisite failed: '+parser.terminal.get('after',parser.terminal.get('reason','unknown'));break
                actions.skip_declined(parser)
                if not actions.complete or session and not session.player.complete:raise EvidenceError('terminal evidence before declared stimuli completed')
                parser.check(case['expected'])
                if qmp is None:raise EvidenceError('terminal evidence without QMP observation')
                if case.get('desktop_screen') and 'desktop_screen' not in result:
                    raise EvidenceError('desktop lacks live post-input screendump')
                if case.get('window_screen') and 'window_screen' not in result:
                    raise EvidenceError('DOS window lacks live screendump')
                if case.get('fullscreen_screen') and ('fullscreen_screen' not in result or 'fullscreen_demo' not in result):
                    raise EvidenceError('DOS full-screen lacks changing demo/equal return live screendumps')
                if case.get('fullscreen_demo_screen') and 'fullscreen_demo' not in result:
                    raise EvidenceError('DOS full-screen game lacks changing live screendumps')
                if case.get('fullscreen_demo_screen') and result['fullscreen_demo'].get('skipped') and \
                        not result.get('window_demo', {}).get('changed'):
                    raise EvidenceError('windowed DOS game: no changed DOS window between screendumps 5 s apart')
                if terminal_time is None:terminal_time=now
                if parser.terminal['event']=='PANIC':
                    arms=[r for r in parser.records if r['event']=='ARM']
                    if len(arms)!=1:raise EvidenceError('panic requires exactly one ARM record')
                    for name in ('error','eip','cr2'):
                        if int(parser.terminal.get(name,''),16)!=int(arms[0].get('expected_'+name,''),16):
                            raise EvidenceError('panic differs from armed '+name)
                    if armed_stats is None:raise EvidenceError('panic lacks armed block-stat baseline')
                    if panic_start is None:panic_start=now
                    if now-panic_start>=5:
                        final=writes(qmp.command('query-blockstats'));result['observed_blockstats_final']=final
                        if final!=armed_stats:raise EvidenceError('block I/O changed after panic arm')
                        before=result['initial_blockstats']
                        if not case.get('sweep') and any(final[device][key]!=values[key] for device,values in before.items() for key in ('wr_bytes','wr_operations','flush_operations')):
                            raise EvidenceError('block writes/flushes changed after CPU start')
                        result['panic_observation_seconds']=now-panic_start
                        break
                elif now-terminal_time>=.2 and not (session and session.waits_open):
                    if case.get('boot_kind')=='restart' and not restart_performed:
                        result['restart_prerequisite']=parser.records
                        expected_resets+=1;qmp.command('system_reset')
                        parser=Parser(run_id,case['probe']);terminal_time=None
                        restart_performed=True;pending=b''
                    elif drain.ready(now,qmp.events):
                        break
            if process.poll() is not None:
                if case.get('sweep'):
                    sweep_exit()
                    break
                if pending:parser.feed(pending)
                if normal and parser.failure:raise EvidenceError(parser.failure_reason())
                raise EvidenceError('QEMU exited before observation completed')
            if case.get('evidence_sink')=='screen' and now-launched>=case.get('screen_capture_after',10) and not (directory/'screen.ppm').exists() and qmp:
                qmp.command('screendump',{'filename':str(directory/'screen.ppm')})
                result['operator_confirmation'] = case.get('operator_confirmation') is True
                raise EvidenceError('screen captured; serial-disabled subcase requires externally verified screen evidence')
        if case.get('boot_kind')=='restart':
            host_resets=sum(1 for e in qmp.events if e.get('event')=='RESET' and e.get('data',{}).get('reason')=='host-qmp-system-reset') if qmp else 0
            if host_resets!=expected_resets:
                raise EvidenceError(f'host reset count {host_resets} differs from expected {expected_resets}')
        if fault_watch:
            result['fault_arm']=fault_watch.evidence();fault_watch.finish()
        if result['outcome']!='not_run':
            if case['expected'].get('serial_patterns'):
                result['serial_matches']=check_serial_patterns(directory/'serial.log',case['expected'])
            result['outcome']='pass';result['reason']='all declared predicates and host observations passed'
    except (OSError,ValueError,RuntimeError,subprocess.SubprocessError,KeyboardInterrupt) as e:
        result['reason']=str(e) or type(e).__name__
        if case.get('sweep'):
            result['runner_exception']={'type':type(e).__name__,'text':str(e)}
        if isinstance(e,(TimeoutError,subprocess.TimeoutExpired)) or result['timeout']['occurred']:
            result['timeout']['occurred']=True
            result['timeout']['source']=type(e).__name__
            pending_stimulus=actions.pending_stimulus(parser)
            result['stimulus']['pending']=pending_stimulus
            if session:result['timeout']['pending_win32']=session.pending()
            if accept_session:result['timeout']['pending_acceptance']=accept_session.pending()
            if pending_stimulus:
                if write_gate:pending_stimulus.update(write_gate.pending_stimulus(parser.records))
                result['timeout']['pending_stimulus']=pending_stimulus
                result['reason']+='; pending declared stimulus '+json.dumps(pending_stimulus,sort_keys=True)
        if isinstance(e,EvidenceNotRun):
            result['outcome']='not_run';result['not_run_subcases']=parser.not_run_subcases
        if isinstance(e,dos_fixtures.FixturesAbsent):
            result['reason']='fixtures_absent';result['fixtures_absent']=str(e)
        elif isinstance(e,win32_runner.Blocked):
            result['reason']=e.kind;result['win32']['blockers']=e.blockers
    except BaseException:
        unexpected=True
        raise
    finally:
        lifetime.checkpoint()
        if unexpected:
            raise  # The outer guard stops owned processes before writing evidence.
        # query-blockstats without query-nodes reports backend counters keyed
        # by device (the NTFS -drive id is ciuki-ntfs). Collect before quit even
        # when parser.check rejects END FAIL; fixture checks need both samples.
        if qmp and any(f.get('generator')=='mkntfs' for f in case.get('fixtures',[])):
            try:result['observed_blockstats_final']=writes(qmp.command('query-blockstats'))
            except (OSError,RuntimeError,ValueError) as e:result['blockstats_error']=str(e)
        if fixture_server:
            fixture_server.stop()
            result['browser_fixture']=fixture_server.snapshot()
            if case.get('browser_certificate'):
                https_fixture.certificate_refusal_report(result,case['browser_certificate'])
            try:(directory/'fixture.log').write_text(json.dumps(result['browser_fixture'],indent=1)+'\n')
            except OSError:pass
            if fixture_server.sites and result['outcome']!='not_run':
                # fx-accept: fetch and layout records of the site snapshots.
                try:acceptance.browser_sites_report(result,(directory/'serial.log').read_text(errors='replace'))
                except OSError as e:result['browser_sites']={'error':str(e)}
        if accept_session and result['outcome']!='not_run' and not accept_session.done and not accept_session.failed:
            accept_session.abandon(result['reason'])
        # Capture before sending quit or terminating anything. A QMP reset/EOF
        # can precede reaping the wrapper by a few scheduler ticks. Never use
        # the status of our later SIGTERM/SIGKILL as the original failure.
        early_returncode = process.poll() if process else None
        if process and early_returncode is None and result['outcome'] != 'pass':
            try: early_returncode = process.wait(timeout=.25)
            except subprocess.TimeoutExpired: pass
        # A failed desktop or DOS-window case keeps its final screen for diagnosis
        # (failure artifacts are retained; passing runs delete everything but serial.log).
        if result.get('outcome')!='pass' and qmp and (case.get('desktop_screen') or case.get('window_screen') or normal or accept):
            try:qmp.command('screendump',{'filename':str(directory/'screen-fail.ppm')})
            except (OSError,RuntimeError,ValueError):pass
        # Ownership is held until this sequence finishes, including verification.
        try:
            result['cleanup']=teardown(host,unit,process,qmp,cgroup)
        finally:
            if dos_capture is not None: dos_capture.close()
        if early_returncode is None:
            early_returncode = result['cleanup'].get('returncode_before_quit')
        if early_returncode is not None:
            result['qemu_exit'] = {'returncode':early_returncode,'before_runner_quit':True}
            expected_exit = case.get('sweep') and early_returncode == 0 and result['outcome'] == 'pass'
            if result['cut_point'] is None and not expected_exit:
                result['runner_observation_reason'] = result['reason']
                result['outcome'] = 'fail'
                result['reason'] = early_exit_reason(early_returncode)
        # The wrapper and the scope end before systemd reaps the QEMU process;
        # allow a few seconds before a lingering process counts as a survivor
        # (campaigns 11/12 lost safe-mode cases to this race, lead 2026-10-12).
        count=host.own_qemu_count(unit);until=time.monotonic()+5
        while count and time.monotonic()<until:
            time.sleep(.05);count=host.own_qemu_count(unit)
        result['cleanup']['qemu_process_count']=count
        if result['cleanup']['qemu_process_count']:
            result['cleanup']['clean']=False
        if qmp:qmp.close()
        if process and process.stdout:process.stdout.close()
        if fd is not None:os.close(fd);fd=None
        if dirfd is not None:os.close(dirfd);dirfd=None
        for log in logs:log.close()
        if not (directory/'serial.log').exists():(directory/'serial.log').touch()
        if not result['cleanup']['clean']:
            result['outcome']='fail'
            errors=result['cleanup'].get('pid_inspection_errors')
            result['reason']='scope PID inspection failed: '+'; '.join(errors) if errors else 'owned children survived teardown'
        if result['outcome']=='pass' and result['cut_point'] is None and result['cleanup'].get('wrapper_returncode')!=0:
            result['outcome']='fail';result['reason']='QEMU/scope exited abnormally after observation'
        if cgroup is not None:
            try:
                oom=(cgroup/'memory.events').read_text()
                result['host']['memory_events']=oom
                if any(int(l.split()[1]) for l in oom.splitlines() if l.split()[0] in ('oom','oom_kill')):
                    result['outcome']='fail';result['reason']='scope OOM'
            except OSError:result['host']['memory_events']='scope removed'
        if (directory/'qmp.log').exists():result['qmp_transcript_sha256']=sha(directory/'qmp.log')
        result['stimulus']['observed']=actions.observed
        if actions.usb_mouse:result['input_pacing']=actions.input_pacing
        result['stimulus']['observed_sha256']=digest_json(actions.observed)
        result['durability_observations'].extend(r for r in parser.records if r.get('group') in ('durability','barrier','persisted'))
        result['observed']=parser.records
        if drain.needed:result['quiesce']=drain.summary()
        if normal:result['normal_boot'].update(parser.summary())
        for fixture in result['fixtures'].get('manifest',[]):
            if fixture.get('generator')=='xorriso' and fixture.get('path'):
                try:
                    fixture['sha256_after']=sha(fixture['path'])
                    if fixture['sha256_after']!=fixture['sha256']:raise EvidenceError('optical fixture changed during read-only case')
                    compared=result['outcome']=='pass' and case.get('probe')=='optical'
                    if compared:iso_fixtures.verify_records(fixture,parser.records)
                    fixture['independent_comparison']='pass' if compared else 'not_run'
                except (OSError,ValueError) as e:
                    result['outcome']='fail';result['reason']=str(e)
            if fixture.get('generator')=='mkntfs' and fixture.get('path'):
                try:
                    initial=result.get('initial_blockstats',{}).get('ciuki-ntfs');final=result.get('observed_blockstats_final',{}).get('ciuki-ntfs')
                    fixture['blockstats']={'initial':initial,'final':final}
                    ntfs_fixtures.verify_fixture(fixture,parser.records,initial,final)
                    if result['outcome']=='pass':ntfs_fixtures.verify_records(fixture,parser.records)
                    fixture['independent_comparison']='pass' if result['outcome']=='pass' else 'not_run'
                except (OSError,ValueError) as e:
                    fixture['verification_error']=str(e)
                    fixture['independent_comparison']='fail'
                    if result['outcome']=='pass':
                        result['outcome']='fail';result['reason']=str(e)
            if fixture.get('generator')==win32_fixtures.GENERATOR and fixture.get('path'):
                try:
                    fixture['sha256_after']=sha(fixture['path'])
                    if fixture.get('media') in win32_fixtures.OPTICAL_MEDIA and fixture['sha256_after']!=fixture['sha256']:
                        raise EvidenceError('Win32 CD fixture changed during read-only case')
                    # A FAT fixture disk may legitimately receive installer writes; its hash after the run is recorded only.
                except (OSError,ValueError) as e:
                    result['outcome']='fail';result['reason']=str(e)
            if fixture.get('generator') in ('dos-local','dos-title') and fixture.get('path'):
                try:
                    fixture['sha256_after']=sha(fixture['path'])
                    calibration=fixture['generator']=='dos-title' and fixture.get('calibrate',False)
                    if calibration:
                        dos_titles.extract_captures(fixture,directory/'title-captures')
                    elif fixture['sha256_after']!=fixture['sha256']:raise EvidenceError('DOS workload fixture changed during read-only case')
                    if result['outcome']=='pass':
                        if fixture['generator']=='dos-title':
                            title=case['fixtures'][0]['title']
                            result['dos_title']=dos_titles.parse_serial((directory/'serial.log').read_bytes(),run_id,title,case['fixtures'][0].get('calibrate',False))
                        else:dos_fixtures.verify_records(fixture,parser.records)
                    fixture['independent_comparison']='pass' if result['outcome']=='pass' else 'not_run'
                except (OSError,ValueError) as e:
                    result['outcome']='fail';result['reason']=str(e)
            if fixture.get('corruption') and fixture.get('path'):
                fixture['sha256_after']=sha(fixture['path'])
                if case['id']=='mount-dirty' and fixture['corruption']['defect']=='dirty' and result['outcome']=='pass':
                    try:
                        if not result['cleanup']['clean']:raise EvidenceError('guest must stop before recovery checker')
                        fixture['recovery']=check_recovered_fixture(host,fixture,directory,result['checkers'])
                    except (OSError,ValueError,RuntimeError) as e:
                        result['outcome']='fail';result['reason']=str(e)
                elif fixture['sha256_after']!=fixture['sha256']:
                    result['outcome']='fail';result['reason']='corrupted fixture changed during read-only mount case'
        if (request or '').startswith('f2:'):
            try:record_f2_result(result,parser)
            except (OSError,ValueError,RuntimeError) as e:
                result['outcome']='fail';result['reason']=str(e)
        if (request or '').startswith('f3:'):
            try:record_dos_payloads(result,parser)
            except (OSError,ValueError,RuntimeError) as e:
                result['outcome']='fail';result['reason']=str(e)
        if result['outcome']=='pass' and (case['probe']=='fd-table' or case.get('checks') or case.get('digests') or case.get('crash_observation')):
            try:
                if not result['cleanup']['clean']:raise EvidenceError('QEMU must stop before overlay export')
                if case['probe']=='fd-table':
                    arms=[r for r in parser.records if r.get('event')=='ARM' and r.get('action')=='durable_shutdown']
                    if len(arms)!=1:raise EvidenceError('fd-table requires one durable shutdown ARM')
                    if not case.get('checks') or not case.get('digests'):
                        raise EvidenceError('fd-table requires filesystem checker and guest digest declarations')
                if case.get('digests'):check_digests(host,overlay,directory,case['digests'],result)
                if case.get('checks'):check_overlay(host,overlay,directory,case['checks'],result)
                if case.get('crash_observation'):
                    extent=case['crash_observation']
                    if extent.get('marker_sector'):
                        sectors=sorted({result['marker_manifest'][0]['sector'],*result['cut_point']['durable_sectors']})
                    else:sectors=extent['sectors']
                    result['crash_overlay']=[{'lba':lba,**host.sector_digest(overlay,directory,lba,1,'qcow2')} for lba in sectors]
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                result['outcome']='fail';result['reason']=str(e)
        if setup and overlay.is_file():
            try:
                if not result['cleanup']['clean']:raise EvidenceError('Setup disk check requires verified teardown')
                result['blank_disk']=setup_cd.verify_disk(host,overlay,directory,case['blank_disk_bytes'],qemu_img,sha)
                if not result['blank_disk']['unchanged']:raise EvidenceError('Setup changed the blank destination disk')
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                result['outcome']='fail';result['reason']=str(e)
        if case.get('audio_expectations') and result['outcome'] == 'pass':
            try:
                if not result['cleanup']['clean']: raise EvidenceError('QEMU must stop before WAV analysis')
                if case.get('device_exceptions',{}).get('audio') not in ('ac97', 'es1370', 'sb16'): raise EvidenceError('WAV expectations require a supported audio capture')
                result['audio'] = check_audio_wav(directory/'audio.wav', case['audio_expectations'])
                if result['audio']['failures']: raise EvidenceError('audio waveform: '+', '.join(result['audio']['failures']))
            except (OSError, ValueError, RuntimeError, EOFError, wave.Error) as e:
                result['outcome']='fail'; result['reason']=str(e)
        if accept_session is not None and result['outcome']!='not_run':
            # fx-accept: the independent C: delta of an installer case after a
            # verified teardown, then the step/assertion/figure summary.
            disk=None
            if case.get('disk'):
                try:
                    if not result['cleanup']['clean']:raise EvidenceError('QEMU must stop before the overlay inventory')
                    if not overlay.is_file():raise EvidenceError('no overlay to inventory')
                    # fx-hlacc3 round 2: `image` is the disk the case ran on (its base_image when set);
                    # such a case is judged on that final disk, not on the run's delta.
                    # fx-hlspace: a grown run (disk_grow) reads its overlay's C: at the grown extent.
                    grown=result.get('disk_grow_fixture');extent={}
                    if grown:
                        import disk_resize
                        extent={'after':disk_resize.grown_extent(grown)}
                    delta=win32_inventory.overlay_delta(host,image,overlay,directory,acceptance.disk_probe(case['disk'],case),**extent)
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                    delta={'error':str(e)}
                disk=acceptance.disk_check(case['disk'],delta,case)
            if 'disk_resize' in case:
                # fx-accresize: partitions, BPBs, fsck.fat and file hashes of the overlay after shutdown.
                import disk_resize
                try:
                    if not result['cleanup']['clean']:raise EvidenceError('QEMU must stop before the overlay check')
                    if not overlay.is_file() or 'disk_resize_fixture' not in result:raise EvidenceError('no staged overlay to check')
                    disk=disk_resize.verify(host,case,overlay,directory,result['disk_resize_fixture'])
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                    disk=disk_resize.failed(e)
            selftest=None
            if 'selftest' in case:
                try:
                    if not result['cleanup']['clean']:raise EvidenceError('QEMU must stop before self-test extraction')
                    if not overlay.is_file():raise EvidenceError('no overlay for self-test extraction')
                    selftest=acceptance_selftest.extract(host,image,overlay,directory,case['selftest'],accept_session.parser)
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                    selftest={'check':'selftest','required':True,'status':'fail','checks':[],
                              'counts':{'PASS':0,'SKIP':0,'PASS*':0,'FAIL':0},
                              'first_failure':'evidence: '+str(e),'problems':[str(e)]}
            if case.get('dos_game') or '_dos_gameplay' in case:
                # Gameplay staging (option A, 2026-10-30): G20RUN.BAT copied the pinned
                # tree from D: to C:; the desktop C: journal must hold it byte for byte.
                spec=case.get('dos_game') or {'title':case['_dos_gameplay']['title'],
                                             'role':case['_dos_gameplay']['steps'].get('role','single')}
                try:
                    if not result['cleanup']['clean']:raise EvidenceError('QEMU must stop before the C: tree check')
                    if not overlay.is_file():raise EvidenceError('no overlay for the C: tree check')
                    result['dos_game_tree']=dos_games.verify_copied(host,image,overlay,directory,spec,root)
                except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                    result['dos_game_tree']={'error':str(e)}
                    if result['outcome']=='pass':
                        result['outcome']='fail';result['reason']='installed tree on C: not verified: '+str(e)
            try:
                accept_session.finish(result,disk,selftest)
                if case.get('dos_extenders'):
                    import dos_extender_matrix
                    result['extender_coverage']=dos_extender_matrix.qualify(result,root)
                elif case.get('dos_game'):
                    import dos_extender_matrix
                    result['extender_coverage']=dos_extender_matrix.qualify_game(result,case,root)
            except (OSError,ValueError,RuntimeError,KeyError) as e:
                result['outcome']='fail';result['reason']='acceptance summary failed: '+str(e)
        if session is not None and session.tier=='installers' and session.parser.started:
            # f5-15C: the independent C: delta of this run (canonical image
            # versus the overlay), after verified teardown only.
            try:
                if not result['cleanup']['clean']:raise EvidenceError('QEMU must stop before the overlay inventory')
                session.host_inventory=win32_inventory.overlay_delta(host,image,overlay,directory)
            except (OSError,ValueError,RuntimeError,subprocess.SubprocessError) as e:
                session.host_inventory={'error':str(e)}
        if session is not None:
            try:session.finish(result)
            except (OSError,ValueError,RuntimeError) as e:
                result['outcome']='fail';result['reason']='win32 evidence summary failed: '+str(e)
        if session is not None and case.get('_win32_calibrate'):
            # f5-15C: a completed calibration run (guest END PASS, host delta
            # present) writes installed_files status=calibrated into the
            # workload manifest; the lead reviews the diff and accepts it.
            calibration={'mode':case['_win32_calibrate'],'applied':False}
            try:
                if session.parser.outcome!='pass':raise EvidenceError('guest did not complete the installer flow')
                manifest=win32_runner.calibration(case,session.row,run_id,result['image']['sha256'],session.parser.payload_sha256,
                                                  session.host_inventory,result['win32'].get('installed_inventory',[]),
                                                  session.parser.records,session.frames,case['_win32_calibrate'])
                atomic_write(directory/'calibration.json',json.dumps(manifest,indent=2)+'\n')
                calibration.update(path=str(directory/'calibration.json'),
                                   workloads=str(win32_runner.write_calibration(session.row['id'],manifest,ROOT)),applied=True)
                if result['outcome'] in ('pass','not_run'):
                    # A calibration records evidence; it never passes a gate.
                    result['outcome']='not_run'
                    result['reason']='win32 installers calibration (%s) recorded installed_files status=calibrated: review the frames and the workloads.json diff, then accept'%case['_win32_calibrate']
            except (OSError,ValueError,RuntimeError) as e:
                calibration['error']=str(e)
            result['win32']['calibration']=calibration
        result['image']['sha256_after']=sha(image)
        if result['image']['sha256_after']!=result['image']['sha256']:
            result['outcome']='fail';result['reason']='canonical image changed during run'
        if not result['cleanup']['clean'] or result['reason'] != 'screen captured; serial-disabled subcase requires externally verified screen evidence':
            result['operator_confirmation'] = False
        result['timing']={'host_monotonic_elapsed_seconds':time.monotonic()-launched if launched is not None else None,
                          'guest_domain':'icount' if profile.get('icount') else 'non-icount',
                          'guest_records':[r for r in parser.records if 'timing_domain' in r]}
        result['utc_end']=utc()
        for p in directory.iterdir():
            if p.is_file() and p.name!='result.json':result['artifacts'][p.name]={'sha256':sha(p),'size':p.stat().st_size}
        # --keep retains failure evidence for review, not passing overlays;
        # all passing runs always retain exactly these contract artifacts
        # (a normal boot also keeps its evaluated screendump).
        passing=['serial.log','screen.ppm'] if normal else ['serial.log',*accept_session.screens] if accept else ['serial.log']
        if 'selftest' in case and (directory/'SELFTEST.LOG').is_file():passing.append('SELFTEST.LOG')
        if case.get('_win32_calibrate') or case.get('_win32_play_reference'):
            # Reference collection keeps its screenshots and the manifest proposal.
            passing+=[p.name for p in directory.iterdir() if p.name.startswith(('ui-','screen-')) or p.name=='calibration.json']
        if any(f.get('generator')=='dos-title' and f.get('calibrate') for f in case.get('fixtures',[])):
            passing.append('title-captures')
        with lifetime.ownership():
            if result['outcome']=='pass':
                for p in directory.iterdir():
                    if p.name not in passing and not (retain_overlay and (p==overlay or install and p.name=='untouched.qcow2')):
                        if p.is_dir():shutil.rmtree(p)
                        else:p.unlink()
                result['artifacts']={k:v for k,v in result['artifacts'].items() if k in passing or (retain_overlay and k=='run.qcow2')}
            else:
                for name in ('q','serial.fifo','gate','file-limit'):
                    (directory/name).unlink(missing_ok=True)
            result['artifacts']={k:v for k,v in result['artifacts'].items() if (directory/k).is_file()}
            result['retention']={'keep_requested':keep,'passing_files':['result.json',*passing]}
            (directory/'result.json').write_text(json.dumps(result,indent=2)+'\n')
            lifetime.complete_boot()
        res.prune(directory.parent.parent if case.get('sweep') or install else directory.parent,max(5,case.get('_prune_keep',5)))
    return result,directory


def record_name(records,identity,field):
    """Decode the probe's ordered UTF-8 byte chunks, without normalization."""
    chunks=[r for r in records if r.get('event')=='DATA' and r.get('case')=='name'
            and r.get('id')==identity and r.get('field')==field]
    if not chunks:raise EvidenceError('missing file name chunks')
    data=bytearray()
    try:
        for chunk in chunks:
            payload=bytes.fromhex(chunk['hex'])
            if int(chunk['offset'])!=len(data) or int(chunk['bytes'])!=len(payload) or not 1<=len(payload)<=40:
                raise ValueError()
            data.extend(payload)
        return data.decode('utf-8')
    except (KeyError,ValueError,UnicodeError) as error:
        raise EvidenceError('invalid file name chunks') from error


def check_digests(host,overlay,directory,declarations,result):
    """Independently compare guest measurements after verified teardown."""
    for item in declarations:
        matches=[r for r in result['observed'] if all(r.get(k)==str(v) for k,v in item['where'].items())]
        if item['kind']=='file' and 'drive' in item:
            path=item['drive']+':'+item['path']
            matches=[r for r in matches if record_name(result['observed'],r.get('id'),'path')==path]
        if len(matches)!=1:raise EvidenceError('missing or duplicate digest evidence')
        record=matches[0]
        if item['kind'] == 'elf':
            # Interim controllers hash the embedded ELF, which is the exact
            # build artifact incbin'd by build_kernel.py, not a FAT path.
            path = (ROOT / item['path']).resolve()
            if not path.is_relative_to((ROOT / 'build/f0').resolve()) or path.suffix != '.elf':
                raise res.Refusal('invalid embedded ELF comparison path')
            if not path.is_file():
                raise EvidenceError('missing embedded ELF comparison source')
            measured = {'size': path.stat().st_size, 'sha256': sha(path)}
            result['digests'].append({'declaration':item,'measured':measured,'guest':record})
            if record.get('sha256') != measured['sha256'] or \
                    'file_bytes' in record and record['file_bytes'] != str(measured['size']):
                raise EvidenceError('guest ELF digest/size mismatch')
            continue
        source=item.get('source','overlay')
        if source=='fixture':
            index=item['fixture'];manifest=result['fixtures']['manifest']
            if type(index) is not int or not 0<=index<len(manifest):raise res.Refusal('invalid digest fixture')
            image=Path(manifest[index]['path']);fmt='raw'
            if sha(image)!=manifest[index]['sha256']:raise EvidenceError('fixture image changed during boot')
        elif source=='overlay':image=overlay;fmt='qcow2'
        elif source=='backing':image=Path(result['image']['path']);fmt='raw'
        else:raise res.Refusal('unknown digest source')
        if item['kind']=='sector':
            lba=item['lba'];count=item.get('count',1)
            if record.get('lba')!=str(lba) or record.get('count',str(count))!=str(count):
                raise EvidenceError('guest digest sector range mismatch')
            measured=host.sector_digest(image,directory,lba,count,fmt)
        elif item['kind']=='file':
            path=item['path']
            if not path.startswith('/') or ('drive' not in item and record.get('name_hex')!=path.encode('utf-8').hex()):
                raise EvidenceError('guest digest file name mismatch')
            if source=='fixture':measured=host.file_digest(image,directory,path)
            else:
                offset=item['offset'];size=item['size']
                if type(offset) is not int or type(size) is not int or offset<0 or size<=0 or offset+size>result['image']['size']:
                    raise res.Refusal('invalid digest partition extent')
                # Existing FUSE export exposes only a read-only partition view.
                if source=='backing':volume=str(image)+'@@'+str(offset);measured=host.file_digest(volume,directory,path)
                else:
                    with host.export_readonly(image,directory,offset,size) as volume:
                        measured=host.file_digest(volume,directory,path)
        else:raise res.Refusal('unknown digest kind')
        result['digests'].append({'declaration':item,'measured':measured,'guest':record})
        if record.get('size',str(measured['size']) if item['kind']=='sector' else None)!=str(measured['size']) or record.get('sha256')!=measured['sha256']:
            raise EvidenceError('guest digest mismatch')


def check_overlay(host,overlay,directory,checks,result):
    """Called only after verified QEMU teardown. Export exactly one partition."""
    offset=checks['offset'];size=checks['size']
    if type(offset) is not int or type(size) is not int or offset<0 or size<=0 or offset+size>result['image']['size']:
        raise res.Refusal('invalid checker partition extent')
    with host.export_readonly(overlay,directory,offset,size) as volume:
        for args in (['mdir','-V'],):
            version=host.checker(args,directory);result['checkers'].append({'kind':'version',**version})
            if version['returncode']!=0:raise EvidenceError('checker version unavailable')
        checked=host.checker(['fsck.fat','-n',str(volume)],directory)
        result['checkers'].append({'kind':'version','tool':'fsck.fat','version':checked['output'].splitlines()[0] if checked['output'] else 'unknown'})
        fsck_report={'kind':'fsck.fat',**checked};result['checkers'].append(fsck_report)
        allowed=checks.get('fsck_exit_codes',[0])
        if checked['returncode'] not in allowed:raise EvidenceError('undeclared fsck.fat result')
        if checks.get('interrupted_files'):
            fsck_report['interrupted_outcomes']=classify_crash_checker(
                checked,checks['interrupted_files'],checks.get('interrupted_patterns',[]),checks.get('dirty',True))
        elif checked['returncode']!=0 or checks.get('classify_all_output'):
            patterns=checks.get('interrupted_patterns',[])
            lines=[line for line in checked['output'].splitlines() if line.strip()]
            if not patterns or any(not any(re.fullmatch(p,line) for p in patterns) for line in lines):
                raise EvidenceError('unclassified interrupted filesystem discrepancy')
        import native_paths  # img53L: logical ::/ paths read at their layout-1 physical place
        layout=native_paths.detect(volume,strict=False)
        listing=host.checker(['mdir','-i',str(volume),native_paths.mtools_physical(layout,checks.get('listing_path','::/SYSTEM/TESTS'))],directory)
        result['checkers'].append({'kind':'mtools',**listing})
        if listing['returncode']!=0:raise EvidenceError('mtools listing failed')
        for expected in checks.get('listing_contains',[]):
            if expected not in listing['output']:raise EvidenceError('mtools names/sizes mismatch')
        for item in checks.get('files',[]):
            checked=host.checker(['mtype','-i',str(volume),native_paths.mtools_physical(layout,item['path'])],directory)
            result['checkers'].append({'kind':'mtools-hash',**checked})
            if checked['returncode'] or ('sha256' in item and checked['output_sha256']!=item['sha256']):
                raise EvidenceError('mtools file digest mismatch')
            contains=item.get('contains',[])
            if not isinstance(contains,list) or any(not isinstance(s,str) or not s for s in contains) or not ('sha256' in item or contains):
                raise res.Refusal('file check requires sha256 or nonempty contains strings')
            if any(s not in checked['output'] for s in contains):
                raise EvidenceError('mtools file content mismatch')
        for path in checks.get('empty_files',[]):
            measured=host.file_digest(volume,directory,native_paths.mtools_physical(layout,path).removeprefix('::'))
            result['checkers'].append({'kind':'mtools-empty','path':path,**measured})
            if measured!={'size':0,'sha256':hashlib.sha256(b'').hexdigest()}:
                raise EvidenceError('undeclared interrupted file outcome: '+path)
        if checks.get('interrupted_files'):
            check_crash_files(host,volume,directory,fsck_report['interrupted_outcomes'],result['checkers'])
    result['durability_observations'].append({'read_only_export':True,'qemu_stopped':True,'checker_passed':True})


def run_case(root,suite,case,profile,image,executable,firmware,host=None,keep=False,qemu_img='qemu-img'):
    if case_kind(case)==iso_selftest.KIND:
        return iso_selftest.run_case(root,suite,case,profile,image,executable,firmware,
                                    host or Host(),keep,qemu_img,_run_boot,sha)
    if case_kind(case)==setup_install.KIND:
        return setup_install.run_case(root,suite,case,profile,image,executable,firmware,
                                      host or Host(),keep,qemu_img,_run_boot,sha)
    if case_kind(case)==acceptance.KIND and 'update' in case and '_update' not in case:
        import update_scenario
        return update_scenario.run_case(root,suite,case,profile,image,executable,firmware,
                                        host or Host(),keep,qemu_img,_run_boot,sha)
    if 'guests' in case:
        if 'lan_live' in case:
            import lan_live
            return lan_live.run_group(root,suite,case,profile,image,executable,firmware,host or Host(),keep,qemu_img,_run_boot)
        import lan_runner
        return lan_runner.run_pair(root,suite,case,profile,image,executable,firmware,host or Host(),keep,qemu_img,_run_boot)
    if case.get('sweep'):
        return run_sweep(root,suite,case,profile,image,executable,firmware,host,keep,qemu_img)
    boots=case.get('boots')
    if not boots and any(a['type']=='cut' for a in case.get('actions',[])):
        raise res.Refusal('crash cut requires a declared reboot sequence')
    if not boots:return _run_boot(root,suite,case,profile,image,executable,firmware,host,keep,qemu_img)
    if not 2<=len(boots)<=5:raise res.Refusal('declared reboot sequence needs 2..5 boots')
    if any(a['type']=='cut' for a in boots[-1].get('actions',case.get('actions',[]))):
        raise res.Refusal('reboot sequence must finish with independent observation')
    shared=None;sequence=[];directories=[];baseline=sha(image)
    for index,boot in enumerate(boots):
        selected={**case,**boot};selected.pop('boots',None)
        if index and case.get('crash_sequence') and sequence[0]['marker_manifest']:
            selected['crash_observation']={'sectors':[r['lba'] for r in sequence[0]['crash_overlay']]}
        selected['id']=case['id']+f'-boot-{index+1}'
        result,directory=_run_boot(root,suite,selected,profile,image,executable,firmware,host,keep,qemu_img,
                                   shared_overlay=shared,retain_overlay=True)
        directories.append(directory)
        if shared is None:shared=directory/'run.qcow2'
        sequence.append({'boot':index+1,'run_id':result['run_id'],'overlay':str(shared),
                         'image_sha256':result['image']['sha256'],'outcome':result['outcome'],
                         'observed':result['observed'],'cut_point':result['cut_point'],'cleanup':result['cleanup'],
                         'stimulus':result['stimulus'],'fixtures':result['fixtures'],'fault':result['fault'],
                         'disk_cache_mode':result['disk_cache_mode'],'patch_manifest':result['patch_manifest'],
                         'marker_manifest':result['marker_manifest'],'crash_overlay':result.get('crash_overlay'),
                         'checkers':result['checkers'],'digests':result['digests'],'durability_observations':result['durability_observations']})
        if result['outcome']!='pass' or result['image']['sha256']!=baseline:break
    if result['outcome']=='pass' and case.get('crash_sequence'):
        try:
            first,last=sequence[0],sequence[-1]
            point=first['cut_point'];reboot=[r for r in last['observed'] if r.get('case')=='crash_reboot']
            if not point or point.get('index')!=case['crash_sequence']['index'] or not point.get('next_write_suspended'):
                raise EvidenceError('missing exact gated crash cut')
            if len(reboot)!=1 or reboot[0].get('lost')!='0' or reboot[0].get('scan_corrupt')!='0' or \
                    reboot[0].get('recovered')!='1' or reboot[0].get('reasons')!='0' or \
                    reboot[0].get('mode')!='rw' or reboot[0].get('reason')!='dirty_recovered' or int(reboot[0]['writes'])<4:
                raise EvidenceError('undeclared crash reboot scan outcome')
            if first['crash_overlay']!=last['crash_overlay'] or not first['crash_overlay']:
                raise EvidenceError('reboot changed the interrupted directory sector')
            reports=[[r for r in b['checkers'] if r.get('kind')=='fsck.fat'] for b in (first,last)]
            if any(len(r)!=1 for r in reports):raise EvidenceError('missing crash checker report')
            outcomes=[r[0]['interrupted_outcomes'] for r in reports]
            if outcomes[0]['dirty'] is not True or outcomes[1]['dirty'] is not False or outcomes[0]['files']!=outcomes[1]['files']:
                raise EvidenceError('crash checker outcomes differ between boots')
            # Only the dirty diagnostic and its no-repair proposal may vanish.
            removed={'Dirty bit is set. Fs was not properly unmounted and some data may be corrupt.',
                     ' Automatically removing dirty bit.','Leaving filesystem unchanged.'}
            normalized=[[re.sub(r'^.*check-volume\.raw:', 'volume:', line) for line in r[0]['output'].splitlines()
                         if line.strip() and line not in removed] for r in reports]
            if normalized[0]!=normalized[1]:raise EvidenceError('crash checker outcomes differ between boots')
            result['crash_comparison']={'index':point['index'],'durable_sectors':point['durable_sectors'],
                                        'scan_corrupt':0,'lost':0,'reboot_writes':int(reboot[0]['writes']),
                                        'dirty_recovered':True,'directory_unchanged':True,'checkers_match':True}
        except (KeyError,ValueError,RuntimeError) as e:
            result['outcome']='fail';result['reason']=str(e)
    if result['outcome']=='pass':shared.unlink(missing_ok=True)
    if shared.exists() or result['outcome']=='pass':
        first=json.loads((directories[0]/'result.json').read_text());first['artifacts'].pop('run.qcow2',None)
        if shared.exists():first['artifacts']['run.qcow2']={'sha256':sha(shared),'size':shared.stat().st_size}
        (directories[0]/'result.json').write_text(json.dumps(first,indent=2)+'\n')
    result['case']=case['id'];result['reboot_sequence']=sequence
    result['unattempted_boots']=len(boots)-len(sequence)
    (directory/'result.json').write_text(json.dumps(result,indent=2)+'\n')
    return result,directory


def run_sweep(root, suite, case, profile, image, executable, firmware, host=None, keep=False, qemu_img='qemu-img'):
    """Bounded relaunches, one overlay/run id; never rebuild the backing image."""
    host = host or Host(); run_id = secrets.token_hex(4); baseline = sha(image)
    maximum = case.get('max_boots', 11)
    if type(maximum) is not int or not 1 <= maximum <= 40: raise res.Refusal('invalid sweep boot bound')
    parent = root / 'build/test-runs' / suite / run_id
    host.preflight(root / 'build/test-runs'); parent.mkdir(parents=True, exist_ok=False)
    shared = parent / 'run.qcow2'
    sequence = []; ended = False; number = 1; result = None
    directory = parent / 'boot-1'
    try:
        lifetime.run([qemu_img,'create','-f','qcow2','-b',str(image),'-F','raw',str(shared)],
                       check=True,stdout=subprocess.DEVNULL,timeout=10)
        for number in range(1, maximum + 1):
            selected = {**case, '_run_id':run_id, '_sweep_boot':number}
            directory = parent / ('boot-' + str(number)); result = None
            result, directory = _run_boot(root,suite,selected,profile,image,executable,firmware,host,keep,qemu_img,
                                          shared_overlay=shared,retain_overlay=True)
            result['sweep_boot'] = number
            sequence.append(result)
            if sha(image) != baseline:
                result['outcome'] = 'fail'; result['reason'] = 'sweep backing image changed'; break
            if result['outcome'] != 'pass': break
            if any(r['event'] == 'SWEEP_END' for r in result['observed']): ended = True; break
            if not result.get('sweep_continue') and not any(r['event'] == 'PANIC' for r in result['observed']):
                result['outcome'] = 'fail'; result['reason'] = 'sweep boot did not request continuation'; break
    except (Exception, KeyboardInterrupt) as error:
        # Boot setup and finalization can fail outside _run_boot's collector
        # try block. Preserve any completed evidence and attribute the error
        # to this boot, so main writes a failed case instead of bare REFUSED.
        if result is None:
            try: result = load(directory / 'result.json')
            except (OSError,ValueError): result = {}
        result.update(schema_version=1,suite=suite,probe=case['probe'],case=case['id'],
                      run_id=run_id,sweep_boot=number,outcome='fail',utc_end=utc(),
                      reason=type(error).__name__ + ': ' + (str(error) or type(error).__name__),
                      runner_exception={'type':type(error).__name__,'text':str(error)})
        result.setdefault('observed',[])
        result.setdefault('cleanup',{'clean':False,'reason':'boot did not finish'})
        directory.mkdir(parents=True,exist_ok=True)
        if sequence and sequence[-1].get('sweep_boot') == number: sequence[-1] = result
        else: sequence.append(result)
    if not ended and result['outcome'] == 'pass':
        result['outcome'] = 'fail'; result['reason'] = 'sweep exceeded bounded boot count'
    if result['outcome'] != 'pass': result['reason'] = f"sweep boot {number}: " + result['reason']
    aggregate = {**result, 'sweep_boots':sequence, 'case':case['id'], 'run_id':run_id,
                 'overlay_path':str(shared), 'image_sha256':baseline}
    (directory / 'result.json').write_text(json.dumps(aggregate,indent=2)+'\n')
    if aggregate['outcome'] == 'pass' and not keep: shared.unlink(missing_ok=True)
    return aggregate, directory


def select_cases(suite, identities):
    """Select explicit cases for one title without changing suite predicates."""
    if not identities:
        return suite
    # fx-accept: any case of an acceptance suite (acc-t23) may be run alone.
    if not suite.get('acceptance') and any(c.get('kind') not in (*win32_runner.KINDS,setup_cd.KIND,setup_install.KIND,iso_selftest.KIND) for c in suite['cases'] if not c.get('_smoke')):
        raise res.Refusal('--case currently supports only Win32 acceptance tiers, acceptance suites and real Setup')
    missing = set(identities) - {c.get('id') for c in suite['cases']}
    if missing:
        raise res.Refusal('unknown suite case: ' + ', '.join(sorted(missing)))
    return {**suite, 'cases': [c for c in suite['cases'] if c.get('_smoke') or c.get('id') in identities]}


@lifetime.protected_main
def main(argv=None):
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--physical-capture',type=Path,action='append',default=[])
    ap.add_argument('--image-sha256',help='verified historical image hash (physical import only)')
    ap.add_argument('suite');ap.add_argument('--image',type=Path);ap.add_argument('--profile');ap.add_argument('--keep',action='store_true')
    ap.add_argument('--case', action='append', default=[], help='run only these exact case IDs (repeatable)')
    ap.add_argument('--win32-calibrate', choices=win32_runner.CALIBRATION_MODES,
                    help='f5-15C installers tier: record the manifest instead of asserting it (install, then full)')
    ap.add_argument('--win32-play-reference', help='private observer/capture request; collect reference evidence without qualification')
    options=ap.parse_args(argv)
    try:
        if options.image_sha256 and (not options.physical_capture or not re.fullmatch('[0-9a-f]{64}',options.image_sha256)):
            raise res.Refusal('--image-sha256 requires physical capture and 64 lowercase hex digits')
        if not all(c.isalnum() or c in '-_' for c in options.suite):raise res.Refusal('invalid suite name')
        lifetime.set_summary(ROOT/'build/test-runs'/options.suite/'summary.json',options.suite)
        suite=select_cases(load_suite(options.suite), options.case)
        if options.win32_play_reference:
            selected = [c for c in suite['cases'] if not c.get('_smoke')]
            if options.suite != 'f5-play' or len(options.case) != 1 or len(selected) != 1 or options.win32_calibrate:
                raise res.Refusal('--win32-play-reference requires one explicit f5-play case')
            win32_play.local_file(options.win32_play_reference, ROOT, win32_play.PRIVATE)
            selected[0]['_win32_play_reference'] = options.win32_play_reference
        if options.win32_calibrate:
            if not options.case or any(c.get('kind')!='win32-installer' for c in suite['cases'] if not c.get('_smoke')):
                raise res.Refusal('--win32-calibrate needs explicit win32-installer --case selections')
            for c in suite['cases']:
                if not c.get('_smoke'):c['_win32_calibrate']=options.win32_calibrate
        if suite.get('image')!='full':raise res.Refusal('only canonical full HDD suites are supported in F0')
        with res.SlotLock(res.common_lock(ROOT)):
            Host().preflight(ROOT/'build/test-runs')
            if options.physical_capture:
                from physical import import_sweep
                image=(options.image or ROOT/'build/f0/ciukios.img').resolve()
                if not image.is_file(): raise res.Refusal('canonical image missing')
                canonical_hash = sha(image)
                imported = [import_sweep(capture,canonical_hash,suite['cases'],suite.get('physical_cases',[]),options.image_sha256)
                            for capture in options.physical_capture]
                summary = []
                for index, case in enumerate(suite['cases']):
                    matches = [items[index] for items in imported if items[index]['observed']]
                    result = matches[0] if matches else imported[0][index]
                    if len(matches) > 1: raise res.Refusal('duplicate physical evidence for case: ' + case['id'])
                    summary.append(result)
                dest=ROOT/'build/test-runs'/options.suite/'summary.json'
                dest.parent.mkdir(parents=True,exist_ok=True)
                complete = all(r['sweep_complete'] for r in summary)
                atomic_write(dest,json.dumps({'schema_version':1,'suite':options.suite,'profile':'physical',
                                            'sweep_complete':complete,'image_sha256':options.image_sha256 or canonical_hash,
                                            'canonical_image_sha256':canonical_hash,
                                            'historical_image':bool(options.image_sha256 and options.image_sha256 != canonical_hash),
                                            'cases':summary},indent=2)+'\n')
                for result in summary: print(result['outcome'].upper()+': '+result['case']+' — '+result['reason'],flush=True)
                return 0 if complete and all(r['outcome']=='pass' for r in summary) else 1
            host_evidence=None
            if suite.get('host_tests') or options.suite in ('all','f2-all') or options.suite.startswith(('f1-','f2-','f3-','f4-','f5-','f6-')):
                # fx-hostprereq: on a clean HEAD the PASS host-sweep record of that commit
                # (`make test-host`, a superset of this discovery) is the host evidence.
                host_evidence,unused=host_sweep_evidence(ROOT)
                if host_evidence is not None:
                    print('HOST: %s %s (sha256 %s, source commit %s, recorded %s%s) replaces unittest discovery'%(
                          host_evidence['source'],host_evidence['record'],host_evidence['record_sha256'],host_evidence['source_commit'],
                          host_evidence['recorded_at'],
                          ', swept on %s, carry %s'%(host_evidence['swept_commit'],host_evidence['carry']) if 'carry' in host_evidence else ''),flush=True)
                else:
                    print('HOST: no usable host-sweep record ('+unused+'); running unittest discovery',flush=True)
                    started=time.monotonic()
                    try:
                        checked=lifetime.run([sys.executable,'-m','unittest','discover','-s','tests/host','-v'],cwd=ROOT,capture_output=True,timeout=HOST_DISCOVERY_TIMEOUT,
                                               env={**os.environ,'PYTHONDONTWRITEBYTECODE':'1'})
                    except subprocess.TimeoutExpired as error:
                        raise res.Refusal(str(error)+'\n'+HOST_SWEEP_ALTERNATIVE) from error
                    output=checked.stdout+checked.stderr
                    if len(output)>res.LOG_CAP:raise res.Refusal('host fixture evidence exceeds log cap')
                    print(output.decode(errors='replace'),end='',flush=True)
                    host_evidence={'outcome':'pass' if checked.returncode==0 else 'fail','returncode':checked.returncode,
                                   'duration_seconds':time.monotonic()-started,'output_sha256':hashlib.sha256(output).hexdigest(),
                                   'fixture_outcomes':output.decode(errors='replace')}
                    if checked.returncode:raise res.Refusal('host runner prerequisite failed')
            image=(options.image or ROOT/'build/f0/ciukios.img').resolve()
            if not image.is_file():raise res.Refusal('canonical image missing; QEMU/physical runner qualification not_run')
            executable=shutil.which('qemu-system-i386')
            if not executable:raise res.Refusal('qemu-system-i386 unavailable')
            toolchain=json.loads((ROOT/'config/toolchain.json').read_text())
            firmware=find_firmware(executable)
            cases=expand_cases(suite);summary=[]
            accept_suite=bool(suite.get('acceptance'))
            if accept_suite:
                # fx-accept: one suite run keeps every case directory (retention
                # still deletes passing overlays) and older runs are pruned.
                # Lead 2026-11-26: parallel shards of one suite share this directory;
                # keeping only the shard's own count pruned the other shards' failure
                # evidence, so an acceptance run keeps at least 300 run directories.
                cases=[{**c,'_prune_keep':max(len(cases)+1,300)} for c in cases]
            for index,case in enumerate(cases):
                name=options.profile or case['profile']
                if not all(c.isalnum() or c in '-_' for c in name):raise res.Refusal('invalid profile name')
                profile=load(ROOT/'tests/profiles'/f'{name}.json')
                if profile['machine']!=toolchain['qemu_machine']:raise res.Refusal('profile machine does not match pinned toolchain')
                if case.get('selector','').startswith(('f1:','f2:','f3:','f4:','f5:','f6:')) and profile.get('icount')!='shift=1,sleep=on':raise res.Refusal('F1/F2/F3/F4/F5/F6 evidence requires pinned icount profile')
                if options.suite!='f0-smoke' and profile['accelerator']!='tcg' and not case.get('_smoke'):raise res.Refusal('CPU correctness evidence requires TCG')
                case_image=image
                if case_kind(case) in (setup_cd.KIND,setup_install.KIND,iso_selftest.KIND):
                    case_image=(ROOT/case['iso']).resolve()
                    if not case_image.is_file():raise res.Refusal('canonical Setup ISO missing')
                if accept_suite and case.get('base_image'):
                    # fx-hlacc3: a case that starts from its own disk image (acc-hl-play:
                    # Half-Life installed); absent, the case is not run.
                    case_image,absent=acceptance.base_image(case,ROOT)
                    if case_image is None:
                        summary.append({'case':case.get('id',case['probe']),'outcome':'not_run','reason':absent,
                                        'item':case.get('item'),'title':case.get('title'),'blocking':case.get('blocking',True)})
                        print('NOT_RUN: '+summary[-1]['case']+' — '+absent,flush=True)
                        continue
                result,directory=run_case(ROOT,options.suite,case,profile,case_image,executable,firmware,keep=options.keep)
                if host_evidence is not None:
                    result['host_probe']=host_evidence
                    (directory/'result.json').write_text(json.dumps(result,indent=2)+'\n')
                summary.append({'case':case.get('id',case['probe']),'attempt':case.get('attempt',1),'boot_kind':case.get('boot_kind','cold'),'run_id':result['run_id'],'outcome':result['outcome'],'result':str(directory/'result.json'),'evidence':result,
                                **({'item':case.get('item'),'title':case.get('title'),'blocking':case.get('blocking',True)} if accept_suite else {})})
                # Preserve essential textual evidence before the next run can
                # prune old directories (the ten-boot matrix exceeds five runs).
                checkpoint=ROOT/'build/test-runs'/options.suite/'summary.json'
                checkpoint_rows=summary
                if suite.get('browser_wan') and not options.case:
                    checkpoint_rows=[*summary,browser_wan.pending_row(('qemu-t23',))]
                atomic_write(checkpoint,json.dumps({'schema_version':1,'suite':options.suite,'cases':checkpoint_rows},indent=2)+'\n')
                print(result['outcome'].upper()+': '+summary[-1]['case']+' — '+result['reason'],flush=True)
                if accept_suite:
                    # Acceptance items are independent; only a gate (the first
                    # boot to the desktop) stops the run when it fails.
                    gate=case.get('gate')
                    checks=(result.get('acceptance') or {}).get('checks',{})
                    if gate and result['outcome']=='fail' and (gate is True or not checks or checks.get(gate,{}).get('status')=='fail'):
                        summary.extend({'case':c.get('id',c['probe']),'outcome':'not_run','reason':'gate %s failed'%case.get('id'),
                                        'item':c.get('item'),'title':c.get('title'),'blocking':c.get('blocking',True)} for c in cases[index+1:]);break
                elif failed_prerequisite(case,result):
                    summary.extend({'case':c.get('id',c['probe']),'outcome':'not_run','reason':'prerequisite failed'} for c in cases[index+1:]);break
            if suite.get('physical_import_required'):
                from physical import import_evidence
                imports=[]
                for capture in options.physical_capture:
                    acquisition=capture/'acquisition.json'
                    if acquisition.stat().st_size>128*1024:raise res.Refusal('physical acquisition exceeds 128 KiB limit')
                    metadata=json.loads(acquisition.read_text())
                    probe=selector(metadata['selector'],metadata.get('selector_source','menu'))['probe']
                    physical_cases=suite.get('physical_cases',[])
                    selected=next((c for c in physical_cases if c['probe']==probe and
                                   c['target'] in metadata.get('model','').lower()),None)
                    if selected is None and physical_cases and probe=='safe':
                        raise res.Refusal('physical safe capture does not match declared T23/E500 target')
                    expected=selected['expected'] if selected else next((c['expected'] for c in suite['cases'] if c['probe']==probe),None)
                    if expected is None:raise res.Refusal('physical probe is not declared by the suite')
                    imported=import_evidence(capture,sha(image),expected)
                    imported['case']=selected['id'] if selected else 'physical-selector/evidence-import'
                    imports.append(imported)
                if suite.get('physical_cases'):
                    for physical_case in suite['physical_cases']:
                        matching=[r for r in imports if r['case']==physical_case['id']]
                        summary.append({'case':physical_case['id'],'outcome':'pass' if matching else 'not_run',
                                        'reason':'operator-confirmed menu capture imported' if matching else 'physical menu evidence required',
                                        'imports':matching})
                else:
                    summary.append({'case':'physical-selector/evidence-import','outcome':'pass' if imports else 'not_run',
                                    'reason':'operator-confirmed evidence imported' if imports else 'operator-confirmed physical records required','imports':imports})
            if suite.get('browser_wan') and not options.case:
                summary.append(browser_wan.acceptance_row(image, required_environments=('qemu-t23',)))
            dest=ROOT/'build/test-runs'/options.suite/'summary.json'
            atomic_write(dest,json.dumps({'schema_version':1,'suite':options.suite,'cases':summary},indent=2)+'\n')
            if accept_suite:
                # fx-accept: the one-page summary next to summary.json.
                print(acceptance.write_summary(options.suite,summary,dest.with_name('summary.txt')),end='',flush=True)
                return 0 if acceptance.verdict(summary,require_dos=options.suite=='acc-t23')[0]=='ACCEPTED' else 1
            return 0 if all(r['outcome']=='pass' for r in summary) else 1
    except (res.Refusal,OSError,ValueError,subprocess.SubprocessError) as e:
        print('REFUSED: '+str(e),file=sys.stderr);return 2


if __name__=='__main__':sys.exit(main())
