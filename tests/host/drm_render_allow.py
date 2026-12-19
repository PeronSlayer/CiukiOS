#!/usr/bin/env python3
"""fx-drmrender: the render-node permission of Linux v6.1.100, generated from
the upstream ioctl tables into tests/host/drm_render_allow.h.

Linux v6.1.100 drivers/gpu/drm/drm_ioctl.c drm_ioctl() refuses a request
whose type is not 'd' (-ENOTTY), whose number has no table entry or no
handler (-EINVAL), and then asks drm_ioctl_permit(): ROOT_ONLY needs
CAP_SYS_ADMIN, AUTH is waived for a render client, MASTER needs the current
master (a render file never is one) and a render client needs
DRM_RENDER_ALLOW (-EACCES otherwise). The tables read here:

  core     third_party/linux-drm-6.1.100/drivers/gpu/drm/drm_ioctl.c drm_ioctls[]
           (numbers: include/uapi/drm/drm.h)
  radeon   third_party/linux-radeon-6.1.100/drivers/gpu/drm/radeon/radeon_drv.c
           radeon_ioctls_kms[] (include/uapi/drm/radeon_drm.h)
  nouveau  third_party/linux-nouveau-6.1.100/drivers/gpu/drm/nouveau/nouveau_drm.c
           nouveau_ioctls[] (include/uapi/drm/nouveau_drm.h)
  vmwgfx   third_party/linux-vmwgfx-6.1.100/drivers/gpu/drm/vmwgfx/vmwgfx_drv.c
           vmw_ioctls[] (include/uapi/drm/vmwgfx_drm.h), with vmw_generic_ioctl's
           override: VMW_UPDATE_LAYOUT needs the master or CAP_SYS_ADMIN
  i915     the kernel port's table src/kernel/drivers/video/intel2d/i915/device.c
           i915_ioctls[] (numbers: third_party/linux-i915-6.1.100/include/uapi/
           drm/i915_drm.h). The tree vendors no i915_driver.c; the port's
           flags equal upstream linux-6.1 drivers/gpu/drm/i915/i915_driver.c
           i915_ioctls[] entry for entry (compared when the release tree is
           present under build/downloads, see compare_i915()).

A driver's file_operations may route a request before drm_ioctl(): nouveau's
unlocked_ioctl nouveau_drm_ioctl (nouveau_drm.c 1213-1216) sends
DRM_NOUVEAU_NVIF to usif_ioctl for every file, render files included, with
no table entry or permission check (FOPS below, flag DRA_FOPS).

Usage: drm_render_allow.py [--check]  (--check: compare with the committed
header and fail on a difference)."""
from pathlib import Path
import re
import sys

ROOT = Path(__file__).resolve().parents[2]
HEADER = ROOT / 'tests/host/drm_render_allow.h'
DRM = ROOT / 'third_party/linux-drm-6.1.100'
FAMILIES = (
    ('radeon', ROOT / 'third_party/linux-radeon-6.1.100/drivers/gpu/drm/radeon/radeon_drv.c', 'radeon_ioctls_kms',
     ROOT / 'third_party/linux-radeon-6.1.100/include/uapi/drm/radeon_drm.h', 'DRM_'),
    ('nouveau', ROOT / 'third_party/linux-nouveau-6.1.100/drivers/gpu/drm/nouveau/nouveau_drm.c', 'nouveau_ioctls',
     ROOT / 'third_party/linux-nouveau-6.1.100/include/uapi/drm/nouveau_drm.h', 'DRM_'),
    ('vmwgfx', ROOT / 'third_party/linux-vmwgfx-6.1.100/drivers/gpu/drm/vmwgfx/vmwgfx_drv.c', 'vmw_ioctls',
     ROOT / 'third_party/linux-vmwgfx-6.1.100/include/uapi/drm/vmwgfx_drm.h', 'DRM_'),
    ('i915', ROOT / 'src/kernel/drivers/video/intel2d/i915/device.c', 'i915_ioctls',
     ROOT / 'third_party/linux-i915-6.1.100/include/uapi/drm/i915_drm.h', 'DRM_'),
)
I915_RELEASE = ROOT / 'build/downloads/batch2/src/linux-6.1/drivers/gpu/drm/i915/i915_driver.c'
# vmw_generic_ioctl (vmwgfx_drv.c 1256-1260): the table says DRM_RENDER_ALLOW,
# the wrapper refuses a file that is neither the master nor CAP_SYS_ADMIN.
OVERRIDES = {('vmwgfx', 'VMW_UPDATE_LAYOUT'): 'DRM_MASTER'}
DRM_COMMAND_BASE = 0x40
# Requests the driver's unlocked_ioctl routes before drm_ioctl(), found in the
# named function as `case DRM_<request>:` followed by the handler's call.
FOPS = {'nouveau': ('nouveau_drm_ioctl', 'NOUVEAU_NVIF', 'usif_ioctl')}
DRA_FOPS = 0x80


