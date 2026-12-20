"""Build the software OpenGL DLL and audit its dispatched SSE1/MMX worker."""
# SPDX-License-Identifier: LGPL-2.1-or-later
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import subprocess
from scripts.win32 import stubs
ROOT=Path(__file__).resolve().parents[2]
HERE=ROOT/'sdk/win32/opengl32'
# fx-relaudit round 2: -ffile-prefix-map (no build-host path in __FILE__).
FLAGS=['--target=i686-pc-windows-msvc','-march=pentiumpro','-O2',f'-ffile-prefix-map={ROOT}=.','-ffreestanding','-fno-builtin','-fno-stack-protector','-ffp-contract=off','-fno-strict-aliasing','-mno-sse','-mno-sse2','-mno-mmx','-fno-vectorize','-fno-slp-vectorize','-Wall','-Wextra','-Werror','-Wno-unused-function']
# Keep the retained TinyGL allocator/math boundary distinct from Mesa's
# imported Wine CRT. Import-library thunks must never collide with it.
FLAGS += ['-D'+n+'=gl_rt_'+n for n in 'malloc calloc free memcpy memset memmove memcmp strlen exit fabs floor sqrt sin cos exp pow'.split()]
# Fail closed, including instructions with no vector operands (VZEROUPPER,
# PAUSE, BMI, etc.). Operand checks also distinguish SSE1 MMX from SSE2 XMM
# encodings of the same mnemonic. Intel SDM vol. 1 chapters 5, 9 and 10.
BASE_OPS=set('aaa aad aam aas cbw cdq clc cld cmc cpuid cwd cwtd cwtl cltd enter int int3 into iret lahf leave nop popa popad popf popfd pusha pushad pushf pushfd ret retw retl sahf stc std ud2 wait xlat'.split())
for op in 'adc add and bsf bsr bswap bt btc btr bts call cmp cmpxchg dec div idiv imul in inc jmp lea lods loop loope loopne mov movs mul neg nop not or out pop push rcl rcr rol ror sal sar sbb scas shl shld shr shrd stos sub test xadd xchg xor'.split():
 BASE_OPS.update((op,*(op+size for size in ('b','w','l'))))
BASE_OPS.update('movsbl movsbw movswl movzbl movzbw movzwl cmpxchg8b'.split())
for cc in 'a ae b be c e g ge l le na nae nb nbe nc ne ng nge nl nle no np ns nz o p pe po s z'.split():
 BASE_OPS.update(('j'+cc,'set'+cc,'cmov'+cc,'cmov'+cc+'w','cmov'+cc+'l'))
