"""Private original-unit preparations. Immutable donors remain in third_party."""
from pathlib import Path
import hashlib
import json
import runpy

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]


def prepare(output):
    """Verify donors and apply only the patches listed in their ledgers."""
    headers = ROOT / 'third_party/linux-net-6.12'
    for record in json.loads((headers / 'UPSTREAM.json').read_text())['files']:
        if hashlib.sha256((headers / record['path']).read_bytes()).hexdigest() != record['sha256']:
            raise ValueError(f'changed network header/license: {record["path"]}')
    donor = ROOT / 'third_party/linux-sis900'
    manifest = json.loads((donor / 'UPSTREAM.json').read_text())
    for record in manifest['files']:
        path = donor / Path(record['path']).name
        if hashlib.sha256(path.read_bytes()).hexdigest() != record['sha256']:
            raise ValueError(f'changed SiS donor: {path}')
    target = Path(output) / 'ciuki_sis900'
    target.mkdir(parents=True, exist_ok=True)
    source = (donor / 'sis900.c').read_text()
    # Linux reserves four extra queue entries before waking a stopped queue.
    # With a four-entry ring that condition would never become true.
    old = 'sis_priv->cur_tx - sis_priv->dirty_tx < NUM_TX_DESC - 4'
    if source.count(old) != 1:
        raise ValueError('SiS TX wake predicate changed')
    source = source.replace(old, 'sis_priv->cur_tx - sis_priv->dirty_tx < NUM_TX_DESC')
    start = source.index('static int sis630e_get_mac_addr(')
    end = source.index('\n}\n', start) + len('\n}\n')
    body = source[start:end]
    if body.count('outb(0x09 + i, 0x70)') != 1 or body.count('inb(0x71)') != 1:
        raise ValueError('SiS APC body changed')
    source = source[:start] + ('static int sis630e_get_mac_addr(struct pci_dev *p, '
                              'struct net_device *n)\n{ return nlc_linux_sis_apc(p,n); }\n') + source[end:]
    start = source.index('static void sis900_timer(struct timer_list *t)\n{')
    end = source.index('\n}\n', start)
    body = source[start:end]
    needle = '\t/* Link OFF -> ON */'
    body = body.replace(needle, '\tif (!nlc_sis_link_ready(net_dev,status)) {\n'
                        '\t\tnetif_carrier_off(net_dev);goto nlc_rearm;\n\t}\n'+needle)
    needle = '\t\tmii_phy = sis_priv->mii;'
    body = body.replace(needle, needle+'\n\t\tif (!nlc_sis_link_ready(net_dev,status)) {\n'
                        '\t\t\tnetif_carrier_off(net_dev);goto nlc_rearm;\n\t\t}')
    needle = '\tsis_priv->timer.expires ='
    if body.count('nlc_sis_link_ready') != 2 or body.count(needle) != 1:
        raise ValueError('SiS timer link contexts changed')
    body = body.replace(needle, 'nlc_rearm:\n'+needle)
    source = source[:start] + body + source[end:]
    header = (donor / 'sis900.h').read_text()
    for old, new in [('#define NUM_TX_DESC     16', '#define NUM_TX_DESC     4'),
                     ('#define NUM_RX_DESC     16', '#define NUM_RX_DESC     8')]:
        if header.count(old) != 1:
            raise ValueError('SiS ring declarations changed')
        header = header.replace(old, new)
    (target / 'sis900.c').write_text(source)
    (target / 'sis900.h').write_text(header)
    donor = ROOT / 'third_party/linux-forcedeth'
    manifest = json.loads((donor / 'UPSTREAM.json').read_text())
    for name, digest in manifest['files'].items():
        if hashlib.sha256((donor / name).read_bytes()).hexdigest() != digest:
            raise ValueError(f'changed forcedeth donor: {name}')
    source = (donor / 'forcedeth.c').read_text()
    for old, new, count in [('#define RX_RING_DEFAULT\t\t512', '#define RX_RING_DEFAULT\t\t8', 1),
                            ('#define TX_RING_DEFAULT\t\t256', '#define TX_RING_DEFAULT\t\t4', 1),
                            ('(1<<31)', '(1u<<31)', 5)]:
        if source.count(old) != count:
            raise ValueError(f'forcedeth patch context changed: {old}')
        source = source.replace(old, new)
    start = source.index('static int reg_delay(')
    end = source.index('\n}\n', start)
    body = source[start:end]
    if body.count('return 1;') != 1:
        raise ValueError('forcedeth delay timeout changed')
    body = body.replace('return 1;', '{ nlc_linux_warn(true); return 1; }')
    source = source[:start] + body + source[end:]
    start = source.index('static int mii_rw(')
    end = source.index('\n}\n', start)
    body = source[start:end]
    needle = '\treturn retval;'
    if body.count(needle) != 1:
        raise ValueError('forcedeth MDIO return changed')
    body = body.replace(needle, '\tif ((retval < 0 || (value == MII_READ && retval == 0xffff)) &&\n'
                        '\t    miireg != MII_PHYSID1 && miireg != MII_PHYSID2) nlc_linux_warn(true);\n'+needle)
    source = source[:start] + body + source[end:]
    start = source.index('static int nv_update_linkspeed(')
    end = source.index('\n}\n', start)
    body = source[start:end]
    needle = '\tbmcr = mii_rw(dev, np->phyaddr, MII_BMCR, MII_READ);\n'
    if body.count(needle) != 1:
        raise ValueError('forcedeth link control read changed')
    body = body.replace(needle, needle+'\tif (bmcr & (BMCR_ANRESTART | BMCR_RESET)) return 0;\n')
    source = source[:start] + body + source[end:]
    old = '(np->estats.rx_frame_align_error - np->estats.rx_extra_byte)'
    if source.count(old) != 1:
        raise ValueError('forcedeth alignment-counter expression changed')
    source = source.replace(old, '(np->estats.rx_frame_align_error >= np->estats.rx_extra_byte ? '
                            'np->estats.rx_frame_align_error - np->estats.rx_extra_byte : 0)')
    target = Path(output) / 'ciuki_forcedeth'
    target.mkdir(parents=True, exist_ok=True)
    (target / 'forcedeth.c').write_text(source)
    donor = ROOT / 'third_party/linux-r8169-6.12'
    manifest = json.loads((donor / 'UPSTREAM.json').read_text())
    for name, record in {**manifest['files'], **manifest['historical_adaptation']['files']}.items():
        if hashlib.sha256((donor / name).read_bytes()).hexdigest() != record['sha256']:
            raise ValueError(f'changed Realtek donor: {name}')
    target = Path(output) / 'ciuki_r8169'
    target.mkdir(parents=True, exist_ok=True)
    source = (donor / 'upstream/r8169_main.c').read_text()
    for old, new in [('#define NUM_TX_DESC\t256', '#define NUM_TX_DESC\t4'),
                     ('#define NUM_RX_DESC\t256', '#define NUM_RX_DESC\t8'),
                     ('#define R8169_RX_BUF_SIZE\t(SZ_16K - 1)', '#define R8169_RX_BUF_SIZE\t(2048 - 1)'),
                     ('alloc_pages_node(node, GFP_KERNEL, get_order(R8169_RX_BUF_SIZE))',
                      'nlc_linux_rx_page(node, GFP_KERNEL, 0)')]:
        if source.count(old) != 1:
            raise ValueError(f'Realtek patch context changed: {old}')
        source = source.replace(old, new)
    start = source.index('static bool rtl_loop_wait(')
    end = source.index('\n}\n', start)
    body = source[start:end]
    if body.count('return false;') != 1:
        raise ValueError('Realtek delay timeout changed')
    body = body.replace('return false;', 'nlc_linux_warn(true); return false;')
    source = source[:start] + body + source[end:]
    # Separately pinned 2.6.20-rc7 restoration. Keep the modern enum/header
    # shared by both original units; never reinterpret an unknown XID as 01.
    replacements = [
        ('\t/* PCI devices. */\n', '\t/* PCI devices. */\n\t[RTL_GIGA_MAC_VER_01] = {"RTL8169"},\n'),
        ('\t\t/* Catch-all */',
         '\t\t{ 0x7c8, 0x300, RTL_GIGA_MAC_VER_11 },\n'
         '\t\t{ 0xfc8, 0x000, RTL_GIGA_MAC_VER_01 },\n\t\t/* Catch-all */'),
        ('\ttp->mac_version = chipset;\n',
         '\ttp->mac_version = chipset;\n\tif (nlc_r8169_admit(tp)) return -ENODEV;\n'),
        ('\tcase RTL_GIGA_MAC_VER_02 ... RTL_GIGA_MAC_VER_06:\n',
         '\tcase RTL_GIGA_MAC_VER_01 ... RTL_GIGA_MAC_VER_06:\n')]
    for old, new in replacements:
        expected = 5 if old.startswith('\tcase RTL_GIGA_MAC_VER_02') else 1
        if source.count(old) != expected:
            raise ValueError(f'Realtek historical patch context changed: {old!r}')
        source = source.replace(old, new)
    (target / 'r8169_main.c').write_text(source)
    for name in ('r8169.h', 'r8169_firmware.h'):
        header = (donor / 'upstream' / name).read_text()
        if name == 'r8169.h':
            old = '\t/* support for ancient RTL_GIGA_MAC_VER_01 has been removed */'
            if header.count(old) != 1:
                raise ValueError('Realtek historical enum context changed')
            header = header.replace(old, '\tRTL_GIGA_MAC_VER_01,')
        (target / name).write_text(header)
    (target / 'r8169_phy_config.c').write_bytes((donor / 'upstream/r8169_phy_config.c').read_bytes())
    runpy.run_path(str(HERE / 'prepare_remaining.py'))['prepare'](output)
    return Path(output)


def includes(output):
    return ['-I', str(ROOT / 'src/kernel/include'), '-I', str(HERE / 'compat'), '-I', str(prepare(output))]


def sources():
    return [HERE / (name + '.c') for name in
            ('core', 'platform', 'extra', 'mac', 'phy', 'phy_lifecycle', 'firmware', 'firmware_native', 'sis900', 'sis_services', 'forcedeth', 'r8169_firmware', 'r8169_phy_config', 'r8169_main', 'remaining', '8139cp', 'natsemi', 'epic100', 'via_velocity', 'ssb', 'b44', 'marvell', 'skge', 'sky2', 'isa', '3c509', '3c515', 'ne_isa', 'native', 'native_ports',
             # fx-cardbus round 2: the 16-bit PC Card NICs over the PC Card port's bridge
             'pccard', 'pcnet_cs', '3c589_cs')]
