/*
** THIS SOFTWARE IS SUBJECT TO COPYRIGHT PROTECTION AND IS OFFERED ONLY
** PURSUANT TO THE 3DFX GLIDE GENERAL PUBLIC LICENSE. THERE IS NO RIGHT
** TO USE THE GLIDE TRADEMARK WITHOUT PRIOR WRITTEN PERMISSION OF 3DFX
** INTERACTIVE, INC. A COPY OF THIS LICENSE MAY BE OBTAINED FROM THE
** DISTRIBUTOR OR BY CONTACTING 3DFX INTERACTIVE INC(info@3dfx.com).
** THIS PROGRAM IS PROVIDED "AS IS" WITHOUT WARRANTY OF ANY KIND, EITHER
** EXPRESSED OR IMPLIED. SEE THE 3DFX GLIDE GENERAL PUBLIC LICENSE FOR A
** FULL TEXT OF THE NON-WARRANTY PROVISIONS.
**
** USE, DUPLICATION OR DISCLOSURE BY THE GOVERNMENT IS SUBJECT TO
** RESTRICTIONS AS SET FORTH IN SUBDIVISION (C)(1)(II) OF THE RIGHTS IN
** TECHNICAL DATA AND COMPUTER SOFTWARE CLAUSE AT DFARS 252.227-7013,
** AND/OR IN SIMILAR OR SUCCESSOR CLAUSES IN THE FAR, DOD OR NASA FAR
** SUPPLEMENT. UNPUBLISHED RIGHTS RESERVED UNDER THE COPYRIGHT LAWS OF
** THE UNITED STATES.
**
** COPYRIGHT 3DFX INTERACTIVE, INC. 1999, ALL RIGHTS RESERVED
**
** $Log:
**  92   3dfx      1.71.1.6.1.4.1.711/08/00 Drew McMinn     Added
**       FX_GLIDE_BRIGHTNESS and FX_GLIDE_CONTRAST modifiers
**  91   3dfx      1.71.1.6.1.4.1.610/11/00 Brent           Forced check in to
**       enforce branching.
**  90   3dfx      1.71.1.6.1.4.1.509/15/00 troy thornton   added code to allow
**       grquerryresolutions to check the refresh rate of the monitor before
**       returning a valid screen mode
**  89   3dfx      1.71.1.6.1.4.1.408/29/00 Jonny Cochrane  Some 8x FSAA code
**  88   3dfx      1.71.1.6.1.4.1.308/07/00 Andy Hanson     Fixed up lfb cfg
**       registers.  Variable bpp was being used without being properly
**       initialized.  Cleaned up source, and put some safety strncpy's for
**       errorString.  Sprintf's are still unsafe.
**  87   3dfx      1.71.1.6.1.4.1.207/21/00 Adam Briggs     ack: the display driver
**       is always returning 1 for the AGPINFO escape whether or not an AGP fifo
**       exists... make sure we use a memory fifo if the agp fifo is zero bytes
**       long
**  86   3dfx      1.71.1.6.1.4.1.107/06/00 Adam Briggs     fixed Ken's AA
**       screenshot function for 32bit & 2-sample AA
**  85   3dfx      1.71.1.6.1.4.1.006/22/00 troy thornton   added
**       FX_GLIDE_USE_APP_GAMMA env. var.
**  84   3dfx      1.71.1.6.1.406/20/00 Joseph Kain     Fixed errors introduced by
**       my previous merge.
**  83   3dfx      1.71.1.6.1.306/20/00 Joseph Kain     Changes to support the
**       Napalm Glide open source release.  Changes include cleaned up offensive
**       comments and new legal headers.
**  82   3dfx      1.71.1.6.1.206/16/00 Adam Briggs     win2k & winnt unmap the
**       board when we release the windowed mode context
**  81   3dfx      1.71.1.6.1.106/07/00 Adam Briggs     allowed NT4 to run in
**       multichip mode
**  80   3dfx      1.71.1.6.1.005/24/00 Kenneth Dyke    Updated MacOS screenshot
**       SLI/AA handling.
**  79   3dfx      1.71.1.6    05/23/00 Adam Briggs     Added multichip support for
**       win2k
**  78   3dfx      1.71.1.5    05/23/00 Kenneth Dyke    Added some MacOS related
**       fixes.
**  77   3dfx      1.71.1.4    05/18/00 Adam Briggs     Changed win9x VDD name to
**       h5vdd.
**  76   3dfx      1.71.1.3    05/12/00 Stephane Huaulme made Mac compile happy by
**       keeping local storage under 32K
**  75   3dfx      1.71.1.2    05/11/00 Stephane Huaulme fixed a few Macintosh bugs
**  74   3dfx      1.71.1.1    05/09/00 Kenneth Dyke    Added code to calculate
**       chip values on Napalm.
**  73   3dfx      1.71.1.0    05/02/00 Kenneth Dyke    Fixed a really effing
**       stupid typo that broke FSAA screenshots. :(
**  72   3dfx      1.71        04/25/00 Kenneth Dyke    Made FX_GLIDE_NO_HW a lot
**       more robust.
**  71   3dfx      1.70        04/21/00 Kenneth Dyke    FX_GLIDE_NO_HW support.
**  70   3dfx      1.69        04/16/00 Kenneth Dyke    Force some configuration
**       parameters on 4-way boards.
**  69   3dfx      1.68        04/13/00 Kenneth Dyke    Added support for new-style
**       two-sample AA.
**  68   3dfx      1.67        04/10/00 Kenneth Dyke    Added code to take
**       full-precision screenshots.
**  67   3dfx      1.66        04/03/00 Kenneth Dyke    Refined startup & shutdown
**       hardware idle.
**  66   3dfx      1.65        03/30/00 Kenneth Dyke    Even better fifo init code
**       to guard against hangs.
**  65   3dfx      1.64        03/29/00 Adam Briggs     i got in before ken.
**  64   3dfx      1.63        03/28/00 Kenneth Dyke    More paranoia for fifo init
**       code.
**  63   3dfx      1.62        03/27/00 Kenneth Dyke    DOS Glide support for
**       two-chip (and maybe four-chip) Napalm boards.
**  62   3dfx      1.61        03/26/00 Adam Briggs     added code to divine the
**       proper registry path for win2k hwcGetEnv
**  61   3dfx      1.60        03/24/00 Kenneth Dyke    Improved Napalm DOS Glide
**       support.
**       Reset FBI & 2D when Glide starts up.
**  60   3dfx      1.59        03/21/00 Kenneth Dyke    Lots of video backend fixes
**       for SLI/AA/32-bit.
**  59   3dfx      1.58        03/15/00 Kenneth Dyke    Don't let the user do
**       something dumb. ;)
**  58   3dfx      1.57        03/14/00 Adam Briggs     let glide decide when to
**       use analog sli
**  57   3dfx      1.56        03/13/00 Kenneth Dyke    Removed A0 read abort
**       workaround.
**  56   3dfx      1.55        03/08/00 Kenneth Dyke    Keep track of whether or
**       not a board is "mapped" or not.
**  55   3dfx      1.54        03/07/00 Don Mullis      Generalize glide3 to handle
**       sub-byte-size texels.
**
**  54   3dfx      1.53        03/07/00 Adam Briggs     make sure that we don't
**       request a bogus sli mode from the minivdd
**  53   3dfx      1.52        03/07/00 Kenneth Dyke    Fixed Win32 build breakage.
**
**  52   3dfx      1.51        03/07/00 Stephane Huaulme implemented read and write
**       config reg (using hrm) for Macintosh
**  51   3dfx      1.50        03/07/00 Adam Briggs     fail tiled fifos in
**       windowed mode fifo alloc
**  50   3dfx      1.49        03/07/00 Kenneth Dyke    Do NT check earlier.  Force
**       number of chips to 1 for NT for now.
**  49   3dfx      1.48        03/03/00 Kenneth Dyke    Make sure code doesn't barf
**       for non-Napalm build.
**  48   3dfx      1.47        03/03/00 Kenneth Dyke    Fixed physical -> LFB
**       address calculation once and for all (I hope).  Added code to support SLI
**       read abort workaround.
**  47   3dfx      1.46        03/01/00 Kenneth Dyke    A bunch of fixes for AA LFB
**       accesses (and 32-bit LFB accesses).
**
**  46   3dfx      1.45        02/29/00 Adam Briggs     ripped out all of the
**       half-baked Ext2 stuff
**  45   3dfx      1.44        02/28/00 Kenneth Dyke    Fixed Napalm FIFO sizing.
**  44   3dfx      1.43        02/24/00 Larry  warner   Don't turn off FIFO in
**       hwcRestoreVideo.  See Ken Dyke for details.
**  43   3dfx      1.42        02/22/00 Kenneth Dyke    Make sure we don't try to
**       enable AA mode on single-chip boards if the user doesn't actually ask for
**       AA.
**  42   3dfx      1.41        02/15/00 Kenneth Dyke    Fixed some incorrect
**       information passed to the minivdd.  Also fixed some MacOS build breakage.
**  41   3dfx      1.40        02/14/00 Kenneth Dyke    Make sure that we calculate
**       the right number of tiles we need when in SLI mode.  Get SLI band height
**       info from Glide rather than checking env var directly.
**  40   3dfx      1.39        02/14/00 Kenneth Dyke    Fix stupid typo.
**  39   3dfx      1.38        02/14/00 Kenneth Dyke    Added support for setting
**       number of chips via FX_GLIDE_NUM_CHIPS.  Also added temporary hack to set
**       PCI fifo threshold value.
**  38   3dfx      1.37        02/08/00 Kenneth Dyke    Further AA code cleanup.
**       Disable overlay filter in SLI mode.
**  37   3dfx      1.36        02/07/00 Kenneth Dyke    MacOS & PC fixes for
**       multi-chip anti-aliasing.
**  36   3dfx      1.35        02/01/00 Kenneth Dyke    Change in HRM board info
**       struct.
**  35   3dfx      1.34        01/31/00 Adam Briggs     changed the IS_NAPALM macro
**       to cooperate with the display driver version of the same
**  34   3dfx      1.33        01/31/00 Kenneth Dyke    Add in 2 spample AA support
**       for MacOS.
**  33   3dfx      1.32        01/31/00 Adam Briggs     Changed all device ID magic
**       numbers to use those defined in fxhal.h & added IS_NAPALM macro to test
**       against device ID range
**  32   3dfx      1.31        01/28/00 Kenneth Dyke    Removed accidental extra
**       #endif after merge.
**  31   3dfx      1.30        01/28/00 Kenneth Dyke    Update MacOS minihwc code
**       for new HRM protocol.
**
**  30   3dfx      1.29        01/24/00 Adam Briggs     only query for slave regs
**       when slave chips are present
**  29   3dfx      1.28        01/23/00 Adam Briggs     use the minivdd correctly
**       and 4 sample AA suddenly works
**  28   3dfx      1.27        01/22/00 Adam Briggs     made the build process stop
**       whining
**  27   3dfx      1.26        01/21/00 Adam Briggs     get the correct linear
**       mappings of slave regs
**  26   3dfx      1.25        01/19/00 Kenneth Dyke    Do proper Napalm fifo
**       padding.
**  25   3dfx      1.24        01/19/00 Adam Briggs     for some strange reason,
**       display driver escapes don't seem to work in DOS.
**  24   3dfx      1.23        01/19/00 Adam Briggs     Made minihwc use either
**       EXT_HWC or EXT_HWC_OLD depending on which one the display driver supports
**       so that a new glide can try to run on an old display driver.
**  23   3dfx      1.22        01/18/00 Kenneth Dyke    Fixed more issues with AA
**       buffers and chip configuration.
**  22   3dfx      1.21        01/16/00 Kenneth Dyke    Use new & improved register
**       bit names.
**  21   3dfx      1.20        01/16/00 Kenneth Dyke    Major fixes for 32-bit and
**       AA modes.
**       Fix to disable FIFO when Glide shuts down.
**       Added code to temporarily move Napalm FIFO out of evil VGA space.
**  20   3dfx      1.19        01/05/00 Larry  warner   Use GetCurrentProcessId()
**       rather than GetCurrentProcess().
**  19   3dfx      1.18        01/03/00 Adam Briggs     added hwcGetGammaTable
**       function to allow OpenGL to later restore the original Gamma ramp.
**  18   3dfx      1.17        12/10/99 Leo Galway      Removed previous hi-res
**       mode information for Glide3. These modes were only necessary for
**       Cornerstone (or future hi-res) support in RT4.2 source branch and
**       proceeded to break the V3 and V2 builds (from 3dfx view), hence they have
**       been removed.
**  17   3dfx      1.16        12/09/99 Leo Galway      Added mode information for
**       1600x1280, 1792x1440, 1920x1080, 1920x1200, 2046x1536 (as a result of
**       glide3 being tested with Cornerstone modes). Although not all of these
**       modes are capable under Glide3, their inclusion prevents Glide3 test apps
**       from being displayed incorrectly in theses hi-res modes.
**       Search for SUSTAINED_ENGINEERING_CHANGE_BEGIN.
**  16   3dfx      1.15        11/30/99 Kenneth Dyke    Silently fail if HRM
**       version is not correct.
**  15   3dfx      1.14        11/29/99 Kenneth Dyke    Fixed DOS build breakage.
**  14   3dfx      1.13        11/23/99 Stephane Huaulme version conflict safety
**       net
**  13   3dfx      1.12        11/22/99 Kenneth Dyke    Added hwcIdleWinFifo().
**  12   3dfx      1.11        11/22/99 Adam Briggs     Merged revs 9 & 10 back in.
**        Also protected HMONITOR from being redefined.
**  11   3dfx      1.10        11/12/99 Don Mullis      Fix additional bugs found
**       by source code inspection.
**
**       Verified that PRS# 11145 & 10978  remain fixed.
**
**
**  10   3dfx      1.9         11/11/99 Michelle Tsui   set sfcEnd properly.
**  9    3dfx      1.8         11/09/99 Adam Briggs     Added support for getting
**       slave chip MMIO pointers from hwcMapBoard and hwcInitRegisters
**  8    3dfx      1.7         10/27/99 Anthony tai     initialize h3pixelSize for
**       DOS
**  7    3dfx      1.6         10/13/99 Anthony tai     back to the oem style unmap
**       memory to make wnt/w2k driver happy
**  6    3dfx      1.5         10/08/99 Anthony tai     fixed getenv with all caps
**  5    3dfx      1.4         10/08/99 Anthony tai     set v3 fifo to low address
**       by default to exercise napalm fifo space. to disable low address fifo, set
**       FX_GLIDE_V3FIFO=1
**  4    3dfx      1.3         10/08/99 Anthony tai     added env vars
**       "FX_GLIDE_DEVICEID"
**  3    3dfx      1.2         10/04/99 Matt McClure    Ported Glide Context
**       Switching code from V3_OEM_100.
**  2    3dfx      1.1         09/13/99 Anthony tai     check chip number
**  1    3dfx      1.0         09/11/99 StarTeam VTS Administrator
** $
**
** 175   9/09/99 6:42p Atai
** fixed 32bpp window app
**
** 174   9/03/99 4:33p Atai
** reset aa/sli pci registers
**
** 173   9/01/99 2:47p Atai
** for windows only
**
** 172   8/31/99 5:10p Atai
** program cfgAALfbCtrl
**
** 171   8/23/99 3:12p Kcd
** Lots of new MacOS 8 stuff.
**
** 170   8/18/99 8:23p Adamb
** Put Anthony's multichip code back in--Still needs to be updated for
** evolving Ext2 interface, though.
**
** 169   8/18/99 9:57a Sbrooks
** Fixed erroneous deletion.
**
** 164   8/04/99 3:35p Atai
** 32 bpp happy
**
** 163   7/19/99 2:51p Atai
** added variable for sli
**
** 162   7/16/99 5:08p Sbrooks
** Fixes PRS 6869
**
** 161   7/02/99 3:41p Kcd
** MacOS HRM mods.
**
** 160   6/22/99 4:56p Sbrooks
** Now checks for ShareContextDWORD failure.  Was only checking for
** protocol failure.
**
** 159   6/21/99 7:29p Kcd
** More MacOS work.
**
** 158   6/21/99 1:25p Atai
** modify for h3pixelSize
** place fifo at 0x0 for Naplam
**
** 157   6/17/99 4:23p Atai
** remove compiler errors and warnings for dos build
**
** 156   6/17/99 3:15p Stb_sbrooks
** Fixes PRS 6682
**
** 155   6/14/99 4:28p Atai
** more on 2nd buffer allocation
**
** 154   6/14/99 3:17p Atai
** added secondary buffer info
**
** 153   6/11/99 4:02p Stb_sbrooks
**
** 151   6/07/99 3:10p Atai
** report as Banshee if it is an 8M board
**
** 150   6/04/99 11:14a Kcd
** Disable surface stuff when not building for Glide3 on MacOS.
**
** 149   6/02/99 2:48p Atai
** set min texture size to 0x200000 if FX_GLIDE_TMU_MEMSIZE=1
**
** 148   5/28/99 11:49a Dow
** tm1/fifo page overlap fix.  Modified by Dow.  Checked in by Brooks.
**
** 147   5/27/99 11:04a Dow
** Removed FIFO disable at end.
**
** 146   5/26/99 5:51p Kcd
** MacOS fix for alt-TAB context stuff.
**
** 145   5/13/99 2:28p Stb_gkincade
** Added user support for switching the video filter from 2x2 to 4x1
**
** 144   5/06/99 6:37p Dow
** Fix for no alt-tab in driver
**
** 143   4/25/99 1:04p Atai
** don't call HWCEXT_RELEASECONTEXT when glide release context in NT. The
** driver will restore vidProcCfg and it corrupt alt-entering full screen
** dos mode.
**
** 142   4/23/99 5:10p Atai
** nt driver returned lostcontext address, not offset
**
** 141   4/22/99 4:29p Dow
** Alt-Tab on NT
**
** 140   4/20/99 10:55a Atai
** protect the dos build
**
** 139   4/16/99 2:41p Kcd
** Mac fixes.
**
** 138   4/15/99 5:32p Dow
** Alt TAb for NT + palette fix
**
** 137   4/09/99 4:22p Dow
** Sandbox issues
**
** 136   4/08/99 6:15p Atai
** added env var FX_GLIDE_REFRESH
**
** 135   4/05/99 8:24p Dow
** Alt tab happiness--sorta
**
** 134   4/05/99 10:38a Atai
** protect window only code
**
** 133   4/04/99 7:13p Atai
** added cast
**
** 132   4/04/99 7:14p Sreid
** Plumbing for gc->lostcontext flag
**
** 129   4/01/99 7:52p Peter
** (temp?) fix for query context extescape return value
**
** 128   4/01/99 10:30a Peter
** check status enum not boolean
**
** 127   4/01/99 10:08a Peter
** forgot to protect extEscape, doh!
**
** 126   3/31/99 9:01p Dow
** context check w/ driver
**
** 125   3/25/99 2:30p Peter
** surface fifo allocation w/ desktop widths < 1024
**
** 124   3/24/99 10:19a Peter
** required lockabilly
**
** 123   3/23/99 6:48p Atai
** use max fifo size if 16M board
**
** 122   3/17/99 3:46p Dow
** Luke Skywalker
**
** 121   3/11/99 8:37p Peter
** update vidOverlayEndScreenCoord when the overlay dims != screen dims
** (w/ optional scaling)
**
** 120   3/10/99 11:52a Peter
** initFifo enable hole counting parameter
**
** 119   3/09/99 12:31p Kcd
** Added MacOS stuff.  Fixed refresh constant table (mis)use.
**
** 118   3/05/99 10:06p Peter
** allocate independent state buffers in parallel w/ the command buffers
**
** 117   3/03/99 3:52p Peter
** removed hemorrhaging GetDC and create glide private dc's for ExtEscape
**
** 116   3/02/99 8:03p Dow
**
** 115   2/27/99 12:24p Dow
** New resolutions
**
** 114   2/22/99 5:06p Peter
** cleaned up monitor enum crap
**
** 113   2/19/99 2:00p Atai
** fixed lfbBuffAddr for 800x600 triple buffering lfb access
**
** 112   2/17/99 2:36p Peter
** removed extra dd call, fail agp fifo if no dd agp support, release
** window dc after enum
**
** 111   2/13/99 1:57p Dow
** Added code for new resolutions
**
** 110   2/08/99 6:42p Atai
** use the active window display as sst 0
**
** 109   2/02/99 4:37p Peter
** hwGetSurfaceinfo gets depth, releasing memory fifo creation dd object
**
** 108   1/25/99 6:37p Peter
** removed redundant macros
**
** 107   1/22/99 4:28p Dow
** Fixed 1600x1200 the right way.
**
** 106   1/22/99 3:02p Dow
** Turned off 2x2 filtering in 2x mode
**
** 105   1/21/99 1:43p Dow
** Fencing for Pallette Download
**
** 104   1/20/99 6:04p Peter
** cleaned up warning
**
** 103   1/20/99 1:51p Dow
** Pithy workaround for PCI gamma problem
**
** 102   1/14/99 11:38a Dow
** Left bits alone in vidproccfg
**
** 101   1/11/99 8:22p Peter
** fixed stride vs width effage that I somehow convinced myself was right
**
** 100   1/11/99 6:31p Dow
** Added Debugging
**
** 99    1/04/99 11:58a Peter
** added windowed context support
**
** 98    12/23/98 12:39p Peter
** hdc cleanup/hwcext_getlinearaddr is not idempotent
**
** 97    12/22/98 5:43p Atai
** turn on 2x mode for vidProcCfg if greater than or equal to 1280
**
** 96    12/22/98 3:29p Jeske
** use h3InitGetMemSize() instead so that we don't have to worry about it
** screwing up dramInit1 like h3InitSgram() did in the past...
**
** 95    12/22/98 2:46p Atai
** fixed for Banshee/DOS draminit1 value
**
** 94    12/22/98 1:07p Peter
** all dd surface pointers must go through linear map offset to get their
** hw relative offsets
**
** 93    12/17/98 2:08p Jeske
** comment fix
**
** 92    12/16/98 7:13p Peter
** query directdraw object for surface memory area caps and set the
** process id when getting the linear addresses via
**
** 91    12/11/98 1:35p Peter
** window fifo serial # vs pixel cache
**
** 90    12/09/98 5:17p Dow
** Fixed video scaling for lame resolutions
**
** 89    12/07/98 2:18p Dow
** Added debug message for process handle
**
** 88    12/07/98 11:32a Dow
** Fixed 2X resolutions
**
** 87    12/06/98 11:04a Dow
**
** 86    12/04/98 8:42a Dow
** Fixed broken DOS build AGAIN
**
** 85    12/03/98 10:27p Dow
** Added stuff for hwcGetenv
**
** 84    12/03/98 9:11p Dow
** Fixed resolution check
**
** 83    12/02/98 9:35p Dow
** Query Resolutions
**
** 82    12/02/98 2:41p Jeske
** ugh... text badness
**
** 81    12/02/98 2:38p Jeske
** don't set the clocks unless they use the environment variable
** overrides, even for banshee...
**
** 80    12/02/98 2:06p Dow
** Gamma Fully Implemented
**
** 79    11/30/98 6:53p Peter
** video memory fifo's
**
** 78    11/24/98 12:25p Mikec
** made multi-mon on win95 happy
**
** 77    11/24/98 9:43a Atai
** detect multiple cards
**
** 76    11/23/98 3:28p Atai
** fixed the refresh rate stuff
**
** 75    11/20/98 4:48p Jeske
** avenger-dos, for now, make sure we don't call h3InitPlls() on avenger..
**
** 74    11/19/98 1:51p Dow
** Fixed refresh/resolution issue
**
** 73    11/18/98 8:04p Dow
** grxclk
**
** 72    11/15/98 2:16a Atai
** set device id = 5. Hack for comdex
**
** 71    11/10/98 6:29p Atai
** added min_tramSize for board information. min_tramSize = 0x200000 if
** device id is 3 or mem size is 4
**
** 70    10/30/98 3:44p Dow
** Fixed Tiled/Linear color/aux bug
**
** 69    10/29/98 5:15p Dow
** Fixed 512x384
**
** 68    10/21/98 11:22a Peter
** dos happiness w/ the new chris pci library (nee tarolli)
**
** 67    10/14/98 3:37p Dow
** Gamma stuff
**
** 66    10/13/98 8:48p Dow
** Env Var for Board mem
**
** 65    10/08/98 10:15a Dow
** Triple buffering fix
**
** 64    9/18/98 3:08p Dow
** Fixed DOS build
**
** 63    9/17/98 3:58p Dow
** Vidmode Stuff
**
** 62    9/11/98 1:07p Peter
** rounding on raw lfb port addr
**
** 61    9/02/98 1:34p Peter
** watcom warnings
**
** 60    8/25/98 6:48p Dow
** Added scaling for low-res
**
** 59    8/25/98 3:07p Dow
** Checked res of hwcRLSEXCLUSIVE
**
** 58    8/06/98 7:49p Dow
** Moved detection of SDRAM
**
** 57    8/02/98 5:00p Dow
** Glide Surface Extension
**
** 56    7/29/98 3:34p Dow
**
** 55    7/29/98 3:09p Dow
** SDRAM Fixes
**
** 54    7/24/98 6:34p Dow
** Fixed DOS Build
**
** 53    7/24/98 2:02p Dow
** AGP Stuff
**
** 52    7/23/98 1:18a Dow
** Bump & Grind
**
** 51    7/18/98 12:21a Jdt
** added state abuffer
**
** 50    7/16/98 10:26p Dow
** GIW Stuff
**
** 49    7/16/98 2:53p Dow
** Removed useless colBufferAddr frmo surface info
**
** 48    7/15/98 4:09p Dow
** GIW Stuff & DOS Protection
**
** 47    7/14/98 7:19p Dow
** protected some win32 stuff
**
** 46    7/13/98 10:35p Jdt
** Implemented hwcAllocWinFifo, hwcExecuteWinFifo.
**
** 45    7/08/98 5:45p Dow
** Moved fifo back up
**
** 44    7/02/98 12:11p Dow
** LFB fixes
**
** 43    6/30/98 10:28a Dow
** Fixed fouled checkin
**
** 41    6/25/98 6:45p Jdt
** Changes to remove the evil of dxdrvr.c
**
** 40    6/25/98 12:16p Dow
** Added (protected) alternate FIFO layout
**
** 39    6/16/98 6:11p Dow
** Rearranged texture memory
**
** 38    6/16/98 9:49a Dow
** Fixed protected stuff
**
** 37    6/16/98 9:35a Dow
** Comment -> GDBG_INFO conversion
**
** 36    6/12/98 10:09a Jdt
** Fix broken dos build.
**
** 35    6/11/98 7:44p Jdt
** Win98/NT5 Mulitmon 1st Pass
**
** 34    6/10/98 9:49a Peter
** lfb buffer addressing
**
** 33    6/09/98 10:09a Dow
** Init register performance tweaks.
**
** 32    6/06/98 11:42a Dow
** Better buffer alignment for all resolutions.
**
** 31    6/06/98 10:11a Dow
** Changed AUXPAD from 0 to 0x1000 to offset aux buffer.
**
** 30    6/05/98 7:34p Dow
** Fixed 8x6-12x10 resolutions
**
** 29    6/05/98 6:21p Jeske
** now everyone will dxClose(), not just windows
**
** 28    6/05/98 6:37p Dow
** 1600x1200 perf tuning
**
** 27    6/05/98 5:28p Jeske
** apparently we need to not call h3InitSetVideoMode() for this to work,
** will this work in non640x480 resolutions? we may need to fix that later
**
** 26    6/05/98 3:27p Dow
** 1600x1200 Works
**
** 25    6/04/98 9:36p Jeske
** now we leave VGA legacy decoding on in hwcInitRegisters so we can set
** video modes
**
** 24    6/04/98 6:52p Dow
** Resolutions to 1600x1200
**
** 23    6/03/98 1:52p Jeske
** added code to convert from Glide's ordinal refresh number to a refresh
** rate in Hz when calling h3InitSetVideoMode(). We really should specify
**
** 22    6/01/98 5:48p Jeske
** allow h3InitSetVideoMode to fail and handle it...
**
** 21    5/31/98 9:02a Dow
** 800x600 Resolution
**
** 20    5/28/98 6:34p Dow
** Fixed top scanline bug
**
** 19    5/27/98 3:35p Mc
** Removed blocks of HW_IO_LOAD and HW_IO_STORE that chris put in.
**
** 18    5/20/98 8:13p Dow
** device rev
**
** 17    5/20/98 4:16p Dow
** Added env var for FIFO size
**
** 16    5/15/98 2:46p Dow
** Attempt to patch back regs on NT
**
** 15    5/13/98 4:26p Dow
** Protected obsolete IO code that was bodging NT
**
** 14    4/27/98 2:30p Dow
** OpenProcess stuff
**
** 13    4/22/98 5:29p Dow
** Added calls to HWCEXT_HWCSETEXCLUSIVE and HWCEXT_HWCRLSEXCLUSIVE
**
** 12    4/16/98 10:14p Dow
** EXT_HWC is default init method
**
** 11    4/13/98 5:49p Dow
** Turning theory into practice
**
** 10    4/09/98 9:34p Dow
** synched with change in h3cinit
**
** 9     4/08/98 12:25p Dow
** LfbMemoryConfig fix
**
** 8     4/07/98 10:40p Dow
** LFB Fixes
**
** 7     4/05/98 2:19p Dow
** DOS/WIN32 stepping on each others' dicks
**
** 6     4/03/98 2:03p Dow
** DOS Glide modes
**
** 5     3/28/98 10:51a Dow
** Fixes for FIFO bug
**
** 4     3/20/98 1:11p Dow
** Now checking revision of chip
**
** 3     3/20/98 11:43a Dow
** fifo placement for windows
**
** 2     3/11/98 8:27p Dow
** WinGlide
**
** 1     3/04/98 4:13p Dow
*/