X87_OPS=set('f2xm1 fabs fadd faddl faddp fadds fbld fbstp fchs fclex fcmovb fcmovbe fcmove fcmovnb fcmovnbe fcmovne fcmovnu fcmovu fcom fcomi fcomip fcoml fcomp fcompi fcompl fcompp fcoms fcomps fcos fdecstp fdiv fdivl fdivp fdivr fdivrl fdivrp fdivrs fdivs ffree fiaddl fiadds ficoml ficompl ficomps ficoms fidivl fidivrl fidivrs fidivs fildl fildll filds fimull fimuls fincstp finit fistl fistpl fistpll fistps fists fisubl fisubrl fisubrs fisubs fld fld1 fldcw fldenv fldl fldl2e fldl2t fldlg2 fldln2 fldpi flds fldt fldz fmul fmull fmulp fmuls fnclex fninit fnop fnsave fnstcw fnstenv fnstsw fpatan fprem fprem1 fptan frndint frstor fsave fscale fsin fsincos fsqrt fst fstcw fstenv fstl fstp fstpl fstps fstpt fsts fstsw fsub fsubl fsubp fsubr fsubrl fsubrp fsubrs fsubs ftst fucom fucomi fucomip fucomp fucompi fucompp fxam fxch fxtract fyl2x fyl2xp1'.split())
MMX_OPS=set('movd movq packsswb packssdw packuswb paddb paddw paddd paddsb paddsw paddusb paddusw pand pandn pcmpeqb pcmpeqw pcmpeqd pcmpgtb pcmpgtw pcmpgtd pmaddwd pmulhw pmullw por psllw pslld psllq psraw psrad psrlw psrld psrlq psubb psubw psubd psubsb psubsw psubusb psubusw punpckhbw punpckhwd punpckhdq punpcklbw punpcklwd punpckldq pxor pavgb pavgw pextrw pinsrw pmaxsw pmaxub pminsw pminub pmovmskb pmulhuw psadbw pshufw maskmovq movntq'.split())
XMM_OPS=set('xorps movaps movups movlps movhps'.split())
SSE_CONTROL=set('emms sfence prefetchnta prefetcht0 prefetcht1 prefetcht2'.split())
# fx-q3cpu: Mesa 7.11.2's x86 assembly (sdk/mesa/build.py x86_sources()).
# Its entry points run only after _mesa_get_x86_features (common_x86.c) has
# seen the CPUID feature, so SIMD is allowed in those objects and nowhere
# else in Mesa. Sets: Intel SDM vol. 1 ch. 9 (MMX), 10 (SSE), 11 (the SSE2
# integer moves/shifts of read_rgba_span_x86.S's SSE2 reader, entered only
# on CPUID SSE2), AMD 3DNow! Technology Manual 21928 (3DNow!, FEMMS,
# PREFETCH/PREFETCHW) and the CPUID probe (EFLAGS.ID through PUSHFL/POPFL).
MESA_ASM_SIMD=MMX_OPS|SSE_CONTROL|set('''pmulhrw pavgusb pf2id pi2fd pfacc pfadd pfcmpeq pfcmpge pfcmpgt pfmax pfmin
 pfmul pfrcp pfrcpit1 pfrcpit2 pfrsqit1 pfrsqrt pfsub pfsubr femms prefetch prefetchw pf2iw pi2fw pfnacc pfpnacc pswapd
 movss movaps movups movlps movhps movhlps movlhps addps addss subps subss mulps mulss divps divss sqrtps sqrtss rcpps rcpss
 rsqrtps rsqrtss maxps maxss minps minss andps andnps orps xorps cmpps cmpss comiss ucomiss shufps unpcklps unpckhps
 cvtpi2ps cvtps2pi cvttps2pi cvtsi2ss cvtss2si cvttss2si movmskps movntps ldmxcsr stmxcsr
 movdqa movdqu psrldq pslldq'''.split())
MESA_ASM_BASE=set('pushfl popfl'.split())
UNREFERENCED_SIMD={'_via_sse_memcpy'}
def simd_candidate(op,operands):
 return bool(re.search(r'%(?:x?mm)[0-7]\b',operands)) or op in MESA_ASM_SIMD
