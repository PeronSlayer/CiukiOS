# fx-swcal: Shadow Warrior and Wacky Wheels calibration

Directive: `docs/directives/fx-swcal.md`, supplemented by the lead's round 2
instruction: change only Shadow Warrior and Wacky Wheels. The other eighteen
gameplay drafts are restored byte-for-byte to this worktree's `HEAD`. The
catalog, promoted calibrations and committed acceptance suite are unchanged.
These are unverified candidate routes, requiring fresh lead exploration,
review, promotion and focused acceptance.

## Supplied img23 evidence

Both runs used image SHA-256
`d205d786c7dd7e61e2e549caf81a2500f433a81431c9c310e43c5c039fb7136f`.
Input PNGs are captured **before** their named key/wait, as implemented by
`dos_gameplay.Session._perform`.

Shadow Warrior, run `5b825df7`, under `build/codex/sw-img23/`:

- The enter-game menu is over a level at health 100. Play ESC resumes it.
- `input-14-quit-01-esc.png` shows an attacking enemy and health 62 after
  unattended play. Following menu frames preserve health, enemy pose and
  red damage tint: ESC opened a menu that stopped combat in this run.
- Up/Enter then selects New Game: `input-14-quit-06-w3.png` is episode
  selection. Later keys resume play; `screen-fail.ppm` shows health 000
  and the restart prompt. Death is real, but the navigation failure precedes
  it; death alone does not explain the failed exit.
- All 13 keyboard samples have `drops=0 flushed=0 paced=0 partial=0`.
  Menu response and counters support working delivery; aggregate counters
  do not prove every frame consumed every key in order.

Wacky Wheels, run `8ef56c21`, under `build/codex/wacky-img23/`:

- The last enter-game Return starts loading race 1. All three play input
  frames still show the overhead Bronze Wheels track preview. The race HUD
  appears only later: the original checkpoint did not prove playable racing.
- The first quit ESC opens the race menu. `input-14-quit-03-down.png` has
  Back to Race selected; `input-14-quit-04-w2.png` selects Leave Race.
- Return leaves the race. The following Y and ESC meet loading/track-selection
  screens, not an application quit confirmation. The eight Down keys change
  Bronze/Silver/Gold selection; Return opens a shareware order notice.
- The last ESC finally reaches the main menu, with Single Player Racing
  selected. The script ends there; `screen-fail.ppm` shows attract Demo Mode.
- All 47 keyboard samples have zero drop, flush, paced and partial counters.
  The visible cursor changes and ESC menu support a route/timing defect;
  no keyboard, scheduler or game-speed change is justified here.

## Primary sources and decisions

The directive names no external specification or Resource Kit chapter.
The Resource Kit is available read-only; this task changes game navigation
and the host input driver, not Windows resource management.

