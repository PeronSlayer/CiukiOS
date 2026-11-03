# fx-betadocs: user documentation, CHANGELOG and release notes for 1.0.0-beta.1

- **Written:** 2026-11-03 22:50 by the lead. Implementer: Codex `gpt-6-luna`, effort `high`.
- **Worktree:** `/home/peronslayer/Desktop/CiukiOS-wt-fx-betadocs`, branch `wt/fx-betadocs` from `wt/beta-img16` (`1a66f0be7`).

## Context

The owner decided on 2026-11-03 that the 1.0 Beta ships as three releases of version `1.0.0-beta.1`:
- **Base:** the disk image and the Setup ISO;
- **Games edition:** the twenty shareware/demo DOS games installed;
- **VM:** QEMU, VMware and VirtualBox packages of Base.

The packaging is directives fx-relbeta and fx-relbeta2 (their reports are in `build/codex/` of the main tree).

## Scope

1. **`CHANGELOG.md`, section `1.0.0-beta.1`.** Bring it up to date from the merged work since 1.0.0-alpha.2:
   - `git log wt/beta-img16` since the alpha.2 tag or date (2026-10-25);
   - the fx-* reports in `/home/peronslayer/Desktop/CiukiOS/build/codex/`;
   - group it by user-visible area: desktop, DOS, Windows programs, games, network and browser, 3D, audio, storage, accounts and security, Setup;
   - name directives only where useful;
   - known limits honestly, in a short section.
2. **`docs/release-notes-1.0-beta.md`.** It covers all three releases:
   - what each contains;
   - how to write the disk image (Rufus, balenaEtcher, `dd`; erasing warning);
   - how to run each VM package;
   - the twenty bundled games list (titles may be named: they are the shareware/demo releases in `tests/dos-titles/games20.json`);
   - minimum hardware described generically: late-1990s/early-2000s PCs, i686 with CMOV, VBE 2.0+, PS/2, PATA, from `docs/design/hardware-baseline.md`;
   - known limits.
3. **`README.md`.** A slim showcase: what CiukiOS is, the dedication to Ciuki, the tagline `Classic computing, one woof at a time.`, screenshots from `docs/screenshots/` that exist, the three downloads (links to the GitHub releases page), and pointers to the docs.
4. **`docs/overview.md`, `docs/desktop.md`, `docs/build-and-run.md`.** Correct statements that the merged work made stale. Keep the structure.

## Rules

- **Public-text rule:** never name a specific PC model (no T23, E500, ThinkPad, Armada), and never write `qemu-t23` in README, CHANGELOG or release notes. Describe the hardware generically. `tests/host/test_release_stable.py` checks this: run it.
- No private material: nothing from `legacy/local/`, and no private beta lists.
- UI and doc copy in English; product names as they are.
- Do not edit `dev_diary/` or `docs/directives/`.
- The usual rules of `launch-codex.sh` apply.
- The report goes to `build/codex/fx-betadocs-report.md`.
