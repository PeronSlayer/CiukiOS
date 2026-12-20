"""Build the runtime Startup Disk FAT32 checker; never build an OS image.

The original GPL sources and the narrowly scoped Watcom/DPMI port are kept
separately. Every input is verified before compilation. No downloads.
"""
# SPDX-License-Identifier: GPL-2.0-or-later
from pathlib import Path
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
VENDOR = ROOT / 'third_party/dosfsck'
UNITS = ('boot', 'check', 'common', 'dosfsck', 'fat', 'file', 'io', 'lfn')


def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def prepare(output):
    output = Path(output).resolve()
    if not output.is_relative_to(ROOT / 'build'):
        raise ValueError('rescue checker output must be below build/')
    manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
    for row in manifest['files']:
        if sha(VENDOR / 'upstream' / row['path']) != row['sha256']:
            raise ValueError('DOSFSCK upstream source hash: ' + row['path'])
    shutil.copytree(VENDOR / 'upstream', output, dirs_exist_ok=True)
    subprocess.run(['patch', '--batch', '--fuzz=0', '-p1', '-i',
                    str(VENDOR / 'port/0001-watcom-host.patch')], cwd=output, check=True)
    for name in ('portable.h', 'volume.h', 'volume.c'):
        shutil.copy2(VENDOR / 'port' / name, output / name)
    return output


def watcom_tools(output):
    pins = json.loads((ROOT / 'config/openwatcom.json').read_text())
    archive = ROOT / pins['installer']['path']
    if sha(archive) != pins['installer']['sha256']:
        raise ValueError('Open Watcom installer identity')
    # This private extraction adds 386 runtime/stub files without changing the
    # separately qualified compiler tree used by the unified DOS kernel.
    with zipfile.ZipFile(archive) as z:
        for row in z.infolist():
            name = row.filename
            if name.startswith(('binl/', 'binw/', 'h/', 'lib386/')) or name == 'license.txt':
                parts = Path(name).parts
                if Path(name).is_absolute() or '..' in parts:
                    raise ValueError('unsafe compiler archive path')
                path = output / name
                if row.is_dir():
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(z.read(row))
                    if name.startswith('binl/'):
                        path.chmod(0o755)
    return output


def build(output=None):
    output = Path(output or ROOT / 'build/tools/rescue-fsck').resolve()
    if not output.is_relative_to(ROOT / 'build'):
        raise ValueError('rescue checker output must be below build/')
    output.mkdir(parents=True, exist_ok=True)
    inputs = {str(p.relative_to(ROOT)): sha(p) for p in sorted(VENDOR.rglob('*')) if p.is_file()}
    inputs['config/openwatcom.json'] = sha(ROOT / 'config/openwatcom.json')
    inputs['scripts/rescue_fsck.py'] = sha(Path(__file__))
    for name in ('scripts/openwatcom_runtime.py', 'config/openwatcom-runtime.json'):
        inputs[name] = sha(ROOT / name)
    record = output / 'manifest.json'
    binary = output / 'DOSFSCK.EXE'
    if record.exists() and binary.exists():
        old = json.loads(record.read_text())
        if old.get('inputs') == inputs and old.get('sha256') == sha(binary):
            return binary
    with tempfile.TemporaryDirectory(prefix='build-', dir=output) as temporary:
        folder = Path(temporary)
        source = prepare(folder / 'source')
        tools = watcom_tools(folder / 'watcom')
        env = dict(os.environ, WATCOM=str(tools), INCLUDE=str(tools / 'h'), WCL386='',
                   PATH=str(tools / 'binl') + os.pathsep + str(tools / 'binw') + os.pathsep + os.environ.get('PATH', ''))
        # CauseWay embeds its protected-mode host in the executable. No second
        # extender binary, kernel variant or DOS/4GW licence is needed.
        options = ['-q', '-bt=dos', '-l=causeway', '-dCIUKI_RESCUE_PORT', '-za99',
                   '-ox', '-3r', '-fe=DOSFSCK.EXE', '-k32768', '-fm=DOSFSCK.map']
        units = [name + '.c' for name in UNITS] + ['volume.c']
        result = subprocess.run([str(tools / 'binl/wcl386'), *options, *units],
                       cwd=source, env=env)
        if result.returncode == -31:
            # Some managed x86_64 hosts refuse 32-bit Linux syscalls. Run the
            # original DOS-hosted compiler as an ordinary DOSBox application;
            # it compiles the same utility, never boots a kernel or image.
            config = folder / 'compiler.conf'
            # Keep each DOS command below its 126-byte tail limit. WCL386
            # accepts identical options via its environment variable; SET
            # uses # in place of = as documented by the compiler's guide.
            option_line = 'set WCL386=' + ' '.join(options).replace('=', '#')
            compile_line = 'wcl386 ' + ' '.join(units) + ' > compile.txt'
            if max(len(option_line), len(compile_line)) > 126:
                raise ValueError('DOS compiler command exceeds the command tail limit')
            config.write_text('[sdl]\noutput=surface\n[dosbox]\nmemsize=32\n[mixer]\nnosound=true\n[cpu]\ncycles=max\n[autoexec]\n'
                              'mount w ' + str(tools) + '\nmount c ' + str(source) + '\nc:\n'
                              'set WATCOM=W:\\\nset INCLUDE=W:\\H\nset PATH=W:\\BINW\n'
                              + option_line + '\n' + compile_line + '\nexit\n')
            subprocess.run(['dosbox', '-conf', str(config)],
                           env={**os.environ, 'SDL_VIDEODRIVER': 'dummy', 'SDL_AUDIODRIVER': 'dummy'},
                           check=True, timeout=180, stdout=subprocess.DEVNULL)
            log = source / 'COMPILE.TXT'
            if not log.exists():
                log = source / 'compile.txt'
            print(log.read_text(errors='replace') if log.exists() else 'DOS compiler produced no log')
            if not (source / 'DOSFSCK.EXE').exists():
                raise RuntimeError('DOS-hosted checker compilation failed')
        elif result.returncode:
            raise subprocess.CalledProcessError(result.returncode, result.args)
        # fx-hostfix: the runtime audit is a sibling module; build() also runs when
        # this file is loaded by path (build_image.py, test_rescue_fsck.py,
        # test_startup_disk.py), where scripts/ is not on sys.path.
        import sys
        if str(ROOT / 'scripts') not in sys.path:
            sys.path.insert(0, str(ROOT / 'scripts'))
        import openwatcom_runtime
        maps = [p for p in source.iterdir() if p.name.lower() == 'dosfsck.map']
        if len(maps) != 1:
            raise ValueError('DOSFSCK runtime link map missing')
        runtime = openwatcom_runtime.audit_link_map(maps[0].read_text(encoding='latin-1'),
                                                    '1.9', tools, root=ROOT)
        shutil.copy2(source / 'DOSFSCK.EXE', binary)
    record.write_text(json.dumps({'inputs': inputs, 'sha256': sha(binary), 'runtime': runtime}, indent=2) + '\n')
    return binary


if __name__ == '__main__':
    print(build())
