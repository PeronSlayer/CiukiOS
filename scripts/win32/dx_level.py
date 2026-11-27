"""fx-inst-dxredist: the DirectX level of this build, read from its one definition.

sdk/win32/include/w32/dxlevel.h is the single source (C code includes it).
The build scripts that must spell the same level (the version resource of the
authored DSETUP.DLL, the registry facts' tests) read the macros from there.
"""
# SPDX-License-Identifier: LGPL-2.1-or-later
from pathlib import Path
import re

HEADER = Path(__file__).resolve().parents[2] / 'sdk/win32/include/w32/dxlevel.h'


def level():
    text = HEADER.read_text()
    values = {}
    for name in ('MAJOR', 'MINOR', 'BUILD', 'REVISION'):
        values[name.lower()] = int(re.search(r'#define W32_DX_VERSION_%s (\d+)u' % name, text).group(1))
    values['installed'] = int(re.search(r'#define W32_DX_INSTALLED_LEVEL (\d+)u', text).group(1))
    values['string'] = re.search(r'#define W32_DX_VERSION_STRING "([^"]+)"', text).group(1)
    return values


def file_version():
    v = level()
    return '%d,%d,%d,%d' % (v['major'], v['minor'], v['build'], v['revision'])
