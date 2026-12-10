# Validation records

This folder holds the evidence the owner requires: what was run, on which
image SHA-256 or source state, with which result. A record is evidence only
for the image or commit it names (`AGENTS.md`, Testing). Records are never
removed; a later record supersedes an earlier one by saying so.

## Naming

| Pattern | Content |
| --- | --- |
| `2026-MM-DD-<topic>.md` | Dated records from the F0–F6 work, one per run or investigation. |
| `f<N>-<NN>-<topic>.md` | The record of step directive `f<N>-<NN>` (F0–F9). |
| `fx-<lane>.md` | The record of lane `fx-<lane>` (fixes and features after the step contracts). |
| `t23-*` | Analyses of hardware trial logs. |
| `sec-*`, `integ*`, `img*` and other short names | Security lanes, integration rounds, image handovers and other investigations. |
| `<record>/README.md` | A record with attached data files (for example [`2026-10-09-f0/`](2026-10-09-f0/README.md)). |

A record names its directive. Finished directives are removed from
[`../directives/`](../directives/README.md); a path marked "in git history"
is read with `git log --all -- <path>`.

## Entry points

- [F0 kernel, loader and runner on QEMU](2026-10-09-f0/README.md), [F0 runner](f0-runner.md), [F0 loader](2026-10-09-f0-loader.md)
- [Integrated images, one section per image SHA-256](2026-10-11-integrated-image-f0-regression.md)
- [Reliability audit](f0-40-reliability-audit.md) and [resource management audit](f0-42-resource-management-audit.md)
- [Acceptance self-test](acc-selftest.md)
- The DOS game playbooks read by `scripts/test/dos_calibrate.py`: [A](fx-games20-playbook-A.md), [B](fx-games20-playbook-B.md)

The design each record checks is in [`../design/`](../design/README.md); the
development diary is in [`../../dev_diary/`](../../dev_diary/README.md).