def strip_comments(text):
    return re.sub(r'/\*.*?\*/', ' ', re.sub(r'//[^\n]*', ' ', text), flags=re.S)


def table_body(text, name):
    m = re.search(r'\b' + re.escape(name) + r'\s*\[\s*\]\s*=\s*\{', text)
    if not m:
        raise SystemExit(f'drm_render_allow: table {name} not found')
    depth, i = 1, m.end()
    while depth:
        depth += {'{': 1, '}': -1}.get(text[i], 0)
        i += 1
    return text[m.end():i - 1]


def entries(body, macro):
    """(name, flags text) for every DRM_IOCTL_DEF/DRM_IOCTL_DEF_DRV/DRM_LEGACY_IOCTL_DEF, in order."""
    out = []
    for m in re.finditer(r'\b(DRM_IOCTL_DEF_DRV|DRM_IOCTL_DEF|DRM_LEGACY_IOCTL_DEF)\s*\(', body):
        depth, i = 1, m.end()
        while depth:
            depth += {'(': 1, ')': -1}.get(body[i], 0)
            i += 1
        args = [a.strip() for a in body[m.end():i - 1].split(',')]
        if len(args) != 3:
            raise SystemExit(f'drm_render_allow: unexpected entry {args}')
        out.append((args[0], args[2]))
    if not out:
        raise SystemExit(f'drm_render_allow: no {macro} entries')
    return out


def flag_values():
    text = (DRM / 'include/drm/drm_ioctl.h').read_text()
    values = {}
    for name in ('DRM_AUTH', 'DRM_MASTER', 'DRM_ROOT_ONLY', 'DRM_UNLOCKED', 'DRM_RENDER_ALLOW'):
        m = re.search(r'\b' + name + r'\s*=\s*BIT\((\d+)\)', text)
        values[name] = 1 << int(m.group(1))
    return values


def flags_of(text, values):
    text = text.strip()
    if text == '0':
        return 0
    v = 0
    for part in text.split('|'):
        v |= values[part.strip()]
    return v


def numbers(header, prefix):
    out, alias = {}, {}
    text = header.read_text()
    for m in re.finditer(r'#define\s+' + prefix + r'(\w+)\s+(0x[0-9a-fA-F]+|\d+)\b', text):
        out[m.group(1)] = int(m.group(2), 0)
    # i915_drm.h: DRM_I915_GEM_EXECBUFFER2_WR DRM_I915_GEM_EXECBUFFER2 and the like.
    for m in re.finditer(r'#define\s+' + prefix + r'(\w+)\s+' + prefix + r'(\w+)\s*$', text, flags=re.M):
        alias[m.group(1)] = m.group(2)
    for name, target in alias.items():
        if name not in out and target in out:
            out[name] = out[target]
    return out


def core_numbers():
    out = {}
    text = (DRM / 'include/uapi/drm/drm.h').read_text()
    for m in re.finditer(r'#define\s+(DRM_IOCTL_\w+)\s+DRM_IO\w*\s*\(\s*(0x[0-9a-fA-F]+|\d+)\s*[,)]', text):
        out[m.group(1)] = int(m.group(2), 0)
    return out