def audit_object(disassembly,packed=False,linked=False,mesa_asm=False):
 function='';instructions=[];ends=0;pending_lock=False
 for line in disassembly.splitlines():
  label=re.match(r'^[0-9a-fA-F]+ <([^>]+)>:',line)
  if label:function=label[1]
  instruction=re.match(r'^\s*[0-9a-fA-F]+:\s+(.*)',line)
  if not instruction:continue
  words=instruction[1].split('#',1)[0].split()
  while words and words[0] in ('rep','repe','repz','repne','repnz','lock'):words.pop(0)
  if not words:
   if instruction[1].strip()=='lock':pending_lock=True;continue
   raise ValueError('OpenGL missing opcode: '+line)
  op=words[0];operands=' '.join(words[1:])
  if pending_lock:
   if not re.fullmatch(r'(?:adc|add|and|btc|btr|bts|cmpxchg8b|cmpxchg|dec|inc|neg|not|or|sbb|sub|xadd|xchg|xor)[bwl]?',op):raise ValueError('OpenGL invalid LOCK prefix: '+line)
   pending_lock=False
  mm=bool(re.search(r'%mm[0-7]\b',operands))
  xmm=bool(re.search(r'%xmm[0-7]\b',operands))
  if re.search(r'%(?:[yz]mm[0-9]+|xmm(?:[89]|[1-9][0-9]+))\b',operands):
   raise ValueError('OpenGL unexpected vector register: '+line)
  simd=mm or xmm or op in SSE_CONTROL or op in MESA_ASM_SIMD
  if mesa_asm or (linked and (op in MESA_ASM_SIMD or op in MESA_ASM_BASE)):
   if op not in BASE_OPS and op not in X87_OPS and op not in MESA_ASM_SIMD and op not in MESA_ASM_BASE:
    raise ValueError('Mesa x86 assembly opcode outside MMX/SSE/SSE2/3DNow! policy: '+line)
   if simd:instructions.append(line.strip())
   continue
  # Upstream spantmp2.h (459-463) ends its MMX/SSE span readers with an
  # inline EMMS; those functions are installed only on CPUID MMX/SSE.
  # i915's intel_span.c (78-100) names them TAG2(x,y) = intel_##x##y##_<format>,
  # so the CPUID suffix is followed by the format; its RGB565 TAG2 lacks the
  # paste before y (upstream), naming the MMX reader ReadRGBASpany_RGB565.
  if op=='emms' and not mm and not xmm and (re.search(r'_(?:MMX|SSE2?)$',function) or
                                            re.search(r'_ReadRGBASpan(?:_(?:MMX|SSE2?)_[A-Z0-9]+|y_RGB565)>?:?$',function)):
   instructions.append(line.strip());continue
  # Upstream SSE code that nothing calls (via_tex.c 928 and via_tris.c 58
  # are #if 0); build() checks in the link map that it is not in the DLL.
  if function in UNREFERENCED_SIMD and simd_candidate(op,operands):
   instructions.append(line.strip());continue
  if simd:
   if not linked and (not packed or function!='_triangle_packed'):
    raise ValueError('OpenGL SIMD outside dispatched worker: '+line)
   allowed=(not xmm and mm and op in MMX_OPS) or (not mm and xmm and op in XMM_OPS) or (not mm and not xmm and op in SSE_CONTROL)
   if not allowed:raise ValueError('OpenGL opcode exceeds SSE1/MMX policy: '+line)
   instructions.append(line.strip());ends+=op=='emms'
  elif op not in BASE_OPS and op not in X87_OPS:
   raise ValueError('OpenGL opcode outside i686 allowlist: '+line)
 if pending_lock:raise ValueError('OpenGL dangling LOCK prefix')
 if packed and (not ends or not any(re.search(r'\b(?:pmulhuw|pshufw)\b',n) for n in instructions)):
  raise ValueError('OpenGL packed worker lacks SSE1 operation or EMMS')
 return instructions
def imports(out,dll,names):
 definition=out/(dll+'.def');definition.write_text('LIBRARY '+dll+'.dll\nEXPORTS\n'+''.join(' '+n+'\n' for n in names))
 library=definition.with_suffix('.lib');subprocess.run(['llvm-dlltool','-m','i386','-k','-d',str(definition),'-l',str(library)],check=True);return str(library)
