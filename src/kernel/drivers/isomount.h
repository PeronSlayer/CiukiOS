/* Internal file-backed optical lifecycle. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_ISOMOUNT_H
#define CIUKI_ISOMOUNT_H
#include <ciuki/storage.h>
struct security_subject;
struct ciuki_media_image;
#define OPTICAL_IMAGES 8u
int optical_image_mount(struct storage *, struct security_subject *, struct ciuki_media_image *);
int optical_image_list(struct storage *, const struct security_subject *, struct ciuki_media_image *);
int optical_image_eject(struct storage *, unsigned, uint32_t, bool force);
int optical_image_eject_as(struct storage *, unsigned, uint32_t, const struct security_subject *);
void optical_images_service(struct storage *);
int optical_images_stop(struct storage *);
int optical_images_destroy(struct storage *);
/* Namespace held. Non-image drives are always visible. */
bool optical_image_visible(struct vfs *, unsigned, const struct security_subject *);
#endif
