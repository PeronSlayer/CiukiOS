# fx-redsb — host-suite reds of the integration line, part B (2026-11-22 21:35)

Model claude-opus-5-5, effort high. Worktree ~/Desktop/CiukiDEV/CiukiOS-wt-redsb (branch wt/redsb, integration head
a0e2ca14e). No commits, no git commands that change the index or history, no QEMU, no image builds.
These reds block the next update package (upd12o, owner: complete package tomorrow morning).

## Evidence

Full host-suite run hostfull5 (scripts in /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/hostfull5.sh), started at
17:52 on 08716d3a9 and run until 21:23 WHILE the lead kept merging lanes into the integration tree, under host load
12-17 (other lanes' suites in parallel). So some reds are false: a tree changed mid-run, timing under load, a test
started before the code it tests was merged. Logs: /home/peronslayer/Desktop/CiukiOS/build/lead-scratch/hostfull5/<module>.log
(module = dotted name), streamA.out/streamB.out, and the bash suites' logs host_*_tests.log in the same folder.

Failing modules assigned to this lane:

- tests.host.netsurf.test_amendment
- tests.host.netsurf.test_browser2_round5
- tests.host.netsurf.test_event_wait
- tests.host.netsurf.test_download
- tests.host.netsurf.test_fx24b
- tests.host.netsurf.test_browser2
- tests.host.netsurf.test_g26
- tests.host.netsurf.test_g26c
- tests.host.netsurf.test_httpauth
- tests.host.netsurf.test_l10n
- tests.host.netsurf.test_modern
- tests.host.netsurf.test_netsurf2
- tests.host.netsurf.test_nswiki
- tests.host.netsurf.test_network
- tests.host.netsurf.test_printing
- tests.host.netsurf.test_surface
- tests.host.netsurf.test_wan
- tests.host.netsurf.test_responsive
- tests.host.net.test_smb
- tests.host.netsurf.test_local
- tests.host.test_image_payloads
- tests.host.test_updateux

## Work

1. Rerun every listed module ALONE on the current tree (one at a time, nice -n 15, CIUKI_SDK=/home/peronslayer/Desktop/
   CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk). Classify each: passes now (false red: say why — tree changed, load,
   order), environment (missing build artefact or SDK: say what is missing and how the canonical chain provides it),
   or real failure.
2. Fix every real failure at its cause (code or test, whichever is wrong; tests that pin old behaviour are updated only
   when the new behaviour is the intended one — say which lane introduced it). Timing tests that fail only under load:
   make them robust (event waits, bounds relative to a measured baseline), never just raise a number.
3. Report build/codex/fx-redsb-report.md: a table module -> class -> cause -> fix -> rerun result, plus anything you
   could not fix with the reason.
