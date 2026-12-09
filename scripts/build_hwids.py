#!/usr/bin/env python3
"""Extract named PCI and USB hardware IDs from Windows INF collections.

Only display labels are retained. INF files and driver binaries are inputs and
are never copied or modified.
"""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import sys
import unicodedata

ROOT = Path(__file__).resolve().parents[1]
MAX_JSON = 400 * 1024
ID_RE = re.compile(r'(?i)\b(PCI)\\VEN_([0-9a-f]{4})&DEV_([0-9a-f]{4})(?![0-9a-z])(?:&SUBSYS_([0-9a-f]{8}))?|\b(USB)\\VID_([0-9a-f]{4})&PID_([0-9a-f]{4})(?![0-9a-z])')
TOKEN_RE = re.compile(r'%([^%]+)%')

# Original version headers and hashes of the hwdata-distributed upstream
# snapshots. Inputs live in ignored build/downloads, never in the image.
SNAPSHOTS = {
    'pci': ('2026.10.01', '4f020f031d1f2d011b2a656a191519a056cb9744229551aed2cf7f90dfc2e18a'),
    'usb': ('2026.06.26', '34b2b2289508a866cf38b96e54b37ac52c0ab7ce8361a56116af24e3fd094421'),
}
CLASSES = {'display', 'multimedia', 'network', 'storage', 'bridges',
           'serial bus/usb', 'input', 'communication'}
INF_CLASSES = {
    'display': 'display', 'media': 'multimedia', 'image': 'multimedia',
    'net': 'network', 'hdc': 'storage', 'scsiadapter': 'storage', 'mtd': 'storage',
    'usb': 'serial bus/usb', 'pcmcia': 'bridges',
    'keyboard': 'input', 'mouse': 'input', 'hidclass': 'input',
    'biometric': 'input', 'smartcardreader': 'input',
    'ports': 'communication', 'modem': 'communication', 'wdm_modem': 'communication',
    'bluetooth': 'communication', 'btw': 'communication',
}
# System is a mixed Windows setup class. These explicit function descriptions
# identify bridges/serial-bus controllers; memory, timers, APICs etc stay out.
SYSTEM_FUNCTION_RE = re.compile(
    r'(?i)\b(?:bridge|SMBus|USB|LPC|Low Pin Count|'
    r'(?:PCI|PCIE|PCI-Express|PCI Express) Root Port|'
    r'(?:CPU|Processor) to (?:I/O|AGP|PCI)|Accelerated Graphics Port)\b')


def fields(value):
    return next(csv.reader([value], skipinitialspace=True))


def decode_inf(path):
    data = path.read_bytes()
    if data.startswith((b'\xff\xfe', b'\xfe\xff')):
        return data.decode('utf-16', errors='replace')
    if b'\0' in data:
        even_nuls = data[0::2].count(0)
        odd_nuls = data[1::2].count(0)
        if max(even_nuls, odd_nuls) > len(data) // 20:
            return data.decode('utf-16-be' if even_nuls > odd_nuls else 'utf-16-le', errors='replace')
    for encoding in ('utf-8-sig', 'cp1252'):
        try:
            return data.decode(encoding)
        except UnicodeDecodeError:
            pass
    return data.decode('latin-1', errors='replace')


def strip_comment(line):
    quoted = False
    for i, char in enumerate(line):
        if char == '"':
            quoted = not quoted
        elif char == ';' and not quoted:
            return line[:i]
    return line


def ascii_text(value):
    value = value.strip().strip('"').replace('""', '"')
    value = value.encode('ascii', errors='ignore').decode('ascii')
    value = re.sub(r'\s+', ' ', value)
    value = re.sub(r'[^A-Za-z0-9 .,()_+&/#:\-]', '', value).strip(' .')
    return re.sub(r'\s+', ' ', value)


def ascii_name(value):
    return ascii_text(value)[:64].rstrip(' .')


def lossy(value):
    """fx-d3d89 round 3: True when the ASCII folding of an INF description
    (ascii_text) would drop a letter, so the label would misspell a word:
    a Spanish-localized Matrox INF's "Matrox G400/G450 - Espa\u00f1ol" became
    "... - Espaol". Symbols (\u00ae, \u2122) and punctuation are not letters and
    dropping them is harmless. Such a description never names a pair or a
    subsystem (parse_inf); the public database's line does (database_names,
    subsystem_names)."""
    return any(ord(c) > 127 and unicodedata.category(c).startswith('L') for c in value)


