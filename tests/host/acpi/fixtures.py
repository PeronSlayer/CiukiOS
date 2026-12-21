"""Small original AML fixtures, encoded using ACPI §20 PkgLength grammar."""
# SPDX-License-Identifier: GPL-2.0-only
from pathlib import Path
import struct

def pkg(op, body):
    for count in range(1, 5):
        length = len(body) + count
        if length < (64 if count == 1 else 1 << (4 + 8 * (count - 1))):
            enc = bytes([length]) if count == 1 else bytes([((count - 1) << 6) | (length & 15)]) + (length >> 4).to_bytes(count - 1, 'little')
            return op + enc + body
    raise ValueError('fixture too long')

def integer(n):
    if n < 2: return bytes([n])
    if n < 256: return b'\x0a' + bytes([n])
    return b'\x0c' + struct.pack('<I', n)

def string(s): return b'\x0d' + s.encode() + b'\0'
def name(n, value): return b'\x08' + n.encode() + value
def method(n, body): return pkg(b'\x14', n.encode() + b'\x00' + body)
def device(n, body): return pkg(b'\x5b\x82', n.encode() + body)
def scope(n, body): return pkg(b'\x10', n + body)
def buffer(data): return pkg(b'\x11', integer(len(data)) + data)
def package(items): return pkg(b'\x12', bytes([len(items)]) + b''.join(items))

def sdt(sig, body):
    data = bytearray(struct.pack('<4sIBB6s8sI4sI', sig.encode(), 36 + len(body), 2, 0, b'CIUKI ', b'FWTEST  ', 1, b'CIUK', 1) + body)
    data[9] = -sum(data) & 255
    return data

