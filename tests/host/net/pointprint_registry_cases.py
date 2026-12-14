"""Independent oracle for the Windows 9x printer registry projection.

Value names, types and order follow Wine 10.0 (tag wine-10.0, b073859675060c9211fcbccfd90e4e87520dc2c2):
dlls/localspl/provider.c fpAddPrinterDriverEx (the driver key: Version, Driver, Data File, Configuration File,
Help File, Dependent Files, Monitor, Datatype, Previous Names, Print Processor) and dlls/winspool.drv/info.c
AddPrinterW (the printer key, alphabetical, then Default DevMode). Windows 9x has no Version-N subkey: the driver key
is Environments\\Windows 4.0\\Drivers\\<name> (Wine documentation/psdrv.reg, the Windows 4.0 sample; MS-RPRN 2.2.1.5.2
driver version 0 is the Windows 95/98/Me driver; continuation 17 decision 1). The broker never writes Monitors or
Providers (user-security-kernel.md Point and Print exception). This file is the only description of the expected
bytes: it never reads the C sources.
"""
import hashlib
import struct

DRIVERS = r'System\CurrentControlSet\Control\Print\Environments\Windows 4.0\Drivers'
PRINTERS = r'System\CurrentControlSet\Control\Print\Printers'
SZ, BINARY, DWORD, MULTI = 1, 3, 4, 7


def sz(s):
    return (SZ, s.encode('ascii') + b'\0')


def dword(n):
    return (DWORD, struct.pack('<I', n))


def multi(names):
    return (MULTI, b''.join(n.encode('ascii') + b'\0' for n in names) + b'\0')


def driver(m):
    deps = [f for f in m['files'] if f.lower() not in {x.lower() for x in (m['driver'], m['data'], m['config'], m['help']) if x}]
    return DRIVERS + '\\' + m['model'], [
        ('Version', dword(0)), ('Driver', sz(m['driver'])), ('Data File', sz(m['data'])),
        ('Configuration File', sz(m['config'])), ('Help File', sz(m['help'])), ('Dependent Files', multi(deps)),
        ('Monitor', sz(m['monitor'])), ('Datatype', sz(m['datatype'])), ('Previous Names', (MULTI, b'\0')),
        ('Print Processor', sz('winprint'))]


def printer(p):
    values = [
        ('Attributes', dword(p.get('attributes') or 1)), ('Datatype', sz(p.get('datatype') or 'RAW')),
        ('Default Priority', dword(p.get('default_priority', 0))), ('Description', sz(p.get('comment', ''))),
        ('dnsTimeout', dword(0)), ('Location', sz(p.get('location', ''))), ('Name', sz(p['name'])),
        ('Parameters', sz(p.get('parameters', ''))), ('Port', sz(p['port'])),
        ('Print Processor', sz(p.get('print_processor') or 'winprint')), ('Printer Driver', sz(p['driver'])),
        ('Priority', dword(p.get('priority') or 1)), ('Separator File', sz(p.get('separator', ''))),
        ('Share Name', sz(p.get('share', ''))), ('StartTime', dword(p.get('start_time', 0))),
        ('Status', dword(p.get('status', 0))), ('txTimeout', dword(0)), ('UntilTime', dword(p.get('until_time', 0)))]
    if p.get('devmode'):
        values.append(('Default DevMode', (BINARY, p['devmode'])))
    return PRINTERS + '\\' + p['name'], values


def digest(path, values):
    h = hashlib.sha256()
    h.update(b'CiukiOS Point and Print registry key 1')
    h.update(struct.pack('<I', len(path)) + path.encode('ascii'))
    h.update(struct.pack('<I', len(values)))
    for name, (kind, data) in values:
        h.update(struct.pack('<I', len(name)) + name.encode('ascii'))
        h.update(struct.pack('<II', kind, len(data)) + data)
    return h.hexdigest()


def dump(path, values):
    out = [f'KEY {path}']
    out += [f'VALUE {name}|{kind}|{data.hex()}' for name, (kind, data) in values]
    out.append('DIGEST ' + digest(path, values))
    return '\n'.join(out) + '\n'


def expected():
    base = {'driver': 'unidrv.dll', 'data': 'hplj4.drv', 'config': 'hplj4.drv'}
    full = ['unidrv.dll', 'hplj4.drv', 'unidrv.hlp', 'iconlib.dll', 'ttfonts.dat', 'fonts.fot']
    cases = [
        dict(base, model='HP LaserJet 4', help='unidrv.hlp', monitor='', datatype='RAW', files=full),
        dict(base, model='HP LaserJet 4', help='', monitor='', datatype='RAW', files=['unidrv.dll', 'hplj4.drv', 'iconlib.dll']),
        dict(base, model='HP LaserJet 4 Plus', help='unidrv.hlp', monitor='hpljmon.dll', datatype='EMF', files=full)]
    text = ''
    for i, m in enumerate(cases):
        text += f'DRIVER {i} 0\n' + dump(*driver(m))
    p0 = dict(name='Laser on SERVER', share='LASER', port=r'\\SERVER\LASER', driver='HP LaserJet 4', comment='Hallway')
    text += 'PRINTER 0 0\n' + dump(*printer(p0))
    p1 = dict(p0, datatype='EMF', print_processor='hpproc', location='Floor 1', parameters='-x', separator='sep.sep',
              attributes=0x8 | 0x40, priority=5, default_priority=3, start_time=60, until_time=1200, status=1,
              devmode=bytes(range(1, 9)))
    text += 'PRINTER 1 0\n' + dump(*printer(p1))
    text += 'WININI hplj4,\\\\SERVER\\LASER|hplj4,\\\\SERVER\\LASER,15,45\n'
    return text


def registry_cases(test, binary):
    import subprocess
    result = subprocess.run([str(binary)], capture_output=True, text=True)
    test.assertEqual(result.returncode, 0, result.stderr)
    test.assertEqual(result.stdout, expected())
