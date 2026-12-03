"""Authored period-style INF cases; no Microsoft or vendor payloads.

The expectations are written independently of the C parser. These exercise
source planning, never package signing, installation or a vendor printer DDI.
"""
# SPDX-License-Identifier: MIT
import errno
import hashlib
import struct
from pathlib import Path
import subprocess
import tempfile

BASE = b'''[Version]
Signature="$Chicago$"
Class=Printer
Provider=%Maker%
[Manufacturer]
%Maker%=Models
[Models]
%Printer%=MODEL.DRV,LPTENUM\\Authored
[MODEL.DRV]
CopyFiles=Driver.Files, @EXTRA.DAT
DataSection=UNI_DATA
[UNI_DATA]
DriverFile=UNIDRV.DLL
ConfigFile=UNIDRV.DLL
HelpFile=UNIHELP.HLP
[Driver.Files]
UNIDRV.DLL
MODEL.DRV
UNIHELP.HLP
unidrv.dll
[DestinationDirs]
DefaultDestDir=11
[SourceDisksFiles]
UNIDRV.DLL=1
MODEL.DRV=1
UNIHELP.HLP=1
EXTRA.DAT=1
[SourceDisksNames]
1=%Disk%,,,
[Strings]
Maker="Authored Manufacturer"
Printer="Authored Laser Printer"
Disk="Media, disk; one"
'''


