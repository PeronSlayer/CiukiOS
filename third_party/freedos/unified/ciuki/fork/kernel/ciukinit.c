/* CiukiDOS fork addition: late DFV2 binding (INIT segment).
 *
 * Copyright (C) 2026 The CiukiOS contributors.
 * This file is part of the CiukiDOS fork of the FreeDOS kernel. It is free
 * software; you can redistribute it and/or modify it under the terms of the
 * GNU General Public License as published by the Free Software Foundation;
 * either version 2, or (at your option) any later version.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Phase 0 happens in CIUKIDF.SYS INIT: it registers only its resident
 * memory. CONFIG.SYS processing later replaces the SFT chain and CDS
 * (config.c:459-506), and FsConfig() rebuilds CDS and the root JFT
 * (main.c:342-347). This phase therefore runs once, after init_kernel()
 * and before DoInstall(): the layout it reports is the final one.
 *
 * f3-57: the final bind is also the activation barrier of the VMM's local
 * file system. All dirty buffers are written first (INT 21h/0Dh), so the
 * native mount reads the volume FreeDOS left; the VMM then converts the
 * owned CDS entries to IFS drives before the hooks are published here. A
 * refused activation stops this kernel before INSTALL/shell unless the
 * driver was loaded with /LOCAL (isolated fixtures keep the local FAT).
 */

#include "portab.h"
#include "init-mod.h"
#include "dyndata.h"
#include "ciuki.h"

extern BYTE DOSFAR ASM nlsUpcaseHardcoded[];
extern BYTE DOSFAR ASM nlsFUpcaseHardcoded[];
extern BYTE DOSFAR ASM nlsFnameTermHardcoded[];
extern BYTE DOSFAR ASM nlsCollHardcoded[];
extern BYTE DOSFAR ASM nlsDBCSHardcoded[];
extern BYTE DOSFAR ASM nlsLowcaseHardcoded[];
extern UWORD DOSFAR ASM cu_psp;

extern COUNT UmbState;         /* config.c: 1 once DOS=UMB linked a UMB */

STATIC UBYTE ciuki_record[CIUKI_BIND_BYTES];

/* fx-dosmem: the query-only DPB bank (26 drives x 61 bytes) is DOS system
   data allocated here, not resident kernel data. With DOS=UMB it is a
   type 'E' sub-block of the "SD" arena in the UMBs, as FreeDOS places DOS
   data with DOSDATA=UMB (KernelAllocPara, config.c; block-device DPBs,
   main.c). Without UMBs it is the same sub-block layout in a conventional
   "SD" block after the kernel text: KernelAllocPara cannot extend the low
   DOS data any more once configDone() allocated the SC block behind it.
   The VMM finds the 'E' sub-MCB in the paragraph before the bank. */
#define CIUKI_DPB_DRIVES        26
#define CIUKI_DPB_PARAS ((CIUKI_DPB_DRIVES * sizeof(struct dpb) + 15) / 16)

STATIC UBYTE FAR *ciuki_dpb_bank(VOID)
{
  UBYTE FAR *bank;

  if (UmbState == 1)
    bank = KernelAllocPara(CIUKI_DPB_PARAS, 'E', NULL, 1);
  else
  {
    seg m = allocmem(CIUKI_DPB_PARAS + 1);
    mcb FAR *arena;
    UBYTE FAR *sub;

    if (m == 0xffff)
      return NULL;
    arena = MK_FP(m - 1, 0);
    arena->m_psp = 8;           /* DOS system data, never a process block */
    fmemset(arena->m_name, 0, 8);
    arena->m_name[0] = 'S';
    arena->m_name[1] = 'D';
    sub = MK_FP(m, 0);
    fmemset(sub, 0, 16);
    sub[0] = 'E';               /* device driver appendage: DPBs */
    *(UWORD FAR *)(sub + 1) = m + 1;
    *(UWORD FAR *)(sub + 3) = CIUKI_DPB_PARAS;
    bank = MK_FP(m + 1, 0);
  }
  fmemset(bank, 0, CIUKI_DPB_PARAS * 16);
  return bank;
}