def transliterated(value):
    """The ASCII label of a lossy description with its letters kept as their
    base letters (Unicode canonical decomposition without the combining
    marks: n tilde -> n). Used only for a retro-scope pair that the public
    database does not name either."""
    folded = ''.join(c for c in unicodedata.normalize('NFKD', value) if not unicodedata.combining(c))
    return ascii_name(folded)


def assignment(line):
    quoted = False
    for i, char in enumerate(line):
        if char == '"':
            quoted = not quoted
        elif char == '=' and not quoted:
            return line[:i].strip(), line[i+1:].strip()
    return line, ''


def parse_inf(text, scoped=False, allowed=None, qualified=None, lossy_rows=None):
    """Model rows naming a bare VEN/DEV or VID/PID pair.

    fx-areafix2: a hardware ID qualified past the pair (PCI &SUBSYS_, &REV_,
    &CC_; USB &REV_, &MI_) names only the devices that carry that subsystem,
    revision or interface (Windows matches it only against that hardware ID,
    Microsoft "Identifiers for PCI Devices"/"Standard USB Identifiers"), so it
    never names the pair. Such rows go to `qualified`, when given, as
    (kind, key, description, subsystem) for the caller's device-name fallback;
    subsystem is "subvendor:subdevice" (lower-case hex) for a PCI row
    qualified by &SUBSYS_ alone, the hardware ID that names exactly that
    subsystem (SUBSYS_ssssvvvv: subdevice ssss, subvendor vvvv), else None.

    fx-d3d89 round 3: a row whose description is lossy (lossy()) names
    nothing. When `lossy_rows` is given it receives (kind, key, label,
    subsystem) for such a row naming the bare pair (subsystem None) or a
    subsystem by &SUBSYS_ alone; label is transliterated().
    """
    sections = {}
    current = ''
    for raw in text.replace('\\\r\n', '').replace('\\\n', '').splitlines():
        line = strip_comment(raw).strip()
        if not line:
            continue
        if line.startswith('[') and ']' in line:
            current = line[1:line.index(']')].strip().casefold()
            sections.setdefault(current, [])
        elif current:
            sections[current].append(line)
    strings = {}
    # Prefer neutral strings, then a stable first locale for keys absent there.
    for section in sorted((s for s in sections if s == 'strings' or s.startswith('strings.')),
                          key=lambda s: (s != 'strings', s)):
        for line in sections[section]:
            if '=' not in line:
                continue
            key, value = line.split('=', 1)
            key = key.strip().casefold()
            if key and key not in strings:
                strings[key] = value.strip().strip('"')
    def resolve(value):
        value = TOKEN_RE.sub(lambda m: strings.get(m[1].casefold(), m[0]), value)
        return '' if TOKEN_RE.search(value) else value.strip().strip('"')

    bases = set()
    for line in sections.get('manufacturer', []):
        lhs, rhs = assignment(line)
        base = resolve(fields(rhs)[0] if rhs else lhs).casefold()
        if base:
            bases.add(base)
    # Minimal synthetic/old inputs without Manufacturer may use [Models].
    if not bases and 'manufacturer' not in sections:
        bases.add('models')
    model_sections = sorted(s for s in sections if any(
        s == base or s.startswith(base + '.') for base in bases))
    setup_class = ''
    for line in sections.get('version', []):
        lhs, rhs = assignment(line)
        if lhs.casefold() == 'class':
            setup_class = resolve(rhs).casefold()
    found = []
    for section in model_sections:
        entries = sections[section]
        for line in entries:
            lhs, rhs = assignment(line)
            raw = resolve(lhs) if rhs else ''
            desc = ascii_name(raw)
            in_class = setup_class in INF_CLASSES or (
                setup_class == 'system' and SYSTEM_FUNCTION_RE.search(desc))
            # Require install section, then IDs; never extract registry values.
            model = fields(rhs)
            if len(model) < 2 or not model[0].strip():
                continue
            ids = ','.join(model[1:])
            for match in ID_RE.finditer(ids):
                if match.group(1):
                    kind, vendor, device = 'pci', match.group(2), match.group(3)
                else:
                    kind, vendor, device = 'usb', match.group(6), match.group(7)
                key = f'{vendor.lower()}:{device.lower()}'
                more = ids[match.end():match.end() + 1] == '&'
                narrowed = bool(match.group(4)) or more
                subsystem = None
                if match.group(4) and not more:
                    subsystem = f'{match.group(4)[4:].lower()}:{match.group(4)[:4].lower()}'
                if desc and (not scoped or in_class or key in (allowed or {}).get(kind, set())):
                    if lossy(raw):
                        if lossy_rows is not None and (not narrowed or subsystem):
                            lossy_rows.append((kind, key, transliterated(raw), subsystem))
                    elif not narrowed:
                        found.append((kind, key, desc))
                    elif qualified is not None:
                        qualified.append((kind, key, desc, subsystem))
    return found


