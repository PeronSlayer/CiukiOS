"""DOS extender certificate and delivered-output negative controls; no VM."""
import array
import copy
import hashlib
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import time
from types import SimpleNamespace
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'scripts/test'))
import acceptance
import dos_extender_matrix as matrix
import dos_output
import dos_games
import resources
import run as runner

SCRATCH=ROOT/'build/host/dosproof-unit'
SCRATCH.mkdir(parents=True,exist_ok=True)


def records(change=None):
    result=[]
    for second in range(31):
        for path in ('pcm','opl','sink'):
            n=second*48000
            values=[n,n*10000,n*10000,n,n,48000,0,0,0]
            if change: change(path,second,values)
            result.append('[dos-output] vm=2 gen=7 path=%s frames=%d energy=%d,%d nonzero=%d,%d rate=%d starved=%d fifo=%d halts=%d' % (path,*values))
    return result


def header():
    return b'RIFF'+struct.pack('<I',0)+b'WAVEfmt '+struct.pack('<IHHIIHH',16,1,2,48000,192000,4,16)+b'data'+struct.pack('<I',0)


class OutputTests(unittest.TestCase):
    def test_entry_pcm_cannot_satisfy_scored_gameplay_effects(self):
        # Blake Stone img23: entry sound delivered, then only OPL music
        # during play. Nonzero cumulative PCM totals are not new effects.
        def entry_only(path, second, values):
            if path == 'pcm':
                values[1:5] = [19956487442, 19956487442, 33337, 33337]
        result = dos_output.assess(records(entry_only), 2, 7, 'both')
        self.assertEqual(result['failures'], ['pcm: silent/low-energy channel 0',
                                              'pcm: silent/low-energy channel 1'])
        self.assertEqual(result['paths']['pcm']['energy'], [0, 0])
        self.assertEqual(result['paths']['pcm']['nonzero'], [0, 0])
        self.assertGreater(result['paths']['opl']['energy'][0], 0)
        self.assertGreater(result['paths']['sink']['energy'][0], 0)

    def test_sustained_output_and_failure_controls(self):
        self.assertEqual(dos_output.assess(records(),2,7,'both')['status'],'pass')
        for source in ('pcm','opl','sink'):
            for channel in (0,1):
                def mute(p,s,v):
                    if p==source: v[1+channel]=v[3+channel]=0
                with self.subTest(source=source,channel=channel):
                    self.assertEqual(dos_output.assess(records(mute),2,7,'both')['status'],'fail')
        for index in (6,7,8):
            def fault(p,s,v): v[index]=s*48000
            self.assertEqual(dos_output.assess(records(fault),2,7,'both')['status'],'fail')
        self.assertEqual(dos_output.assess(records(),1,7,'both')['status'],'fail')
        self.assertEqual(dos_output.assess(records(),2,8,'both')['status'],'fail')
        self.assertEqual(dos_output.assess(records()[:6],2,7,'both')['status'],'fail')
        self.assertEqual(dos_output.assess(records()+records(),2,7,'both')['status'],'fail')
        def freeze(p,s,v):
            if s>=20: v[:5]=[960000,9600000000,9600000000,960000,960000]
        self.assertEqual(dos_output.assess(records(freeze),2,7,'both')['status'],'fail')
        timed=[{'text':text,'t':i//3} for i,text in enumerate(records())]
        self.assertEqual(dos_output.assess(timed,2,7,'both',end_time=30)['status'],'pass')
        self.assertEqual(dos_output.assess(timed[:72],2,7,'both',end_time=30)['status'],'fail')
        self.assertEqual(dos_output.assess([r for r in records() if 'path=opl ' not in r],2,7,'both')['status'],'fail')

    def test_waveform_energy_channels_and_duration(self):
        tone=struct.pack('<hhhh',100,-100,-100,100)*(48000*20//2)
        self.assertEqual(dos_output.waveform(tone)['status'],'pass')
        self.assertEqual(dos_output.waveform(bytes(len(tone)))['status'],'fail')
        self.assertEqual(dos_output.waveform(struct.pack('<hh',100,0)*(48000*20))['status'],'fail')
        self.assertEqual(dos_output.waveform(tone[:48000*4])['status'],'fail')
        self.assertEqual(dos_output.waveform(b'x')['status'],'fail')
        self.assertEqual(dos_output.waveform(tone,rate=0)['status'],'fail')

    def test_slow_sink_extends_play_until_duration_and_fresh_final_snapshot(self):
        title=dos_games.load()[0][0]
        case=dos_games.acceptance_case(title)
        play=next(s for s in case['steps'] if s.get('name')=='play')
        self.assertEqual(play['timeout'],dos_output.PLAY_TIMEOUT)
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            cap=dos_output.Capture(Path(tmp)/'audio.fifo')
            writer=os.open(cap.path,os.O_WRONLY)
            session=acceptance.Session(case,'12345678',tmp)
            session.steps=[dict(play,actions=[{'sleep':30}])]
            session.state=[{'name':'play','check':'gameplay','status':'pending','required':True}]
            session.vars.update(game_vm='2',game_gen='7')
            session.audio_capture=cap; session.output_clock_origin=100
            qmp=SimpleNamespace(events=[])
            def write_frames(n):
                target=min(cap.LIMIT,len(cap.data)+n*4)
                os.write(writer,struct.pack('<hh',100,-100)*n)
                deadline=time.monotonic()+3
                while len(cap.data)<target and time.monotonic()<deadline: time.sleep(.005)
                self.assertEqual(len(cap.data),target)
            def feed(first,last):
                for i,text in enumerate(records()[first*3:(last+1)*3],start=first*3):
                    session.parser.clock=lambda: (i//3)*2
                    session.parser.feed((text+'\n').encode())
            try:
                os.write(writer,header())
                # A screen-only predecessor may have left the serial cursor
                # at menu audio. Those samples must not qualify gameplay.
                session.parser.clock=lambda:-100
                for text in records(): session.parser.feed((text+'\n').encode())
                session.tick(100,qmp)
                self.assertEqual(session.state[0]['first_line'],len(records()))
                write_frames(735232); feed(0,15)
                session.tick(134,qmp) # img17: wall-time actions done, only 15.3s captured
                self.assertFalse(session.done); self.assertTrue(cap.active)
                self.assertIsNone(session.audio_waveform)
                write_frames(48000*20-735232)
                session.tick(135,qmp) # enough sink samples, publication still short
                self.assertFalse(session.done)
                feed(16,20)
                session.tick(144,qmp) # 20s of publication, but stale final record
                self.assertFalse(session.done)
                feed(21,21)
                session.tick(145,qmp) # final snapshot is within the required 3s
                self.assertTrue(session.done); self.assertIsNone(session.failed)
                self.assertEqual(session.audio_waveform['status'],'pass')
                self.assertEqual(session.audio_waveform['frames'],48000*20)
                self.assertFalse(cap.active); self.assertEqual(session.state[0]['finished'],45)
            finally:
                os.close(writer); cap.close()

    def test_duke_icount_capture_survives_old_host_deadline(self):
        title,_=dos_games.title_for('duke3d')
        case=dos_games.acceptance_case(title)
        play=next(s for s in case['steps'] if s.get('name')=='play')
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            cap=dos_output.Capture(Path(tmp)/'audio.fifo')
            writer=os.open(cap.path,os.O_WRONLY)
            session=acceptance.Session(case,'12345678',tmp)
            session.steps=[dict(play,actions=[{'sleep':30}])]
            session.state=[{'name':'play','check':'gameplay','status':'pending','required':True}]
            session.vars.update(game_vm='2',game_gen='7')
            session.audio_capture=cap; session.output_clock_origin=100
            qmp=SimpleNamespace(events=[],command=lambda *args:None)
            def write_frames(n):
                target=len(cap.data)+n*4
                os.write(writer,struct.pack('<hh',100,-100)*n)
                deadline=time.monotonic()+3
                while len(cap.data)<target and time.monotonic()<deadline: time.sleep(.005)
                self.assertEqual(len(cap.data),target)
            def feed(first,last,stamp):
                session.parser.clock=lambda:stamp
                for text in records()[first*3:(last+1)*3]:
                    session.parser.feed((text+'\n').encode())
            try:
                os.write(writer,header())
                session.tick(100,qmp)
                # img24 2b21376a: at the 180-host-second cutoff the sink
                # contains 18.112 seconds; publication spans only 17.003.
                # Model those durations without replaying a VM or sleeping.
                write_frames(869376); feed(0,17,179)
                session.tick(280,qmp)
                self.assertIsNone(session.failed)
                self.assertFalse(session.done); self.assertTrue(cap.active)
                self.assertIsNone(session.audio_waveform)
                # Sink completion alone cannot certify the shorter paths.
                write_frames(48000*20-869376); feed(18,18,199)
                session.tick(300,qmp)
                self.assertTrue(cap.ready()); self.assertFalse(session.done)
                # Sufficient publications still need a fresh final snapshot.
                feed(19,20,208)
                session.tick(314,qmp)
                self.assertFalse(session.done); self.assertTrue(cap.active)
                feed(21,21,215)
                session.tick(316,qmp)
                self.assertTrue(session.done); self.assertIsNone(session.failed)
                self.assertFalse(cap.active)
                self.assertEqual(session.audio_waveform['status'],'pass')
                self.assertEqual(session.audio_waveform['frames'],48000*20)
                self.assertEqual(session.state[0]['finished'],216)
            finally:
                os.close(writer); cap.close()

    def test_stalled_capture_or_publication_times_out_without_quitting(self):
        title=dos_games.load()[0][0]
        case=dos_games.acceptance_case(title)
        play=next(s for s in case['steps'] if s.get('name')=='play')
        for sink_ready,dwell in ((False,30),(True,30),
                                 (False,play['timeout']+1),(True,play['timeout']+1)):
            with self.subTest(sink_ready=sink_ready,dwell=dwell),tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
                cap=SimpleNamespace(arm=lambda:None,ready=lambda:sink_ready,
                                    finish=lambda **kw:{'status':'fail','frames':735232})
                session=acceptance.Session(case,'12345678',tmp)
                session.steps=[dict(play,actions=[{'sleep':dwell}])]
                session.state=[{'name':'play','check':'gameplay','status':'pending','required':True}]
                session.audio_capture=cap; session.output_clock_origin=100
                qmp=SimpleNamespace(events=[],command=lambda *args:None)
                session.tick(100,qmp); session.tick(100+play['timeout'],qmp)
                # The deadline first requests a task dump. This fake emits
                # none, so collect through its separate bounded host wait.
                self.assertIsNone(session.failed)
                dump=session.state[0]['timeout_dumps'][0]
                self.assertEqual(dump['status'],'waiting')
                deadline=100+play['timeout']+acceptance.DUMP_HOST_SECONDS
                session.tick(deadline-.001,qmp)
                self.assertIsNone(session.failed)
                session.tick(deadline,qmp)
                self.assertEqual(dump['status'],'timeout')
                self.assertIn('20 seconds',session.failed)
                self.assertIn('sink capture %s; sink: no snapshot' % ('complete' if sink_ready else 'short'),session.failed)
                self.assertEqual(session.state[0]['status'],'fail')
                self.assertEqual(session.audio_waveform['frames'],735232)

    def test_minute_snapshot_cadence_times_out_naming_the_gap(self):
        """fx-accdos: acc-t23 doom/quake/rott on image 6c026c17. The guest put
        [dos-output] on the serial wire once a minute (fx-t23logs D2 outside a
        selected run; acc-t23 boots as a normal PC). The play window saw two
        snapshots about 140 host seconds apart and timed out behind a generic
        reason; it now names the cadence. A snapshot a second passes (above)."""
        title=dos_games.load()[0][0]
        case=dos_games.acceptance_case(title)
        play=next(s for s in case['steps'] if s.get('name')=='play')
        def snapshot(second):
            n=second*48000
            return ['[dos-output] vm=2 gen=7 path=%s frames=%d energy=%d,%d nonzero=%d,%d rate=48000 starved=0 fifo=0 halts=0'
                    % (path,n,n*10000,n*10000,n,n) for path in ('pcm','opl','sink')]
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            cap=SimpleNamespace(arm=lambda:None,ready=lambda:True,
                                finish=lambda **kw:{'status':'pass','frames':48000*20})
            session=acceptance.Session(case,'12345678',tmp)
            session.steps=[dict(play,actions=[{'sleep':30}])]
            session.state=[{'name':'play','check':'gameplay','status':'pending','required':True}]
            session.vars.update(game_vm='2',game_gen='7')
            session.audio_capture=cap; session.output_clock_origin=100
            qmp=SimpleNamespace(events=[],command=lambda *args:None)
            session.tick(100,qmp)
            for second,stamp in ((60,50),(120,190)):
                session.parser.clock=lambda stamp=stamp: stamp
                for text in snapshot(second): session.parser.feed((text+'\n').encode())
                session.tick(100+stamp,qmp)
                self.assertFalse(session.done); self.assertIsNone(session.failed)
            session.tick(100+play['timeout'],qmp)
            self.assertIsNone(session.failed)
            dump=session.state[0]['timeout_dumps'][0]
            self.assertEqual(dump['status'],'waiting')
            session.tick(100+play['timeout']+acceptance.DUMP_HOST_SECONDS,qmp)
            self.assertEqual(dump['status'],'timeout')
            self.assertEqual(session.state[0]['status'],'fail')
            for path in ('sink','pcm','opl'):
                self.assertIn('%s: 2 snapshots, widest gap 140.0 s, last 110.0 s old' % path,session.failed)
            self.assertIn('sink capture complete',session.failed)
            notes=dos_output.window_notes([{'text':t,'t':float(i//3)} for i,t in enumerate(records())],2,7,'both',end_time=30)
            self.assertEqual(notes,['sink: 31 snapshots, widest gap 1.0 s, last 0.0 s old',
                                    'pcm: 31 snapshots, widest gap 1.0 s, last 0.0 s old',
                                    'opl: 31 snapshots, widest gap 1.0 s, last 0.0 s old'])

    def test_fifo_header_fragmentation_bound_and_teardown(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            path=Path(tmp)/'audio.fifo'; cap=dos_output.Capture(path)
            writer=os.open(path,os.O_WRONLY)
            try:
                os.write(writer,header()[:17]); os.write(writer,header()[17:])
                deadline=time.monotonic()+2
                while len(cap.header)<44 and time.monotonic()<deadline: time.sleep(.005)
                cap.arm()
                os.write(writer,struct.pack('<hh',100,-100)*100)
                deadline=time.monotonic()+2
                while len(cap.data)<400 and time.monotonic()<deadline: time.sleep(.005)
                self.assertEqual(cap.finish()['frames'],100)
                self.assertEqual(len(cap.data),0)
                cap.LIMIT=4; cap.arm(); os.write(writer,b'12345678')
                deadline=time.monotonic()+2
                while cap.discarded_frames<1 and time.monotonic()<deadline: time.sleep(.005)
                self.assertIsNone(cap.error)
                self.assertEqual(cap.discarded_frames,1)
                self.assertEqual(cap.finish()['status'],'fail')
                self.assertLessEqual(len(cap.data),4)
            finally:
                os.close(writer); cap.close()
            self.assertFalse(cap.thread.is_alive()); self.assertFalse(path.exists())

    def test_gameplay_finish_requires_delivery_and_capture(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            title=dos_games.load()[0][0]
            session=acceptance.Session(dos_games.acceptance_case(title),'12345678',tmp)
            for row in session.state: row.update(status='pass',first_line=0,last_line=0)
            result={'outcome':'pass'}; session.finish(result)
            self.assertEqual(result['outcome'],'fail')
            self.assertEqual(result['acceptance']['checks']['delivered-audio']['status'],'fail')
            self.assertIn('no gameplay sink capture',result['acceptance']['dos_output']['waveform']['failures'])

    def test_long_play_keeps_a_bounded_qualifying_window(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            cap=dos_output.Capture(Path(tmp)/'audio.fifo')
            cap.LIMIT=48000*4*20
            writer=os.open(cap.path,os.O_WRONLY)
            try:
                os.write(writer,header());cap.arm()
                tone=struct.pack('<hhhh',100,-100,-100,100)*(48000*20//2)
                os.write(writer,tone+bytes(48000*4))
                deadline=time.monotonic()+3
                while cap.discarded_frames<48000 and time.monotonic()<deadline:time.sleep(.005)
                self.assertEqual(len(cap.data),cap.LIMIT)
                result=cap.finish(continuous=True)
                self.assertEqual(result['status'],'pass')
                self.assertEqual(result['discarded_frames'],48000)
                cap.arm();self.assertEqual(cap.discarded_frames,0)
            finally:
                os.close(writer);cap.close()

    def test_gameplay_positive_delivery_and_qemu_fifo_arguments(self):
        title=dos_games.load()[0][0]
        profile=runner.load(ROOT/'tests/profiles/qemu-t23.json')
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            case=dos_games.acceptance_case(title)
            args,request=runner.qemu_args('/qemu',profile,case,'12345678',Path(tmp)/'run.qcow2',Path(tmp)/'bios')
            self.assertIsNone(request)
            self.assertEqual(args[args.index('-icount')+1],'shift=1,sleep=on')
            self.assertIn('wav,id=doscap,path=audio.fifo,out.frequency=48000,out.channels=2,out.format=s16',args)
            self.assertEqual(args.count('AC97,audiodev=doscap'),1)
            self.assertFalse(any('path=audio.wav' in a for a in args))
            session=acceptance.Session(case,'12345678',tmp)
            for i,text in enumerate(records()):
                session.parser.clock=lambda:i//3
                session.parser.feed((text+'\n').encode())
            session.parser.feed(b'[dpmi] exit vm=2 client=1 mode=pm int=21 ax=4c00 code=00 exceptions=0 depth=0 age_ms=0\n')
            session.vars.update(game_vm='2',game_gen='7')
            session.launched=103; session.output_clock_origin=100
            for row in session.state: row.update(status='pass',first_line=0,last_line=len(session.parser.lines),finished=session.parser.lines[-1]['t']-3)
            tone=struct.pack('<hhhh',100,-100,-100,100)*(48000*20//2)
            session.audio_waveform=dos_output.waveform(tone,continuous=True)
            result={'outcome':'pass'};session.finish(result)
            self.assertEqual(result['outcome'],'pass')
            self.assertEqual(result['acceptance']['dos_output']['status'],'pass')
            self.assertEqual(result['acceptance']['dos_dpmi']['status'],'pass')
            # A host exit predating this launch interval cannot certify it.
            next(s for s in session.state if s['name']=='vm')['first_line']=len(session.parser.lines)
            rejected={'outcome':'pass'};session.finish(rejected)
            self.assertEqual(rejected['outcome'],'fail')
            self.assertEqual(rejected['acceptance']['dos_dpmi']['status'],'fail')
            sparse=tone[:48000*4*2]+bytes(48000*4*18)
            self.assertEqual(dos_output.waveform(sparse,continuous=True)['status'],'fail')


class MatrixTests(unittest.TestCase):
    def test_host_identity_preserves_application_return_code(self):
        # DPMI 0.9 section 6: AH=4Ch terminates; AL belongs to the client.
        terminal = ('[dpmi] exit vm=1 client=1 mode=pm int=21 ax=4c28 code=28 '
                    'exceptions=4 suppressed=0 last=00 error=00000000 cs=01ef '
                    'eip=00216b16 ss=01f7 esp=002efbe0 depth=0 age_ms=129503')
        evidence = matrix.client_evidence([{'i':3492, 'text':terminal}], 1, 8194)
        self.assertEqual(evidence['status'], 'pass')
        self.assertEqual(evidence['exit_lines'], [3493])
        self.assertEqual(evidence['exit_codes'], [0x28])
        for code in (0, 1, 0x28, 0xff):
            for mode in ('pm', 'v86'):
                normal = terminal.replace('mode=pm', 'mode=' + mode).replace('ax=4c28 code=28', f'ax=4c{code:02x} code={code:02x}')
                found = matrix.client_evidence([{'i':0, 'text':normal}], 1, 8194)
                self.assertEqual((found['status'], found['exit_codes']), ('pass', [code]))
        for normal in (terminal.replace('ax=4c28 code=28', 'ax=0000 code=00'),
                       terminal.replace('int=21 ax=4c28 code=28', 'int=20 ax=1234 code=00')):
            self.assertEqual(matrix.client_evidence([{'i':0, 'text':normal}], 1, 8194)['status'], 'pass')
        for invalid in (terminal.replace('ax=4c28', 'ax=4c00'),
                        terminal.replace('ax=4c28', 'ax=3128'),
                        terminal.replace('client=1', 'client=0'),
                        terminal.replace('vm=1', 'vm=2')):
            self.assertEqual(matrix.client_evidence([{'i':0, 'text':invalid}], 1, 8194)['status'], 'fail')

    def row(self):
        m=matrix.load()
        certs=[{k:r[k] for k in ('id','sha256','fixture_sha256','behaviors','vesa_modes','path')} for r in m['extenders']]
        return {'case':'synthetic-complete-matrix','outcome':'pass','evidence':{'image':{'sha256':'a'*64},'extender_coverage':certs}}

    def test_exact_binaries_and_candidate_census(self):
        m=matrix.load()
        for r in m['extenders']: self.assertEqual(matrix.digest(matrix.binary(r)),r['sha256'])
        row=self.row()
        self.assertEqual(matrix.coverage([row]),[])
        self.assertEqual(acceptance.verdict([row],require_dos=True)[0],'ACCEPTED')
        for changed in ('omit','duplicate','wrong-pin','client-only','missing-behavior','missing-mode','old-image','not-run'):
            rows=[copy.deepcopy(row)]
            certs=rows[0]['evidence']['extender_coverage']
            if changed=='omit': certs.pop()
            if changed=='duplicate': certs.append(certs[-1])
            if changed=='wrong-pin': certs[1]['sha256']='0'*64
            if changed=='client-only': certs[-1]['path']='ciuki-dpmi-client'
            if changed=='missing-behavior': certs[0]['behaviors'].pop()
            if changed=='missing-mode': certs[1]['vesa_modes']=[]
            if changed=='old-image': rows.append({'case':'game','outcome':'pass','evidence':{'image':{'sha256':'b'*64}}})
            if changed=='not-run': rows[0].update(outcome='not_run',reason='pending runtime evidence')
            with self.subTest(changed=changed):
                self.assertNotEqual(acceptance.verdict(rows,require_dos=True)[0],'ACCEPTED')
        self.assertEqual(matrix.coverage([]),['extender:'+r['id'] for r in m['extenders']])

    def test_manifest_negative_controls(self):
        with tempfile.TemporaryDirectory(dir=SCRATCH) as tmp:
            path=Path(tmp)/matrix.MANIFEST; path.parent.mkdir(parents=True)
            for kind in ('missing','duplicate','behavior','mode','native','digest','version','provider'):
                m=copy.deepcopy(matrix.load())
                if kind=='missing': m['extenders'].pop()
                if kind=='duplicate': m['extenders'][-1]=m['extenders'][0]
                if kind=='behavior': m['extenders'][0]['behaviors']=[]
                if kind=='mode': m['extenders'][1]['vesa_modes']=[]
                if kind=='native': m['native']['quake']='native'
                if kind=='digest': m['extenders'][1]['sha256']='x'*64
                if kind=='version': m['extenders'][1]['version']='unknown'
                if kind=='provider': m['extenders'][-1]['path']='cwsdpmi-provider'
                path.write_text(json.dumps(m))
                with self.subTest(kind=kind),self.assertRaises(ValueError): matrix.load(Path(tmp))

    def test_recipe_and_runtime_pin_certificates(self):
        case=matrix.cases()[0]; acceptance.validate_case(case)
        bad=copy.deepcopy(case);bad['steps'].pop()
        with self.assertRaises(resources.Refusal): acceptance.validate_case(bad)
        m=matrix.load(); files=[]
        for r in m['extenders'][:2]:
            files.append({'path':'/SYSTEM/MEDIA/DPROOF/'+r['fixture'],'sha256':r['fixture_sha256']})
            if r['id']=='dos4gw-197':files.append({'path':'/SYSTEM/MEDIA/DPROOF/DOS4GW.EXE','sha256':r['sha256']})
        result={'outcome':'pass','cleanup':{'clean':True},'acceptance':{'checks':{'extenders':{'status':'pass'}}},
                'dos_extender_fixture':{'matrix_sha256':matrix.digest((ROOT/matrix.MANIFEST).read_bytes()),'files':files}}
        self.assertEqual(len(matrix.qualify(result)),2)
        result['cleanup']['clean']=False;self.assertEqual(matrix.qualify(result),[])
        result['cleanup']['clean']=True;files[0]['sha256']='b'*64
        self.assertEqual(len(matrix.qualify(result)),1)

    def test_original_editions_existing_host_certificates(self):
        for ident,expected in (('doom','dos4gw-pro-195'),('quake','cwsdpmi-existing-host')):
            title,pin=dos_games.title_for(ident)
            evidence=title['coverage_targets']['extender_evidence']
            files=[{'path':'/SYSTEM/MEDIA/'+title['target']+'/'+f['path'],'sha256':f['sha256']} for f in evidence['files']]
            # The existing exit record is from a client owned by CiukiOS.
            lines=[{'i':12,'text':'[dpmi] exit vm=2 client=1 mode=pm int=21 ax=4c00 code=00 exceptions=0 suppressed=0 last=ff error=00000000 cs=0000 eip=00000000 ss=0000 esp=00000000 depth=0 age_ms=0'}]
            result={'outcome':'pass','cleanup':{'clean':True},'dos_game_tree':{'title':ident},
                    'acceptance':{'checks':{'dpmi-host':{'status':'pass'}},'variables':{'game_vm':'2','game_gen':'7'},'dos_dpmi':matrix.client_evidence(lines,2,7)},
                    'dos_game_fixture':{'title':ident,'role':'single','archive_sha256':pin['sha256'],
                                        'matrix_sha256':matrix.digest((ROOT/matrix.MANIFEST).read_bytes()),'files':files}}
            case={'id':'acc-dos-'+ident,'dos_game':{'title':ident,'role':'single'}}
            self.assertEqual([r['id'] for r in matrix.qualify_game(result,case)],[expected])
            for changed in ('stub','hash','client','host-check','generation','vm','archive','matrix','tree','cleanup','outcome','role'):
                bad=copy.deepcopy(result);recipe=copy.deepcopy(case)
                if changed=='stub': bad['dos_game_fixture']['files'].pop()
                if changed=='hash': bad['dos_game_fixture']['files'][0]['sha256']='0'*64
                if changed=='client': bad['acceptance']['dos_dpmi']=matrix.client_evidence([],2,7)
                if changed=='host-check':bad['acceptance']['checks']['dpmi-host']['status']='fail'
                if changed=='generation':bad['acceptance']['variables']['game_gen']='8'
                if changed=='vm':bad['acceptance']['variables']['game_vm']='3'
                if changed=='archive':bad['dos_game_fixture']['archive_sha256']='0'*64
                if changed=='matrix':bad['dos_game_fixture']['matrix_sha256']='0'*64
                if changed=='tree':bad['dos_game_tree']['error']='C: mismatch'
                if changed=='cleanup':bad['cleanup']['clean']=False
                if changed=='outcome':bad['outcome']='not_run'
                if changed=='role':recipe['dos_game']['role']='host'
                with self.subTest(title=ident,changed=changed):self.assertEqual(matrix.qualify_game(bad,recipe),[])
            for text in ('[dpmi] exit vm=2 client=0 mode=pm int=21 ax=4c00 code=00 depth=0 age_ms=0',
                         lines[0]['text'].replace('vm=2','vm=3'),lines[0]['text'].replace('code=00','code=01')):
                self.assertEqual(matrix.client_evidence([{'i':1,'text':text}],2,7)['status'],'fail')

    def test_catalog_extender_bytes_and_identity_negative_controls(self):
        titles,pins=dos_games.load()
        for title in titles:
            files={f['path']:ROOT/title['installed']['directory']/f['path'] for f in title['coverage_targets']['extender_evidence']['files']}
            pin=next(p for p in pins['titles'] if p['id']==title['id'])
            dos_games.verify_extender(title,pin,files)
            bad=copy.deepcopy(title)
            bad['coverage_targets']['extender_evidence']['files'][0]['sha256']='0'*64
            with self.subTest(title=title['id']),self.assertRaises(ValueError):dos_games.verify_extender(bad,pin,files)
            if title['coverage_targets']['extender']=='dos4gw':
                bad=copy.deepcopy(title)
                bad['coverage_targets']['extender_version']='DOS/4GW Professional '+('1.97' if title['id']=='doom' else '1.95')
                with self.subTest(wrong_version=title['id']),self.assertRaises(ValueError):dos_games.verify_extender(bad,pin,files)
        title=next(t for t in titles if t['id']=='quake');pin=next(p for p in pins['titles'] if p['id']=='quake')
        files={f['path']:(ROOT/title['installed']['directory']/f['path']).read_bytes() for f in title['coverage_targets']['extender_evidence']['files']}
        for changed in ('version','archive','offset','missing-stub'):
            bad=copy.deepcopy(title);data=copy.deepcopy(files)
            if changed=='version':bad['coverage_targets']['extender_version']='unknown'
            if changed=='archive':bad['coverage_targets']['extender_evidence']['archive_sha256']='0'*64
            if changed=='offset':bad['coverage_targets']['extender_evidence']['files'][0]['identifiers'][0]['offset']+=1
            if changed=='missing-stub':data.pop('CWSDPMI.EXE')
            with self.subTest(changed=changed),self.assertRaises(ValueError):
                dos_games.validate_extender(bad);dos_games.verify_extender(bad,pin,data)


if __name__=='__main__': unittest.main()
