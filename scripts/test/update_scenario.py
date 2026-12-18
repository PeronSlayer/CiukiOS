"""fx-updatedist round 3: the CiukiOS Update scenarios on QEMU (build/codex/updatedist-qemu.md).

Acceptance cases of tests/suites/f9-update.json, selected at run time by the runner
(`scripts/test/acceptance.sh --suite f9-update --case update-<scenario>`): a normal boot of the
canonical image on a copy-on-write overlay (docs/design/test-architecture.md rules 1-3; no fw_cfg
request, as every acceptance case: the production update path runs with no test hook in the guest),
the automatic logon of the ready image's administrator, a FAT USB stick the runner writes for this run
and a restricted user network whose only exit is the loopback fixture (scripts/test/https_fixture.py)
reached as 10.0.2.100:80/443.

Scenarios: `check` (the feed reads "up to date"), `resume` (a download cut at 40 % and resumed with
Range, 206), `install` (download, install, restart, identity = the record's to_identity) and
`rollback` (a feed older than the accepted one is refused: TUF 1.0.37 5.4, "old-feed").

Inputs: the signed files the lead produced with the production key (scripts/make_update.py feed-init,
release, feed-resign) in build/test-runs/update-inputs/<scenario>/updates/qemu/ (and, for rollback,
the older feed in updates/replay/qemu/). The runner opens only the files the layout names (feed.txt,
feed.sig, the packages the feed lists) and refuses any other file by its name without opening it, so
a key never travels with the inputs and is never read. The feed signature is checked with the public
key the image trusts (config/update-public-key.pem). The inputs are deleted when the run passes.

Guest setup (PREP.BAT on the stick, run in the administrator's Terminal): HOSTS maps ciukios.com to
the fixture; `ciuki-update trust add` installs this run's synthetic CA in the machine trust store
(C:\\SYSTEM\\SETTINGS\\Trusted Roots, round 3: CiukiOS Update never reads a personal store);
`ciuki-update config automatic=off feed=https://ciukios.com/updates channel=qemu`. The scenario's
RUN.BAT (and AFTER.BAT after the restart) write the command output to the stick, which the runner
reads after QEMU stopped. SPDX-License-Identifier: MIT"""
import hashlib
import importlib.util
import json
import re
import secrets
import shutil
import subprocess
from pathlib import Path

import acceptance as acc
from evidence import EvidenceError
import https_fixture
import resources as res
import runner_lifetime as lifetime

ROOT = Path(__file__).resolve().parents[2]
SCENARIOS = ('check', 'resume', 'install', 'rollback')
CHANNEL = 'qemu'
HOST = 'ciukios.com'
FEED = 'https://ciukios.com/updates'
REPLAY = 'replay'                      # the rollback case's older feed: /updates/replay/qemu/
INPUTS = 'build/test-runs/update-inputs'
PUBLIC_KEY = ROOT / 'config/update-public-key.pem'
CERTS = ROOT / 'tests/suites/fixtures/f6-browser'   # the fixture's own listener certificates (no update role)
STICK_BYTES = 32 * 1024 ** 2
FILES_MAX = 256
CASE_KEYS = {'id', 'kind', 'probe', 'profile', 'timeout', 'expected', 'item', 'title', 'update', 'note',
             '_prune_keep'}  # run.py adds _prune_keep to every case of an acceptance suite before the run
PREFIX = r'^\[user \d+\] '
USB = r'^\[usb-storage\] volume drive=(?P<usb>[A-Z]) part=\d+ (?:fs=FAT(?:12|16|32)? )?fat=\d+ mode=rw '
# What the runner may find in an inputs tree, by relative path; nothing else is opened or accepted.
SERVED = re.compile(r'updates/(?:%s/)?%s/(?:feed\.txt|feed\.sig|site\.json|packages/[A-Za-z0-9._-]+\.cup|'
                    r'notes/[A-Za-z0-9._-]+\.html)' % (REPLAY, CHANNEL))
UNSERVED = re.compile(r'states/[A-Za-z0-9._-]+\.json')        # make_update.py's local records: listed, never opened


