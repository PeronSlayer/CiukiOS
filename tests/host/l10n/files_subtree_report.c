/* fx-isofollow: the actual transfer report in English, Italian and fallback.
 * SPDX-License-Identifier: MIT */
#include "../../../apps/libdeskui/deskui.h" /* Ciuki ABI before host <time.h>. */
#include "../../../apps/files/transfer_ui.h"
#include "../../../apps/files/l10n.h"
#include <assert.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    assert(argc == 2);
    int italian = !strcmp(argv[1], "it");
    struct fm_job *j = calloc(1, sizeof(*j)); assert(j);
    char *sources[] = {"/mnt/d/link"};
    j->kind = FM_COPY; j->state = FM_FAILED; j->error = EINVAL;
    j->subtree = 1; j->count = 1; j->sources = sources;
    char title[80], text[DU_DIALOG_TEXT]; int icon = 0;
    assert(fm_job_report(j, title, sizeof(title), text, sizeof(text), &icon));
    assert(!strcmp(title, italian ? "Errore durante la copia del file o della cartella" : "Error Copying File or Folder"));
    assert(!strcmp(text, italian ?
        "Impossibile copiare link: la cartella di destinazione è una sottocartella della cartella di origine." :
        "Cannot copy link: The destination folder is a subfolder of the source folder."));
    assert(icon == DU_DLG_ICON_ERROR);
    free(j);
    puts("PASS fx-isofollow transfer report");
    return 0;
}
