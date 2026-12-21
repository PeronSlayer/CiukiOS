/* SPDX-License-Identifier: LGPL-2.1-or-later
 * fx-d3d89 round 2: the display adapter's identity for Direct3D.
 *
 * WineD3D (Wine 9 platform patch, dlls/wined3d/directx.c
 * wined3d_ciuki_gpu_description) and the authored DirectDraw's
 * GetDeviceIdentifier (sdk/win32/ddraw/glcaps.c dd_gl_adapter) describe the
 * primary display adapter with this answer instead of a card guessed from the
 * GL strings (an NVIDIA RIVA TNT or GeForce3 for every DRI1 family). It is the
 * kernel's display record (CIUKI_SYS_DISPLAY / CIUKI_DISPLAY_QUERY: the PCI
 * vendor and device of the first display-class function and the video memory
 * the firmware or the native driver reports), the record DirectDraw's
 * video-memory budget and user32's EnumDisplayDevices already read, as
 * gl_board_query is for the 3D add-in board. The description is the name
 * CiukiOS gives the device in Control Panel and About (adapter_names.inc,
 * scripts/win32/adapter_names.py), else the firmware's product string.
 * out[0] PCI vendor, out[1] PCI device, out[2] video memory in bytes,
 * out[3] this process's AGP texture grant in bytes, zero before OPEN.
 * FALSE without a display record, a PCI display function or a
 * description; DESCRIPTION is always terminated when SIZE is nonzero. */
#include <ciuki/abi.h>
#include "internal.h"
#include "mesa.h"
#include "adapter_names.inc"
#ifdef W32_HOST_MODEL
/* Host fixtures model the kernel's answer (tests/host/win32/d3d9). */
int gl_host_display_query(struct ciuki_display_info *info) __attribute__((weak));
#else
extern DWORD w32r_gate(DWORD, DWORD, DWORD, DWORD);
#endif
static int display_record(struct ciuki_display_info *info) {
#ifdef W32_HOST_MODEL
  return gl_host_display_query && !gl_host_display_query(info);
#else
  return (int32_t)w32r_gate(CIUKI_SYS_DISPLAY, CIUKI_DISPLAY_QUERY, (DWORD)(uintptr_t)info, 0) >= 0;
#endif
}
static unsigned copy(char *out, unsigned size, const char *text, unsigned limit) {
  unsigned n = 0;
  while (n + 1 < size && n < limit && text[n] >= ' ' && text[n] <= '~') {
    out[n] = text[n];
    n++;
  }
  out[n] = 0;
  return n;
}
static const char *gl_adapter_name(unsigned vendor, unsigned device) {
  for (unsigned i = 0; i < sizeof(gl_adapter_names) / sizeof(*gl_adapter_names); i++)
    if (gl_adapter_names[i].vendor == vendor && gl_adapter_names[i].device == device)
      return gl_adapter_names[i].name;
  return 0;
}
BOOL W32API w32_gl_adapter_query(DWORD *out, char *description, DWORD size) {
  struct ciuki_display_info info = {.version = CIUKI_DISPLAY_VERSION, .size = sizeof(info)};
  if (!out || !description || !size)
    return 0;
  description[0] = 0;
  if (!display_record(&info) || info.version != CIUKI_DISPLAY_VERSION || !info.pci_vendor ||
      info.pci_vendor == 0xffff || info.pci_class != 3)
    return 0;
  const char *name = gl_adapter_name(info.pci_vendor, info.pci_device);
  unsigned n = name ? copy(description, size, name, 127)
                    : copy(description, size, info.product, sizeof(info.product));
  if (!n)
    return 0;
  out[0] = info.pci_vendor;
  out[1] = info.pci_device;
  out[2] = info.vram_bytes;
  out[3] = gl_mesa_agp_bytes();
  return 1;
}
