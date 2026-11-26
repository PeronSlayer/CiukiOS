# Tester report destination

The owner selected a manual upload form on the CiukiOS website. Its exact
address is pending; the home page links to the report page. No OS upload is
added.

Research before implementation: Windows 98 Resource Kit chapter 27,
Using Windows Report Tool (`build/rskt/wrkc27_2.htm`)
(local read-only copy, sections at lines 1852–1915) permits saving a report,
transferring it to another computer and following the support website's
instructions. The Microsoft [Resource Kit tool inventory, KB247024](https://ftp.zx.net.nz/pub/Patches/ftp.microsoft.com/MISC/KB/en-us/247/024.HTM)
(original Microsoft article preserved by an archive) identifies Winrep and its
SDK. The [GNU gettext manual](https://www.gnu.org/software/gettext/manual/gettext.html)
describes translating format strings before substituting their arguments; the
URL is a `%s` argument, outside each catalog. CiukiOS already saves
CIUKILOG.ZIP without uploading. Keep that behavior;
replace the unspecified send destination with manual website instructions.
The directive names no additional primary sources.

`apps/hwreport/report_destination.h` owns the single runtime URL constant
`CIUKI_REPORT_URL`. When the owner supplies the final form address, change
that constant, then run `python3 scripts/report_destination.py --update`.
The script refreshes the generated reference links in `docs/beta-testers.md`
and `docs/release-notes-1.0-beta.md`; its default check and the release host
tests bind those links to the constant. Localized prose uses a `%s` URL
argument, so changing
the address does not require retranslating the catalogs. The URL opens no
connection: it is displayed as text. Partial collections retain their warning
and show the same upload guidance as complete collections.

## Host evidence

The focused collector test renders complete and partial results in English
and Italian, checks that every summary line fits, preserves the actual saved
filename, and checks the translated Help topic. The URL synchronization test
changes the constant in a temporary fixture and refreshes both document links.
Setup's `--reportdest` mode checks six frame goldens (Help, complete and partial
collection in both languages), preserves the partial warning, and checks that
a failed save does not offer an upload. These tests use production widgets and
the result presenter without collecting disk logs. The normal host kernel
script runs both new checks.

Verified: catalog completeness (10,526 messages), 28 l10n unit tests, two
report-destination tests, six Setup frame goldens, collector compilation,
16 candidate-release tests and 28 stable-release tests. The broader beta
release suite has one unrelated source-inventory failure (`linux-net-6.12` is
not classified). The full Setup suite was interrupted after it stopped
advancing beyond the power-button checks; it has no passing result here.
`build/codex/reportdest-report.md` records exact commands, results and lead
reruns. ASan/UBSan ran with the requested sandbox leak-detection exception;
no guest/image or H1 evidence is claimed.
