# fx-aboutui: processor names, cache sizes and the build number (2026-11-19)

Host evidence only (no QEMU, no hardware). The About CiukiOS summary names the processor, the System Information
report and the support report carry its CPUID identity. This record lists the primary sources, what was taken from
them and what was not.

## Sources (fetched 2026-11-19)

| Document | URL | Used for |
| --- | --- | --- |
| Intel, *Intel Processor Identification and the CPUID Instruction*, application note 485, order number 241618-031 (September 2006) | https://kib.kiev.ua/x86docs/Intel/AppNote485/241618-031.pdf (mirror; intel.com's own page redirects to a 404 redirector) | table 3-3 (family/model signatures with notes 5-7), table 5-1 (Brand ID, with the two signature rules), section 3.1.3 and tables 3-6/3-7 (function 2 cache descriptors), section 5.2 (brand string) |
| AMD, *AMD Processor Recognition Application Note for Processors Prior to AMD Family 0Fh Processors*, publication 20734 revision 3.13 (December 2005) | https://kib.kiev.ua/x86docs/AMD/AMD-CPUID-Spec/20734-r3.13.pdf | table 3 (K5, K6, K6-2, K6-III, Athlon, Duron, Athlon XP/MP, Sempron signatures), sections 2.4 and 2.5 (extended functions `8000_0005h` L1 and `8000_0006h` L2) |
| Cyrix, *Cyrix CPU Detection Guide*, preliminary revision 1.01 (1997) | https://bitsavers.mirrorservice.org/components/cyrix/appnotes/Cyrix_CPU_Detection_Guide_1997.pdf | table 1 "Actual CPUID Result Values": 6x86 family 5 model 2, MediaGX family 4 model 4, 6x86MX family 6 model 0, GXm family 5 model 4 |
| Cyrix, application note 118, *MII BIOS Writer's Guide* | https://shot.org/mirrors/dos/dosdays.co.uk/media/cyrix/M2/118ap.pdf | section 3.5 and table 1: the MII returns family 06h like the 6x86MX (`EAX[15:0]` = `06xxh`, model 0); DIR0/DIR1 tell them apart |
| Cyrix, application note 112, *Cyrix CPU Detection Guide* (rev. 1.6) | https://shot.org/mirrors/dos/dosdays.co.uk/media/cyrix/112ap.pdf | which chips have CPUID: 6x86, 6x86L and MediaGX only with CPUID turned on, 6x86MX/MII/GXm on at reset; Cx486 and 5x86 have none (identified by DIR0/DIR1) |
| IDT, *WinChip 2 Processor Data Sheet* (preliminary, September 1998) | https://gkernel.sourceforge.net/specs/via/WinChip.pdf.bz2 | section 3.3.5: WinChip C6 family 5 model 4, WinChip 2 family 5 model 8 (also lists Cyrix 6x86MX 6/0 and AMD-K6 5/6-9) |
| VIA, *C3 Nehemiah Processor Datasheet* rev. 1.13 (29 Sept. 2004) | https://www.elite.parts/datasheets/2r2mv8lo.pdf | section 2.3.6: VIA C3 Nehemiah family 6 model 9 |
| VIA, *Eden ESP Processor Datasheet* v1.4 (November 2002) | https://bitsavers.mirrorservice.org/components/viaTechnologies/Eden_v1.4_2002.pdf | section 3.3.5: Eden ESP 4000/5000/6000 (Samuel 2 or Ezra core) family 6 model 7, Eden ESP 8000 family 6 model 9 |
| AMD 20734 rev. 3.13, table 3 (same document as above) | | Am486 and Am5x86: family 4, model `yyyy1`; section 3.1: no name string on these processors |
| Microsoft, *ShellAboutW* | https://learn.microsoft.com/en-us/windows/win32/api/shellapi/nf-shellapi-shellaboutw | `szApp`: "text to be displayed in the title bar ... If the text contains a separator (#) ... the first part" in the title bar |

The Windows 98 Resource Kit (`build/rskt`) has no ShellAbout page; its chapter 27 table 27.1 (Microsoft System
Information) is the model for the About / System Information split.

## What the earlier table got wrong (corrected)

The first round of this work named processors from memory. Against table 3-3 and 3 the following were wrong and
are fixed in `about_cpu_marketing` (`apps/desktop/about_facts.h`):

| Signature | Earlier | Now (source) |
| --- | --- | --- |
| Intel family 6 model 6 | "Pentium II or Celeron" | "Intel Celeron" (table 3-3: "Celeron processor, model 6") |
| Intel family 5 model 8 | "Pentium MMX" | not named: absent from table 3-3 ("Intel x86 Family 5 Model 8") |
| Intel family 6 model 11 | "Pentium III or Celeron" | Brand ID (table 5-1: 6 = Mobile Intel Pentium III Processor-M, 7 = Mobile Celeron, 3 with signature 6B1 = Celeron); without a Brand ID "Pentium III" (table 3-3: "model B") |
| Intel family 6 models 5 and 7 | fixed name | told apart by the L2 size (notes 5 and 6): no L2 is a Celeron, 1-2 MB a Xeon |
| AMD family 5 model 13 | "AMD K6-III" | not named: absent from table 3 |
| AMD family 6 model 6 | "AMD Athlon" | "AMD Athlon or Duron" (table 3 lists Athlon MP/XP, Mobile Athlon 4 and Duron at model 6) |
| AMD family 6 models 8 and 10 | "AMD Athlon" | "AMD Athlon XP or Sempron" |

