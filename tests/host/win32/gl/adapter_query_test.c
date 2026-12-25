/* fx-d3d89 round 2: opengl32's gl_adapter_query (sdk/win32/opengl32/adapter.c),
 * the display adapter's identity WineD3D and the authored DirectDraw report,
 * against a modelled kernel display record (CIUKI_DISPLAY_QUERY).
 * SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ciuki/abi.h>
#include "sdk/win32/opengl32/internal.h"
#include "sdk/win32/opengl32/adapter_names.inc"

extern BOOL W32API w32_gl_adapter_query(DWORD *out, char *description, DWORD size);

static struct ciuki_display_info record;
static int refuse, calls;
int gl_host_display_query(struct ciuki_display_info *info) {
  calls++;
  assert(info->version == CIUKI_DISPLAY_VERSION && info->size == sizeof(*info));
  if (refuse)
    return -19;
  *info = record;
  return 0;
}
static void board(unsigned vendor, unsigned device, unsigned cls, uint32_t vram, const char *product) {
  memset(&record, 0, sizeof(record));
  record.version = CIUKI_DISPLAY_VERSION;
  record.size = sizeof(record);
  record.width = 1024; record.height = 768; record.bpp = 16;
  record.pci_vendor = (uint16_t)vendor; record.pci_device = (uint16_t)device; record.pci_class = (uint16_t)cls;
  record.vram_bytes = vram;
  if (product)
    snprintf(record.product, sizeof(record.product), "%s", product);
  refuse = 0;
}
static int query(DWORD out[4], char *description, DWORD size) {
  memset(out, 0xa5, 4 * sizeof(*out));
  if (size)
    memset(description, 'x', size);
  return w32_gl_adapter_query(out, description, size);
}

static uint32_t agp_bytes;
uint32_t gl_mesa_agp_bytes(void) { return agp_bytes; }
int main(void) {
  DWORD out[4];
  char text[512];
  /* The trial ThinkPad T23's SuperSavage IX/C: the name Control Panel gives
   * 5333:8c2e and the board's memory. */
  board(0x5333, 0x8c2e, 3, 16u << 20, "Savage/IXC");
  assert(query(out, text, sizeof(text)));
  assert(out[0] == 0x5333 && out[1] == 0x8c2e && out[2] == 16u << 20 && out[3] == 0);
  agp_bytes = 16u << 20;
  assert(query(out, text, sizeof(text)) && out[2] == 16u << 20 && out[3] == agp_bytes);
  agp_bytes = 0;
  assert(!strcmp(text, "S3 Graphics SuperSavage IX/C SDR"));
  printf("ADAPTER %04x:%04x \"%s\" vram=%u\n", (unsigned)out[0], (unsigned)out[1], text, (unsigned)out[2]);
  /* Every listed device by its table name. */
  unsigned listed = 0;
  for (unsigned i = 0; i < sizeof(gl_adapter_names) / sizeof(*gl_adapter_names); i++) {
    board(gl_adapter_names[i].vendor, gl_adapter_names[i].device, 3, 8u << 20, "firmware product");
    assert(query(out, text, sizeof(text)));
    assert(out[0] == gl_adapter_names[i].vendor && out[1] == gl_adapter_names[i].device && out[2] == 8u << 20);
    assert(!strcmp(text, gl_adapter_names[i].name) && strlen(text) <= 127 && text[0]);
    listed++;
  }
  printf("ADAPTER table=%u\n", listed);
  /* A device without a listed name: the firmware's product string, cut at
   * the first byte that is not printable ASCII. */
  board(0x5333, 0xfffe, 3, 4u << 20, "VBE Product\x01junk");
  assert(query(out, text, sizeof(text)) && out[1] == 0xfffe && !strcmp(text, "VBE Product"));
  /* Nothing to name: refused, the description empty. */
  board(0x5333, 0xfffe, 3, 4u << 20, 0);
  assert(!query(out, text, sizeof(text)) && !text[0]);
  /* Only a PCI display-class function with a real vendor. */
  board(0x5333, 0x8c2e, 2, 16u << 20, "x");
  assert(!query(out, text, sizeof(text)) && !text[0]);
  board(0xffff, 0x8c2e, 3, 16u << 20, "x");
  assert(!query(out, text, sizeof(text)) && !text[0]);
  board(0, 0, 3, 16u << 20, "VESA");
  assert(!query(out, text, sizeof(text)) && !text[0]);
  /* No display record. */
  board(0x5333, 0x8c2e, 3, 16u << 20, 0);
  refuse = 1;
  assert(!query(out, text, sizeof(text)) && !text[0]);
  /* A short buffer: truncated and terminated. */
  board(0x5333, 0x8c2e, 3, 16u << 20, 0);
  assert(query(out, text, 8) && !strcmp(text, "S3 Grap") && text[8] == 'x');
  /* Missing arguments. */
  int before = calls;
  assert(!w32_gl_adapter_query(0, text, sizeof(text)));
  assert(!w32_gl_adapter_query(out, 0, sizeof(text)));
  assert(!w32_gl_adapter_query(out, text, 0));
  assert(calls == before);
  puts("PASS fx-d3d89 gl_adapter_query: the kernel's display adapter, its table name or product, its video memory");
  return 0;
}
