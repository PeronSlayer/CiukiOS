"""fx-safedisc round 7: the export prologue share SafeDisc 2.x measures (Wine bugs 10273, 27349) and ntdll's
record of it at DLL load (sdk/win32/ntdll/prologue.c).

- The IA-32 length decoder against llvm-objdump on every one-byte and two-byte opcode with the ModR/M, SIB,
  displacement and 66h/67h prefix forms (Intel SDM Vol. 2, Appendix A and 2.1).
- The share of the built KERNEL32, USER32 and GDI32: the C measure per export equals an llvm-objdump measure,
  and each DLL stays under 50 % of its analysed exports (round 6: USER32 65.3 %, GDI32 80.7 %; the inline
  USER and GDI lock of round 7 brings both down).
- The loader record: traced, untraced and unconfigured processes."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import unittest
ROOT=Path(__file__).resolve().parents[3]
if str(ROOT) not in sys.path: sys.path.insert(0,str(ROOT))
OUT=ROOT/'build/host/win32/prologue-share'
PREFIXES={0x26,0x2e,0x36,0x3e,0x64,0x65,0x66,0x67,0xf0,0xf2,0xf3}
# ModR/M forms: mod 0 (plain, SIB, SIB base 5 + disp32, disp32), mod 1 and 2 (SIB and plain), mod 3, with
# reg fields 0-5 (group opcodes: TEST's immediate /0 /1, CALL /2 /3, JMP /4 /5).
MODRM=[[0x00],[0x04,0x24],[0x04,0x25],[0x05],[0x44,0x24],[0x45],[0x84,0x24],[0x85],[0xc0],[0x08],[0x0d],
       [0x10],[0x15],[0x18],[0x25],[0x2d],[0xd0],[0x48],[0x06],[0x46],[0x86]]
FILL=[0x11]*12

def harness():
    OUT.mkdir(parents=True,exist_ok=True)
    program=OUT/'prologue'
    subprocess.run(['clang','-std=c17','-O1','-g','-Wall','-Wextra','-Werror','-DW32_HOST_MODEL',
        '-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'src/kernel/include'),
        str(ROOT/'tests/host/win32/prologue_share_test.c'),str(ROOT/'sdk/win32/ntdll/prologue.c'),'-o',str(program)],check=True)
    return program

def run(program,*args):
    r=subprocess.run([str(program),*args],capture_output=True,text=True,timeout=600,
        env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0'))
    if r.returncode: raise AssertionError(r.stdout[-2000:]+r.stderr[-2000:])
    return r.stdout

def cases():
    """(bytes, description) for every opcode form."""
    out=[]
    for pre in ([],[0x66],[0x67],[0x66,0x67]):
        for op in range(256):
            if op in PREFIXES or op==0x0f: continue
            for m in MODRM: out.append((pre+[op]+m+FILL,f'{pre} {op:02x} {m}'))
        for op in range(256):
            for m in MODRM:
                if op in (0x38,0x3a):
                    for third in (0x00,0x01,0x0f,0x17,0x20,0x40,0xf0,0xf1): out.append((pre+[0x0f,op,third]+m+FILL,f'{pre} 0f {op:02x} {third:02x} {m}'))
                else: out.append((pre+[0x0f,op]+m+FILL,f'{pre} 0f {op:02x} {m}'))
    return out

def oracle(sequences):
    """llvm-objdump's first instruction of each sequence: (length, mnemonic) or (0, None)."""
    asm=OUT/'opcodes.s';obj=OUT/'opcodes.o'
    with asm.open('w') as f:
        f.write('.text\n')
        for i,(b,_) in enumerate(sequences):
            f.write(f'.p2align 5, 0xcc\ncase_{i}:\n.byte '+','.join(str(x) for x in b)+'\n')
    subprocess.run(['llvm-mc','-triple=i686-unknown-linux-gnu','-filetype=obj',str(asm),'-o',str(obj)],check=True)
    dis=subprocess.run(['llvm-objdump','-d','--no-show-raw-insn','--x86-asm-syntax=att',str(obj)],capture_output=True,text=True,check=True).stdout
    first={};pending=None;rows=[]
    for line in dis.splitlines():
        m=re.match(r'^[0-9a-f]+ <case_(\d+)>:',line)
        if m: pending=int(m.group(1));rows=[];continue
        m=re.match(r'^\s*([0-9a-f]+):\s+(.*)$',line)
        if m and pending is not None:
            rows.append((int(m.group(1),16),m.group(2).strip()))
            if len(rows)==2:
                text=rows[0][1]
                first[pending]=(0,None) if text.startswith('<unknown>') or text.startswith('(bad)') else (rows[1][0]-rows[0][0],text)
                pending=None
    return [first.get(i,(0,None)) for i in range(len(sequences))]