def inf_cases(test, binary):
    count = 0

    def run(text=BASE, expected=0, *, layout=None, meta=0, model='Authored Laser Printer', copy=False):
        nonlocal count
        count += 1
        with tempfile.TemporaryDirectory(prefix='pointprint-inf-') as tmp:
            tmp = Path(tmp)
            inf = tmp / 'printer.inf'
            inf.write_bytes(text)
            layout_path = '-'
            if layout is not None:
                layout_path = tmp / 'layout.inf'
                layout_path.write_bytes(layout)
            command = [str(binary), str(inf), str(layout_path), model, str(-expected), str(-meta), str(tmp) if copy else '-']
            result = subprocess.run(command, text=True, capture_output=True, timeout=30)
            test.assertEqual(result.returncode, 0, f'case {count}: {result.stderr}')
            if expected:
                test.assertEqual(result.stdout, '')
                return ''
            test.assertIn('INF ' + hashlib.sha256(text).hexdigest() + '\n', result.stdout)
            test.assertIn('LAYOUT ' + (hashlib.sha256(layout).hexdigest() if layout is not None else '0' * 64) + '\n', result.stdout)
            if copy:
                stage = Path(next(s[6:] for s in result.stdout.splitlines() if s.startswith('STAGE ')))
                names = {s[5:].split('|')[0] for s in result.stdout.splitlines() if s.startswith('FILE ')}
                test.assertEqual({p.name for p in stage.iterdir()}, names | {'manifest.pp'})
                for name in names:
                    test.assertEqual((stage / name).read_bytes(), f'AUTHORED:{name}\n'.encode())
                test.assertTrue((stage / 'manifest.pp').read_bytes().startswith(b'PPST\1\0\0\0'))
            return result.stdout

    result = run(copy=True)
    for field in ('MODEL Authored Laser Printer', 'SECTION MODEL.DRV', 'DRIVER unidrv.dll',
                  'DATA model.drv', 'CONFIG unidrv.dll', 'HELP unihelp.hlp', 'TYPE RAW', 'COUNT 4',
                  'FILE unidrv.dll|unidrv.dll||1|0|0|Media, disk; one|'):
        test.assertIn(field + '\n', result)
    # Period format identifiers; this is deliberately not a signing verdict.
    run(BASE.replace(b'$Chicago$', b'$Windows 95$'))
    run(BASE.replace(b'\n', b'\r\n'))
    run(BASE.replace(b'Class=Printer', b'cLaSs = "pRiNtEr" ; comment'))
    run(BASE.replace(b'CopyFiles=Driver.Files, @EXTRA.DAT', b'CopyFiles=Driver.Files,\\\n @EXTRA.DAT'))
    run(BASE.replace(b'Printer="Authored Laser Printer"', b'Printer=%Name%\nName="Authored Laser Printer"'))
    run(BASE.replace(b'Disk="Media, disk; one"', b'Disk="Media 100%%, ""disk"""'))
    run(BASE.replace(b'%Printer%=MODEL.DRV,LPTENUM\\Authored',
                     b'%Printer%=MODEL.DRV,LPTENUM\\Authored\n%Printer%=MODEL.DRV,OTHER_ID'))
    run(BASE.replace(b'ConfigFile=UNIDRV.DLL\n', b''))
    run(BASE.replace(b'CopyFiles=Driver.Files, @EXTRA.DAT', b'CopyFiles=Driver.Files, @EXTRA.DAT, @EXTRA.DAT'))
    # Source media mapping preserves renames, disk ordinal, relative subpaths,
    # description and tag. The flat SMB adapter must refuse these media plans.
    moved = BASE.replace(b'MODEL.DRV\nUNIHELP.HLP', b'MODEL.DRV,MODEL.SRC,,2\nUNIHELP.HLP')
    moved = moved.replace(b'MODEL.DRV=1', b'MODEL.SRC=2,drivers,123')
    moved += b'\n[Unused]\nIgnored=DoesNotExecute\n'
    moved = moved.replace(b'1=%Disk%,,,', b'1=%Disk%,,,\n2="Disk two",DISK2.CAB,0,media')
    result = run(moved, meta=errno.EOPNOTSUPP)
    test.assertIn('FILE model.drv|model.src|media\\drivers|2|2|123|Disk two|disk2.cab\n', result)
    test.assertIn('DISK 2|media\n', result)
    source_start = BASE.index(b'[SourceDisksFiles]')
    source_end = BASE.index(b'[Strings]')
    layout = BASE[source_start:source_end] + b'[Strings]\nDisk="Layout media"\n'
    with_layout = BASE[:source_start] + BASE[source_end:]
    with_layout = with_layout.replace(b'Class=Printer', b'Class=Printer\nLayoutFile=LAYOUT.INF')
    run(with_layout, layout=layout, copy=True)
    run(with_layout, errno.ENOENT)
    run(with_layout.replace(b'LAYOUT.INF', b'OTHER.INF'), errno.EINVAL, layout=layout)
    run(BASE, errno.EINVAL, layout=layout)
    # Embedded INF entries take precedence over the supplied layout only for
    # the same file, retaining the matching disk description document.
    # Plan disk table: referenced disks plus every other cabinet disk (INF before
    # layout); an unreferenced non-cabinet or malformed entry is not in the plan.
    tabled = BASE.replace(b'1=%Disk%,,,', b'1=%Disk%,,,\n2="Disk two",DRIVERS2.CAB,0,media\n'
                          b'3="Floppy three",DISK3.TAG,,three\n4="Bad cab",BAD\\NAME.CAB,,x\n'
                          b'5="Other cab",DRIVERS5.CAB,,"a\\b"')
    result = run(tabled)
    test.assertIn('TABLE 3\n', result)
    test.assertIn('DISKENT 1|Media, disk; one|||\n', result)
    test.assertIn('DISKENT 2|Disk two|drivers2.cab|media|media\\drivers2.cab\n', result)
    test.assertIn('DISKENT 5|Other cab|drivers5.cab|a\\b|a\\b\\drivers5.cab\n', result)
    test.assertNotIn('DISKENT 3', result)
    test.assertIn('TABLE 1\nDISKENT 1|Media, disk; one|||\n', run(BASE))
    layout_tab = layout.replace(b'1=%Disk%,,,', b'1=%Disk%,,,\n2="Layout two",OTHER.CAB\n6="Layout cab",L.CAB,,lay')
    inf_tab = with_layout.replace(b'[Strings]', b'[SourceDisksNames]\n2="Disk two",DRIVERS2.CAB,0,media\n[Strings]')
    result = run(inf_tab, layout=layout_tab)
    test.assertIn('TABLE 3\n', result)
    test.assertIn('DISKENT 1|Layout media|||\n', result)
    test.assertIn('DISKENT 2|Disk two|drivers2.cab|media|media\\drivers2.cab\n', result)
    test.assertIn('DISKENT 6|Layout cab|l.cab|lay|lay\\l.cab\n', result)
    test.assertNotIn('Layout two', result)
    # The disk table has no bound of its own (SetupAPI has none): it grows with the INF, whose line bound is the limit.
    for total, expected in ((64, 0), (65, 0), (200, 0), (1500, 0), (2100, errno.E2BIG)):
        names = b''.join(f'{i}="d{i}",D{i}.CAB\n'.encode() for i in range(2, total + 1))
        result = run(BASE.replace(b'1=%Disk%,,,', b'1=%Disk%,,,\n' + names), expected)
        if not expected:
            test.assertIn(f'TABLE {total}\n', result)
            test.assertIn(f'DISKENT {total}|d{total}|d{total}.cab||d{total}.cab\n', result)
    with_local = with_layout.replace(b'[Strings]', b'[SourceDisksFiles]\nEXTRA.DAT=3\n[SourceDisksNames]\n3="Local media"\n[Strings]')
    test.assertIn('FILE extra.dat|extra.dat||3|0|0|Local media|\n', run(with_local, layout=layout))
    run(with_local.replace(b'EXTRA.DAT=3', b'EXTRA.DAT=%Missing%'), errno.EINVAL, layout=layout)
    run(BASE.replace(b'DefaultDestDir=11', b'DefaultDestDir=11\nDriver.Files=%Missing%'), errno.EINVAL)
    run(BASE.replace(b'Class=Printer', b'Class=Printer\nCatalogFile=%Missing%'), errno.EINVAL)
    run(BASE.replace(b'1=%Disk%,,,', b'1=%Missing%,,,'), errno.EINVAL)
    run(with_layout, errno.E2BIG, layout=layout + b';' + b'x' * 65500)
    catalog = BASE.replace(b'Class=Printer', b'Class=Printer\nCatalogFile=PACKAGE.CAT')
    catalog = catalog.replace(b'[SourceDisksFiles]', b'[SourceDisksFiles]\nPACKAGE.CAT=1')
    test.assertIn('CAT package.cat\nCOUNT 5\n', run(catalog, copy=True))
    # PostScript-shaped source selection still contains authored strings only.
    ps = BASE.replace(b'MODEL.DRV', b'AUTHORED.PPD').replace(b'UNIDRV.DLL', b'PSCRIPT.DRV').replace(b'unidrv.dll', b'PSCRIPT.DRV')
    test.assertIn('DATA authored.ppd\n', run(ps, copy=True))
    failures = [
        (BASE, errno.ENOENT, 'Different Model'),
        (BASE.replace(b'$Chicago$', b'$Windows NT$'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'Class=Printer', b'Class=System'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'%Maker%=Models', b'%Maker%=Models,NTx86'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'%Printer%=MODEL.DRV,LPTENUM\\Authored', b'%Printer%=MODEL.DRV\n%Printer%=OTHER.DRV'), errno.EEXIST, None),
        (BASE.replace(b'[Models]', b'[Models]\n[models]'), errno.EEXIST, None),
        (BASE.replace(b'Class=Printer', b'Class=Printer\nClass=Printer'), errno.EEXIST, None),
        (BASE.replace(b'CopyFiles=', b'Execute='), errno.EOPNOTSUPP, None),
        (BASE.replace(b'DataSection=UNI_DATA', b'Include=ntprint.inf'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'DataSection=UNI_DATA', b'Needs=UNIDRV_DATA'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'DataSection=UNI_DATA', b'DataSection=MODEL.DRV'), errno.EINVAL, None),
        (BASE.replace(b'ConfigFile=UNIDRV.DLL', b'ConfigFile=MISSING.DLL'), errno.ENOENT, None),
        (BASE.replace(b'DataSection=UNI_DATA', b'DataSection=MISSING'), errno.ENOENT, None),
        (BASE.replace(b'DataSection=UNI_DATA', b'DataSection=UNI_DATA\nDriverFile=DIFFERENT.DLL'), errno.EEXIST, None),
        (BASE.replace(b'Disk="Media, disk; one"', b'Disk=%Disk%'), errno.EINVAL, None),
        (BASE.replace(b'Printer="Authored Laser Printer"', b'Printer=%Absent%'), errno.ENOENT, None),
        (BASE.replace(b'Disk="Media, disk; one"', b'Disk="Unclosed'), errno.EINVAL, None),
        (BASE.replace(b'Disk="Media, disk; one"', b'Disk="one"\nDisk="two"'), errno.EEXIST, None),
        (BASE.replace(b'DefaultDestDir=11', b'DefaultDestDir=66000'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'DefaultDestDir=11', b'DefaultDestDir=11,\\..'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=1,..\\escape'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=1,C:\\escape'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=1,\\server\\share'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=1,alias~1'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=1,"dir\\"'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=999'), errno.ENOENT, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=0'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=0x100000000'), errno.EINVAL, None),
        (BASE.replace(b'MODEL.DRV=1', b'MODEL.DRV=1,,8388609'), errno.EFBIG, None),
        (BASE.replace(b'UNIDRV.DLL=1\n', b''), errno.ENOENT, None),
        (BASE.replace(b'UNIDRV.DLL=1', b'UNIDRV.DLL=1\nunidrv.dll=1'), errno.EEXIST, None),
        (BASE.replace(b'UNIDRV.DLL\nMODEL.DRV', b'UNIDRV.DLL,,,16\nMODEL.DRV'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'unidrv.dll\n[DestinationDirs]', b'unidrv.dll,OTHER.DLL\n[DestinationDirs]'), errno.EEXIST, None),
        (BASE.replace(b'@EXTRA.DAT', b'@..\\EXTRA.DAT'), errno.EINVAL, None),
        (BASE.replace(b'@EXTRA.DAT', b'@C:\\EXTRA.DAT'), errno.EINVAL, None),
        (BASE.replace(b'@EXTRA.DAT', b'@NUL.DAT'), errno.EINVAL, None),
        (BASE.replace(b'@EXTRA.DAT', b'@kernel32.dll'), errno.EACCES, None),
        (BASE.replace(b'Provider=%Maker%', b'Provider=%Maker%\nRunOnce=evil.exe'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'DriverFile=UNIDRV.DLL', b'CopyFiles=Driver.Files\nDriverFile=UNIDRV.DLL'), errno.EOPNOTSUPP, None),
        (BASE.replace(b'Class=Printer', b'Class=Printer\0evil'), errno.EINVAL, None),
        (BASE + b'\xff', errno.EILSEQ, None),
        (BASE + b'\n' + b'x' * 1024, errno.E2BIG, None),
        (BASE + b'\nBad=\\', errno.EINVAL, None),
        (BASE + b'\n[TooMany]\n' + b'Key=value\n' * 2048, errno.E2BIG, None),
        (BASE + b'\n' + b'\n'.join(f'[S{i}]'.encode() for i in range(256)), errno.E2BIG, None),
        (BASE + b';' + b'x' * 65536, errno.E2BIG, None),
    ]
    for value, expected, model in failures:
        with test.subTest(inf_case=count + 1, expected=expected):
            run(value, expected, model=model or 'Authored Laser Printer')
    for directive in ('DelReg=Settings', 'UpdateInis=Settings',
                      'VendorSetup=setup.dll,Entry', 'LanguageMonitor=monitor',
                      'PortMonitor=monitor.dll', 'PrintProcessor=custom', 'RunOnce=evil.exe'):
        run(BASE.replace(b'DataSection=UNI_DATA', b'DataSection=UNI_DATA\n' + directive.encode()), errno.EOPNOTSUPP)
    # HKR is a typed, inert relative-root plan, never a host registry write.
    # Expected records and digest bytes are independent of the C encoder.
    def registry(rows, expected=0, *, records=(), refs=b'Settings', suffix=b''):
        value = BASE.replace(b'DataSection=UNI_DATA', b'DataSection=UNI_DATA\nAddReg=' + refs)
        value += b'\n[Settings]\n' + rows + suffix
        result = run(value, expected, meta=errno.EOPNOTSUPP if records else 0)
        if not expected:
            digest = b'CiukiOS Point and Print registry plan 1' + struct.pack('<I', len(records))
            for key, name, kind, flags, data in records:
                for text in (key, name):
                    encoded = text.encode('ascii')
                    digest += struct.pack('<I', len(encoded)) + encoded
                digest += struct.pack('<III', kind, flags, len(data)) + data
                test.assertIn(f'REG {key}|{name}|{kind}|{flags}|{len(data)}|{data.hex()}\n', result)
            test.assertIn(f'REGISTRY {len(records)} {hashlib.sha256(digest).hexdigest()}\n', result)

    registry(b'HKR,Options,Label,,"Authored, semi; percent %% and ""quotes"""\n',
             records=(('options', 'label', 1, 0, b'Authored, semi; percent % and "quotes"\0'),))
    registry(b'hkr,Options,Count,0x10003,4294967295\n',
             records=(('options', 'count', 4, 0x10003, b'\xff' * 4),))
    registry(b'HKR,,Count,0x10001,0x12345678\n', records=(('', 'count', 4, 0x10001, b'\x78\x56\x34\x12'),))
    registry(b'HKR,,Count,0x10001,78,56,34,12\n', records=(('', 'count', 4, 0x10001, b'\x78\x56\x34\x12'),))
    registry(b'HKR,,Bytes,3,00,0a,10,ff\n', records=(('', 'bytes', 3, 3, b'\0\x0a\x10\xff'),))
    registry(b'HKR,,Bytes,1\n', records=(('', 'bytes', 3, 1, b''),))
    registry(b'HKR,,,0,""\n', records=(('', '', 1, 0, b'\0'),))
    registry(b'HKR,Options\n', records=(('options', '', 0, 16, b''),))
    registry(b'HKR,Options,,0x10\nHKR,Options,,16,,\n', records=(('options', '', 0, 16, b''),))
    registry(b'HKR,Options,,16\nHKR,Options,,,Default\n',
             records=(('options', '', 0, 16, b''), ('options', '', 1, 0, b'Default\0')))
    registry(b'HKR,Options,Label,,%Setting%\n', suffix=b'[StringsExtra]\nIgnored=yes\n', expected=errno.ENOENT)
    registry(b'HKR,Options,Label,,%Maker%\n', records=(('options', 'label', 1, 0, b'Authored Manufacturer\0'),))
    registry(b'HKR,Options,Label,2,First\nHKR,OPTIONS,LABEL,2,First\n',
             refs=b'Settings,Settings', records=(('options', 'label', 1, 2, b'First\0'),))
    registry(b'HKR,,Equal,,"a=b"\n', records=(('', 'equal', 1, 0, b'a=b\0'),))
    registry(b'HKR,Options,Label,,First\nHKR,Options,Count,0x10001,7\n', refs=b'Settings,Other',
             suffix=b'[Other]\nHKR,,Bytes,1,fe,10\n',
             records=(('options', 'label', 1, 0, b'First\0'), ('options', 'count', 4, 0x10001, struct.pack('<I', 7)),
                      ('', 'bytes', 3, 1, b'\xfe\x10')))
    for root in (b'HKLM', b'HKCU', b'HKCR', b'HKU', b'ANY'):
        registry(root + b',Software\\Run,Command,,evil.exe\n', errno.EOPNOTSUPP)
    for flags in (b'4', b'8', b'32', b'0x10000', b'0x20000', b'0x20001', b'0xb0001', b'0x1000', b'0x4000', b'0x10005'):
        registry(b'HKR,,Bad,' + flags + b',1\n', errno.EOPNOTSUPP)
    for rows, expected in (
        (b'HKR\n', errno.EINVAL),
        (b'HKR,\n', errno.EINVAL),
        (b'HKR,,Name,16\n', errno.EINVAL),
        (b'HKR,Options,,16,ignored\n', errno.EOPNOTSUPP),
        (b'HKR,,DWORD,0x10001,4294967296\n', errno.EINVAL),
        (b'HKR,,DWORD,0x10001,-1\n', errno.EINVAL),
        (b'HKR,,DWORD,0x10001\n', errno.EINVAL),
        (b'HKR,,DWORD,0x10001,00,00,00\n', errno.EINVAL),
        (b'HKR,,DWORD,0x10001,00,00,00,00,00\n', errno.EINVAL),
        (b'HKR,,Binary,1,0x10\n', errno.EINVAL),
        (b'HKR,,Binary,1,100\n', errno.EINVAL),
        (b'HKR,,Binary,1,gg\n', errno.EINVAL),
        (b'HKR,,Binary,1,,00\n', errno.EINVAL),
        (b'HKR,,Label,,a,b\n', errno.EINVAL),
        (b'HKR,,Label,0xffffffff,a\n', errno.EOPNOTSUPP),
        (b'HKR,,Label,xyz,a\n', errno.EINVAL),
        (b'HKR,,Label,,a\nHKR,,LABEL,,b\n', errno.EEXIST),
        (b'HKR,,Label,,a\nHKR,,LABEL,2,a\n', errno.EEXIST),
        (b'HKR,,Label,,a\nHKR,,LABEL,1,61\n', errno.EEXIST),
        (b'AddReg=Settings\n', errno.EINVAL),
        (b'HKR,,Label,,a\n[Settings.security]\nD:P\n', errno.EOPNOTSUPP),
        (b'', errno.EINVAL),
    ):
        registry(rows, expected)
    registry(b'HKR,,Label,,a\n', errno.ENOENT, refs=b'Missing')
    registry(b'HKR,,Label,,a\n', errno.ENOENT, refs=b'Settings,Missing')
    for key in ('\\absolute', 'Options\\..\\Run', '.\\Options', 'Options\\', 'Options\\\\Child',
                'Options/Child', 'C:Options', '" Options"', '"Options "', 'Options\\ Child', 'Options\\.\\Child'):
        registry(b'HKR,' + key.encode() + b',Name,,value\n', errno.EINVAL)
    for name in (b'Options\\Child', b'Name/Child', b'C:Name', b'" Name"', b'"Name "'):
        registry(b'HKR,Options,' + name + b',,value\n', errno.EINVAL)
    # Exact accepted count/data boundaries; duplicate references do not charge
    # data again, whereas conflicting records cannot consume unused slots.
    rows = b''.join(f'HKR,,v{i},,value\n'.encode() for i in range(128))
    records = tuple(('', f'v{i}', 1, 0, b'value\0') for i in range(128))
    registry(rows, records=records)
    registry(rows + b'HKR,,v128,,value\n', errno.E2BIG)
    rows = b''.join(f'HKR,,v{i},,"'.encode() + b'a' * 511 + b'"\n' for i in range(32))
    registry(rows, records=tuple(('', f'v{i}', 1, 0, b'a' * 511 + b'\0') for i in range(32)))
    registry(rows + b'HKR,,Extra,,\n', errno.E2BIG)
    registry(b'HKR,,Long,,"' + b'a' * 512 + b'"\n', errno.E2BIG)
    registry(b'HKR,' + b'a' * 256 + b',Name,,value\n', errno.E2BIG)
    registry(b'HKR,,' + b'a' * 128 + b',,value\n', errno.E2BIG)
    # Bound the number of files and the sum of declared expanded sizes. Actual
    # bytes remain the copy engine's authority; a small declaration grants no
    # exemption from its streaming limits.
    for n, expected in ((124, 0), (125, errno.E2BIG)):
        extra = b'\n'.join(f'f{i}.dat'.encode() for i in range(n)) + b'\n'
        media = b'\n'.join(f'f{i}.dat=1'.encode() for i in range(n)) + b'\n'
        value = BASE.replace(b'[DestinationDirs]', extra + b'[DestinationDirs]')
        value = value.replace(b'[SourceDisksNames]', media + b'[SourceDisksNames]')
        run(value, expected)
    over = BASE.replace(b'@EXTRA.DAT', b'@EXTRA.DAT,@more.dat')
    over = over.replace(b'[SourceDisksFiles]', b'[SourceDisksFiles]\nmore.dat=1,,1')
    for name in (b'UNIDRV.DLL', b'MODEL.DRV', b'UNIHELP.HLP', b'EXTRA.DAT'):
        over = over.replace(name+b'=1\n', name+b'=1,,8388608\n')
    run(over, errno.EFBIG)
    # Expansion may fill the shared field buffer exactly. Even trailing empty
    # fields need a NUL byte and must not overwrite its adjacent pointer table.
    run(BASE.replace(b'1=%Disk%,,,', b'1=%x%,,,,,,') + b'x="' + b'a' * 1018 + b'"\n', errno.E2BIG)
    # All original bytes and thousands of deterministic corruptions/prefixes
    # pass through the production resolver under sanitizers in one invocation.
    with tempfile.TemporaryDirectory(prefix='pointprint-inf-fuzz-') as tmp:
        inf = Path(tmp) / 'printer.inf'
        inf.write_bytes(BASE)
        subprocess.run([str(binary), str(inf), '-', 'Authored Laser Printer', 'fuzz', '0', '-'], check=True, timeout=60)
        seed = BASE.replace(b'DataSection=UNI_DATA', b'DataSection=UNI_DATA\nAddReg=Settings')
        seed += (b'[Settings]\nHKR,Options\nHKR,Options,Count,0x10003,7\n'
                 b'HKR,Options,Label,,"Authored, options"\nHKR,,Bytes,1,ff,fe,10,00\n')
        inf.write_bytes(seed)
        subprocess.run([str(binary), str(inf), '-', 'Authored Laser Printer', 'fuzz', '0', '-'], check=True, timeout=60)
    print(f'PASS {count} INF/model/media/copy cases and deterministic malformed-input corpus', flush=True)