def make_update():
    spec = importlib.util.spec_from_file_location('update_scenario_make_update', ROOT / 'scripts/make_update.py')
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def validate_case(case, root=ROOT):
    """The suite case (no steps: they are generated from the inputs at run time) or, during the boot,
    the generated acceptance case."""
    if '_update' in case:
        return acc.validate_case(case, root)
    def refuse(ok, why):
        if not ok:
            raise res.Refusal('update case: ' + why)
    refuse(not set(case) - CASE_KEYS, 'keys ' + ', '.join(sorted(CASE_KEYS)))
    refuse(case.get('kind') == acc.KIND and case.get('probe') == acc.KIND, 'kind and probe are acceptance')
    refuse(case.get('profile') == 'qemu-t23', 'profile qemu-t23 (its i82559er NIC and USB)')
    refuse(case.get('expected') == {'evidence_kind': acc.KIND}, 'expected is {"evidence_kind": "acceptance"}')
    refuse(type(case.get('timeout')) is int and 600 <= case['timeout'] <= 7200, 'timeout 600..7200 s')
    spec = case.get('update')
    refuse(isinstance(spec, dict) and set(spec) == {'scenario', 'inputs'}, 'update: {scenario, inputs}')
    refuse(spec['scenario'] in SCENARIOS, 'scenario ' + ' | '.join(SCENARIOS))
    refuse(isinstance(spec['inputs'], str) and re.fullmatch(re.escape(INPUTS) + r'/[a-z0-9][a-z0-9-]{0,31}', spec['inputs']),
           'inputs ' + INPUTS + '/<name>')
    # The steps this case would run must be a valid acceptance case (placeholder facts).
    acc.validate_case(generated(case, placeholder_facts(spec['scenario']), 'feedc0de'), root)
    return acc.KIND


def placeholder_facts(scenario):
    record = {'url': 'packages/p.cup', 'size': 100000, 'sha256': '0' * 64, 'to_identity': '1' * 64, 'version': '1.0',
              'name': 'p.cup', 'kernel': True}
    return {'scenario': scenario, 'sequence': 2, 'feed_sha256': '2' * 64, 'records': [] if scenario in ('check', 'rollback') else [record],
            'replay_sequence': 1 if scenario == 'rollback' else None, 'cut': 40000 if scenario == 'resume' else None,
            'root': None, 'files': []}