PREFIX_WORDS={'addr16','addr32','data16','data32','lock','rep','repe','repne','repz','repnz','cs','ds','es','ss','fs','gs'}
def kind_of(text):
    if text is None: return None
    words=[w for w in text.split() if w not in PREFIX_WORDS]
    mnemonic=words[0] if words else ''
    if re.match(r'^l?call',mnemonic): return 1
    if re.match(r'^l?jmp',mnemonic): return 2
    if re.match(r'^l?ret',mnemonic): return 3
    return 0

def build_core(out):
    """ntdll, the census placeholders, KERNEL32, GDI32 and USER32 exactly as scripts/win32/builtins.build makes
    them (its first steps), without the rest of the store."""
    from scripts.win32 import builtins,stubs,kernel32,gdi32,user32,upper_dlls,win98_versions,imm32
    from scripts.win32.printing import FORWARDERS
    out=Path(out);out.mkdir(parents=True,exist_ok=True)
    core=ROOT/'sdk/win32';flags=builtins.compile_flags();objects=[]
    sources=sorted((core/'ldr').glob('*.c'))+sorted((core/'ntdll').glob('*.c'))+[core/'ntdll/context.S',core/'ntdll/runtime.S',
        core/'services/ciuki.c',core/'services/start.c',core/'services/cab_lzx.c',core/'lz32/mspack/lzxd.c']
    for source in sources:
        obj=out/(source.parent.name+'-'+source.stem+'.obj');extra=[]
        if source.name=='heap.c' and source.parent.name=='ntdll':
            extra=['-I'+str(core/'ntdll/wine_heap'),'-I'+str(core/'ntdll/wine_heap/pe'),'-I'+str(ROOT/'third_party/wine/ntdll/include')]
        if source.name in ('cab_lzx.c','lzxd.c'):
            extra=['-DMSPACK_NO_DEFAULT_SYSTEM','-DSIZEOF_OFF_T=8','-I'+str(core/'lz32/compat'),'-I'+str(core/'lz32/mspack')]
            if source.name=='lzxd.c':extra+=['-Wno-unused-parameter','-Wno-sign-compare']
        subprocess.run(['clang',*flags,*extra,'-c',str(source),'-o',str(obj)],check=True);objects.append(str(obj))
    (out/'ntdll-version.rc').write_text(win98_versions.apply('ntdll.dll',(core/'ntdll/version.rc').read_text()))
    subprocess.run(['llvm-rc','/fo',str(out/'version.res'),str(out/'ntdll-version.rc')],check=True)
    subprocess.run(['lld-link','/machine:x86','/dll','/entry:CiukiDllMain@12','/nodefaultlib','/safeseh:no','/base:0x70000000',
        '/subsystem:windows,4.0','/osversion:4.0','/timestamp:0','/incremental:no','/def:'+str(core/'ntdll/ntdll.def'),
        '/export:CiukiProcessStart=_CiukiProcessStart@4','/out:'+str(out/'ntdll.dll'),*objects,str(out/'version.res')],check=True)
    research=ROOT/'docs/design/research/win32-layer-2026-10-14.md'
    extra={dll:set(names) for dll,names in upper_dlls.census_stub_amendments().items()}
    for dll,names in stubs.acceptance_extra(stubs.imports(research.read_text())).items(): extra.setdefault(dll,set()).update(names)
    extra.setdefault('winspool.drv',set()).update(FORWARDERS);extra.setdefault('imm32.dll',set()).update(imm32.FORWARDERS)
    generated=out/'generated'
    stubs.generate([research],generated,implemented={'winspool.drv':FORWARDERS,'imm32.dll':imm32.FORWARDERS},
        extra={dll:sorted(names) for dll,names in extra.items()})
    store=stubs.build(generated,out/'ntdll.lib')
    base=max(d['base']+((d['size']+65535)&~65535) for d in store['dlls'])
    k=kernel32.build(out,base,flags);base=k['base']+((k['size']+65535)&~65535)
    g=gdi32.build(out,base);base=g['base']+((g['size']+65535)&~65535)
    user32.build(out,base,flags)
    return {n:out/(n+'.dll') for n in ('ntdll','kernel32','user32','gdi32')}