def collect(root, scoped=False, allowed=None, qualified_only=None, subsystems=None, lossy_only=None):
    """Pair names from unqualified model rows. `qualified_only`, when given,
    receives {'pci': {key: names}, 'usb': {key: names}} for the pairs the
    collection names only through subsystem/revision/interface-qualified rows
    (names: the set of those rows' descriptions). `subsystems`, when given,
    receives {"vvvv:dddd:ssss:SSSS": name} from the PCI rows qualified by
    &SUBSYS_ alone (duplicates: the shortest name, as for pairs).
    fx-d3d89 round 3: `lossy_only`, when given, receives {'pci': {key:
    labels}, 'usb': {key: labels}, 'subsystems': set of subsystem keys} for
    the pairs and subsystems that only lossy descriptions name (lossy();
    labels: their transliterated() forms)."""
    pci, usb = {}, {}
    narrowed = []
    lossy_rows = []
    infs = sorted((p for p in root.rglob('*') if p.is_file() and p.suffix.casefold() == '.inf'),
                  key=lambda p: p.as_posix().casefold())
    for path in infs:
        try:
            records = parse_inf(decode_inf(path), scoped=scoped, allowed=allowed, qualified=narrowed,
                                lossy_rows=lossy_rows)
        except (OSError, UnicodeError):
            continue
        for kind, key, name in records:
            dest = pci if kind == 'pci' else usb
            old = dest.get(key)
            if old is None or (len(name), name.casefold(), name) < (len(old), old.casefold(), old):
                dest[key] = name
    if qualified_only is not None:
        for kind in ('pci', 'usb'):
            qualified_only.setdefault(kind, {})
        for kind, key, name, _subsystem in narrowed:
            if key not in (pci if kind == 'pci' else usb):
                qualified_only[kind].setdefault(key, set()).add(name)
    named_subsystems = set()
    if subsystems is not None:
        for kind, key, name, subsystem in narrowed:
            if kind != 'pci' or not subsystem:
                continue
            full = f'{key}:{subsystem}'
            named_subsystems.add(full)
            old = subsystems.get(full)
            if old is None or (len(name), name.casefold(), name) < (len(old), old.casefold(), old):
                subsystems[full] = name
    else:
        named_subsystems = {f'{key}:{subsystem}' for kind, key, _name, subsystem in narrowed
                            if kind == 'pci' and subsystem}
    if lossy_only is not None:
        for kind in ('pci', 'usb'):
            lossy_only.setdefault(kind, {})
        lossy_only.setdefault('subsystems', set())
        qualified_keys = {(kind, key) for kind, key, _name, _subsystem in narrowed}
        for kind, key, label, subsystem in lossy_rows:
            if subsystem:
                if f'{key}:{subsystem}' not in named_subsystems:
                    lossy_only['subsystems'].add(f'{key}:{subsystem}')
            elif key not in (pci if kind == 'pci' else usb) and (kind, key) not in qualified_keys:
                lossy_only[kind].setdefault(key, set()).add(label)
    return infs, dict(sorted(pci.items())), dict(sorted(usb.items()))


VENDOR_SUFFIX_RE = re.compile(
    r'(?i)(?:,?\s+(?:Co\.,?\s*Ltd|Co|Ltd|Inc|Incorporated|Corporation|Corp|Limited|Company|GmbH|AG)\.?)+$')


def public_label(vendor, device):
    """A pci.ids/usb.ids device line as a label of at most 64 characters.

    The vendor's bracketed short name ("Advanced Micro Devices, Inc.
    [AMD/ATI]" -> "AMD/ATI") or its name without the company form ("Realtek
    Semiconductor Co., Ltd." -> "Realtek Semiconductor") leaves room for the
    device part; a longer label ends at a word boundary.
    """
    short = re.search(r'\[([^\]]+)\]\s*$', vendor)
    vendor = short[1] if short else VENDOR_SUFFIX_RE.sub('', vendor.strip()) or vendor
    text = ascii_text(vendor + ' ' + device)
    name = ascii_name(text)
    if len(text) > 64 and text[64] != ' ':
        cut = name.rfind(' ')
        if cut > len(vendor):
            name = name[:cut].rstrip(' .,/-')
    return name