def inputs(root, spec, pub=PUBLIC_KEY, now=None):
    """The scenario's signed inputs, checked: a dict of facts (feed sequence and SHA-256, records with
    sizes and target identities, the replay sequence, the cut offset). Raises res.Refusal."""
    import datetime as dt
    base = Path(root) / spec['inputs']
    runs = (Path(root) / 'build/test-runs').resolve()
    if base.is_symlink() or not base.is_dir() or not base.resolve().is_relative_to(runs):
        raise res.Refusal('update inputs: %s is not a directory of this checkout\'s build/test-runs' % spec['inputs'])
    files = []
    for path in sorted(base.rglob('*')):
        relative = path.relative_to(base).as_posix()
        if len(files) >= FILES_MAX:
            raise res.Refusal('update inputs: more than %d entries' % FILES_MAX)
        if path.is_symlink():
            raise res.Refusal('update inputs: %s is a symbolic link' % relative)
        if path.is_dir():
            continue
        if not (SERVED.fullmatch(relative) or UNSERVED.fullmatch(relative)):
            # Refused by name, never opened: the runner takes signed files only (a key never travels here).
            raise res.Refusal('update inputs: %s is not a signed update file (feed.txt, feed.sig, site.json, '
                              'packages/*.cup, notes/*.html); remove it' % relative)
        files.append(relative)
    make = make_update()
    def feed(where):
        site = base / where
        try:
            text, signature = (site / 'feed.txt').read_bytes(), (site / 'feed.sig').read_bytes()
        except OSError:
            raise res.Refusal('update inputs: %s/feed.txt and feed.sig are required' % where) from None
        try:
            header, records = make.parse_feed(text)
        except ValueError as error:
            raise res.Refusal('update inputs: %s/feed.txt: %s' % (where, error)) from None
        if header['channel'] != CHANNEL:
            raise res.Refusal('update inputs: %s/feed.txt is the feed of channel %s, not %s' % (where, header['channel'], CHANNEL))
        if not 1 <= len(signature) <= 80:
            raise res.Refusal('update inputs: %s/feed.sig size' % where)
        if not make.verify_feed(text, signature, Path(pub)):
            raise res.Refusal('update inputs: %s/feed.sig does not verify with %s (the key the image trusts)' % (where, Path(pub).name))
        moment = now or dt.datetime.now(dt.timezone.utc).replace(tzinfo=None)   # _feed_date is naive UTC
        if make._feed_date(header['expires'], 'expires') <= moment:
            raise res.Refusal('update inputs: %s/feed.txt expired at %s: re-sign it (feed-resign)' % (where, header['expires']))
        return header, records, hashlib.sha256(text).hexdigest()
    header, records, digest = feed('updates/' + CHANNEL)
    facts = {'scenario': spec['scenario'], 'sequence': int(header['sequence']), 'feed_sha256': digest, 'records': [],
             'replay_sequence': None, 'cut': None, 'root': base / 'updates', 'files': files}
    for r in records:
        package = base / 'updates' / CHANNEL / r['url']
        if r['url'] not in [f.removeprefix('updates/%s/' % CHANNEL) for f in files]:
            raise res.Refusal('update inputs: the feed lists %s, which is not in the inputs' % r['url'])
        data = package.read_bytes()
        if len(data) != int(r['size']) or hashlib.sha256(data).hexdigest() != r['sha256']:
            raise res.Refusal('update inputs: %s does not match the feed (size or SHA-256)' % r['url'])
        try:
            manifest = make.parse_package(data)[0].decode('ascii', 'replace')
        except SystemExit as error:
            raise res.Refusal('update inputs: %s: %s' % (r['url'], error)) from None
        # update.c sets kernel_changed for /System/VMM.ELF (either layout): the start then restarts once more.
        kernel = any(line.startswith('file ') and not line.startswith('file remove ') and
                     line.rsplit(' ', 1)[-1].casefold() in ('/system/vmm.elf', '/ciukios/system/vmm.elf')
                     for line in manifest.splitlines())
        facts['records'].append({'url': r['url'], 'name': r['url'].rsplit('/', 1)[-1], 'size': int(r['size']),
                                 'sha256': r['sha256'], 'to_identity': r['to_identity'], 'from_identity': r['from_identity'],
                                 'version': r['version'], 'restart': r['restart'], 'kernel': kernel})
    scenario = spec['scenario']
    if scenario in ('resume', 'install') and len(facts['records']) != 1:
        raise res.Refusal('update inputs: the %s scenario needs a feed with exactly one package (the image\'s)' % scenario)
    if scenario == 'resume':
        facts['cut'] = max(1, facts['records'][0]['size'] * 2 // 5)
    if scenario == 'rollback':
        old, _, _ = feed('updates/%s/%s' % (REPLAY, CHANNEL))
        if int(old['sequence']) >= facts['sequence']:
            raise res.Refusal('update inputs: the replayed feed (sequence %s) must be older than the served one (%d)'
                              % (old['sequence'], facts['sequence']))
        facts['replay_sequence'] = int(old['sequence'])
    return facts


# ---- the stick ----------------------------------------------------------------

def batch(lines):
    return ('\r\n'.join(['@echo off', *lines]) + '\r\n').encode('ascii')


def prep_script():
    """%1: the stick's drive letter. HOSTS, the machine trust store, update.cfg on the qemu channel."""
    return batch(['echo 10.0.2.100 %s > /System/Settings/HOSTS' % HOST,
                  'ciuki-update trust add %1:\\FIXTURE.CER > %1:\\TRUST.TXT',
                  'ciuki-update config automatic=off feed=%s channel=%s > %%1:\\CONFIG.TXT' % (FEED, CHANNEL)])


def run_script(scenario):
    lines = {'check': ['ciuki-update check > %1:\\CHECK.TXT'],
             'resume': ['ciuki-update download > %1:\\DOWNLOAD.TXT'],
             'install': ['ciuki-update install > %1:\\INSTALL.TXT'],
             'rollback': ['ciuki-update check > %1:\\CHECK.TXT',
                          'ciuki-update config feed=%s/%s > %%1:\\CONFIG2.TXT' % (FEED, REPLAY),
                          'ciuki-update check > %1:\\REPLAY.TXT']}[scenario]
    return batch([*lines, END])


def after_script():
    return batch(['ciuki-update status > %1:\\STATUS.TXT', 'ciuki-update check > %1:\\AFTER.TXT', END])


def make_stick(directory, certs, scenario):
    """A FAT16 stick in directory (this run's, below build/test-runs) with FIXTURE.CER (the run's CA, DER),
    PREP.BAT, RUN.BAT and, for install, AFTER.BAT."""
    directory = Path(directory)
    path = directory / 'update-usb.img'
    with path.open('xb') as stream:
        stream.truncate(STICK_BYTES)
    lifetime.run(['mkfs.fat', '-F', '16', '-n', 'UPDATES', str(path)], check=True, stdout=subprocess.DEVNULL, timeout=30)
    scripts = {'PREP.BAT': prep_script(), 'RUN.BAT': run_script(scenario)}
    if scenario == 'install':
        scripts['AFTER.BAT'] = after_script()
    for name, data in scripts.items():
        (directory / name).write_bytes(data)
    for source in (Path(certs) / 'FIXTURE.CER', *(directory / n for n in scripts)):
        lifetime.run(['mcopy', '-i', str(path), str(source), '::/' + source.name], check=True, timeout=30)
    return path


def stick_files(path, names=('TRUST.TXT', 'CONFIG.TXT', 'CHECK.TXT', 'DOWNLOAD.TXT', 'INSTALL.TXT', 'CONFIG2.TXT',
                             'REPLAY.TXT', 'STATUS.TXT', 'AFTER.TXT')):
    """The command output the guest wrote: {name: {key: value}} (the last value of a key wins), for the files present."""
    out = {}
    for name in names:
        got = subprocess.run(['mtype', '-i', str(path), '::/' + name], capture_output=True, timeout=30)
        if got.returncode or len(got.stdout) > 64 * 1024:
            continue
        values = {}
        for line in got.stdout.decode('utf-8', 'replace').replace('\r', '').split('\n'):
            for token in line.split(' '):
                key, eq, value = token.partition('=')
                if eq and re.fullmatch(r'[a-z_]{1,24}', key):
                    values[key] = value
        out[name] = values
    return out


# ---- the steps ------------------------------------------------------------------

def step(name, check='update', **kw):
    return {'name': name, 'check': check, **kw}


def terminal(prefix):
    return [step(prefix + '-terminal', actions=[{'keys': 'meta_l+r', 'pause': 1.0}, {'text': '/Programs/terminal'}, {'keys': 'ret'}],
                 settle=2),
            step(prefix + '-focus', timeout=120,
                 wait=PREFIX + r'\[desktop\] focus pid=\d+ window=\d+ titled=1 internal=0 app=(?:Terminal|terminal)$')]


# fx-f9update: the runner orders a step wait -> settle -> actions (acceptance.py _advance), so a step that
# types a command never waits for what the command writes: the wait would run first, before the typing
# (QEMU run bf180dbc waited 600 s for a record of RUN.BAT and never typed it). A command is four steps:
# one types it; one waits for the kernel's launch record of its first program (a dropped keystroke fails
# here, in two minutes, not at the long wait); one waits for what the command produces; one waits for
# the batch's END (below). The waits search from the moment the typing step began sending its keys (the
# runner's cursor), then each from the line after the previous match.
LAUNCH = r'^\[launch-stage\] name=ciuki-update pid=\d+ '
# PREP.BAT's last command, `ciuki-update config ...`, saves the Automatic Updates settings through the
# kernel's system-settings service (system setting 14, CIUKI_SYSTEM_SETTING_UPDATES, sysvc_jobs.c), which
# logs the save: the deterministic proof that PREP.BAT reached its end (HOSTS and the trust store come
# before it in the batch). A refused save (result<0) ends the step at once.
SETTINGS_SAVED = r'^\[sysvc\] setting saved uid=\d+ setting=14 bytes=\d+ result=%s$'
# After the record the program prints its four lines and exits, then the Terminal writes them to
# CONFIG.TXT, closes the redirection and the batch ends; the stick's write-back after the record (below)
# shows CONFIG.TXT on the medium. Keys typed while the Terminal runs a batch are not taken
# (apps/terminal/app.c: a busy Terminal without a foreground child drops them), so the next command is
# typed after this settle, and its own launch record (run-started) proves the keys were taken.
PROMPT_SETTLE = 5
# RUN.BAT and AFTER.BAT end with END (a last ciuki-update whose output goes to the stick): its launch
# record proves every earlier line of the batch ended (a batch runs its lines in order) and the stick's
# quick-removal write-back after it (mount.c: STORAGE_QUIET_MS after the last change, logged) proves
# the earlier output files are on the medium, which the runner reads after QEMU stopped. Without it the
# close step's Alt+F4 could end the Terminal, or QEMU stop, before the last file was written back.
END = 'ciuki-update status > %1:\\END.TXT'
WRITTEN_BACK = r'^\[storage\] quick_removal drive=<<usb>> fs=\w+ result=0 '


# fx-f9update round 2 (review r1 finding 2): the settle before a batch line is typed. RUN.BAT follows
# prep-done's PROMPT_SETTLE, so 1 s more is enough; AFTER.BAT is typed into a Terminal that took focus on the
# first start after an update was applied, so it gets PREP.BAT's 8 s (a new Terminal window, as prep).
TYPE_SETTLE = 1
NEW_TERMINAL_SETTLE = 8
# Round 2 (review r1 finding 6): a launch record that does not come within LAUNCH_TIMEOUT means the Terminal did
# not take the line (it was busy, or the keys reached no window): the line is typed once more, after Esc (the
# Terminal's Esc empties its input line, apps/terminal/app.c), and the step passes if that launch comes.
LAUNCH_TIMEOUT = 120


def command(name, text, wait, timeout=600, check='update', settle=TYPE_SETTLE, fail=None):
    """Type a batch command line, wait for its first program to start (typing it once more if it did not),
    for its records (`fail`: records that end the step at once), then for the batch's END line and the
    stick's write-back after it."""
    done = step(name + '-done', check, timeout=timeout, wait=wait)
    if fail:
        done['fail'] = fail
    return [step(name, check, actions=[{'text': text}, {'keys': 'ret'}], settle=settle),
            step(name + '-started', check, timeout=LAUNCH_TIMEOUT, wait=LAUNCH,
                 fallback={'actions': [{'keys': 'esc', 'pause': 0.5}, {'text': text}, {'keys': 'ret'}],
                           'timeout': LAUNCH_TIMEOUT, 'counts_as': 'pass'},
                 note='a line the Terminal did not take is typed once more'),
            done,
            step(name + '-end', check, timeout=300, wait=[LAUNCH, WRITTEN_BACK],
                 note='the batch reached END.TXT and the stick was written back')]


def prep_steps():
    return [step('prep', actions=[{'text': '<<usb>>:\\PREP.BAT <<usb>>'}, {'keys': 'ret'}], settle=8,
                 note='HOSTS, the machine trust store, update.cfg on the qemu channel'),
            step('prep-done', timeout=300, settle=PROMPT_SETTLE, wait=[SETTINGS_SAVED % '0', WRITTEN_BACK],
                 fail=SETTINGS_SAVED % r'-\d+',
                 note='PREP.BAT ended: ciuki-update config saved update.cfg (system setting 14), CONFIG.TXT written back')]


def feed_wait(sequence, result=0):
    return r'^\[update\] feed channel=%s sequence=%d result=%d(?: record=damaged)?$' % (CHANNEL, sequence, result)


# Round 2 (review r1 finding 6): the kernel's record of a refused feed (update_cache.c: result=-<errno>, also
# "expired"). A failed `trust add`, an unreachable fixture or a bad signature ends run-done at once instead of
# after its timeout. The rollback scenario expects one refusal: the replayed older feed with -116 (ESTALE).
def feed_refused(sequence=None, allowed=None):
    which = r'\d+' if sequence is None else '%d' % sequence
    code = r'-\d+' if allowed is None else r'-(?!%d\b)\d+' % -allowed
    return r'^\[update\] feed channel=%s sequence=%s result=%s\b' % (CHANNEL, which, code)


def generated(case, facts, run_id):
    """The acceptance case this scenario runs (steps from the inputs' facts)."""
    scenario = facts['scenario']
    sequence = facts['sequence']
    steps = [{'template': 'boot', 'prefix': 'b1', 'check': 'update', 'settle': 15},
             step('usb-ready', since='boot', timeout=60, wait=USB),
             *terminal('t1'),
             *prep_steps()]
    run = '<<usb>>:\\RUN.BAT <<usb>>'
    if scenario == 'check':
        steps += command('run', run, feed_wait(sequence), fail=feed_refused())
    elif scenario == 'rollback':
        replay = facts['replay_sequence']
        steps += command('run', run, [feed_wait(sequence), feed_wait(replay, -116)],
                         fail=[feed_refused(sequence), feed_refused(replay, allowed=-116)])
    else:
        record = facts['records'][0]
        waits = [feed_wait(sequence), r'^\[update\] cache begin bytes=%d result=0$' % record['size'],
                 r'^\[update\] cache verify bytes=%d result=0$' % record['size']]
        if scenario == 'install':
            waits.append(r'^\[update\] cache action=5 uid=\d+ result=0 ')
        steps += command('run', run, waits, timeout=1800, fail=feed_refused())
    resets = 0
    if scenario == 'install':
        record = facts['records'][0]
        resets = 2 if record['kernel'] else 1
        steps += [step('close-terminal', actions=[{'keys': 'alt+f4', 'pause': 1.0}], settle=2),
                  step('restart', 'restart', arm='reset', settle=5,
                       actions=[{'keys': ['esc', 'esc', 'ctrl+esc', 'u'], 'pause': 1.0}, {'sleep': 2}, {'keys': 'r', 'pause': 1.0},
                                {'keys': 'ret'}], note='Start > Shut Down... > Restart (R) > Enter'),
                  step('restart-power', 'restart', timeout=240,
                       wait=[r'^\[power\] reboot requested by pid \d+ attempt=\d+ progress=\d+ storage=\w+$',
                             r'^\[storage\] completion drive=C kind=durable result=0 ']),
                  step('restart-reset', 'restart', wait_event='RESET', timeout=180)]
        apply = (r'^\[update\] apply result=0 files=\d+ changed=\d+ skipped=\d+ kernel=%d rolled_back=0 version=%s target=%s$'
                 % (1 if record['kernel'] else 0, re.escape(record['version']), record['to_identity']))
        if record['kernel']:
            # The new kernel is on disk, the old one in memory: the start restarts once more (update_boot.c).
            # armed at the step's start: the reset follows the restarting record at once
            steps += [step('apply', 'restart', arm='reset', timeout=1800, wait=[apply, r'^\[update\] restarting after apply ']),
                      step('apply-reset', 'restart', wait_event='RESET', timeout=300),
                      {'template': 'boot', 'prefix': 'b2', 'check': 'restart', 'settle': 15},
                      step('identity', 'restart', since='boot', timeout=60,
                           wait=r'^\[update\] identity=%s base=' % record['to_identity'])]
        else:
            steps += [{'template': 'boot', 'prefix': 'b2', 'check': 'restart', 'settle': 15},
                      step('apply', 'restart', since='boot', timeout=60, wait=apply)]
        steps += [step('usb-again', 'restart', since='boot', timeout=60, wait=USB),
                  *terminal('t2'),
                  *command('after', '<<usb>>:\\AFTER.BAT <<usb>>', feed_wait(sequence), check='restart',
                           settle=NEW_TERMINAL_SETTLE, fail=feed_refused())]
    steps.append(step('close', 'update' if scenario != 'install' else 'restart', actions=[{'keys': 'alt+f4', 'pause': 1.0}], settle=2))
    out = {'id': case['id'], 'kind': acc.KIND, 'probe': acc.KIND, 'profile': case['profile'], 'timeout': case['timeout'],
           'expected': {'evidence_kind': acc.KIND}, 'item': case.get('item', 1), 'title': case['title'], 'steps': steps,
           'devices': {'network': 'i82559er'}, 'update': case['update'], '_update': {k: v for k, v in facts.items() if k not in ('root',)},
           '_run_id': run_id}
    out['_update']['files'] = list(facts['files'])
    if resets:
        out['resets'] = resets
    return out


class Session(acc.Session):
    """An acceptance session whose text actions name the stick's drive letter (<<usb>>, captured from
    the [usb-storage] record of this boot)."""
    def _expand(self, actions):
        out = []
        for action in actions:
            if 'text' in action and '<<usb>>' in action['text']:
                drive = self.vars.get('usb')
                if not drive or not re.fullmatch('[A-Z]', drive):
                    raise EvidenceError('the update stick was not observed on this boot')
                action = {**action, 'text': action['text'].replace('<<usb>>', drive)}
            out += super()._expand([action])
        return out


# ---- the verdict ------------------------------------------------------------------

def judge(facts, requests, files, ca_id):
    """[] when the run shows the scenario, else the problems (fixture records and the stick's files)."""
    problems = []
    def need(ok, why):
        if not ok:
            problems.append(why)
    scenario, sequence = facts['scenario'], facts['sequence']
    trust, config = files.get('TRUST.TXT', {}), files.get('CONFIG.TXT', {})
    need(trust.get('result') == 'ok' and trust.get('root') == ca_id, 'TRUST.TXT: the run\'s CA was not installed system-wide')
    need(config.get('channel') == CHANNEL and config.get('result') == 'ok', 'CONFIG.TXT: update.cfg is not on the qemu channel')
    http = [r for r in requests if r.get('path')]
    need(bool(http), 'the fixture saw no request')
    need(all(r.get('scheme') == 'https' and r.get('sni') == HOST for r in http), 'a request did not use HTTPS to %s' % HOST)
    need(not any(r.get('handshake_error') for r in requests), 'a TLS handshake failed')
    for leaf in ('feed.txt', 'feed.sig'):
        need(any(r.get('path') == '/updates/%s/%s' % (CHANNEL, leaf) and r.get('status') == 200 for r in http),
             'no GET /updates/%s/%s answered 200' % (CHANNEL, leaf))
    if scenario == 'check':
        got = files.get('CHECK.TXT', {})
        need(got.get('result') == 'up-to-date' and got.get('sequence') == str(sequence), 'CHECK.TXT: not up to date at sequence %d' % sequence)
    elif scenario == 'rollback':
        first, replay = files.get('CHECK.TXT', {}), files.get('REPLAY.TXT', {})
        need(first.get('sequence') == str(sequence) and first.get('result') in ('up-to-date', 'found', 'other-version'),
             'CHECK.TXT: the served feed was not accepted')
        need(files.get('CONFIG2.TXT', {}).get('feed') == '%s/%s' % (FEED, REPLAY), 'CONFIG2.TXT: the replay feed was not configured')
        need(replay.get('result') == 'old-feed', 'REPLAY.TXT: the older feed was not refused (result=old-feed)')
        need(any(r.get('path') == '/updates/%s/%s/feed.txt' % (REPLAY, CHANNEL) and r.get('status') == 200 for r in http),
             'the replayed feed was not fetched')
    else:
        record = facts['records'][0]
        package = [r for r in http if r.get('update') == '%s/%s' % (CHANNEL, record['url'])]
        if scenario == 'resume':
            got = files.get('DOWNLOAD.TXT', {})
            need(got.get('download') == 'ok' and got.get('held') == str(record['size']), 'DOWNLOAD.TXT: download=ok held=%d missing' % record['size'])
            cut = [r for r in package if r.get('cut')]
            need(len(cut) == 1 and cut[0].get('bytes') == facts['cut'] and cut[0].get('range') is None,
                 'the first whole GET of the package was not cut at %d bytes' % facts['cut'])
            need(any(r.get('status') == 206 and r.get('range') == 'bytes=%d-' % facts['cut'] and not r.get('cut') for r in package),
                 'no resumed GET with Range: bytes=%d- answered 206' % facts['cut'])
        else:
            got, status, after = files.get('INSTALL.TXT', {}), files.get('STATUS.TXT', {}), files.get('AFTER.TXT', {})
            need(got.get('result') == '0' and got.get('disposition') in ('waiting-user', 'applied-live'), 'INSTALL.TXT: the package was not staged')
            need(got.get('sha256') == record['sha256'], 'INSTALL.TXT: another package was installed')
            need(status.get('identity') == record['to_identity'], 'STATUS.TXT: the identity after the restart is not the record\'s to_identity')
            need(after.get('result') == 'up-to-date', 'AFTER.TXT: the updated computer does not read up to date')
            need(any(r.get('status') == 200 and not r.get('cut') for r in package), 'the package was not downloaded whole')
    return problems


def run_case(root, suite, case, profile, image, executable, firmware, host, keep, qemu_img, boot, sha):
    validate_case(case, root)
    spec = case['update']
    facts = inputs(root, spec)
    run_id = secrets.token_hex(4)
    fixture = Path(root) / 'build/test-runs' / suite / (run_id + '-update')
    fixture.mkdir(parents=True, exist_ok=False)
    certs = fixture / 'certs'
    result = directory = None
    try:
        ca_id = https_fixture.update_certificates(certs)
        stick = make_stick(fixture, certs, spec['scenario'])
        server = https_fixture.FixtureServer(CERTS, updates=facts['root'], update_certs=certs, update_cut=facts['cut']).start()
        try:
            selected = {**generated(case, facts, run_id), '_update_ports': (server.http_port, server.https_port),
                        '_update_usb': str(stick)}
            result, directory = boot(root, suite, selected, profile, image, executable, firmware,
                                     host=host, keep=keep, qemu_img=qemu_img)
        finally:
            server.stop()
        snapshot = server.snapshot()
        files = stick_files(stick)
        problems = judge(facts, snapshot['requests'], files, ca_id)
        result['update_scenario'] = {'scenario': spec['scenario'], 'sequence': facts['sequence'], 'feed_sha256': facts['feed_sha256'],
                                     'records': facts['records'], 'cut': facts['cut'], 'replay_sequence': facts['replay_sequence'],
                                     'ca_sha256': ca_id, 'stick': files, 'fixture': snapshot, 'problems': problems,
                                     'network': 'restricted slirp; guestfwd to the loopback fixture only'}
        if result.get('outcome') == 'pass' and problems:
            result.update(outcome='fail', reason='update scenario: ' + '; '.join(problems))
        (directory / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as error:
        if result is None:
            raise res.Refusal('update scenario: ' + str(error)) from error
        result.update(outcome='fail', reason=str(error))
        if directory is not None:
            (directory / 'result.json').write_text(json.dumps(result, indent=2) + '\n')
    finally:
        shutil.rmtree(certs, ignore_errors=True)      # the run's synthetic CA and leaf keys never outlive it
    if result and result.get('outcome') == 'pass' and not keep:
        shutil.rmtree(fixture, ignore_errors=True)
        base = (Path(root) / spec['inputs']).resolve()
        if base.is_relative_to((Path(root) / INPUTS).resolve()):
            shutil.rmtree(base, ignore_errors=True)   # the lead's signed inputs: deleted when the run passes
    return result, directory


def qemu_args(case):
    """The user network's forwarding to the fixture and the stick (appended by acceptance.qemu_args)."""
    args = []
    if case.get('_update_usb'):
        path = Path(case['_update_usb']).resolve()
        if not path.is_relative_to((ROOT / 'build/test-runs').resolve()) or not path.is_file():
            raise res.Refusal('update stick must belong to this checkout\'s build/test-runs')
        name = str(path).replace(',', ',,')
        args += ['-device', 'piix3-usb-uhci,id=upd-uhci', '-drive',
                 f'file={name},format=raw,if=none,id=upd-usb,cache=writethrough',
                 '-device', 'usb-storage,id=upd-stick,bus=upd-uhci.0,drive=upd-usb']
    return args


def netdev(case):
    """The restricted user network with the fixture's two relays (10.0.2.100:80 and :443)."""
    ports = case.get('_update_ports')
    if not ports:
        raise res.Refusal('update case has no fixture ports: run_case starts the fixture first')
    return ','.join(['user,id=ciuknet0,restrict=on', *https_fixture.guestfwd_options(*ports)])
