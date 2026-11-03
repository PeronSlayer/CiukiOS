#!/usr/bin/env python3
"""Private, image-bound operator qualification of live sites (no host fetch).

Prepare an unanswered checklist, capture normal-boot evidence with netsurf_probe
and on the T23, then check it. Missing observations are never a pass. URLs stay
in the private site list; public summaries identify sites only by number.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
from datetime import datetime
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[2]
ENVIRONMENTS = ('qemu-t23', 't23')
CHECKS = ('dhcp', 'dns', 'gateway', 'rtc', 'entropy_provenance', 'production_ca',
          'redirects', 'assets', 'forms', 'navigation', 'rendering')
OPTIONAL = {'redirects', 'assets', 'forms'}
KINDS = {'tls', 'http', 'layout', 'network'}


def digest(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read_json(path):
    path = Path(path)
    if path.stat().st_size > 1024 * 1024:
        raise ValueError('qualification JSON exceeds 1 MiB')
    return json.loads(path.read_text())


def sites(path):
    """An explicit private JSON array; do not guess the owner's required list."""
    urls = read_json(path)
    if not isinstance(urls, list) or not 1 <= len(urls) <= 32 or len(set(urls)) != len(urls):
        raise ValueError('private sites must be 1..32 distinct HTTP(S) URLs')
    for url in urls:
        if not isinstance(url, str) or len(url) > 4096 or re.search(r'[\s\x00-\x1f\x7f]', url):
            raise ValueError('invalid private site URL')
        parsed = urlsplit(url)
        if parsed.scheme not in ('http', 'https') or not parsed.hostname or parsed.username or parsed.password:
            raise ValueError('private sites require HTTP(S), a hostname and no credentials')
        if parsed.hostname in ('fixture.test', 'untrusted.test'):
            raise ValueError('live qualification cannot use fixture hosts')
    return urls


def template(urls, image_hash, ca_hash):
    return {'schema_version': 1, 'image_sha256': image_hash, 'production_ca_sha256': ca_hash,
            'sites_sha256': hashlib.sha256(json.dumps(urls, separators=(',', ':')).encode()).hexdigest(),
            'observations': [
                {'site': i, 'environment': env, 'observed_utc': '', 'operator': '',
                 'normal_boot': False, 'test_anchors': None, 'resolver_override': None, 'tls_proxy': None,
                 'nic': '', 'rtc_mode': '', 'utc_offset_minutes': None, 'latency_ms': None,
                 'status': 'not_run', 'http_status': 0, 'final_scheme': '', 'tls': '',
                 'checks': {name: {'status': 'not_run', 'detail': ''} for name in CHECKS},
                 'limitations': [], 'artifacts': []}
                for env in ENVIRONMENTS for i in range(1, len(urls) + 1)]}


def evaluate(urls, evidence, image_hash, ca_hash, base, required_environments=ENVIRONMENTS):
    expected = template(urls, image_hash, ca_hash)
    for key in ('schema_version', 'image_sha256', 'production_ca_sha256', 'sites_sha256'):
        if evidence.get(key) != expected[key]:
            raise ValueError('qualification identity mismatch: ' + key)
    rows = evidence.get('observations')
    if not isinstance(rows, list) or len(rows) > 64:
        raise ValueError('qualification observations must be a bounded list')
    indexed = {}
    if not required_environments or set(required_environments)-set(ENVIRONMENTS):
        raise ValueError('unknown required environment')
    allowed = {(i, env) for env in ENVIRONMENTS for i in range(1, len(urls)+1)}
    wanted = {(i, env) for env in required_environments for i in range(1, len(urls)+1)}
    for row in rows:
        key = (row.get('site'), row.get('environment'))
        if type(row.get('site')) is not int or key not in allowed or key in indexed:
            raise ValueError('duplicate or unexpected site/environment observation')
        indexed[key] = row
    reports = []
    for number, env in sorted(wanted):
        row = indexed.get((number, env))
        errors = []
        if row is None:
            reports.append({'site': number, 'environment': env, 'outcome': 'not_run', 'reason': 'missing observation'})
            continue
        if row.get('status') not in ('pass', 'limited', 'fail', 'not_run'):
            raise ValueError('invalid observation status')
        if row.get('status') != 'pass':
            errors.append('site status ' + row.get('status'))
        try:
            stamp = row.get('observed_utc', '')
            if not stamp.endswith('Z'):
                raise ValueError('UTC required')
            datetime.fromisoformat(stamp[:-1]+'+00:00')
        except (ValueError, TypeError):
            errors.append('dated UTC observation required')
        if not isinstance(row.get('operator'), str) or not row['operator'].strip():
            errors.append('operator confirmation required')
        if row.get('normal_boot') is not True or any(row.get(k) is not False for k in ('test_anchors', 'resolver_override', 'tls_proxy')):
            errors.append('normal production network/trust profile required')
        if row.get('nic') != ('i82559er' if env == 'qemu-t23' else 'e100'):
            errors.append('T23 NIC evidence required')
        offset = row.get('utc_offset_minutes')
        if row.get('rtc_mode') not in ('utc', 'local') or type(offset) is not int or not -840 <= offset <= 840 or (row.get('rtc_mode') == 'utc' and offset != 0):
            errors.append('RTC UTC/local-time calibration required')
        if type(row.get('latency_ms')) not in (int, float) or not 0 < row['latency_ms'] <= 300000:
            errors.append('measured NIC/route latency required')
        if type(row.get('http_status')) is not int or not 200 <= row['http_status'] < 300:
            errors.append('successful final HTTP status required')
        scheme = row.get('final_scheme')
        if scheme not in ('http', 'https') or (urls[number-1].startswith('https:') and scheme != 'https') or row.get('tls') != ('TLS1.2' if scheme == 'https' else 'none'):
            errors.append('protocol observation required')
        checks = row.get('checks', {})
        if not isinstance(checks, dict) or set(checks) != set(CHECKS):
            errors.append('complete checklist required')
        else:
            for name, check in checks.items():
                if not isinstance(check, dict) or not isinstance(check.get('detail'), str) or not check['detail'].strip() or not (
                    check.get('status') == 'pass' or (name in OPTIONAL and check.get('status') == 'not_applicable')):
                    errors.append(name + ' unqualified')
        limitations = row.get('limitations')
        if not isinstance(limitations, list) or len(limitations) > 32:
            raise ValueError('limitations must be a bounded list')
        for limitation in limitations:
            if limitation.get('kind') not in KINDS or not isinstance(limitation.get('detail'), str) or not limitation['detail'].strip():
                raise ValueError('limitation requires tls/http/layout/network and precise detail')
        if row['status'] in ('limited', 'fail') and not limitations:
            errors.append('precise limitation required')
        if limitations:
            errors.append('unresolved site limitations')
        artifacts = row.get('artifacts', [])
        if not isinstance(artifacts, list) or len(artifacts) > 32:
            raise ValueError('artifacts must be a bounded list')
        kinds = set()
        for artifact in artifacts:
            kind = artifact.get('kind')
            if kind not in ('serial', 'screen', 'disk-log'):
                raise ValueError('unknown WAN artifact kind')
            path = Path(artifact.get('path', ''))
            if not path.is_absolute():
                path = Path(base) / path
            if not path.is_file() or not path.stat().st_size or digest(path) != artifact.get('sha256'):
                errors.append('missing or changed ' + kind + ' artifact')
            else:
                kinds.add(kind)
            if kind == 'serial' and path.is_file():
                if path.stat().st_size > 8*1024*1024:
                    errors.append('serial exceeds 8 MiB bound')
                else:
                    serial = path.read_text(errors='replace')
                    if any(marker in serial for marker in ('probe=browser', 'fixture.test', 'untrusted.test', '[browser-test]')):
                        errors.append('fixture serial is not live evidence')
        if not {'serial', 'screen', *({'disk-log'} if env == 't23' else set())} <= kinds:
            errors.append('serial, screen and physical disk logs required')
        outcome = 'pass' if not errors else 'not_run' if row['status'] == 'not_run' else 'fail'
        reports.append({'site': number, 'environment': env, 'outcome': outcome,
                        'reason': '; '.join(errors) if errors else 'operator-qualified live site',
                        'limitation_kinds': [l['kind'] for l in limitations]})
    return reports