def parse_ids(text):
    """Read vendor/device rows only; class/subsystem/interface rows are separate.

    Subsystem rows (two tabs: subvendor subdevice name) name a device only
    when both subsystem IDs match (pci.ids format; pciutils lib/names.c);
    the pair table keeps the device line's name.
    """
    vendor = None
    result = {}
    for line in text.splitlines():
        if not line or line.startswith('#'):
            continue
        top = re.fullmatch(r'([0-9a-fA-F]{4})\s+(.+)', line)
        device = re.fullmatch(r'\t([0-9a-fA-F]{4})\s+(.+)', line)
        if top:
            vendor = (top[1].lower(), top[2])
        elif device and vendor:
            name = public_label(vendor[1], device[2])
            if name:
                result.setdefault(vendor[0] + ':' + device[1].lower(), name)
        elif not line.startswith('\t'):
            vendor = None
    return result


def parse_subsystem_ids(text):
    """fx-d3d89 round 3: the subsystem rows of pci.ids (two tabs: subvendor,
    subdevice, name, under a device line) as {"vvvv:dddd:ssss:SSSS": label}.
    The label is the subvendor's vendor name and the subsystem name
    (public_label), as lspci -v prints "Subsystem:"; a subvendor the file
    does not list labels the name alone."""
    vendors = {}
    for line in text.splitlines():
        top = re.fullmatch(r'([0-9a-fA-F]{4})\s+(.+)', line)
        if top:
            vendors.setdefault(top[1].lower(), top[2])
    result = {}
    vendor = device = None
    for line in text.splitlines():
        if not line or line.startswith('#'):
            continue
        top = re.fullmatch(r'([0-9a-fA-F]{4})\s+(.+)', line)
        dev = re.fullmatch(r'\t([0-9a-fA-F]{4})\s+(.+)', line)
        sub = re.fullmatch(r'\t\t([0-9a-fA-F]{4})\s+([0-9a-fA-F]{4})\s+(.+)', line)
        if top:
            vendor, device = top[1].lower(), None
        elif dev and vendor:
            device = dev[1].lower()
        elif sub and vendor and device:
            subvendor = sub[1].lower()
            name = public_label(vendors[subvendor], sub[3]) if subvendor in vendors else ascii_name(sub[3])
            if name:
                result.setdefault(f'{vendor}:{device}:{subvendor}:{sub[2].lower()}', name)
        elif not line.startswith('\t'):
            vendor = device = None
    return result


def read_snapshot(kind, path):
    """kind 'pci' or 'usb': the pinned database's pair labels; 'pci-subsystems'
    (fx-d3d89 round 3): the PCI database's subsystem labels, same pin."""
    data = path.read_bytes()
    pin = 'pci' if kind == 'pci-subsystems' else kind
    version, digest = SNAPSHOTS[pin]
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f'{pin}.ids SHA-256 mismatch (expected {version}: {digest})')
    text = data.decode('utf-8')
    return parse_subsystem_ids(text) if kind == 'pci-subsystems' else parse_ids(text)


def database_names(pci, usb, pci_ids, usb_ids, scope, qualified_only=None, lossy_only=None):
    """Supplement only individually classified pairs; INF labels always win.

    Pairs an in-class INF names only through qualified IDs (fx-areafix2) take
    the public database's device name, as lspci names a device by its device
    line whatever its subsystem. Without one, only a pair the retro scope
    requires to be named falls back to its qualified rows' descriptions (the
    shortest, as for duplicates: in the collection these are ATI's own family
    names of secondary display functions); any other pair stays unnamed.
    fx-d3d89 round 3: pairs only lossy INF descriptions name (collect
    lossy_only) take the public device line the same way; without one, a
    retro-scope pair takes the shortest transliterated description.
    """
    result = {'pci': dict(pci), 'usb': dict(usb)}
    for kind, source in (('pci', pci_ids), ('usb', usb_ids)):
        scoped = {key for keys in scope[kind].values() for key in keys}
        for fallback in (qualified_only or {}, lossy_only or {}):
            for key, names in sorted(fallback.get(kind, {}).items()):
                if key in source:
                    result[kind].setdefault(key, source[key])
                elif key in scoped:
                    result[kind].setdefault(key, min(names, key=lambda n: (len(n), n.casefold(), n)))
        for category, keys in scope[kind].items():
            if category not in CLASSES:
                raise ValueError(f'unsupported hardware class: {category}')
            for key in keys:
                if not re.fullmatch(r'[0-9a-f]{4}:[0-9a-f]{4}', key):
                    raise ValueError(f'invalid scoped hardware ID: {key}')
                if key in source:
                    result[kind].setdefault(key, source[key])
    return dict(sorted(result['pci'].items())), dict(sorted(result['usb'].items()))