| Intel family 6 models 9 and 13 | "Pentium M" | "Intel Pentium M or Celeron M" (table 3-3 lists both for each model; re-checked 2026-11-19 in the implementer's second session against the same PDF) |

### Vendors added in the third round (fetched 2026-11-19)

| Vendor, family/model | Name shown | Source |
| --- | --- | --- |
| AMD family 4, model with bit 0 set | "AMD Am486 or Am5x86" | 20734 table 3 (the document gives no model list: "contact your AMD representative"), so the two families stay together; an even model is not named |
| Cyrix 4/4, 5/2, 5/4, 6/0 | "Cyrix MediaGX", "Cyrix 6x86 or 6x86L", "Cyrix GXm", "Cyrix 6x86MX or MII" | Detection Guide 1997 table 1; AN118 (MII = 6/0); the 6x86 and 6x86L share 5/2 in table 1 |
| Centaur/VIA 5/4, 5/8 | "IDT WinChip C6", "IDT WinChip 2" | WinChip 2 data sheet 3.3.5 |
| Centaur/VIA 6/7, 6/9 | "VIA C3 or Eden" (refined in round 4 below: core names) | Eden ESP data sheet 3.3.5 (6/7 and 6/9), Nehemiah data sheet 2.3.6 (6/9) |

### Round 4: VIA C3 family and Cyrix III (fetched 2026-11-19, section 3.3.5 "EDX value after reset" of each data sheet)

| Document | URL | Signature it states |
| --- | --- | --- |
| VIA, *Cyrix III Processor Datasheet* (Nov. 2000) | https://bitsavers.mirrorservice.org/components/cyrix/VIA_Cyrix_III_Processor_Data_Sheet_200011.pdf | VIA Cyrix III: family 6 model 6 (Samuel core), `CentaurHauls` |
| VIA, *C3 Samuel 2 Processor Datasheet* v1.12 (Oct. 2004) | https://datasheets.chipdb.org/VIA/Samuel2/VIA%20C3%20Samuel%202%20Datasheet%20V1.12.pdf | Samuel 2: 6/7 |
| VIA, *C3 in EBGA Datasheet* (25 July 2003) | https://datasheets.chipdb.org/VIA/EBGA/C3%20EBGA%20Datasheet.pdf | Samuel 2: 6/7 stepping "begins at 0"; Ezra: 6/7 "begins at 8"; Ezra-T: 6/8 "begins at 0" |
| VIA, *Eden ESP Processor Datasheet* v1.4 (Nov. 2002) | https://bitsavers.mirrorservice.org/components/viaTechnologies/Eden_v1.4_2002.pdf | Eden ESP 4000/5000/6000 6/7; ESP 8000 6/9 (the same cores under the Eden name) |
| VIA, *C3 Nehemiah Processor Datasheet* rev. 1.13 | https://www.elite.parts/datasheets/2r2mv8lo.pdf | Nehemiah: 6/9 |
| Cyrix, application note 120, *Cyrix III CPU BIOS Writer's Guide* rev. 1.1 (24 Nov. 1999) | https://datasheets.chipdb.org/VIA/Joshua/cyr3_bios.pdf | tables 1, 3 and 9: Cyrix III: `CyrixInstead`, family 6 model 5 |
| Linux `arch/x86/kernel/cpu/centaur.c` (upstream source) | https://github.com/torvalds/linux/blob/master/arch/x86/kernel/cpu/centaur.c | WinChip 3: family 5 model 9 (no IDT data sheet of it could be found) |

Rows added to `about_cpu_marketing`: Centaur 5/9 "IDT WinChip 3"; 6/6 "VIA Cyrix III"; 6/7 "VIA C3 or Eden (Samuel 2)" for stepping 0-7 and
"VIA C3 or Eden (Ezra)" from stepping 8 (the EBGA data sheet gives Ezra's start; Samuel 2 below it is the complement); 6/8 "VIA C3 or Eden
(Ezra-T)"; 6/9 "VIA C3 or Eden (Nehemiah)"; Cyrix 6/5 "Cyrix III". The Eden ESP data sheets give the same values for the same cores, so a
C3 and an Eden of one core cannot be told apart, and the name keeps both. The C3 brand string ("VIA Ezra" and the like, extended function
8000_0002h) wins whenever the chip returns one. Still generic: Cyrix other models (the 5x86 and Cx486 have no CPUID), VIA 6/10 and later,
Transmeta, Geode, UMC, NexGen (no table was read). Tests: `about_facts_test.c`, rows for every signature above and the stepping boundary 7/8.

Every CPU of the 1998-2004 targets with a brand string (Pentium 4, Athlon XP and later) is named by that string.

## Decisions

* Cache sizes come from Intel function 2 (descriptors in table 3-7: L1D 06h..., L1I, L2 39h-87h, L3 22h-4Dh; 49h is L3 except
  family 6 model 0Fh) and AMD extended functions 5 and 6. Not decoded: the Pentium 4 trace cache (70h-73h, micro-ops)
  and function 4 (outside the supported hardware). Cyrix and VIA cache descriptors are not decoded (no table was read).
* The build number is the commit count of the built source: deterministic for a source state, increasing, not the hash.
  It is 0 outside a git checkout, and then the pages show no build number.
* The About page shows `ciuki_version_name(uname version)`, which is exactly the build manifest's `version_display`
  (`scripts/ciuki_version.py` `identity()["display"]`), for example `1.0.0 Beta 1`.
* The hash stays only in Copy and System Information.

## Tests

`tests/host/cpuid_cache_test.c` (decoding), `tests/host/devices_test.c` (production snapshot for a Pentium III-M, an Athlon and a
CPU without function 2), `tests/host/desktop/about_facts_test.c` (every table row above), `tests/host/abi_layout_test.c` (record
rows), `tests/host/test_credits.py`.

Unverified on real silicon: the descriptors and Brand ID of the T23 are those the documents define; the first hardware image that
carries this change should be checked against the T23's own CPUID dump.