def objdump_share(path):
    """Per export: (call within 8 linear instructions, call before the first ret/jmp) from llvm-objdump."""
    exports=subprocess.run(['llvm-readobj','--coff-exports',str(path)],capture_output=True,text=True,check=True).stdout
    header=subprocess.run(['llvm-readobj','--file-headers',str(path)],capture_output=True,text=True,check=True).stdout
    base=int(re.search(r'ImageBase: 0x([0-9A-Fa-f]+)',header).group(1),16)
    rows=re.findall(r'Export \{\s*Ordinal: \d+\s*Name: (\S*)\s*RVA: 0x([0-9A-Fa-f]+)',exports)
    dis=subprocess.run(['llvm-objdump','-d','--no-show-raw-insn','--x86-asm-syntax=att',str(path)],capture_output=True,text=True,check=True).stdout
    ins={};order=[]
    for line in dis.splitlines():
        m=re.match(r'^\s*([0-9a-f]+):\s+(\S.*)$',line)
        if m: a=int(m.group(1),16);ins[a]=m.group(2).strip();order.append(a)
    index={a:i for i,a in enumerate(order)};result={}
    for name,rva in rows:
        a=base+int(rva,16)
        if not name or a not in index: continue
        call=before=stop=0
        for j in range(index[a],min(index[a]+8,len(order))):
            k=kind_of(ins[order[j]].split()[0])
            if k==1:
                call=1
                if not stop: before=1
            elif k in (2,3): stop=1
        result.setdefault(name,(call,before))
    return result

class PrologueShareTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.program=harness()

    def test_lengths_against_llvm_objdump(self):
        """Wherever llvm-objdump decodes the first instruction, the length and the class (call, jmp, ret) are
        the same; the decoder never refuses one llvm decodes. Where llvm refuses an encoding the processor
        rejects with #UD (LEA or LDS with a register operand, an undefined group member, a VEX/EVEX/XOP form)
        the decoder still measures its structure; those are counted, not compared."""
        seq=cases()
        listing=OUT/'cases.txt'
        listing.write_text(''.join(''.join(f'{x:02x}' for x in b)+'\n' for b,_ in seq))
        mine=[tuple(map(int,l.split())) for l in run(self.program,'lengths',str(listing)).splitlines()]
        theirs=oracle(seq)
        self.assertEqual(len(mine),len(seq))
        compared=undefined=0;wrong=[]
        for (b,desc),(length,kind),(olength,text) in zip(seq,mine,theirs):
            if not olength:
                undefined+=1
                continue
            compared+=1
            if length!=olength or kind!=kind_of(text):
                wrong.append(f'{desc}: mine {length}/{kind}, llvm {olength}/{text}')
        self.assertFalse(wrong,'\n'.join(wrong[:40])+f'\n... {len(wrong)} of {compared}')
        self.assertGreater(compared,25000)
        print(f'PASS fx-safedisc round 7 IA-32 lengths: {compared} forms equal llvm-objdump ({undefined} forms llvm refuses)')

    def test_record(self):
        self.assertIn('PASS fx-safedisc round 7 prologue share: counts, forwarders, data exports, bounds, traced record and query',
                      run(self.program,'record'))
        self.assertIn('PASS fx-safedisc round 7 prologue share untraced: one query, no measurement',run(self.program,'untraced'))

    @unittest.skipIf(os.environ.get('CIUKI_SKIP_I386')=='1','builds the i386 core DLLs')
    def test_core_dlls_under_half(self):
        dlls=build_core(OUT/'store')
        summary={}
        for name in ('kernel32','user32','gdi32'):
            text=run(self.program,'dll',str(dlls[name]))
            mine={}
            for line in text.splitlines():
                m=re.match(r'EXPORT (\S+) [0-9a-f]+ analysed=(\d) call=(\d) before=(\d) undecoded=(\d)',line)
                if m and m.group(2)=='1': mine[m.group(1)]=(int(m.group(3)),int(m.group(4)))
                self.assertFalse(m and m.group(5)!='0',line)
            total=dict(re.findall(r'(\w+)=(\d+)',text.splitlines()[-1]));total={k:int(v) for k,v in total.items()}
            theirs=objdump_share(dlls[name])
            self.assertEqual(set(mine),set(theirs),name)
            differ=[n for n in mine if mine[n]!=theirs[n]]
            self.assertFalse(differ,f'{name}: '+', '.join(f'{n} {mine[n]} {theirs[n]}' for n in differ[:20]))
            share=100.0*total['call']/total['analysed'];before=100.0*total['before']/total['analysed']
            summary[name]={'exports':total['exports'],'analysed':total['analysed'],'call':total['call'],'before':total['before'],
                           'share':round(share,1),'share_before_stop':round(before,1)}
            self.assertLess(share,50.0,f'{name} {share:.1f} %')
        (OUT/'share.json').write_text(json.dumps(summary,indent=1)+'\n')
        print('PASS fx-safedisc round 7 core DLL prologue share under 50 %: '+
              ', '.join(f'{n} {v["share"]} % ({v["call"]}/{v["analysed"]})' for n,v in summary.items()))

if __name__=='__main__':
    unittest.main()
