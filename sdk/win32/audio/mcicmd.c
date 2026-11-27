/* fx-gap61 w32r4: MCI command tables of installable MCI drivers
 * (mciLoadCommandResource, mciFreeCommandResource), ported from Wine 10.0
 * dlls/winmm/mci.c (MCI_SetCommandTable, mciLoadCommandResource,
 * mciFreeCommandResource). A driver loads its RCDATA command table and gets
 * a table number, or MCI_NO_COMMAND_TABLE. As in Wine there are 20 tables and
 * table 0 is the core table; the CiukiOS core table is built into the string
 * parser (mcistr.c), so table 0 is never loaded or freed here. The verbs of
 * a table are counted as Wine counts them (one per MCI_COMMAND_HEAD entry up
 * to MCI_END_COMMAND_LIST), bounded by the resource size: a table without
 * its end marker inside the resource is refused instead of read past.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "audio.h"
#include <w32/kernel32.h>
#ifndef W32_HOST_MODEL
#define IMPORT __declspec(dllimport)
#else
#define IMPORT
#endif
IMPORT void *W32API FindResourceW(void *, const WCHAR *, const WCHAR *);
IMPORT void *W32API LoadResource(void *, void *);
IMPORT void *W32API LockResource(void *);
IMPORT DWORD W32API SizeofResource(void *, void *);
void mci_lock(void);
void mci_unlock(void);
#define MCI_TABLES 20u            /* MAX_MCICMDTABLE */
#define MCI_NO_COMMAND_TABLE 0xffffu
#define MCI_COMMAND_HEAD 0u
#define MCI_END_COMMAND_LIST 6u
#define RT_RCDATA 10u
static struct {
  uint32_t type, verbs;
  const uint8_t *table;
} tables[MCI_TABLES];

/* Number of verbs of the table, or -1 when the end marker lies outside it. */
static int32_t count_verbs(const uint8_t *p, uint32_t bytes) {
  uint32_t at = 0, verbs = 0;
  for (;;) {
    while (at + 1 < bytes && (p[at] | p[at + 1])) /* the entry's UTF-16 name */
      at += 2;
    if (at + 2 + 6 > bytes)
      return -1;
    uint32_t id = w32_u16(p + at + 2 + 4); /* name terminator, DWORD value, WORD id */
    at += 2 + 6;
    if (id == MCI_COMMAND_HEAD)
      verbs++;
    if (id == MCI_END_COMMAND_LIST)
      return (int32_t)verbs;
  }
}

uint32_t W32API mciLoadCommandResource(void *module, const WCHAR *name, uint32_t type) {
  void *resource = FindResourceW(module, name, (const WCHAR *)(uintptr_t)RT_RCDATA);
  void *memory = resource ? LoadResource(module, resource) : 0;
  const uint8_t *table = memory ? LockResource(memory) : 0;
  if (!table)
    return MCI_NO_COMMAND_TABLE;
  int32_t verbs = count_verbs(table, SizeofResource(module, resource));
  if (verbs < 0)
    return MCI_NO_COMMAND_TABLE;
  uint32_t result = MCI_NO_COMMAND_TABLE;
  mci_lock();
  for (uint32_t i = 1; i < MCI_TABLES; i++)
    if (!tables[i].table) {
      tables[i].table = table;
      tables[i].type = type;
      tables[i].verbs = (uint32_t)verbs;
      result = i;
      break;
    }
  mci_unlock();
  return result;
}

BOOL W32API mciFreeCommandResource(uint32_t table) {
  BOOL freed = 0;
  mci_lock();
  if (table && table < MCI_TABLES && tables[table].table) {
    tables[table].table = 0;
    tables[table].type = tables[table].verbs = 0;
    freed = 1;
  }
  mci_unlock();
  return freed;
}
