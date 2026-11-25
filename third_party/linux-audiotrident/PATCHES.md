# Build copies and platform substitutions

`upstream/` is pristine Linux v6.12, verified by Git blob IDs in UPSTREAM.json.
The snapshot contains those exact bytes. `port/` keeps complete translation
units with only unsigned register-packing fixes; no driver paths are removed.

Source transformations, in order (oracle: tests/host/audio/test_audiotrident.py):

1. Suffix integer literals immediately before a left-shift operator with `U`.
   This preserves hardware bit masks, including bit 31 and 0xffff << 16.
2. In trident_main.c cast GVSel, CSO, ESO, Delta and Attribute to unsigned int
   before direct left shifts, and cast IEC958 status bytes before shifts.
   These narrow unsigned fields otherwise promote to signed int (notably
   GVSel << 31 and Delta << 24). Register words remain the low 32 bits.
3. Suffix hexadecimal masks after `&` with `U`, preventing narrow macro
   operands from signed promotion (notably ES_SRC_RAM_ADDRO(64) << 25).

All source-line changes are listed in the unified diff below. Unchanged
headers/helpers are copied to preserve relative includes and source review.

The private compatibility layer substitutes Linux platform interfaces:

- Native PCI admission, resource leases, existing IRQ membership and DMA pins
  replace Linux PCI enumeration/devres registration. MMIO is not used by these
  I/O BAR drivers. Only claimed BAR ports and saved Trident config 40h-46h are
  reachable. Native binding invokes upstream create/mixer/PCM helpers; the
  complete registration translation unit is compile-checked, without invoking
  its static device counter or Linux device publication.
- Native mutexes and interrupt save/restore implement ALSA locks. Delay polls
  are finite; native TSC implements short holds, sleep implements long holds;
  host models advance their independent clock. `cond_resched` pauses in a
  timer-preemptible thread instead of imposing a sleep on every SRC poll.
- Bounded, tracked heap/pages implement Linux allocations. NX translation
  tables, silent pages and ES1370 phantom storage have separate DMA leases
  and pins. A failed stop/master/TLB/restore/unpin proof retains state.
- PCM runtime, buffer metadata, ops and independent period counters implement
  private ALSA objects. Backend-owned PCM rings replace managed-buffer
  allocation; NX scatter/gather lookup maps the already pinned contiguous
  native ring page by page. Upstream TLB allocation remains active.
- AC97 bus transactions are upstream; shared CiukiOS codec policy supplies the
  native mixer. AK4531's complete mixer/register initialization is compiled
  and invoked; native controls write through that bus and maintain its shadow.
  Linux control/procfs registration has no public native counterpart. Extra
  PCM/control endpoints compile privately and are not advertised.
- Gameport is disabled through the upstream CONFIG_GAMEPORT selection (the
  module default does not enable an unowned gameport). No hardware legacy DOS
  endpoint is exposed. DOS audio stays on the existing virtual SB16/OPL3 path.
  Trident MPU401 publication is replaced by native publication; no new native
  MPU endpoint is claimed. Existing AudioPCI MIDI uses upstream output ops;
  its bounded native queue feeds snd_rawmidi_transmit. Input is not published.
- Upstream suspend/resume units compile; native suspend stops/mutes under
  retained ownership and resume reconstructs upstream hardware/private state.
- Every external helper is prefixed `at_`. The nm oracle checks duplicate
  definitions, closure and collisions against other built objects/libraries.
  Compatibility diagnostic pragmas cover unused Linux publication functions
  and upstream signed comparisons, without changing sanitizer instrumentation.

