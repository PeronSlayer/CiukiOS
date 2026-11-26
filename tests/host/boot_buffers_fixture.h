/* Host entry equivalent of kmain's permanent backing reservations. */
#ifndef CIUKI_BOOT_BUFFERS_FIXTURE_H
#define CIUKI_BOOT_BUFFERS_FIXTURE_H
#ifndef CIUKI_BOOT_BUFFERS_NO_AUTO
extern int console_history_reserve(void) __attribute__((weak));
extern int bootlog_reserve(void) __attribute__((weak));
extern int blackbox_reserve(void) __attribute__((weak));
extern int serial_reserve(void) __attribute__((weak));
extern int audiomore_pnp_reserve(void) __attribute__((weak));
extern int fat_probe_buffers_reserve(void) __attribute__((weak));
extern int image_cache_reserve(void) __attribute__((weak));
extern int hardware_storage_reserve(void) __attribute__((weak));
extern int devices_buffers_reserve(void) __attribute__((weak));
extern int win32_activity_reserve(void) __attribute__((weak));
extern int registry_buffers_reserve(void) __attribute__((weak));
extern int registry_fixture_buffers_reserve(void) __attribute__((weak));
extern int negative_cache_reserve(void) __attribute__((weak));
extern int play_buffers_reserve(void) __attribute__((weak));
extern int file_probe_buffers_reserve(void) __attribute__((weak));
extern int title_probe_buffers_reserve(void) __attribute__((weak));
extern int desktop_probe_buffers_reserve(void) __attribute__((weak));
extern int installer_title_buffers_reserve(void) __attribute__((weak));
extern int cdaudio_reserve(void) __attribute__((weak));
extern int program_buffers_reserve(void) __attribute__((weak));
extern int selftest_buffers_reserve(void) __attribute__((weak));
extern int ata_buffers_reserve(void) __attribute__((weak));
extern int pagefile_reserve(void) __attribute__((weak));
extern int joystick_settings_reserve(void) __attribute__((weak));
extern int midi_queue_reserve(void) __attribute__((weak));
extern int netlog_reserve(void) __attribute__((weak));
extern int display_bands_reserve(void) __attribute__((weak));
extern int storage_reserve(void) __attribute__((weak));
extern int owner_system_reserve(void) __attribute__((weak));
extern int audio_vm_reserve(void) __attribute__((weak));
extern int lease_input_reserve(void) __attribute__((weak));
static __attribute__((constructor)) void boot_buffers_fixture(void)
{
    if (console_history_reserve && console_history_reserve()) __builtin_trap();
    if (bootlog_reserve && bootlog_reserve()) __builtin_trap();
    if (blackbox_reserve && blackbox_reserve()) __builtin_trap();
    if (serial_reserve && serial_reserve()) __builtin_trap();
    if (audiomore_pnp_reserve && audiomore_pnp_reserve()) __builtin_trap();
    if (fat_probe_buffers_reserve && fat_probe_buffers_reserve()) __builtin_trap();
    if (image_cache_reserve && image_cache_reserve()) __builtin_trap();
    if (hardware_storage_reserve && hardware_storage_reserve()) __builtin_trap();
    if (devices_buffers_reserve && devices_buffers_reserve()) __builtin_trap();
    if (win32_activity_reserve && win32_activity_reserve()) __builtin_trap();
    if (registry_buffers_reserve && registry_buffers_reserve()) __builtin_trap();
    if (registry_fixture_buffers_reserve && registry_fixture_buffers_reserve()) __builtin_trap();
    if (negative_cache_reserve && negative_cache_reserve()) __builtin_trap();
    if (play_buffers_reserve && play_buffers_reserve()) __builtin_trap();
    if (file_probe_buffers_reserve && file_probe_buffers_reserve()) __builtin_trap();
    if (title_probe_buffers_reserve && title_probe_buffers_reserve()) __builtin_trap();
    if (desktop_probe_buffers_reserve && desktop_probe_buffers_reserve()) __builtin_trap();
    if (installer_title_buffers_reserve && installer_title_buffers_reserve()) __builtin_trap();
    if (cdaudio_reserve && cdaudio_reserve()) __builtin_trap();
    if (program_buffers_reserve && program_buffers_reserve()) __builtin_trap();
    if (selftest_buffers_reserve && selftest_buffers_reserve()) __builtin_trap();
    if (ata_buffers_reserve && ata_buffers_reserve()) __builtin_trap();
    if (pagefile_reserve && pagefile_reserve()) __builtin_trap();
    if (joystick_settings_reserve && joystick_settings_reserve()) __builtin_trap();
    if (midi_queue_reserve && midi_queue_reserve()) __builtin_trap();
    if (netlog_reserve && netlog_reserve()) __builtin_trap();
    if (display_bands_reserve && display_bands_reserve()) __builtin_trap();
    if (storage_reserve && storage_reserve()) __builtin_trap();
    if (owner_system_reserve && owner_system_reserve()) __builtin_trap();
    if (audio_vm_reserve && audio_vm_reserve()) __builtin_trap();
    if (lease_input_reserve && lease_input_reserve()) __builtin_trap();
}
#endif
#endif
