/* Win16 in-memory records. SPDX-License-Identifier: MIT
 * Fixed-width, byte-packed; never contain a native host pointer. */
#ifndef CIUKI_WIN16_UI_RECORDS_H
#define CIUKI_WIN16_UI_RECORDS_H
#include <stdint.h>
#pragma pack(push, 1)
struct w16_mmioinfo {
    uint32_t flags;
    uint32_t fourcc;
    uint32_t procedure;
    uint16_t error;
    uint16_t task;
    int32_t buffer_bytes;
    uint32_t buffer;
    uint32_t next;
    uint32_t read_end;
    uint32_t write_end;
    int32_t buffer_offset;
    int32_t disk_offset;
    uint32_t info[3];
    uint32_t reserved1;
    uint32_t reserved2;
    uint16_t handle;
};
struct w16_mci_open {
    uint32_t callback;
    uint16_t device;
    uint16_t reserved;
    uint32_t type;
    uint32_t element;
    uint32_t alias;
};
struct w16_wavehdr {
    uint32_t data;
    uint32_t bytes;
    uint32_t recorded;
    uint32_t user;
    uint32_t flags;
    uint32_t loops;
    uint32_t next;
    uint32_t reserved;
};
struct w16_midihdr {
    uint32_t data;
    uint32_t bytes;
    uint32_t recorded;
    uint32_t user;
    uint32_t flags;
    uint32_t next;
    uint32_t reserved;
};
struct w16_mmtime {
    uint16_t type;
    uint8_t value[6];
};
struct w16_printdlg {
    uint32_t size;
    uint16_t owner;
    uint16_t devmode;
    uint16_t devnames;
    uint16_t dc;
    uint32_t flags;
    uint16_t from_page;
    uint16_t to_page;
    uint16_t minimum_page;
    uint16_t maximum_page;
    uint16_t copies;
    uint16_t instance;
    uint32_t custom_data;
    uint32_t print_hook;
    uint32_t setup_hook;
    uint32_t print_name;
    uint32_t setup_name;
    uint16_t print_template;
    uint16_t setup_template;
};
struct w16_findreplace {
    uint32_t size;
    uint16_t owner;
    uint16_t instance;
    uint32_t flags;
    uint32_t find;
    uint32_t replace;
    uint16_t find_capacity;
    uint16_t replace_capacity;
    uint32_t custom_data;
    uint32_t hook;
    uint32_t template_name;
};
struct w16_localinfo {
    uint32_t size;
    uint16_t items;
};
struct w16_localentry {
    uint32_t size;
    uint16_t handle;
    uint16_t address;
    uint16_t bytes;
    uint16_t flags;
    uint16_t locks;
    uint16_t type;
    uint16_t heap;
    uint16_t heap_type;
    uint16_t next;
};
struct w16_moduleentry {
    uint32_t size;
    char name[10];
    uint16_t module;
    uint16_t usage;
    char path[256];
    uint16_t next;
};
struct w16_taskentry {
    uint32_t size;
    uint16_t task;
    uint16_t parent;
    uint16_t instance;
    uint16_t module;
    uint16_t ss;
    uint16_t sp;
    uint16_t stack_top;
    uint16_t stack_minimum;
    uint16_t stack_bottom;
    uint16_t events;
    uint16_t queue;
    char name[10];
    uint16_t psp_offset;
    uint16_t next;
};
struct w16_globalentry {
    uint32_t size;
    uint32_t address;
    uint32_t bytes;
    uint16_t block;
    uint16_t locks;
    uint16_t page_locks;
    uint16_t flags;
    uint16_t heap;
    uint16_t owner;
    uint16_t type;
    uint16_t data;
    uint32_t next;
    uint32_t next_alt;
};
struct w16_globalinfo {
    uint32_t size;
    uint16_t items;
    uint16_t free_items;
    uint16_t lru_items;
};
struct w16_logfont {
    int16_t height;
    int16_t width;
    int16_t escapement;
    int16_t orientation;
    int16_t weight;
    uint8_t italic;
    uint8_t underline;
    uint8_t strikeout;
    uint8_t charset;
    uint8_t out_precision;
    uint8_t clip_precision;
    uint8_t quality;
    uint8_t pitch;
    char face[32];
};
struct w16_textmetric {
    int16_t height;
    int16_t ascent;
    int16_t descent;
    int16_t internal_leading;
    int16_t external_leading;
    int16_t average_width;
    int16_t maximum_width;
    int16_t weight;
    uint8_t italic;
    uint8_t underline;
    uint8_t strikeout;
    uint8_t first_char;
    uint8_t last_char;
    uint8_t default_char;
    uint8_t break_char;
    uint8_t pitch;
    uint8_t charset;
    int16_t overhang;
    int16_t aspect_x;
    int16_t aspect_y;
};
struct w16_bitmap {
    int16_t type;
    int16_t width;
    int16_t height;
    int16_t stride;
    uint8_t planes;
    uint8_t bits_per_pixel;
    uint32_t bits;
};
struct w16_logpen {
    uint16_t style;
    int16_t width_x;
    int16_t width_y;
    uint32_t color;
};
struct w16_logbrush {
    uint16_t style;
    uint32_t color;
    int16_t hatch;
};
struct w16_openfilename {
    uint32_t size;
    uint16_t owner;
    uint16_t instance;
    uint32_t filter;
    uint32_t custom_filter;
    uint32_t custom_capacity;
    uint32_t filter_index;
    uint32_t file;
    uint32_t file_capacity;
    uint32_t file_title;
    uint32_t title_capacity;
    uint32_t initial_directory;
    uint32_t title;
    uint32_t flags;
    uint16_t file_offset;
    uint16_t extension_offset;
    uint32_t default_extension;
    uint32_t custom_data;
    uint32_t hook;
    uint32_t template_name;
};
struct w16_choosecolor {
    uint32_t size;
    uint16_t owner;
    uint16_t instance;
    uint32_t color;
    uint32_t custom_colors;
    uint32_t flags;
    uint32_t custom_data;
    uint32_t hook;
    uint32_t template_name;
};
struct w16_choosefont {
    uint32_t size;
    uint16_t owner;
    uint16_t dc;
    uint32_t font;
    int16_t point_size;
    uint32_t flags;
    uint32_t color;
    uint32_t custom_data;
    uint32_t hook;
    uint32_t template_name;
    uint16_t instance;
    uint32_t style;
    uint16_t font_type;
    int16_t minimum_size;
    int16_t maximum_size;
};
struct w16_point {
    int16_t x;
    int16_t y;
};
struct w16_rect {
    int16_t left;
    int16_t top;
    int16_t right;
    int16_t bottom;
};
struct w16_msg {
    uint16_t hwnd;
    uint16_t message;
    uint16_t wparam;
    uint32_t lparam;
    uint32_t time;
    struct w16_point point;
};
struct w16_wndclass {
    uint16_t style;
    uint32_t procedure;
    int16_t class_extra;
    int16_t window_extra;
    uint16_t instance;
    uint16_t icon;
    uint16_t cursor;
    uint16_t background;
    uint32_t menu_name;
    uint32_t class_name;
};
struct w16_create {
    uint32_t parameter;
    uint16_t instance;
    uint16_t menu;
    uint16_t parent;
    int16_t cy;
    int16_t cx;
    int16_t y;
    int16_t x;
    uint32_t style;
    uint32_t name;
    uint32_t class_name;
    uint32_t extended_style;
};
struct w16_paint {
    uint16_t dc;
    uint16_t erase;
    struct w16_rect rect;
    uint16_t restore;
    uint16_t incremental;
    uint8_t reserved[16];
};
struct w16_windowpos {
    uint16_t hwnd;
    uint16_t after;
    int16_t x;
    int16_t y;
    int16_t cx;
    int16_t cy;
    uint16_t flags;
};
struct w16_drawitem {
    uint16_t type;
    uint16_t control;
    uint16_t item;
    uint16_t action;
    uint16_t state;
    uint16_t hwnd;
    uint16_t dc;
    struct w16_rect rect;
    uint32_t data;
};
struct w16_measureitem {
    uint16_t type;
    uint16_t control;
    uint16_t item;
    uint16_t width;
    uint16_t height;
    uint32_t data;
};
struct w16_deleteitem {
    uint16_t type;
    uint16_t control;
    uint16_t item;
    uint16_t hwnd;
    uint32_t data;
};
struct w16_compareitem {
    uint16_t type;
    uint16_t control;
    uint16_t hwnd;
    uint16_t item1;
    uint32_t data1;
    uint16_t item2;
    uint32_t data2;
};
struct w16_copydata {
    uint32_t tag;
    uint32_t bytes;
    uint32_t data;
};
struct w16_nccalc {
    struct w16_rect rects[3];
    uint32_t position;
};
struct w16_mdicreate {
    uint32_t class_name;
    uint32_t title;
    uint16_t owner;
    int16_t x;
    int16_t y;
    int16_t cx;
    int16_t cy;
    uint32_t style;
    uint32_t parameter;
};
#pragma pack(pop)
#endif
