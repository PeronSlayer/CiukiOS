# img53L: wt/beta-img52 + wt/fx-layout-exec2, fresh layout-1 image

Recorded 2026-11-15 (CET). Worktree `CiukiOS-wt-beta-img53L`, branch
`wt/beta-img53L` = `wt/beta-img52` with `git merge wt/fx-layout-exec2`
(`00a5499bc`), merge base `73bccab35`. Owner decision 2026-11-15 18:46: the
trial disk is rewritten with a fresh hardware image installed directly in
the native layout (layout 1: `C:\CiukiOS`, `C:\WINDOWS` as compatibility
view), not migrated. Nothing is committed here; the lead commits.

## Sources

- FreeDOS kernel K2043 (`kernel/dosfns.c`, `DosFindFirst`, as pinned in
  `third_party/freedos/unified` and extracted by `scripts/unified_fork.py`):
  `truename()` flags `IS_NETWORK` and `IS_DEVICE`; the function calls
  `network_redirector_fp(REM_FINDFIRST)` *before* its `IS_DEVICE` branch,
  which builds one `D_DEVICE` entry named by the device and makes the next
  search fail (`dm_entry = 0xffff`). Device names are matched on the name
  part only, the extension is ignored ("DOS findfirst will match exact device
  names if the filename portion (excluding the extension) contains a valid
  device name", Ron Cemer's comment in the same function).
- FreeDOS K2043 `kernel/asmsupt.asm`: `FSTRNCMP` is assembled only inside an
  `%if 0` block; `FMEMCMP`, `FSTRCMP`, `FSTRLEN` and `FSTRCPY` are resident.
- RBIL INT 2Fh AX=111Bh (network redirector FINDFIRST): the redirector
  fills the SDA search block and the 32-byte directory entry at DTA+15h
  (name, attribute at +0Bh).
- `docs/validation/fx-layout.md` R3-1, R3-4, R3-8, R3-9 (the image layout is
  the single value `config/native-layout-image.json`; the builder places the
  bytes under `/CiukiOS`, writes `/System/Update/NATIVE.LAY` and hides
  `/System`).

## Decisions

1. **Conflicts.** Both sides are kept everywhere:
   - `apps/accounts/codec.c`, `apps/desktop/profile.h`: both includes
     (`account_rules.h`/`profile_folders.h` from img52,
     `native_locations.h`/`profile_path.h` from the layout lane).
   - `apps/desktop/desktop.c`: the Pictures icon uses the layout helper
     `profile_pictures()` with img52's session `<Documents>` (native
     session: the profile's own Pictures; layout 0: `<Documents>/Pictures`).
   - `apps/desktop/users_io.c`: img52's Videos folder kept; the layout lane's
     native index mapping shifted by one (Music, Pictures, Videos at the
     profile root, Application Data to `AppData/Roaming`).
   - `apps/files/app.c`: img52's redirected My Documents
     (`profile_documents`, `documents.h`) with the layout lane's native
     System folder, personal media places and icons; `FM_CONTROL` kept as
     the Control Panel path (img52 replaced the old `control:` literal).
   - `sdk/win32/shell/folders.c`: the layout lane's `personal_folder(...,
     defaults, default_user)` and common-folder logic, plus img52's
     `documents.target` redirection of CSIDL_PERSONAL (not applied to the
     Default User template or to `SHGFP_TYPE_DEFAULT`); `SHGetFolderPathW`
     keeps the Unicode redirected path and otherwise delegates to the A
     form (token, flags and existence checks).
   - `src/kernel/fs/vfs.c`: img52's `rename_entry`/`vfs_rename_relocate`
     and the layout lane's `cwd_logical`; the lane's root-view search used
     the old static `dos_match`, renamed `vfs_dos_match` by img52 (compile
     error found by H57, fixed).
   - `apps/libdeskui/po/it.po`: regenerated with `scripts/l10n.py extract`,
     the layout lane's 18 translations filled in.
   - `tests/host/security/test_win32_broker.py`: img52's prefix marker.
2. **CiukiDOS fork.** Patch 0002 is regenerated from a three-way merge of
   the patched sources (base `73bccab35`, img52, layout lane), each side
   applied with the strict `apply_patch`; only `kernel/config.c` overlapped
   (img52's `extern UBYTE DOSFAR ASM CiukiRealMode;` before `DoConfig`,
   which the layout lane's `#include "ciuki.h"` declares identically; kept,
   since `test_unified_fork` pins it for the INIT-segment rule, and an
   identical redeclaration is valid C). `scripts/unified_fork.py --refresh` rewrote
   patch 0002, `fork.json` (changed set now includes both `hdr/nls.h` and
   `kernel/fatdir.c`) and the licence ledger rows.
