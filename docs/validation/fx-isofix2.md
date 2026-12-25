# First-boot bundled games and Setup media availability

The Windows 98 Resource Kit, chapter 2 (Setting Up Windows 98,
`wrkc02_5.htm`) distinguishes optional components from the system and allows
them to be installed later. Appendix D (`wrkappd_1.htm`, OptionalComponents)
defines selection through the source INF component descriptions. Both were
consulted in the owner's read-only `build/rskt` extraction. Microsoft's
[KB188125](https://ftp.zx.net.nz/pub/archive/ftp.microsoft.com/MISC/KB/en-us/188/125.HTM)
documents the independent installation choices and later Add/Remove Programs
operation. These are Windows 98 Setup references, not NT subsystem behavior.

Setup already streams the CD manifest into per-component file counts. Use
those counts to filter initial answers, restore defaults and the component
page; never infer availability from an edition label. Omit absent optional
components, and apply the existing dependency rules to the remaining choices.

The directive's Base/no-games premise differs from the implementation:
`build_dos_image.py` embeds five bundled DOS titles in UNIFIED.IMG;
`build_image.py` includes them and their notices in Base. The separate Games
edition adds twenty titles. Preserve both. A manifest with no games records
must omit that Setup choice; current Base's game records still make it
available. Its existing f9-setup-install mask (0x5f) therefore stays valid.

The kernel already converts a missing game (ENOENT) into a successful absent
query. The first-boot registrar must skip only successful queries with no
installed titles; service and registry errors remain failures. The desktop's
initial links scan also queries the shared, exclusive catalogue reader before
the wizard starts. EBUSY is transient contention: retry on later wizard ticks
within the existing step deadline, without blocking or relaxing that deadline.
Report query, registry-open and registry-write errors distinctly. The original
lead trace has no errno, so the exact failing operation in that run still
needs the instrumented integration run; contention is a reproducible failure
path, not a retrospectively measured errno.

Host evidence and integration commands are recorded in
`build/codex/isofix2-report.md`. No QEMU or image build is run by the implementer.

Round 2 preserves these choices. The source-driven optional-component model
also requires the CD producer to describe its CD-only payloads. The full
FluidR3 bank is staged under a numbered `COMPONEN/` name, outside the boot
image, so boot-image records alone do not describe availability. Generate
component metadata for every staged optional file from the catalogue's
logical destination and `cd-components.json`'s existing eligibility rules.
Control Panel catalogue IDs (for example `developer`) are not necessarily
Setup component IDs (`devtools`); do not copy them blindly. Include CD-only
files in the producer's component inventory, and keep source archives in
the sources component. Setup can then keep its absence filter without hiding
present payloads. Audit all optional catalogue rows, both layouts, and the
canonical default mask `0x5f` using the production manifest writers and parser.

The Microsoft Resource Kit passages and original Microsoft KB188125 article
above were rechecked for this correction. They support independent optional
selections; the mapping to CiukiOS's manifest remains an implementation
decision, not a claim about Windows' internal media format.

Retain the last logged query errno separately for each bundled game across
retry ticks, so alternating contention does not repeat diagnostics. A changed
errno is still reported. Regenerate the Hardware Report record schema from
the final sources so these diagnostics survive its declared-record filter.
The host filter regression found that `query=` is always personal text, even
when printed as a number. Name the numeric catalogue ID `game_id=` instead;
retain the privacy rule and keep IDs/errno available in collected reports.

Round 3 accounts for installation destinations, not the number of copies on
the medium. Numbered `COMPONEN` files whose destination, component, size and
digest match a boot-image file remain described for Control Panel, but do
not acquire another Setup copy destination. CD-only files acquire an explicit
`physical_path`, using the existing native-layout projection on layout 1.
Both Setup's size reader and libsetup must select that same inventory. This
also closes the existing omission of the selected CD-only soundfont from
libsetup's copy/verification passes; availability and defaults stay `0x5f`.
CD-only records carry their catalogue file index. After copying and verifying
them, Setup clears only their initial absent bits in `SFC.CMP`, preserving
the catalogue fingerprint and the other verification bits, then flushes and
reads back the state before publishing the installed volume. Without this,
Control Panel would report the newly copied bank as an incomplete job.
Generated boot configuration/state/log/hardware/pagefile records are excluded
from immutable payload accounting, as in the transaction. Empty files need
no data clusters. The final transaction still separately budgets generated
files, directories, FAT metadata and the pagefile reserve.

The Resource Kit passages above and original Microsoft KB188125 were read
again. Microsoft's [disk-space list documentation](https://learn.microsoft.com/en-us/windows/win32/setupapi/using-the-disk-space-list)
and [SetupAddToDiskSpaceList](https://learn.microsoft.com/en-us/windows/win32/api/setupapi/nf-setupapi-setupaddtodiskspacelistw)
describe estimates in terms of copy operations and destination file sizes.
The current API page targets XP and later; it is supporting guidance for
destination accounting, not evidence about Windows 98 internals. CiukiOS's
manifest projection and duplicate validation are implementation decisions.
