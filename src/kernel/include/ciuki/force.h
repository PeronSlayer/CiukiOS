/* USB PID force-feedback provider. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_FORCE_H
#define CIUKI_FORCE_H
#include <stdint.h>
#include <stdbool.h>
struct ciuki_force_control;
struct usb_device;
struct usb_hid;
struct usb_host;
struct process;
struct usb_force;
struct usb_force *usb_force_parse(const uint8_t *, unsigned);
int usb_force_control(struct process *, struct ciuki_force_control *);
int usb_force_quiesce(struct usb_host *);
void usb_force_service(struct usb_host *);
int usb_force_input(struct usb_hid *,const uint8_t *,unsigned);
void usb_force_device_detach(struct usb_device *,bool);
void usb_force_detach(struct usb_hid *);
void usb_force_process_exit(struct process *);
#endif