```diff
--- upstream/include/sound/asoundef.h
+++ port/include/sound/asoundef.h
@@ -14,35 +14,35 @@
  ****************************************************************************/
 
 /* AES/IEC958 channel status bits */
-#define IEC958_AES0_PROFESSIONAL	(1<<0)	/* 0 = consumer, 1 = professional */
-#define IEC958_AES0_NONAUDIO		(1<<1)	/* 0 = audio, 1 = non-audio */
-#define IEC958_AES0_PRO_EMPHASIS	(7<<2)	/* mask - emphasis */
-#define IEC958_AES0_PRO_EMPHASIS_NOTID	(0<<2)	/* emphasis not indicated */
-#define IEC958_AES0_PRO_EMPHASIS_NONE	(1<<2)	/* none emphasis */
-#define IEC958_AES0_PRO_EMPHASIS_5015	(3<<2)	/* 50/15us emphasis */
-#define IEC958_AES0_PRO_EMPHASIS_CCITT	(7<<2)	/* CCITT J.17 emphasis */
-#define IEC958_AES0_PRO_FREQ_UNLOCKED	(1<<5)	/* source sample frequency: 0 = locked, 1 = unlocked */
-#define IEC958_AES0_PRO_FS		(3<<6)	/* mask - sample frequency */
-#define IEC958_AES0_PRO_FS_NOTID	(0<<6)	/* fs not indicated */
-#define IEC958_AES0_PRO_FS_44100	(1<<6)	/* 44.1kHz */
-#define IEC958_AES0_PRO_FS_48000	(2<<6)	/* 48kHz */
-#define IEC958_AES0_PRO_FS_32000	(3<<6)	/* 32kHz */
-#define IEC958_AES0_CON_NOT_COPYRIGHT	(1<<2)	/* 0 = copyright, 1 = not copyright */
-#define IEC958_AES0_CON_EMPHASIS	(7<<3)	/* mask - emphasis */
-#define IEC958_AES0_CON_EMPHASIS_NONE	(0<<3)	/* none emphasis */
-#define IEC958_AES0_CON_EMPHASIS_5015	(1<<3)	/* 50/15us emphasis */
-#define IEC958_AES0_CON_MODE		(3<<6)	/* mask - mode */
-#define IEC958_AES1_PRO_MODE		(15<<0)	/* mask - channel mode */
-#define IEC958_AES1_PRO_MODE_NOTID	(0<<0)	/* not indicated */
-#define IEC958_AES1_PRO_MODE_STEREOPHONIC (2<<0) /* stereophonic - ch A is left */
-#define IEC958_AES1_PRO_MODE_SINGLE	(4<<0)	/* single channel */
-#define IEC958_AES1_PRO_MODE_TWO	(8<<0)	/* two channels */
-#define IEC958_AES1_PRO_MODE_PRIMARY	(12<<0)	/* primary/secondary */
-#define IEC958_AES1_PRO_MODE_BYTE3	(15<<0)	/* vector to byte 3 */
-#define IEC958_AES1_PRO_USERBITS	(15<<4)	/* mask - user bits */
-#define IEC958_AES1_PRO_USERBITS_NOTID	(0<<4)	/* not indicated */
-#define IEC958_AES1_PRO_USERBITS_192	(8<<4)	/* 192-bit structure */
-#define IEC958_AES1_PRO_USERBITS_UDEF	(12<<4)	/* user defined application */
+#define IEC958_AES0_PROFESSIONAL	(1U<<0)	/* 0 = consumer, 1 = professional */
+#define IEC958_AES0_NONAUDIO		(1U<<1)	/* 0 = audio, 1 = non-audio */
+#define IEC958_AES0_PRO_EMPHASIS	(7U<<2)	/* mask - emphasis */
+#define IEC958_AES0_PRO_EMPHASIS_NOTID	(0U<<2)	/* emphasis not indicated */
+#define IEC958_AES0_PRO_EMPHASIS_NONE	(1U<<2)	/* none emphasis */
+#define IEC958_AES0_PRO_EMPHASIS_5015	(3U<<2)	/* 50/15us emphasis */
+#define IEC958_AES0_PRO_EMPHASIS_CCITT	(7U<<2)	/* CCITT J.17 emphasis */
+#define IEC958_AES0_PRO_FREQ_UNLOCKED	(1U<<5)	/* source sample frequency: 0 = locked, 1 = unlocked */
+#define IEC958_AES0_PRO_FS		(3U<<6)	/* mask - sample frequency */
+#define IEC958_AES0_PRO_FS_NOTID	(0U<<6)	/* fs not indicated */
+#define IEC958_AES0_PRO_FS_44100	(1U<<6)	/* 44.1kHz */
+#define IEC958_AES0_PRO_FS_48000	(2U<<6)	/* 48kHz */
+#define IEC958_AES0_PRO_FS_32000	(3U<<6)	/* 32kHz */
+#define IEC958_AES0_CON_NOT_COPYRIGHT	(1U<<2)	/* 0 = copyright, 1 = not copyright */
+#define IEC958_AES0_CON_EMPHASIS	(7U<<3)	/* mask - emphasis */
+#define IEC958_AES0_CON_EMPHASIS_NONE	(0U<<3)	/* none emphasis */
+#define IEC958_AES0_CON_EMPHASIS_5015	(1U<<3)	/* 50/15us emphasis */
+#define IEC958_AES0_CON_MODE		(3U<<6)	/* mask - mode */
+#define IEC958_AES1_PRO_MODE		(15U<<0)	/* mask - channel mode */
+#define IEC958_AES1_PRO_MODE_NOTID	(0U<<0)	/* not indicated */
+#define IEC958_AES1_PRO_MODE_STEREOPHONIC (2U<<0) /* stereophonic - ch A is left */
+#define IEC958_AES1_PRO_MODE_SINGLE	(4U<<0)	/* single channel */
+#define IEC958_AES1_PRO_MODE_TWO	(8U<<0)	/* two channels */
+#define IEC958_AES1_PRO_MODE_PRIMARY	(12U<<0)	/* primary/secondary */
+#define IEC958_AES1_PRO_MODE_BYTE3	(15U<<0)	/* vector to byte 3 */
+#define IEC958_AES1_PRO_USERBITS	(15U<<4)	/* mask - user bits */
+#define IEC958_AES1_PRO_USERBITS_NOTID	(0U<<4)	/* not indicated */
+#define IEC958_AES1_PRO_USERBITS_192	(8U<<4)	/* 192-bit structure */
+#define IEC958_AES1_PRO_USERBITS_UDEF	(12U<<4)	/* user defined application */
 #define IEC958_AES1_CON_CATEGORY	0x7f
 #define IEC958_AES1_CON_GENERAL		0x00
 #define IEC958_AES1_CON_LASEROPT_MASK	0x07
@@ -95,110 +95,110 @@
 #define IEC958_AES1_CON_SOLIDMEM_DIGITAL_RECORDER_PLAYER (IEC958_AES1_CON_SOLIDMEM_ID|0x00)
 #define IEC958_AES1_CON_SOLIDMEM_OTHER	(IEC958_AES1_CON_SOLIDMEM_ID|0x70)
 #define IEC958_AES1_CON_EXPERIMENTAL	0x40
-#define IEC958_AES1_CON_ORIGINAL	(1<<7)	/* this bits depends on the category code */
-#define IEC958_AES2_PRO_SBITS		(7<<0)	/* mask - sample bits */
-#define IEC958_AES2_PRO_SBITS_20	(2<<0)	/* 20-bit - coordination */
-#define IEC958_AES2_PRO_SBITS_24	(4<<0)	/* 24-bit - main audio */
-#define IEC958_AES2_PRO_SBITS_UDEF	(6<<0)	/* user defined application */
-#define IEC958_AES2_PRO_WORDLEN		(7<<3)	/* mask - source word length */
-#define IEC958_AES2_PRO_WORDLEN_NOTID	(0<<3)	/* not indicated */
-#define IEC958_AES2_PRO_WORDLEN_22_18	(2<<3)	/* 22-bit or 18-bit */
-#define IEC958_AES2_PRO_WORDLEN_23_19	(4<<3)	/* 23-bit or 19-bit */
-#define IEC958_AES2_PRO_WORDLEN_24_20	(5<<3)	/* 24-bit or 20-bit */
-#define IEC958_AES2_PRO_WORDLEN_20_16	(6<<3)	/* 20-bit or 16-bit */
-#define IEC958_AES2_CON_SOURCE		(15<<0)	/* mask - source number */
-#define IEC958_AES2_CON_SOURCE_UNSPEC	(0<<0)	/* unspecified */
-#define IEC958_AES2_CON_CHANNEL		(15<<4)	/* mask - channel number */
-#define IEC958_AES2_CON_CHANNEL_UNSPEC	(0<<4)	/* unspecified */
-#define IEC958_AES3_CON_FS		((1<<7) | (15<<0)) /* mask - sample frequency */
-#define IEC958_AES3_CON_FS_44100	(0<<0)	/* 44.1kHz */
-#define IEC958_AES3_CON_FS_NOTID	(1<<0)	/* non indicated */
-#define IEC958_AES3_CON_FS_48000	(2<<0)	/* 48kHz */
-#define IEC958_AES3_CON_FS_32000	(3<<0)	/* 32kHz */
-#define IEC958_AES3_CON_FS_22050	(4<<0)	/* 22.05kHz */
-#define IEC958_AES3_CON_FS_384000	(5<<0)	/* 384kHz */
-#define IEC958_AES3_CON_FS_24000	(6<<0)	/* 24kHz */
-#define IEC958_AES3_CON_FS_88200	(8<<0)	/* 88.2kHz */
-#define IEC958_AES3_CON_FS_768000	(9<<0)	/* 768kHz */
-#define IEC958_AES3_CON_FS_96000	(10<<0)	/* 96kHz */
-#define IEC958_AES3_CON_FS_176400	(12<<0)	/* 176.4kHz */
-#define IEC958_AES3_CON_FS_352400	(13<<0) /* 352.4kHz */
-#define IEC958_AES3_CON_FS_192000	(14<<0)	/* 192kHz */
-#define IEC958_AES3_CON_FS_128000	((1<<7) | (11<<0)) /* 128kHz */
-#define IEC958_AES3_CON_FS_705600	((1<<7) | (13<<0)) /* 705.6kHz */
-#define IEC958_AES3_CON_CLOCK		(3<<4)	/* mask - clock accuracy */
-#define IEC958_AES3_CON_CLOCK_1000PPM	(0<<4)	/* 1000 ppm */
-#define IEC958_AES3_CON_CLOCK_50PPM	(1<<4)	/* 50 ppm */
-#define IEC958_AES3_CON_CLOCK_VARIABLE	(2<<4)	/* variable pitch */
-#define IEC958_AES4_CON_MAX_WORDLEN_24	(1<<0)	/* 0 = 20-bit, 1 = 24-bit */
-#define IEC958_AES4_CON_WORDLEN		(7<<1)	/* mask - sample word length */
-#define IEC958_AES4_CON_WORDLEN_NOTID	(0<<1)	/* not indicated */
-#define IEC958_AES4_CON_WORDLEN_20_16	(1<<1)	/* 20-bit or 16-bit */
-#define IEC958_AES4_CON_WORDLEN_22_18	(2<<1)	/* 22-bit or 18-bit */
-#define IEC958_AES4_CON_WORDLEN_23_19	(4<<1)	/* 23-bit or 19-bit */
-#define IEC958_AES4_CON_WORDLEN_24_20	(5<<1)	/* 24-bit or 20-bit */
-#define IEC958_AES4_CON_WORDLEN_21_17	(6<<1)	/* 21-bit or 17-bit */
-#define IEC958_AES4_CON_ORIGFS		(15<<4)	/* mask - original sample frequency */
-#define IEC958_AES4_CON_ORIGFS_NOTID	(0<<4)	/* not indicated */
-#define IEC958_AES4_CON_ORIGFS_192000	(1<<4)	/* 192kHz */
-#define IEC958_AES4_CON_ORIGFS_12000	(2<<4)	/* 12kHz */
-#define IEC958_AES4_CON_ORIGFS_176400	(3<<4)	/* 176.4kHz */
-#define IEC958_AES4_CON_ORIGFS_96000	(5<<4)	/* 96kHz */
-#define IEC958_AES4_CON_ORIGFS_8000	(6<<4)	/* 8kHz */
-#define IEC958_AES4_CON_ORIGFS_88200	(7<<4)	/* 88.2kHz */
-#define IEC958_AES4_CON_ORIGFS_16000	(8<<4)	/* 16kHz */
-#define IEC958_AES4_CON_ORIGFS_24000	(9<<4)	/* 24kHz */
-#define IEC958_AES4_CON_ORIGFS_11025	(10<<4)	/* 11.025kHz */
-#define IEC958_AES4_CON_ORIGFS_22050	(11<<4)	/* 22.05kHz */
-#define IEC958_AES4_CON_ORIGFS_32000	(12<<4)	/* 32kHz */
-#define IEC958_AES4_CON_ORIGFS_48000	(13<<4)	/* 48kHz */
-#define IEC958_AES4_CON_ORIGFS_44100	(15<<4)	/* 44.1kHz */
-#define IEC958_AES5_CON_CGMSA		(3<<0)	/* mask - CGMS-A */
-#define IEC958_AES5_CON_CGMSA_COPYFREELY (0<<0)	/* copying is permitted without restriction */
-#define IEC958_AES5_CON_CGMSA_COPYONCE	(1<<0)	/* one generation of copies may be made */
-#define IEC958_AES5_CON_CGMSA_COPYNOMORE (2<<0)	/* condition not be used */
-#define IEC958_AES5_CON_CGMSA_COPYNEVER	(3<<0)	/* no copying is permitted */
+#define IEC958_AES1_CON_ORIGINAL	(1U<<7)	/* this bits depends on the category code */
+#define IEC958_AES2_PRO_SBITS		(7U<<0)	/* mask - sample bits */
+#define IEC958_AES2_PRO_SBITS_20	(2U<<0)	/* 20-bit - coordination */
+#define IEC958_AES2_PRO_SBITS_24	(4U<<0)	/* 24-bit - main audio */
+#define IEC958_AES2_PRO_SBITS_UDEF	(6U<<0)	/* user defined application */
+#define IEC958_AES2_PRO_WORDLEN		(7U<<3)	/* mask - source word length */
+#define IEC958_AES2_PRO_WORDLEN_NOTID	(0U<<3)	/* not indicated */
+#define IEC958_AES2_PRO_WORDLEN_22_18	(2U<<3)	/* 22-bit or 18-bit */
+#define IEC958_AES2_PRO_WORDLEN_23_19	(4U<<3)	/* 23-bit or 19-bit */
+#define IEC958_AES2_PRO_WORDLEN_24_20	(5U<<3)	/* 24-bit or 20-bit */
+#define IEC958_AES2_PRO_WORDLEN_20_16	(6U<<3)	/* 20-bit or 16-bit */
+#define IEC958_AES2_CON_SOURCE		(15U<<0)	/* mask - source number */
+#define IEC958_AES2_CON_SOURCE_UNSPEC	(0U<<0)	/* unspecified */
+#define IEC958_AES2_CON_CHANNEL		(15U<<4)	/* mask - channel number */
+#define IEC958_AES2_CON_CHANNEL_UNSPEC	(0U<<4)	/* unspecified */
+#define IEC958_AES3_CON_FS		((1U<<7) | (15U<<0)) /* mask - sample frequency */
+#define IEC958_AES3_CON_FS_44100	(0U<<0)	/* 44.1kHz */
+#define IEC958_AES3_CON_FS_NOTID	(1U<<0)	/* non indicated */
+#define IEC958_AES3_CON_FS_48000	(2U<<0)	/* 48kHz */
+#define IEC958_AES3_CON_FS_32000	(3U<<0)	/* 32kHz */
+#define IEC958_AES3_CON_FS_22050	(4U<<0)	/* 22.05kHz */
+#define IEC958_AES3_CON_FS_384000	(5U<<0)	/* 384kHz */
+#define IEC958_AES3_CON_FS_24000	(6U<<0)	/* 24kHz */
+#define IEC958_AES3_CON_FS_88200	(8U<<0)	/* 88.2kHz */
+#define IEC958_AES3_CON_FS_768000	(9U<<0)	/* 768kHz */
+#define IEC958_AES3_CON_FS_96000	(10U<<0)	/* 96kHz */
+#define IEC958_AES3_CON_FS_176400	(12U<<0)	/* 176.4kHz */
+#define IEC958_AES3_CON_FS_352400	(13U<<0) /* 352.4kHz */
+#define IEC958_AES3_CON_FS_192000	(14U<<0)	/* 192kHz */
+#define IEC958_AES3_CON_FS_128000	((1U<<7) | (11U<<0)) /* 128kHz */
+#define IEC958_AES3_CON_FS_705600	((1U<<7) | (13U<<0)) /* 705.6kHz */
+#define IEC958_AES3_CON_CLOCK		(3U<<4)	/* mask - clock accuracy */
+#define IEC958_AES3_CON_CLOCK_1000PPM	(0U<<4)	/* 1000 ppm */
+#define IEC958_AES3_CON_CLOCK_50PPM	(1U<<4)	/* 50 ppm */
+#define IEC958_AES3_CON_CLOCK_VARIABLE	(2U<<4)	/* variable pitch */
+#define IEC958_AES4_CON_MAX_WORDLEN_24	(1U<<0)	/* 0 = 20-bit, 1 = 24-bit */
+#define IEC958_AES4_CON_WORDLEN		(7U<<1)	/* mask - sample word length */
+#define IEC958_AES4_CON_WORDLEN_NOTID	(0U<<1)	/* not indicated */
+#define IEC958_AES4_CON_WORDLEN_20_16	(1U<<1)	/* 20-bit or 16-bit */
+#define IEC958_AES4_CON_WORDLEN_22_18	(2U<<1)	/* 22-bit or 18-bit */
+#define IEC958_AES4_CON_WORDLEN_23_19	(4U<<1)	/* 23-bit or 19-bit */
+#define IEC958_AES4_CON_WORDLEN_24_20	(5U<<1)	/* 24-bit or 20-bit */
+#define IEC958_AES4_CON_WORDLEN_21_17	(6U<<1)	/* 21-bit or 17-bit */
+#define IEC958_AES4_CON_ORIGFS		(15U<<4)	/* mask - original sample frequency */
+#define IEC958_AES4_CON_ORIGFS_NOTID	(0U<<4)	/* not indicated */
+#define IEC958_AES4_CON_ORIGFS_192000	(1U<<4)	/* 192kHz */
+#define IEC958_AES4_CON_ORIGFS_12000	(2U<<4)	/* 12kHz */
+#define IEC958_AES4_CON_ORIGFS_176400	(3U<<4)	/* 176.4kHz */
+#define IEC958_AES4_CON_ORIGFS_96000	(5U<<4)	/* 96kHz */
+#define IEC958_AES4_CON_ORIGFS_8000	(6U<<4)	/* 8kHz */
+#define IEC958_AES4_CON_ORIGFS_88200	(7U<<4)	/* 88.2kHz */
+#define IEC958_AES4_CON_ORIGFS_16000	(8U<<4)	/* 16kHz */
+#define IEC958_AES4_CON_ORIGFS_24000	(9U<<4)	/* 24kHz */
+#define IEC958_AES4_CON_ORIGFS_11025	(10U<<4)	/* 11.025kHz */
+#define IEC958_AES4_CON_ORIGFS_22050	(11U<<4)	/* 22.05kHz */
+#define IEC958_AES4_CON_ORIGFS_32000	(12U<<4)	/* 32kHz */
+#define IEC958_AES4_CON_ORIGFS_48000	(13U<<4)	/* 48kHz */
+#define IEC958_AES4_CON_ORIGFS_44100	(15U<<4)	/* 44.1kHz */
+#define IEC958_AES5_CON_CGMSA		(3U<<0)	/* mask - CGMS-A */
+#define IEC958_AES5_CON_CGMSA_COPYFREELY (0U<<0)	/* copying is permitted without restriction */
+#define IEC958_AES5_CON_CGMSA_COPYONCE	(1U<<0)	/* one generation of copies may be made */
+#define IEC958_AES5_CON_CGMSA_COPYNOMORE (2U<<0)	/* condition not be used */
+#define IEC958_AES5_CON_CGMSA_COPYNEVER	(3U<<0)	/* no copying is permitted */
 
 /****************************************************************************
  *                                                                          *
  *        CEA-861 Audio InfoFrame. Used in HDMI and DisplayPort		    *
  *                                                                          *
  ****************************************************************************/
-#define CEA861_AUDIO_INFOFRAME_DB1CC		(7<<0) /* mask - channel count */
-#define CEA861_AUDIO_INFOFRAME_DB1CT		(0xf<<4) /* mask - coding type */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_FROM_STREAM (0<<4) /* refer to stream */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_IEC60958	(1<<4) /* IEC-60958 L-PCM */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_AC3	(2<<4) /* AC-3 */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_MPEG1	(3<<4) /* MPEG1 Layers 1 & 2 */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_MP3	(4<<4) /* MPEG1 Layer 3 */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_MPEG2_MULTICH (5<<4) /* MPEG2 Multichannel */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_AAC	(6<<4) /* AAC */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_DTS	(7<<4) /* DTS */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_ATRAC	(8<<4) /* ATRAC */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_ONEBIT	(9<<4) /* One Bit Audio */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_DOLBY_DIG_PLUS (10<<4) /* Dolby Digital + */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_DTS_HD	(11<<4) /* DTS-HD */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_MAT	(12<<4) /* MAT (MLP) */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_DST	(13<<4) /* DST */
-#define CEA861_AUDIO_INFOFRAME_DB1CT_WMA_PRO	(14<<4) /* WMA Pro */
-#define CEA861_AUDIO_INFOFRAME_DB2SF		(7<<2) /* mask - sample frequency */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_FROM_STREAM (0<<2) /* refer to stream */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_32000	(1<<2) /* 32kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_44100	(2<<2) /* 44.1kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_48000	(3<<2) /* 48kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_88200	(4<<2) /* 88.2kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_96000	(5<<2) /* 96kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_176400	(6<<2) /* 176.4kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SF_192000	(7<<2) /* 192kHz */
-#define CEA861_AUDIO_INFOFRAME_DB2SS		(3<<0) /* mask - sample size */
-#define CEA861_AUDIO_INFOFRAME_DB2SS_FROM_STREAM (0<<0) /* refer to stream */
-#define CEA861_AUDIO_INFOFRAME_DB2SS_16BIT	(1<<0) /* 16 bits */
-#define CEA861_AUDIO_INFOFRAME_DB2SS_20BIT	(2<<0) /* 20 bits */
-#define CEA861_AUDIO_INFOFRAME_DB2SS_24BIT	(3<<0) /* 24 bits */
-#define CEA861_AUDIO_INFOFRAME_DB5_DM_INH	(1<<7) /* mask - inhibit downmixing */
-#define CEA861_AUDIO_INFOFRAME_DB5_DM_INH_PERMITTED (0<<7) /* stereo downmix permitted */
-#define CEA861_AUDIO_INFOFRAME_DB5_DM_INH_PROHIBITED (1<<7) /* stereo downmis prohibited */
-#define CEA861_AUDIO_INFOFRAME_DB5_LSV		(0xf<<3) /* mask - level-shift values */
+#define CEA861_AUDIO_INFOFRAME_DB1CC		(7U<<0) /* mask - channel count */
+#define CEA861_AUDIO_INFOFRAME_DB1CT		(0xfU<<4) /* mask - coding type */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_FROM_STREAM (0U<<4) /* refer to stream */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_IEC60958	(1U<<4) /* IEC-60958 L-PCM */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_AC3	(2U<<4) /* AC-3 */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_MPEG1	(3U<<4) /* MPEG1 Layers 1 & 2 */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_MP3	(4U<<4) /* MPEG1 Layer 3 */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_MPEG2_MULTICH (5U<<4) /* MPEG2 Multichannel */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_AAC	(6U<<4) /* AAC */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_DTS	(7U<<4) /* DTS */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_ATRAC	(8U<<4) /* ATRAC */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_ONEBIT	(9U<<4) /* One Bit Audio */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_DOLBY_DIG_PLUS (10U<<4) /* Dolby Digital + */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_DTS_HD	(11U<<4) /* DTS-HD */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_MAT	(12U<<4) /* MAT (MLP) */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_DST	(13U<<4) /* DST */
+#define CEA861_AUDIO_INFOFRAME_DB1CT_WMA_PRO	(14U<<4) /* WMA Pro */
+#define CEA861_AUDIO_INFOFRAME_DB2SF		(7U<<2) /* mask - sample frequency */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_FROM_STREAM (0U<<2) /* refer to stream */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_32000	(1U<<2) /* 32kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_44100	(2U<<2) /* 44.1kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_48000	(3U<<2) /* 48kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_88200	(4U<<2) /* 88.2kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_96000	(5U<<2) /* 96kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_176400	(6U<<2) /* 176.4kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SF_192000	(7U<<2) /* 192kHz */
+#define CEA861_AUDIO_INFOFRAME_DB2SS		(3U<<0) /* mask - sample size */
+#define CEA861_AUDIO_INFOFRAME_DB2SS_FROM_STREAM (0U<<0) /* refer to stream */
+#define CEA861_AUDIO_INFOFRAME_DB2SS_16BIT	(1U<<0) /* 16 bits */
+#define CEA861_AUDIO_INFOFRAME_DB2SS_20BIT	(2U<<0) /* 20 bits */
+#define CEA861_AUDIO_INFOFRAME_DB2SS_24BIT	(3U<<0) /* 24 bits */
+#define CEA861_AUDIO_INFOFRAME_DB5_DM_INH	(1U<<7) /* mask - inhibit downmixing */
+#define CEA861_AUDIO_INFOFRAME_DB5_DM_INH_PERMITTED (0U<<7) /* stereo downmix permitted */
+#define CEA861_AUDIO_INFOFRAME_DB5_DM_INH_PROHIBITED (1U<<7) /* stereo downmis prohibited */
+#define CEA861_AUDIO_INFOFRAME_DB5_LSV		(0xfU<<3) /* mask - level-shift values */
 
 /*****************************************************************************
  *                                                                           *
--- upstream/sound/pci/ak4531_codec.c
+++ port/sound/pci/ak4531_codec.c
@@ -59,7 +59,7 @@
 
 static int snd_ak4531_info_single(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *uinfo)
 {
-	int mask = (kcontrol->private_value >> 24) & 0xff;
+	int mask = (kcontrol->private_value >> 24) & 0xffU;
 
 	uinfo->type = mask == 1 ? SNDRV_CTL_ELEM_TYPE_BOOLEAN : SNDRV_CTL_ELEM_TYPE_INTEGER;
 	uinfo->count = 1;
@@ -71,9 +71,9 @@
 static int snd_ak4531_get_single(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
 {
 	struct snd_ak4531 *ak4531 = snd_kcontrol_chip(kcontrol);
-	int reg = kcontrol->private_value & 0xff;
-	int shift = (kcontrol->private_value >> 16) & 0x07;
-	int mask = (kcontrol->private_value >> 24) & 0xff;
+	int reg = kcontrol->private_value & 0xffU;
+	int shift = (kcontrol->private_value >> 16) & 0x07U;
+	int mask = (kcontrol->private_value >> 24) & 0xffU;
 	int invert = (kcontrol->private_value >> 22) & 1;
 	int val;
 
@@ -90,9 +90,9 @@
 static int snd_ak4531_put_single(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
 {
 	struct snd_ak4531 *ak4531 = snd_kcontrol_chip(kcontrol);
-	int reg = kcontrol->private_value & 0xff;
-	int shift = (kcontrol->private_value >> 16) & 0x07;
-	int mask = (kcontrol->private_value >> 24) & 0xff;
+	int reg = kcontrol->private_value & 0xffU;
+	int shift = (kcontrol->private_value >> 16) & 0x07U;
+	int mask = (kcontrol->private_value >> 24) & 0xffU;
 	int invert = (kcontrol->private_value >> 22) & 1;
 	int change;
 	int val;
@@ -126,7 +126,7 @@
 
 static int snd_ak4531_info_double(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_info *uinfo)
 {
-	int mask = (kcontrol->private_value >> 24) & 0xff;
+	int mask = (kcontrol->private_value >> 24) & 0xffU;
 
 	uinfo->type = mask == 1 ? SNDRV_CTL_ELEM_TYPE_BOOLEAN : SNDRV_CTL_ELEM_TYPE_INTEGER;
 	uinfo->count = 2;
@@ -138,11 +138,11 @@
 static int snd_ak4531_get_double(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
 {
 	struct snd_ak4531 *ak4531 = snd_kcontrol_chip(kcontrol);
-	int left_reg = kcontrol->private_value & 0xff;
-	int right_reg = (kcontrol->private_value >> 8) & 0xff;
-	int left_shift = (kcontrol->private_value >> 16) & 0x07;
-	int right_shift = (kcontrol->private_value >> 19) & 0x07;
-	int mask = (kcontrol->private_value >> 24) & 0xff;
+	int left_reg = kcontrol->private_value & 0xffU;
+	int right_reg = (kcontrol->private_value >> 8) & 0xffU;
+	int left_shift = (kcontrol->private_value >> 16) & 0x07U;
+	int right_shift = (kcontrol->private_value >> 19) & 0x07U;
+	int mask = (kcontrol->private_value >> 24) & 0xffU;
 	int invert = (kcontrol->private_value >> 22) & 1;
 	int left, right;
 
@@ -162,11 +162,11 @@
 static int snd_ak4531_put_double(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
 {
 	struct snd_ak4531 *ak4531 = snd_kcontrol_chip(kcontrol);
-	int left_reg = kcontrol->private_value & 0xff;
-	int right_reg = (kcontrol->private_value >> 8) & 0xff;
-	int left_shift = (kcontrol->private_value >> 16) & 0x07;
-	int right_shift = (kcontrol->private_value >> 19) & 0x07;
-	int mask = (kcontrol->private_value >> 24) & 0xff;
+	int left_reg = kcontrol->private_value & 0xffU;
+	int right_reg = (kcontrol->private_value >> 8) & 0xffU;
+	int left_shift = (kcontrol->private_value >> 16) & 0x07U;
+	int right_shift = (kcontrol->private_value >> 19) & 0x07U;
+	int mask = (kcontrol->private_value >> 24) & 0xffU;
 	int invert = (kcontrol->private_value >> 22) & 1;
 	int change;
 	int left, right;
@@ -213,10 +213,10 @@
 static int snd_ak4531_get_input_sw(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
 {
 	struct snd_ak4531 *ak4531 = snd_kcontrol_chip(kcontrol);
-	int reg1 = kcontrol->private_value & 0xff;
-	int reg2 = (kcontrol->private_value >> 8) & 0xff;
-	int left_shift = (kcontrol->private_value >> 16) & 0x0f;
-	int right_shift = (kcontrol->private_value >> 24) & 0x0f;
+	int reg1 = kcontrol->private_value & 0xffU;
+	int reg2 = (kcontrol->private_value >> 8) & 0xffU;
+	int left_shift = (kcontrol->private_value >> 16) & 0x0fU;
+	int right_shift = (kcontrol->private_value >> 24) & 0x0fU;
 
 	mutex_lock(&ak4531->reg_mutex);
 	ucontrol->value.integer.value[0] = (ak4531->regs[reg1] >> left_shift) & 1;
@@ -230,16 +230,16 @@
 static int snd_ak4531_put_input_sw(struct snd_kcontrol *kcontrol, struct snd_ctl_elem_value *ucontrol)
 {
 	struct snd_ak4531 *ak4531 = snd_kcontrol_chip(kcontrol);
-	int reg1 = kcontrol->private_value & 0xff;
-	int reg2 = (kcontrol->private_value >> 8) & 0xff;
-	int left_shift = (kcontrol->private_value >> 16) & 0x0f;
-	int right_shift = (kcontrol->private_value >> 24) & 0x0f;
+	int reg1 = kcontrol->private_value & 0xffU;
+	int reg2 = (kcontrol->private_value >> 8) & 0xffU;
+	int left_shift = (kcontrol->private_value >> 16) & 0x0fU;
+	int right_shift = (kcontrol->private_value >> 24) & 0x0fU;
 	int change;
 	int val1, val2;
 
 	mutex_lock(&ak4531->reg_mutex);
-	val1 = ak4531->regs[reg1] & ~((1 << left_shift) | (1 << right_shift));
-	val2 = ak4531->regs[reg2] & ~((1 << left_shift) | (1 << right_shift));
+	val1 = ak4531->regs[reg1] & ~((1U << left_shift) | (1U << right_shift));
+	val2 = ak4531->regs[reg2] & ~((1U << left_shift) | (1U << right_shift));
 	val1 |= (ucontrol->value.integer.value[0] & 1) << left_shift;
 	val2 |= (ucontrol->value.integer.value[1] & 1) << left_shift;
 	val1 |= (ucontrol->value.integer.value[2] & 1) << right_shift;
--- upstream/sound/pci/ens1370.c
+++ port/sound/pci/ens1370.c
@@ -121,175 +121,175 @@
 #define ES_REG(ensoniq, x) ((ensoniq)->port + ES_REG_##x)
 
 #define ES_REG_CONTROL	0x00	/* R/W: Interrupt/Chip select control register */
-#define   ES_1370_ADC_STOP	(1<<31)		/* disable capture buffer transfers */
-#define   ES_1370_XCTL1 	(1<<30)		/* general purpose output bit */
-#define   ES_1373_BYPASS_P1	(1<<31)		/* bypass SRC for PB1 */
-#define   ES_1373_BYPASS_P2	(1<<30)		/* bypass SRC for PB2 */
-#define   ES_1373_BYPASS_R	(1<<29)		/* bypass SRC for REC */
-#define   ES_1373_TEST_BIT	(1<<28)		/* should be set to 0 for normal operation */
-#define   ES_1373_RECEN_B	(1<<27)		/* mix record with playback for I2S/SPDIF out */
-#define   ES_1373_SPDIF_THRU	(1<<26)		/* 0 = SPDIF thru mode, 1 = SPDIF == dig out */
-#define   ES_1371_JOY_ASEL(o)	(((o)&0x03)<<24)/* joystick port mapping */
-#define   ES_1371_JOY_ASELM	(0x03<<24)	/* mask for above */
-#define   ES_1371_JOY_ASELI(i)  (((i)>>24)&0x03)
-#define   ES_1371_GPIO_IN(i)	(((i)>>20)&0x0f)/* GPIO in [3:0] pins - R/O */
-#define   ES_1370_PCLKDIVO(o)	(((o)&0x1fff)<<16)/* clock divide ratio for DAC2 */
+#define   ES_1370_ADC_STOP	(1U<<31)		/* disable capture buffer transfers */
+#define   ES_1370_XCTL1 	(1U<<30)		/* general purpose output bit */
+#define   ES_1373_BYPASS_P1	(1U<<31)		/* bypass SRC for PB1 */
+#define   ES_1373_BYPASS_P2	(1U<<30)		/* bypass SRC for PB2 */
+#define   ES_1373_BYPASS_R	(1U<<29)		/* bypass SRC for REC */
+#define   ES_1373_TEST_BIT	(1U<<28)		/* should be set to 0 for normal operation */
+#define   ES_1373_RECEN_B	(1U<<27)		/* mix record with playback for I2S/SPDIF out */
+#define   ES_1373_SPDIF_THRU	(1U<<26)		/* 0 = SPDIF thru mode, 1 = SPDIF == dig out */
+#define   ES_1371_JOY_ASEL(o)	(((o)&0x03U)<<24)/* joystick port mapping */
+#define   ES_1371_JOY_ASELM	(0x03U<<24)	/* mask for above */
+#define   ES_1371_JOY_ASELI(i)  (((i)>>24)&0x03U)
+#define   ES_1371_GPIO_IN(i)	(((i)>>20)&0x0fU)/* GPIO in [3:0] pins - R/O */
+#define   ES_1370_PCLKDIVO(o)	(((o)&0x1fffU)<<16)/* clock divide ratio for DAC2 */
 #define   ES_1370_PCLKDIVM	((0x1fff)<<16)	/* mask for above */
-#define   ES_1370_PCLKDIVI(i)	(((i)>>16)&0x1fff)/* clock divide ratio for DAC2 */
-#define   ES_1371_GPIO_OUT(o)	(((o)&0x0f)<<16)/* GPIO out [3:0] pins - W/R */
-#define   ES_1371_GPIO_OUTM     (0x0f<<16)	/* mask for above */
-#define   ES_MSFMTSEL		(1<<15)		/* MPEG serial data format; 0 = SONY, 1 = I2S */
-#define   ES_1370_M_SBB		(1<<14)		/* clock source for DAC - 0 = clock generator; 1 = MPEG clocks */
-#define   ES_1371_SYNC_RES	(1<<14)		/* Warm AC97 reset */
-#define   ES_1370_WTSRSEL(o)	(((o)&0x03)<<12)/* fixed frequency clock for DAC1 */
-#define   ES_1370_WTSRSELM	(0x03<<12)	/* mask for above */
-#define   ES_1371_ADC_STOP	(1<<13)		/* disable CCB transfer capture information */
-#define   ES_1371_PWR_INTRM	(1<<12)		/* power level change interrupts enable */
-#define   ES_1370_DAC_SYNC	(1<<11)		/* DAC's are synchronous */
-#define   ES_1371_M_CB		(1<<11)		/* capture clock source; 0 = AC'97 ADC; 1 = I2S */
-#define   ES_CCB_INTRM		(1<<10)		/* CCB voice interrupts enable */
-#define   ES_1370_M_CB		(1<<9)		/* capture clock source; 0 = ADC; 1 = MPEG */
-#define   ES_1370_XCTL0		(1<<8)		/* generap purpose output bit */
-#define   ES_1371_PDLEV(o)	(((o)&0x03)<<8)	/* current power down level */
-#define   ES_1371_PDLEVM	(0x03<<8)	/* mask for above */
-#define   ES_BREQ		(1<<7)		/* memory bus request enable */
-#define   ES_DAC1_EN		(1<<6)		/* DAC1 playback channel enable */
-#define   ES_DAC2_EN		(1<<5)		/* DAC2 playback channel enable */
-#define   ES_ADC_EN		(1<<4)		/* ADC capture channel enable */
-#define   ES_UART_EN		(1<<3)		/* UART enable */
-#define   ES_JYSTK_EN		(1<<2)		/* Joystick module enable */
-#define   ES_1370_CDC_EN	(1<<1)		/* Codec interface enable */
-#define   ES_1371_XTALCKDIS	(1<<1)		/* Xtal clock disable */
-#define   ES_1370_SERR_DISABLE	(1<<0)		/* PCI serr signal disable */
-#define   ES_1371_PCICLKDIS     (1<<0)		/* PCI clock disable */
+#define   ES_1370_PCLKDIVI(i)	(((i)>>16)&0x1fffU)/* clock divide ratio for DAC2 */
+#define   ES_1371_GPIO_OUT(o)	(((o)&0x0fU)<<16)/* GPIO out [3:0] pins - W/R */
+#define   ES_1371_GPIO_OUTM     (0x0fU<<16)	/* mask for above */
+#define   ES_MSFMTSEL		(1U<<15)		/* MPEG serial data format; 0 = SONY, 1 = I2S */
+#define   ES_1370_M_SBB		(1U<<14)		/* clock source for DAC - 0 = clock generator; 1 = MPEG clocks */
+#define   ES_1371_SYNC_RES	(1U<<14)		/* Warm AC97 reset */
+#define   ES_1370_WTSRSEL(o)	(((o)&0x03U)<<12)/* fixed frequency clock for DAC1 */
+#define   ES_1370_WTSRSELM	(0x03U<<12)	/* mask for above */
+#define   ES_1371_ADC_STOP	(1U<<13)		/* disable CCB transfer capture information */
+#define   ES_1371_PWR_INTRM	(1U<<12)		/* power level change interrupts enable */
+#define   ES_1370_DAC_SYNC	(1U<<11)		/* DAC's are synchronous */
+#define   ES_1371_M_CB		(1U<<11)		/* capture clock source; 0 = AC'97 ADC; 1 = I2S */
+#define   ES_CCB_INTRM		(1U<<10)		/* CCB voice interrupts enable */
+#define   ES_1370_M_CB		(1U<<9)		/* capture clock source; 0 = ADC; 1 = MPEG */
+#define   ES_1370_XCTL0		(1U<<8)		/* generap purpose output bit */
+#define   ES_1371_PDLEV(o)	(((o)&0x03U)<<8)	/* current power down level */
+#define   ES_1371_PDLEVM	(0x03U<<8)	/* mask for above */
+#define   ES_BREQ		(1U<<7)		/* memory bus request enable */
+#define   ES_DAC1_EN		(1U<<6)		/* DAC1 playback channel enable */
+#define   ES_DAC2_EN		(1U<<5)		/* DAC2 playback channel enable */
+#define   ES_ADC_EN		(1U<<4)		/* ADC capture channel enable */
+#define   ES_UART_EN		(1U<<3)		/* UART enable */
+#define   ES_JYSTK_EN		(1U<<2)		/* Joystick module enable */
+#define   ES_1370_CDC_EN	(1U<<1)		/* Codec interface enable */
+#define   ES_1371_XTALCKDIS	(1U<<1)		/* Xtal clock disable */
+#define   ES_1370_SERR_DISABLE	(1U<<0)		/* PCI serr signal disable */
+#define   ES_1371_PCICLKDIS     (1U<<0)		/* PCI clock disable */
 #define ES_REG_STATUS	0x04	/* R/O: Interrupt/Chip select status register */
-#define   ES_INTR               (1<<31)		/* Interrupt is pending */
-#define   ES_1371_ST_AC97_RST	(1<<29)		/* CT5880 AC'97 Reset bit */
-#define   ES_1373_REAR_BIT27	(1<<27)		/* rear bits: 000 - front, 010 - mirror, 101 - separate */
-#define   ES_1373_REAR_BIT26	(1<<26)
-#define   ES_1373_REAR_BIT24	(1<<24)
-#define   ES_1373_GPIO_INT_EN(o)(((o)&0x0f)<<20)/* GPIO [3:0] pins - interrupt enable */
-#define   ES_1373_SPDIF_EN	(1<<18)		/* SPDIF enable */
-#define   ES_1373_SPDIF_TEST	(1<<17)		/* SPDIF test */
-#define   ES_1371_TEST          (1<<16)		/* test ASIC */
-#define   ES_1373_GPIO_INT(i)	(((i)&0x0f)>>12)/* GPIO [3:0] pins - interrupt pending */
-#define   ES_1370_CSTAT		(1<<10)		/* CODEC is busy or register write in progress */
-#define   ES_1370_CBUSY         (1<<9)		/* CODEC is busy */
-#define   ES_1370_CWRIP		(1<<8)		/* CODEC register write in progress */
-#define   ES_1371_SYNC_ERR	(1<<8)		/* CODEC synchronization error occurred */
-#define   ES_1371_VC(i)         (((i)>>6)&0x03)	/* voice code from CCB module */
-#define   ES_1370_VC(i)		(((i)>>5)&0x03)	/* voice code from CCB module */
-#define   ES_1371_MPWR          (1<<5)		/* power level interrupt pending */
-#define   ES_MCCB		(1<<4)		/* CCB interrupt pending */
-#define   ES_UART		(1<<3)		/* UART interrupt pending */
-#define   ES_DAC1		(1<<2)		/* DAC1 channel interrupt pending */
-#define   ES_DAC2		(1<<1)		/* DAC2 channel interrupt pending */
-#define   ES_ADC		(1<<0)		/* ADC channel interrupt pending */
+#define   ES_INTR               (1U<<31)		/* Interrupt is pending */
+#define   ES_1371_ST_AC97_RST	(1U<<29)		/* CT5880 AC'97 Reset bit */
+#define   ES_1373_REAR_BIT27	(1U<<27)		/* rear bits: 000 - front, 010 - mirror, 101 - separate */
+#define   ES_1373_REAR_BIT26	(1U<<26)
+#define   ES_1373_REAR_BIT24	(1U<<24)
+#define   ES_1373_GPIO_INT_EN(o)(((o)&0x0fU)<<20)/* GPIO [3:0] pins - interrupt enable */
+#define   ES_1373_SPDIF_EN	(1U<<18)		/* SPDIF enable */
+#define   ES_1373_SPDIF_TEST	(1U<<17)		/* SPDIF test */
+#define   ES_1371_TEST          (1U<<16)		/* test ASIC */
+#define   ES_1373_GPIO_INT(i)	(((i)&0x0fU)>>12)/* GPIO [3:0] pins - interrupt pending */
+#define   ES_1370_CSTAT		(1U<<10)		/* CODEC is busy or register write in progress */
+#define   ES_1370_CBUSY         (1U<<9)		/* CODEC is busy */
+#define   ES_1370_CWRIP		(1U<<8)		/* CODEC register write in progress */
+#define   ES_1371_SYNC_ERR	(1U<<8)		/* CODEC synchronization error occurred */
+#define   ES_1371_VC(i)         (((i)>>6)&0x03U)	/* voice code from CCB module */
+#define   ES_1370_VC(i)		(((i)>>5)&0x03U)	/* voice code from CCB module */
+#define   ES_1371_MPWR          (1U<<5)		/* power level interrupt pending */
+#define   ES_MCCB		(1U<<4)		/* CCB interrupt pending */
+#define   ES_UART		(1U<<3)		/* UART interrupt pending */
+#define   ES_DAC1		(1U<<2)		/* DAC1 channel interrupt pending */
+#define   ES_DAC2		(1U<<1)		/* DAC2 channel interrupt pending */
+#define   ES_ADC		(1U<<0)		/* ADC channel interrupt pending */
 #define ES_REG_UART_DATA 0x08	/* R/W: UART data register */
 #define ES_REG_UART_STATUS 0x09	/* R/O: UART status register */
-#define   ES_RXINT		(1<<7)		/* RX interrupt occurred */
-#define   ES_TXINT		(1<<2)		/* TX interrupt occurred */
-#define   ES_TXRDY		(1<<1)		/* transmitter ready */
-#define   ES_RXRDY		(1<<0)		/* receiver ready */
+#define   ES_RXINT		(1U<<7)		/* RX interrupt occurred */
+#define   ES_TXINT		(1U<<2)		/* TX interrupt occurred */
+#define   ES_TXRDY		(1U<<1)		/* transmitter ready */
+#define   ES_RXRDY		(1U<<0)		/* receiver ready */
 #define ES_REG_UART_CONTROL 0x09	/* W/O: UART control register */
-#define   ES_RXINTEN		(1<<7)		/* RX interrupt enable */
-#define   ES_TXINTENO(o)	(((o)&0x03)<<5)	/* TX interrupt enable */
-#define   ES_TXINTENM		(0x03<<5)	/* mask for above */
-#define   ES_TXINTENI(i)	(((i)>>5)&0x03)
-#define   ES_CNTRL(o)		(((o)&0x03)<<0)	/* control */
-#define   ES_CNTRLM		(0x03<<0)	/* mask for above */
+#define   ES_RXINTEN		(1U<<7)		/* RX interrupt enable */
+#define   ES_TXINTENO(o)	(((o)&0x03U)<<5)	/* TX interrupt enable */
+#define   ES_TXINTENM		(0x03U<<5)	/* mask for above */
+#define   ES_TXINTENI(i)	(((i)>>5)&0x03U)
+#define   ES_CNTRL(o)		(((o)&0x03U)<<0)	/* control */
+#define   ES_CNTRLM		(0x03U<<0)	/* mask for above */
 #define ES_REG_UART_RES	0x0a	/* R/W: UART reserver register */
-#define   ES_TEST_MODE		(1<<0)		/* test mode enabled */
+#define   ES_TEST_MODE		(1U<<0)		/* test mode enabled */
 #define ES_REG_MEM_PAGE	0x0c	/* R/W: Memory page register */
-#define   ES_MEM_PAGEO(o)	(((o)&0x0f)<<0)	/* memory page select - out */
-#define   ES_MEM_PAGEM		(0x0f<<0)	/* mask for above */
-#define   ES_MEM_PAGEI(i)	(((i)>>0)&0x0f) /* memory page select - in */
+#define   ES_MEM_PAGEO(o)	(((o)&0x0fU)<<0)	/* memory page select - out */
+#define   ES_MEM_PAGEM		(0x0fU<<0)	/* mask for above */
+#define   ES_MEM_PAGEI(i)	(((i)>>0)&0x0fU) /* memory page select - in */
 #define ES_REG_1370_CODEC 0x10	/* W/O: Codec write register address */
-#define   ES_1370_CODEC_WRITE(a,d) ((((a)&0xff)<<8)|(((d)&0xff)<<0))
+#define   ES_1370_CODEC_WRITE(a,d) ((((a)&0xffU)<<8)|(((d)&0xffU)<<0))
 #define ES_REG_1371_CODEC 0x14	/* W/R: Codec Read/Write register address */
-#define   ES_1371_CODEC_RDY	   (1<<31)	/* codec ready */
-#define   ES_1371_CODEC_WIP	   (1<<30)	/* codec register access in progress */
-#define   EV_1938_CODEC_MAGIC	   (1<<26)
-#define   ES_1371_CODEC_PIRD	   (1<<23)	/* codec read/write select register */
-#define   ES_1371_CODEC_WRITE(a,d) ((((a)&0x7f)<<16)|(((d)&0xffff)<<0))
-#define   ES_1371_CODEC_READS(a)   ((((a)&0x7f)<<16)|ES_1371_CODEC_PIRD)
-#define   ES_1371_CODEC_READ(i)    (((i)>>0)&0xffff)
+#define   ES_1371_CODEC_RDY	   (1U<<31)	/* codec ready */
+#define   ES_1371_CODEC_WIP	   (1U<<30)	/* codec register access in progress */
+#define   EV_1938_CODEC_MAGIC	   (1U<<26)
+#define   ES_1371_CODEC_PIRD	   (1U<<23)	/* codec read/write select register */
+#define   ES_1371_CODEC_WRITE(a,d) ((((a)&0x7fU)<<16)|(((d)&0xffffU)<<0))
+#define   ES_1371_CODEC_READS(a)   ((((a)&0x7fU)<<16)|ES_1371_CODEC_PIRD)
+#define   ES_1371_CODEC_READ(i)    (((i)>>0)&0xffffU)
 
 #define ES_REG_1371_SMPRATE 0x10	/* W/R: Codec rate converter interface register */
-#define   ES_1371_SRC_RAM_ADDRO(o) (((o)&0x7f)<<25)/* address of the sample rate converter */
-#define   ES_1371_SRC_RAM_ADDRM	   (0x7f<<25)	/* mask for above */
-#define   ES_1371_SRC_RAM_ADDRI(i) (((i)>>25)&0x7f)/* address of the sample rate converter */
-#define   ES_1371_SRC_RAM_WE	   (1<<24)	/* R/W: read/write control for sample rate converter */
-#define   ES_1371_SRC_RAM_BUSY     (1<<23)	/* R/O: sample rate memory is busy */
-#define   ES_1371_SRC_DISABLE      (1<<22)	/* sample rate converter disable */
-#define   ES_1371_DIS_P1	   (1<<21)	/* playback channel 1 accumulator update disable */
-#define   ES_1371_DIS_P2	   (1<<20)	/* playback channel 1 accumulator update disable */
-#define   ES_1371_DIS_R1	   (1<<19)	/* capture channel accumulator update disable */
-#define   ES_1371_SRC_RAM_DATAO(o) (((o)&0xffff)<<0)/* current value of the sample rate converter */
-#define   ES_1371_SRC_RAM_DATAM	   (0xffff<<0)	/* mask for above */
-#define   ES_1371_SRC_RAM_DATAI(i) (((i)>>0)&0xffff)/* current value of the sample rate converter */
+#define   ES_1371_SRC_RAM_ADDRO(o) (((o)&0x7fU)<<25)/* address of the sample rate converter */
+#define   ES_1371_SRC_RAM_ADDRM	   (0x7fU<<25)	/* mask for above */
+#define   ES_1371_SRC_RAM_ADDRI(i) (((i)>>25)&0x7fU)/* address of the sample rate converter */
+#define   ES_1371_SRC_RAM_WE	   (1U<<24)	/* R/W: read/write control for sample rate converter */
+#define   ES_1371_SRC_RAM_BUSY     (1U<<23)	/* R/O: sample rate memory is busy */
+#define   ES_1371_SRC_DISABLE      (1U<<22)	/* sample rate converter disable */
+#define   ES_1371_DIS_P1	   (1U<<21)	/* playback channel 1 accumulator update disable */
+#define   ES_1371_DIS_P2	   (1U<<20)	/* playback channel 1 accumulator update disable */
+#define   ES_1371_DIS_R1	   (1U<<19)	/* capture channel accumulator update disable */
+#define   ES_1371_SRC_RAM_DATAO(o) (((o)&0xffffU)<<0)/* current value of the sample rate converter */
+#define   ES_1371_SRC_RAM_DATAM	   (0xffffU<<0)	/* mask for above */
+#define   ES_1371_SRC_RAM_DATAI(i) (((i)>>0)&0xffffU)/* current value of the sample rate converter */
 
 #define ES_REG_1371_LEGACY 0x18	/* W/R: Legacy control/status register */
-#define   ES_1371_JFAST		(1<<31)		/* fast joystick timing */
-#define   ES_1371_HIB		(1<<30)		/* host interrupt blocking enable */
-#define   ES_1371_VSB		(1<<29)		/* SB; 0 = addr 0x220xH, 1 = 0x22FxH */
-#define   ES_1371_VMPUO(o)	(((o)&0x03)<<27)/* base register address; 0 = 0x320xH; 1 = 0x330xH; 2 = 0x340xH; 3 = 0x350xH */
-#define   ES_1371_VMPUM		(0x03<<27)	/* mask for above */
-#define   ES_1371_VMPUI(i)	(((i)>>27)&0x03)/* base register address */
-#define   ES_1371_VCDCO(o)	(((o)&0x03)<<25)/* CODEC; 0 = 0x530xH; 1 = undefined; 2 = 0xe80xH; 3 = 0xF40xH */
-#define   ES_1371_VCDCM		(0x03<<25)	/* mask for above */
-#define   ES_1371_VCDCI(i)	(((i)>>25)&0x03)/* CODEC address */
-#define   ES_1371_FIRQ		(1<<24)		/* force an interrupt */
-#define   ES_1371_SDMACAP	(1<<23)		/* enable event capture for slave DMA controller */
-#define   ES_1371_SPICAP	(1<<22)		/* enable event capture for slave IRQ controller */
-#define   ES_1371_MDMACAP	(1<<21)		/* enable event capture for master DMA controller */
-#define   ES_1371_MPICAP	(1<<20)		/* enable event capture for master IRQ controller */
-#define   ES_1371_ADCAP		(1<<19)		/* enable event capture for ADLIB register; 0x388xH */
-#define   ES_1371_SVCAP		(1<<18)		/* enable event capture for SB registers */
-#define   ES_1371_CDCCAP	(1<<17)		/* enable event capture for CODEC registers */
-#define   ES_1371_BACAP		(1<<16)		/* enable event capture for SoundScape base address */
-#define   ES_1371_EXI(i)	(((i)>>8)&0x07)	/* event number */
-#define   ES_1371_AI(i)		(((i)>>3)&0x1f)	/* event significant I/O address */
-#define   ES_1371_WR		(1<<2)	/* event capture; 0 = read; 1 = write */
-#define   ES_1371_LEGINT	(1<<0)	/* interrupt for legacy events; 0 = interrupt did occur */
+#define   ES_1371_JFAST		(1U<<31)		/* fast joystick timing */
+#define   ES_1371_HIB		(1U<<30)		/* host interrupt blocking enable */
+#define   ES_1371_VSB		(1U<<29)		/* SB; 0 = addr 0x220xH, 1 = 0x22FxH */
+#define   ES_1371_VMPUO(o)	(((o)&0x03U)<<27)/* base register address; 0 = 0x320xH; 1 = 0x330xH; 2 = 0x340xH; 3 = 0x350xH */
+#define   ES_1371_VMPUM		(0x03U<<27)	/* mask for above */
+#define   ES_1371_VMPUI(i)	(((i)>>27)&0x03U)/* base register address */
+#define   ES_1371_VCDCO(o)	(((o)&0x03U)<<25)/* CODEC; 0 = 0x530xH; 1 = undefined; 2 = 0xe80xH; 3 = 0xF40xH */
+#define   ES_1371_VCDCM		(0x03U<<25)	/* mask for above */
+#define   ES_1371_VCDCI(i)	(((i)>>25)&0x03U)/* CODEC address */
+#define   ES_1371_FIRQ		(1U<<24)		/* force an interrupt */
+#define   ES_1371_SDMACAP	(1U<<23)		/* enable event capture for slave DMA controller */
+#define   ES_1371_SPICAP	(1U<<22)		/* enable event capture for slave IRQ controller */
+#define   ES_1371_MDMACAP	(1U<<21)		/* enable event capture for master DMA controller */
+#define   ES_1371_MPICAP	(1U<<20)		/* enable event capture for master IRQ controller */
+#define   ES_1371_ADCAP		(1U<<19)		/* enable event capture for ADLIB register; 0x388xH */
+#define   ES_1371_SVCAP		(1U<<18)		/* enable event capture for SB registers */
+#define   ES_1371_CDCCAP	(1U<<17)		/* enable event capture for CODEC registers */
+#define   ES_1371_BACAP		(1U<<16)		/* enable event capture for SoundScape base address */
+#define   ES_1371_EXI(i)	(((i)>>8)&0x07U)	/* event number */
+#define   ES_1371_AI(i)		(((i)>>3)&0x1fU)	/* event significant I/O address */
+#define   ES_1371_WR		(1U<<2)	/* event capture; 0 = read; 1 = write */
+#define   ES_1371_LEGINT	(1U<<0)	/* interrupt for legacy events; 0 = interrupt did occur */
 
 #define ES_REG_CHANNEL_STATUS 0x1c /* R/W: first 32-bits from S/PDIF channel status block, es1373 */
 
 #define ES_REG_SERIAL	0x20	/* R/W: Serial interface control register */
-#define   ES_1371_DAC_TEST	(1<<22)		/* DAC test mode enable */
-#define   ES_P2_END_INCO(o)	(((o)&0x07)<<19)/* binary offset value to increment / loop end */
-#define   ES_P2_END_INCM	(0x07<<19)	/* mask for above */
-#define   ES_P2_END_INCI(i)	(((i)>>16)&0x07)/* binary offset value to increment / loop end */
-#define   ES_P2_ST_INCO(o)	(((o)&0x07)<<16)/* binary offset value to increment / start */
-#define   ES_P2_ST_INCM		(0x07<<16)	/* mask for above */
-#define   ES_P2_ST_INCI(i)	(((i)<<16)&0x07)/* binary offset value to increment / start */
-#define   ES_R1_LOOP_SEL	(1<<15)		/* ADC; 0 - loop mode; 1 = stop mode */
-#define   ES_P2_LOOP_SEL	(1<<14)		/* DAC2; 0 - loop mode; 1 = stop mode */
-#define   ES_P1_LOOP_SEL	(1<<13)		/* DAC1; 0 - loop mode; 1 = stop mode */
-#define   ES_P2_PAUSE		(1<<12)		/* DAC2; 0 - play mode; 1 = pause mode */
-#define   ES_P1_PAUSE		(1<<11)		/* DAC1; 0 - play mode; 1 = pause mode */
-#define   ES_R1_INT_EN		(1<<10)		/* ADC interrupt enable */
-#define   ES_P2_INT_EN		(1<<9)		/* DAC2 interrupt enable */
-#define   ES_P1_INT_EN		(1<<8)		/* DAC1 interrupt enable */
-#define   ES_P1_SCT_RLD		(1<<7)		/* force sample counter reload for DAC1 */
-#define   ES_P2_DAC_SEN		(1<<6)		/* when stop mode: 0 - DAC2 play back zeros; 1 = DAC2 play back last sample */
-#define   ES_R1_MODEO(o)	(((o)&0x03)<<4)	/* ADC mode; 0 = 8-bit mono; 1 = 8-bit stereo; 2 = 16-bit mono; 3 = 16-bit stereo */
-#define   ES_R1_MODEM		(0x03<<4)	/* mask for above */
-#define   ES_R1_MODEI(i)	(((i)>>4)&0x03)
-#define   ES_P2_MODEO(o)	(((o)&0x03)<<2)	/* DAC2 mode; -- '' -- */
-#define   ES_P2_MODEM		(0x03<<2)	/* mask for above */
-#define   ES_P2_MODEI(i)	(((i)>>2)&0x03)
-#define   ES_P1_MODEO(o)	(((o)&0x03)<<0)	/* DAC1 mode; -- '' -- */
-#define   ES_P1_MODEM		(0x03<<0)	/* mask for above */
-#define   ES_P1_MODEI(i)	(((i)>>0)&0x03)
+#define   ES_1371_DAC_TEST	(1U<<22)		/* DAC test mode enable */
+#define   ES_P2_END_INCO(o)	(((o)&0x07U)<<19)/* binary offset value to increment / loop end */
+#define   ES_P2_END_INCM	(0x07U<<19)	/* mask for above */
+#define   ES_P2_END_INCI(i)	(((i)>>16)&0x07U)/* binary offset value to increment / loop end */
+#define   ES_P2_ST_INCO(o)	(((o)&0x07U)<<16)/* binary offset value to increment / start */
+#define   ES_P2_ST_INCM		(0x07U<<16)	/* mask for above */
+#define   ES_P2_ST_INCI(i)	(((i)<<16)&0x07U)/* binary offset value to increment / start */
+#define   ES_R1_LOOP_SEL	(1U<<15)		/* ADC; 0 - loop mode; 1 = stop mode */
+#define   ES_P2_LOOP_SEL	(1U<<14)		/* DAC2; 0 - loop mode; 1 = stop mode */
+#define   ES_P1_LOOP_SEL	(1U<<13)		/* DAC1; 0 - loop mode; 1 = stop mode */
+#define   ES_P2_PAUSE		(1U<<12)		/* DAC2; 0 - play mode; 1 = pause mode */
+#define   ES_P1_PAUSE		(1U<<11)		/* DAC1; 0 - play mode; 1 = pause mode */
+#define   ES_R1_INT_EN		(1U<<10)		/* ADC interrupt enable */
+#define   ES_P2_INT_EN		(1U<<9)		/* DAC2 interrupt enable */
+#define   ES_P1_INT_EN		(1U<<8)		/* DAC1 interrupt enable */
+#define   ES_P1_SCT_RLD		(1U<<7)		/* force sample counter reload for DAC1 */
+#define   ES_P2_DAC_SEN		(1U<<6)		/* when stop mode: 0 - DAC2 play back zeros; 1 = DAC2 play back last sample */
+#define   ES_R1_MODEO(o)	(((o)&0x03U)<<4)	/* ADC mode; 0 = 8-bit mono; 1 = 8-bit stereo; 2 = 16-bit mono; 3 = 16-bit stereo */
+#define   ES_R1_MODEM		(0x03U<<4)	/* mask for above */
+#define   ES_R1_MODEI(i)	(((i)>>4)&0x03U)
+#define   ES_P2_MODEO(o)	(((o)&0x03U)<<2)	/* DAC2 mode; -- '' -- */
+#define   ES_P2_MODEM		(0x03U<<2)	/* mask for above */
+#define   ES_P2_MODEI(i)	(((i)>>2)&0x03U)
+#define   ES_P1_MODEO(o)	(((o)&0x03U)<<0)	/* DAC1 mode; -- '' -- */
+#define   ES_P1_MODEM		(0x03U<<0)	/* mask for above */
+#define   ES_P1_MODEI(i)	(((i)>>0)&0x03U)
 
 #define ES_REG_DAC1_COUNT 0x24	/* R/W: DAC1 sample count register */
 #define ES_REG_DAC2_COUNT 0x28	/* R/W: DAC2 sample count register */
 #define ES_REG_ADC_COUNT  0x2c	/* R/W: ADC sample count register */
-#define   ES_REG_CURR_COUNT(i)  (((i)>>16)&0xffff)
-#define   ES_REG_COUNTO(o)	(((o)&0xffff)<<0)
-#define   ES_REG_COUNTM		(0xffff<<0)
-#define   ES_REG_COUNTI(i)	(((i)>>0)&0xffff)
+#define   ES_REG_CURR_COUNT(i)  (((i)>>16)&0xffffU)
+#define   ES_REG_COUNTO(o)	(((o)&0xffffU)<<0)
+#define   ES_REG_COUNTM		(0xffffU<<0)
+#define   ES_REG_COUNTI(i)	(((i)>>0)&0xffffU)
 
 #define ES_REG_DAC1_FRAME 0x30	/* R/W: PAGE 0x0c; DAC1 frame address */
 #define ES_REG_DAC1_SIZE  0x34	/* R/W: PAGE 0x0c; DAC1 frame size */
@@ -297,20 +297,20 @@
 #define ES_REG_DAC2_SIZE  0x3c	/* R/W: PAGE 0x0c; DAC2 frame size */
 #define ES_REG_ADC_FRAME  0x30	/* R/W: PAGE 0x0d; ADC frame address */
 #define ES_REG_ADC_SIZE	  0x34	/* R/W: PAGE 0x0d; ADC frame size */
-#define   ES_REG_FCURR_COUNTO(o) (((o)&0xffff)<<16)
-#define   ES_REG_FCURR_COUNTM    (0xffff<<16)
-#define   ES_REG_FCURR_COUNTI(i) (((i)>>14)&0x3fffc)
-#define   ES_REG_FSIZEO(o)	 (((o)&0xffff)<<0)
-#define   ES_REG_FSIZEM		 (0xffff<<0)
-#define   ES_REG_FSIZEI(i)	 (((i)>>0)&0xffff)
+#define   ES_REG_FCURR_COUNTO(o) (((o)&0xffffU)<<16)
+#define   ES_REG_FCURR_COUNTM    (0xffffU<<16)
+#define   ES_REG_FCURR_COUNTI(i) (((i)>>14)&0x3fffcU)
+#define   ES_REG_FSIZEO(o)	 (((o)&0xffffU)<<0)
+#define   ES_REG_FSIZEM		 (0xffffU<<0)
+#define   ES_REG_FSIZEI(i)	 (((i)>>0)&0xffffU)
 #define ES_REG_PHANTOM_FRAME 0x38 /* R/W: PAGE 0x0d: phantom frame address */
 #define ES_REG_PHANTOM_COUNT 0x3c /* R/W: PAGE 0x0d: phantom frame count */
 
 #define ES_REG_UART_FIFO  0x30	/* R/W: PAGE 0x0e; UART FIFO register */
-#define   ES_REG_UF_VALID	 (1<<8)
-#define   ES_REG_UF_BYTEO(o)	 (((o)&0xff)<<0)
-#define   ES_REG_UF_BYTEM	 (0xff<<0)
-#define   ES_REG_UF_BYTEI(i)	 (((i)>>0)&0xff)
+#define   ES_REG_UF_VALID	 (1U<<8)
+#define   ES_REG_UF_BYTEO(o)	 (((o)&0xffU)<<0)
+#define   ES_REG_UF_BYTEM	 (0xffU<<0)
+#define   ES_REG_UF_BYTEI(i)	 (((i)>>0)&0xffU)
 
 
 /*
@@ -464,17 +464,17 @@
 };
 #else
 static const struct snd_ratden es1371_dac_clock = {
-	.num_min = 3000 * (1 << 15),
-	.num_max = 48000 * (1 << 15),
+	.num_min = 3000 * (1U << 15),
+	.num_max = 48000 * (1U << 15),
 	.num_step = 3000,
-	.den = 1 << 15,
+	.den = 1U << 15,
 };
 static const struct snd_pcm_hw_constraint_ratdens snd_es1371_hw_constraints_dac_clock = {
 	.nrats = 1,
 	.rats = &es1371_dac_clock,
 };
 static const struct snd_ratnum es1371_adc_clock = {
-	.num = 48000 << 15,
+	.num = 48000U << 15,
 	.den_min = 32768, 
 	.den_max = 393216,
 	.den_step = 1,
@@ -524,11 +524,11 @@
 	/* now, wait for busy and the correct time to read */
 	temp = snd_es1371_wait_src_ready(ensoniq);
 	
-	if ((temp & 0x00870000) != 0x00010000) {
+	if ((temp & 0x00870000U) != 0x00010000) {
 		/* wait for the right state */
 		for (i = 0; i < POLL_COUNT; i++) {
 			temp = inl(ES_REG(ensoniq, 1371_SMPRATE));
-			if ((temp & 0x00870000) == 0x00010000)
+			if ((temp & 0x00870000U) == 0x00010000)
 				break;
 		}
 	}
@@ -607,13 +607,13 @@
 			/* wait for not busy (state 0) first to avoid
 			   transition states */
 			for (t = 0; t < POLL_COUNT; t++) {
-				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000) ==
+				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000U) ==
 				    0x00000000)
 					break;
 			}
 			/* wait for a SAFE time to write addr/data and then do it, dammit */
 			for (t = 0; t < POLL_COUNT; t++) {
-				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000) ==
+				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000U) ==
 				    0x00010000)
 					break;
 			}
@@ -650,13 +650,13 @@
 			/* wait for not busy (state 0) first to avoid
 			   transition states */
 			for (t = 0; t < POLL_COUNT; t++) {
-				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000) ==
+				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000U) ==
 				    0x00000000)
 					break;
 			}
 			/* wait for a SAFE time to write addr/data and then do it, dammit */
 			for (t = 0; t < POLL_COUNT; t++) {
-				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000) ==
+				if ((inl(ES_REG(ensoniq, 1371_SMPRATE)) & 0x00870000U) ==
 				    0x00010000)
 					break;
 			}
@@ -715,7 +715,7 @@
 
 	mutex_lock(&ensoniq->src_mutex);
 	n = rate / 3000;
-	if ((1 << n) & ((1 << 15) | (1 << 13) | (1 << 11) | (1 << 9)))
+	if ((1U << n) & ((1U << 15) | (1U << 13) | (1U << 11) | (1U << 9)))
 		n--;
 	truncm = (21 * n - 1) | 1;
 	freq = ((48000UL << 15) / rate) * n;
@@ -732,9 +732,9 @@
 	}
 	snd_es1371_src_write(ensoniq, ES_SMPREG_ADC + ES_SMPREG_INT_REGS,
 			     (snd_es1371_src_read(ensoniq, ES_SMPREG_ADC +
-						  ES_SMPREG_INT_REGS) & 0x00ff) |
-			     ((freq >> 5) & 0xfc00));
-	snd_es1371_src_write(ensoniq, ES_SMPREG_ADC + ES_SMPREG_VFREQ_FRAC, freq & 0x7fff);
+						  ES_SMPREG_INT_REGS) & 0x00ffU) |
+			     ((freq >> 5) & 0xfc00U));
+	snd_es1371_src_write(ensoniq, ES_SMPREG_ADC + ES_SMPREG_VFREQ_FRAC, freq & 0x7fffU);
 	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_ADC, n << 8);
 	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_ADC + 1, n << 8);
 	mutex_unlock(&ensoniq->src_mutex);
@@ -752,9 +752,9 @@
 	outl(r, ES_REG(ensoniq, 1371_SMPRATE));
 	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_INT_REGS,
 			     (snd_es1371_src_read(ensoniq, ES_SMPREG_DAC1 +
-						  ES_SMPREG_INT_REGS) & 0x00ff) |
-			     ((freq >> 5) & 0xfc00));
-	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_VFREQ_FRAC, freq & 0x7fff);
+						  ES_SMPREG_INT_REGS) & 0x00ffU) |
+			     ((freq >> 5) & 0xfc00U));
+	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_VFREQ_FRAC, freq & 0x7fffU);
 	r = (snd_es1371_wait_src_ready(ensoniq) & (ES_1371_SRC_DISABLE |
 						   ES_1371_DIS_P2 | ES_1371_DIS_R1));
 	outl(r, ES_REG(ensoniq, 1371_SMPRATE));
@@ -773,10 +773,10 @@
 	outl(r, ES_REG(ensoniq, 1371_SMPRATE));
 	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC2 + ES_SMPREG_INT_REGS,
 			     (snd_es1371_src_read(ensoniq, ES_SMPREG_DAC2 +
-						  ES_SMPREG_INT_REGS) & 0x00ff) |
-			     ((freq >> 5) & 0xfc00));
+						  ES_SMPREG_INT_REGS) & 0x00ffU) |
+			     ((freq >> 5) & 0xfc00U));
 	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC2 + ES_SMPREG_VFREQ_FRAC,
-			     freq & 0x7fff);
+			     freq & 0x7fffU);
 	r = (snd_es1371_wait_src_ready(ensoniq) & (ES_1371_SRC_DISABLE |
 						   ES_1371_DIS_P1 | ES_1371_DIS_R1));
 	outl(r, ES_REG(ensoniq, 1371_SMPRATE));
@@ -1313,10 +1313,10 @@
 {
 	struct ensoniq *ensoniq = snd_kcontrol_chip(kcontrol);
 	spin_lock_irq(&ensoniq->reg_lock);
-	ucontrol->value.iec958.status[0] = (ensoniq->spdif_default >> 0) & 0xff;
-	ucontrol->value.iec958.status[1] = (ensoniq->spdif_default >> 8) & 0xff;
-	ucontrol->value.iec958.status[2] = (ensoniq->spdif_default >> 16) & 0xff;
-	ucontrol->value.iec958.status[3] = (ensoniq->spdif_default >> 24) & 0xff;
+	ucontrol->value.iec958.status[0] = (ensoniq->spdif_default >> 0) & 0xffU;
+	ucontrol->value.iec958.status[1] = (ensoniq->spdif_default >> 8) & 0xffU;
+	ucontrol->value.iec958.status[2] = (ensoniq->spdif_default >> 16) & 0xffU;
+	ucontrol->value.iec958.status[3] = (ensoniq->spdif_default >> 24) & 0xffU;
 	spin_unlock_irq(&ensoniq->reg_lock);
 	return 0;
 }
@@ -1357,10 +1357,10 @@
 {
 	struct ensoniq *ensoniq = snd_kcontrol_chip(kcontrol);
 	spin_lock_irq(&ensoniq->reg_lock);
-	ucontrol->value.iec958.status[0] = (ensoniq->spdif_stream >> 0) & 0xff;
-	ucontrol->value.iec958.status[1] = (ensoniq->spdif_stream >> 8) & 0xff;
-	ucontrol->value.iec958.status[2] = (ensoniq->spdif_stream >> 16) & 0xff;
-	ucontrol->value.iec958.status[3] = (ensoniq->spdif_stream >> 24) & 0xff;
+	ucontrol->value.iec958.status[0] = (ensoniq->spdif_stream >> 0) & 0xffU;
+	ucontrol->value.iec958.status[1] = (ensoniq->spdif_stream >> 8) & 0xffU;
+	ucontrol->value.iec958.status[2] = (ensoniq->spdif_stream >> 16) & 0xffU;
+	ucontrol->value.iec958.status[3] = (ensoniq->spdif_stream >> 24) & 0xffU;
 	spin_unlock_irq(&ensoniq->reg_lock);
 	return 0;
 }
@@ -1939,16 +1939,16 @@
 	outl(ES_1371_SRC_DISABLE, ES_REG(ensoniq, 1371_SMPRATE));
 	for (idx = 0; idx < 0x80; idx++)
 		snd_es1371_src_write(ensoniq, idx, 0);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_TRUNC_N, 16 << 4);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_INT_REGS, 16 << 10);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC2 + ES_SMPREG_TRUNC_N, 16 << 4);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC2 + ES_SMPREG_INT_REGS, 16 << 10);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_ADC, 1 << 12);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_ADC + 1, 1 << 12);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC1, 1 << 12);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC1 + 1, 1 << 12);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC2, 1 << 12);
-	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC2 + 1, 1 << 12);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_TRUNC_N, 16U << 4);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC1 + ES_SMPREG_INT_REGS, 16U << 10);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC2 + ES_SMPREG_TRUNC_N, 16U << 4);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_DAC2 + ES_SMPREG_INT_REGS, 16U << 10);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_ADC, 1U << 12);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_ADC + 1, 1U << 12);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC1, 1U << 12);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC1 + 1, 1U << 12);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC2, 1U << 12);
+	snd_es1371_src_write(ensoniq, ES_SMPREG_VOL_DAC2 + 1, 1U << 12);
 	snd_es1371_adc_rate(ensoniq, 22050);
 	snd_es1371_dac1_rate(ensoniq, 22050);
 	snd_es1371_dac2_rate(ensoniq, 22050);
--- upstream/sound/pci/trident/trident.h
+++ port/sound/pci/trident/trident.h
@@ -21,12 +21,12 @@
 #define SNDRV_TRIDENT_VOICE_TYPE_SYNTH		1
 #define SNDRV_TRIDENT_VOICE_TYPE_MIDI		2
 
-#define SNDRV_TRIDENT_VFLG_RUNNING		(1<<0)
+#define SNDRV_TRIDENT_VFLG_RUNNING		(1U<<0)
 
 /* TLB code constants */
 #define SNDRV_TRIDENT_PAGE_SIZE			4096
 #define SNDRV_TRIDENT_PAGE_SHIFT			12
-#define SNDRV_TRIDENT_PAGE_MASK			((1<<SNDRV_TRIDENT_PAGE_SHIFT)-1)
+#define SNDRV_TRIDENT_PAGE_MASK			((1U<<SNDRV_TRIDENT_PAGE_SHIFT)-1)
 #define SNDRV_TRIDENT_MAX_PAGES			4096
 
 /*
--- upstream/sound/pci/trident/trident_main.c
+++ port/sound/pci/trident/trident_main.c
@@ -60,34 +60,34 @@
 	dev_dbg(trident->card->dev, "LBA: 0x%x\n", val);
 	val = inl(TRID_REG(trident, CH_GVSEL_PAN_VOL_CTRL_EC));
 	dev_dbg(trident->card->dev, "GVSel: %i\n", val >> 31);
-	dev_dbg(trident->card->dev, "Pan: 0x%x\n", (val >> 24) & 0x7f);
-	dev_dbg(trident->card->dev, "Vol: 0x%x\n", (val >> 16) & 0xff);
-	dev_dbg(trident->card->dev, "CTRL: 0x%x\n", (val >> 12) & 0x0f);
-	dev_dbg(trident->card->dev, "EC: 0x%x\n", val & 0x0fff);
+	dev_dbg(trident->card->dev, "Pan: 0x%x\n", (val >> 24) & 0x7fU);
+	dev_dbg(trident->card->dev, "Vol: 0x%x\n", (val >> 16) & 0xffU);
+	dev_dbg(trident->card->dev, "CTRL: 0x%x\n", (val >> 12) & 0x0fU);
+	dev_dbg(trident->card->dev, "EC: 0x%x\n", val & 0x0fffU);
 	if (trident->device != TRIDENT_DEVICE_ID_NX) {
 		val = inl(TRID_REG(trident, CH_DX_CSO_ALPHA_FMS));
 		dev_dbg(trident->card->dev, "CSO: 0x%x\n", val >> 16);
-		dev_dbg(trident->card->dev, "Alpha: 0x%x\n", (val >> 4) & 0x0fff);
-		dev_dbg(trident->card->dev, "FMS: 0x%x\n", val & 0x0f);
+		dev_dbg(trident->card->dev, "Alpha: 0x%x\n", (val >> 4) & 0x0fffU);
+		dev_dbg(trident->card->dev, "FMS: 0x%x\n", val & 0x0fU);
 		val = inl(TRID_REG(trident, CH_DX_ESO_DELTA));
 		dev_dbg(trident->card->dev, "ESO: 0x%x\n", val >> 16);
-		dev_dbg(trident->card->dev, "Delta: 0x%x\n", val & 0xffff);
+		dev_dbg(trident->card->dev, "Delta: 0x%x\n", val & 0xffffU);
 		val = inl(TRID_REG(trident, CH_DX_FMC_RVOL_CVOL));
 	} else {		// TRIDENT_DEVICE_ID_NX
 		val = inl(TRID_REG(trident, CH_NX_DELTA_CSO));
-		tmp = (val >> 24) & 0xff;
-		dev_dbg(trident->card->dev, "CSO: 0x%x\n", val & 0x00ffffff);
+		tmp = (val >> 24) & 0xffU;
+		dev_dbg(trident->card->dev, "CSO: 0x%x\n", val & 0x00ffffffU);
 		val = inl(TRID_REG(trident, CH_NX_DELTA_ESO));
-		tmp |= (val >> 16) & 0xff00;
+		tmp |= (val >> 16) & 0xff00U;
 		dev_dbg(trident->card->dev, "Delta: 0x%x\n", tmp);
-		dev_dbg(trident->card->dev, "ESO: 0x%x\n", val & 0x00ffffff);
+		dev_dbg(trident->card->dev, "ESO: 0x%x\n", val & 0x00ffffffU);
 		val = inl(TRID_REG(trident, CH_NX_ALPHA_FMS_FMC_RVOL_CVOL));
 		dev_dbg(trident->card->dev, "Alpha: 0x%x\n", val >> 20);
-		dev_dbg(trident->card->dev, "FMS: 0x%x\n", (val >> 16) & 0x0f);
+		dev_dbg(trident->card->dev, "FMS: 0x%x\n", (val >> 16) & 0x0fU);
 	}
 	dev_dbg(trident->card->dev, "FMC: 0x%x\n", (val >> 14) & 3);
-	dev_dbg(trident->card->dev, "RVol: 0x%x\n", (val >> 7) & 0x7f);
-	dev_dbg(trident->card->dev, "CVol: 0x%x\n", val & 0x7f);
+	dev_dbg(trident->card->dev, "RVol: 0x%x\n", (val >> 7) & 0x7fU);
+	dev_dbg(trident->card->dev, "CVol: 0x%x\n", val & 0x7fU);
 }
 #endif
 
@@ -112,7 +112,7 @@
 
 	spin_lock_irqsave(&trident->reg_lock, flags);
 	if (trident->device == TRIDENT_DEVICE_ID_DX) {
-		data = (DX_AC97_BUSY_READ | (reg & 0x000000ff));
+		data = (DX_AC97_BUSY_READ | (reg & 0x000000ffU));
 		outl(data, TRID_REG(trident, DX_ACR1_AC97_R));
 		do {
 			data = inl(TRID_REG(trident, DX_ACR1_AC97_R));
@@ -120,16 +120,16 @@
 				break;
 		} while (--count);
 	} else if (trident->device == TRIDENT_DEVICE_ID_NX) {
-		data = (NX_AC97_BUSY_READ | (reg & 0x000000ff));
+		data = (NX_AC97_BUSY_READ | (reg & 0x000000ffU));
 		treg = ac97->num == 0 ? NX_ACR2_AC97_R_PRIMARY : NX_ACR3_AC97_R_SECONDARY;
 		outl(data, TRID_REG(trident, treg));
 		do {
 			data = inl(TRID_REG(trident, treg));
-			if ((data & 0x00000C00) == 0)
+			if ((data & 0x00000C00U) == 0)
 				break;
 		} while (--count);
 	} else if (trident->device == TRIDENT_DEVICE_ID_SI7018) {
-		data = SI_AC97_BUSY_READ | SI_AC97_AUDIO_BUSY | (reg & 0x000000ff);
+		data = SI_AC97_BUSY_READ | SI_AC97_AUDIO_BUSY | (reg & 0x000000ffU);
 		if (ac97->num == 1)
 			data |= SI_AC97_SECONDARY;
 		outl(data, TRID_REG(trident, SI_AC97_READ));
@@ -185,7 +185,7 @@
 				break;
 		} while (--count);
 
-		data |= (DX_AC97_BUSY_WRITE | (reg & 0x000000ff));
+		data |= (DX_AC97_BUSY_WRITE | (reg & 0x000000ffU));
 	} else if (trident->device == TRIDENT_DEVICE_ID_NX) {
 		address = NX_ACR1_AC97_W;
 
@@ -195,7 +195,7 @@
 				break;
 		} while (--count);
 
-		data |= (NX_AC97_BUSY_WRITE | (ac97->num << 8) | (reg & 0x000000ff));
+		data |= (NX_AC97_BUSY_WRITE | (ac97->num << 8) | (reg & 0x000000ffU));
 	} else if (trident->device == TRIDENT_DEVICE_ID_SI7018) {
 		address = SI_AC97_WRITE;
 
@@ -205,7 +205,7 @@
 				break;
 		} while (--count);
 
-		data |= SI_AC97_BUSY_WRITE | SI_AC97_AUDIO_BUSY | (reg & 0x000000ff);
+		data |= SI_AC97_BUSY_WRITE | SI_AC97_AUDIO_BUSY | (reg & 0x000000ffU);
 		if (ac97->num == 1)
 			data |= SI_AC97_SECONDARY;
 	} else {
@@ -286,8 +286,8 @@
 
 void snd_trident_start_voice(struct snd_trident * trident, unsigned int voice)
 {
-	unsigned int mask = 1 << (voice & 0x1f);
-	unsigned int reg = (voice & 0x20) ? T4D_START_B : T4D_START_A;
+	unsigned int mask = 1U << (voice & 0x1fU);
+	unsigned int reg = (voice & 0x20U) ? T4D_START_B : T4D_START_A;
 
 	outl(mask, TRID_REG(trident, reg));
 }
@@ -310,8 +310,8 @@
 
 void snd_trident_stop_voice(struct snd_trident * trident, unsigned int voice)
 {
-	unsigned int mask = 1 << (voice & 0x1f);
-	unsigned int reg = (voice & 0x20) ? T4D_STOP_B : T4D_STOP_A;
+	unsigned int mask = 1U << (voice & 0x1fU);
+	unsigned int reg = (voice & 0x20U) ? T4D_STOP_B : T4D_STOP_A;
 
 	outl(mask, TRID_REG(trident, reg));
 }
@@ -336,8 +336,8 @@
 	if (trident->ChanPCMcnt >= trident->ChanPCM)
 		return -1;
 	for (idx = 31; idx >= 0; idx--) {
-		if (!(trident->ChanMap[T4D_BANK_B] & (1 << idx))) {
-			trident->ChanMap[T4D_BANK_B] |= 1 << idx;
+		if (!(trident->ChanMap[T4D_BANK_B] & (1U << idx))) {
+			trident->ChanMap[T4D_BANK_B] |= 1U << idx;
 			trident->ChanPCMcnt++;
 			return idx + 32;
 		}
@@ -362,8 +362,8 @@
 	if (channel < 32 || channel > 63)
 		return;
 	channel &= 0x1f;
-	if (trident->ChanMap[T4D_BANK_B] & (1 << channel)) {
-		trident->ChanMap[T4D_BANK_B] &= ~(1 << channel);
+	if (trident->ChanMap[T4D_BANK_B] & (1U << channel)) {
+		trident->ChanMap[T4D_BANK_B] &= ~(1U << channel);
 		trident->ChanPCMcnt--;
 	}
 }
@@ -384,8 +384,8 @@
 	int idx;
 
 	for (idx = 31; idx >= 0; idx--) {
-		if (!(trident->ChanMap[T4D_BANK_A] & (1 << idx))) {
-			trident->ChanMap[T4D_BANK_A] |= 1 << idx;
+		if (!(trident->ChanMap[T4D_BANK_A] & (1U << idx))) {
+			trident->ChanMap[T4D_BANK_A] |= 1U << idx;
 			trident->synth.ChanSynthCount++;
 			return idx;
 		}
@@ -410,8 +410,8 @@
 	if (channel < 0 || channel > 31)
 		return;
 	channel &= 0x1f;
-	if (trident->ChanMap[T4D_BANK_A] & (1 << channel)) {
-		trident->ChanMap[T4D_BANK_A] &= ~(1 << channel);
+	if (trident->ChanMap[T4D_BANK_A] & (1U << channel)) {
+		trident->ChanMap[T4D_BANK_A] &= ~(1U << channel);
 		trident->synth.ChanSynthCount--;
 	}
 }
@@ -435,40 +435,40 @@
 	unsigned int regs[5];
 
 	regs[1] = voice->LBA;
-	regs[4] = (voice->GVSel << 31) |
-		  ((voice->Pan & 0x0000007f) << 24) |
-		  ((voice->CTRL & 0x0000000f) << 12);
+	regs[4] = ((unsigned int)voice->GVSel << 31) |
+		  ((voice->Pan & 0x0000007fU) << 24) |
+		  ((voice->CTRL & 0x0000000fU) << 12);
 	FmcRvolCvol = ((voice->FMC & 3) << 14) |
-	              ((voice->RVol & 0x7f) << 7) |
-	              (voice->CVol & 0x7f);
+	              ((voice->RVol & 0x7fU) << 7) |
+	              (voice->CVol & 0x7fU);
 
 	switch (trident->device) {
 	case TRIDENT_DEVICE_ID_SI7018:
 		regs[4] |= voice->number > 31 ?
-				(voice->Vol & 0x000003ff) :
-				((voice->Vol & 0x00003fc) << (16-2)) |
-				(voice->EC & 0x00000fff);
-		regs[0] = (voice->CSO << 16) | ((voice->Alpha & 0x00000fff) << 4) |
-			(voice->FMS & 0x0000000f);
-		regs[2] = (voice->ESO << 16) | (voice->Delta & 0x0ffff);
-		regs[3] = (voice->Attribute << 16) | FmcRvolCvol;
+				(voice->Vol & 0x000003ffU) :
+				((voice->Vol & 0x00003fcU) << (16-2)) |
+				(voice->EC & 0x00000fffU);
+		regs[0] = ((unsigned int)voice->CSO << 16) | ((voice->Alpha & 0x00000fffU) << 4) |
+			(voice->FMS & 0x0000000fU);
+		regs[2] = ((unsigned int)voice->ESO << 16) | (voice->Delta & 0x0ffffU);
+		regs[3] = ((unsigned int)voice->Attribute << 16) | FmcRvolCvol;
 		break;
 	case TRIDENT_DEVICE_ID_DX:
-		regs[4] |= ((voice->Vol & 0x000003fc) << (16-2)) |
-			   (voice->EC & 0x00000fff);
-		regs[0] = (voice->CSO << 16) | ((voice->Alpha & 0x00000fff) << 4) |
-			(voice->FMS & 0x0000000f);
-		regs[2] = (voice->ESO << 16) | (voice->Delta & 0x0ffff);
+		regs[4] |= ((voice->Vol & 0x000003fcU) << (16-2)) |
+			   (voice->EC & 0x00000fffU);
+		regs[0] = ((unsigned int)voice->CSO << 16) | ((voice->Alpha & 0x00000fffU) << 4) |
+			(voice->FMS & 0x0000000fU);
+		regs[2] = ((unsigned int)voice->ESO << 16) | (voice->Delta & 0x0ffffU);
 		regs[3] = FmcRvolCvol;
 		break;
 	case TRIDENT_DEVICE_ID_NX:
-		regs[4] |= ((voice->Vol & 0x000003fc) << (16-2)) |
-			   (voice->EC & 0x00000fff);
-		regs[0] = (voice->Delta << 24) | (voice->CSO & 0x00ffffff);
-		regs[2] = ((voice->Delta << 16) & 0xff000000) |
-			(voice->ESO & 0x00ffffff);
+		regs[4] |= ((voice->Vol & 0x000003fcU) << (16-2)) |
+			   (voice->EC & 0x00000fffU);
+		regs[0] = ((unsigned int)voice->Delta << 24) | (voice->CSO & 0x00ffffffU);
+		regs[2] = (((unsigned int)voice->Delta << 16) & 0xff000000U) |
+			(voice->ESO & 0x00ffffffU);
 		regs[3] = (voice->Alpha << 20) |
-			((voice->FMS & 0x0000000f) << 16) | FmcRvolCvol;
+			((voice->FMS & 0x0000000fU) << 16) | FmcRvolCvol;
 		break;
 	default:
 		snd_BUG();
@@ -520,8 +520,8 @@
 	if (trident->device != TRIDENT_DEVICE_ID_NX) {
 		outw(voice->CSO, TRID_REG(trident, CH_DX_CSO_ALPHA_FMS) + 2);
 	} else {
-		outl((voice->Delta << 24) |
-		     (voice->CSO & 0x00ffffff), TRID_REG(trident, CH_NX_DELTA_CSO));
+		outl(((unsigned int)voice->Delta << 24) |
+		     (voice->CSO & 0x00ffffffU), TRID_REG(trident, CH_NX_DELTA_CSO));
 	}
 }
 
@@ -546,7 +546,7 @@
 	if (trident->device != TRIDENT_DEVICE_ID_NX) {
 		outw(voice->ESO, TRID_REG(trident, CH_DX_ESO_DELTA) + 2);
 	} else {
-		outl(((voice->Delta << 16) & 0xff000000) | (voice->ESO & 0x00ffffff),
+		outl((((unsigned int)voice->Delta << 16) & 0xff000000U) | (voice->ESO & 0x00ffffffU),
 		     TRID_REG(trident, CH_NX_DELTA_ESO));
 	}
 }
@@ -600,7 +600,7 @@
 {
 	voice->Pan = Pan;
 	outb(voice->number, TRID_REG(trident, T4D_LFO_GC_CIR));
-	outb(((voice->GVSel & 0x01) << 7) | (voice->Pan & 0x7f),
+	outb(((voice->GVSel & 0x01U) << 7) | (voice->Pan & 0x7fU),
 	     TRID_REG(trident, CH_GVSEL_PAN_VOL_CTRL_EC + 3));
 }
 
@@ -622,8 +622,8 @@
 {
 	voice->RVol = RVol;
 	outb(voice->number, TRID_REG(trident, T4D_LFO_GC_CIR));
-	outw(((voice->FMC & 0x0003) << 14) | ((voice->RVol & 0x007f) << 7) |
-	     (voice->CVol & 0x007f),
+	outw(((voice->FMC & 0x0003U) << 14) | ((voice->RVol & 0x007fU) << 7) |
+	     (voice->CVol & 0x007fU),
 	     TRID_REG(trident, trident->device == TRIDENT_DEVICE_ID_NX ?
 		      CH_NX_ALPHA_FMS_FMC_RVOL_CVOL : CH_DX_FMC_RVOL_CVOL));
 }
@@ -646,8 +646,8 @@
 {
 	voice->CVol = CVol;
 	outb(voice->number, TRID_REG(trident, T4D_LFO_GC_CIR));
-	outw(((voice->FMC & 0x0003) << 14) | ((voice->RVol & 0x007f) << 7) |
-	     (voice->CVol & 0x007f),
+	outw(((voice->FMC & 0x0003U) << 14) | ((voice->RVol & 0x007fU) << 7) |
+	     (voice->CVol & 0x007fU),
 	     TRID_REG(trident, trident->device == TRIDENT_DEVICE_ID_NX ?
 		      CH_NX_ALPHA_FMS_FMC_RVOL_CVOL : CH_DX_FMC_RVOL_CVOL));
 }
@@ -678,7 +678,7 @@
 	else if (rate == 48000)
 		delta = 0x1000;
 	else
-		delta = DIV_ROUND_CLOSEST(rate << 12, 48000) & 0x0000ffff;
+		delta = DIV_ROUND_CLOSEST(rate << 12, 48000) & 0x0000ffffU;
 	return delta;
 }
 
@@ -708,7 +708,7 @@
 	else if (rate == 48000)
 		delta = 0x1000;
 	else
-		delta = ((48000 << 12) / rate) & 0x0000ffff;
+		delta = ((48000U << 12) / rate) & 0x0000ffffU;
 	return delta;
 }
 
@@ -937,8 +937,8 @@
 	voice->Pan = mix->pan;
 	voice->Attribute = 0;
 #if 0
-	voice->Attribute = (1<<(30-16))|(2<<(26-16))|
-			   (0<<(24-16))|(0x1f<<(19-16));
+	voice->Attribute = (1U<<(30-16))|(2U<<(26-16))|
+			   (0U<<(24-16))|(0x1fU<<(19-16));
 #else
 	voice->Attribute = 0;
 #endif
@@ -961,8 +961,8 @@
 		evoice->RVol = evoice->CVol = 0x7f;	/* mute */
 		evoice->Pan = 0x7f;			/* mute */
 #if 0
-		evoice->Attribute = (1<<(30-16))|(2<<(26-16))|
-				    (0<<(24-16))|(0x1f<<(19-16));
+		evoice->Attribute = (1U<<(30-16))|(2U<<(26-16))|
+				    (0U<<(24-16))|(0x1fU<<(19-16));
 #else
 		evoice->Attribute = 0;
 #endif
@@ -1029,8 +1029,8 @@
 
 	// set ESO
 	ESO_bytes = snd_pcm_lib_buffer_bytes(substream) - 1;
-	outb((ESO_bytes & 0x00ff0000) >> 16, TRID_REG(trident, LEGACY_DMAR6));
-	outw((ESO_bytes & 0x0000ffff), TRID_REG(trident, LEGACY_DMAR4));
+	outb((ESO_bytes & 0x00ff0000U) >> 16, TRID_REG(trident, LEGACY_DMAR6));
+	outw((ESO_bytes & 0x0000ffffU), TRID_REG(trident, LEGACY_DMAR4));
 	ESO_bytes++;
 
 	// Set channel sample rate, 4.12 format
@@ -1167,10 +1167,10 @@
 	voice->Alpha = 0;
 	voice->FMS = 0;
 
-	voice->Attribute = (2 << (30-16)) |
-			   (2 << (26-16)) |
-			   (2 << (24-16)) |
-			   (1 << (23-16));
+	voice->Attribute = (2U << (30-16)) |
+			   (2U << (26-16)) |
+			   (2U << (24-16)) |
+			   (1U << (23-16));
 
 	snd_trident_write_voice_regs(trident, voice);
 
@@ -1247,7 +1247,7 @@
 	voice->Attribute = 0;
 
 	/* set up capture channel */
-	outb(((voice->number & 0x3f) | 0x80), TRID_REG(trident, T4D_RCI + voice->foldback_chan));
+	outb(((voice->number & 0x3fU) | 0x80), TRID_REG(trident, T4D_RCI + voice->foldback_chan));
 
 	snd_trident_write_voice_regs(trident, voice);
 
@@ -1406,10 +1406,10 @@
 		/* prepare surrogate IRQ channel */
 		snd_trident_write_voice_regs(trident, voice);
 
-		outw((RESO & 0xffff), TRID_REG(trident, NX_SPESO));
+		outw((RESO & 0xffffU), TRID_REG(trident, NX_SPESO));
 		outb((RESO >> 16), TRID_REG(trident, NX_SPESO + 2));
-		outl((LBAO & 0xfffffffc), TRID_REG(trident, NX_SPLBA));
-		outw((voice->CSO & 0xffff), TRID_REG(trident, NX_SPCTRL_SPCSO));
+		outl((LBAO & 0xfffffffcU), TRID_REG(trident, NX_SPLBA));
+		outw((voice->CSO & 0xffffU), TRID_REG(trident, NX_SPCTRL_SPCSO));
 		outb((voice->CSO >> 16), TRID_REG(trident, NX_SPCTRL_SPCSO + 2));
 
 		/* set SPDIF setting */
@@ -1440,8 +1440,8 @@
 		voice->RVol = mix->rvol;
 		voice->CVol = mix->cvol;
 		voice->Pan = mix->pan;
-		voice->Attribute = (1<<(30-16))|(7<<(26-16))|
-				   (0<<(24-16))|(0<<(19-16));
+		voice->Attribute = (1U<<(30-16))|(7U<<(26-16))|
+				   (0U<<(24-16))|(0U<<(19-16));
 
 		snd_trident_write_voice_regs(trident, voice);
 
@@ -1469,7 +1469,7 @@
 
 		outl(trident->spdif_pcm_bits, TRID_REG(trident, SI_SPDIF_CS));
 		temp = inl(TRID_REG(trident, T4D_LFO_GC_CIR));
-		temp &= ~(1<<19);
+		temp &= ~(1U<<19);
 		outl(temp, TRID_REG(trident, T4D_LFO_GC_CIR));
 		temp = inl(TRID_REG(trident, SI_SERIAL_INTF_CTRL));
 		temp |= SPDIF_EN;
@@ -1519,17 +1519,17 @@
 	}
 	what = whati = capture_flag = spdif_flag = 0;
 	spin_lock(&trident->reg_lock);
-	val = inl(TRID_REG(trident, T4D_STIMER)) & 0x00ffffff;
+	val = inl(TRID_REG(trident, T4D_STIMER)) & 0x00ffffffU;
 	snd_pcm_group_for_each_entry(s, substream) {
 		if ((struct snd_trident *) snd_pcm_substream_chip(s) == trident) {
 			voice = s->runtime->private_data;
 			evoice = voice->extra;
-			what |= 1 << (voice->number & 0x1f);
+			what |= 1U << (voice->number & 0x1fU);
 			if (evoice == NULL) {
-				whati |= 1 << (voice->number & 0x1f);
+				whati |= 1U << (voice->number & 0x1fU);
 			} else {
-				what |= 1 << (evoice->number & 0x1f);
-				whati |= 1 << (evoice->number & 0x1f);
+				what |= 1U << (evoice->number & 0x1fU);
+				whati |= 1U << (evoice->number & 0x1fU);
 				if (go)
 					evoice->stimer = val;
 			}
@@ -1609,7 +1609,7 @@
 	if (trident->device != TRIDENT_DEVICE_ID_NX) {
 		cso = inw(TRID_REG(trident, CH_DX_CSO_ALPHA_FMS + 2));
 	} else {		// ID_4DWAVE_NX
-		cso = (unsigned int) inl(TRID_REG(trident, CH_NX_DELTA_CSO)) & 0x00ffffff;
+		cso = (unsigned int) inl(TRID_REG(trident, CH_NX_DELTA_CSO)) & 0x00ffffffU;
 	}
 
 	spin_unlock(&trident->reg_lock);
@@ -1671,7 +1671,7 @@
 	if (!voice->running)
 		return 0;
 
-	result = inl(TRID_REG(trident, NX_SPCTRL_SPCSO)) & 0x00ffffff;
+	result = inl(TRID_REG(trident, NX_SPCTRL_SPCSO)) & 0x00ffffffU;
 
 	return result;
 }
@@ -2289,7 +2289,7 @@
 	change = trident->spdif_ctrl != val;
 	trident->spdif_ctrl = val;
 	if (trident->device != TRIDENT_DEVICE_ID_SI7018) {
-		if ((inb(TRID_REG(trident, NX_SPCTRL_SPCSO + 3)) & 0x10) == 0) {
+		if ((inb(TRID_REG(trident, NX_SPCTRL_SPCSO + 3)) & 0x10U) == 0) {
 			outl(trident->spdif_bits, TRID_REG(trident, NX_SPCSTATUS));
 			outb(trident->spdif_ctrl, TRID_REG(trident, NX_SPCTRL_SPCSO + 3));
 		}
@@ -2337,10 +2337,10 @@
 	struct snd_trident *trident = snd_kcontrol_chip(kcontrol);
 
 	spin_lock_irq(&trident->reg_lock);
-	ucontrol->value.iec958.status[0] = (trident->spdif_bits >> 0) & 0xff;
-	ucontrol->value.iec958.status[1] = (trident->spdif_bits >> 8) & 0xff;
-	ucontrol->value.iec958.status[2] = (trident->spdif_bits >> 16) & 0xff;
-	ucontrol->value.iec958.status[3] = (trident->spdif_bits >> 24) & 0xff;
+	ucontrol->value.iec958.status[0] = (trident->spdif_bits >> 0) & 0xffU;
+	ucontrol->value.iec958.status[1] = (trident->spdif_bits >> 8) & 0xffU;
+	ucontrol->value.iec958.status[2] = (trident->spdif_bits >> 16) & 0xffU;
+	ucontrol->value.iec958.status[3] = (trident->spdif_bits >> 24) & 0xffU;
 	spin_unlock_irq(&trident->reg_lock);
 	return 0;
 }
@@ -2352,15 +2352,15 @@
 	unsigned int val;
 	int change;
 
-	val = (ucontrol->value.iec958.status[0] << 0) |
-	      (ucontrol->value.iec958.status[1] << 8) |
-	      (ucontrol->value.iec958.status[2] << 16) |
-	      (ucontrol->value.iec958.status[3] << 24);
+	val = ((unsigned int)ucontrol->value.iec958.status[0] << 0) |
+	      ((unsigned int)ucontrol->value.iec958.status[1] << 8) |
+	      ((unsigned int)ucontrol->value.iec958.status[2] << 16) |
+	      ((unsigned int)ucontrol->value.iec958.status[3] << 24);
 	spin_lock_irq(&trident->reg_lock);
 	change = trident->spdif_bits != val;
 	trident->spdif_bits = val;
 	if (trident->device != TRIDENT_DEVICE_ID_SI7018) {
-		if ((inb(TRID_REG(trident, NX_SPCTRL_SPCSO + 3)) & 0x10) == 0)
+		if ((inb(TRID_REG(trident, NX_SPCTRL_SPCSO + 3)) & 0x10U) == 0)
 			outl(trident->spdif_bits, TRID_REG(trident, NX_SPCSTATUS));
 	} else {
 		if (trident->spdif == NULL)
@@ -2432,10 +2432,10 @@
 	struct snd_trident *trident = snd_kcontrol_chip(kcontrol);
 
 	spin_lock_irq(&trident->reg_lock);
-	ucontrol->value.iec958.status[0] = (trident->spdif_pcm_bits >> 0) & 0xff;
-	ucontrol->value.iec958.status[1] = (trident->spdif_pcm_bits >> 8) & 0xff;
-	ucontrol->value.iec958.status[2] = (trident->spdif_pcm_bits >> 16) & 0xff;
-	ucontrol->value.iec958.status[3] = (trident->spdif_pcm_bits >> 24) & 0xff;
+	ucontrol->value.iec958.status[0] = (trident->spdif_pcm_bits >> 0) & 0xffU;
+	ucontrol->value.iec958.status[1] = (trident->spdif_pcm_bits >> 8) & 0xffU;
+	ucontrol->value.iec958.status[2] = (trident->spdif_pcm_bits >> 16) & 0xffU;
+	ucontrol->value.iec958.status[3] = (trident->spdif_pcm_bits >> 24) & 0xffU;
 	spin_unlock_irq(&trident->reg_lock);
 	return 0;
 }
@@ -2447,10 +2447,10 @@
 	unsigned int val;
 	int change;
 
-	val = (ucontrol->value.iec958.status[0] << 0) |
-	      (ucontrol->value.iec958.status[1] << 8) |
-	      (ucontrol->value.iec958.status[2] << 16) |
-	      (ucontrol->value.iec958.status[3] << 24);
+	val = ((unsigned int)ucontrol->value.iec958.status[0] << 0) |
+	      ((unsigned int)ucontrol->value.iec958.status[1] << 8) |
+	      ((unsigned int)ucontrol->value.iec958.status[2] << 16) |
+	      ((unsigned int)ucontrol->value.iec958.status[3] << 24);
 	spin_lock_irq(&trident->reg_lock);
 	change = trident->spdif_pcm_bits != val;
 	trident->spdif_pcm_bits = val;
@@ -2491,7 +2491,7 @@
 
 	spin_lock_irq(&trident->reg_lock);
 	val = trident->ac97_ctrl = inl(TRID_REG(trident, NX_ACR0_AC97_COM_STAT));
-	ucontrol->value.integer.value[0] = (val & (1 << kcontrol->private_value)) ? 1 : 0;
+	ucontrol->value.integer.value[0] = (val & (1U << kcontrol->private_value)) ? 1 : 0;
 	spin_unlock_irq(&trident->reg_lock);
 	return 0;
 }
@@ -2505,9 +2505,9 @@
 
 	spin_lock_irq(&trident->reg_lock);
 	val = trident->ac97_ctrl = inl(TRID_REG(trident, NX_ACR0_AC97_COM_STAT));
-	val &= ~(1 << kcontrol->private_value);
+	val &= ~(1U << kcontrol->private_value);
 	if (ucontrol->value.integer.value[0])
-		val |= 1 << kcontrol->private_value;
+		val |= 1U << kcontrol->private_value;
 	change = val != trident->ac97_ctrl;
 	trident->ac97_ctrl = val;
 	outl(trident->ac97_ctrl = val, TRID_REG(trident, NX_ACR0_AC97_COM_STAT));
@@ -2548,8 +2548,8 @@
 	unsigned int val;
 
 	val = trident->musicvol_wavevol;
-	ucontrol->value.integer.value[0] = 255 - ((val >> kcontrol->private_value) & 0xff);
-	ucontrol->value.integer.value[1] = 255 - ((val >> (kcontrol->private_value + 8)) & 0xff);
+	ucontrol->value.integer.value[0] = 255 - ((val >> kcontrol->private_value) & 0xffU);
+	ucontrol->value.integer.value[1] = 255 - ((val >> (kcontrol->private_value + 8)) & 0xffU);
 	return 0;
 }
 
@@ -2564,9 +2564,9 @@
 
 	spin_lock_irq(&trident->reg_lock);
 	val = trident->musicvol_wavevol;
-	val &= ~(0xffff << kcontrol->private_value);
-	val |= ((255 - (ucontrol->value.integer.value[0] & 0xff)) |
-	        ((255 - (ucontrol->value.integer.value[1] & 0xff)) << 8)) << kcontrol->private_value;
+	val &= ~(0xffffU << kcontrol->private_value);
+	val |= ((255 - (ucontrol->value.integer.value[0] & 0xffU)) |
+	        ((255 - (ucontrol->value.integer.value[1] & 0xffU)) << 8)) << kcontrol->private_value;
 	change = val != trident->musicvol_wavevol;
 	outl(trident->musicvol_wavevol = val, TRID_REG(trident, T4D_MUSICVOL_WAVEVOL));
 	spin_unlock_irq(&trident->reg_lock);
@@ -2686,8 +2686,8 @@
 	struct snd_trident_pcm_mixer *mix = &trident->pcm_mixer[snd_ctl_get_ioffnum(kcontrol, &ucontrol->id)];
 
 	ucontrol->value.integer.value[0] = mix->pan;
-	if (ucontrol->value.integer.value[0] & 0x40) {
-		ucontrol->value.integer.value[0] = (0x3f - (ucontrol->value.integer.value[0] & 0x3f));
+	if (ucontrol->value.integer.value[0] & 0x40U) {
+		ucontrol->value.integer.value[0] = (0x3f - (ucontrol->value.integer.value[0] & 0x3fU));
 	} else {
 		ucontrol->value.integer.value[0] |= 0x40;
 	}
@@ -2702,10 +2702,10 @@
 	unsigned char val;
 	int change = 0;
 
-	if (ucontrol->value.integer.value[0] & 0x40)
-		val = ucontrol->value.integer.value[0] & 0x3f;
+	if (ucontrol->value.integer.value[0] & 0x40U)
+		val = ucontrol->value.integer.value[0] & 0x3fU;
 	else
-		val = (0x3f - (ucontrol->value.integer.value[0] & 0x3f)) | 0x40;
+		val = (0x3f - (ucontrol->value.integer.value[0] & 0x3fU)) | 0x40;
 	spin_lock_irq(&trident->reg_lock);
 	change = val != mix->pan;
 	mix->pan = val;
@@ -2760,7 +2760,7 @@
 	unsigned short val;
 	int change = 0;
 
-	val = 0x7f - (ucontrol->value.integer.value[0] & 0x7f);
+	val = 0x7f - (ucontrol->value.integer.value[0] & 0x7fU);
 	spin_lock_irq(&trident->reg_lock);
 	change = val != mix->rvol;
 	mix->rvol = val;
@@ -2818,7 +2818,7 @@
 	unsigned short val;
 	int change = 0;
 
-	val = 0x7f - (ucontrol->value.integer.value[0] & 0x7f);
+	val = 0x7f - (ucontrol->value.integer.value[0] & 0x7fU);
 	spin_lock_irq(&trident->reg_lock);
 	change = val != mix->cvol;
 	mix->cvol = val;
@@ -3120,7 +3120,7 @@
 	if (snd_BUG_ON(!chip))
 		return 0;
 
-	*buttons = (~inb(TRID_REG(chip, GAMEPORT_LEGACY)) >> 4) & 0xf;
+	*buttons = (~inb(TRID_REG(chip, GAMEPORT_LEGACY)) >> 4) & 0xfU;
 
 	for (i = 0; i < 4; i++) {
 		axes[i] = inw(TRID_REG(chip, GAMEPORT_AXES + i * 2));
@@ -3280,7 +3280,7 @@
 	if (trident->device == TRIDENT_DEVICE_ID_NX || trident->device == TRIDENT_DEVICE_ID_SI7018)
 		snd_iprintf(buffer, "IEC958 Mixer Out : %s\n", trident->spdif_ctrl == 0x28 ? "on" : "off");
 	if (trident->device == TRIDENT_DEVICE_ID_NX) {
-		snd_iprintf(buffer, "Rear Speakers    : %s\n", trident->ac97_ctrl & 0x00000010 ? "on" : "off");
+		snd_iprintf(buffer, "Rear Speakers    : %s\n", trident->ac97_ctrl & 0x00000010U ? "on" : "off");
 		if (trident->tlb.entries) {
 			snd_iprintf(buffer,"\nVirtual Memory\n");
 			snd_iprintf(buffer, "Memory Maximum : %d\n", trident->tlb.memhdr->size);
@@ -3385,7 +3385,7 @@
 	/* wait, until the codec is ready */
 	end_time = (jiffies + (HZ * 3) / 4) + 1;
 	do {
-		if ((inl(TRID_REG(trident, DX_ACR2_AC97_COM_STAT)) & 0x0010) != 0)
+		if ((inl(TRID_REG(trident, DX_ACR2_AC97_COM_STAT)) & 0x0010U) != 0)
 			goto __dx_ok;
 		do_delay(trident);
 	} while (time_after_eq(end_time, jiffies));
@@ -3423,7 +3423,7 @@
 	/* wait, until the codec is ready */
 	end_time = (jiffies + (HZ * 3) / 4) + 1;
 	do {
-		if ((inl(TRID_REG(trident, NX_ACR0_AC97_COM_STAT)) & 0x0008) != 0)
+		if ((inl(TRID_REG(trident, NX_ACR0_AC97_COM_STAT)) & 0x0008U) != 0)
 			goto __nx_ok;
 		do_delay(trident);
 	} while (time_after_eq(end_time, jiffies));
@@ -3660,7 +3660,7 @@
 	if (audio_int & ADDRESS_IRQ) {
 		// get interrupt status for all channels
 		spin_lock(&trident->reg_lock);
-		stimer = inl(TRID_REG(trident, T4D_STIMER)) & 0x00ffffff;
+		stimer = inl(TRID_REG(trident, T4D_STIMER)) & 0x00ffffffU;
 		chn_int = inl(TRID_REG(trident, T4D_AINT_A));
 		if (chn_int == 0)
 			goto __skip1;
@@ -3670,7 +3670,7 @@
 		if (chn_int == 0)
 			goto __skip2;
 		for (channel = 63; channel >= 32; channel--) {
-			mask = 1 << (channel&0x1f);
+			mask = 1U << (channel&0x1fU);
 			if ((chn_int & mask) == 0)
 				continue;
 			voice = &trident->synth.voices[channel];
@@ -3692,12 +3692,12 @@
 			if (voice->isync) {
 				if (!voice->isync3) {
 					tmp = inw(TRID_REG(trident, T4D_SBBL_SBCL));
-					if (trident->bDMAStart & 0x40)
+					if (trident->bDMAStart & 0x40U)
 						tmp >>= 1;
 					if (tmp > 0)
 						tmp = voice->isync_max - tmp;
 				} else {
-					tmp = inl(TRID_REG(trident, NX_SPCTRL_SPCSO)) & 0x00ffffff;
+					tmp = inl(TRID_REG(trident, NX_SPCTRL_SPCSO)) & 0x00ffffffU;
 				}
 				if (tmp < voice->isync_mark) {
 					if (tmp > 0x10)
@@ -3825,7 +3825,7 @@
 	if (snd_BUG_ON(v_min > 63 || v_max > 63))
 		return;
 	for (i = v_min; i <= v_max; i++)
-		mask[i >> 5] |= 1 << (i & 0x1f);
+		mask[i >> 5] |= 1U << (i & 0x1fU);
 	if (mask[0]) {
 		outl(mask[0], TRID_REG(trident, T4D_STOP_A));
 		val = inl(TRID_REG(trident, T4D_AINTEN_A));
```
