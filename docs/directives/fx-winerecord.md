# fx-winerecord — re-record and requalify the Wine upper set (patches 0039, 0047, 0048, linker maps) (2026-11-22 06:52)

The integration tree wt/beta-img53L (301c6f2cb) adds to the Wine 10.0 upper recipe (scripts/win32/wine_upper.py,
third_party/wine/patches/): 0039-comdlg32-destination-browse and 0047-shell32-comdlg32-folder-options (fx-sshchk),
0048-help-keyword-buffers (fx-redswin32, wine_help recipe), and linker maps for every upper DLL (fx-gamesquit; bytes
said to be unchanged). The canonical build now stops at `make upper`: "the upper build does not reproduce
config/wine-upper.json: comdlg32.dll, shell32.dll (... the record needs wine_upper.py record after two identical
builds)". The lead tried the documented sequence quickly (second build, `record`, the H0/H1 tests, `record-evidence`,
`conformance-build`) and stopped it: `record` rewrote the record with 2,883 deleted lines, test_wine_upper (5 failures,
2 errors: record self-consistency, staging, H1 dry run, negative mutations, fixture PE) and test_cached_upper (13
errors: "the reused Wine DLL audit differs from config/wine-upper.json") failed, and conformance-build said "no patched
source; run the upper build first". Logs: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/wine-record/. The
record was restored; nothing was committed.

Do the requalification correctly, the way earlier lanes did it (docs/validation/fx-inst-ikernel.md item 6,
docs/validation/fx-beta-dplay.md, docs/validation/fx-t31-ddraw.md, docs/design/directplay.md): in this worktree build
what the upper build needs (make sdk, the Win32 core under build/apps/win32 — allowed here, without systemd-run),
build the upper set twice identically (`wine_upper.py cached-build` / `build`), `record`, rerun the H0 binding and H1
DllMain evidence for the changed PEs (and only they lose their old evidence rows; byte-identical PEs keep theirs),
`record-evidence`, the upstream conformance units (`conformance-build`, then test_h1_upstream_conformance_units),
regenerate the derived documents (win32-wine-dependency-audit.md, the qualified upper table/exercise and the F5 suite
counts), and make the Wine suites green: test_wine_upper, test_upper_dlls, test_cached_upper, test_filedlg, test_fd31_tree,
test_installer_ui, test_wine_help, test_help_deployment (its confined-runtime viewer case may still need cross-process
SendMessage in H1 — fx-sshchk added HWND_BROADCAST across processes in production USER32; implement the H1 side if
that is what it needs). Also check that the linker maps really leave every DLL byte-identical (the maps are outside the
image). Model claude-opus-5-5, effort xhigh. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-winerecord. No commits, no QEMU,
no image builds. Report build/codex/fx-winerecord-report.md with the new hashes of the changed PEs, the evidence rows,
and the exact command list the lead reruns in the integration tree before the canonical build.
