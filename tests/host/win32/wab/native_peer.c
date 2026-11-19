/* The native Address Book side of the wab32.dll tests: writes and reads the
 * store with the production code of Mail and News and Find People
 * (apps/files/people.c, apps/mail/wab.c, apps/mail/groups.c).
 *   native_peer write <book>   three contacts and a group, as the Address Book saves them
 *   native_peer read <book>    every contact as "C|name|email|phone|key=value..." and every group
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../apps/mail/wab.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void add(const char *dir, const char *display, const char *email, const char *const *pairs)
{
    struct wab_contact w; memset(&w, 0, sizeof(w));
    snprintf(w.display, sizeof(w.display), "%s", display); snprintf(w.email, sizeof(w.email), "%s", email);
    for (; pairs && *pairs; pairs += 2)
        for (unsigned f = 0; f < WAB_FIELDS; f++) if (!strcmp(wab_field_keys[f], pairs[0])) snprintf(w.field[f], WAB_VALUE, "%s", pairs[1]);
    struct people_contact p;
    if (wab_to_people(&w, &p) || people_change(dir, NULL, &p)) { printf("FAIL add %s\n", display); exit(1); }
}
int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    const char *dir = argv[2];
    if (!strcmp(argv[1], "write")) {
        static const char *const anna[] = {"first", "Anna", "last", "M\xc3\xbcller", "nick", "annam", "company", "Ciuki Kennels",
            "notes", "line one\nback\\slash", "hcity", "Milano", "emails", "anna@work.example;a.m@example.org", 0};
        add(dir, "Anna M\xc3\xbcller", "anna@example.com", anna);
        struct people_contact p; memset(&p, 0, sizeof(p));
        strcpy(p.name, "Anna M\xc3\xbcller");   /* the phone column of a Find People record becomes the business phone */
        struct people_book *book = malloc(sizeof(*book));
        if (people_load(dir, book)) return 1;
        struct people_contact before = book->contact[0], after = before;
        strcpy(after.phone, "+39 02 555 0199");
        if (people_change(dir, &before, &after)) return 1;
        free(book);
        static const char *const bob[] = {"first", "Bob", 0};
        add(dir, "Bob Native", "bob@example.com", bob);
        add(dir, "Bonnie Native", "bonnie@example.com", NULL);
        struct wab_group g; memset(&g, 0, sizeof(g));
        strcpy(g.name, "Native Group"); g.count = 2;
        strcpy(g.member[0], "Anna M\xc3\xbcller <anna@example.com>"); strcpy(g.member[1], "outside@example.net");
        if (wab_groups_save(dir, &g, 1)) return 1;
        printf("PASS native write\n");
        return 0;
    }
    if (!strcmp(argv[1], "rename")) {            /* fx-gap61 round 4: Find People / Mail edits keep the entry ids */
        struct people_book *book = malloc(sizeof(*book));
        if (people_load(dir, book)) return 1;
        for (unsigned i = 0; i < book->count; i++) {
            if (strcmp(book->contact[i].name, "Ann New")) continue;
            struct people_contact before = book->contact[i], after = before;
            strcpy(after.name, "Ann Native"); strcpy(after.email, "ann.native@example.com"); after.id = 999;   /* ignored: an edit keeps the id */
            if (people_change(dir, &before, &after)) return 1;
        }
        free(book);
        struct wab_group *g = calloc(WAB_GROUPS, sizeof(*g));
        int n = wab_groups_load(dir, g, WAB_GROUPS);
        if (n != 1) return 1;
        strcpy(g[0].name, "Native Renamed Group");
        if (wab_groups_save(dir, g, 1)) return 1;
        free(g);
        printf("PASS native rename\n");
        return 0;
    }
    if (!strcmp(argv[1], "read")) {
        struct people_book *book = malloc(sizeof(*book));
        if (people_load(dir, book)) { printf("FAIL people_load\n"); return 1; }
        for (unsigned i = 0; i < book->count; i++) {
            struct wab_contact w; wab_from_people(&book->contact[i], &w);
            printf("C|%s|%s|%s", book->contact[i].name, book->contact[i].email, book->contact[i].phone);
            for (unsigned f = 0; f < WAB_FIELDS; f++) if (w.field[f][0]) printf("|%s=%s", wab_field_keys[f], w.field[f]);
            printf("\n");
        }
        free(book);
        struct wab_group *g = calloc(WAB_GROUPS, sizeof(*g));
        int n = wab_groups_load(dir, g, WAB_GROUPS);
        if (n < 0) { printf("FAIL groups\n"); return 1; }
        for (int i = 0; i < n; i++) { printf("G|%s", g[i].name); for (unsigned m = 0; m < g[i].count; m++) printf("|%s", g[i].member[m]); printf("\n"); }
        free(g);
        return 0;
    }
    return 2;
}