def core_table(values):
    text = strip_comments((DRM / 'drivers/gpu/drm/drm_ioctl.c').read_text())
    nums = core_numbers()
    table = {}
    for name, flags in entries(table_body(text, 'drm_ioctls'), 'DRM_IOCTL_DEF'):
        table[nums[name]] = (name, flags_of(flags, values))
    return table


# Where a family defines DRM_IOCTL_<name> outside its uapi header.
EXTRA = {'nouveau': (ROOT / 'third_party/linux-nouveau-6.1.100/drivers/gpu/drm/nouveau/nouveau_abi16.h',)}


def driver_index(family, name, texts, nums):
    """DRM_IOCTL_DEF_DRV's index: DRM_IOCTL_NR(DRM_IOCTL_<name>) - DRM_COMMAND_BASE
    (include/drm/drm_ioctl.h), with DRM_IOCTL_<name> =
    DRM_IO*(DRM_COMMAND_BASE + DRM_<request>, ...) wherever the family defines it."""
    for text in texts:
        m = re.search(r'#define\s+DRM_IOCTL_' + re.escape(name) + r'\s+(?:\\\s*)?DRM_IO\w*\s*\(\s*DRM_COMMAND_BASE\s*\+\s*DRM_(\w+)',
                      text)
        if m:
            return nums[m.group(1)]
    raise SystemExit(f'drm_render_allow: {family} DRM_IOCTL_{name} not found')


def driver_table(family, source, array, header, prefix, values):
    raw = source.read_text()
    text = strip_comments(raw)
    nums = numbers(header, prefix)
    texts = [header.read_text(), raw] + [p.read_text() for p in EXTRA.get(family, ())]
    table = {}
    for name, flags in entries(table_body(text, array), 'DRM_IOCTL_DEF_DRV'):
        f = flags_of(flags, values)
        if (family, name) in OVERRIDES:
            f = (f & ~values['DRM_RENDER_ALLOW']) | values[OVERRIDES[(family, name)]]
        index = driver_index(family, name, texts, nums)
        if index in table:
            raise SystemExit(f'drm_render_allow: {family} index {index} twice')
        table[index] = (name, f)
    if family in FOPS:
        function, request, handler = FOPS[family]
        body = re.search(r'\n' + function + r'\s*\([^)]*\)\s*\{(.*?)\n\}', text, flags=re.S)
        if not body or not re.search(r'case\s+DRM_' + request + r'\s*:\s*ret\s*=\s*' + handler + r'\s*\(',
                                     body.group(1)):
            raise SystemExit(f'drm_render_allow: {family} {function} no longer routes DRM_{request} to {handler}')
        index = nums[request]
        if index in table:
            raise SystemExit(f'drm_render_allow: {family} {request} also in the table')
        table[index] = (request, DRA_FOPS)
    return table


def compare_i915(values):
    """The port's i915_ioctls[] flags against the release's, when present."""
    if not I915_RELEASE.is_file():
        return 'not compared (release tree absent)'
    port = driver_table('i915', FAMILIES[3][1], 'i915_ioctls', FAMILIES[3][3], 'DRM_', values)
    release = driver_table('i915', I915_RELEASE, 'i915_ioctls', FAMILIES[3][3], 'DRM_', values)
    if port != release:
        raise SystemExit('drm_render_allow: the port i915_ioctls[] differs from linux-6.1 i915_driver.c')
    return f'equal to linux-6.1 i915_driver.c ({len(port)} entries)'


