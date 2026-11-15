# Native layout implementation lanes (L1–L5, drafts)

Lead: Claude; implementer: Codex. These drafts implement the approved D1–D4
and [revision-1 contract](native-layout-contract.md), not a scope expansion.
The lead reviews each written lane directive before implementation and the
substantial diff before integration. No subagents are needed for L0.

Every lane keeps layout 0 selected and the image bootable. Native writers,
aliases, new policy and migration actions remain inactive until L6 explicitly
selects a qualified generation. Decode/read support may land first; absent
new records preserve only a verified complete legacy baseline. No lane
silently enables layout 1 in Setup, the image builder or an installed system.
Each merge needs the lead's ordinary host/build integration gates; Codex
runs host tests only. Lane order is L1 -> L2 -> L3 -> L4 -> L5 -> L6; L5
consumer work can develop against L1/L3 fixtures while L2/L4 are reviewed.

## L1 — identity, folder model and private record readers

**Scope.** Implement stable folder IDs/projections and account allocation
without changing live old defaults. Preserve the 64-byte root/112-byte
descriptor budgets. Persist CAFR allocations, immutable generation selection,
old-root/suffix alias data and dual legacy/native ACCOUNT/OWNER validation.
Normal rename keeps the allocated folder. Increase the private policy trie
from 48 to the measured minimum 49 (68 target bytes per volume, two automatic
stack bytes), with offline table construction; do not publish native policy.

**Files.** apps/accounts/{codec,service,store,migration,enrollment,recovery,
owner_kernel}.c; src/kernel/fs/{owner_wire,owner_store,owner_checkpoint,
owner_roots,security_policy}.c and private headers; src/kernel/proc/security.c.
Add private folder/record modules as needed; config/native-layout-{folders,
policy,classes}.json and the L0 host wire oracle remain the contract inputs.
Audit all numeric-root validators/offsets and caller buffers, not just literals.

**Interfaces.** Credential-bound folder_id + uid + committed generation ->
canonical path/display resource/policy; ACCOUNT and OWNER agree on persisted
root and allocation digest. Private readers match every L0 byte and reject
version/checksum/identity mismatch. No public setter or environment authority.
Unknown new record on old baseline is not permission to reinterpret it.

**Host tests.** New allocation/codec tests plus
tests/host/security/test_{credentials,owner_policy,account_controls,
identity_facades}.py, the ABI section if any public header changes, and
host_kernel_tests.sh --native-layout. Include mixed case, device names,
31-byte login, 40-byte import fallback, SFN collisions, rename/delete/recreate,
built-ins, unmaterialized/dormant accounts and malformed imports. Check full
native policy at 49 and atomic refusal at 48; preserve legacy table behavior.

**Acceptance.** Both layouts decode and round-trip using revision-1 bytes;
current old-layout accounts/logon are unchanged. No uid/password/SID changes,
no reused tombstones, no truncation or default PUBLIC profile. Native
allocation/policy activation is fixture-only until L6.

## L2 — storage intent, selector and mount recovery

**Depends on L1. Scope.** Implement CINT/CJCP/CLAY/CBND durable I/O, two-slot
selection, reservations, bounded forward/inverse sector patches and replay
before orphan reclamation/normal mount admission. Preserve pinned legacy
boot/journal anchors. Recovery failures report errno/read-only recovery,
never panic. Do not use today's cross-parent fat_rename as the transaction.

**Files.** src/kernel/fs/{fat,vfs,owner_vfs,owner_system,cache,blkreq}.c,
mount/reclaim entry points and private storage modules; src/boot/ciukldr/
{disk,elf}.inc only where validating the selector/recovery floor requires it.
Audit loader primary/fallback, Safe Mode and repair paths. Generation zero/
absent-record handling must prove a complete unarmed old baseline.

**Interfaces.** Prepare a typed operation with retained object proof and
OWNER destination lease; durable arm -> replay -> verify -> settle receipt.
There is one pending immutable intent. Pins prevent chain/slot reuse until
settled; inverse logs remain until finalization. Selectors bind complete
metadata, capable executable hashes and checkpoint sequences. All delayed/
uncertain writes reopen through replay rather than continuing clients.

**Host tests.** Extend real FAT/VFS fake-media harnesses (tests/host/fs and
tests/host/security/test_owner_policy.py), storage barrier/error suites,
L0 schema tests. Fault-inject every write/flush/barrier and every selector/
checkpoint publication, including repeated cuts during resume/rollback.
Exercise masks crossing sectors, every FAT mirror, long LFNs and SFN/..
slots, destination growth, stale chain/volume, invalid hashes/versions,
both bad slots and full journals. Detect torn unrelated bytes without
restoring stale sectors. Test mount call ordering against reclaim directly.

**Acceptance.** Legacy remains active. Each qualified cut yields a complete
old/new owning entry or explicit protected recovery; never two durable SFN
owners, lost/reused chains, incorrect parent, stale whole-sector overwrite,
or reclaim-before-replay. Claim arbitrary torn-sector recovery only where
the qualified storage model proves it; otherwise preserve recovery evidence.

## L3 — common component views and security

**Depends on L1/L2. Scope.** Add the inactive native-generation view resolver
below every native/DOS/Win16/Win32/remote path entry point. Complete component/
SFN matching, nested suffixes, enumeration, logical parent/cwd, held identity
and cache invalidation. Apply resolved-folder semantic boot/hive rules at
new depths. Preserve imported shared/creator permissions with a protected
object exception map; block migration until it is qualified.

**Files.** src/kernel/fs/{path,vfs,security_path,security_policy,owner_vfs}.c,
native POSIX/VFS adapters, src/kernel/proc/security.c, src/kernel/vm/
{dos_identity,dos_file_api}.c and their actual callers. Do not add separate
SDK-only or DOS-only string substitution layers. Maintain classified hits.