#ifdef __WATCOMC__
VOID ciuki_halt(VOID);
#pragma aux ciuki_halt = "cli" "hlt" modify exact []
#else
#define ciuki_halt()
#endif

/* Contained stop (no panic path): the VM monitor sees HLT with IF clear. */
STATIC VOID ciuki_stop(int rc)
{
  printf("CiukiDOS: native file activation refused (error %d); system stopped\n", rc);
  for (;;)
    ciuki_halt();
}

STATIC VOID put16(unsigned at, UWORD v)
{
  ciuki_record[at] = (UBYTE)v;
  ciuki_record[at + 1] = (UBYTE)(v >> 8);
}

STATIC VOID putfar(unsigned at, VOID FAR * p)
{
  put16(at, FP_OFF(p));
  put16(at + 2, FP_SEG(p));
}

/* DGROUP objects are addressed relative to LoL's segment, as dyninit.c does. */
#define DOSDATA(x) MK_FP(FP_SEG(LoL), FP_OFF(x))

/* fx-doscp850: K2043 country.asm ucase_850 / it_collate_850, with
   the upstream 98h -> 'c' typo corrected: uppercase U+0178 is not CP850.
   Initialise the existing package before publishing its DFV2 snapshot.
   No external NLSFUNC is needed for a fixed session code page. */
static const UBYTE ciuki_upper850[128] = {
    128,154,144,182,142,183,143,128,210,211,212,216,215,222,142,143,
    144,146,146,226,153,227,234,235,152,153,154,157,156,157,158,159,
    181,214,224,233,165,165,166,167,168,169,170,171,172,173,174,175,
    176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,
    192,193,194,195,196,197,199,199,200,201,202,203,204,205,206,207,
    209,209,210,211,212,73,214,215,216,217,218,219,220,221,222,223,
    224,225,226,227,229,229,230,232,232,233,234,235,237,237,238,239,
    240,241,242,243,244,245,246,247,248,249,250,251,252,253,254,255,
};
static const UBYTE ciuki_collate850[256] = {
    0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,
    16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,
    32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,
    48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,
    64,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,
    80,81,82,83,84,85,86,87,88,89,90,91,92,93,94,95,
    96,65,66,67,68,69,70,71,72,73,74,75,76,77,78,79,
    80,81,82,83,84,85,86,87,88,89,90,123,124,125,126,127,
    67,85,69,65,65,65,65,67,69,69,69,73,73,73,65,65,
    69,65,65,79,79,79,85,85,89,79,85,36,36,36,36,36,
    65,73,79,85,78,78,166,167,63,169,170,171,172,33,34,34,
    176,177,178,179,180,65,65,65,184,185,186,187,188,36,36,191,
    192,193,194,195,196,197,65,65,200,201,202,203,204,205,206,36,
    68,68,69,69,69,73,73,73,73,217,218,219,220,221,73,223,
    79,83,79,79,79,79,230,231,232,85,85,85,89,89,238,239,
    240,241,242,243,244,245,246,247,248,249,250,49,51,50,254,255,
};

