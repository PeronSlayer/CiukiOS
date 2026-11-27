# Native layout classification after integration

The classification rules remain those in
[the native layout contract](../design/native-layout-contract.md#dry-run-plan-and-inventory-gate).
This refresh assesses exact new source lines and removes obsolete occurrences;
it does not authorize namespace moves or change the inventory rules.

Primary sources rechecked for the assessment:

- [Microsoft CSIDL](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
  distinguishes personal/common folder identities and virtual Desktop from
  Desktop storage. The Files SendTo operations use the existing session profile
  resolver; classify their filesystem operations as `move`, with PROFILE/SENDTO.
- [Microsoft GetWindowsDirectoryA](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/nf-sysinfoapi-getwindowsdirectorya)
  documents a usable legacy Windows directory and distinguishes profile data.
  Preserve the reviewed mixed native/Windows program-picker classification;
  new native program enumeration remains an APPLICATIONS/PROGRAM_FILES consumer.
  The page's Terminal Services remarks are not Win98 behavior evidence.
- [Microsoft desktop.ini guidance](https://learn.microsoft.com/en-us/windows/win32/shell/how-to-customize-folders-with-desktop-ini)
  distinguishes display customization from storage. Control Panel categories,
  icons, translated labels and generated search strings are `reference` findings,
  including examples of paths that the search table never opens.
- Windows 98 Resource Kit, `wrkc07_3.htm:12–52`, read in place from the supplied
  read-only main-clone tree: profile directories include Desktop, Start Menu,
  Documents, Application Data and other personal shell folders. Retain the
  existing profile-provisioning assessments when only localization comments
  changed; no profile layout or common-folder behavior is redefined here.

The additional settings lock uses `profile_settings()` and therefore follows
the SETTINGS folder mapping. Display recovery messages, PCI command fields,
startup-log diagnostics and ABI comments are incidental vocabulary, without
installed pathname operations. Existing matching fingerprints retain their
action, folder IDs and rationale; stored line numbers remain advisory.

## Verification

The final classification gate passes: 197 newly observed lines classified,
17 stale occurrences removed, zero unclassified and zero stale. Final counts:
move 2669, reference 12354, retain 307, view 957. A comparison against the base
manifest verifies that every surviving fingerprint retains its exact action,
folder IDs and rationale. Occurrence counts are extended in the existing
reviewed group when the same line appears again.

The view, view-kind and migration-plan generators were rerun and their
`--check` commands pass. Regenerating the policy table from its normative JSON
also produces identical bytes. No generated table changes were necessary.

All 14 suites in `host_kernel_tests.sh --native-layout` were attempted
sequentially at nice level 19. Inventory (11), readers (2), matrix runner (4)
and payloads (3) pass. The grouped command stops at the contract suite:
LeakSanitizer cannot operate under this sandbox's ptrace restrictions.
Executor, namespace, image, migration, accounts, account rebind, native session
and link-fixup suites encounter the same sanitizer-process failure; their
results are not green even where their behavior checks print PASS. Leak
detection was not disabled. The namespace's UBSan-only run passes 3776 checks.

The folder-helper suite has a separate integration blocker: locale compilation
reports `apps/files/po/it.po: missing entry 'Folder Shortcut'`, originating from
`apps/files/model.c:453`. Both files are unchanged by this classification task.
The lead must repair that catalog and rerun the complete native layout group
in an environment supporting LeakSanitizer before claiming a green host gate.
See `build/codex/fx-classfinal-report.md` and its adjacent per-suite logs for
the local execution evidence. No runtime, ABI, SDK or inventory rules changed.
