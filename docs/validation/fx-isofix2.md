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
