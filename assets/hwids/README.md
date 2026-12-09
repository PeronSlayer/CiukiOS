# CiukiOS hardware identification names

`pci-ids.json` and `usb-ids.json` contain bus ID pairs and ASCII device names
of at most 64 characters. Labels never select drivers or authorize hardware
access. The Control Panel loads each table lazily from `/System/hwids/`.
The display families' pairs are also compiled into
`sdk/win32/opengl32/adapter_names.inc` (`scripts/win32/adapter_names.py`;
`--check` fails when it is stale): the adapter description Direct3D
(`gl_adapter_query`) and user32's `EnumDisplayDevices` `DeviceString`
report (fx-d3d89 rounds 2 and 3).
No Windows driver binary or INF file is copied into the repository or image.

## Reproduction and snapshots (f2-123)

Generated on 2026-10-23 from the owner's read-only **Ultimate Windows Driver
Pack (for vista,xp,98,95,me,2000,2003)** collection (909 case-insensitive INF
files), plus the public PCI and USB ID repositories. Run:

```sh
python3 scripts/build_hwids.py /path/to/INF-collection
```

`CIUKIOS_INF_DIR` can supply the positional argument. `--output-dir`,
`--pci-ids` and `--usb-ids` override paths. The generator requires exact pinned
snapshots (default `build/downloads/pci.ids` and `build/downloads/usb.ids`):

| Database | Original version | SHA-256 |
| --- | --- | --- |
| PCI | 2026.10.01 | `4f020f031d1f2d011b2a656a191519a056cb9744229551aed2cf7f90dfc2e18a` |
| USB | 2026.06.26 | `34b2b2289508a866cf38b96e54b37ac52c0ab7ce8361a56116af24e3fd094421` |

The original snapshots were copied from this workstation's hwdata package.
Direct upstream downloads failed DNS resolution in the implementation sandbox.
Do not substitute an unpinned current download; snapshot changes require an
explicit generator pin update. The raw databases stay ignored under
`build/downloads/`. [Notices](../../docs/licenses/hwids-NOTICES.txt) credit
both upstreams and hwdata; the notices and GPL text are installed in the image.

## Selection and precedence

The parser resolves neutral `[Strings]` first, then stable sorted locale
sections, handles UTF-16 and continuations, and accepts literal, quoted,
token and mixed descriptions in Manufacturer model sections and decorations.
Minimal INFs without Manufacturer may use `[Models]`. IDs in registry,
Strings, ControlFlags or install sections do not count. Duplicates choose the
shortest name, then case-insensitive lexical order, then bytewise order.

Scope is the requested classes: display, multimedia, network, storage,
bridges, serial bus/USB, input and communication. Recognized INF setup
classes are enumerated in `scripts/build_hwids.py`; System is mixed and only
explicit bridge/SMBus/USB/LPC/AGP/root-port function descriptions or individually
scoped pairs survive. Bluetooth is communication; biometric and smart-card
readers are input. Unknown
classes are omitted unless the pair is explicitly classified.

Neither public database maps individual device pairs to device classes.
`retro-scope.json` therefore lists individual public-source pairs by class,
covering the display-family contract, the baseline sample and explicit common
legacy peripherals. No vendor wildcard or description keyword guesses expand
the public tables. This is a bounded naming catalogue, not an exhaustive census
of every historical peripheral. New public pairs require an explicit class.

Only unqualified hardware IDs (`PCI\VEN_v&DEV_d`, `USB\VID_v&PID_p`) name a
pair. A row qualified by `&SUBSYS_`, `&REV_`, `&CC_` or `&MI_` matches only that
subsystem, revision, class or interface (Microsoft, Identifiers for PCI Devices
and Standard USB Identifiers), so it never names the pair (fx-areafix2: IBM's
`SUBSYS_022D1014` row named every ICH3 PRO/100 VE `8086:1031` "iSeries 2892
10/100 Ethernet Port"). A pair an INF names only through qualified rows takes
the public database's device line, as pciutils names a device by its device
line and uses a subsystem line only when subvendor and subdevice both match;
without one, a retro-scope pair falls back to the shortest qualified label
(ATI's family names of secondary display functions) and any other pair stays
unnamed. Public labels use the vendor's bracketed short name or its name
without the company form and end at a word boundary within 64 characters.

Subsystem names keep their own keys, `"vvvv:dddd:ssss:SSSS"` (vendor, device,
subvendor, subdevice, from `&SUBSYS_ssssvvvv` rows qualified by nothing else).
They are emitted only for `retro-scope.json` pairs and only where the name
differs from the pair's: 2,258 keys, PCI table 66,743 -> 213,327 bytes
(combined 79,305 -> 221,497; every named pair would exceed the 400 KiB
ceiling). Windows names a device by its most specific matching hardware ID,
so every runtime lookup (About, Control Panel Device Manager and Display,
the hardware report) tries the subsystem key with both subsystem IDs, then
the device key. Keys are matched with their closing quote, so a device key
never matches inside a subsystem key.

### Lossy INF descriptions (fx-d3d89 round 3, 2026-12-08)

Labels are ASCII, and `ascii_text` drops every non-ASCII character. That is
harmless for symbols (`®`, `™`) but not for letters: a Spanish-localized
Matrox INF in the collection describes its models as "Matrox G400/G450 -
Español", which became "Matrox G400/G450 - Espaol" on 70 Matrox keys (4 display
pairs, 66 subsystems; Control Panel, About and Direct3D's adapter name showed
it). A description whose folding drops a letter (Unicode category L*,
`build_hwids.lossy`) now names nothing:

- a pair it alone names takes the public database's device line (UTF-8
  decoded, `public_label`); without one, a retro-scope pair takes the
  description with its letters transliterated (canonical decomposition
  without combining marks: `ñ` -> `n`);
- a subsystem it alone names takes the public database's subsystem line
  (`parse_subsystem_ids`: subvendor's vendor name and subsystem name, as
  `lspci -v` prints it) when that differs from the pair's label; otherwise
  it gets no key and the runtime names it by its pair.

The INF collection is not available on the integration hosts, so the
committed table was repaired with the same rule by
`python3 scripts/build_hwids.py --repair-lossy --pci-ids <pinned pci.ids>`
(`repair_lossy`: a label ending in " - " plus the folded spelling of a
localized package's language name, `LOCALE_TAGS`). Result with the pinned
2026.10.01 snapshot: the 4 pairs became "Matrox Electronics Systems MGA
G200", "... MGA G200 AGP", "... MGA G400/G450", "... Millennium G550"; 54
subsystems took their pci.ids lines and 12 without one were removed (3,540 ->
3,528 keys, 213,341 bytes). A second run changes nothing.

INF names win for every included pair, including scoped System devices.
Next come `native-pci-ids.json` reference labels (six native NICs plus i740 PCI
and QEMU/Bochs VGA). Public database names fill remaining scoped gaps.
The AudioPCI names formerly maintained by hand are now reproducibly supplied
from pci.ids. Native NIC provenance remains in `docs/validation/f6-08-nic-drivers.md`;
new reference-label sources are in the notices.

The class restriction and Models-only parsing intentionally remove unrelated
and non-model rows from the older table. A current validation record and
coverage counts are in `docs/validation/f2-123-hardware-names.md`.

## Format and size

The JSON stays flat, sorted, unescaped ASCII compatible with the existing
Control Panel scanner. Its combined 400 KiB ceiling remains enforced before
writing either output; neither runtime memory limits nor loaders change.
The two resident text allocations together cost file sizes plus two trailing
NUL bytes (excluding allocator and stdio overhead). This is an allocation
calculation, not a measurement of the full Control Panel process.