def subsystem_names(pci, subsystems, scope, lossy_subsystems=(), public_subsystems=None):
    """fx-areafix2: "vvvv:dddd:ssss:SSSS" keys (vendor, device, subvendor,
    subdevice) for the retro-scope pairs the table names, where the
    subsystem's INF name differs from the pair's (bounded: every named pair
    would add about 530 KB, over MAX_JSON; the scoped pairs add about 140 KB). Windows names a device by its most specific
    matching hardware ID (SUBSYS first), and a subsystem name applies only
    when both subvendor and subdevice match: runtime lookups try this key
    first, then the pair. Its closing quote keeps the pair key "vvvv:dddd"
    from matching inside it.
    fx-d3d89 round 3: a subsystem only lossy INF descriptions name
    (`lossy_subsystems`) takes the public database's subsystem line
    (`public_subsystems`, parse_subsystem_ids) when it has one; otherwise it
    gets no key and the runtime names it by its pair."""
    result = dict(pci)
    scoped = {key for keys in scope['pci'].values() for key in keys}
    subsystems = dict(subsystems)
    for key in sorted(lossy_subsystems):
        if key not in subsystems and key in (public_subsystems or {}):
            subsystems[key] = public_subsystems[key]
    for key, name in subsystems.items():
        if not re.fullmatch(r'[0-9a-f]{4}:[0-9a-f]{4}:[0-9a-f]{4}:[0-9a-f]{4}', key):
            raise ValueError(f'invalid subsystem hardware ID: {key}')
        pair = key[:9]
        if pair in scoped and pair in pci and pci[pair] != name:
            result[key] = name
    return dict(sorted(result.items()))


def encoded(data):
    return (json.dumps(data, ensure_ascii=True, sort_keys=True, indent=2) + '\n').encode('ascii')


def native_names(pci):
    """Fill missing labels from manufacturer manuals and upstream device tables.

    Owner-derived INF labels keep precedence; no Windows payload is added.
    """
    result = dict(pci)
    extra = json.loads((ROOT / 'assets/hwids/native-pci-ids.json').read_text())
    for key, name in extra.items():
        if not re.fullmatch(r'[0-9a-f]{4}:[0-9a-f]{4}', key) or ascii_name(name) != name:
            raise ValueError(f'invalid native hardware label: {key}')
        result.setdefault(key, name)
    return dict(sorted(result.items()))


# fx-d3d89 round 3: language names of localized driver packages, in their own
# spelling. A table generated before lossy() existed carries their ASCII
# folding ("Espa\u00f1ol" -> "Espaol") as a " - <tag>" suffix of INF labels.
LOCALE_TAGS = ('Espa\u00f1ol', 'Fran\u00e7ais', 'Portugu\u00eas', 'T\u00fcrk\u00e7e', '\u010ce\u0161tina',
               '\u00cdslenska', 'Rom\u00e2n\u0103', 'Sloven\u010dina', 'Sloven\u0161\u010dina', 'Catal\u00e0',
               'Lietuvi\u0173', 'Latvie\u0161u')