STATIC VOID ciuki_nls(VOID)
{
  iregs r;
  UBYTE FAR *country;
  struct nlsPackage FAR *pkg = DOSDATA(&nlsPackageHardcoded);
  fmemset(&r, 0, sizeof(r));
  r.a.x = 0xc149; r.b.x = 0x4853; r.c.x = 1;
  init_call_intr(0x2f, &r);
  if (r.a.x != 0 || r.d.x != 39)
    return;
  pkg->cntry = 39; pkg->cp = 850; pkg->yeschar = 'S'; pkg->nochar = 'N';
  /* Resident DGROUP block: through DOSDATA, never the INIT DS (a near
     store here once wrote 850 into nlsCollHardcoded[58h]). */
  ((struct nlsInfoBlock FAR *)DOSDATA(&nlsInfo))->sysCodePage = 850;
  pkg->nlsExt.countryCode = 39; pkg->nlsExt.codePage = 850;
  country = (UBYTE FAR *)&pkg->nlsExt.dateFmt;
  /* it_850 cnf: DMY, EUR, thousands '.', decimal ',', date '/', time '.',
     currency before, two digits, 24-hour; preserve the case-map pointer. */
  { static const UBYTE info[18] = {1,0,'E','U','R',0,0,'.',0,',',0,'/',0,'.',0,0,2,1};
    fmemcpy(country, info, sizeof(info)); }
  country[22] = ';'; country[23] = 0;
  fmemcpy((UBYTE FAR *)DOSDATA(nlsUpcaseHardcoded)+2, ciuki_upper850, 128);
  fmemcpy((UBYTE FAR *)DOSDATA(nlsFUpcaseHardcoded)+2, ciuki_upper850, 128);
  fmemcpy((UBYTE FAR *)DOSDATA(nlsCollHardcoded)+2, ciuki_collate850, 256);
  /* Same first-preimage rule as the fork's CP437 table, now for CP850. */
  {
    UBYTE FAR *lower = (UBYTE FAR *)DOSDATA(nlsLowcaseHardcoded) + 2;
    unsigned c, i;
    for (c = 0; c < 256; c++)
      lower[c] = (UBYTE)(c >= 'A' && c <= 'Z' ? c + 32 : c);
    for (i = 0; i < 128; i++)
    {
      c = ciuki_upper850[i];
      if (c >= 128 && c != i + 128 && lower[c] == c)
        lower[c] = (UBYTE)(i + 128);
    }
  }
}

STATIC struct dhdr FAR *find_driver(VOID)
{
  struct dhdr FAR *d = LoL->nul_dev.dh_next;
  int guard;

  for (guard = 0; guard < 256 && FP_OFF(d) != 0xffff; guard++)
  {
    if ((d->dh_attr & ATTR_CHAR) &&
        fmemcmp(d->dh_name, CIUKI_DEVICE_NAME, 8) == 0)
      return d;
    d = d->dh_next;
  }
  return NULL;
}

