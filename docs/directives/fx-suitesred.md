# fx-suitesred — remaining red host suites and the Virtual Memory label before the single update

Integration head wt/beta-img53L (after fx-winunits 77d208f12). Red on the head (reported as pre-existing by fx-winunits):
1. control_ui — multimedia-midi layout.
2. game_properties.
3. deskui dialog_places and help_toolkit.
4. l10n test_fit — wordpad s-find.
5. Virtual Memory dialog (Control Panel > Performance): "Minimum (KB)          Maximum (KB)" is one label padded with
   spaces, so "Maximum (KB)" moved ~4 px after the unit rename. Make them two labels aligned over their fields, the way
   the Windows 98 Virtual Memory dialog lays them out; re-record only that frame after viewing it.
Also run (they need the SDK: CIUKI_SDK=/home/peronslayer/Desktop/CiukiOS-wt-beta-img53L/build/tools/ciuki-sdk):
netsurf test_l10n and test_amendment, test_scandiskboot_target, test_control_providers, test_pwst, l10n
test_accountsui_target, test_tasks — fix what fails.
For each failure: find the commit that broke it, decide product vs test (owner: pixel-perfect themes, no lost positions,
Windows 98 behaviour), fix properly, look at every frame before re-recording. No QEMU, no image builds, no commits, do not
run tests/host/test_runner*. Report: build/codex/fx-suitesred-report.md.
