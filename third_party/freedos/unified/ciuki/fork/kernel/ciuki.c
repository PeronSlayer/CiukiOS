/* CiukiDOS fork addition: resident side of the DFV2 binding.
 *
 * Copyright (C) 2026 The CiukiOS contributors.
 * This file is part of the CiukiDOS fork of the FreeDOS kernel. It is free
 * software; you can redistribute it and/or modify it under the terms of the
 * GNU General Public License as published by the Free Software Foundation;
 * either version 2, or (at your option) any later version.
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Every hook is inert until ciukinit.c has completed the late binding
 * after init_kernel(). An unbound kernel (no CIUKIDF.SYS, an absent or
 * refusing host) executes exactly the upstream paths.
 */

#include "portab.h"
#include "globals.h"
#include "ciuki.h"

/* Initialised data, not BSS: the image itself carries the zero state. */
struct ciuki_hooks ASM CiukiHooks = { 0 };
/* Loader cookie + BH=C7h select physical FAT32 startup, without CIUKIDF.SYS. */
UBYTE ASM CiukiRealMode = 0;

struct ciuki_view FAR *CiukiViews = NULL;
UWORD CiukiViewCount = 0, CiukiViewBytes = 0;
BOOL CiukiViewBad = FALSE, CiukiViewSearch = FALSE;

/* img53L: fmemcmp, not fstrncmp. The pinned K2043 asmsupt.asm assembles
 * FSTRNCMP only inside "%if 0" (an undefined reference at link time); the
 * stored source text has no NUL in its first source_bytes bytes, so the
 * first difference stops both compares at the same byte and equality is
 * identical. */
/* Paths arrive after truename's logical dot/cwd qualification. Targets are
 * already physical and are never expanded again. Return 0 without a table,
 * 1 after expansion, or -1 on a bad/overlong projection. */
COUNT ciuki_view_map(const char *path, char *out)
{
  struct ciuki_view FAR *v, FAR *best = NULL;
  unsigned length = 0, n, target;
  if (CiukiRealMode != 0xc7 || path[0] != 'C') return 0;
  if (CiukiViewBad) return -1;
  for (v = CiukiViews; v; v = v->next)
  {
    n = v->source_bytes;
    if (n <= length || fmemcmp(path, v->data, n) ||
        (path[n] && path[n] != '\\') || (CiukiViewSearch && !path[n])) continue;
    best = v; length = n;
  }
  if (!best) return 0;
  target = fstrlen(best->data + length + 1);
  if (target + strlen(path + length) >= CIUKI_VIEW_PATH) return -1;
  fmemcpy(out, best->data + length + 1, target);
  strcpy(out + target, path + length);
  return 1;
}

BOOL ciuki_view_anchor(const char *path)
{
  struct ciuki_view FAR *v;
  unsigned n = strlen(path);
  if (CiukiRealMode != 0xc7 || path[0] != 'C') return FALSE;
  if (CiukiViewBad) return TRUE;
  for (v = CiukiViews; v; v = v->next)
  {
    const char FAR *target = v->data + v->source_bytes + 1;
    if ((!fmemcmp(path, v->data, n) && (!v->data[n] || v->data[n] == '\\')) ||
        (!fmemcmp(path, target, n) && (!target[n] || target[n] == '\\'))) return TRUE;
  }
  return FALSE;
}

/* Called only after physical root search EOF. Store the synthetic phase in
 * the otherwise unused local-drive bit 5, so interleaved/FCB searches carry
 * their own continuation in the normal DOS DTA (no global search cursor). */
