# fx-netnbhd: Network Neighborhood peers in Files, v1 migration retries, runtime-protocol test

Lead directive of 2026-11-09 14:10. Worktree `wt/fx-netnbhd`, based on
`wt/beta-img34` (after the fx-netshare-io merge, `54b4d7f7f`).

## 1. Files never listed peer computers

### Cause

fx-netshare-io (`24653e188`) left the browse list in the netshare daemon's
memory and made `browse.cache` a published view. The daemon writes it to
`<USERPROFILE>/Settings/browse.cache` (the daemon is a desktop session child)
or `/system/settings/browse.cache` without a profile. A view is one
`struct ns_browser`: 64 server records and 64 workgroup records of 96 bytes,
plus the 16-byte selected workgroup (12,304 bytes). Each published entry
carries `NS_HELD` (`UINT64_MAX`) instead of an expiry time.

Files' Find Computer (`apps/files/network_objects.inc`, `fn_cache`) had its
own copy of an older contract:

- a fixed `/system/settings/browse.cache`, never the profile's file;
- 64 records of 80 bytes (12,800 bytes in all), so the size check rejected
  every view the daemon writes (12,304 bytes);
- an expiry check that rejected any entry more than one hour ahead, which
  would also have rejected every `NS_HELD` entry.

The wildcard search (`*`, the default) reads only that view, so Files
listed no peer at all. The defect class is a second reader of the view with
its own location rule and layout. The other reader, the Sharing window's
Network Neighborhood page (`apps/netshare/ui.c`), matched the daemon only
because it shares `share.h` and receives `ns_cache_path()`.

### Sources

- **Microsoft Windows 98 Resource Kit, chapter 18, "Browsing"**
  (`build/rskt/wrkc18_3.htm`, from the owner's media in
  `third_party/mswin98rskt/`):
  - "The Windows 98 browse service maintains a list of all the available
    servers in a given workgroup", kept by the master browse server and
    copied to backup browse servers.
  - "The browse service maintains an up-to-date list of domains,
    workgroups, and computers, and provides this list to applications when
    requested. ... The browse list is displayed anywhere that Windows 98
    presents lists of browsable resources."
  - A computer that shuts down properly informs the master browse server,
    which drops it. A computer switched off stays listed until its entry
    times out.
- **[MS-BRWS] Common Internet File System (CIFS) Browser Protocol**,
  https://learn.microsoft.com/en-us/openspecs/windows_protocols/ms-brws/ :
  the server list is filled by HostAnnouncement frames, aged out after
  missed announcement periods, and returned by NetServerEnum2. The daemon
  implements this in `ns_announcement`, `ns_browser_expire` and the backup
  list replication (`browse_client.c`), as recorded in
  `docs/validation/fx-bc-nw2.md` and `docs/validation/fx-netshare-io.md`.
