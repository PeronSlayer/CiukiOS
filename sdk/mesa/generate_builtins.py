#!/usr/bin/env python3
"""Regenerate Mesa's builtins with its host compiler, never a target binary."""
from pathlib import Path
import subprocess
from build import MESA, ROOT, includes, variables

folder=ROOT/'build/codex/mesa-builtin-compiler'
folder.mkdir(parents=True,exist_ok=True)
v=variables(MESA/'src/glsl/Makefile')
sources=[MESA/'src/glsl'/p for key in ('C_SOURCES','CXX_SOURCES','GLSL2_C_SOURCES','GLSL2_CXX_SOURCES') for p in v(key)]
sources += [MESA/'src/glsl/builtin_stubs.cpp']
objs=[]
for src in sources:
 obj=folder/('_'.join(src.relative_to(MESA).parts)+'.o')
 if not obj.exists() or obj.stat().st_mtime<src.stat().st_mtime:
  flags=['-std=gnu++98','-fno-exceptions','-fno-rtti'] if src.suffix=='.cpp' else ['-std=gnu99']
  subprocess.run(['clang','-O2',*flags,'-D_GNU_SOURCE','-Wno-deprecated-register',
                  *[a for p in includes() for a in ('-I',p)],'-c',str(src),'-o',str(obj)],check=True)
 objs.append(str(obj))
compiler=folder/'builtin_compiler'
subprocess.run(['clang++',*objs,'-lm','-o',str(compiler)],check=True)
output=MESA/'src/glsl/builtin_function.cpp'
with output.open('w') as f:
 subprocess.run(['python3',str(MESA/'src/glsl/builtins/tools/generate_builtins.py'),str(compiler)],stdout=f,check=True)
if '#error' in output.read_text():
 raise SystemExit('Mesa builtin generation failed')
print('Mesa builtin functions generated from upstream profiles and IR')