def build(out,base=0x76000000,flags=None):
 out=Path(out);out.mkdir(parents=True,exist_ok=True);objdir=out/'opengl32-objects';objdir.mkdir(exist_ok=True)
 spec=importlib.util.spec_from_file_location('tinygl_recipe',ROOT/'sdk/libgl/build.py');tiny=importlib.util.module_from_spec(spec);spec.loader.exec_module(tiny);tiny.recipe()
 include=['-I'+str(ROOT/'src/kernel/include'),'-I'+str(HERE/'freestanding'),'-I'+str(ROOT/'sdk/win32/include'),'-I'+str(ROOT/'sdk/libgl/vendor/include')]
 units=list(HERE.glob('*.c'))+[ROOT/'sdk/libgl/software/renderer.c']
 units += [ROOT/'sdk/libgl/vendor/src'/(n+'.c') for n in tiny.SOURCES if n!='msghandling']
 units += [ROOT/'sdk/win32'/n for n in ('kernel32/compiler.c','kernel32/compiler.S','gdi32/compiler.c','gdi32/compiler.S','services/bytes.c','services/stack.S','advapi32/gate.S')]
 objects=[];exports={};packed_instructions=[]
 for i,source in enumerate(units):
  obj=objdir/f'{i}.obj';extra=['-Wno-unused-variable','-Wno-unused-parameter','-Wno-sign-compare','-Wno-implicit-fallthrough','-Wno-misleading-indentation'] if 'vendor' in source.parts else []
  subprocess.run(['clang',*FLAGS,*extra,*include,'-c',str(source),'-o',str(obj)],check=True);objects.append(str(obj))
  dis=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(obj)],text=True)
  packed_instructions+=audit_object(dis,source==ROOT/'sdk/libgl/software/renderer.c')
  if source.parent==HERE:
   nm=subprocess.check_output(['llvm-nm','--defined-only',str(obj)],text=True)
   for name,arity in re.findall(r'\bT _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$',nm,re.M):
    if name=='GlDllMain':continue
    public=name[4:] if name.startswith('w32_gl') and name!='w32_gl_swap' else name
    exports[public]=f'_{name}@{arity}'
 # The complete classic core is shared with the native SDK, built here
 # as private COFF objects using the existing Wine CRT ABI.
 spec=importlib.util.spec_from_file_location('mesa_recipe',ROOT/'sdk/mesa/build.py');mesa=importlib.util.module_from_spec(spec);spec.loader.exec_module(mesa)
 mesa_lib=mesa.build(objdir/'mesa',pe=True)
 undefined=subprocess.check_output(['llvm-nm','--undefined-only',str(mesa_lib)],text=True)
 defined=subprocess.check_output(['llvm-nm','--defined-only',str(mesa_lib)],text=True)
 definitions=set(re.findall(r'\b[TRDB] (\S+)$',defined,re.M))
 missing=set(re.findall(r'\bU (\S+)$',undefined,re.M))-definitions
 crt_names=sorted(n[len('__imp__'):] for n in missing if n.startswith('__imp__') and '@' not in n)
 if '__purecall' in missing:crt_names.append('_purecall')
 allowed=set(json.loads((ROOT/'sdk/mesa/compat-pe/msvcrt-exports.json').read_text())['exports'])
 unsupported=set(crt_names)-allowed
 if unsupported:raise ValueError('Mesa imports unavailable Wine msvcrt exports: '+str(sorted(unsupported)))
 crt=imports(objdir,'msvcrt',crt_names)
 objects.append(str(mesa_lib))
 for obj in sorted((objdir/'mesa').glob('*.o')):
  try:audit_object(subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(obj)],text=True),mesa_asm=obj.name.endswith('.S.o'))
  except ValueError as e:raise ValueError(f'Mesa ISA {obj.name}: {e}') from e
 libraries=[imports(objdir,'kernel32',['GetModuleHandleA@4','GetProcAddress@8','GetTickCount@0','Sleep@4','SetLastError@4','HeapCreate@12','HeapDestroy@4','HeapAlloc@12','HeapFree@12']),imports(objdir,'ntdll',['w32_get_services','w32_strcmp','w32_shim_current','w32_diag']),imports(objdir,'gdi32',['ChoosePixelFormat@8','SetPixelFormat@12','GetPixelFormat@4','DescribePixelFormat@16','GetDeviceCaps@8','w32_gdi_gl_size@12','StretchDIBits@52','CreateDIBSection@24','DeleteObject@4','w32_gdi_gl_glyph@24'])]
 libraries.append(crt)
 definition=out/'opengl32.def';definition.write_text('LIBRARY opengl32.dll\nEXPORTS\n'+''.join(f' {name}={value}\n' for name,value in sorted(exports.items())))
 from scripts.win32 import win98_versions  # fx-inst-sysfacts
 rc=objdir/'version.rc';rc.write_text(win98_versions.apply('opengl32.dll','1 VERSIONINFO\nFILEVERSION 0,0,0,0\nPRODUCTVERSION 0,0,0,0\nFILEFLAGSMASK 0x3f\nFILEFLAGS 0\nFILEOS 0x40004\nFILETYPE 2\nBEGIN\nBLOCK "StringFileInfo"\nBEGIN\nBLOCK "040904E4"\nBEGIN\nVALUE "FileDescription", "CiukiOS OpenGL (Mesa and TinyGL)\\0"\nEND\nEND\nEND\n'));res=rc.with_suffix('.res');subprocess.run(['llvm-rc','/fo',str(res),str(rc)],check=True)
 image=out/'opengl32.dll';subprocess.run(['lld-link','/machine:x86','/dll','/entry:GlDllMain@12','/nodefaultlib','/safeseh:no','/timestamp:0','/incremental:no','/base:'+hex(base),'/subsystem:windows,4.0','/osversion:4.0','/def:'+str(definition),'/out:'+str(image),'/map:'+str(objdir/'opengl32.map'),*objects,str(res),*libraries],check=True)
 linked_map=(objdir/'opengl32.map').read_text()
 from scripts.win32 import symtab  # fx-hlfps: the profiler's function names
 symtab.embed(image,objdir/'opengl32.map')
 kept=[n for n in UNREFERENCED_SIMD if re.search(r'\s'+re.escape(n)+r'\s',linked_map)]
 if kept:raise ValueError('OpenGL unreferenced upstream SIMD code was linked: '+str(kept))
 dis=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',str(image)],text=True)
 audit_object(dis,linked=True)
 bad=[]
 raw=image.read_bytes();digest=hashlib.sha256(raw).hexdigest();pe=int.from_bytes(raw[60:64],'little')
 (out/'opengl32-audit.json').write_text(json.dumps({'flags':FLAGS,'simd_instructions':bad,'packed_worker':packed_instructions,'dispatch':'CPUID CMOV/MMX/FXSR/SSE and OS availability; native scalar; Mesa x86 assembly through _mesa_get_x86_features (x87, MMX, 3DNow!, SSE)','x87':'existing user-process transform ABI; packed worker ends in EMMS','exports':sorted(exports),'sha256':digest},indent=2)+'\n')
 return {'name':'opengl32.dll','path':'opengl32.dll','base':base,'size':int.from_bytes(raw[pe+80:pe+84],'little'),'sha256':digest,'version':stubs.image_version(raw)}
