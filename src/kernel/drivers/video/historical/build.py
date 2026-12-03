"""Complete pinned s3v DMA compilation view; no second DRM template core."""
from pathlib import Path
import hashlib
import json
import re
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[4]
VENDOR = ROOT / 'third_party/historical-dri1-drm/s3v'
EXPORTS = {'gpuhist_s3v_dma_open', 'gpuhist_s3v_dma_command',
           'gpuhist_s3v_dma_close', 'gpuhist_s3v_dma_reclaim', 'gpuhist_s3v_dma_settle', 'gpuhist_s3v_dma_server_command',
           'gpuhist_s3v_dma_submit', 'gpuhist_s3v_dma_submit_shared', 'gpuhist_s3v_owner_family'}


def sources():
    return HERE.parent / 'drm/dri1_dma.c', HERE / 's3v_dma.c'


def generate(out):
    view = out / 's3v-kernel-view'
    view.mkdir(exist_ok=True)
    manifest = json.loads((VENDOR / 'UPSTREAM.json').read_text())
    for name in ('s3v_dma.c', 's3v_drv.h', 's3v.h', 's3v_drm.h'):
        entry, = (e for e in manifest['files'] if e['path'] == 'linux/' + name)
        data = (VENDOR / 'upstream/linux' / name).read_bytes()
        blob = b'blob ' + str(len(data)).encode() + b'\0' + data
        if hashlib.sha1(blob).hexdigest() != entry['git_blob']:
            raise ValueError(('original s3v kernel source changed', name))
        text = data.decode()

        def replace(old, new, count=1):
            nonlocal text
            if text.count(old) != count:
                raise ValueError(('s3v kernel view drift', name, old, text.count(old), count))
            text = text.replace(old, new)

        if name == 's3v_drv.h':
            replace('extern inline int s3v_dma_is_ready', 'extern int s3v_dma_is_ready')
            old, = re.findall(r'#define S3V_FIFOSPACE\(n\).*?while\([^\n]+\)', text, re.S)
            replace(old, '#define S3V_FIFOSPACE(n) do { \\\n    if (dri1_dma_fifo(dev, S3V_SUB_STAT_REG, (n))) return; \\\n} while (0)')
        elif name == 's3v_dma.c':
            replace('#include "drmP.h"', '#include "s3v_dma_port.h"')
            text, count = re.subn(r'^#include <linux/[^\n]*\n', '', text, flags=re.M)
            if count != 5:
                raise ValueError(('s3v Linux include drift', count))
            replace('inline int s3v_dma_is_ready', 'int s3v_dma_is_ready')
            replace('static u16 times=0;', 'unsigned times=0;\n\tif (dev->error) return;')
            replace('if (times>40) {\n        \ts3v_do_reset(dev);\n\t}',
                    '/* Shared bounded wait quarantines; no automatic engine reset. */')
            replace('dma->this_buffer->pending = 0;\n\t\tdma->this_buffer = NULL;',
                    'dri1_dma_complete(dev);')
            replace('down_interruptible(&s3v_buf_sem);',
                    'if (down_interruptible(&s3v_buf_sem)) return;')
            replace('down_interruptible(&s3v_gfx_sem);',
                    'if (down_interruptible(&s3v_gfx_sem)) return dev->error;')
            replace('interruptible_sleep_on(&dma->waiting);',
                    'interruptible_sleep_on(&dma->waiting);\n\t\tif (dev->error) return dev->error;', 2)
            replace('dma->next_buffer=NULL;', 'dri1_dma_complete(dev);')
            replace('dev_priv = NULL;', 'dev->dev_private = NULL;')
            replace('current->pid', '(int)dev->owner', 3)
            replace('idx = (d.request_indices)[0];',
                    'idx = d.granted_count ? (d.request_indices)[0] : -1;')
            # Do not let an I/O error look busy forever to the old loops.
            replace('return !(wp-rp);', 'return dev->error ? 1 : !(wp-rp);')
            name += '.inc'
        (view / name).write_text(text)
    return view


def build(out, cflags, *, target=False, include_core=True):
    view = generate(out)
    objects = []
    for name, source in zip(('core', 'module'), sources(), strict=True):
        if name == 'core' and not include_core:
            continue
        obj = out / ('s3v-kernel-' + name + '.o')
        subprocess.run(['clang', *cflags, '-I', str(view), '-I', str(HERE),
                        '-I', str(ROOT / 'src/kernel/include'),
                        '-c', str(source), '-o', str(obj)], check=True)
        objects.append(obj)
    # One original .c inclusion, no separately compiled copy or template
    # core. Keep all sections and make original globals/module helpers local.
    before = subprocess.check_output(['nm', '-g', '--defined-only', str(objects[-1])], text=True)
    original = {line.split()[-1] for line in before.splitlines() if line.split()}
    if not {'s3v_dma', 's3v_dma_init', 's3v_do_cleanup_dma', 's3v_dma_check',
            's3v_reset', 's3v_status', 's3v_simple_lock', 's3v_simple_flush_lock',
            's3v_simple_unlock'} <= original:
        raise ValueError('incomplete original s3v DMA module')
    local = out / 's3v-kernel-local.o'
    subprocess.run(['objcopy', *('--keep-global-symbol=' + s for s in sorted(EXPORTS)),
                    '--keep-global-symbol=___asan_globals_registered',
                    str(objects[-1]), str(local)], check=True)
    symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(local)], text=True)
    names = {line.split()[-1] for line in symbols.splitlines() if line.split()}
    names.discard('___asan_globals_registered')
    if names != EXPORTS:
        raise ValueError(('unexpected s3v kernel exports', names))
    # A family CKM imports the one kernel-resident core. Compile no second
    # copy even temporarily in this mode; validate imports against its API.
    core_symbols = subprocess.check_output(['nm', '-g', '--defined-only', str(objects[0])], text=True) if include_core else ''
    core_names = {line.split()[-1] for line in core_symbols.splitlines() if line.split()}
    if names & core_names:
        raise ValueError(('duplicate core/module definitions', names & core_names))
    for obj in ([objects[0], local] if include_core else [local]):
        undefined = {line.split()[-1] for line in subprocess.check_output(
            ['nm', '-u', str(obj)], text=True).splitlines() if line.split()}
        if any(name.startswith('s3v_') for name in undefined):
            raise ValueError(('unresolved original template service', obj, undefined))
        if target:
            allowed = core_names | {'memcpy', 'memset', 'memcmp', '__stack_chk_guard', '__stack_chk_fail',
                                    'dri1_queue_seen', 'dri1_queue_sleep'}
            if not include_core:
                # Explicit core entry names, not arbitrary prefix imports.
                allowed |= {'dri1_dma_live', 'dri1_dma_fault', 'dri1_dma_open',
                            'dri1_dma_begin', 'dri1_dma_close', 'dri1_dma_quiesce',
                            'dri1_dma_submission_begin', 'dri1_dma_submission_end',
                            'dri1_dma_grant', 'dri1_dma_prepare', 'dri1_dma_prepare_sarea',
                            'dri1_dma_complete', 'dri1_dma_fifo', 'dri1_dma_delay',
                            'dri1_dma_read', 'dri1_dma_write', 'dri1_dma_sleep',
                            'dri1_dma_idle', 'dri1_dma_revoke', 'dri1_dma_reclaim'}
            if undefined - allowed:
                raise ValueError(('unexpected canonical DMA import', obj, undefined - allowed))
    return (objects[0], local) if include_core else (local,)
