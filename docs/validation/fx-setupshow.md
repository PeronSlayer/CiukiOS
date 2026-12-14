# Setup display takeover

## Sources and decision

Microsoft's Windows 98 Resource Kit, chapter 2, describes starting Setup
from MS-DOS and then displaying the Setup Wizard, including its initial
licence dialog and progress information bar. The owner's extracted primary
text was checked in the read-only `build/rskt/` extraction:
`wrkc02_4.htm` (starting a new installation), `wrkc02_6.htm` (the licence
dialog), and `wrkc02_1.htm` (the information bar). Microsoft's
[KB195568, Description of Windows 98 Setup Process](https://legacyupdate.net/kb/article/195568/description-of-windows-98-setup-process)
(Microsoft TechNet text preserved by Legacy Update) likewise describes the
Wizard displaying its first dialog before accepting the user's answers.
These are behavioural references; they do not specify CiukiOS framebuffer
pages or a Windows internal boot-logo handoff function. The implementation
decision is that the GUI owner must render without requiring an input event
to dismiss the boot picture.

The POSIX read specification ([published POSIX text in read(3p)](https://man7.org/linux/man-pages/man3/read.3p.html);
the Open Group endpoint was unavailable) and the
[upstream GNU libc manual](https://sourceware.org/glibc/manual/latest/html_node/I_002fO-Primitives.html)
define the distinction between an empty blocking read and a nonblocking
read returning EAGAIN. CiukiOS's input grant implements that distinction in
`grant_input_read()`. Setup's turn reads input before rendering, whereas the
desktop explicitly sets O_NONBLOCK. The supervisor's legacy grant factory
should supply nonblocking input by default, so direct GUI owners can paint
on an empty queue. F_SETFL can still request blocking reads; the trusted and
session grant factories retain their existing flags and domain rules.

The existing `console_display_owned(true)` already stops console and splash
drawing. No evidence currently justifies changing scanout programming or
the desktop/logon handoff. The regression must execute the real legacy
grant input and software present paths, and separately exercise the real
console's wake-before-ownership sequence. Kernel and Setup first-present
records will let the lead distinguish a blocked input read from a failed
present on the next boot. Guest confirmation remains the lead's work.

## Host evidence

The supplied `runner-serial.log` reaches the interactive-mode record at
line 355 after the Setup spawn at lines 236–238. The code path is
`setup_bootstrap()` -> `grants_install()` -> `st_run()` -> `st_turn()` ->
`ciuki_input_read()` -> `grant_input_read()`. On the base, the empty queue
sleeps because O_NONBLOCK is clear. The first call to Setup's present
adapter follows that read. The separate desktop path already sets
O_NONBLOCK itself (`apps/desktop/desktop.c`). This explains the retained
900-permille photograph without requiring a hidden-page or storage-policy
change.

The production supervisor/grant/surface/fbdev host fixture passes with the
fix (1,047,902 checks); substituting the base `dc799d8ec` grants.c makes the
new default-input assertion fail. The real-console fixture also passes the
wake-before-grant sequence and leaves owner pixels intact after late text,
pinned-page and splash work. Existing splash golden frames pass, as do the
68 Setup frames, six report-destination frames and Welcome-text reference.
Secure-console (three tests), logon (36 tests), native logon frames (three
tests), grant handoff/lease routes (three tests), and the collected-log
schema/filter suite (20 tests) pass. The new first-frame records survive
collection, including negative results. Log-schema regeneration is current;
the native-layout inventory reports zero unclassified and zero stale hits.

All sanitizer runs used ASan/UBSan with leak detection disabled by the caller
under the explicit sandbox exception. LeakSanitizer, i386/H1 and guest
evidence remain with the lead. The worktree report
`build/codex/setupshow-report.md` records exact commands, outputs and reruns.

## Round 2 admission and first-turn coverage

The review found that syscall descriptor checks and rectangle copying ran
before the first-present recorder. Claim the once-per-owner record at the
PRESENT syscall boundary, before those checks, and retain the existing
descriptor-before-pointer-before-authority error precedence. Snapshot the
generation there and report the returned admission/presentation result.
Internal kernel presentations must not consume a user's first syscall record.

Rechecked Microsoft's preserved KB195568 and the extracted Resource Kit
`wrkc02_6.htm:33` (the loaded Wizard displays the licence dialog), together
with the upstream GNU libc I/O manual's EAGAIN behaviour linked above.
These sources support the existing takeover decision. No Windows internal
handoff routine is inferred. The additional regression should run the real
Setup turn and native input/present/idle adapter against an empty production
legacy input grant, asserting continued execution, one initial paint, and a
10 ms nanosleep on each idle turn. A blocking kernel read must fail the
fixture instead of requiring a synthetic event or hanging the test.

Round 2 verification passes: the production syscall fixture covers one
record per owner for success, bad display/surface descriptors, rectangle
EFAULT, display/surface rights failures and EBUSY, with the original error
precedence and unchanged pixels on rejection. A successful retry emits no
second record. The native regression executes two real `st_turn()` calls:
an empty production grant returns EAGAIN through the native adapter, Welcome
paints on the first turn, both turns continue and request one 10 ms
nanosleep, and the clean second turn does not repaint. Replacing grants.c
with the base version (plus a compatibility entry-point shim with the base
admission sequence) fails in the scheduler guard during the first input
read, before present. The fixed source is restored byte for byte.

The kernel fixture finishes with 1,048,435 checks and no remaining pages,
objects, messages or grants. Setup's 68 frame goldens, six report frames and
Welcome reference pass; secure gate, logon, logon frames, presenter, splash,
lease input and log collection regressions pass. Schema regeneration adds
no changes because the record format is unchanged. Layout classification
still has zero unclassified and zero stale entries. Exact commands and
sandbox-external reruns are in the report's Round 2 section.
