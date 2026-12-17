# Release candidate host entry points

Directive: `docs/directives/fx-trirel.md`, rows 1, 2, 4, 5, 43–46, 53, 56, 72.
Exact commands and observed results are recorded in `build/codex/trirel-report.md`.

Primary sources and implementation decisions:

- [Python unittest](https://docs.python.org/3/library/unittest.html#organizing-test-code)
  discovers `test*` methods of `TestCase` subclasses. Keep the Mesa family
  helper free of test-prefixed methods; declare the scenario methods on the
  four concrete cases. Move nouveau WGL builds and execution into test methods,
  and run the existing port prerequisite as a child without replacing argv.
- [Python importlib direct-file imports](https://docs.python.org/3/library/importlib.html#importing-a-source-file-directly)
  do not provide the source directory as an import search path. The DOS image
  loader uses this API. Open Watcom runtime now supplies its sibling directory
  before importing the two adjacent build helpers; isolated-child regression
  coverage also loads it from another working directory.
- [FontTools documentation](https://fonttools.readthedocs.io/en/latest/) and
  [4.68.0 publisher metadata](https://pypi.org/pypi/fonttools/4.68.0/json)
  identify the MIT-licensed Python library already required by both font
  recipes. The canonical image uses the tracked fonts and does not fetch this
  maintenance dependency. Pin the universal wheel in the existing prerequisite
  inventory's separate `host_tests` group; verify its bytes before loading it
  for the audit and both builders. Recipient rebuild requirements stay separate.
- [FluidR3 source archive](https://deb.debian.org/debian/pool/main/f/fluid-soundfont/fluid-soundfont_3.1.orig.tar.gz)
  and [Frank Wen's MIT notice](https://sources.debian.org/src/fluid-soundfont/3.1-5.3/COPYING/)
  match the existing `prepare.py` source/input pins and tracked notices.
  Share its archive reader with the SF3 oracle instead of requiring an
  unproduced loose original SF2. Keep the temporary reference outside the
  two-bank catalogue directory. Neither bank generation nor compression
  parameters change. The prepared banks reproduce the tracked inventory;
  the focused PCM/selection test passes with 1,418 samples and 31.320 dB SNR.

Release coverage calls the production input validators with private disk,
Setup CD and Games manifests, plus a public Games control that reaches the
next validation gate. The USB check derives the intermediate key/button order
from the declared schedule and retains the twelve-button-edge final gate.
The owner fixture supplies a synchronous USER diagnostic seam and the current
GDI raw-target accessor for its nonresident bitmap.

No public ABI, runtime driver behavior, panic paths or vendored C changes.
