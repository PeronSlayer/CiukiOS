# fx-privpayload: generic private-payload hook

Date: 2026-11-13. Design record:
[private-payloads.md](../design/private-payloads.md).

## Sources read

Line numbers refer to the tree after this change.

- `scripts/build_image.py`
  - `build_with_stage` 1279. The q3a block is at 1311-1316 and the new hook
    call at 1319.
  - `strip_payloads` 239 (fx-12). Its records hold the image path and hashes,
    no host path.
  - `payload_records` 798: path, sha256, size and attributes only.
  - `populate_payloads` 804 creates each folder once, without regard to case.
  - `check_payloads` 823 reads back every file and directory and checks the
    enumerated long names.
  - `stage_sfc` 894 and `SFC_INCLUDE` 31: `/programs/` is in the SFC
    baseline.
  - `win32_payloads` 1108 already creates `/WINDOWS/Desktop` and
    `/WINDOWS/Start Menu/Programs`.
  - `refuse_shared_executables` 1231 covers `/Documents` only.
  - `write_manifest` 1452 merges the metadata keys into `build-manifest.json`.
- `scripts/build_identity.py` `stage_identity`. Its `build_identity` record
  lists every payload path, and BUILD.TXT carries `build_manifest_id`.
- `scripts/q3a_demo.py` `shell_link`, the existing `.lnk` v3 encoder, and
  `payloads`, which stages its links under `out.parent / "q3a-demo"`.
