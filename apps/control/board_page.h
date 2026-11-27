/* SPDX-License-Identifier: MIT
 * fx-integfix6 (docs/design/display-driver-model.md DM12): an add-in
 * board's page of Display Properties. On Windows 98 a board's driver adds
 * its own tab to Display Properties: the driver's INF registers a property
 * sheet handler under Controls Folder\Display\shellex\PropertySheetHandlers
 * (Microsoft, "How to Register and Implement a Property Sheet Handler for a
 * Control Panel Application"), and Display Properties knows only the
 * handler interface. Here a page provider is listed in board_pages.h; the
 * generic Control Panel reaches it only through struct cp_board_page and
 * names no board family. */
#ifndef CP_BOARD_PAGE_H
#define CP_BOARD_PAGE_H
#include <stdint.h>
struct cp_app;
struct du_event;
/* A PCI function a page is for (the provider's own match table). */
struct cp_pci_id { uint16_t vendor, device; };
struct cp_board_page {
    const struct cp_pci_id *ids;
    unsigned id_count;
    /* The tab title for the present function, from the provider's own
     * name table (the handler titles its page). id: vendor << 16 | device. */
    const char *(*title)(uint32_t id);
    void (*build)(struct cp_app *);
    /* The page's controls, and Display Properties' Apply/OK while the page
     * has unsaved settings: 1 handled (a refused save keeps the sheet open
     * on its message), 0 not the page's or Display's own Apply continues. */
    int (*event)(struct cp_app *, const struct du_event *);
    /* Display Properties opened again: the page reads its settings again. */
    void (*reopen)(struct cp_app *);
};
/* The board's place in the tab bar: fifth, after the four Display tabs. */
#define CP_BOARD_TAB_INDEX 4
/* The generic state in struct cp_app. */
struct cp_board {
    const struct cp_board_page *page;   /* the provider whose function is present, or NULL */
    uint32_t id;                        /* that function, vendor << 16 | device, or 0 */
    int dirty;                          /* the page holds unsaved settings (Display's Apply) */
};
#endif
