from pathlib import Path
import os
import subprocess
import tempfile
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

    def test_kernel_faults_records_and_io(self):
        program=self.kernel_program()
        r=subprocess.run([program],capture_output=True,text=True,env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
        self.assertEqual(r.returncode,0,r.stdout+r.stderr)
        self.assertIn('PASS AV/divide',r.stdout)
        self.assertIn('PASS wine records',r.stdout)   # fx-oopcom
        self.assertIn('PASS wine-text records',r.stdout)   # fx-gtad3d
        (ROOT/'build/codex/f5-16-diagnostic-cases.log').write_text(r.stdout)