- `apps/desktop/shell_link.h`
  - 40: `struct desk_launch_record`, with label 64, target 260, arguments
    1024, directory 260 and icon 260;
  - 119-130: `desk_launch_valid`. A target is a URL, `/path` or `X:\` /
    `X:/`; the label and target are non-empty;
  - 131-153: `desk_link_decode`;
  - 155-174: `desk_link_encode`. The header is magic `CIUKLNK3`, then show,
    icon index, five lengths and hotkey (40 bytes), at most 4096 bytes.
- `apps/desktop/desktop.c`
  - 1069-1073: the Start menu merges `C:\WINDOWS\Start Menu\Programs`, and the
    desktop shows `C:\WINDOWS\Desktop` shortcuts;
  - 3235-3236: `links_roots` and `links_depth`. Start Menu\Programs is
    scanned three levels deep and /Windows/Desktop one level;
  - 3284-3295: the `links_directory` recursion.
- `apps/desktop/shell.c` 3009-3019: cached installed links with the desktop
  flag become icons labelled from the link's label.
- `apps/desktop/logon_session.c` 109-115 (sec-user-04/05): All Users folders
  beside the per-user ones.
- `scripts/build_cd.py`
  - `assign` 157 and `eligibility` 170: fails closed on paths with no row;
  - `build`: `stage_payloads` copies every manifest payload, and
    `directories` comes from the disk image tree (mattrib);
  - `optional_components.stage_cd`.
- `config/cd-components.json`: the `system` row holds `/Programs/`. No row
  covers `/WINDOWS/Desktop/` or `/WINDOWS/Start Menu/`.
- `scripts/setup_components.py` `stage`/`stage_cd`: optional rows only.
- `scripts/make_update.py`
  - `INCLUDE` (`/programs/`), `manifest_files`, `sfc_list_text`,
    `base_files` (an image base is read from its SFC.LST), `defer_files`,
    `plan_split`, `diff_entries` (`remove` for base files missing from the
    new set), `write_state` and `check_path` (`PATH_MAX` 159, ASCII).
- `scripts/ciuki_deploy.py` 129-144: `installed-manifest.json` is a copy of
  the image's `build-manifest.json`.
- `src/kernel/fs/update.c` 683-690 and 785-790: an `add` over an existing
  file is staged with a rollback copy.
- `scripts/release_stable.py` `inputs`, `audit_inputs`.
- `scripts/build_games_edition.py` `build`, `scripts/package_windows_portable.py`
  `main`, `scripts/push_release.py` `prepare` (the legacy `build_full.sh`
  route).
- `scripts/test/cd_media_tests.py` `test_canonical_payload_is_covered`. It
  reads the workstation's real `build/f0/build-manifest.json`.

## Decisions

1. **Allowed file prefix: `/Programs/` only.** The protected installer store
   `/Programs/Installers/` is refused, and so is any path that matches a
   component or optional-component entry other than the `system` row's
   `/Programs/`. Paths must be printable ASCII of at most 159 characters,
   the `make_update` limit. Shortcuts go to the two All Users link folders
   only. Start menu folders are at most two levels deep (`links_depth`).
2. **Strict schema.** Unknown keys, a wrong `schema_version`, wrong types and
   every collision fail the build with a message that names the payload. A
   private manifest never turns into a silently different image.
3. **One encoder.** `q3a_demo.shell_link` gained keyword-only `arguments`,
   `icon` and `icon_index`, plus capacity checks. The existing q3a call gives
   identical bytes; `test_q3a_bytes_unchanged` checks them, and
   `test_q3a_demo` stays green.
4. **SFC.LST and the BUILD.TXT identity leave private payloads out.** They are
   not system files. As a result:
   - the update identity of an image does not depend on them;
   - a Setup CD that skips them installs a consistent SFC baseline;
   - an image with private payloads has the same `build_manifest_id` as the
     same build without them (tested).
5. **Setup CD.** Private records and the folders only they created are
   skipped by default. The flag `--with-private-payloads` includes them and
   assigns them to the `system` component in code, through `eligibility`'s
   `private` argument. `config/cd-components.json` is unchanged, so
   `test_setup_components` and `test_q3a_demo` are unaffected.
   `cd_media_tests.test_canonical_payload_is_covered` now filters private
   records, as `build_cd` does by default.
6. **Update packages.**
   - By default private records are dropped from the new file set and from
     the base. A default update never adds or removes a private file, even
     when the base state lists one.
   - With `--with-private-payloads`, each private file ships whole as `add`.
     An image base cannot list them, since SFC.LST leaves them out, and an
     earlier state may predate the request. The state file marks them
     private.
   - The default package name gets `-private`.
   - `ciuki_deploy.py` passes the flag through.
7. **Release assembly has no opt-in.** `release_stable.inputs` refuses a disk,
   CD or Games manifest that carries private payloads.
   `build_games_edition.build` refuses such a base.
   `package_windows_portable` refuses an image whose sibling
   `build-manifest.json` declares them. `push_release.py` is unchanged,
   because its only artifact is the portable bundle.
8. **Manifest evidence.** The `private_payloads` metadata lists image paths
   only. Payload and stripped-ELF records are marked `"private": true`. The
   extra `directories` field of each entry is needed for the CD's folder
   skip.

## Test results

All tests ran on 2026-11-13 under `nice -n 19` in the worktree.

| Suite | Result |
| --- | --- |
| `tests/host/test_private_payloads.py` | 17 tests OK. A C compiler, llvm-objcopy, openssl and mtools were present, so nothing was skipped. |
| `tests/host/test_image_payloads.py` | 17 OK, 2 skipped (already skipped before this change) |
| `tests/host/test_q3a_demo.py` | 5 OK |
| `tests/host/desktop/test_setup_components.py` | 2 OK |
| `tests/host/security/test_provisioning.py` | 8 OK |
| `tests/host/test_update_package.py` | 5 OK |
| `tests/host/test_release_stable.py` (with 3 new refusal cases) | 28 OK |
| `tests/host/test_games_edition.py` | 10 OK |
| `tests/host/test_image_native_strip.py` | 13 OK |
| `tests/host/test_build_identity.py` | 2 OK |
| `tests/host/test_image_kernel.py` | 15 OK |
| `scripts/test/cd_media_tests.py` | 18 OK, 1 skipped (no canonical manifest in the worktree); `cd_media_test: 785 checks, 0 failures` |

`test_private_payloads` fails on the code before this change: the module
`scripts/private_payloads.py` does not exist, and
`RegressionTests.test_build_with_stage_calls_the_hook` requires the hook,
the SFC and identity exclusion, and the marks in `build_with_stage`.

## Still to check on the first image build with a payload

- `build-manifest.json` has `private_payloads` with the expected image paths,
  and each private record carries `"private": true`.
- `check_payloads` and `fsck.fat` accept `/WINDOWS/Start Menu/Programs/...`
  and `/WINDOWS/Desktop/...`.
- `/System/SFC.LST` does not list the private files.
- The desktop shows the icon and the Start menu entry.
