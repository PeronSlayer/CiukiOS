/* fx-idlework2: /dev/session change serials (kernel side). Producers call
 * session_event_signal(source) after their published content changed; it
 * moves that serial and wakes poll() waiters. No ABI records here.
 * SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_SESSION_EVENTS_H
#define CIUKI_SESSION_EVENTS_H
#include <stdint.h>
#include <stdbool.h>

enum session_source { SESSION_SCREEN, SESSION_POWER, SESSION_BACKLIGHT, SESSION_SOURCES };
struct ciuki_session_events;
struct file_description;
struct process;
/* Weak at the producers: host harnesses of a producer link no session
 * service. Any context (IRQs may be off); never blocks. */
void session_event_signal(enum session_source) __attribute__((weak));
/* A state folded into a serial at read time (the screen's display
 * inhibition) may have changed: poll() waiters re-evaluate, nothing moves
 * unless the folded value differs. Weak, any context, never blocks. */
void session_event_recheck(void) __attribute__((weak));
/* The screen saver's display inhibition (DOS or delegated game display
 * ownership: display.c); the CIUKI_DISPLAY_SCREEN `inhibited` fact. */
bool display_screen_inhibited(void) __attribute__((weak));
/* Current serials; `inhibited` is folded into the screen serial. */
void session_events_snapshot(struct ciuki_session_events *out);
int session_poll_events(struct file_description *);
int session_devctl(struct process *, int32_t fd, uint32_t op, uint32_t address, uint32_t bytes);
#endif