3. **Fork link defect (layout lane).** `fork/kernel/ciuki.c` called
   `fstrncmp`, which K2043 does not assemble (linker E2028, the fork never
   built). Replaced by `fmemcmp` (same equality result: the stored source
   text has no NUL in its first `source_bytes` bytes, so both compares stop
   at the same first difference).
4. **`IF EXIST C:\TEMP\NUL` on the IFS drive (layout lane, whole class).**
   The new FDAUTO.BAT provisions `C:\TEMP` with the `\NUL` idiom; on the
   IFS-owned drive FreeDOS sends the search to the redirector first, which
   answered "no more files", so every unified DOS session would print
   "Cannot create private temporary directory C:\TEMP." and leave
   FDAUTO.BAT (H57 quakeopen: 14/14 cases failed). The IFS findfirst
   (`do_find`, 111Bh) now answers a device name (NUL, CON, AUX, PRN,
   CLOCK$, COM1-4, LPT1-3, extension ignored, no wildcards) in an existing
   directory with one `D_DEVICE` entry, and the following findnext ends
   (search index FFh), as the kernel does for its local drives. This covers
   every `dir\NUL`/device existence check on any IFS drive, not only TEMP.
5. **H57 temporary boot (layout lane test).** The new boot of the shipped
   FreeCOM/FDAUTO chain did not declare the guest's folders (`/D48`, `/IT`)
   to the fixture builder ("unapproved DOS payload directory"); it now
   declares every folder of the installed set, as `build_reference` does.
6. **Profile folder set (whole class).** `profile_folders.h`
   (`profile_root_valid`) accepted only `/Windows/Profiles/<uid>`, so on a
   native session the logon repair and Files' recreate question returned
   -EINVAL. A layout-1 root is now valid and gets the native set (Desktop,
   Pictures, Music, Videos, Downloads at the profile root, AppData/Roaming,
   the rest unchanged); `profile_shell_folder_path` uses the same set.
7. **Layout 1.** `config/native-layout-image.json` `image_layout` = 1.
   `config/native-layout-classes.json` regenerated after the merge: every
   still-matching fingerprint kept, stale ones dropped, new hits classified
   with the decision of the nearest stale (edited) hit of the same file,
   else the nearest classified hit of the same file, else the subsystem's
   most common decision (lead review; the classification is an audit, not a
   permission). The Setup CD still installs layout 0 (fx-layout R3-9): the
   fresh trial disk must come from the raw hardware image.

