# fx-updver host validation

The device version buffer is `char version[48]` in
`src/kernel/include/ciuki/update.h`; `src/kernel/fs/update_manifest.c` bounds
its copy. The host packager previously sliced intermediate versions silently.
The update tool now uses the bounded display format documented in
[ciukios-update.md](../design/ciukios-update.md), preserves `version_full` in
state JSON, and copies BUILD.TXT bytes unchanged. Full SHA-256 identities
continue to select the installed file set. Python's primary
[re.fullmatch documentation](https://docs.python.org/3/library/re.html#re.fullmatch)
confirms that the entire known build grammar is checked before abbreviation.

[Microsoft's account-management instructions](https://support.microsoft.com/en-us/windows/security/identity-signin/manage-user-accounts-in-windows)
use Administrator as the account type. The English User Accounts label and its
width measurement now use Administrator; the Italian catalog maps that key
to Amministratore. Existing column sizing reserves the widest type and status,
plus scrollbar space, and gives Name the remaining width.

Before/after host PNGs were reviewed for English and Italian account lists,
including the full-capacity scrollbar and the Properties overlay. Only the 12
English account frames change in the Control Panel localization fixture;
Italian frames are byte-identical. The English type fits without clipping and
Status remains visible. Review artifacts and exact command results are in
`build/codex/fx-updver-report.md` and its adjacent logs; these are host renders,
not guest or hardware evidence.

The full fit/overlap gate passed (three tests), and the standalone split-version
and boundary tests passed (two tests). The Control Panel catalog check reports
1948 marked strings with complete catalogs. The complete package suite ran
seven tests: three passed, four C-backed tests stopped at LeakSanitizer's
sandbox ptrace restriction. Leak detection was not disabled.

The existing applet pin gate stops at `control-adapter`. Diagnostic recordings
with the original and updated account source produce identical hashes for all
48 frames: this patch affects none of those pins. Nine existing pins differ
from both recordings (`control-adapter`, `control-autoplay`, `control-datetime`,
`control-display`, `control-mouse`, `control-multimedia`, `control-programs`,
`control-sounds`, `driver-pack-preview`). They were left unchanged; original
source and pins were restored after diagnostic recording. The actual account
lists are exercised by the localization and fit/overlap harnesses.
