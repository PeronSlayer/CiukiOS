/* Private OLE worker result admission. SPDX-License-Identifier: MIT */
#ifndef WP_OBJECTS_H
#define WP_OBJECTS_H
#include "rich.h"
struct wp_object_class { char clsid[40], name[160]; };
enum wp_object_op { WP_OBJECT_NEW, WP_OBJECT_LINK, WP_OBJECT_EDIT, WP_OBJECT_UPDATE };
int wp_object_result_kind(const void *,size_t,const void *,size_t,unsigned kind,struct wp_pic **);
int wp_object_result(const void *,size_t,const void *,size_t,struct wp_pic **);
#endif