extern f_node_ptr ciuki_dir_open_physical(const char *, BOOL, f_node_ptr);
COUNT ciuki_view_find(VOID)
{
  dmatch *d = &sda_tmp_dm;
  static const char *names[] = {"C:\\WINDOWS", "C:\\PROGRA~1"};
  struct ciuki_view FAR *v;
  unsigned index;
  char physical[CIUKI_VIEW_PATH], name[11];
  if (CiukiRealMode != 0xc7 || !CiukiViews || CiukiViewBad ||
      (d->dm_drive & 0x1f) != 2 || !(d->dm_attr_srch & D_DIR)) return DE_NFILES;
  if (!(d->dm_drive & 0x20)) { d->dm_drive |= 0x20; d->dm_entry = 0; }
  while (d->dm_entry < 2)
  {
    index = d->dm_entry++;
    for (v = CiukiViews; v; v = v->next)
      if (!fstrcmp(names[index], v->data)) break;
    if (!v) continue;
    ConvertNameSZToName83(name, names[index] + 3);
    if (!fcmp_wild(d->dm_name_pat, name, 11)) continue;
    fstrcpy(physical, v->data + v->source_bytes + 1);
    if (!ciuki_dir_open_physical(physical, FALSE, &fnode[1])) continue;
    memcpy(&SearchDir, &fnode[1].f_dir, sizeof(SearchDir));
    memcpy(SearchDir.dir_name, name, 11);
    return SUCCESS;
  }
  return DE_NFILES;
}

/* fx-dosmem: the query-only DPB bank is no longer kernel data. ciukinit.c
   allocates it at the late bind as DOS system data, in the UMB arena when
   DOS=UMB linked one (FreeDOS DOSDATA=UMB placement). */

/* Called from int21_syscall (AH=50h) on the caller's stack: no locals whose
   address is taken, the driver switches to its own stack at once. */
int ciuki_event(UWORD event, UWORD psp, UWORD parent, UWORD kind)
{
  if (CiukiHooks.event == NULL)
    return SUCCESS;
  return CiukiHooks.event(event, psp, parent, kind);
}

BOOL ciuki_direct(iregs FAR * r)
{
  UBYTE ah = r->AH;

  if (CiukiHooks.direct == NULL ||
      !(CiukiHooks.claim[ah >> 3] & (1 << (ah & 7))))
    return FALSE;
  return CiukiHooks.direct(r) != 0;
}

/* Exact inverse of the CloneHandle() increments taken by child_psp() for a
   PSP that is never published: the parent still owns each entry, so no
   close (and no redirector close) can occur. */
VOID ciuki_release_jft(UWORD psp_seg)
{
  psp FAR *p = MK_FP(psp_seg, 0);
  int i;

  for (i = 0; i < 20; i++)
  {
    UBYTE idx = p->ps_files[i];
    sft FAR *s;

    p->ps_files[i] = 0xff;
    if (idx != 0xff && (s = idx_to_sft(idx)) != (sft FAR *) - 1 &&
        s->sft_count > 1)
      s->sft_count--;
  }
}

/* EXEC failed after EXEC_BEGIN: release the inherited references and the
   child's blocks once, then retire the provisional native record. An
   unbound kernel keeps the upstream behaviour of the failing path. */
VOID ciuki_exec_unwind(UWORD child, UWORD parent)
{
  if (CiukiHooks.event == NULL)
    return;
  ciuki_release_jft(child);
  FreeProcessMem(child);
  ciuki_event(CIUKI_EV_EXEC_ROLLBACK, child, parent, 0);
}

/* FCB close of a redirected (SFT_FSHARED) entry: the size held in the
   caller's FCB is published as an explicit, standard truncate/extend
   request (11xxh write of zero bytes at that position), never by storing
   it into the SFT for the redirector to trust. The date and time follow
   through DosSetFtimeSft as upstream. A refusal keeps the FCB open. */
COUNT ciuki_fcb_close_size(int sft_idx, ULONG size)
{
  long rc;

  if (SftGetFsize(sft_idx) == size)
    return SUCCESS;
  if ((rc = SftSeek(sft_idx, size, SEEK_SET)) != SUCCESS)
    return (COUNT)rc;
  rc = DosRWSft(sft_idx, 0, (VOID FAR *)&size, XFR_WRITE);
  return rc < 0 ? (COUNT)rc : SUCCESS;
}

/* f3-50 65h/22h and A2h: the string must end before its segment does. */
BOOL ciuki_asciz_fits(const char FAR * s)
{
  unsigned left = 0xffffu - FP_OFF(s);

  for (;;)
  {
    if (*s == '\0')
      return TRUE;
    if (left-- == 0)
      return FALSE;
    s++;
  }
}
