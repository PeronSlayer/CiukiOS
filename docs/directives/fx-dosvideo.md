# fx-dosvideo — DOS game cinematics play smoothly (owner 2026-11-19 09:20)

Owner on the trial machine (test build 5aa45cc4): Warcraft II (DOS, from its CD) plays its intro videos in jerks.
Evidence (private, read in place): /home/peronslayer/Desktop/CiukiOS/legacy/local/physical/5aa45cc4/wc2-0920.txt (session
while the game sat at its menu) and wc2-intro-*.txt (a log captured during the intro, added by the lead). On the T23
the CD drive runs in ATAPI PIO mode.

Required (whole class: every DOS game that streams video from CD — Warcraft II, Command & Conquer, Red Alert, Diablo,
Duke3D intros, Smacker and VQA players):
1. Measure the whole pipeline during playback from the logs and on the host model: CD read throughput and CPU cost
   (ATAPI PIO vs Bus Master DMA: the T23's Intel PIIX4/ICH IDE supports DMA for ATAPI; enable it like Windows 98's
   ESDI_506.PDR / Linux ide-cd + ata_piix do, cite them, with the existing DMA quarantine rules), the DOS VM's VGA/VESA
   frame presentation (how often the window/full screen is refreshed, bytes per frame, dirty tracking), the Sound
   Blaster DMA/IRQ timing and the VM's scheduling while the host is otherwise idle.
2. Fix every stall found so a 640x480 256-colour Smacker video plays at its native rate with continuous audio, in the
   DOS window and full screen, as on Windows 98 (V86 VM with VDD/VxD virtualisation).
3. Host tests with time bounds for each fix; list the T23 records to check.
Rules: AGENTS.md (Windows 98 V86 model, not NTVDM; DMA quarantine policy; one QEMU by the lead only).