VOID CiukiLateBind(VOID)
{
  struct dhdr FAR *d = find_driver();
  UBYTE FAR *control;
  struct ciuki_hooks FAR *hooks;
  struct sfttbl FAR *t;
  UWORD total = 0, seg;
  int guard, rc;
  BYTE FAR *sda;

  if (d == NULL)
    return;                     /* no binding driver: unchanged FreeDOS */
  seg = FP_SEG(d);
  control = (UBYTE FAR *)d + 0x12;
  if (FP_OFF(d) != 0 || fmemcmp(control, CIUKI_CONTROL_MAGIC, 8) != 0 ||
      *(UWORD FAR *)(control + 8) != CIUKI_CONTROL_VERSION ||
      *(UWORD FAR *)(control + 10) != CIUKI_CONTROL_BYTES ||
      *((UBYTE FAR *)MK_FP(seg, *(UWORD FAR *)(control + 20))) !=
      CIUKI_STATE_REGISTERED)
  {
    printf("CiukiDOS: CIUKIDF$ control block rejected; continuing unbound\n");
    return;
  }

  ciuki_nls();
  fmemset(ciuki_record, 0, sizeof(ciuki_record));
  fmemcpy(ciuki_record, "DFB2", 4);
  put16(4, 2);
  put16(6, CIUKI_BIND_BYTES);
  put16(8, 1);                  /* final phase; driver fills 0Ch-2Fh */
  fmemcpy(ciuki_record + 0x30, "CIUKIDOS K2043 3", 16);
  put16(0x40, FP_SEG(LoL));
  put16(0x42, FP_OFF(DynLast()));
  put16(0x44, CurrentKernelSegment);
  put16(0x46, (FP_OFF(_HMATextEnd) | 0x000f) + 1);
  /* struct lol starts 26h bytes before the INT 21h/52h pointer (lol.h) */
  putfar(0x48, (BYTE FAR *)LoL + 0x26);
  sda = DOSDATA(internal_data);
  putfar(0x4c, sda);
  put16(0x50, CIUKI_SDA_BYTES);
  put16(0x52, sizeof(sft));
  /* Explicit SDA fields (kernel.asm:584-600): ErrorMode, InDOS, locus,
     extended error, action, class, DTA, PSP, return code, drive. */
  putfar(0x54, sda + 0x00);
  putfar(0x58, sda + 0x01);
  putfar(0x5c, sda + 0x03);
  putfar(0x60, sda + 0x04);
  putfar(0x64, sda + 0x06);
  putfar(0x68, sda + 0x07);
  putfar(0x6c, sda + 0x0c);
  putfar(0x70, sda + 0x10);
  putfar(0x74, sda + 0x14);
  putfar(0x78, sda + 0x16);
  putfar(0x7c, LoL->sfthead);
  t = LoL->sfthead;
  for (guard = 0; guard < 64 && FP_OFF(t) != 0xffff; guard++)
  {
    total += t->sftt_count;
    t = t->sftt_next;
  }
  put16(0x80, total);
  put16(0x82, LoL->lastdrive);
  putfar(0x84, LoL->CDSp);
  put16(0x88, sizeof(struct cds));
  put16(0x8a, cu_psp);
  putfar(0x8c, DOSDATA(&LoL->nul_dev));
  /* The session country/OEM definition: the hardcoded package that 38h,
     65h, 66h and the 2Fh/1213h/filename paths use (nls_hc.asm). */
  putfar(0x90, DOSDATA(&nlsCountryInfoHardcoded));
  putfar(0x94, DOSDATA(nlsUpcaseHardcoded));
  putfar(0x98, DOSDATA(nlsFUpcaseHardcoded));
  putfar(0x9c, DOSDATA(nlsFnameTermHardcoded));
  putfar(0xa0, DOSDATA(nlsCollHardcoded));
  putfar(0xa4, DOSDATA(nlsDBCSHardcoded));
  /* fx-dosdrive: query-only extended DPB bank; fx-dosmem: DOS data in the
     UMBs when linked. Without it the VMM refuses activation, as before. */
  {
    UBYTE FAR *bank = ciuki_dpb_bank();

    if (bank != NULL)
    {
      putfar(0xa8, bank);
      put16(0xac, CIUKI_DPB_DRIVES);
      put16(0xae, sizeof(struct dpb));
    }
  }

  {
    iregs r;
    r.a.x = 0x0d00;             /* disk reset: write every dirty buffer */
    init_call_intr(0x21, &r);
  }
  rc = ((ciuki_bind_fn)MK_FP(seg, *(UWORD FAR *)(control + 12)))
      ((VOID FAR *)ciuki_record);
  if (rc != SUCCESS)
  {
    if (*((UBYTE FAR *)MK_FP(seg, *(UWORD FAR *)(control + 22))) !=
        CIUKI_POLICY_LOCAL)
      ciuki_stop(rc);
    printf("CiukiDOS: DFV2 binding refused (error %d); continuing unbound\n",
           rc);
    return;
  }

  /* Publish the hooks last: until here every kernel path is upstream. */
  hooks = &CiukiHooks;
  fmemcpy(hooks->claim, ciuki_record + 0xb0, sizeof(hooks->claim));
  hooks->direct = (ciuki_direct_fn)MK_FP(seg, *(UWORD FAR *)(control + 16));
  hooks->local = MK_FP(seg, *(UWORD FAR *)(control + 18));
  hooks->event = (ciuki_event_fn)MK_FP(seg, *(UWORD FAR *)(control + 14));
}