8. **Builder provisioning directories on layout 1 (layout lane, blocker).**
   The canonical builder always stages `PROVISION_DIRECTORIES`
   (`/System`, `/System/Security`, `/WINDOWS`, `/WINDOWS/Profiles`).
   `native_layout_image.place()` sent `/WINDOWS/Profiles` to
   `native_layout_payloads.destination()`, which refuses anything inside
   the profiles container as a "personal payload" -- so a layout-1 image
   could not be built at all (found by a dry run of `plan()` on the img52
   build manifest's 3,199 payloads and 152 directories). A directory that
   is exactly the source of a built-in machine view is now placed at that
   view's target (`/WINDOWS/Profiles` -> `/CiukiOS/Users`), which the kernel
   rule already resolves it to. With the fix the same dry run plans 3,199
   files (3,175 moved), 64 marker views, no collision.

9. **Auto-merged compile break in the ACCOUNT service.** img52 moved the
   name folding out of `apps/accounts/codec.c` (`lower` removed,
   `acct_rule_fold` in `account_rules.h`); the layout lane's
   `acct_root_equal` still called `lower`. It now uses a local ASCII
   `root_lower` (profile roots are ASCII paths).
10. **Front-end census.** `test_file_enforcement.test_frontend_census`
    read the body of `int vfs_rename(` up to the next closing brace; after
    img52 made it a one-line delegate the scan ran into the next function
    (the layout lane's `cwd_logical`). The census now checks
    `static int rename_entry(` for the policy call and that `vfs_rename` and
    `vfs_rename_relocate` delegate to it.

11. **Native profile folders follow the account name rule** (lead decision
    2026-11-15). img52's `account_rules.h` (MS-SAMR sAMAccountName rules:
    1-20 characters, inner spaces allowed, none of `" / \ [ ] : | < > + = ; ? , *`)
    collided with the layout lane's folder rule (`nl_location_native_root`:
    `[A-Za-z0-9_-]` only), so `acct_profile_root(1,uid,"a b")` refused and
    a login with a space, a dot or an accent could not get a profile.
    Windows XP keeps the account name, spaces included, as the profile
    folder name (`C:\Documents and Settings\<user name>`, lead decision
    of 2026-11-15); FAT long names allow spaces and the 8.3 basis name
    drops them (Microsoft FAT32 File System Specification 1.03,
    "Long Directory Entries" and "The Basis-Name Generation Algorithm",
    https://download.microsoft.com/download/1/6/1/161ba512-40e2-4cc9-843a-923143f3456c/fatgen103.doc). Decision:
    `nl_location_native_root` (the one validator, also behind the kernel's
    `nl_name_native_root`) accepts printable ASCII with inner spaces, refuses
    the account-rule characters, a leading blank, a trailing blank or dot,
    `..`, control bytes, bytes outside ASCII, and every MS-DOS device name
    (CON PRN AUX NUL CLOCK$ COM1-9 LPT1-9) alone or before an extension.
    A login the folder rule cannot spell (an accented or `..` login) takes
    `/CiukiOS/Users/u<uid>`; the allocation table (`allocation_store.inc`)
    accepts that spelling. The DOS side reaches such a folder through the
    FAT alias the filesystem generates (`fat_alias_basis_oem`: spaces
    dropped, `~n` tail, e.g. `JOHNSM~1`), which `acfr_sfn` and
    `acct_profile_short_raw` accept. Two kernel byte checks that refused
    any space in a committed profile path (`dos_identity.c` profile root,
    `joystick_storage.c` personal store) now allow inner spaces of a native
    root.
12. **Rebind test fixture.** `test_native_account_rebind` stopped at
    `first-boot step=recover error=-22` (the step name is the default
    label; the error came from `acct_store_allocations`): the shared H15
    tree fixture had no `short_name`/`profile_fixup`, so `k_profile_names`
    returned EINVAL, and the fixture had no `/System/Update/NATIVE.LAY`.
    Production (`tree_posix.c`) has both and the layout-1 image builder
    writes the marker in the pinned `/System/Update` anchor, so a fresh
    layout-1 first boot does not take this path through the fixture gap.
    The fixture now reads the host FAT alias and the test writes the
    marker; the same failure was recorded as pre-existing on
    `wt/fx-layout-exec2` (`build/codex/fx-layout-exec-report.md`).

## Evidence

Host only; see `build/codex/img53L-report.md` for the commands and counts.
QEMU and hardware evidence are the lead's (report, "QEMU smoke").
