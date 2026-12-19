from pathlib import Path
import os
import subprocess
import tempfile
import re
import unittest
ROOT=Path(__file__).resolve().parents[4]
class DiagnosticTests(unittest.TestCase):
    def test_complete_protected_record_sinks(self):
        out=ROOT/'build/host/win32/diagnostics';out.mkdir(parents=True,exist_ok=True)
        program=out/'sinks'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections','-fsanitize=address,undefined',
            '-I'+str(ROOT/'src/kernel/include'),str(ROOT/'tests/host/win32/diagnostics/sinks_test.c'),
            str(ROOT/'src/kernel/lib/fmt.c'),'-o',str(program)],check=True)
        r=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
    def test_eight_text_crash_files_no_dump(self):
        out=ROOT/'build/host/win32/diagnostics';out.mkdir(parents=True,exist_ok=True)
        program=out/'crash-files'
        subprocess.run(['clang','-std=c17','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror',
            '-include',str(ROOT/'tests/host/desktop/replay_base.h'),
            '-fsanitize=address,undefined','-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/diagnostics/crash_file_test.c'),str(ROOT/'apps/desktop/win32_crash.c'),'-o',str(program)],check=True)
        with tempfile.TemporaryDirectory(dir=out) as temp, tempfile.TemporaryDirectory(dir=out) as native, \
                tempfile.TemporaryDirectory(dir=out) as win16:
            result=subprocess.run([program,temp,native,win16],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(result.returncode,0,result.stdout+result.stderr)
            # f5-19b: the Win16 crash record reaches the crash file with its selectors and group.
            self.assertIn('PASS win16 crash text',result.stdout)
            text=next(Path(win16).iterdir()).read_text()
            for line in ('Win16 fault','16-bit module: NOTEPAD, segment 1','General protection fault (selector 0782)',
                         'CS:IP 008F:1234  SS:SP 0097:FFFE  DS 009F  ES 0000','AX 5F03','Last call: USER.107','Group 3, generation 2'):
                self.assertIn(line,text)
            # review 1442: the captured SS:SP dwords, unreadable ones as ????????.
            self.assertEqual(text.split('Stack (SS:SP):')[1].split()[:8],
                             ['DEADBEEF','????????','0BADF00D']+['????????']*5)
            self.assertIn('PASS native crash text rotation',result.stdout)
            files=sorted(Path(native).iterdir());self.assertEqual(len(files),8)
            texts=[f.read_text() for f in files]
            self.assertEqual(sorted(int(t.splitlines()[0].split('=')[1]) for t in texts),list(range(3,11)))
            newest=max(texts,key=lambda t:int(t.splitlines()[0].split('=')[1]))
            self.assertIn('Executable: crasher',newest);self.assertIn('PID: 109 TID: 9',newest)
            self.assertIn('Page fault: write of unmapped address 00000010',newest)
            self.assertIn('Exception: 0E, error code 000006',newest);self.assertIn('EIP: 00401234',newest)
            self.assertIn('ESP: BFFFFFF0',newest);self.assertEqual(newest.split('Stack:')[1].split(),['DEADBEEF','01020304']+['????????']*6)
            for f in files:self.assertLessEqual(f.stat().st_size,2048)
            files=sorted(Path(temp).iterdir());self.assertEqual(len(files),8)
            sequences=[]
            for file in files:
                self.assertEqual(file.suffix,'.TXT');self.assertLessEqual(file.stat().st_size,16384)
                text=file.read_text();sequences.append(int(text.splitlines()[0].split('=')[1]))
                self.assertEqual(text.split('Stack:')[1].split(),['12345678']+['????????']*6+['87654321'])
            self.assertEqual(sorted(sequences),list(range(5,13)))
    @classmethod
    def kernel_program(cls):
        if hasattr(cls,'_kernel_program'): return cls._kernel_program
        out=ROOT/'build/host/win32/diagnostics';out.mkdir(parents=True,exist_ok=True)
        program=out/'diagnostics'
        sources=['tests/host/win32/diagnostics/kernel_test.c','src/kernel/fs/path.c','tests/host/proc/signal_legacy.c','tests/host/proc/desktop_legacy.c']
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-fsanitize=address,undefined','-fno-sanitize-recover=all','-I'+str(ROOT/'src/kernel/include'),
            *[str(ROOT/s) for s in sources],'-o',str(program)],check=True)
        cls._kernel_program=program
        return program

    def test_gtasysinfo_per_class_protect_records(self):
        """fx-gtasysinfo: information-class records survive a spent API budget."""
        r=subprocess.run([self.kernel_program(),'gtasysinfo'],capture_output=True,text=True,timeout=300,
                         env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(r.returncode,0,r.stdout[-4000:]+r.stderr[-4000:])
        self.assertIn('PASS fx-gtasysinfo per-class protect records',r.stdout)

    def test_resident_observation_defers_latency(self):
        r=subprocess.run([self.kernel_program(),'resident-latency'],capture_output=True,text=True,env=os.environ)
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)

    def test_procedure_lookup_resident_scalars(self):
        r=subprocess.run([self.kernel_program(),'gtantdll-procs'],capture_output=True,text=True,env=os.environ)
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)

    def test_loader_read_window(self):
        r=subprocess.run([self.kernel_program(),'gtantdll-reads'],capture_output=True,text=True,env=os.environ)
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)

    def test_heap_completion_nonblocking(self):
        r=subprocess.run([self.kernel_program(),'resident-heap'],capture_output=True,text=True,env=os.environ)
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)

    def test_lease_dump_fits_boot_log(self):
        """fx-gtamenu round 3 (review r2 N1): the production lease dump, replayed through the production boot log
        (core/output.c, core/bootlog.c) as one burst on an emptied queue, loses no slice, and the records logged right
        after it reach BOOT.LOG."""
        out=ROOT/'build/host/win32/diagnostics';out.mkdir(parents=True,exist_ok=True)
        program=out/'bootlog-lease'
        subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
            '-ffunction-sections','-fdata-sections','-Wl,--gc-sections',
            '-DFS_HOST','-D_POSIX_C_SOURCE=200809L','-pthread','-I'+str(ROOT/'src/kernel/include'),
            str(ROOT/'tests/host/win32/diagnostics/bootlog_lease_test.c'),str(ROOT/'src/kernel/lib/fmt.c'),
            '-o',str(program)],check=True)
        with tempfile.TemporaryDirectory(dir=out) as temp:
            dump=Path(temp)/'lease-dump.txt'
            r=subprocess.run([self.kernel_program(),'lease-bootlog',str(dump)],capture_output=True,text=True,timeout=300,
                             env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(r.returncode,0,r.stdout[-4000:]+r.stderr[-4000:])
            self.assertIn('fx-gtamenu round 3 lease dump file: lines=65 ',r.stdout)
            r=subprocess.run([program,str(dump)],capture_output=True,text=True,timeout=300,
                             env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
            self.assertEqual(r.returncode,0,r.stdout[-4000:]+r.stderr[-4000:])
            self.assertIn('PASS fixture: round 2',r.stdout)
            self.assertIn('PASS fx-gtamenu round 3 lease dump in BOOT.LOG: 65 lines',r.stdout)

    def test_exit_dump_bounded(self):
        """fx-gtamenu round 4 (lead decision 2026-12-19): PID 1 writes the exit dump through the waiting sink, so
        a window still open at exit, a ring a lease kept and a nonzero exit each write at most 512 lines."""
        r=subprocess.run([self.kernel_program(),'exit-bound'],capture_output=True,text=True,timeout=300,
                         env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(r.returncode,0,r.stdout[-4000:]+r.stderr[-4000:])
        for case in (0,1):
            self.assertIn(f'fx-gtamenu round 4 exit dump: case={case} lines=512 ',r.stdout)
        self.assertIn('fx-gtamenu round 4 exit dump: case=2 lines=49 ',r.stdout)
        self.assertIn('PASS fx-gtamenu round 4 exit dump bound',r.stdout)

    def test_kernel_faults_records_and_io(self):
        program=self.kernel_program()
        r=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn('PASS AV/divide',r.stdout)
        self.assertIn('PASS wine records',r.stdout)   # fx-oopcom
        self.assertIn('PASS wine-text records',r.stdout)   # fx-gtad3d
        self.assertIn('PASS fx-gtad3d trace hand-over',r.stdout)   # fx-gtad3d round 2
        self.assertIn('PASS d3d-query records',r.stdout)   # fx-gtad3d round 2
        self.assertIn('PASS fx-gtad3d round 3 hand-over dump',r.stdout)   # review r2 finding 2
        self.assertIn('PASS fx-gtad3d round 3 d3d-query reserve',r.stdout)   # review r2 finding 3
        self.assertIn('PASS fx-gtamenu lease hand-over',r.stdout)   # fx-gtamenu
        self.assertIn('PASS fx-gtamenu round 2 lease end',r.stdout)   # fx-gtamenu round 2 (review r1 H1, L2)
        self.assertIn('PASS fx-gtamenu round 3 lease dump',r.stdout)   # fx-gtamenu round 3 (review r2 N1)
        self.assertIn('PASS fx-gtamenu round 4 exit dump bound',r.stdout)   # fx-gtamenu round 4 (lead decision)
        self.assertIn('PASS R18 trace checkpoints',r.stdout)   # round 4: the exit tail capped at 512
        self.assertIn('PASS fx-gtamenu dinput records',r.stdout)   # fx-gtamenu
        (ROOT/'build/codex/f5-16-diagnostic-cases.log').write_text(r.stdout)


# fx-gtad3d round 2 (review r1 finding 1): the kernel prints a wine-text record only from its table of WineD3D's
# adapter-creation messages (src/kernel/proc/win32/diagnostics.c wine_text_lines): the table must be every ERR and
# WARN of the sites ntdll sends (sdk/win32/ntdll/wine_debug.c wine_text_sites) on WineD3D's d3d and winediag
# channels, as the Wine 9 source vendored in third_party/wine9-d3d prints them with the CiukiOS platform patch
# applied, in ntdll's sanitized form (wine_text_record): '#' a decimal conversion, '$' a hexadecimal one, '*' a
# string or floating-point one (with the separators around it).
WINE_TEXT_FILES=('dlls/wined3d/adapter_gl.c','dlls/wined3d/directx.c','dlls/wined3d/utils.c','dlls/wined3d/wined3d_main.c')
WINE_TEXT_CONVERSION=r'%[-+ #0]*(?:\d+|\*)?(?:\.\d+)?(?:hh|h|ll|l|L|z|j|t|I64|I32|w)?([diouxXeEfFgGaAcspn%])'


def wine_text_sources(work):
    """The four WineD3D files with the platform patch's hunks for them applied (patch --fuzz=0, as
    scripts/win32/wine9_d3d.py prepare)."""
    import re,shutil
    vendored=ROOT/'third_party/wine9-d3d'
    patch=(vendored/'ciuki-platform.patch').read_text(errors='surrogateescape')
    sections=re.split(r'(?m)^(?=--- a/)',patch)
    wanted=''.join(s for s in sections if any(s.startswith('--- a/'+f+'\n') for f in WINE_TEXT_FILES))
    for f in WINE_TEXT_FILES:
        (work/f).parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(vendored/f,work/f)
    (work/'wined3d.patch').write_text(wanted,errors='surrogateescape')
    subprocess.run(['patch','-p1','--fuzz=0','--no-backup-if-mismatch','-s','-d',str(work),'-i',str(work/'wined3d.patch')],
                   check=True,timeout=120)
    return {f:(work/f).read_text(errors='surrogateescape') for f in WINE_TEXT_FILES}


def wine_text_sites():
    import re
    text=(ROOT/'sdk/win32/ntdll/wine_debug.c').read_text()
    body=text[text.index('wine_text_sites[] = {'):]
    return re.findall(r'"(\w+)"',body[:body.index('};')])


def wine_text_messages(sources,sites):
    """(class, channel, function, format) of every ERR/WARN of SITES on the d3d and winediag channels."""
    import re
    out=[]
    for name,text in sources.items():
        default=re.search(r'WINE_DEFAULT_DEBUG_CHANNEL\((\w+)\)',text).group(1)
        for m in re.finditer(r'(?m)^[\w \t\*]*?\b(\w+)\s*\(([^;{}]*?)\)\s*\n\{',text):
            if m.group(1) not in sites: continue
            start=m.end()-1;depth=0;i=start
            while True:
                if text[i]=='{': depth+=1
                elif text[i]=='}':
                    depth-=1
                    if not depth: break
                i+=1
            body=text[start:i]
            for mm in re.finditer(r'\b(ERR|WARN)(?:_\((\w+)\))?\s*\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)',body):
                channel=mm.group(2) or default
                if channel not in ('d3d','winediag'): continue
                fmt=''.join(bytes(s,'latin-1').decode('unicode_escape') for s in re.findall(r'"((?:[^"\\]|\\.)*)"',mm.group(3)))
                out.append(('err' if mm.group(1)=='ERR' else 'warn',channel,m.group(1),fmt))
    return out


def wine_text_template(fmt):
    """ntdll's sanitized form of FMT (wine_debug.c wine_text_record) with its conversions as '#', '$' or '*'."""
    import re
    token=lambda c:c.isascii() and (c.isalnum() or c in '_.-')
    pieces=[]
    for i,part in enumerate(re.split(WINE_TEXT_CONVERSION,fmt)):
        if i%2==0: pieces.extend(part)
        elif part=='%': pieces.append('%')
        else: pieces.append('\0'+('#' if part in 'diou' else '$' if part in 'xXp' else '*'))
    out=[]
    for c in pieces:
        if c.startswith('\0'): out.append(c[1]);continue
        c=c if token(c) else '_'
        if c=='_' and (not out or out[-1]=='_'): continue
        out.append(c)
    s=''.join(out).rstrip('_')
    return re.sub(r'_*\*_*','*',s)   # a string's own separators merge with the ones around it


def wine_text_table():
    import re
    text=(ROOT/'src/kernel/proc/win32/diagnostics.c').read_text()
    body=text[text.index('/* BEGIN wine-text table */'):text.index('/* END wine-text table */')]
    return [(cls,ch,fn,msg) for fn,msg,cls,ch in
            re.findall(r'\{"(\w+)","([^"]*)",WT_(ERR|WARN),WT_(D3D|WINEDIAG)\}',body)]


class WineTextTableTests(unittest.TestCase):
    def test_table_is_the_patched_sources(self):
        out=ROOT/'build/host/win32/diagnostics';out.mkdir(parents=True,exist_ok=True)
        sites=wine_text_sites()
        self.assertEqual(len(sites),14)
        with tempfile.TemporaryDirectory(dir=out) as work:
            found=wine_text_messages(wine_text_sources(Path(work)),sites)
        want=sorted({(c,ch,fn,wine_text_template(f)) for c,ch,fn,f in found})
        table=sorted((c.lower(),ch.lower(),fn,m) for c,ch,fn,m in wine_text_table())
        self.assertEqual(table,want)
        # The trial's line and the bounds the kernel's matcher relies on: at most one '*', three numbers.
        self.assertIn(('warn','d3d','wined3d_adapter_gl_init','No_suitable_pixel_formats_found.'),table)
        for *_,m in table:
            self.assertLessEqual(m.count('*'),1,m)
            self.assertLessEqual(m.count('#')+m.count('$'),3,m)
            self.assertTrue(re.fullmatch(r'[A-Za-z0-9_.\-#$*]+',m),m)
            self.assertLess(len(m),120,m)
        # Every site the table names is one ntdll sends.
        self.assertLessEqual({fn for _,_,fn,_ in table},set(sites))
