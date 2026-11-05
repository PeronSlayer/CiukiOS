# fx-acc25: Wolfenstein 3D acceptance exit

Research checked with `date -Is`: `2026-11-05T22:25:44+01:00`.

## Evidence and limits

The supplied `acc-dos-wolf3d` run `4f6a9913` used image SHA-256
`940c330e0d25d5e3822fa558c30e73cae4254597d379605fb9f5e27fc7748893`.
The complete acceptance result, serial log and QMP transcript are in
`build/codex/acc25-runs/acc-dos-wolf3d/`. These are existing lead evidence;
this investigation runs host tests only.

- Serial line 48 reports `vme=off pvi=off cpuid_vme_pvi=0`. Native VME
  and its VIF/VIP transitions were inactive in this run. The software
  monitor still handles real-mode IRQ reflection, port reads and IRET.
- `screen-12-gameplay.ppm` shows floor 1, score 0, **3 lives**, health
  100%, ammo 7. Its calibrated status-bar region matches. Both failure
  screenshots show **2 lives**, health 100%, ammo 8, with gameplay active.
  Health 100% at failure therefore does not establish uninterrupted survival.
- The play step sends Up, Ctrl and balanced mouse motion/button input,
  then requests a 30-second observation. It starts at host-relative
  212.409 s and finishes at 268.685 s: the runner also waits for actual
  audio publication. Only afterwards does it send F10 at 268.685 s and Y
  at 271.710 s.
- Serial lines 1601–1603 finish with no queued bytes, no OBF, no IRQ1
  IRR/ISR bit, no drops/flushes, and exposure records for F10 (`044`) and
  Y (`015`), both `why=live`, with positive foreground progress. The
  exposure durations are 42,778 and 47,559 guest microseconds. These
  records establish controller consumption, not which application loop
  consumed each key. Aggregate IRQ/port-read deltas span report boundaries
  and do not establish misordered bytes.
- The supplied directory contains no intermediate `input-*.png` captures.
  It cannot establish the precise time of death or the screen on which
  F10/Y arrived. Death during the observation or exit transition is a
  supported explanation, not a proven instruction-level root cause.

## Primary-source comparison

1. id Software's [ID_IN.C, INL_KeyService, IN_StartAck and IN_UserInput](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/ID_IN.C)
   installs INT 9, reads scan bytes from port 60h, sets `LastScan` on a
   make, updates `Keyboard[]` on make/break and sends PIC EOI. An
   acknowledgement clears the key state and treats any subsequent make
   as acknowledgement. A delivered F10 is not necessarily a quit request.
2. [WL_PLAY.C, CheckKeys and PlayLoop](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/WL_PLAY.C)
   dispatches F10 through `LastScan` in the gameplay loop and ignores
   these controls while faded or playing a demo. A later make can replace
   an unsampled `LastScan`.
3. [WL_GAME.C, Died and GameLoop](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/WL_GAME.C)
   rotates towards the attacker, fades, clears input, waits for input or
   a timer, decrements lives, restores health to 100 and restarts the
   level. This explains the otherwise misleading final health reading.
   [WL_DEF.H](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/WL_DEF.H)
   defines `STARTAMMO` as 8, also matching the restored ammunition.
4. [WL_MENU.C, US_ControlPanel, CP_CheckQuick and Confirm](https://github.com/id-Software/wolf3d/blob/master/WOLFSRC/WL_MENU.C)
   handles the in-game F10 quick-quit synchronously, before the ordinary
   menu setup/music change. `Confirm` draws a random message, clears
   keys and waits for Y/N/Escape and release. World simulation is outside
   this loop; existing music continues until confirmation. The random
   text precludes inventing an exact dialog hash from the failure screen.
5. [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html),
   Vol. 3, chapter 23, describes the VME route being investigated. The
   run's CPUID/policy record excludes that native route here; this is not
   grounds for changing the hardware VME policy.

The local Windows 98 Resource Kit, chapter 25, `wrkc25_3.htm`, “Running
Games”, describes DOS games running under Windows 98 with managed
priorities, video memory and port monitoring. It supplies no rule making
a scan delivered during a game's death animation a quit command. This
decision concerns a test's application state, not NT NTVDM or a new DOS
VM scheduling/keyboard policy.

## Decision

Prepare a new, unverified gameplay recipe using the existing single-player
`idle` mechanism. Retain the calibrated entry, Up/Ctrl and mouse inputs,
the gameplay checkpoint and status-bar region. Capture live gameplay after
the inputs, open F10's blocking confirmation **before** the long audio
observation, then send only Y afterwards. Retain the 30-second observation,
actual delivered-audio checks, natural return, clean teardown and desktop
checks. The full quit route remains F10, wait 2, Y; its strict prefix F10,
wait 2 moves into `idle`.

No evidence justifies changing IRQ completion, VIF/VIP, BIOS buffering or
live key-release timing. A longer blind delay after F10 alone would leave
the combat/death race in place. No kernel change is proposed.

Only `tests/dos-titles/gameplay/wolf3d.json` is a new candidate. Existing
catalog calibration/provenance and generated acceptance cases are not
relabelled as evidence for it. The lead must explore the candidate on the
same image, inspect its per-input captures (survival, F10 confirmation,
music, Y return), then review/promote it and regenerate cases through the
existing workflow. If this still fails, the new captures must determine
whether F10 was sampled before Y; the supplied run cannot settle that.

Host verification and exact commands are recorded in
`build/codex/fx-acc25-report.md`.
