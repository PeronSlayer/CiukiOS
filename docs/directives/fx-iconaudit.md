# fx-iconaudit — every program and menu entry has its own correct icon; a clean Start menu (owner 2026-11-19 12:52)

Owner, furious, on the trial machine (test build a92b2aa0): "all those icons repeated at random make no sense".
Screenshot (private, view only): /home/peronslayer/Desktop/CiukiOS/legacy/local/physical/a92b2aa0/icons1252.png —
Start > Programs > Accessories > System Tools: Files, DOS Box, Backup, Disk Cleanup, Disk Defragmenter, Drive
Converter (FAT32) all show the same generic brown/orange program icon; several others (Clipboard Viewer, Log Viewer,
Hardware Report, Resource Meter, System Monitor) use icons that do not say what the program is; the Programs menu
mixes user programs with developer/demo entries (Ciuki Demo, Graphics Demo, Lua, Developer) and a "More... Open
Folder" item.

Required (whole class):
1. Inventory every program, Control Panel applet, Start-menu folder and shortcut, desktop icon and file type shipped
   (from the code: icon_map.c, shell launch tables, .lnk generation, Control Panel pages, apps/*) with the icon each
   shows today, in docs/validation/fx-iconaudit.md.
2. Give each one its own meaningful icon from the Tango Icon Theme 0.8.90 family in assets/icons (AGENTS.md rules:
   Tango is the official family; CiukiOS identity icons use the approved Ciuki portrait; deterministic conversions
   only, never redraw or invent artwork). Where Tango has no exact match, compose deterministically from Tango
   elements as the existing derived icons do (documented recipe), never reuse one generic icon for different
   programs. Every size the shell uses (16, 32, 48) generated; the icon inventory regenerated
   (apps/desktop/system_icons.py --prepare).
3. Start menu like Windows 98: user programs and Accessories (Games, System Tools, Communications, Entertainment)
   organised as Windows 98 does; developer and demo items only under a Developer folder (or hidden unless installed by
   the user); no odd entries like "More... Open Folder"; names localised EN/IT.
4. Host frame tests (real Start menu, Programs, Accessories, System Tools, Control Panel at 1024x768 EN and IT) that fail
   when two different programs share an icon; view every frame before re-recording.
Rules: AGENTS.md (icon identity and Tango licence notes), CiukiOS design language, report
build/codex/fx-iconaudit-report.md.
