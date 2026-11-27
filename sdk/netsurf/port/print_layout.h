/* Private print-document adapter. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_PRINT_LAYOUT_H
#define CIUKI_PRINT_LAYOUT_H
struct hlcache_handle;
struct html_content;
struct hlcache_handle *ciuki_print_layout(struct hlcache_handle *,unsigned,unsigned);
void ciuki_print_html_setup(struct html_content *);
#endif
