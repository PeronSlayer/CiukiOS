# fx-acc10 Part A: acc-accounts and acc-uninstall-win32 on beta-img10

Directive: `docs/directives/fx-acc10.md` (in git history), Part A. Evidence: acc-t23 on beta-img10
(image `43cc51c9`), runs `0d64560f` (acc-accounts) and `8c8c0301`
(acc-uninstall-win32). Both are product defects; neither case script changes.
Host evidence only; the QEMU rerun is the lead's.

## Primary sources and resulting decisions

| Source | Finding | CiukiOS decision |
| --- | --- | --- |
| Microsoft, [Audit account management](https://learn.microsoft.com/en-us/previous-versions/windows/it-pro/windows-server-2003/cc737542(v=ws.10)) | Separate account-management events: 624 created, 627 password changed, 628 password set, 630 deleted, 642 user account changed, 685 name changed. | The ACCOUNT audit record names the operation the administrator performed, not the transport request that carried it. |
| ManageEngine reference for [event 628](https://manageengine.com/products/active-directory-audit/account-management-events/event-id-628.html) and [event 627](https://www.manageengine.com/products/active-directory-audit/account-management-events/event-id-627.html) | 628 is a reset by another user without the old password (caller and target differ); 627 is the user's own change with the old password. Enabling an account is its own event (626). | User Accounts sends an administrator's reset, and its enable, type, rename and picture changes, as UPDATE (wire 4) with one selector. A one-selector UPDATE is audited as `password`, `enable`, `type`, `rename` or `picture`. A compound UPDATE stays `update` (642). |
| Microsoft, [CreateDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/fileapi/nf-fileapi-createdirectorya) | Fails with `ERROR_ALREADY_EXISTS` when the directory exists. | `W32_F_MKDIR` returns 183 for an existing name instead of the generic `-EEXIST` mapping (80). |
| Wine 10.0 [`dlls/kernelbase/file.c`](https://raw.githubusercontent.com/wine-mirror/wine/wine-10.0/dlls/kernelbase/file.c) | `CreateDirectoryW` passes `STATUS_OBJECT_NAME_COLLISION` through the generic status mapping (`ERROR_ALREADY_EXISTS`); only `CreateFileW` with `CREATE_NEW` turns a collision into `ERROR_FILE_EXISTS`. | `CREATE_NEW` on an existing file keeps 80. `W32_F_MOVE` returns 183 for a target that appears between its check and the rename, like its existing check. |
| NSIS 2.51 `Source/exehead/exec.c` `EW_CREATEDIR` (pinned source, `config/nsis.json`) | `CreateDirectory` and `SetOutPath` create every component of the path and count an error for any code except `ERROR_ALREADY_EXISTS`. | With 80 for `C:\Program Files`, the fixture's checked `CreateDirectory "$INSTDIR"` failed, rolled back and exited 2 (`SetErrorLevel 2`). |

## acc-accounts (run 0d64560f), item 15

The Guest reset reached the service and succeeded (serial lines 2240-2262):
`[control] accounts submit task=password uid=501`, then
`[accounts] manage op=update caller=1000 target=501 type=guest result=0`. The case waits
for `op=password`, as `docs/design/test-architecture.md` and contract sec-user-06 specify.
`apps/control/accounts_client.c` sends an administrator's reset as UPDATE with
selector 2048, and `apps/accounts/service.c` audited the request's transport operation. The
next step (`guest-on-done`, `op=enable`) had the same defect: the wire has no enable
operation, so turning Guest on is UPDATE with selector 256.

Fix: `acct_audit_operation` (`apps/accounts/service.c`) names a one-selector UPDATE by its
selector. Authorization and commit are unchanged.

## acc-uninstall-win32 (run 8c8c0301), item 9

The installer exits 2 at 51.5 s. `w32srv slow-rpc op=user_cleanup` is the process-exit
cleanup of its hidden OLE window and is not related to the exit code. A read-only
walk of the run overlay shows these changes:
- `C:\Program Files\Ciuki Installer Fixture` was created and deleted while still empty;
- no payload, child, uninstaller, shortcut or Uninstall key was written;
- NSIS's temp-directory probe `nskB8E2.TMP` was created and deleted.

That is the fixture's `failed:` path after its first checked instruction,
`CreateDirectory "$INSTDIR"`. The rollback removes the directory that this
instruction created.

The kernel mapped `-EEXIST` from `px_mkdir_as_locked` to 80 for every call. The H1 host
service (`tests/host/win32/installers/host_services.py` `winerror`) maps it to 183,
so the host flows passed and the guest did not. Three CiukiOS callers already tolerated
80 as a workaround (`sdk/win32/shell/folders.c`, `fileop.c`, `gdi32/printing.c`).

Fix: `src/kernel/proc/win32/files.c` returns 183 for `W32_F_MKDIR` on an existing
name, and for a `W32_F_MOVE` target that appears during the rename.

## Host evidence

- `tests/host/security/test_accounts.py` `test_audit_operation_names`. It checks the
  mapping table and the service path through the same requests that User Accounts sends:
  - own change, `password`;
  - Guest reset, `password type=guest`;
  - Guest on, `enable`;
  - create, type, rename;
  - compound `update`;
  - a refused reset, `password` with `-EBUSY`.

  The test fails without the fix (`op 12` where 9 is expected).
- `tests/host/security/test_runner_contract.py` `test_account_management_audit`: the
  `guest-on-done` wait matches the record that the service now writes.
- `tests/host/win32/test_kernel32.py` `test_drive_service_on_real_vfs`. It checks:
  - `CreateDirectory` on an existing directory (twice) returns 183;
  - `CreateDirectory` on an existing file name returns 183;
  - `CREATE_NEW` on an existing file returns 80.

  The test fails without the fix (`kernel32_files.c:657`).
