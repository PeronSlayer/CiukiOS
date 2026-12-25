# F2-47 system registry

Contract recorded and self-reviewed before implementation on 2026-10-13.

> **Superseded in part by user security** (sec-user-06 reconciliation, 2026-10-28). The machine roots (System, Programs) and the
> Win32 machine hive are written only by administrators through the SYSTEM registry broker; per-user
> state binds to the profile and native libreg uses the broker transport (A1-9)
> ([registry and per-profile state](user-security-contract.md#62-registry-and-per-profile-state)). Registry Checker backup,
> restore and repair are broker operations ([sec-sysvc2 amendment](user-security-kernel.md#system-jobs-sealed-boot-settings-and-registry-checker-sec-sysvc2-amendment-2026-10-28)).
> Runtime: sectest `machine-registry` (su-04-roles, acc-accounts item 14); self-test
> `security.registry_backup` (S2-6).

Research and repository comparison:

- [Microsoft registry structure](https://learn.microsoft.com/en-us/windows/win32/sysinfo/structure-of-the-registry)
  defines keys containing both values and subkeys, with case-insensitive names.
- [Microsoft registry value types](https://learn.microsoft.com/en-us/windows/win32/sysinfo/registry-value-types)
  and [registry import/export](https://support.microsoft.com/en-us/topic/how-to-add-modify-or-delete-registry-subkeys-and-values-by-using-a-reg-file-9c7f37cf-a5e9-e1cd-c4fa-2a26218a1a23)
  motivate typed values and branch exports. Ciuki uses the owner's UTF-8 text
  dialect below, not Windows binary hives or a Win32 API compatibility promise.
- [POSIX rename](https://pubs.opengroup.org/onlinepubs/9799919799/functions/rename.html),
  [fsync](https://pubs.opengroup.org/onlinepubs/009695399/functions/fsync.html) and
  [durability rationale](https://pubs.opengroup.org/onlinepubs/9799919799/xrat/V4_xbd_chap01.html)
  distinguish replacement visibility from durability.
- Name comparison follows Windows (fx-regcase, contract change approved by the
  owner on 2026-12-18; see [Registry name comparison](#registry-name-comparison-fx-regcase)).
  Spelling is preserved, normalization is not applied. It replaced the pinned
  Unicode 16.0.0 full default folding of the original contract.

Checked code: `apps/desktop/settings_io.c` writes a temporary, flushes, fsyncs,
then renames, with an unlink fallback. `vfs_rename` in `src/kernel/fs/vfs.c`
uses `fat_rename`, which rejects replacement with EEXIST. The registry must
retain a backup and a durable intent record instead of unlinking the old root.
`ciuki/devices.h` supplies the bounded, retained inventory already used by
Control Panel; querying Hardware must never probe or configure a device.
`libdeskui` already implements tree/list views, input and file dialogs.

## Registry name comparison (fx-regcase)

Owner decision 2026-12-18 (contract change): registry key and value names compare as Windows compares them,
replacing Unicode full case folding. Review r5 of fx-f9update (finding 3) found that full folding made `.j<U+017F>`
resolve to HKCR\.js and `.ln<U+212A>` to `.lnk`, which Windows never does.

Research (each source read for this change):

- Windows 98 Resource Kit, "Understanding the Registry Structure" (`wrkc31_4.htm`, the owner's media): key names
  "are case-aware, but are not case-sensitive". Windows 98's registry and shell are ANSI (code page 1252), so the
  characters at issue (U+017F, U+212A, U+FB00-FB06) cannot be written in a Windows 98 key name at all.
- Microsoft Learn, [Structure of the Registry](https://learn.microsoft.com/en-us/windows/win32/sysinfo/structure-of-the-registry)
  (updated 2025-04-15): "Key names are not case sensitive." It does not define the case mapping.
  [RtlUpcaseUnicodeChar](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlupcaseunicodechar)
  (updated 2024-02-22) "converts the specified Unicode character to uppercase", one WCHAR to one WCHAR;
  [RtlCompareUnicodeString](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/wdm/nf-wdm-rtlcompareunicodestring)
  with CaseInSensitive TRUE: "case should be ignored when doing the comparison". Neither page lists the table.
- ReactOS `sdk/lib/cmlib/cmname.c` (master `57f246028d7c`, an NT-compatible configuration manager):
  `CmpCompareCompressedName` compares a name unit by unit as `RtlUpcaseUnicodeChar(c1) - RtlUpcaseUnicodeChar(c2)`;
  `CmpFindNameInList` (value names) uses `RtlCompareUnicodeString(Name, &SearchName, TRUE)`.
- Wine 10.0 (`build/external/wine-10.0`, VERSION "Wine version 10.0"): `dlls/ntdll/locale.c`
  `RtlUpcaseUnicodeChar` and `RtlCompareUnicodeStrings` (case-insensitive: `casemap(UpperCaseTable, c)` per unit,
  then the length difference); the registry server's `server/registry.c` `find_subkey` and value lookup use
  `server/unicode.c` `memicmp_strW`, per unit through the lowercase half of the same `nls/l_intl.nls`.
  `tools/make_unicode` (`dump_intl_nls`, `remove_linguistic_mappings`) builds that table from UnicodeData simple
  case mappings, keeping only mappings that round-trip, so U+017F (upper S, lower of S is s) and U+212A (lower k)
  are dropped: in Wine no non-ASCII unit maps to ASCII.
- ntfs-3g `libntfs-3g/unistr.c` (`edge` `54f904ce9ac2`), `ntfs_upcase_table_build`: "This is the table as defined
  by Windows XP" (run, duplicate and single tables), plus the Vista and Windows 7 additions in `newuppercase[]`,
  with the MD5 of each Windows version's NTFS `$UpCase` file (XP `6fa3db2468275286210751e869d36373`). An NTFS
  volume's `$UpCase` is the formatting system's uppercase table, so it is the XP `RtlUpcaseUnicodeChar` table.

Decision and implementation: one UTF-16 unit at a time after the Windows XP uppercase table, as
`RtlCompareUnicodeString(..., TRUE)` does, with no expansion and no normalization. `sdk/libreg/upcase.h` holds the
table (88 runs, 636 mappings) and `ciuki_reg_name_same`; it is the one implementation of `apps/w32srv` `wr_equal`
(Win32 registry, its atoms and hive file names), `sdk/libreg` `reg_name_equal` (native libreg, REGEDIT, the
desktop's private master instance, the kernel's `System\Audio` reader in `src/kernel/audio/registry_master.c`),
the desktop clipboard's registered format names (atoms, `apps/libdeskui/clipstore.c`), the driver-pack ownership
records (`sdk/private/registry_names.h` `ciuki_reg_compare`, used by the NDIS package manifest, the install
transaction's registry effects and the Win32 registry's ownership checks; it adds only the system-ACP/UTF-8
boundary and whole-component prefixes, final-round merge of fx-ndis 2026-12-19), and, read from the same
header, the identity of the generators that merge component registration rows (`scripts/win32/registry_names.py`:
`wsh_registration`, `msi`, `wine_dx81`, `wine_help`; their output order stays `str.casefold`). Names are stored as
UTF-8, so a supplementary character (two surrogate units without a mapping) equals only itself, and ill-formed
UTF-8 never matches. XP rather than a later table: the XP table is the one the 1998-2004 target generation used;
the Vista/Windows 7 additions and Wine's Unicode 16 table only add mappings among non-ASCII letters (Wine's table
contains every XP mapping except U+03C2, final sigma, which XP maps to U+03A3).

Properties, proved by `tests/host/test_registry_names.py`: the C table's 65,536 units have the XP `$UpCase` MD5;
ASCII maps a-z only; no unit at or above U+0080 maps below it (U+017F, U+0131, U+0130, U+212A, U+00DF, U+1E9E and
U+FB00-FB06 map to themselves); UTF-8 lengths are kept; surrogates map to themselves. Consequently, against an ASCII
name the comparison is exactly ASCII case-insensitive: `sdk/libreg/extfold.h` (round 5's helper for the program,
script and shortcut decisions of Mail, the desktop, Files, Control Panel, Program Manager, the Start menu, link
repair, areatest and the WSH host) reduces to that, and every remaining ASCII `strcasecmp` of an ASCII extension
already agrees with HKCR, including shell32 `icons.c` and `apps/desktop/catalog.h`. `x.JS` is still a script;
`x.j<U+017F>` and `x.ln<U+212A>` are not `.js` or `.lnk`, here as on Windows XP.
`tests/host/test_extension_fold.py` keeps the round-5 source guard (now also through `property_suffix` and
`fm_same_path`, and over the C that `scripts/win32/*.py` generates).

Existing hives: `tests/host/test_registry_names.py` builds with the production w32srv code the machine hive with
every component default, the hardware branch (a secondary-master CD-ROM), the single-user profile hive and a
secured server's primary and mounted `HKU\<SID>` hives (7,381 keys and 7,997 value names, all ASCII) and the
image's native roots, and finds the same partition of their names under full folding and under this comparison,
every name found under its ASCII case variants and no two siblings equal. Built with the code before this change
and after it, the hive dumps and the written `.CRG` files are byte-identical, also when each reloads the other's
files (fx-regcase report). No stored order depends on the comparison: the Win32 registry enumerates in insertion
order, libreg serialises in list order, the CREG writer keeps creation order with its ASCII-only name hash, and
RunOnceEx sections are ordered by ASCII `strcasecmp`.

## Single-shot Win32 broker exchange (fx-regrpc)

Research: Microsoft's [RegQueryValueExA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regqueryvalueexa)
and [RegEnumValueA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regenumvaluea)
return value data and its exact length; application buffer errors must remain
distinct from transport paging. [RegSetValueExA](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regsetvalueexa)
changes a value, while [RegFlushKey](https://learn.microsoft.com/en-us/windows/win32/api/winreg/nf-winreg-regflushkey)
waits for hive persistence. These API references describe current Windows;
the owner's Windows 98 Resource Kit `wrkc31_4.htm` supplies the historical
key/value/type model. Neither specifies Ciuki's private RPC framing.

Repository comparison: ntdll's `registry_broker.h` always used
BEGIN/PART/COMMIT/READ; libreg's `reg_remote_win32` used `RB_WIN32` only for
fixed-size replies. Both can use a single `RB_WIN32` for every request up to
`RB_BODY_MAX`. The broker dispatches once into its existing bounded reply
buffer, returns the whole reply if it fits, and otherwise retains it on the
authenticated link and returns the existing 32-byte COMMIT descriptor.
Clients distinguish that descriptor from a Win32 reply (at least 40 bytes)
and fetch only `RB_WIN32_READ` pages. A transport failure closes the link
without replay. Larger requests keep the staged upload. All pages keep the
existing current-identity check; disconnect releases the retained reply.
An unfinished reply or upload prevents a second operation on the link.

This is a private protocol extension; the public ABI is unchanged. Preserve
`win32_dispatch`, role/profile checks, Win32 errors, the lazy writer and
explicit FLUSH, and every [C2 durability boundary](win98-class-resource-management.md#c2-ordering-errors-and-removable-media-s05s07s08).
No fsync or publication rule changes are part of this transport optimization.
This extends the earlier fixed-reply restriction in
[startup-programs.md](startup-programs.md) to variable replies too.

The production ntdll/broker host fixture performs 200 repetitions of
OPEN/SET/QUERY/ENUM_VALUE/CLOSE: 1,000 calls used 4,000 logical RPCs before
the change and 1,000 afterwards (4.00 to 1.00 RPCs/call). Channel fragments
are not counted as independent RPCs. ntdll records `registry-rpc` diagnostics
every 256 calls with `calls=256,rpcs=N`; the fixture verifies the one-RPC
records. The production desktop/ACCOUNTS/REGISTRY fixture reports 11 registry
and 86 account RPCs for empty startup under administrator, Standard and Guest.
Functional assertions completed, but these two ASan/UBSan harnesses cannot
exit green here: LeakSanitizer's final process inspection is blocked by the
sandbox. Keep leak detection enabled and rerun them on the lead's host before
integration; these measurements do not qualify an image or its timing.

## Namespace and bounds

Roots: System, Desktop, Programs, Users (persistent), Hardware (volatile,
read-only). Root spelling is canonical. Public operations take a root handle
and a full `Root\Sub\Key` path; the root itself is a key. Key components and
value names are valid printable UTF-8, at most 64 Unicode scalar values (256
bytes), without control characters. Key components cannot contain `\`, `[` or
`]`, or leading/trailing spaces. Value names may contain these characters;
quoted names escape syntax punctuation. Empty names are allowed for default
values. Maximum depth is 16 components including the root. UTF-8 overlong
sequences, surrogates and out-of-range scalars are rejected.

A root is limited to 256 KiB serialized text, 1024 keys and 4096 values. Strings
are UTF-8, at most 4096 bytes; binary values at most 4096 bytes. Integers are
signed int32; booleans are exactly true/false. Limits are checked before any
persistent mutation. Names compare case-insensitively as Windows does (below); data does not.

## Text storage and SDK

`/System/Registry/<Root>.reg` lives on the settings volume (the current system
volume). `reg_open_root_at` permits a caller-selected directory, including host
fixtures. Missing roots open as empty trees; reads do not create files.
Example (LF or CRLF accepted):

```ini
; ciuki-registry generation=1
; User comment
[System\Version]
name = "CiukiOS"
version = "0.9.0-pre-alpha"
build = "git hash"
[System\Identity]
Tagline = "Classic computing, one woof at a time."
[System\Example]
count = -123
active = true
bytes = hex:00ff
"name with = punctuation" = "line\nquote\"backslash\\"
```

Strings and quoted names support `\\`, `\"`, `\n`, `\r`, `\t`. Unquoted names
are trimmed; hex has an even number of digits. Blank lines and leading `;`
comments are accepted; trailing `;` comments outside strings are retained.
Comments are collected in encounter order and rewritten before the sections,
so their wording survives while association/spacing is best effort. The
reserved generation comment is emitted exactly once; absent means generation
zero for manually created files. Duplicate sections merge; duplicate values
use the last occurrence. Malformed documents fail as a whole (EINVAL).

The SDK installs `libreg.a` and `ciuki/registry.h`. Open/close, typed get/set,
create key, delete value or recursive branch, immediate-child/value enumeration,
branch export, root-scoped merge import and generation polling are synchronous.
Functions return 0 or -1 with errno; enumeration ends with ENOENT, type mismatch
is EINVAL, insufficient caller buffer is ERANGE, limits are E2BIG, Hardware
mutation is EROFS. Buffer-size queries for strings/binary are supported.
`reg_get_text` and `reg_set_text` expose the same typed literal dialect for the
editor. Paths always include the handle's root. Deleting a root is forbidden.

Import fully parses and validates one root before writing; foreign roots,
Hardware imports and mixed-root files fail without changes. Export contains the
selected key and all descendants, and uses the same durable replacement path.
Import merges, retaining unrelated keys; export is not a deletion script.
Export to registry storage/journal filenames is rejected to avoid bypassing
root generation or Hardware protection. File paths are absolute.

## Replacement, recovery and generation

Every change reloads the latest root, applies one operation to an isolated
tree, serializes, then checks the on-disk generation again before committing.
A changed generation returns EAGAIN; callers retry the operation. Stale handles
therefore apply edits to the latest root without losing unrelated values. The
committed generation increases once per mutation, including import; creating an
existing key is a no-op;
UINT64_MAX is reserved as the polling error result. Readers refresh on access.

**Grouped reads (`reg_hold`, fx-animfluid round 4).** A refresh is not free:
it runs the recovery checks (the `.txn` journal, the `.bak` and `.new`
files: four path operations that normally fail) and reads the whole root
file. A reader that takes many values of one root in a row therefore paid one
refresh a value; the trial machine's Control Panel read its 20-value sound
scheme that way before its first frame (`tests/host/registry_test.c` `hold`:
40 file opens for 20 unheld reads, 0 held). `reg_hold(root)` refreshes once
(not at all on a handle that was just opened and has not been read) and,
until the matching `reg_release`, `reg_get_*` and `reg_enum_*` answer from
that loaded tree. Holds nest; closing a held root needs no release.
Mutations and `reg_generation` still refresh and check the disk generation,
so the one-writer rule and the EAGAIN retry are unchanged. A held handle can
miss another writer's change for the length of the hold, exactly as two
unheld reads can between each other: hold for a group of reads, never across
a wait for the user. Users: the sound scheme (`sound_storage.c`), the saved
mixer levels (`master_storage.c`), the StartUp selections (`startup.c`), the
AutoPlay choices (`autoplay_registry.c`), the Control Panel's registered
owner (`apps/control/main.c`), and since fx-animfluid round 5 the first-boot
check of the bundled games (`apps/desktop/firstboot_games.c`: four values a
game on the `Programs` root; the writes stay outside the hold) and the Welcome
window's settings (`apps/accessories/welcome_main.c`: three values). The
Registry Editor keeps reading unheld: refreshing on every read is its point.

`reg_hold`/`reg_release` are part of the public SDK header
`<ciuki/registry.h>` (lead decision 2026-11-22): any program that reads a
group of values of one root may use them, under the rules above. A failed
`reg_hold` (it returns -1 with errno, no hold taken) leaves the reads unheld,
so a caller may simply read on.

There is no interprocess lock: **one writer per root at a time** is mandatory,
including the Registry Editor and the owning application. The generation check
is stale-state detection, not a compare-and-swap. Same-handle concurrent calls
also require caller serialization. Recovery itself is a writer: accesses to a
root with an active journal must follow the same exclusive-access rule. Manually editing a live file must advance
its generation. Root transactions are independent, with no cross-root atomicity.

Write `<path>.new`, flush and fsync; write and fsync `<path>.txn` containing the
new generation, length and checksum; sync its parent directory on POSIX before
installation. On a POSIX host rename replaces atomically.
On native EEXIST, rename the old file to `<path>.bak`, then rename the new file
into place. Fsync the installed file (native FSYNC flushes volume metadata), and
sync the parent directory on POSIX hosts. Remove intent and backup only after
installation is durable. Errors retain recoverable artifacts; success means
the installed document is durable. No old root is unlinked before replacement.

Open/read/write recovers pending transactions: a complete new/current document
must match the intent generation, size and checksum before roll-forward; otherwise
restore the valid backup or keep the old canonical file. A partial `.new`
without durable intent is discarded. Invalid recovery candidates never replace
a valid root. Unrecoverable intent returns EIO with artifacts retained. This is
a recovery journal, not a general filesystem journal. Native replacement has a
brief missing-canonical interval; it cannot promise POSIX atomic visibility or
arbitrary FAT power-loss repair. QEMU/hardware durability qualification belongs
to the lead, outside this host-only directive.

## Hardware

Build a read-only tree from the boot-generated devices API, lazily materialized
on opening the root and refreshed by inventory generation. `Hardware\PCI\bb:dd.f`
contains vendor, device, PCI class/subclass/prog-if, driver, state, name, reason
and resources. Resource entries record type/flags and 64-bit hexadecimal start
and end strings (end exclusive; unknown size remains explicit).
`Hardware\Display`, `Hardware\Audio`, `Hardware\Network` contain counts and
per-device summaries from their existing class nodes, including firmware-first,
absent and quarantined state. PCI summaries reference the full PCI branch with a
`pci` value instead of duplicating resource keys; legacy summaries retain their
resources. This keeps the maximum 64-device inventory within the tree bounds.
Hardware generation is the devices generation;
no Hardware.reg is read, created or modified. The inventory's truncation flag is
exposed. If the API is unavailable, opening Hardware reports its error.

Amendment fx-safedisc round 2 (lead decision D3, 2026-12-08): the Win32
machine hive the SYSTEM registry broker serves is a separate tree. It is not
the native Hardware root above and does not change it. At each start, after
loading the hive, the broker publishes the Windows 98 SE Configuration
Manager keys of every ATAPI CD-ROM drive:
- `HKEY_DYN_DATA\Config Manager\Enum\<node>`;
- `HKLM\Enum\BIOS\*PNP0600\<channel>`;
- `HKLM\Enum\SCSI\<id>\<instance>`, with `SCSITargetID` equal to the unit.

These keys are volatile, never serialised, and read-only for every caller.
`RegDeleteKey` of a key holding one of them is refused as well.

Amendment fx-safedisc round 5 (lead, 2026-12-09; review R2-2): only the device
keys (the drive instance keys, the controller keys and the HKEY_DYN_DATA
nodes) are volatile and read-only. Their parents under `HKLM\Enum` (`Enum`,
`Enum\BIOS`, `Enum\BIOS\*PNP0600`, `Enum\SCSI`, `Enum\SCSI\<id>`) are made,
when absent, as ordinary persistent HKLM keys, as Windows 98's `SYSTEM.DAT`
holds them: they are written to the hive (empty) and HKLM's rules apply to
them, so programs and administrators create keys below `HKLM\Enum` again.
The keys and values are defined in
[win32-personality-contract.md](win32-personality-contract.md) (HKEY_DYN_DATA, F5).
To fill them in, the broker reads `MEDIA_CD_STATE` and sends one standard
36-byte INQUIRY per drive through `MEDIA_CD_SCSI`. INQUIRY is a read-only
identification command: it changes neither the drive nor its configuration.
A drive that does not answer is named from `MEDIA_CD_INFO`.
Host tests: `registry_test.c` mode `cd-enum`, run by
`tests.host.win32.test_registry`.

## Editor and migration

`/Programs/regedit`, labelled Registry Editor in Programs > Accessories, has
an expandable tree at left, typed values at right, search through keys/value
names/data, refresh and generation polling. New key, new typed value, edit,
recursive delete, branch export and import use toolkit dialogs. Edits, deletes
and imports require explicit confirmation. Cancellation performs no writes.
Hardware can be browsed/exported; mutation actions are disabled and also rejected
by the library. File and parse errors are shown to the user. Large values that
cannot fit the toolkit input field cannot be edited there (export/import remains
available). The UI uses the existing theme and Tango family.

No settings migration occurs here. Existing `/system/settings/desktop.cfg`,
`/system/settings/sounds.cfg`, and the audio master's dual-record persistence
at `/System/AUDIO.CFG` in `src/kernel/audio/audio_dev.c` remain authoritative. The named follow-up
**F2 registry-settings-migration** (directive number to be assigned by the lead)
will migrate these to Desktop and System\Audio, with one-time import, backward
compatibility, and UI/driver consumer changes in its own reviewed contract.

Phase-1 self-review: the replacement limitation, inventory-only Hardware,
SDK static linkage, toolkit edit limits and unchanged settings ownership above
were checked against the named production code before Phase 2. Acceptance is
host parse/roundtrip/limits/generation/recovery tests, production editor tests
through the desktop toolkit harness, `nice -n 19 make CAP= apps`, and regenerated
developer API documentation. No QEMU, commits or diary for this directive.

## F4-18 master-volume preference

F4-18 supersedes the master-volume part of the migration deferral above.
`System\\Audio` / `Master` is one int32: left percent in bits 0..7, right
percent in bits 8..15, mute in bit 16; other bits must be zero. Both channels
must be 0..100. This single libreg mutation saves a complete stereo/mute
preference without intermediate channel states. Default is 20/20, unmuted;
missing, malformed or invalid registry data falls back to validated AUDIO.CFG,
then the default. A pending System root journal also selects AUDIO.CFG for
that boot; user-space libreg retains its normal recovery protocol. The kernel
uses the same full parser, name comparison and bounds as libreg, never a second
text dialect. The desktop's delegated mixer worker saves the preference for
Control Panel, tray and Volume Control, and observes EC changes for saving.
AUDIO.CFG remains the compatibility fallback; other migrations are unchanged.
See [F4-18 research/decision](f4-18-audio-levels.md).
