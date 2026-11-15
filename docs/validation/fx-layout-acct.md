# Native layout ACCOUNT/OWNER root migration

Research checked on 2026-11-15, before implementation. This lane implements
the round-4 ACCOUNT/OWNER interface in the lead's `fx-layout` report.

- [Microsoft path naming](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  requires case-insensitive collision checks, reserved-device handling and
  consideration of actual short names. Allocation checks the physical FAT
  directory through VFS and the roots already allocated in uid order; it
  never predicts a short alias.
- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf)
  defines directory first clusters and short/long entries. The maintenance
  rebind recomputes the destination proof. The authorized executor can split
  a profile into a new directory when relocating its nested suffixes; the
  directory's first cluster can therefore change. An already rebound root
  must still match its committed proof, or the repeat is refused.
- [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  separates folder identity from its spelling. ACCOUNT continues obtaining
  profile locations from the committed OWNER binding, independently of login
  spelling and caller environment.
- The read-only Windows 98 Resource Kit, `wrkc07_3.htm:12–58` and
  `wrkc10_7.htm:57–100`, was checked in place for profile contents, preserved
  case, case-insensitive lookup and generated unique short aliases. No text
  or private payload is copied here.

Repository comparison: ACCOUNT v2 (`apps/accounts/codec.c`) serializes uid,
credentials, login, picture and generation, but **no root pathname**.
`acct_store_recover` and `logon.c` already query OWNER for each committed
binding. OWNER's CIUKIOWN records carry path, key, locator, generation and
proof. The ordinary OWNER opener verifies the old pathname, so it cannot be
used between the physical move and the root rebind.

The maintenance-only opener reads the existing snapshot codec without
installing a service or policy. It refuses unfinished ACCOUNT/OWNER work and
validates all destinations before changing any record. One ordinary
alternating OWNER snapshot publication changes the full root set and advances
the store and binding generations. Repeating the same rebind is a read-only
verification. Inverse migration uses current OWNER metadata and current
directory proofs, preserving keys, locators, retired state and ACCOUNT bytes.
Historical receipt requests remain immutable and may contain either layout's
pathnames after inverse migration; live requests retain the active layout's
syntax gate.

Deleted accounts no longer have an ACCOUNT login. Their retained OWNER root's
basename is used with the explicit `-<eight hex uid>` suffix, keeping a
deterministic private reservation without inventing an account identity.
Missing retained directories or an occupied fallback block migration.

ACCOUNT has no root field to rewrite. On restart its existing recovery checks
and PROFILE/logon path queries consume the newly committed OWNER bindings.
No ACCOUNT codec version, password, uid, SID, role or login change is needed.
The executor must call these helpers with a physical kernel table, after
draining clients and before binding views/policy; it owns the maintenance
window, plan persistence, selector publication and inverse ordering.

`native_layout_accounts` returns all active and retained profiles in uid
order. It validates CIUKISEC v2, machine SID and volume, current ACCOUNT
generation/digest against OWNER, every existing source directory proof and
the complete active/retired identity set. Missing OWNER on an unprovisioned
volume is `-ENOENT`; published ACCOUNT without OWNER is corruption. Pending
ACCOUNT/local/checkpoint work is `-EBUSY`. An output-capacity or allocation
error publishes no partial count. Both the physical directory's long/short
lookup and already chosen roots participate in allocation.

`native_layout_rebind` requires the complete, uid-sorted map. It opens the
physical destination Security directory (native forward, legacy inverse),
checks each binding is still at one of its two authorized roots, verifies
that the old physical entry is gone and the destination is a directory,
then refreshes its proof. Already rebound records must match their recorded
proof. Creator-root records remain unchanged and are verified independently.
Keys, locators, uid/SID, retirement and the exact receipt history survive.
Store and profile generations advance together once; neither wraps. Repeats
with matching proofs perform no writes.

The host fixture uses the production ACCOUNT service and role-bound OWNER
channel, FAT/VFS, both policy tables and the native namespace. It provisions
the three builtins and an ordinary account, exercises a device login, retires
and recreates an account, then migrates five OWNER records (one retained).
One profile is split into a newly allocated root, as the nested-folder plan
requires. It checks ACCOUNT restart and profile descriptors, stale generation
refusal, immutable native receipt history after inverse, current trial saves,
zero-write preflight/refusals and idempotence. A detached checkpoint is checked
by the independent ACCOUNT codec. A cut matrix interrupts each device event
and the resumed publication under three stable-cache subsets. Damaged
selected snapshots/markers refuse without silently loading older owners.

The existing OWNER alternating snapshot protocol can require protected
`-EIO` recovery after an uncertain or torn publication. These helpers preserve
that behavior; the executor must keep maintenance/recovery admission on any
error. They do not provide a second metadata journal or grant ordinary mount
admission on a partially moved tree. Exact counts, sanitizer limitations and
commands are in `build/codex/fx-layout-acct-report.md`.