- [3D Realms Shadow Warrior GAME.C](https://raw.githubusercontent.com/commercial-game-sources/shadow_warrior/master/source/GAME.C),
  `getinput` / `PauseKey`: menu input suppresses movement; the Pause key
  explicitly pauses music. Use the demonstrated blocking menu for the audio
  observation, not Pause.
- [JonoF upstream Shadow Warrior menus.c](https://github.com/jonof/jfsw/blob/master/src/menus.c),
  `main_i`: Quit has `KEYSC_Q`. Use Q instead of remembered cursor position.
  This maintained port is supporting source evidence; the pinned DOS edition
  still needs fresh Q/Enter/Y calibration.
- [GOG's Wacky Wheels preservation record](https://www.gog.com/en/game/wacky_wheels):
  its control remapping explicitly replaces original Alt acceleration and Ctrl
  fire with Up and Right Shift. Our pinned original DOS payload is unchanged;
  exercise Alt, Left and Ctrl rather than treating Up as throttle. Its own
  embedded control/menu strings and supplied screenshots were also checked.
- [QEMU QMP reference, screendump](https://www.qemu.org/docs/master/interop/qemu-qmp-ref.html#command-screendump):
  the existing runner already uses PPM snapshots and region SHA-256 checks.
  Reuse that path for an opt-in visual input barrier. A barrier never injects
  keys, changes the guest clock or substitutes for acceptance evidence.

## Implementation

Both drafts carry `verified: false`. Optional `idle` is a nonempty strict
prefix of the complete `quit` list, validated in both draft and catalog.
After brief movement/attack (and the existing mouse exercise for SW), capture
`active-gameplay`, execute the prefix to open the blocking menu, and keep the
existing 30-second audio observation there. Quit then executes only the
remaining suffix, avoiding a second ESC that would resume gameplay.
`gameplay_note` records the reason; both fields are bound into step identity
and copied by promotion. IPX retains its full original quit inputs and does
not inherit single-player safe observation.

Shadow Warrior removes the two-second idle after resuming gameplay and uses
Q, Enter, Y from the menu, retaining the shareware acknowledgements.

Wacky Wheels adds `wait_screen` records at four transitions. Each contains
`region`, `sha256`, and a timeout of at most 120 seconds. The runner polls
through its event loop every 0.5 seconds and requires the expected pixels for
one second before releasing subsequent keys. Mismatch, unreadable snapshots
and fades keep input queued; timeout fails the case without sending later
keys. Timed waits plus barrier timeout budgets remain bounded per input phase.
The following anchors come from the supplied img23 PNGs (RGB row bytes,
using the same hashing algorithm as acceptance); they are candidate pacing
anchors, not new promoted gameplay checkpoints:

| Transition | Region | Source PNG in `wacky-img23` |
| --- | --- | --- |
| Load/preview to playable race: TIGI HUD label | `[8,98,66,20]` | `input-14-quit-01-esc.png` |
| ESC to race menu: Back to Race text, excluding cursor | `[194,172,248,16]` | `input-14-quit-03-down.png` |
| Leave Race to Bronze track selection: fixed map interior | `[78,124,78,68]` | `input-14-quit-11-y.png` |
| ESC to main menu: fixed Two Player Shoot Out text | `[112,210,440,18]` | `input-09-enter-game-21-w8.png` |

The recipe holds the race menu during audio observation, selects Leave Race,
waits for track selection, presses ESC, waits for the main menu, then presses
Up/Enter to select Leave Game from Single Player Racing. This removes the
speculative Y keys and the eight Down keys sent to the wrong screen. The final
shareware acknowledgements retain the existing waits. Lead review must verify
main-menu cursor restoration/wrapping, the race countdown, actual movement,
fire input, and the final exit on the pinned edition. The barrier deliberately
fails if a different image/edition does not produce these anchors.

The gameplay checkpoint, delivered-audio thresholds and timeout, natural
return, clean VM teardown, sealing and desktop checks stay required. Fresh
exploration alone is not the sustained-audio acceptance gate: focused
acceptance after promotion remains necessary. A menu that silences a required
path must fail; thresholds must not be reduced to accommodate it.

## Audit and round 2 scope

All twenty generated single-player recipes have an unattended observation
window. The audit found potential combat exposure in Duke Nukem 3D, Rise of
the Triad, DOOM/Heretic/Hexen, Descent/Descent II, Blake Stone and Wolfenstein
3D; Quake, Terminal Velocity and the platform/scrolling titles also need
edition-specific evidence before any menu-safety claim. There is no Blood
recipe in this catalog. The lead reports that the other eighteen pass img23
and has explicitly restricted recipe changes to the two failures.

Therefore Bio Menace, Blake Stone, Cosmo, Descent, Descent II, DOOM, Duke II,
Duke Nukem 3D, Heretic, Hexen, Hocus, Jazz, Keen 4, Quake, Raptor, Rise of the
Triad, Terminal Velocity and Wolfenstein 3D are unmodified. Their files,
identities, complete exploration recipes and generated acceptance cases are
compared with `HEAD`, and every generated case is validated. This checkout
contains seventeen promoted single-player identities among those eighteen;
Descent II retains its pre-existing unverified, unpromoted draft. No calibration
rebinding or retirement is performed by this implementation.

## Verification and handoff

Exact commands, results, unchanged identities and lead calibration commands
for **only the two changed titles** are recorded in
`build/codex/fx-swcal-report.md`. No QEMU, systemd scope, image build,
git add/commit/merge or development-diary edit is part of this task.
