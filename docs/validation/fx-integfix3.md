# Integration metadata corrections

The release inventory follows the actual build inputs: Mesa's i915 recipe
compiles libdrm_intel 2.4.33, and `I915_LINK` enables the Linux i915 module.
Their corresponding sources belong in `CIUKIOS.TXZ`, with the retained notices
installed in `/system/licenses`. The newer Nouveau module and DDX remain
unshipped while `NOUVEAU61_LINK` is false; their source inventories do not
claim runtime qualification.

Research checked before implementation:

- [libdrm upstream releases](https://dri.freedesktop.org/libdrm/) provide the
  [2.4.33 archive](https://dri.freedesktop.org/libdrm/libdrm-2.4.33.tar.bz2)
  pinned by `third_party/libdrm-intel/UPSTREAM.json`. Its retained per-file
  copyright and permission notices are in `NOTICE.txt`; preserve them.
- [Linux licensing rules](https://www.kernel.org/doc/html/v6.1/process/license-rules.html)
  distinguish the kernel's GPL-2.0 licence from compatible per-file grants.
  Retain both GPL and MIT texts for i915, plus its aggregated original notices.
- [Linux v6.12 MII header](https://raw.githubusercontent.com/torvalds/linux/v6.12/include/uapi/linux/mii.h)
  carries David S. Miller's copyright and `GPL-2.0 WITH Linux-syscall-note`.
  The existing image mappings already retain its README, GPL and exception;
  add its missing credits entry without changing the grant.

The private-payload contract is [private-payloads.md](../design/private-payloads.md).
Acceptance must use the same discovery rules, including the environment override
and `none`, without adding local payload manifests or bytes to tracked files.
The Quake III acceptance installer moves out of the reserved installer store into an owner-local
`/Programs/Quake III Arena Demo/Q3ADemo.exe` payload and retains all
installation, disk, exit and sustained-play checks. Its absence is `not_run`.

The public roadmap follows the beta overview and the diary decisions on beta
scope and Semantic Versioning. Implemented features and image/hardware
qualification are stated separately; no F-step is newly declared qualified.
Exact host commands and results are in `build/codex/integfix3-report.md`.

Host verification: credits (10), release inventory/dry run (20), private
payloads (18), version (11) and public CD exclusion (1) pass. The acceptance
suite runs 182 tests: two HTTP fixture tests cannot create sockets in this
sandbox; excluding exactly those two gives 180 tests passing with the existing
optional Wine test skipped. All runs are sequential at nice level 19.

The supplemental About suite has one pre-existing golden failure: 36 of 73
frames differ from the stored pins with both HEAD's credits and the corrected
credits. All 73 HEAD-versus-patch frames are byte-identical. No golden was
changed. The other eight About tests pass. The comparison hashes are retained
in `build/codex/integfix3-about-comparison.json`; rendered frames and temporary
comparison sources were removed. This is host renderer evidence only.