def build_exercise(out,dlls=None):
 out=Path(out);out.mkdir(parents=True,exist_ok=True);source=ROOT/'src/probes/win32_gl'
 objects=[];table={name:set() for name in ('kernel32','gdi32','user32','opengl32','glu32')}
 for name in ('exercise','scenes','glu'):
  obj=out/('gl-'+name+'.obj');subprocess.run(['clang',*FLAGS,'-I'+str(ROOT/'sdk/win32/include'),'-c',str(source/(name+'.c')),'-o',str(obj)],check=True);objects.append(str(obj))
  nm=subprocess.check_output(['llvm-nm','-u',str(obj)],text=True)
  for symbol,arity in re.findall(r'\bU _([A-Za-z][A-Za-z0-9_]*)@(\d+)\s*$',nm,re.M):
   if symbol in ('ExitProcess','VirtualAlloc','Sleep','GetModuleHandleA','GetProcAddress'):dll='kernel32'
   elif symbol in ('ChoosePixelFormat','SetPixelFormat','DescribePixelFormat','SwapBuffers'):dll='gdi32'
   elif symbol.startswith('glu'):dll='glu32'
   elif symbol.startswith(('gl','wgl')) or symbol=='CiukiGLGetSizes':dll='opengl32'
   else:dll='user32'
   table[dll].add(f'{symbol}@{arity}')
 libraries=[]
 directory=out/'gl-imports';directory.mkdir(exist_ok=True)
 for dll,names in table.items():libraries.append(imports(directory,dll,sorted(names)))
 image=out/'gl-exercise.exe';subprocess.run(['lld-link','/machine:x86','/entry:entry@0','/nodefaultlib','/safeseh:no','/timestamp:0','/incremental:no','/base:0x00400000','/subsystem:windows,4.0','/osversion:4.0','/out:'+str(image),*objects,*libraries],check=True)
 if dlls:
  from scripts.win32 import census
  exports={dll:{name for row in census.inspect((Path(dlls)/(dll+'.dll')).read_bytes())['exports'] for name in row['names']} for dll in table}
  missing=[f"{dll}!{name.split('@')[0]}" for dll,names in table.items() for name in names if name.split('@')[0] not in exports[dll]]
  if missing:raise ValueError('GL fixture unresolved exports: '+str(missing))
 return image

if __name__=='__main__':print(json.dumps(build(ROOT/'build/host/win32/gl/builtin'),indent=2))
