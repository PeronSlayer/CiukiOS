# Installed native-layout migration hardening

Research checked 2026-11-15 before implementation, in `wt/fx-layoutx`.

- [Microsoft FAT specification, sections 6–7](https://academy.cba.mit.edu/classes/networking_communications/SD/FAT.pdf):
  enumerate directory entry sets once, retaining both actual long names and
  filesystem-generated aliases. An index caches directory identities, never
  creates another FAT owner of a cluster chain.
- [SQLite atomic commit, sections 3.7–3.11 and 4](https://www.sqlite.org/atomiccommit.html):
  recovery precedes readers; durable journal records precede changes. Keep
  the existing relocation intents and selector protocol. Update the volatile
  index only after successful replay; discard it on error/restart and rebuild
  from the recovered physical tree. No second on-disk index can disagree with
  the journal.
- [Microsoft MoveFileEx](https://learn.microsoft.com/en-us/windows/win32/api/winbase/nf-winbase-movefileexa):
  deferred moves precede pagefile creation and remove directories only when
  empty. Retain the boot maintenance window and empty-directory checks.
  This documents modern Win32 ordering, not a claim about Windows 98 internals.
- [Microsoft naming rules](https://learn.microsoft.com/en-us/windows/win32/fileio/naming-a-file)
  and [CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl):
  retain component boundaries, actual aliases, and committed profile identity
  independently of the display login.
- The supplied read-only Windows 98 Resource Kit, `wrkc07_3.htm:12–58`
  and `wrkc10_7.htm:57–100`, was read in place for profile contents,
  case-preserving lookup and automatically allocated short aliases. No book
  text or private payload is redistributed.

Repository comparison: `native_plan.c` restarts recursive traversal after
every operation; `native_executor.c:tree_next` enumerates the entire directory
for every next child. `owner_layout_roots.c` still validates the old restricted
login syntax and never reaches the codec's `u<uid>` fallback. The executor's
weak generation reader has no production supplier.

Implementation decisions: keep a continuation for the forward walk and a
lazy ordered index of physical directories, including their real aliases.
Rebuild after mount replay on each boot. Preserve the stateless planner as
the independent oracle. Migration allocation follows `apps/accounts/codec.c`:
login, valid login plus uid suffix, then `u<uid>` only if the suffixed login
cannot be spelled; an occupied valid suffix refuses. Retired roots keep their
existing explicit uid reservation. Read generations through the detached
maintenance reader, refusing unfinished or damaged ACCOUNT/OWNER state.

Historical `/Windows/Profiles/<login>-<eight hex uid>` roots use one private
syntax helper in ACCOUNT, OWNER and the credential syntax gate. The login
component follows the existing stored-account UTF-8 rule. The complete
committed OWNER proof still grants access; recognizing this spelling grants
no ownership. New layout-0 allocation still emits `u<uid>`. Forward and inverse
tests cover both old shapes, including spaces and non-ASCII old names.

The update sealer's `owner_system_generations` now reads the published ACCOUNT
generation and checks it against OWNER's committed floor/digest. Returning
the last ownership receipt alone misses local ACCOUNT commits; the detached
boot reader and the sealer must agree after a local login/password change.
Both generations must match a new migration request. Unfinished forward work
requires the original ACCOUNT generation and a nondecreasing OWNER generation.
A completed trial admits subsequent account generations during
ordinary boots; an inverse still validates the current complete OWNER set.

Boot progress wakes the existing text console from quiet splash mode, then
logs the phase, item counts and power-off notice at each crossed 5% boundary.
Each record distinguishes the current percentage from the crossed milestone.
Planning and commit each have one phase item; movement counts journalled
relocations against the survey's total. Planning counts and the volatile
index are not durable progress authority. After a cut the journal's settled
record count supplies movement progress. A whole-directory move that exposes
an earlier source rule restarts traversal only when that destination itself
still needs rewriting; a regression compares each operation to the stateless
planner. Rollback leftovers enumerate each physical directory once.

The unattended runner is `scripts/test/native_layout_matrices.py`, with both
unsampled structural matrices selected by default. It checkpoints only a cut
whose fresh-process resumes passed, fingerprints source/binaries/pristine
fixtures, refuses changed inputs, writes progress and per-phase wall times,
and retains the same cache-loss and repeated-cut schedules across resumes.
`--stop-after` exercises a controlled interruption; `--status` shows saved
state. Its four host control tests cover resume, changed inputs and false
completion. The ordinary host fixture stays 40 MiB; the opt-in scale fixture
uses 256 MiB to hold installed data and both reserved journal copies. This is
a synthetic host FAT fixture, with no canonical image or build variation.

The explicit census was refreshed for the ten added/unclassified source hits
in these helpers/runner and the removed OWNER prefix literal. Existing
classification decisions elsewhere are preserved.

Exact verification, scale measurements and outstanding lead validation are
recorded in `build/codex/fx-layoutx-report.md`.

## Second merge resolution

The incoming fx-layoutfind fallback loop is retained: a valid occupied login
tries its uid suffix, a valid occupied suffix refuses, and a login whose
suffix cannot satisfy the shared native-folder validator uses exactly
`u<eight-hex-uid>`. This matches `acct_profile_root` and retains the explicit
reservation of retired roots. The sources above and MS-SAMR account-name
constraints cited in `fx-layoutfind.md` were rechecked before resolution;
the ASCII folder fallback is a CiukiOS policy, not a Win9x requirement.

Both real-service fixtures remain: direct rebind with imported José and
retired ownership, and the executor migration of numeric and historical
named roots with John Smith and Élodie, followed by rollback. Restart checks
assert the expected uid and original login for each fixture separately.
The native CREATE path and its storage-writer/concurrent-log assertions are
also retained and dispatched independently from the executor mode.
