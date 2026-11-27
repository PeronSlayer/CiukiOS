# fx-integfix6 — display policy suites after the gpuhist, i740, Voodoo and R300 merges

Host evidence only (2026-11-26, integration head `df38db82b`); no image, no
emulator, no hardware. Directive: `docs/directives/fx-integfix6.md`. The
implementation report with the exact commands and exit codes is
`build/codex/integfix6-report.md` (not tracked).

## Primary sources

- Windows 98 Resource Kit (owner's read-only copy, `build/rskt`): chapter 24
  `wrkc24_3.htm` "Display Driver Overview" (one minidriver per display
  adapter over the DIB engine, generic VGA when a driver fails); chapter 31
  `wrkc31_5.htm` (`HKEY_CLASSES_ROOT` holds the registered property sheet
  handlers).
- Microsoft, [How to Register and Implement a Property Sheet Handler for a
  Control Panel Application](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-register-and-implement-a-property-sheet-handler-for-a-control-panel-application):
  Mouse and Display accept property sheet handlers, registered under
  `...\Controls Folder\<application>\shellex\PropertySheetHandlers`.
- Linux, [How To Write Linux PCI Drivers](https://docs.kernel.org/6.1/PCI/pci.html):
  `struct pci_driver` `id_table`, `probe`, `remove`, `shutdown`; the PCI core
  binds devices through the driver's ID table and method table.
- [X.Org DDX design](https://www.x.org/releases/X11R7.6/doc/xorg-server/DESIGN.txt):
  generic server services separate from each driver's entry points (1.9.3
  text; no ABI assumption).
- Repository contracts: `docs/design/display-driver-model.md` DM1, DM10,
  DM12 (and its 2026-10-23 scope amendment), `docs/design/i740-ddx-port.md`
  (round 6: `owner.c` "compiled only by host and target-object tests until
  admission"), `docs/design/gpu-historical-ports.md` (the S3V packet helper
  "is not linked or registered by the production build"),
  `docs/design/kernel-modules.md` (KM14: module sources are linked into the
  module, not VMM.ELF).

## Decisions

1. **Item 1 (nomination tables).** The four units are correctly placed: the
   designs hold them out of every image until admission, and `i740/owner.c`
   defines the same `i740_driver` as the donor `i740/driver.c`. The test's
   derivation is corrected, no unit is added to or dropped from the build:
   module sources now come from `build_kernel.py`'s `MODULES` lists (not
   every unit beside a `module.c`), and an explicit hold table accounts for
   the four units, each checked against its design's hold statement, its
   host gate (`test_i740_ddx.py`, `test_gpuhist.py`) and its absence from
   every production object. Admission removes the entry.
2. **Item 2 (DM12 names).** Generic code reaches the 3dfx add-in board only
   through board-neutral interfaces:
   - kernel: `<ciuki/display_addin.h>` descriptor, declarative table
     `drivers/video/addin.c`, dispatchers called weakly from init, the
     render3d transport, the presenter, DOS full screen, power and process
     teardown (same places, same order, same wire checks);
   - Control Panel: `apps/control/board_page.h` provider interface,
     `board_pages.h` registration, host services `pci_present`,
     `w32_registry`, `windows_file`; the page keeps its own state;
   - opengl32: `sdk/win32/opengl32/board.h`, the family adapter
     `voodoo_board.c` (private wire, identity, setting, limits, module,
     record texts byte-identical).
   The tab title stays the provider's own name table (3dfx's sheet titles),
   as a Windows 98 property sheet handler titles its page; the PCI-name
   database has no `121a:0001`/`121a:0002` entries.
3. **Allowlist.** Family directories `src/kernel/drivers/video/voodoo/` and
   `sdk/voodoo/`; family files for the board's page, settings and GL adapter
   and for `sdk/mesa-historical/trident_{loader,probe}.c`; exact lines for
   the two declarative registrations and the current ATA identity line
   (with AMD).

## Results

See the report's verification table. Repository gates outside the directive
that fail on the unmodified head as well: the native-layout classification
(21 unclassified hits in files this change does not touch) and
`scripts/gen_log_schema.py --check` (the committed table is not current on
the head; this change adds 4 lexicon literals and no tag, key or pattern).
