"""Named extender coverage: pins are facts, runtime rows are measured evidence."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys; _here = str(Path(__file__).resolve().parent); sys.path.extend([] if _here in sys.path else [_here]); import runner_lifetime as lifetime  # noqa: E401,E702  fx-hostfix: host tests also load this by path or as scripts.test (cf. ntfs_fixtures.py); appended, so no sibling shadows a caller's module

ROOT = Path(__file__).resolve().parents[2]
MANIFEST = 'tests/dos-titles/extenders.json'
BEHAVIORS = ['exception', 'lock-page-boundary', 'callback', 'vesa-101', 'ifs']
GAME_BEHAVIORS = ['existing-host', 'protected-mode', 'ifs', 'gameplay']


def digest(data):
    return hashlib.sha256(data).hexdigest()


def load(root=ROOT):
    data = json.loads((Path(root)/MANIFEST).read_text())
    if set(data) != {'schema_version', 'extenders', 'native'} or data['schema_version'] != 1:
        raise ValueError('extender matrix schema')
    if {r['id'] for r in data['extenders']} != {'dos4gw-pro-195', 'dos4gw-197', 'pmodew-133', 'cwsdpmi-existing-host'} or len(data['extenders']) != 4:
        raise ValueError('DOS/4GW, PMODE/W and CWSDPMI exact version census')
    versions={'dos4gw-pro-195':'DOS/4GW Professional 1.95','dos4gw-197':'DOS/4GW 1.97',
              'pmodew-133':'PMODE/W 1.33','cwsdpmi-existing-host':'CWSDPMI V0.90+ (r1)'}
    for row in data['extenders']:
        game = row['id'] in ('dos4gw-pro-195', 'cwsdpmi-existing-host')
        if (set(row) != {'id','version','binary','sha256','size','fixture','behaviors','vesa_modes','path','source','fixture_sha256'}
            or row['version'] != versions[row['id']]
            or row['behaviors'] != (GAME_BEHAVIORS if game else BEHAVIORS) or row['vesa_modes'] != ([] if game else [257])
            or row['path'] != ('cwsdpmi-existing-host' if row['id']=='cwsdpmi-existing-host' else 'ciuki-dpmi-client')
            or len(row['fixture_sha256']) != 64 or any(c not in '0123456789abcdef' for c in row['fixture_sha256'])
            or len(row['sha256']) != 64 or any(c not in '0123456789abcdef' for c in row['sha256'])
            or type(row['size']) is not int or row['size'] <= 0):
            raise ValueError('extender matrix fields/pins/behaviors')
    if set(data['native']) != {'quake','jazz'} or any(not isinstance(v,str) or len(v)<30 for v in data['native'].values()):
        raise ValueError('native extender identity must be explicit')
    return data


def binary(row, root=ROOT):
    data = (Path(root)/row['binary']).read_bytes() if not row['binary'].startswith('/') else Path(row['binary']).read_bytes()
    if len(data) != row['size'] or digest(data) != row['sha256']:
        raise ValueError(row['id'] + ': extender bytes differ from acceptance pin')
    return data


def build(work, root=ROOT):
    """Only independent probe clients; no media downloads or canonical builds."""
    work=Path(work).resolve(); work.mkdir(parents=True,exist_ok=True)
    matrix=load(root); files={}
    for row in matrix['extenders']:
        if row['id']=='dos4gw-pro-195': continue  # the original Doom edition, never relinked
        runtime=binary(row,root)
        if row['id']=='cwsdpmi-existing-host':
            files['CWSDPMI.EXE']=runtime; continue
        name=row['fixture']; folder=work/row['id']; folder.mkdir(exist_ok=True)
        system='dos4g' if row['id']=='dos4gw-197' else 'pmodew'
        if system=='pmodew': (folder/'pmodew.exe').write_bytes(runtime)
        env={**os.environ,'WATCOM':'/opt/watcom','INCLUDE':'/opt/watcom/h',
             'PATH':'/opt/watcom/binl64:/opt/watcom/binl:/usr/bin:/bin'}
        lifetime.run(['/opt/watcom/binl64/wcl386','-zq','-bt=dos','-l='+system,
                        '-dPROOF_NAME="'+name.split('.')[0]+'"','-fo=probe.o','-fe='+name,
                        str(Path(root)/'src/probes/vm/dpmi_dosproof.c')],cwd=folder,env=env,check=True)
        files[name]=(folder/name).read_bytes()
        if digest(files[name]) != row['fixture_sha256']:
            raise ValueError(name+': fixture differs from pinned acceptance executable')
        if system=='dos4g': files['DOS4GW.EXE']=runtime
        else:
            # The linker copies the MZ stub, adjusting length/LE pointer. Its
            # load-module bytes must still be the exact pinned PMODE/W runtime.
            bound=files[name]; start=int.from_bytes(runtime[8:10],'little')*16
            bound_start=int.from_bytes(bound[8:10],'little')*16
            if bound[bound_start:bound_start+len(runtime)-start] != runtime[start:]:
                raise ValueError('bound PMODE/W differs from pinned load module')
    return files


def cases():
    return [{'id':'acc-dos-extenders','kind':'acceptance','probe':'acceptance','profile':'qemu-t23','item':3,
             'title':'DOS/4GW 1.97 and PMODE/W 1.33 protected-mode/VESA fixtures',
             'forbid':[r'^\[dosproof\] vm=\d+ gen=\d+ fixture=(?:GWPROOF|PMWPROOF) result=fail$'],
             'timeout':600,'expected':{'evidence_kind':'acceptance'},'dos_extenders':True,
             'steps':[{'template':'boot','prefix':'b1','check':'boot','settle':15},
                      {'name':'launch','check':'extenders','actions':[{'keys':['ctrl+esc','p','g','ret','t','ret'],'pause':1}]},
                      {'name':'vm','check':'extenders','timeout':180,'wait':r'^\[launch-stage\] name=dosbox pid=\d+ stage=vm-create window=DOS Extender Proof$'},
                      {'name':'gw-vesa','check':'extenders','timeout':180,'settle':2,'screen':{'desktop':False},
                       'wait':r'^\[dosvm\] fullscreen(?:=1|(?P<gw_mode>_mode)) vm=(?P<proof_vm>\d+) generation=(?P<proof_gen>\d+) mode=257(?(gw_mode) result=0)$'},
                      {'name':'gwproof','check':'extenders','timeout':180,
                       'wait':r'^\[dosproof\] vm=<<proof_vm>> gen=<<proof_gen>> fixture=GWPROOF result=pass$'},
                      {'name':'pmw-vesa','check':'extenders','timeout':180,'settle':2,'screen':{'desktop':False},
                       'wait':r'^\[dosvm\] fullscreen(?:=1|(?P<pmw_mode>_mode)) vm=<<proof_vm>> generation=<<proof_gen>> mode=257(?(pmw_mode) result=0)$'},
                      {'name':'pmwproof','check':'extenders','timeout':180,
                       'wait':r'^\[dosproof\] vm=<<proof_vm>> gen=<<proof_gen>> fixture=PMWPROOF result=pass$'},
                      {'name':'returned','check':'extenders','timeout':120,'wait':r'^\[console\] dosbox: program returned vm=<<proof_vm>> generation=<<proof_gen>> early=0$'},
                      {'name':'cleanup','check':'extenders','timeout':120,'wait':r'^\[dosvm\] lifecycle stage=cleanup vm=<<proof_vm>> generation=<<proof_gen>> result=0 data_loss=0 retained=0$'},
                      {'name':'desktop','check':'extenders','settle':3,'dismiss_low_resources':'cleanup',
                       'screen':{'geometry':[1024,768],'desktop':True}}]}]


def stage(host,image,overlay,directory,root=ROOT):
    import dos_games
    folder=Path(directory)/'extenders'
    files=build(folder,root)
    batch=b'@ECHO OFF\r\nC:\r\nIF NOT EXIST C:\\DPROOF\\NUL MD C:\\DPROOF\r\n'
    for name in files: batch+=('COPY /B D:\\SYSTEM\\MEDIA\\DPROOF\\'+name+' C:\\DPROOF\\'+name+' > NUL\r\n').encode()
    batch+=b'CD \\DPROOF\r\nGWPROOF.EXE --hold\r\nPMWPROOF.EXE --hold\r\n'
    title={'name':'DOS Extender Proof','target':'DPROOF'}
    staged={'/SYSTEM/MEDIA/DPROOF/'+name:data for name,data in files.items()}
    staged['/SYSTEM/MEDIA/DPROOF/G20RUN.BAT']=batch
    staged['/Windows/Start Menu/Programs/Games/Trial.lnk']=dos_games.shortcut(title,'single')
    offset,size=dos_games.partition(image)
    with host.export_writable(overlay,directory,offset,size) as volume:
        records=dos_games.copy_files(volume,staged,directory)
    return {'matrix_sha256':digest((Path(root)/MANIFEST).read_bytes()),'files':records}


def qualify(result, root=ROOT):
    if result.get('outcome')!='pass': return []
    fixture=result.get('dos_extender_fixture') or {}
    matrix=load(root)
    if fixture.get('matrix_sha256')!=digest((Path(root)/MANIFEST).read_bytes()): return []
    files={Path(r['path']).name:r['sha256'] for r in fixture.get('files',[])}
    checks=(result.get('acceptance') or {}).get('checks',{})
    if checks.get('extenders',{}).get('status')!='pass' or not result.get('cleanup',{}).get('clean'): return []
    return [dict(id=r['id'],sha256=r['sha256'],fixture_sha256=r['fixture_sha256'],
                 behaviors=r['behaviors'],vesa_modes=r['vesa_modes'],path=r['path'])
            for r in matrix['extenders'] if r['id'] in ('dos4gw-197','pmodew-133') and files.get(r['fixture'])==r['fixture_sha256']
            and (r['id']!='dos4gw-197' or files.get('DOS4GW.EXE')==r['sha256'])]


def client_evidence(lines, vm, generation):
    """Existing VMM termination records prove the client's use of its host.

    The caller supplies only this VM generation's launch-to-return interval.
    Unlike a CWSDPMI banner or an isolated CWSDPMI.EXE return, a nonzero
    client at DOS termination was managed by the production VMM. DPMI 0.9
    section 6 leaves AL to the application; it is not a host identity flag.
    Gameplay, normal program return and cleanup are separate required gates.
    """
    import re
    pattern = re.compile(r'^\[dpmi\] exit vm='+str(vm)+r' client=[1-9]\d* mode=(?:pm|v86) int=(20|21) ax=([0-9a-f]{4}) code=([0-9a-f]{2}) .* depth=\d+ age_ms=\d+$')
    hits, codes = [], []
    for row in lines:
        match = pattern.fullmatch(row['text'])
        if not match:
            continue
        vector, ax, code = (int(value, 16) for value in match.groups())
        # Match the producer's termination semantics, not a forged/mismatched
        # code or an INT 21h function which never terminates a client.
        if ((vector == 0x20 and code == 0) or
            (vector == 0x21 and ((ax >> 8 == 0x4c and ax & 0xff == code) or
                                (ax >> 8 == 0 and code == 0)))):
            hits.append(row); codes.append(code)
    return {'status':'pass' if vm > 0 and generation > 0 and hits else 'fail',
            'vm':vm, 'generation':generation, 'host':'ciuki-vmm',
            'exit_lines':[r['i']+1 for r in hits], 'exit_codes':codes}


def qualify_game(result, case, root=ROOT):
    """Original editions on the Windows 98 existing-host path, with stub present."""
    import dos_games
    spec = case.get('dos_game', {})
    ident = spec.get('title')
    if spec.get('role') != 'single' or ident not in ('doom','quake') or result.get('outcome') != 'pass': return []
    if case.get('id') != 'acc-dos-'+ident or not result.get('cleanup',{}).get('clean'): return []
    acc = result.get('acceptance') or {}
    if acc.get('checks',{}).get('dpmi-host',{}).get('status') != 'pass': return []
    client = acc.get('dos_dpmi') or {}
    variables = acc.get('variables') or {}
    if (client.get('status') != 'pass' or client.get('host') != 'ciuki-vmm' or not client.get('exit_lines')
        or client.get('vm') != int(variables.get('game_vm',0))
        or client.get('generation') != int(variables.get('game_gen',0))): return []
    fixture = result.get('dos_game_fixture') or {}
    tree = result.get('dos_game_tree') or {}
    if tree.get('title') != ident or 'error' in tree or fixture.get('title') != ident or fixture.get('role') != 'single': return []
    if fixture.get('matrix_sha256') != digest((Path(root)/MANIFEST).read_bytes()): return []
    title, pin = dos_games.title_for(ident, root)
    if fixture.get('archive_sha256') != pin['sha256']: return []
    records = {r['path']:r['sha256'] for r in fixture.get('files',[])}
    evidence = title['coverage_targets']['extender_evidence']
    if (evidence['archive'], evidence['archive_sha256']) != (pin['archive'], pin['sha256']): return []
    folder = '/SYSTEM/MEDIA/'+title['target']+'/'
    if any(records.get(folder+f['path']) != f['sha256'] for f in evidence['files']): return []
    row = next(r for r in load(root)['extenders'] if r['id'] == ('dos4gw-pro-195' if ident=='doom' else 'cwsdpmi-existing-host'))
    if (records.get(folder+row['fixture']) != row['fixture_sha256']
        or (ident=='quake' and records.get(folder+'CWSDPMI.EXE') != row['sha256'])): return []
    return [{k:row[k] for k in ('id','sha256','fixture_sha256','behaviors','vesa_modes','path')}]


def coverage(rows,root=ROOT):
    """A subset, stale image, omitted existing-host client or pending case cannot close B3."""
    matrix=load(root); missing=[]
    images={(r.get('evidence') or {}).get('image',{}).get('sha256') for r in rows if r.get('outcome')=='pass'}
    for extender in matrix['extenders']:
        expected={k:extender[k] for k in ('id','sha256','fixture_sha256','behaviors','vesa_modes','path')}
        matches=[]
        for row in rows:
            ev=row.get('evidence') or {}
            if row.get('outcome')!='pass' or not ev.get('image',{}).get('sha256'): continue
            for certificate in ev.get('extender_coverage',[]):
                if certificate==expected: matches.append(row)
        if len(matches)!=1 or len(images)!=1 or None in images:
            missing.append('extender:'+extender['id'])
    return missing
