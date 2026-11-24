# Startup programs (G21)

The Windows 98 Resource Kit, chapter 27, "Using the System Configuration
Utility" (`wrkc27_2.htm`, local read-only owner copy), specifies individual
Startup-group and RUN/RUN SERVICES enable/disable controls. Chapter 25 is the
inventory's application reference; chapter 27 also documents the next-start
RunOnce entry WUCheckShortcut. Microsoft's [Run and RunOnce documentation](https://learn.microsoft.com/en-us/windows/win32/setupapi/run-and-runonce-registry-keys)
confirms machine/user Run keys, one-shot values deleted before dispatch, and
unspecified order within a key. Its NT administrator restriction does not
apply to CiukiOS's Windows 98 model. Microsoft's [keyboard reference](https://learn.microsoft.com/en-us/answers/questions/2427684/f-numbers-on-top-of-keyboard)
records Shift at startup bypassing the Startup folder. G21 explicitly requests
Shift to skip startup programs; CiukiOS applies it to the whole logon batch.

## Implementation contract

At each ordinary desktop start, after the first presented frame and a one-second
input grace interval, queue one background startup pass. A Shift press seen
before that pass skips it for this session without changing persistent state.
Safe Mode and test/gate desktops do not dispatch startup programs. Input queued
before the shell's creation is drained through the ordinary input stream.

Snapshot HKLM RunServicesOnce, RunServices, HKLM/HKCU RunOnce and HKLM/HKCU Run,
then `/WINDOWS/Start Menu/Programs/StartUp`. The existing .lnk codec and shared
native/DOS/PE launcher preserve arguments and show state. Regular executable
files in StartUp are supported too. Registry command lines use quoted target
parsing without a shell; bare names resolve in /WINDOWS, /WINDOWS/SYSTEM and
/Programs. Absolute native and C: paths are accepted. Malformed items remain visible for disabling and produce an explicit per-item
error rather than a truncated command; other valid entries still dispatch. The batch is bounded at 128
entries; overflow fails the snapshot rather than silently omitting entries.
The existing virtual-restart queue remains separate and unchanged.

Once values are re-read, compared with the snapshot, and deleted durably before
launch. Failed launches do not restore consumed entries. No automatic retry of
ambiguous mutations is permitted. Extended RunOnce prefixes keep their existing
virtual-restart semantics; the logon pass uses delete-before-launch semantics.

System > Startup lists the same snapshot with a selected-item enable checkbox.
Disabled records stay in their original locations; a Desktop registry sidecar
stores their source/name identity and enabled state. This preserves installer
ownership and prevents re-enabling one source from affecting another. Changes
affect the next desktop start and never kill a running process. An empty list,
unavailable registry, malformed command and overflow are distinct model states.
The System page groups snapshot failures into an unavailable message.
The canonical image already creates StartUp and advertises it in Shell Folders.
The rest of BT-11 (configuration-file editing and boot-menu selection) belongs
to G14 and remains a gap.

Startup-generated windows use the existing CREATE_WINDOW, activation and
client-presentation damage paths; no special full-screen repaint is added.

## fx-instacc round 3: HKLM *Once queues in a logon session

Lead decision of 2026-11-24 (directive `fx-instacc`, "Lead decisions on round 2", decision 1).
Windows 9x runs HKLM RunServicesOnce "before Windows displays the logon prompt" and only once
("Subsequent computer restarts will not cause Disk Defragmenter to run again", Resource Kit
chapter 10, `wrkc10_5.htm`), and HKLM RunOnce at "the subsequent system startup" (chapter 27,
`wrkc27_2.htm`, WUCheckShortcut). Wine 10.0 `programs/wineboot/wineboot.c` (order from KB 137367,
179365, 232487, 232509; lines 20-43 and 1910-1925) runs wininit, RunServicesOnce and the
synchronous HKLM RunOnce when the system starts, then Run and StartUp; HKCU RunOnce belongs to the
user's logon. Neither is per-logon machine work.

In a logon session (the secured desktop, `d->logon_session`) these queues belong to the restart
journals of the REGISTRY service (`apps/registry/restart_work.c`; contract
`docs/design/user-security-contract.md` A1-8): an administrator's restart or shut down admits them
into `machine.v2`, the next start replays them to that administrator; a standard user's restart
leaves them pending for an administrator's approval. Consuming them at every logon would run
machine work with whichever user logs on first ("Bob's login is not consent") and outside the
Windows order. So `desk_startup_begin(skip, logon)` passes the session kind to the worker, and in
a logon session `desk_startup_leave_machine_once` removes HKLM RunServicesOnce and HKLM RunOnce
(sources 0 and 2) from the snapshot before dispatch: they are neither consumed nor launched, stay
in the hive for the journals, and each is recorded as
`startup: HKLM RunOnce: <name>: left to the restart journals`. HKCU RunOnce (source 3), Run,
RunServices and the StartUp folders keep the behaviour above. G21 never processed RunOnceEx; the
journals own it too. A desktop that is not a logon session (no account service, test and gate
desktops) keeps consuming both queues as before. System > Startup still lists the pending values,
since they still exist.

Tests: `tests/host/desktop/startup_test.c` (production worker and real registry RPC): the filter
keeps order and drops only sources 0 and 2; a logon-session worker leaves both values in the hive
with their records and consumes HKCU RunOnce; an ordinary worker consumes both. The journals'
side is `tests/host/security/restart_work_test.c` (modes `engine`, `session`, `uncertain`).

## Host validation and integration boundary

`tests/host/desktop/test_startup.py` exercises the production model and real
w32srv dispatcher/storage through a copied fake transport, including persistent
selection, once consumption, stale snapshots, failure continuation and bounds.
The Control Panel startup controls and two raster pins are in
`test_game_properties.py`; the fx-15 table and `test_window_model.py` include
background startup window creation/activation/close. No ABI, public SDK record,
syscall or message number changes. The implementation adds no panic paths.

The normal-logon runner currently applies delete-before-launch to all RunOnce
names, including `!` names; post-success deletion prefixes are not newly
implemented here. Per-user Startup folders follow the future user-profile
work (G32); the current HKCU remains w32srv's existing .DEFAULT profile.
Runtime image/hardware validation belongs to the lead.

## fx-acc-accounts: first-logon snapshot latency

Microsoft's [CSIDL reference](https://learn.microsoft.com/en-us/windows/win32/shell/csidl)
specifies that CSIDL_STARTUP programs run whenever their user logs on and
distinguishes CSIDL_COMMON_STARTUP for all users. The Windows 98 Resource Kit
chapter 7 (`wrkc07_4.htm`, local read-only owner copy) identifies StartUp as a
per-user profile folder; chapter 27 (`wrkc27_2.htm`) describes Startup-group
items as automatically loaded programs. There is no first-logon exemption.

The `7f8ea270` evidence reaches session 1 running (serial line 370), with a
normal desktop in the failure capture, no Shift input in QMP and no startup
failure record. The comparable `73db3513` boot emits its empty snapshot at
line 1358, after readiness at line 363. The production desktop/REGISTRY/
ACCOUNTS host harness reproduces an avoidable cost before folder enumeration:
readiness and an empty registry snapshot require 44 registry RPCs and 152
account RPCs. Even OPEN, CLOSE and INFO use BEGIN/PART/COMMIT/READ; each phase
revalidates the peer through ACCOUNTS. This supports delayed enumeration,
rather than an autologon policy exemption, as the cause to address; elapsed
acceptance timing still needs the lead's rerun.

Use the existing RB_WIN32 direct exchange for requests that fit its body and
whose operation guarantees a fixed-size reply (OPEN, CREATE, CLOSE, SET,
DELETE_KEY, DELETE_VALUE, INFO and FLUSH). Keep streaming for variable-size
replies and large requests. The direct exchange still passes through the
same broker dispatcher, current-account checks and durable flush; never
retry a failed direct operation through streaming, since a mutation may
already have happened. Do not change the per-logon gate, Shift/Safe Mode
policy, All Users/personal folder merge or acceptance predicate.

The same host reproduction with the direct control path uses 17 registry
RPCs and 98 account RPCs for administrator, Standard and Guest. Restoring
the original transport fails the new RPC-budget regression at 44/152.
Large SET/QUERY streaming, machine-write refusal and a lost direct mutation
reply without replay are exercised by the broker suite. The sandbox blocks
LeakSanitizer's final process inspection; functional assertions complete,
but the affected sanitizer commands cannot be recorded as green here.

## fx-instacc round 4: HKCU RunOnce in a logon session, after Run and StartUp

Lead decisions of 2026-11-24 04:00 (directive `fx-instacc`, "Lead decisions on round 3", item 1:
review findings 2 and 13, `build/codex/review-round2.md`). This supersedes round 3's "HKCU RunOnce
(source 3) keeps the behaviour above" for a logon session.

No one-shot queue runs raw in a logon session: `desk_startup_journalled` now covers HKCU RunOnce
(source 3) as well, so the logon-session worker leaves it in the hive with the record
`startup: HKCU RunOnce: <name>: left to the restart journals`. The user's raw HKCU RunOnce values
enter that user's journal (`<profile>/Settings/Restart/personal.v2`) at the logon's boot check
(`RB_RESTART_ADMIT` with `RB_ADMIT_LOGON`, once per logon session) and at the session's restart or
shut down; they are deleted from the hive when admitted (Windows deletes a RunOnce value before
its command runs). The journal hands them to the same user only, in its own phase
(`RB_RESTART_NEXT` 3), which the desktop starts after the G21 worker has started Run and StartUp
(`win32_native.c restart_personal_poll`; 60 s after the boot check when no startup pass runs).
Each command is launched without waiting for it, as Wine 10.0 runs HKCU RunOnce last and
asynchronously (`programs/wineboot/wineboot.c` lines 24-42; `ProcessRunKeys(HKEY_CURRENT_USER,
L"RunOnce", TRUE, FALSE)` after `ProcessStartupItems()`, lines 1927-1932). The machine phases
(RunServicesOnce, synchronous HKLM RunOnce, RunOnceEx) still run before G21 starts.

A desktop that is not a logon session keeps consuming all three queues as before.

Tests: `tests/host/desktop/startup_test.c` (the logon-session worker leaves sources 0, 2 and 3
with their records; an ordinary worker consumes them), `tests/host/security/restart_review4_test.c`
cases 2 and 13 (the notice counts unadmitted values; the machine phases hand no HKCU job, the
personal phase starts it without waiting), `restart_work_test.c` (engine: the personal phase
after the machine phases).

## fx-instacc round 5: the personal phase waits for an active startup pass (review D12)

Lead decisions of 2026-11-24 06:00 (directive `fx-instacc`, "Lead decisions on round 4", D12;
`build/codex/review-round4.md`). Round 4 also started the personal phase 60 s after the boot check
while the G21 worker was still launching Run/StartUp, so HKCU RunOnce could overtake a slow pass.
`desk_restart_personal_due` (`apps/desktop/win32_restart.c`) now decides: a pass that has begun
and not finished (`desk_startup_started()` > `desk_startup_completed()`, `startup.c`) is always
waited for; a closed gate (the pass finished, Shift skipped it, or no pass ran: refused, test or
gate modes) is due at once; only a gate that never decided falls back to 60 s, counted from the
end of the machine phases (`win32_native.c restart_personal_poll` restarts the count while a
phase runs). Order per Wine 10.0 `programs/wineboot/wineboot.c` lines 24-42 and 1927-1932.

Tests: `tests/host/security/restart_review5_test.c` case D12 (an active pass at 61 s is not due;
finished, Shift and an undecided gate after 60 s are), which fails on the round 4 expression.