/* MODIFIED by CiukiOS on 2026-12-03: generated kernel view;
 * caller-owned resolve components/output, unsigned masks, bounded
 * row pointers and corrected RGB1555 dither red shift. See
 * ciuki/PATCHES.md. Original source bytes remain unchanged. */

#include "../napalm_platform.h"
#define min(a,b) ((a) < (b) ? (a) : (b))

static void hwcCopyBuffer8888(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*4;
  FxU32 stride_diff = stride_dest - w*4;

  while (dst<end)
    {
      while (dst<endline)
        {
          *dst++ = (FxU8) *src++;
          *dst++ = (FxU8) *src++;
          *dst++ = (FxU8) *src++;
          *dst++ = (FxU8) *src++;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer8888Shifted(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*4;
  FxU32 stride_diff = stride_dest - w*4;

  while (dst<end)
    {
      while (dst<endline)
        {
          *dst++ = (FxU8)((*src++) >> aaShift);
          *dst++ = (FxU8)((*src++) >> aaShift);
          *dst++ = (FxU8)((*src++) >> aaShift);
          *dst++ = (FxU8)((*src++) >> aaShift);
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer8888Dithered(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*4;
  FxU32 stride_diff = stride_dest - w*4;
  FxU32 dither_mask, val_max, c;
  FxU32 er = 0;
  FxU32 eg = 0;
  FxU32 eb = 0;
  FxU32 ea = 0;

  val_max = (0xFF << aaShift);
  dither_mask = ~(UINT32_MAX << aaShift);

  while (dst<end)
    {
      while (dst<endline)
        {
          // Blue
          c = *src++ + eb;
          c = min(c,val_max);
          eb = c & dither_mask;
          *dst++ = (FxU8)(c >> aaShift);

          // Red
          c = *src++ + eg;
			c = min(c,val_max);
          eg = c & dither_mask;
          *dst++ = (FxU8)(c >> aaShift);

          // Green
          c = *src++ + er;
          c = min(c,val_max);
          er = c & dither_mask;
          *dst++ = (FxU8)(c >> aaShift);

          // Alpha
          c = *src++ + ea;
          c = min(c,val_max);
          ea = c & dither_mask;
          *dst++ = (FxU8)(c >> aaShift);
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer565(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*2;
  FxU32 stride_diff = stride_dest - w*2;

  while (dst<end)
    {
      while (dst<endline)
        {
          FxU16 col;

          // Blue
          col = (*src & 0xF8) >> 3;
          src++;

          // Green
          col |= (*src & 0xFC) << 3;
          src++;

          // Red
          col |= (*src & 0xF8) << 8;
          src++;

          // Alpha
          src++;

          *(FxU16*) dst = col;
          dst +=2;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer565Shifted(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*2;
  FxU32 stride_diff = stride_dest - w*2;
  FxU32 bshift;
  FxU32 gshift;
  FxU32 rshift;
  FxU32 rbmask;
  FxU32 gmask;

  rbmask = 0xF8 << aaShift;
  gmask = 0xFC << aaShift;
  bshift = 3 + aaShift;
  gshift = 3 - aaShift;
  rshift = 8 - aaShift;

#if GL_X86
  if (CPUInfo && (CPUInfo->os_support & _CPU_FEATURE_MMX))
  {
	  /* MMX Optimized Loop */
#ifdef __GNUC__
      __asm("\n\
	emms /* mmx */					\n\
							\n\
	/* mm6 = aaShift */				\n\
	movd	%6, %%mm6				\n\
							\n\
	/* mm5 = mask */				\n\
	pushl	$0x0000F800;	/* a r */		\n\
	pushl	$0xFC00F800;	/* g b */		\n\
	movq	(%%esp), %%mm5				\n\
	add	$8, %%esp				\n\
							\n\
	.p2align 3,,7					\n\
      0:						\n\
	/* Read Pixel, Reduce to 32 bits */		\n\
	movq	(%%eax), %%mm0				\n\
	psrlw	%%mm6, %%mm0	/* AA Shift to 32 bit */\n\
	packuswb %%mm0,	%%mm0				\n\
	movd	%%mm0, %%ebx				\n\
							\n\
	/* Convert to 565 */				\n\
	mov	%%ebx, %%ecx				\n\
	and	0x0000FCF8, %%ebx			\n\
	and	0x00F80000, %%ecx			\n\
	shr	$2, %%bh				\n\
	shr	$8, %%ecx				\n\
	shr	$3, %%ebx				\n\
	or	%%ecx, %%ebx				\n\
							\n\
	/* Write */					\n\
	mov	%%bx, (%%edx)				\n\
							\n\
	/* Next Pixel */				\n\
	add	$8, %%eax				\n\
	add	$2, %%edx				\n\
	cmp	%%edi, %%edx	/* if (dst!=endline) */	\n\
	jne	0b		/* goto loop_begin; */	\n\
							\n\
	/* Next Scanline */				\n\
	add	%4, %%edi	/* endline += stride_dest; */\n\
	add	%5, %%edx	/* dest += stride_diff; */\n\
	cmp	%%esi, %%edx	/* if (dst!=end) */	\n\
	jne	0b		/* goto loop_begin; */	\n\
							\n\
	emms"
      :
      : "a"(src), "d"(dst), "D"(endline), "S"(end), "m"(stride_dest), "m"(stride_diff), "m"(aaShift)
      : "%ebx", "%ecx");
#elif defined(__WATCOMC__)
#else
	  __asm
	  {
		  emms /* mmx */

		  Mov			eax,	src		/* eax = source */
		  Mov			edx,	dst		/* edx = dest */
		  Mov			edi,	endline	/* edi = endline */

		  /* mm6 = aaShift */
		  MovD		mm6,	aaShift

		  /* mm5 = mask */
		  push		0x0000F800;		/* a r */
		  push		0xFC00F800;		/* g b */
		  MovQ		mm5,	[esp]
		  Add			esp,	8

		align 8
loop_begin:
		  /* Read Pixel, Reduce to 32 bits */
		  MovQ		mm0,	mmword ptr [eax]
		  pSRLW		mm0,	mm6		/* AA Shift to 32 bit */
		  //pAnd		mm0,	mm5		/* 565 Mask */
		  PackUSWB	mm0,	mm0
		  MovD		ebx,	mm0

		  /* Convert to 565 */
		  Mov			ecx,	ebx
		  And			ebx,	0x0000FCF8
		  And			ecx,	0x00F80000
		  Shr			bh,		2
		  Shr			ecx,	8
		  Shr			ebx,	3
		  Or			ebx,	ecx

		  /* Write */
		  Mov			word ptr [edx],	bx

		  /* Next Pixel */
		  Add			eax, 8
		  Add			edx, 2
		  cmp			edx, edi		/* if (dst!=endline) */
		  jne			loop_begin		/* goto loop_begin; */

		  /* Next Scanline */
		  Add			edi, stride_dest/* endline += stride_dest; */
		  Add			edx, stride_diff/* dest += stride_diff; */
		  cmp			edx, end		/* if (dst!=end) */
		  jne			loop_begin		/* goto loop_begin; */

		  emms /* mmx */
	  }
#endif
  }

  else
#endif
  while (dst<end)
    {
      while (dst<endline)
        {
          FxU32 col;

          // Blue
          col = (*src & rbmask) >> bshift;
          src++;

          // Green
          col |= (*src & gmask) << gshift;
          src++;

          // Red
          col |= (*src & rbmask) << rshift;
          src++;

          // Alpha
          src++;

          *(FxU16*) dst = (FxU16) col;
          dst +=2;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer565Dithered(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*2;
  FxU32 stride_diff = stride_dest - w*2;
  FxI32 bshift;
  FxI32 gshift;
  FxI32 rshift;
  FxI32 rbmask;
  FxI32 gmask;
  FxI32 dither_rbmask;
  FxI32 dither_gmask;
  FxI32 er = 0;
  FxI32 eg = 0;
  FxI32 eb = 0;
/*FxI32 ea = 0;*/

  rbmask = 0xF8 << aaShift;
  gmask = 0xFC << aaShift;
  bshift = 3 + aaShift;
  gshift = 3 - aaShift;
  rshift = 8 - aaShift;

  dither_rbmask = ~(UINT32_MAX << (aaShift+3));
  dither_gmask = ~(UINT32_MAX << (aaShift+2));

  while (dst<end)
    {
      while (dst<endline)
        {
          FxI32 col, c;

          // Blue
          c = *src + eb - (*src>>5);
          c = min(c,rbmask);
          eb = c & dither_rbmask;
          col = (c & rbmask) >> bshift;
          src++;

          // Green
          c = *src + eg - (*src>>6);
          c = min(c,gmask);
          eg = c & dither_gmask;
          col |= (c & gmask) << gshift;
          src++;

          // Red
          c = *src + er - (*src>>5);
          c = min(c,rbmask);
          er = c & dither_rbmask;
          col |= (c & rbmask) << rshift;
          src++;

          // Alpha
          src++;

          *(FxU16*) dst = (FxU16) col;
          dst +=2;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer1555(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*2;
  FxU32 stride_diff = stride_dest - w*2;

  while (dst<end)
    {
      while (dst<endline)
        {
          FxU16 col;

          // Blue
          col = (*src & 0xF8) >> 3;
          src++;

          // Green
          col |= (*src & 0xF8) << 2;
          src++;

          // Red
          col |= (*src & 0xF8) << 7;
          src++;

          // Alpha
          src++;

          *(FxU16*) dst = col;
          dst +=2;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer1555Shifted(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*2;
  FxU32 stride_diff = stride_dest - w*2;
  FxU32 bgshift;
  FxU32 rshift;
  FxU32 mask;

  mask = 0xF8 << aaShift;
  bgshift = 3 + aaShift;
  rshift = 7 - aaShift;

  while (dst<end)
    {
      while (dst<endline)
        {
          FxU32 col;

          // Blue
          col = (*src & mask) >> bgshift;
          src++;

          // Green
          col |= ((*src & mask) >> bgshift) << 5;
          src++;

          // Red
          col |= (*src & mask) << rshift;
          src++;

          // Alpha
          src++;

          *(FxU16*) dst = (FxU16) col;
          dst +=2;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

static void hwcCopyBuffer1555Dithered(hwcBoardInfo *bInfo, FxU16 *src, int w, int h, int stride_dest, FxU8 *dst, int aaShift)
{
  FxU8 *end = dst+stride_dest*h;
  FxU8 *endline = dst+w*2;
  FxU32 stride_diff = stride_dest - w*2;
  FxI32 bgshift;
  FxI32 rshift;
  FxI32 mask;
  FxI32 dither_mask;
  FxI32 er = 0;
  FxI32 eg = 0;
  FxI32 eb = 0;
/*FxI32 ea = 0;*/

  mask = 0xF8 << aaShift;
  bgshift = 3 + aaShift;
  rshift = 7 - aaShift;

  dither_mask = ~(UINT32_MAX << (aaShift+3));

  while (dst<end)
    {

      while (dst<endline)
        {
          FxI32 col, c;

          // Blue
          c = *src + eb - (*src>>5);
          c = min(c,mask);
          eb = c & dither_mask;
          col = (c & mask) >> bgshift;
          src++;

          // Green
          c = *src + eg - (*src>>5);
          c = min(c,mask);
          eg = c & dither_mask;
          col |= ((c & mask) >> bgshift) << 5;
          src++;

          // Red
          c = *src + er - (*src>>5);
          c = min(c,mask);
          er = c & dither_mask;
          col |= (c & mask) << rshift;
          src++;

          // Alpha
          src++;

          *(FxU16*) dst = (FxU16) col;
          dst +=2;
        }
      dst += stride_diff;
      if (dst < end) endline += stride_dest;
    }
}

void tdfx_napalm_up_pack(FxU16 *buffer, FxU32 src_width, FxU32 src_height,
    FxU32 dst_stride, void *dst_data, FxU32 bpp, FxBool dither,
    FxU32 aaShift, FxU32 source_format)
{
  hwcBoardInfo *bInfo = 0; /* packers do not access the board */
  if (bpp == 32)
    {
      if (aaShift)
        {
          if (dither)
            hwcCopyBuffer8888Dithered(bInfo, buffer, src_width, src_height, dst_stride, dst_data, aaShift);
          else
            hwcCopyBuffer8888Shifted(bInfo, buffer, src_width, src_height, dst_stride, dst_data, aaShift);
        }
      else
        {
          hwcCopyBuffer8888(bInfo, buffer, src_width, src_height, dst_stride, dst_data, 0);
        }
    }
  else if (bpp == 16)
    {
      FxU32 vidProcCfg;
      vidProcCfg = source_format;

      if (aaShift)
        {
          if (dither)
            hwcCopyBuffer565Dithered(bInfo, buffer, src_width, src_height, dst_stride, dst_data, aaShift);
          else
            hwcCopyBuffer565Shifted(bInfo, buffer, src_width, src_height, dst_stride, dst_data, aaShift);
        }
      else if (dither && (vidProcCfg & SST_OVERLAY_PIXEL_FORMAT) == SST_OVERLAY_PIXEL_RGB32U)
        {
          hwcCopyBuffer565Dithered(bInfo, buffer, src_width, src_height, dst_stride, dst_data, 0);
        }
      else
        {
          hwcCopyBuffer565(bInfo, buffer, src_width, src_height, dst_stride, dst_data, 0);
        }
    }
  else if (bpp == 15)
    {
      FxU32 vidProcCfg;
      vidProcCfg = source_format;

      if (aaShift)
        {
          if (dither)
            hwcCopyBuffer1555Dithered(bInfo, buffer, src_width, src_height, dst_stride, dst_data, aaShift);
          else
            hwcCopyBuffer1555Shifted(bInfo, buffer, src_width, src_height, dst_stride, dst_data, aaShift);
        }
      else if (dither && ((vidProcCfg & SST_OVERLAY_PIXEL_FORMAT) == SST_OVERLAY_PIXEL_RGB565D ||
                          (vidProcCfg & SST_OVERLAY_PIXEL_FORMAT) == SST_OVERLAY_PIXEL_RGB565U))
        {
          hwcCopyBuffer1555Dithered(bInfo, buffer, src_width, src_height, dst_stride, dst_data, 0);
        }
      else
        {
          hwcCopyBuffer1555(bInfo, buffer, src_width, src_height, dst_stride, dst_data, 0);
        }
    }

  /* Free memory */
  /* Resolve storage belongs to the caller. */
}