**Interfaces.** Generation-bound read-only CALI lookup under namespace/
subject synchronization. Resolve source and target traversal before final
authorization; cap expansions and reject cycles at publication. Caller
drive/env/registry values cannot supply UID, OWNER key, target or privilege.
Held handles survive aliases with the same identity and generation checks.

**Host tests.** tests/host/security/test_{file_enforcement,owner_policy,
dos_identity,credentials,system_owner,identity_facades}.py and host FAT/VFS
name suites; new alias tests cover root/nested/SFN/mixed slash/case,
WindowsOld prefix mismatch, relative paths/.., cycles, physical shadowing,
foreign mounts, rename/delete through both spellings, stale labels/handles,
ordinary/Guest/other/admin/SYSTEM subjects and full 49-node policy.

**Acceptance.** Native fixture views obey target policy and protected source
anchors, preserve logical parents and enumerate once. No PUBLIC fallback,
cross-profile leakage or per-layer bypass. Installed generation 0 still uses
its existing mappings, including its common Desktop behavior.

## L4 — Setup, builder and bridge-first update coordination

**Depends on L1–L3. Scope.** Stage native folder maps/manifests behind the
still-old active generation, read-only deterministic nlplan-1 planner,
cup=3 migration-only capability, bridge/floor checking, maintenance state
machine, coherent publication, current-data rollback and explicit finalization.
Keep root BOOT.CFG/CIUKILDR and legacy boot anchors as specified. Never relax
cup=1/2 exclusions or smuggle relocation into common-link reconciliation.

**Files.** scripts/{build_image,setup_components,make_update,update_pc,
shell_links}.py; apps/setup, apps/update; src/kernel/fs/update*.c and update/
SFC/bootstrap callers; boot selector/fallback glue. Add no private payload
or snapshot of the Resource Kit. All changes are inactive until L6.

**Interfaces.** Existing signed code update -> confirmed old-layout bridge
-> signed cup=3 typed request bound to actual plan/build/volume/account/OWNER
identities -> maintenance moves -> detached bundle -> trial selector.
Unknown/ambiguous source objects, outdated plans, path limits, destination
collisions, arithmetic overflow or inadequate peak space block staging.
Coordinate all writers and block overlapping account/layout changes while
inverse is offered. Finalization is explicit, never time-based cleanup.

**Host tests.** tests/host/test_{update_package,update_stream,shell_links,
recovery_set}.py; tests/host/desktop/test_setup_components.py; existing update
apply/storage tests and security system-service suites. New fixtures cover
old -> confirmed bridge -> prepared -> native -> changed-user-data rollback,
all state cuts/resumes, boot fallback floor and both bad selector copies.
Measure exact cluster-rounded peak, below/at/above available space; verify
stale-plan refusal and zero writes in repeated dry runs.

**Acceptance.** Builder still selects legacy. Planner/package/inspect emit
exact revision-1 fields. Old parser rejects cup=3. Ordinary packages cannot
write personal/secret/settings targets via aliases. Current user data survives
inverse relocation; conflicts preserve both ownership-protected trees and
withhold an old kernel. No image/QEMU run is Codex evidence.

## L5 — shell, SDK and service consumers

**Depends on L1/L3/L4 interfaces. Scope.** Use folder IDs for personal Desktop,
common merge, native apps, localized labels, shell links/PIF/MRU, registry
shadow/defaults, INI coherence, environment/passwd/SSH, DOS save/COW/export
and device settings. Retain actual usable Windows paths and old aliases;
new shared links target native folders. Do not rewrite opaque application
databases or restore stale user files from system rollback copies.

**Files.** apps/{desktop,files,dialogs,terminal,accounts,logon,registry,w32srv},
SDK native/libc/SSH private adapters, sdk/win32/{shell,kernel32}, sdk/win16/
host/thunks and DOS/device identity stores. The classified inventory is the
caller checklist, including tests/ports/build helpers and buffer budgets.

**Interfaces.** Common credential-bound resolver supplies path/ID/resources;
registry broker publishes both key families coherently. Public API errors,
buffer sizes, A/W/Win16 width, CSIDL create/default/token and virtual PIDL
semantics remain correct. Public ABI additions require one field per line,
every field/constant in abi_layout_test.c, host_kernel_tests.sh --abi and
scripts/gen_api_reference.py. No ABI change merely to carry translated names.

**Host tests.** Existing identity-facade, registry/broker, Win32 folders/
kernel32, Win16 thunk, native profile/shell/links, setup/common-catalogue,
SSH/passwd and DOS identity suites. New fixtures test supported folder IDs
and redirects; missing capabilities fail explicitly. Verify no duplicate
common/personal Desktop items, coherent env/hive projections, private Temp
before installer start, unknown/modified link retention, exact working dirs,
SFN/LFN/FCB/DOS child environments and post-trial saves on rollback.

**Acceptance.** All observed source hits remain classified with actual
canonical IDs; native consumers can use layout 1 in fixtures while the image
still boots layout 0. DAT/installer and game functionality require the lead's
real application evidence; do not claim it from string assertions.

## L6 handoff — integration and activation (lead only)

Confirm floor-1 bridge on legacy layout, migrate redistributable populated
img49/img50 fixtures, exercise A1–A13 from the phase 1 acceptance catalogue,
including real authorized installers/games and live-data inverse rollback.
The lead owns cross-review, canonical build, permitted QEMU/acceptance,
hardware self-test, image SHA-256/plan-digest evidence, diary, integration
and commits. Codex neither activates layout 1 nor runs those jobs here.
Do not delete retained anchors, inverse metadata or aliases until explicit
qualified finalization; no production switch is implied by merging L0–L5.