def render(values):
    lines = ['/* SPDX-License-Identifier: GPL-2.0-only',
             ' * Generated by tests/host/drm_render_allow.py from the Linux v6.1.100 ioctl tables',
             ' * (see that script); do not edit. fx-drmrender: what a render-node file may',
             ' * issue (drm_ioctl.c drm_ioctl + drm_ioctl_permit), for the host fakes that',
             ' * stand for the kernel under a capability (read_only) screen. */',
             '#ifndef DRM_RENDER_ALLOW_H', '#define DRM_RENDER_ALLOW_H', '#include <errno.h>', '#include <stdint.h>', '']
    for name in ('DRM_AUTH', 'DRM_MASTER', 'DRM_ROOT_ONLY', 'DRM_UNLOCKED', 'DRM_RENDER_ALLOW'):
        lines.append(f'#define DRA_{name[4:]} 0x{values[name]:02x}u   /* include/drm/drm_ioctl.h {name} */')
    assert not any(values[name] & DRA_FOPS for name in values)
    lines.append(f'#define DRA_FOPS 0x{DRA_FOPS:02x}u   /* routed by the driver\'s unlocked_ioctl before drm_ioctl() */')
    lines += ['struct dra_entry { uint8_t present, flags; const char *name; };',
              'struct dra_table { const char *family; const struct dra_entry *entry; unsigned count; };', '']

    def emit(var, table):
        count = max(table) + 1
        lines.append(f'static const struct dra_entry {var}[{count}] = {{')
        for i in sorted(table):
            name, f = table[i]
            lines.append(f'    [0x{i:02x}] = {{1, 0x{f:02x}, "{name}"}},')
        lines.append('};')
        return count

    core = core_table(values)
    n = emit('dra_core', core)
    lines.append(f'static const struct dra_table dra_core_table = {{"core", dra_core, {n}u}};')
    for family, source, array, header, prefix in FAMILIES:
        n = emit('dra_' + family, driver_table(family, source, array, header, prefix, values))
        lines.append(f'static const struct dra_table dra_{family}_table = {{"{family}", dra_{family}, {n}u}};')
    lines += ['',
              '/* Linux v6.1.100 drm_ioctl() then drm_ioctl_permit() for a render-node file',
              ' * (drm_is_render_client: never the master, no CAP_SYS_ADMIN here): 0 when',
              ' * the request reaches its handler, -ENOTTY for a type other than \'d\', -EINVAL',
              ' * without a table entry, -EACCES when the permission refuses it; a request',
              ' * the driver\'s file_operations route first (DRA_FOPS) reaches its handler. The',
              " * CiukiOS private requests (abi.h, type 'C', never drm_ioctl's): MAP and",
              ' * UNMAP are the file\'s own mappings, PRESENT is the lease holder\'s',
              ' * (adapter.c ld_private: -EACCES for a render client); others -ENOTTY. */',
              'static inline int dra_render_permit(const struct dra_table *driver, unsigned long request)',
              '{',
              '    unsigned type = (unsigned)(request >> 8) & 0xffu, nr = (unsigned)request & 0xffu;',
              "    if (type == 'C') return nr == 1 || nr == 2 ? 0 : nr == 3 ? -EACCES : -ENOTTY;",
              "    if (type != 'd') return -ENOTTY;",
              f'    const struct dra_table *t = nr >= 0x{DRM_COMMAND_BASE:02x}u && nr < 0xa0u ? driver : &dra_core_table;',
              f'    unsigned index = t == driver ? nr - 0x{DRM_COMMAND_BASE:02x}u : nr;',
              '    if (!t || index >= t->count || !t->entry[index].present) return -EINVAL;',
              '    uint8_t f = t->entry[index].flags;',
              '    if (f & DRA_FOPS) return 0;',
              '    if ((f & DRA_ROOT_ONLY) || (f & DRA_MASTER) || !(f & DRA_RENDER_ALLOW)) return -EACCES;',
              '    return 0;',
              '}',
              '#endif', '']
    return '\n'.join(lines)


def main():
    values = flag_values()
    note = compare_i915(values)
    text = render(values)
    if '--check' in sys.argv:
        if not HEADER.is_file() or HEADER.read_text() != text:
            raise SystemExit('drm_render_allow: tests/host/drm_render_allow.h differs from the upstream tables')
        print(f'drm_render_allow.h matches the upstream tables; i915 port table {note} PASS')
        return
    HEADER.write_text(text)
    print(f'wrote {HEADER.relative_to(ROOT)}; i915 port table {note}')


if __name__ == '__main__':
    main()