def generate(out):
    out = Path(out)
    crs = b'\x4b\x60\x00\x01\x22\x02\x00\x79\x00'
    base = device('PCI0', name('_HID', string('PNP0A03')) + name('_CID', package([string('PNP0A08'), string('ACME0001')])) +
                  device('KBD0', method('_HID', b'\xa4' + string('PNP0303')) + name('_CRS', buffer(crs))))
    base += device('LID0', name('_HID', string('PNP0C0D')) + method('_LID', b'\xa4\x01') +
                   method('_INI', pkg(b'\xa2', b'\x01\xa3')))  # Must never execute _INI.
    base += device('BAT0', name('_HID', string('PNP0C0A')) + name('_BST', integer(0)))
    base += device('EC00', name('_HID', string('PNP0C09')))
    base = scope(b'\\_SB_', base)
    base += scope(b'\\_TZ_', pkg(b'\x5b\x85', b'THRM' + name('_TMP', integer(3000))))
    ssdt = sdt('SSDT', scope(b'\\_SB_', device('ACAD', name('_HID', string('ACPI0003')) + name('_PSR', integer(1)))))
    cases = ('inventory', 'ssdt', 'checksum', 'root64', 'dsdt64', 'length', 'aml', 'loop', 'sleep', 'write', 'region', 'osl', 'broker', 'pnp', 'page', 'allocation',
             'crs-bad', 'mem64', 'large', 'module-loop', 'rsdt', 'rsdp-checksum', 'pnp-bad', 'no-acpi', 'eisa', 'ec', 'module-write', 'start-failure',
             'serial', 'serial-disabled', 'serial-cid', 'serial-level', 'serial-low', 'serial-variable',
             'preempted', 'preempted-wall', 'starved', 't23-load', 't23-load-over',
             'ddc', 'ddc-extensions', 'ddc-short', 'ddc-checksum', 'ddc-inactive', 'ddc-base-only',
             'ddc-crt-panel', 'ddc-two-panels', 'module-read', 'module-memory',
             'e500-region', 'e500-region-denied', 'e500-rom-write')
    for case in cases:
        aml = base
        if case.startswith('ddc'):
            edid=bytearray(128);edid[1:7]=b'\xff'*6
            edid[8:10]=b'\x4c\x2d';edid[18:20]=b'\x01\x04'
            edid[126]=int(case in ('ddc-extensions','ddc-base-only'))
            edid[127]=(-sum(edid))&255
            if case=='ddc-checksum': edid[127]^=1
            data=bytes(edid[:127] if case=='ddc-short' else edid)
            if case=='ddc-extensions':
                ext=bytearray(128);ext[0:3]=b'\x02\x03\x00';ext[127]=(-sum(ext))&255
                data+=ext
            body=b'\xa4'+buffer(data)
            if case=='ddc-base-only':
                # If (LEqual (Arg0, 1)) Return (base); Return (0).
                body=pkg(b'\xa0',b'\x93\x68\x01'+body)+b'\xa4\x00'
            ddc=pkg(b'\x14',b'_DDC\x01'+body)
            aml=scope(b'\\_SB_',device('LCD0',name('_ADR',integer(0x80000400))+
                      name('_DCS',integer(1 if case=='ddc-inactive' else 3))+ddc))
            if case in ('ddc-crt-panel','ddc-two-panels'):
                # fx-nvvieux: Linux acpi_video_get_edid(LCD) copies the first
                # LCD-flagged output with _DDC, active or not; the description
                # still comes from the first active output. EDID byte 10 (the
                # product code) tells the outputs apart.
                def output(dev,adr,dcs,product):
                    e=bytearray(edid);e[10]=product;e[127]=0;e[127]=(-sum(e))&255
                    return device(dev,name('_ADR',integer(adr))+name('_DCS',integer(dcs))+
                                  pkg(b'\x14',b'_DDC\x01'+b'\xa4'+buffer(bytes(e))))
                if case=='ddc-crt-panel':
                    outputs=output('CRT0',0x80000100,3,0x11)+output('LCD0',0x80000400,1,0x22)
                else:
                    outputs=output('LCD0',0x80000400,1,0x22)+output('LCD1',0x110,3,0x33)
                aml=scope(b'\\_SB_',outputs)
        if case.startswith('serial'):
            resources=b'\x4b\xf8\x03\x08\x23\x10\x00' + bytes([0 if case=='serial-level' else 9 if case=='serial-low' else 1]) + b'\x79\x00'
            if case=='serial-variable': resources=b'\x47\x01\xf8\x03\xf8\x04\x08\x08\x23\x10\x00\x01\x79\x00'
            hid=name('_HID',string('ACME0001' if case=='serial-cid' else 'PNP0501'))
            if case=='serial-cid': hid+=name('_CID',package([string('PNP0500'),string('PNP0501')]))
            sta=name('_STA',integer(0 if case=='serial-disabled' else 15))
            aml=scope(b'\\_SB_',device('COM0',hid+sta+name('_CRS',buffer(resources))))
        if case in ('crs-bad', 'mem64', 'eisa'):
            resources = b'\x86\xff\xff' if case == 'crs-bad' else b'\x8a\x2b\x00' + bytes([0, 0x0d, 0]) + struct.pack('<QQQQQ', 0, 0x100000000, 0x100000fff, 0, 0x1000) + b'\x79\x00'
            hid = integer(0x0303d041) if case == 'eisa' else string('ACME0001')
            aml = scope(b'\\_SB_', device('TST0', name('_HID', hid) + (name('_CRS', buffer(resources)) if case != 'eisa' else b'')))
        if case == 'large':
            aml = scope(b'\\_SB_', b''.join(device(f'D{i:03d}', name('_HID', string('ACME0001'))) for i in range(70)))
        if case == 'module-loop': aml = pkg(b'\xa2', b'\x01\xa3')
        if case in ('loop', 'sleep', 'write', 'region'):
            region = b'\x5b\x80' + b'IO00\x01' + integer(0x80) + integer(1)
            field = pkg(b'\x5b\x81', b'IO00\x01' + b'REG0\x08')
            body = pkg(b'\xa2', b'\x01\xa3') if case == 'loop' else b'\x5b\x22' + integer(10000) if case == 'sleep' else b'\x70\x01REG0' if case == 'write' else b'\xa4REG0'
            aml = scope(b'\\_SB_', region + field + device('BAD0', method('_HID', body)))
        if case in ('ec', 'module-write'):
            region = b'\x5b\x80IO00' + bytes([3 if case == 'ec' else 1]) + integer(0x80) + integer(1)
            field = pkg(b'\x5b\x81', b'IO00\x01REG0\x08')
            aml = scope(b'\\_SB_', region + field + (device('BAD0', method('_HID', b'\xa4REG0')) if case == 'ec' else b'\x70\x01REG0'))
        if case in ('module-read', 'module-memory'):
            # fx-e500in: module-level AML that reads hardware during the table
            # load, as 1999-2000 notebook DSDTs do: If (LEqual (REG0, One))
            # { Store (One, FLAG) } over CMOS bank 2 (SystemIO 72h, the port
            # the Armada E500's APM BIOS uses) or the BDA's EBDA segment word
            # (SystemMemory 40Eh). No lease exists at load: the read is
            # refused, ACPICA continues, the devices are still described.
            if case == 'module-read':
                region = b'\x5b\x80CMS2\x01' + integer(0x72) + integer(2)
                field = pkg(b'\x5b\x81', b'CMS2\x01REG0\x08')
            else:
                region = b'\x5b\x80BDA0\x00' + integer(0x40e) + integer(2)
                field = pkg(b'\x5b\x81', b'BDA0\x02REG0\x10')
            mlc = pkg(b'\xa0', b'\x93REG0\x01' + b'\x70\x01FLAG')
            aml = base + name('FLAG', integer(0)) + region + field + mlc
        if case in ('e500-region', 'e500-region-denied'):
            # fx-e500in: the Armada E500 DSDT shape (COMPAQ ARMADAE7, acpi4linux
            # 2004-01-12). OperationRegion (C0E7, SystemMemory, C0E6 (), 0x100)
            # takes its base from CMOS: extended CMOS 01h/02h behind 72h/73h
            # and standard 30h/31h behind 70h/71h (\_SB.C011). C041 takes its
            # base from a ROM word at F8000h (C03E, C040). ACPICA executes the
            # table as a method, so dswexec.c evaluates these operands during
            # the load; a failing method there aborts the whole table.
            cms1 = b'\x5b\x80CMS1\x01' + integer(0x70) + integer(2)
            fld1 = pkg(b'\x5b\x81', b'CMS1\x01IDX1\x08DAT1\x08')
            cms2 = b'\x5b\x80CMS2\x01' + integer(0x72) + integer(2)
            fld2 = pkg(b'\x5b\x81', b'CMS2\x01IDX2\x08DAT2\x08')
            topm = method('TOPM', b'\x70' + integer(1) + b'IDX2' + b'\x70' + integer(0x30) + b'IDX1' +
                          b'\xa4\x72\x79DAT2' + integer(16) + b'\x00\x79DAT1' + integer(10) + b'\x00\x00')
            mbox = b'\x5b\x80MBOX\x00TOPM' + integer(0x100)
            romw = b'\x5b\x80ROMW\x00' + integer(0xf8000) + integer(2)
            fldr = pkg(b'\x5b\x81', b'ROMW\x02ROMP\x10')
            romb = method('ROMB', b'\xa4\x72ROMP' + integer(0xf0000) + b'\x00')
            rbox = b'\x5b\x80RBOX\x00ROMB' + integer(5)
            aml = base + cms1 + fld1 + cms2 + fld2 + topm + mbox + romw + fldr + romb + rbox
        if case == 'e500-rom-write':
            # fx-e500in combined round (review IN-3): a module-level store to
            # a SystemMemory field inside the BIOS ROM window (F8000h, the
            # E500's C03E region), which the load maps read-only.
            romw = b'\x5b\x80ROMW\x00' + integer(0xf8000) + integer(2)
            fldr = pkg(b'\x5b\x81', b'ROMW\x02ROMP\x10')
            aml = base + romw + fldr + b'\x70' + integer(0x1234) + b'ROMP'
        if case == 'aml': aml = b'\x5b\x82\x4f'  # Truncated device/PkgLength.
        dsdt = sdt('DSDT', aml)
        if case == 'checksum': dsdt[-1] ^= 1
        if case == 'length': dsdt[4:8] = struct.pack('<I', 0x40001)
        image = bytearray(0x100000)
        image[0x10000:0x10000 + len(dsdt)] = dsdt
        image[0x12000:0x12000 + len(ssdt)] = ssdt
        fadt = sdt('FACP', bytes(240))
        struct.pack_into('<I', fadt, 40, 0x10000)
        if case == 'dsdt64': struct.pack_into('<Q', fadt, 140, 0x100010000)
        fadt[9] = 0; fadt[9] = -sum(fadt) & 255
        image[0x14000:0x14000 + len(fadt)] = fadt
        root = sdt('XSDT', struct.pack('<QQ', 0x100014000 if case == 'root64' else 0x14000, 0x12000))
        if case == 'rsdt': root = sdt('RSDT', struct.pack('<II', 0x14000, 0x12000))
        image[0x16000:0x16000 + len(root)] = root
        rsdp = bytearray(b'RSD PTR ' + bytes(1) + b'CIUKI ' + bytes([2]) + bytes(4) + struct.pack('<IQ', 36, 0x16000) + bytes(4))
        rsdp[8] = -sum(rsdp[:20]) & 255; rsdp[32] = -sum(rsdp) & 255
        if case == 'rsdt':
            rsdp[15] = 0; struct.pack_into('<I', rsdp, 16, 0x16000)
            rsdp[8] = 0; rsdp[8] = -sum(rsdp[:20]) & 255
        if case == 'rsdp-checksum': rsdp[8] ^= 1
        image[0xe0000:0xe0000 + len(rsdp)] = rsdp
        if case in ('pnp', 'pnp-bad'):
            pnp = bytearray(b'$PnP\x10\x21' + bytes(27)); pnp[8] = -sum(pnp) & 255
            if case == 'pnp-bad': pnp[8] ^= 1
            image[0xf0000:0xf0000 + len(pnp)] = pnp
        (out / (case + '.bin')).write_bytes(image)

    # Runtime fixtures use the same real AML decoder/interpreter and table
    # validator. No iasl tool or hand-written parser is substituted.
    runtime_cases = ('events', 'no-crt', 'passive', 'hot', 'unit', 'unknown', 'bix',
                     'ec-events', 'ec-timeout', 'route', 'enable-timeout', 'rollback',
                     'init-failure', 'pts-failure', 'storm', 'thermal-change', 'global-lock',
                     'gpe-loop', 'shared-power', 'critical-battery', 'lid-open', 'battery-limit', 'eisa-button', 'cid-button', 'already-enabled',
                     'provider-busy', 't23-legacy', 'video', 'video-index', 'video-none', 'nodes', 'tzp-poll', 'tzp-zero', 'tzp-ec', 'sleep-button', 's1', 's1-timeout', 's1-pts-failure', 's3', 's3-timeout', 's3-vector-failure', 's4', 's4-timeout', 's4-no-bios', 's4-legacy', 's4-enable-timeout',
                     'partial-load', 'apm-rule',
                     'isa-srs', 'isa-disabled', 'isa-readback', 'isa-shape', 'isa-timeout', 'isa-ports', 'isa-conflict',
                     'isa-check', 'isa-bus', 'isa-remove', 'isa-eject', 'isa-eject-veto', 'isa-eject-native', 'isa-eject-addressed', 'isa-eject-readback', 'isa-eject-dock', 'isa-arrival',
                     'isa-inactive', 'isa-no-disable')
    for case in runtime_cases:
        battery_info = [integer(2 if case == 'unit' else 0), integer(6000), integer(5000), integer(1), integer(11000),
                        integer(500), integer(100), integer(1), integer(1)] + [string('fixture')] * 4
        bst = [integer(5 if case == 'critical-battery' else 1), integer(1000), integer(0xffffffff if case == 'unknown' else 2500), integer(11000)]
        battery_body = name('_HID', string('PNP0C0A')) + name('_STA', integer(0x1f)) + name('_BST', package(bst))
        if case == 'bix':
            bix = [integer(1)] + battery_info[:7] + [integer(50),integer(99000)] + [integer(1000)]*4 + battery_info[7:] + [integer(0)]
            battery_body += name('_BIX', package(bix))
        else: battery_body += name('_BIF', package(battery_info))
        hid = integer(0x0c0cd041) if case == 'eisa-button' else string('CIUK0001' if case == 'cid-button' else 'PNP0C0E' if case == 'sleep-button' else 'PNP0C0C')
        sb = device('PWRB', name('_HID',hid) + (name('_CID',package([string('PNP0C0C')])) if case == 'cid-button' else b''))
        sb += device('LID0', name('_HID', string('PNP0C0D')) + name('_LID', integer(7 if case == 'lid-open' else 1)))
        sb += device('ACAD', name('_HID', string('ACPI0003')) + name('_PSR', integer(1)))
        sb += device('BAT0', battery_body)
        if case == 'battery-limit': sb += b''.join(device('BAT'+str(i),battery_body) for i in range(1,5))
        # Fan power methods have observable AML state, including shared resources.
        sb += pkg(b'\x5b\x84', b'FANR\x00\x00\x00' + name('STAT', integer(0)) +
                  method('_ON_', b'\x70\x01STAT') + method('_OFF', b'\x70\x00STAT') + method('_STA', b'\xa4STAT'))
        sb += device('FAN0', name('_PR0', package([b'FANR'])))
        if case == 'shared-power': sb += device('OTH0',name('_PR0',package([b'FANR'])))
        if case in ('ec-events','ec-timeout','t23-legacy','tzp-ec'):
            crs = b'\x4b\x62\x00\x01\x4b\x66\x00\x01\x79\x00'
            region = b'\x5b\x80ERAM\x03' + integer(0) + integer(256)
            field = pkg(b'\x5b\x81', b'ERAM\x01REG0\x08')
            sb += device('EC00', name('_HID',string('PNP0C09')) + name('_CRS',buffer(crs)) + name('_GPE',integer(1)) +
                         region + field + method('_Q42', b'\x86\\\x2e_SB_PWRB\x0a\x80') + method('READ',b'\xa4REG0'))
        if case == 'init-failure': sb += device('BAD0', method('_INI',pkg(b'\xa2',b'\x01\xa3')))
        if case.startswith('isa-'):
            crs=b'\x47\x01\xf8\x02\xf8\x02\x08\x08\x23\x08\x00\x01\x47\x01\x30\x01\x30\x01\x08\x08\x2a\x02\x00\x79\x00'
            prs=b'\x47\x01\xf8\x02\xf8\x03\x08\x08\x23\xa8\x00\x01\x47\x01\x30\x01\x78\x01\x08\x08\x2a\x0a\x00\x79\x00'
            if case=='isa-disabled': crs=b'\x47\x01\x00\x00\x00\x00\x08\x00\x23\x00\x00\x01\x47\x01\x00\x00\x00\x00\x08\x00\x2a\x00\x00\x79\x00'
            # Store Arg0 in the _CRS buffer, then set the enabled bit.
            srs=b'\x70\x68_CRS\x70'+integer(15)+b'STAV'
            if case=='isa-readback': srs=b'\x70'+integer(15)+b'STAV'  # firmware swallowed the setting
            if case=='isa-timeout': srs=pkg(b'\xa2',b'\x01\xa3')
            sio=b''
            if case in ('isa-ports','isa-conflict'):
                sio=b'\x5b\x80SIO_\x01'+integer(0x2e)+integer(2)+pkg(b'\x5b\x81',b'SIO_\x01INDX\x08DATA\x08')
                srs=b'\x70'+integer(0x55)+b'INDX\x70'+integer(0xa5)+b'DATA'+srs
            eject_body=b'\x70\x00STAV'
            if case=='isa-eject-readback': eject_body=b'\xa3'  # firmware swallowed the request
            if case=='isa-eject-dock': eject_body=b'\x70DCKVSTAV'  # succeeds only after _DCK(0)
            events=(method('NCHK',b'\x86IRDA\x01')+method('NBUS',b'\x86\\_SB_\x00')+
                    method('GONE',b'\x70\x00STAV\x86IRDA\x01')+
                    method('BACK',b'\x70'+integer(15)+b'STAV\x86\\_SB_\x00')+
                    method('NEJT',b'\x86IRDA\x0a\x03')+
                    pkg(b'\x14',b'_EJ0\x01'+eject_body)+
                    name('LCKV',integer(1))+pkg(b'\x14',b'_LCK\x01\x70\x68LCKV')+
                    name('OSTV',integer(99))+pkg(b'\x14',b'_OST\x03\x70\x69OSTV'))
            if case.startswith('isa-eject'):
                events+=name('_EDL',package([b'\\\x2e_SB_DEP0']))
            if case=='isa-eject-dock': events+=name('DCKV',integer(1))+pkg(b'\x14',b'_DCK\x01\x70\x68DCKV\xa4\x00')
            disable=b'' if case=='isa-no-disable' else method('_DIS',b'\x70'+integer(13)+b'STAV')
            hid=name('_HID',string('SMCF010'))
            if case=='isa-remove': hid=method('_HID',pkg(b'\xa0',b'STAV\xa4'+string('SMCF010'))+b'\xa4'+buffer(b'\x00'))
            sb+=device('IRDA',hid+name('_CID',string('PNP0510'))+
                       name('STAV',integer(0 if case=='isa-arrival' else 13 if case=='isa-disabled' else 15))+method('_STA',b'\xa4STAV')+
                       name('_CRS',buffer(crs))+name('_PRS',buffer(prs))+sio+pkg(b'\x14',b'_SRS\x01'+srs)+
                       disable+events)
            if case.startswith('isa-eject'):
                # Sibling removal dependency, outside the ejected subtree.
                sb+=device('DEP0',name('_HID',string('ACME0002'))+name('_EJD',string('\\_SB.IRDA'))+
                           (name('_ADR',integer(0)) if case=='isa-eject-addressed' else b'')+
                           method('_STA',b'\xa4\\\x2f\x03_SB_IRDASTAV'))
        if case.startswith('video'):
            # fx-powerdisp: ACPI Appendix B display adapter with _DOS and an
            # LCD output (_ADR 0110h) with _BCL/_BCM/_BQC, shaped like the
            # 2000-2004 laptop DSDTs Linux's acpi_video.c serves: _BCL[0]
            # AC level, [1] battery level, then the levels. HKUP/HKDN raise
            # the brightness-key notifications 0x86/0x87 on the output.
            lcd_path = b'\\\x2f\x03_SB_VID_LCD0'
            if case == 'video-index':
                bcl = [100, 50] + [10 * i for i in range(1, 11)]
                # _BCM: BRTV = Arg0; BIDX = Arg0 / 10 - 1 (the index _BQC returns).
                bcm = b'\x70\x68\\BRTV' + b'\x78\x68' + integer(10) + b'\x00' + b'\\BIDX' + b'\x74\\BIDX\x01\\BIDX'
                bqc = method('_BQC', b'\xa4\\BIDX')
            else:
                bcl = [100, 50, 10, 20, 30, 50, 70, 100]
                bcm = b'\x70\x68\\BRTV'
                bqc = method('_BQC', b'\xa4\\BRTV')
            out_body = name('_ADR', integer(0x110)) + name('_BCL', package([integer(v) for v in bcl]))
            if case != 'video-none': out_body += pkg(b'\x14', b'_BCM\x01' + bcm) + bqc
            out_body += method('HKUP', b'\x86' + lcd_path + b'\x0a\x86') + method('HKDN', b'\x86' + lcd_path + b'\x0a\x87')
            # fx-intelops final round: SWIT raises the adapter's output-switch
            # notification 0x80 (ACPI B.6), which reaches the display
            # modules' ACPI notifier chain (Linux acpi_video_bus_notify).
            vid_path = b'\\\x2e_SB_VID_'
            sb += device('VID_', name('_ADR', integer(0x00020000)) + pkg(b'\x14', b'_DOS\x01\x70\x68\\DOSV') +
                         method('SWIT', b'\x86' + vid_path + b'\x0a\x80') + device('LCD0', out_body))
        if case == 'nodes':
            # fx-intelops round 2: the device nodes of ciuki/acpi_nodes.h. A
            # PCI root (PNP0A03, _BBN 0) with the IGD at 00:02.0 (_ADR
            # 20000h, _DOS, a _DSM that stores Arg2 in \DSMF and answers a
            # one-byte buffer), its LCD output without _BCL/_BCM (the native
            # case: HKUP raises 0x86 on it), a second child with the same
            # _ADR whose _STA is 0, and a WMI device (PNP0C14) with one
            # method block in _WDG (nvidia-wmi-ec-backlight.h's GUID, object
            # id AA, one instance) and its WMAA.
            import uuid
            lcd = b'\\\x2f\x04_SB_PCI0GFX0LCD0'
            dsm = pkg(b'\x14', b'_DSM\x04' + b'\x70\x6a\\DSMF' + b'\xa4' + buffer(b'\x03'))
            gfx = device('GFX0', name('_ADR', integer(0x00020000)) + pkg(b'\x14', b'_DOS\x01\x70\x68\\DOSV') + dsm +
                         device('LCD0', name('_ADR', integer(0x400)) + method('HKUP', b'\x86' + lcd + b'\x0a\x86')))
            gfx += device('GFX1', name('_ADR', integer(0x00020000)) + name('_STA', integer(0)))
            sb += device('PCI0', name('_HID', string('PNP0A03')) + name('_BBN', integer(0)) + gfx)
            wdg = uuid.UUID('603E9613-EF25-4338-A3D0-C46177516DB7').bytes_le + b'AA' + bytes([1, 2])
            reply = bytearray(24); reply[8] = 1
            sb += device('WMI0', name('_HID', string('PNP0C14')) + name('_WDG', buffer(wdg)) +
                         pkg(b'\x14', b'WMAA\x03' + b'\xa4' + buffer(bytes(reply))))
        thermal = name('_TMP', integer(3200))
        # fx-3 follow-up 2: _TZP present (5 s), zero, absent (other cases);
        # tzp-ec: _TMP reads the EC (Return((\_SB.EC00.REG0 * 10) + 2732)) and asks for 1 s.
        if case == 'tzp-ec':
            ec_reg = b'\\\x2f\x03_SB_EC00REG0'
            thermal = method('_TMP', b'\xa4\x72' + b'\x77' + ec_reg + integer(10) + b'\x00' + integer(2732) + b'\x00')
            thermal += name('_TZP', integer(10))
        if case == 'tzp-poll': thermal += name('_TZP', integer(50))
        if case == 'tzp-zero': thermal += name('_TZP', integer(0))
        thermal += method('NOTE', b'\x86\\\x2e_TZ_THRM\x0a\x80')
        if case not in ('no-crt', 't23-legacy'): thermal += name('_CRT',integer(3700))  # t23-legacy: takeover refused, firmware keeps ACPI
        thermal += name('_AC0',integer(3100)) + name('_AL0',package([b'\\\x2e_SB_FAN0']))
        if case != 'tzp-ec': thermal += method('HEAT', b'\x70' + integer(3800) + b'_TMP')
        if case == 'hot': thermal += name('_HOT',integer(3600))
        if case == 'passive': thermal += name('_PSV',integer(3400)) + name('_TC1',integer(1)) + name('_TC2',integer(2)) + name('_TSP',integer(10)) + name('_PSL',package([b'\\\x2e_SB_PWRB']))
        if case == 'global-lock':
            region = b'\x5b\x80LOCK\x01' + integer(0x604) + integer(2)
            field = pkg(b'\x5b\x81', b'LOCK\x11REG0\x10')
            thermal = region + field + method('_TMP', b'\xa4REG0') + name('_CRT',integer(3700))
        aml = scope(b'\\_SB_',sb) + scope(b'\\_TZ_',pkg(b'\x5b\x85',b'THRM'+thermal))
        aml += name('\\_S5_',package([integer(5),integer(5),integer(0),integer(0)]))
        if case.startswith(('s1','s3','s4')):
            aml += name('\\_S1_',package([integer(1),integer(1)]))
            if case.startswith('s3'): aml += name('\\_S3_',package([integer(3),integer(3)]))
            if case.startswith('s4'): aml += name('\\_S4_',package([integer(4),integer(4)]))
            aml += name('\\_S0_',package([integer(0),integer(0)]))
            for event in ('GTS','BFS','WAK'):
                aml += name('\\'+event+'V',integer(0))
                body=b'\x70\x68'+('\\'+event+'V').encode()
                if event=='WAK': body+=b'\xa4'+package([integer(0),integer(0)])
                aml += pkg(b'\x14',('_'+event).encode()+b'\x01'+body)
        pts = pkg(b'\xa2',b'\x01\xa3') if case in ('pts-failure','s1-pts-failure') else b'\x70\x68\\PTSV'
        aml += name('\\PTSV',integer(0)) + pkg(b'\x14',b'_PTS\x01'+pts)
        if case.startswith('video'):
            aml += name('\\DOSV',integer(7)) + name('\\BRTV',integer(30)) + name('\\BIDX',integer(2))
        if case == 'nodes': aml += name('\\DOSV',integer(7)) + name('\\DSMF',integer(0))
        if case == 'partial-load':
            # fx-e500in: a module-level CMOS bank-2 read (no lease at load).
            aml += name('FLAG',integer(0)) + b'\x5b\x80CMS2\x01' + integer(0x72) + integer(2)
            aml += pkg(b'\x5b\x81', b'CMS2\x01REG0\x08') + pkg(b'\xa0', b'\x93REG0\x01' + b'\x70\x01FLAG')
        aml += scope(b'\\_GPE',method('_L00',pkg(b'\xa2',b'\x01\xa3') if case == 'gpe-loop' else b'\x86\\\x2e_SB_PWRB\x0a\x80'))
        image = bytearray(0x100000)
        dsdt = sdt('DSDT',aml); image[0x10000:0x10000+len(dsdt)] = dsdt
        fadt = sdt('FACP',bytes(240))
        struct.pack_into('<I',fadt,40,0x10000)
        struct.pack_into('<H',fadt,46,9)
        struct.pack_into('<I',fadt,48,0xb2); fadt[52]=0xf1; fadt[53]=0xf0
        struct.pack_into('<I',fadt,56,0x600); struct.pack_into('<I',fadt,64,0x604)
        struct.pack_into('<I',fadt,80,0x620); fadt[88]=4; fadt[89]=2; fadt[92]=4
        if case == 'sleep-button': struct.pack_into('<I',fadt,112,1<<5)
        if case.startswith(('s3','s4')):
            facs=bytearray(64); facs[:4]=b'FACS'
            struct.pack_into('<I',facs,4,64)
            struct.pack_into('<I',facs,20,0 if case=='s4-no-bios' else 1)
            image[0x17000:0x17040]=facs
            struct.pack_into('<I',fadt,36,0x17000)
            fadt[54]=0xf2
        fadt[9]=0; fadt[9]=-sum(fadt)&255
        image[0x14000:0x14000+len(fadt)] = fadt
        root=sdt('XSDT',struct.pack('<Q',0x14000)); image[0x16000:0x16000+len(root)] = root
        rsdp=bytearray(b'RSD PTR '+bytes(1)+b'CIUKI '+bytes([2])+bytes(4)+struct.pack('<IQ',36,0x16000)+bytes(4))
        rsdp[8]=-sum(rsdp[:20])&255; rsdp[32]=-sum(rsdp)&255
        image[0xe0000:0xe0000+len(rsdp)] = rsdp
        (out / ('power-'+case+'.bin')).write_bytes(image)
