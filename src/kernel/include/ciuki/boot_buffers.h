/* Permanent NORMAL backing, initialized after the final map/heap and before
 * scheduling or interrupts. Kernel private; no user ABI.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_BOOT_BUFFERS_H
#define CIUKI_BOOT_BUFFERS_H
int fat_probe_buffers_reserve(void);
int image_cache_reserve(void);
int hardware_storage_reserve(void);
int devices_buffers_reserve(void);
int win32_activity_reserve(void);
int registry_buffers_reserve(void);
int registry_fixture_buffers_reserve(void);
int negative_cache_reserve(void);
int play_buffers_reserve(void);
int file_probe_buffers_reserve(void);
int title_probe_buffers_reserve(void);
int desktop_probe_buffers_reserve(void);
int installer_title_buffers_reserve(void);
int cdaudio_reserve(void);
int program_buffers_reserve(void);
int selftest_buffers_reserve(void);
int ata_buffers_reserve(void);
int pagefile_reserve(void);
int joystick_settings_reserve(void);
int midi_queue_reserve(void);
int netlog_reserve(void);
int display_bands_reserve(void);
int storage_reserve(void);
int owner_system_reserve(void);
int audio_vm_reserve(void);
int lease_input_reserve(void);
int console_history_reserve(void);
int bootlog_reserve(void);
int blackbox_reserve(void);
int serial_reserve(void);
int audiomore_pnp_reserve(void);
int hungtask_buffers_reserve(void);
int at_buffers_reserve(void);
int lwip_buffers_reserve(void);
int fbdev_buffers_reserve(void);
/* The 3D add-in board family's resident backing, reached by generic code under a neutral name (DM12). */
int addin3d_buffers_reserve(void);
int i8042_buffers_reserve(void);
int process_snapshot_buffers_reserve(void);
int dos_image_buffers_reserve(void);
int audio_aux_buffers_reserve(void);
int socket_buffers_reserve(void);
int bootinfo_probe_buffers_reserve(void);
struct ciuki_boot_info;
struct ciuki_boot_info *bootinfo_probe_buffer(void);
#endif
