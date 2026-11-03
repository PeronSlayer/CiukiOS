# IPX role calibration tool

## Research and implementation decisions

The pinned DOOM and Heretic `README.TXT` network sections specify
`IPXSETUP.EXE -nodes 2`; Hexen's demo README confirms multiplayer through
DM. These drivers discover the second player before entering graphics, so
exploration must run both guests together. Descent's README (Starting a
Netgame / Joining a Netgame) and Descent II's section 5 require different
host and join menu paths. Quake's `TECHINFO.TXT` documents `-listen [n]` and
the multiplayer menu. Consequently each role needs its own launch command,
timed input, checkpoint region, play and natural quit path. Text-mode input
uses the existing optional `start` phase before the graphics wait.

Primary publisher documents were read in the lead's read-only pinned cache
under `build/downloads/dos-titles/<title>-installed/`. Archive provenance and
SHA-256 are in `config/dos-titles.json` and the corresponding
`third_party/games/<title>-shareware/UPSTREAM.json`.

Ken Silverman's original [BUILD notes, 16 August 1995](https://github.com/jonof/jfbuild/blob/master/doc/build2.txt)
describe COMMIT as the real-mode network driver, with the socket and launch
name in `COMMIT.DAT`. His [source release README](https://github.com/icculus/buildengine/blob/main/sreadme.txt)
requires setting COMMIT's parameters on all computers. The pinned Shadow
Warrior `SETMAIN.EXE` also embeds the COMMIT configuration field descriptions
and its `WriteCommitFile_` implementation. These primary sources, rather than
modern launcher examples, govern the generated private network setup.

Static inspection of that pinned SETMAIN (no DOS execution) confirms that
file offset `0x423ba` supplies `3` to the `NETWORK` comment formatter. Its
COMMIT writer at `0x42528` substitutes `0x8849` (34889) for a default
`SocketNumber` of -1; it writes `NUMPLAYERS`, `PAUSE`, `VECTOR`,
`SOCKETNUMBER` and a quoted `LAUNCHNAME` in the `Commit` section. Generated
files select two players and a free vector, using the same socket in both
guests, and launch `DUKE3D.EXE`, `SW.EXE` or `TV.EXE` respectively. The full
SETUP record includes the inactive serial/modem fields with values from the
pinned `DUKE3D.CFG`, `SW.CFG` and `SETUP.CFG`; Duke and SW also name their
`SETUPFILE`.
Existing COMMIT files are preserved.

The Terminal Velocity setup and COMMIT programs are LZEXE-compressed. Static
load-module decoding following upstream [unlzexe's unpack/getbit](https://raw.githubusercontent.com/mywave82/unlzexe/master/unlzexe.c)
confirms the same field names in its SETUP and COMMIT; COMMIT explicitly
reports IPX initialization and network player discovery. This establishes
the setup parser and driver capability, not multiplayer gameplay in the
pinned shareware game: the lead's pair exploration must still establish
that. The decoding ran in memory, without executing or modifying a game
or vendoring decoder code.

**Correction to fx-gamecal's proposed command table:** Terminal Velocity's
own decoded SETUP explicitly writes `LAUNCHNAME = "TV.EXE"` (load-module
string immediately preceding `LAUNCHNAME`, around `0x12c55`). The generator
uses that publisher value instead of the earlier `GAME.EXE` proposal.

Existing single-player step files, hashes and checkpoints remain independent
of the new role step files. A role may be promoted only after a complete,
clean two-guest run with cross-peer traffic evidence. Promotion records the
role's provenance separately and never replaces a checkpoint already
present for that role. An existing calibration must belong to the same
image. Canonical images and installed payload pins are never modified by
exploration staging.

## Lead workflow

Run the following commands from the checkout with the payload cache and
canonical image. These commands are for the lead; implementer validation
is host-only.

```bash
python3 -B scripts/test/dos_calibrate.py generate --gameplay --ipx --title doom
python3 -B scripts/test/dos_calibrate.py validate --gameplay --ipx
python3 -B scripts/test/dos_calibrate.py explore --gameplay --ipx --title doom
python3 -B scripts/test/dos_calibrate.py review --gameplay --ipx --title doom
python3 -B scripts/test/dos_calibrate.py promote --gameplay --ipx --title doom --role host --reviewer Lead
python3 -B scripts/test/dos_calibrate.py promote --gameplay --ipx --title doom --role join --reviewer Lead
python3 -B scripts/test/dos_games.py write-cases
```

Edit `tests/dos-titles/gameplay/ipx/<title>-host.json` and `-join.json`
before exploration. Each file has its own `args`, `executable`, `enter`,
`play`, `quit`, `region` and optional `start`. Input phases accept the same
keys and `{"wait": seconds}` pauses as single-player calibration. `start`
runs in the DOS window before graphics; `enter` runs after fullscreen.
All those fields, plus role/title/profile/schema, enter the step identity.
Set `verified: true` only after reviewing that role's screens. Generated
routes are unverified proposals, especially the asymmetric menu paths and
ROTT's undocumented arguments; they are never automatically promoted.

Reports, input screens and checkpoints live separately under
`build/calibration/gameplay/ipx/<title>/{host,join}/`. A completed pair adds
`pair.json`, binding both report hashes, the image digest and distinct-peer
traffic. Exploration remains NOT_RUN for acceptance even when complete.
An incomplete or unclean member cancels the peer; a successful exploration
member's NOT_RUN does not. Promotion checks the pair and both reports,
then stores only the selected role's checkpoint and provenance under
`calibration.roles`. Existing single-player provenance and inputs remain
unchanged. The acceptance pair is still blocked until both role checkpoints
and their launch inputs exist. With no single calibration yet, IPX promotion
can create a record whose `single` remains null; a later single promotion
can fill it on the same image while preserving the IPX records.

COMMIT bytes are staged on private D: media and copied by G20RUN.BAT into
the guest's C: journal. Teardown verifies the generated file as well as the
installed pins. No payload re-pin or canonical image change is needed.
The existing two-guest runner, isolated segment, 4 GiB memory preflight,
1500 MiB scopes and reservation of the other runner slots are retained;
a configured runner pool with only one slot refuses the pair.