- **Design record:** `docs/design/find-files.md` ("Find Computer ... checks
  LMHOSTS, the nw2 expiring browser cache and live NBNS queries ...
  Wildcard searches consume the bounded browse cache").

### Decision: read the published view, through one shared reader

The directive asked whether Files could instead ask the daemon through its
existing control channel. The daemon has no local control channel:

- Its only inputs from the session are `sharing.cfg` and the
  `browse.cache.request` file (the Sharing window's selected workgroup).
- Its only query interface is SMB/RAP NetServerEnum2 on TCP 139/445. Those
  ports are open only while a sharing service is enabled, and a connection
  is served only on a registered link address, not on loopback. Files'
  SMB client has no NetServerEnum2, and a Find Computer search would then
  need an SMB session to its own machine.

The design records name the published view as the provider endpoint for
both Files and the Sharing window. So Files reads the view. The fix makes
that view a single definition rather than a second parser:

- **New `apps/netshare/browse_view.h`** (header-only, private to `apps/`):
  - `ns_view_path(profile, out)`: the one location rule (a valid
    `/Windows/Profiles/<name>` root gives `<root>/Settings/browse.cache`,
    anything else gives `NS_CACHE`).
  - `ns_view_load(path, view, now)`: reads exactly one `struct ns_browser`.
    It drops entries whose names are not terminated or printable, shows a
    description's control bytes as spaces instead of hiding the computer,
    keeps `NS_HELD` entries, and expires a timed entry from an older view.
    A missing, short or long file gives an empty view.
- **The daemon:** `ns_cache_path()` (`secrets.c`) now returns
  `ns_view_path(getenv("USERPROFILE"))`. Its writer is unchanged
  (`publish_write`, fx-netshare-io).
- **The Sharing window** (`ui.c`) loads through `ns_view_load`.
- **Files** (`network_objects.inc`):
  - It resolves the path with `ns_view_path(getenv("USERPROFILE"))`.
    Files and the daemon both inherit `USERPROFILE` from the session
    (`apps/desktop/desktop.c`, `profile_env_add` and the launch
    environment).
  - It lists every server record of the view with its address. Workgroup
    records are not computers.
  - The `FN_CACHE_PATH` test override is kept for the Files fixture.

Shares of a selected computer were already right: Open passes `\\NAME` to
the Files SMB provider, which lists the shares with RAP NetShareEnum
(`smb_shares`) from that server, as Windows 98 does.

## 2. A failed v1 migration retried every 2 s

### Cause

`ns_load` (`apps/netshare/config.c`) migrates a pre-integration v1
`sharing.cfg` (9788 bytes) by saving it as v2. The save writes the
per-user password list for password-protected shares. If the save fails,
the record is refused (defaults are served), but nothing remembers the
failure.

- **The daemon** reloads the file every 2 s.
- **The Sharing window** reloads it on every refresh, which is every 2 s on
  its Network Neighborhood page.

So every reload repeated the attempt: lock directory, owner file, unlink
and rmdir. The failure could be a session that cannot write the password
list, a machine lock it cannot take, or a busy writer. The attempt
repeated for as long as the file stayed v1.

### Decision

- **Retry when the file changes.** The failure is remembered against the
  file's identity: path, device, inode, size, and modification and change
  times. A changed file is retried at once.
- **Otherwise, a bounded backoff.** An unchanged file is retried after a
  backoff that starts at 30 s and doubles up to 30 minutes. This covers a
  transient cause (a busy writer, a full disk) without polling.
- **Log once per file version.** One record goes to stderr, which is the
  session's log:
  `[netshare] <path>: v1 sharing settings not migrated (errno=N); retried when the file changes or after a backoff`
- **Refusals are unchanged.** While no retry is due, `ns_load` returns -1
  with the remembered errno and serves the defaults, as before. A refused
  v1 record never serves its hashes.

The rule is inside `ns_load`, so the daemon, the Sharing window and Control
Panel (`build_desktop.py` links `config.c` into `control`) all follow it.

## 3. `test_runtime_protocol` did not link

`tests/host/security/test_runtime_protocol.py` lacked
`apps/desktop/win32_restart.c`. fx-deskstall (`9129d422b`) made
`win32_native.c` call `desk_restart_*`, which that file defines. The test
was in no suite: neither `host_fs_tests.sh` nor `host_kernel_tests.sh`
named it, and the lead's module discovery covers `tests/host/desktop`,
`win32` and `netsurf` only. So the break went unnoticed.

- **The fix:** the source list now includes `win32_restart.c`.
- **The wiring:** the test is in a new group, `runtime-protocol`, of
  `scripts/test/host_fs_tests.sh`, beside the other `tests/host/security`
  groups there (owner-policy, file-enforcement, policy-coverage).

## Regressions

All three run under ASan and UBSan.

**`tests/host/net/test_netshare.py::test_neighborhood`**

Sources: `netshare_neighborhood_test.c` and `netshare_neighborhood_files.c`.
The test runs the real `ns_daemon` loop on a simulated clock (only sockets,
clock and `sharing.cfg` are substituted), with its real view writer. It
reads the view with the real Files reader (`network_objects.inc`, `fn_lookup`
with `*`).

The build moves `NS_PROFILES` and `NS_CACHE` under the run directory. The
production location rule therefore runs unmodified on both sides.

- **Location:** the daemon's `ns_cache_path()` and Files resolve the same
  file for each of these cases:
  - a profile;
  - no profile;
  - `..`;
  - a nested path;
  - a foreign root.
- **Peers, in a session with a profile:**
  - ALPHA and BETA announce, and both are listed with their addresses.
  - BETA announces server type 0 and disappears.
  - ALPHA misses three 60 s periods and disappears.
  - The stopped service leaves nothing listed.
  - Nothing is written to the machine file.
- **A session without a profile:** an announced peer is listed from the
  machine view.
- **The old reader fails two ways:**
  - The location check fails, because Files used the machine path.
  - With the path forced equal, the first checkpoint fails: Find Computer
    lists nothing, because of the 64 x 80 layout.

**`tests/host/net/test_netshare.py::test_migration_retry`**

Source: `netshare_migration_test.c`. It runs the real `ns_load`/`ns_save`
and the real password list. The test includes `config.c` to count lock
directories and to simulate the clock.

- **Unchanged v1 file:** 600 s of 2 s reloads make 5 attempts (at 0, 30,
  90, 210 and 450 s) and log one record. The old code makes 301 attempts
  and logs nothing.
- **Changed file:** it is retried at once and logged once more.
- **Writable password list:** the change-triggered retry migrates the
  file, and there are no attempts afterwards.

**`tests/host/desktop/network_objects_test.c` (`test_deskui.py::test_network_objects`)**

The cache case now writes the daemon's view instead of the 80-byte records.

- A held entry is found with its address.
- A workgroup record is not a computer.
- A timed entry expires.
- A removed entry is gone.
- The old 64 x 80 layout is rejected.

## Open, outside this directive

- **Win32 programs do not see the browse list.** The Win32 MPR provider's
  `WNetOpenEnum(RESOURCE_GLOBALNET)` on the provider container lists only
  servers of known sessions (`sdk/win32/mpr/router.c`), not the browse
  list. So the Map Network Drive dialog of a Win32 program shows no LAN
  peer until one is opened. Making MPR read the same view is a separate
  change to the Win32 provider (inventory row NW-12: "Provider-wide
  computer discovery is nw2").