def repair_lossy(table, public_pairs, public_subsystems):
    """fx-d3d89 round 3: apply lossy()'s rule to a committed pci-ids.json
    without the INF collection. A label ending in " - " plus the ASCII
    folding of a LOCALE_TAGS name came from a lossy description: a pair
    takes the public device line (else its label with the tag
    transliterated, as database_names' fallback); a subsystem takes the
    public subsystem line when it differs from its pair's label, otherwise
    its key is removed (the runtime names it by its pair). Returns the new
    table and {key: (old, new or None)}."""
    folded = {ascii_text(t): transliterated(t) for t in LOCALE_TAGS if ascii_text(t) and ascii_text(t) != t}
    residue = re.compile(r' - (' + '|'.join(re.escape(f) for f in sorted(folded)) + r')$')
    result, changes = dict(table), {}
    for key, name in sorted(table.items()):
        match = residue.search(name)
        if match and len(key) == 9:
            result[key] = public_pairs.get(key) or name[:match.start(1)] + folded[match[1]]
            changes[key] = (name, result[key])
    for key, name in sorted(table.items()):
        if residue.search(name) and len(key) > 9:
            public = public_subsystems.get(key)
            if public and public != result.get(key[:9]):
                result[key] = public
            else:
                del result[key]
                public = None
            changes[key] = (name, public)
    return dict(sorted(result.items())), changes


def repair_main(args):
    try:
        pairs = read_snapshot('pci', args.pci_ids)
        subsystems = read_snapshot('pci-subsystems', args.pci_ids)
    except (OSError, UnicodeError, ValueError) as exc:
        print(f'error: {exc}', file=sys.stderr)
        return 1
    path = args.output_dir / 'pci-ids.json'
    table, changes = repair_lossy(json.loads(path.read_text()), pairs, subsystems)
    pbytes = encoded(table)
    usb = args.output_dir / 'usb-ids.json'
    if len(pbytes) + (usb.stat().st_size if usb.is_file() else 0) > MAX_JSON:
        print(f'error: combined JSON size exceeds {MAX_JSON}', file=sys.stderr)
        return 1
    path.write_bytes(pbytes)
    for key, (old, new) in changes.items():
        print(f'{key}: {old!r} -> {new!r}')
    print(f'repaired {len(changes)} lossy labels; PCI IDs: {len(table)} ({len(pbytes)} bytes)')
    return 0


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inf_dir', nargs='?', type=Path, default=os.environ.get('CIUKIOS_INF_DIR'))
    parser.add_argument('--output-dir', type=Path, default=ROOT / 'assets/hwids')
    parser.add_argument('--pci-ids', type=Path, default=ROOT / 'build/downloads/pci.ids')
    parser.add_argument('--usb-ids', type=Path, default=ROOT / 'build/downloads/usb.ids')
    parser.add_argument('--repair-lossy', action='store_true',
                        help='apply the lossy-description rule to the committed pci-ids.json (no INF collection)')
    args = parser.parse_args(argv)
    if args.repair_lossy:
        return repair_main(args)
    if not args.inf_dir:
        parser.error('provide INF_DIR or set CIUKIOS_INF_DIR')
    root = Path(args.inf_dir)
    if not root.is_dir():
        parser.error(f'not an INF collection directory: {root}')
    try:
        pci_ids = read_snapshot('pci', args.pci_ids)
        pci_subsystem_ids = read_snapshot('pci-subsystems', args.pci_ids)
        usb_ids = read_snapshot('usb', args.usb_ids)
    except (OSError, UnicodeError, ValueError) as exc:
        print(f'error: {exc}', file=sys.stderr)
        return 1
    scope = json.loads((ROOT / 'assets/hwids/retro-scope.json').read_text())
    allowed = {kind: {key for keys in scope[kind].values() for key in keys}
               for kind in ('pci', 'usb')}
    qualified_only, subsystems, lossy_only = {}, {}, {}
    infs, pci, usb = collect(root, scoped=True, allowed=allowed, qualified_only=qualified_only,
                             subsystems=subsystems, lossy_only=lossy_only)
    pci = native_names(pci)
    pci, usb = database_names(pci, usb, pci_ids, usb_ids, scope, qualified_only, lossy_only)
    pci = subsystem_names(pci, subsystems, scope, lossy_only['subsystems'], pci_subsystem_ids)
    pbytes, ubytes = encoded(pci), encoded(usb)
    if len(pbytes) + len(ubytes) > MAX_JSON:
        print(f'error: combined JSON size {len(pbytes) + len(ubytes)} exceeds {MAX_JSON}', file=sys.stderr)
        return 1
    args.output_dir.mkdir(parents=True, exist_ok=True)
    (args.output_dir / 'pci-ids.json').write_bytes(pbytes)
    (args.output_dir / 'usb-ids.json').write_bytes(ubytes)
    print(f'INF files: {len(infs)}; PCI IDs: {len(pci)} ({len(pbytes)} bytes); USB IDs: {len(usb)} ({len(ubytes)} bytes); combined: {len(pbytes)+len(ubytes)} bytes')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