def pending_row(required_environments=ENVIRONMENTS):
    return {'case': 'acc-netsurf-live', 'item': 5, 'title': 'Live sites: '+', '.join(required_environments),
            'blocking': True, 'outcome': 'not_run', 'reason': 'live qualification not yet evaluated'}


def acceptance_row(image, environ=None, required_environments=ENVIRONMENTS):
    """Fail-closed summary row; never includes the private URLs or artifacts."""
    env = os.environ if environ is None else environ
    row = {**pending_row(required_environments),
           'blocking': True, 'outcome': 'not_run', 'reason': 'set CIUKI_WAN_SITES and CIUKI_WAN_EVIDENCE'}
    if not env.get('CIUKI_WAN_SITES') or not env.get('CIUKI_WAN_EVIDENCE'):
        return row
    try:
        path = Path(env['CIUKI_WAN_EVIDENCE'])
        evidence = read_json(path)
        reports = evaluate(sites(env['CIUKI_WAN_SITES']), evidence, digest(image),
                           digest(ROOT/'third_party/cacert/CACERT.PEM'), path.parent, required_environments)
        row.update(outcome='pass' if all(r['outcome'] == 'pass' for r in reports) else
                   'fail' if any(r['outcome'] == 'fail' for r in reports) else 'not_run',
                   reason='image-bound live operator qualification', evidence={'browser_wan': reports,
                   'browser_wan_identity': {**{key: evidence[key] for key in
                       ('image_sha256', 'production_ca_sha256', 'sites_sha256')}, 'evidence_sha256': digest(path)}})
    except (OSError, ValueError, TypeError, KeyError, AttributeError):
        # Do not echo an exception that might contain a private URL/path.
        row.update(outcome='fail', reason='invalid, missing, or mismatched private WAN evidence')
    return row


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('action', choices=('prepare', 'check'))
    ap.add_argument('--sites', type=Path, required=True)
    ap.add_argument('--image', type=Path, default=ROOT/'build/f0/ciukios.img')
    ap.add_argument('--evidence', type=Path, required=True)
    args = ap.parse_args(argv)
    if args.action == 'prepare':
        data = template(sites(args.sites), digest(args.image), digest(ROOT/'third_party/cacert/CACERT.PEM'))
        # Never overwrite an operator's completed evidence; private by default.
        fd = os.open(args.evidence, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
        with os.fdopen(fd, 'w') as stream:
            json.dump(data, stream, indent=2);stream.write('\n')
        print('Unanswered live checklist created; no site is qualified.')
        return 0
    row = acceptance_row(args.image, {'CIUKI_WAN_SITES': str(args.sites), 'CIUKI_WAN_EVIDENCE': str(args.evidence)})
    print(json.dumps(row, indent=2))
    return 0 if row['outcome'] == 'pass' else 1


if __name__ == '__main__':
    raise SystemExit(main())
