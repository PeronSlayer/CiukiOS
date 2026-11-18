# fx-d3d-hl — Half-Life Direct3D renderer on the trial laptop (lead decisions 2026-11-18)
Plan: build/codex/fx-hlfix-d3d-plan.md (read it first). Decisions: per-title shim `ddraw-wined3d@1`, off by default, enabled
for hl.exe in SHIMS.INI (HL's launcher and software renderer then also run on Wine's ddraw and must still pass the HL tests);
image size accepted; build-full gets the cached Wine 9 d3d build (cache keyed on inputs like other upstream builds).
Implement completely with host tests:
- D3D-1 fx-d3dinteg: ship wined3d, ddraw (Wine), d3d8, d3d9 in the image behind the shim; config/wine-d3d.json gates.
- D3D-2 fx-savageplane: Savage plane/flip present in the kernel driver, copying the X.Org/Linux sequence (AGENTS.md rule 2).
- D3D-3 fx-d3dhl: Half-Life-like Direct3D 6 host test on the SuperSavage fixture (5333:8c2e).
The lead runs D3D-4 (QEMU and T23). No QEMU, no image builds, no git commits. Report: build/codex/fx-hlfix-report.md round 3.
