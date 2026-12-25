/* SPDX-License-Identifier: MIT
 * Exact same transfer presentation for Files and the shell's toolkit host. */
#ifndef CIUKI_FILES_TRANSFER_UI_H
#define CIUKI_FILES_TRANSFER_UI_H
#include "transfer.h"
#include "../libdeskui/deskui.h"
#include "../../sdk/sysroot-overlay/include/ciuki/intl.h"   /* D_() */
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"   /* Windows StrFormatByteSize */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <locale.h>
#include "../desktop/tz_env.h"   /* fx-w98audit: desk_localtime */
/* Windows 98 transfer feedback: two folders and a travelling document. The
 * job's ordinary progress tick supplies animation time, including counting. */
static inline void fm_progress_animation(struct du_ui *ui)
{
    struct du_rect b=ui->dialog.box;
    int x=b.x+16, y=b.y+DESK_FRAME_TITLE+8, width=b.w-64;
    const uint32_t *folder=du_icon_argb(du_icon_name("type:folder"),16);
    const uint32_t *paper=du_icon_argb(du_icon_name("text-x-generic"),16);
    if (width<32) return;
    if (folder) { du_icon_blit(&ui->canvas,x,y,folder,16,DU_ICON_NORMAL); du_icon_blit(&ui->canvas,x+width,y,folder,16,DU_ICON_NORMAL); }
    int offset=(int)((ui->now/50000000ull)%20u)*(width-32)/19;
    if (paper) du_icon_blit(&ui->canvas,x+16+offset,y,paper,16,DU_ICON_NORMAL);
}
/* Sizes in the progress text as Windows prints them (StrFormatByteSize: "12,3 MB"); the exact byte count
 * appears only in Properties, grouped (fx-winunits2). */
static inline void fm_progress_size(char *out, size_t n, uint64_t bytes)
{
    ciuki_format_size_as(out,n,bytes,D_("files", N_("%llu bytes")));
}
static inline void fm_progress_dialog(struct du_ui *ui, int id, enum fm_job_kind kind,
    const char *destination, struct transfer_view *v, uint64_t started_at)
{
    const char *title=kind==FM_COPY ? D_("files", N_("Copying...")) : kind==FM_MOVE ? D_("files", N_("Moving...")) : kind==FM_DELETE ? D_("files", N_("Deleting...")) : D_("files", N_("Properties"));
    if (v->preparing) {
        int animate=kind==FM_COPY || kind==FM_MOVE;
        du_progress(ui,id,title,animate ? D_("files", N_("\n\nPreparing the selected items...")) : D_("files", N_("Preparing the selected items...")),0,100);
        if (du_dialog_id(ui)!=id) return;   /* fx-nestdlg: updated below a prompt it owns */
        ui->dialog.on_draw=animate ? fm_progress_animation : NULL;
        if (animate) du_invalidate(ui,ui->dialog.box);
        return;
    }
    v->elapsed=job_now()-started_at;

    char name[201], text[DU_DIALOG_TEXT];
    snprintf(name,sizeof(name),"%.200s",fm_basename(v->source));
    fm_parent(v->source,v->source); fm_display_path(v->source,v->source);
    snprintf(v->target,sizeof(v->target),"%s",destination);
    fm_display_path(v->target,v->target);
    unsigned percent=v->total ? (unsigned)((v->bytes > v->total ? v->total : v->bytes)*100/v->total) : 0;
    if (percent==100 && v->state!=FM_DONE) percent=99;
    if (kind==FM_PROPERTIES) snprintf(text,sizeof(text),D_("files", N_("Counting: %.200s\n%llu files, %llu folders")),name,(unsigned long long)v->files,(unsigned long long)v->folders);
    else if (kind==FM_DELETE) snprintf(text,sizeof(text),v->counting ? D_("files", N_("Counting: %.70s\nFrom: %.70s\nItems: %u of %u\nElapsed: %llu s")) : D_("files", N_("Deleting: %.70s\nFrom: %.70s\nItems: %u of %u\nElapsed: %llu s")),name,v->source,v->items,v->count,(unsigned long long)(v->elapsed/1000000000ull));
    else {
        char rate[100], done[32], total[32], file_done[32], file_total[32], speed[32];
        snprintf(rate,sizeof(rate),"%s",D_("files", N_("Rate: calculating...   Remaining: calculating...")));
        if (v->rate) {
            fm_progress_size(speed,sizeof(speed),v->rate);
            snprintf(rate,sizeof(rate),D_("files", N_("Rate: %s/s   Remaining: %llu s")),speed,(unsigned long long)((v->total>v->bytes ? v->total-v->bytes : 0)/v->rate));
        }
        fm_progress_size(done,sizeof(done),v->bytes); fm_progress_size(total,sizeof(total),v->total);
        fm_progress_size(file_done,sizeof(file_done),v->file_bytes); fm_progress_size(file_total,sizeof(file_total),v->file_total);
        const char *format=v->counting ? D_("files", N_("Counting: %.65s\nFrom: %.65s\nTo: %.65s\nProgress: %s of %s (%u%%)\nFile: %s of %s\nItems: %u of %u   Elapsed: %llu s\n%s")) :
            kind==FM_COPY ? D_("files", N_("Copying: %.65s\nFrom: %.65s\nTo: %.65s\nProgress: %s of %s (%u%%)\nFile: %s of %s\nItems: %u of %u   Elapsed: %llu s\n%s")) :
            D_("files", N_("Moving: %.65s\nFrom: %.65s\nTo: %.65s\nProgress: %s of %s (%u%%)\nFile: %s of %s\nItems: %u of %u   Elapsed: %llu s\n%s"));
        snprintf(text,sizeof(text),format,name,v->source,v->target,done,total,percent,file_done,file_total,v->items,v->count,(unsigned long long)(v->elapsed/1000000000ull),rate);
    }
    unsigned value=kind==FM_DELETE ? v->items : percent, total=kind==FM_DELETE ? v->count : 100;
    if (kind==FM_COPY || kind==FM_MOVE) {
        char animated[DU_DIALOG_TEXT]; snprintf(animated,sizeof(animated),"\n\n%.*s",(int)sizeof(animated)-3,text);
        du_progress(ui,id,title,animated,value,total);
        if (du_dialog_id(ui)!=id) return;   /* fx-nestdlg: updated below a prompt it owns */
        ui->dialog.on_draw=fm_progress_animation;
        du_invalidate(ui,ui->dialog.box);
    } else {
        if (du_dialog_id(ui)==id) ui->dialog.on_draw=NULL;
        du_progress(ui,id,title,text,value,total);
    }
}
/* fx-extractprogress: the Extract All progress, in the copy dialog's layout. Windows XP's Extraction
 * Wizard and SHFileOperation show a file name, a bar, the time remaining and Cancel
 * (learn.microsoft.com IProgressDialog; SetLine line 3 is the time remaining). */
static inline void fm_extract_progress_dialog(struct du_ui *ui,int id,const char *archive,const char *destination,
    const char *file,unsigned files,unsigned total_files,uint64_t bytes,uint64_t total,uint64_t elapsed)
{
    const char *title=D_("files", N_("Extracting..."));
    /* Static: UI-thread only, and on the stack they pushed the callers past the 4 KiB frame limit of the i686 build. */
    static char text[DU_DIALOG_TEXT], animated[DU_DIALOG_TEXT], from[FM_PATH], to[FM_PATH];
    char left[64], done[32], whole[32];
    if (!total_files && !file[0]) {
        du_progress(ui,id,title,D_("files", N_("\n\nPreparing the selected items...")),0,100);
    } else {
        snprintf(from,sizeof(from),"%s",archive); fm_display_path(from,from);
        snprintf(to,sizeof(to),"%s",destination); fm_display_path(to,to);
        unsigned percent=total ? (unsigned)((bytes>total ? total : bytes)*100/total) : 0;
        if (percent==100) percent=99;   /* 100 % only when the worker has ended */
        uint64_t seconds=elapsed/1000000000ull, rate=seconds&&bytes ? bytes/seconds : 0;
        if (!rate || elapsed<2000000000ull) snprintf(left,sizeof(left),"%s",D_("files", N_("Time remaining: calculating...")));
        else {
            uint64_t remaining=(total>bytes ? total-bytes : 0)/rate;
            if (remaining>=60) snprintf(left,sizeof(left),D_("files", N_("Time remaining: about %llu min %02llu s")),(unsigned long long)(remaining/60),(unsigned long long)(remaining%60));
            else snprintf(left,sizeof(left),D_("files", N_("Time remaining: about %llu s")),(unsigned long long)remaining);
        }
        fm_progress_size(done,sizeof(done),bytes); fm_progress_size(whole,sizeof(whole),total);
        snprintf(text,sizeof(text),D_("files", N_("Extracting: %.65s\nFrom: %.65s\nTo: %.65s\nProgress: %s of %s (%u%%)\nFiles: %u of %u   Elapsed: %llu s\n%s")),
            file,from,to,done,whole,percent,files,total_files,(unsigned long long)seconds,left);
        snprintf(animated,sizeof(animated),"\n\n%.*s",(int)sizeof(animated)-3,text);
        du_progress(ui,id,title,animated,percent,100);
    }
    if (du_dialog_id(ui)!=id) return;
    ui->dialog.on_draw=fm_progress_animation;
    du_invalidate(ui,ui->dialog.box);
}
/* Explorer wording for errno values (Files and the desktop folder share it). */
static inline const char *fm_error_reason(int error)
{
    switch (error < 0 ? -error : error) {
    case EEXIST: return D_("files", N_("A file or folder with the name you specified already exists.\nSpecify a different name."));
    case EINVAL: return D_("files", N_("The name or destination is not valid. A file name cannot\ncontain any of the following characters: \\ / : * ? \" < > |"));
    case ENOENT: return D_("files", N_("The file or folder cannot be found. It may have been moved or deleted."));
    case EROFS: return D_("files", N_("The disk is read-only or write-protected."));
    case ENOSPC: return D_("files", N_("There is not enough free disk space."));
    case EACCES: case EPERM: return D_("files", N_("Access is denied. The file may be read-only."));
    case ENOTEMPTY: return D_("files", N_("The folder is not empty."));
    case EBUSY: return D_("files", N_("The file or folder is in use."));
    case ENAMETOOLONG: return D_("files", N_("The name is too long."));
    case EILSEQ: return D_("files", N_("The file name contains an invalid or unsupported character."));
    case EPIPE: case ENOSYS: return D_("files", N_("The file operation service is unavailable. Please try again."));
    case ENOTDIR: return D_("files", N_("The path does not name a folder."));
    case EISDIR: return D_("files", N_("A folder has that name."));
    case EIO: return D_("files", N_("A disk error occurred (I/O error)."));
    case ENOMEM: return D_("files", N_("There is not enough memory."));
    case EMFILE: case ENFILE: return D_("files", N_("Too many files are open."));
    case ENOEXEC: return D_("files", N_("The file is not a CiukiOS program."));
    case EXDEV: return D_("files", N_("The destination is on another disk."));
    /* fx-deskbasics: the desktop's captured item changed after the user acted
     * (apps/desktop/file_item.h; newlib has no ESTALE, the shell uses 116). */
    case 116: return D_("files", N_("The file or folder has changed since it was selected.\nPress F5 to refresh the view and try again."));
    default: return D_("files", N_("The operation failed."));
    }
}
/* 0 shown; DU_DIALOG_REFUSED (fx-nestdlg round 2): the owner's stack is full,
 * the caller answers Cancel. The same for fm_replace_dialog. */
static inline int fm_retry_dialog(struct du_ui *ui,int id,const struct transfer_view *v)
{
    const char *buttons[]={D_("files", N_("&Retry")),D_("files", N_("Cancel"))};
    char text[DU_DIALOG_TEXT];
    const char *title=v->kind==FM_COPY ? D_("files", N_("Error Copying File or Folder")) :
        v->kind==FM_MOVE ? D_("files", N_("Error Moving File or Folder")) :
        v->kind==FM_DELETE ? D_("files", N_("Error Deleting File or Folder")) : D_("files", N_("Error Reading File or Folder"));
    snprintf(text,sizeof(text),D_("files", N_("Cannot process '%.120s':\n%s\n\nCorrect the problem and click Retry, or click Cancel to stop the operation.")),
        fm_basename(v->source),fm_error_reason(v->retry_error));
    return du_message(ui,id,title,text,DU_DLG_ICON_ERROR,buttons,2,0,1);
}
/* fx-17: the outcome of a finished copy/move/delete, Windows 98 Explorer
 * style. A failure names the item and the reason; a removed medium names
 * its drive; a move whose originals could not be deleted reports both copies
 * kept (it never says the copy failed). Returns 0 when there is nothing to
 * report (success, or a cancel the progress dialog already showed). */
/* Dialog text is bounded by the dialog buffer; long names are cut on purpose. */
__attribute__((format(printf, 3, 4)))
static inline void fm_report_text(char *out, size_t size, const char *format, ...)
{
    va_list ap; va_start(ap, format); (void)vsnprintf(out, size, format, ap); va_end(ap);
}
static inline int fm_job_report(const struct fm_job *j, char *title, size_t title_size,
                                char *text, size_t size, int *icon)
{
    if (j->state == FM_FAILED) {
        const char *source = j->depth ? j->frames[j->depth - 1].source : j->next ? j->sources[j->next - 1] : j->count ? j->sources[0] : "";
        fm_report_text(title, title_size, "%s", j->kind == FM_COPY ? D_("files", N_("Error Copying File or Folder")) : j->kind == FM_MOVE ? D_("files", N_("Error Moving File or Folder")) :
                 j->kind == FM_DELETE ? D_("files", N_("Error Deleting File or Folder")) : D_("files", N_("Error Reading File or Folder")));
        if (j->subtree) {
            /* Review r1 finding 2: name the item the user selected, not a link met inside it. */
            const char *selected = j->depth ? j->frames[0].source : source;
            fm_report_text(text, size, D_("files", N_("Cannot copy %s: The destination folder is a subfolder of the source folder.")), fm_basename(selected));
            *icon = DU_DLG_ICON_ERROR; return 1;
        }
        char done[96] = "";
        if (j->completed) fm_report_text(done, sizeof(done), D_("files", N_("\n\n%u of %u item(s) were completed before the error.")), j->completed, j->count);
        const char *cleanup = j->kind == FM_DELETE ? "" : j->cleanup_error ? D_("files", N_("\nAn incomplete .ciuki-copy file may remain on the destination.")) :
                     D_("files", N_("\nThe incomplete copy was deleted."));
        if (j->gone)
            fm_report_text(text, size, j->kind == FM_COPY ? D_("files", N_("Cannot copy '%.60s': the disk in drive %c: was removed.%s%s")) :
                     j->kind == FM_MOVE ? D_("files", N_("Cannot move '%.60s': the disk in drive %c: was removed.%s%s")) :
                     j->kind == FM_DELETE ? D_("files", N_("Cannot delete '%.60s': the disk in drive %c: was removed.%s%s")) :
                     D_("files", N_("Cannot read '%.60s': the disk in drive %c: was removed.%s%s")), fm_basename(source), j->gone, done, cleanup);
        else
            fm_report_text(text, size, j->kind == FM_COPY ? D_("files", N_("Cannot copy '%.60s':\n%s%s")) :
                     j->kind == FM_MOVE ? D_("files", N_("Cannot move '%.60s':\n%s%s")) :
                     j->kind == FM_DELETE ? D_("files", N_("Cannot delete '%.60s':\n%s%s")) :
                     D_("files", N_("Cannot read '%.60s':\n%s%s")), fm_basename(source), fm_error_reason(-j->error), done);
        *icon = DU_DLG_ICON_ERROR; return 1;
    }
    if ((j->state == FM_DONE || j->state == FM_CANCELLED) && j->kind == FM_MOVE && (j->kept || j->kept_folders)) {
        char where[FM_PATH], drive[8];
        fm_display_path(where, j->destination);
        fm_report_text(drive, sizeof(drive), "%c:", fm_drive_letter(j->kept_source) ? fm_drive_letter(j->kept_source) : 'C');
        fm_report_text(title, title_size, D_("files", N_("Moving Files")));
        if (j->kept + j->kept_folders == 1)
            fm_report_text(text, size, D_("files", N_("'%.60s' was copied to %.80s, but the original on %s could not be deleted:\n%s\n\nBoth copies are kept.")),
                     fm_basename(j->kept_source), where, drive, fm_error_reason(j->kept_error));
        else
            fm_report_text(text, size, D_("files", N_("'%.60s' and other items were copied to %.60s, but %u original file(s) and %u folder(s) on %s could not be deleted:\n%s\n\nBoth copies are kept.")),
                     fm_basename(j->kept_source), where, j->kept, j->kept_folders, drive, fm_error_reason(j->kept_error));
        *icon = DU_DLG_ICON_WARNING; return 1;
    }
    /* G2: items the Recycle Bin would not take, or that cannot be restored, were left where they are. */
    if (j->state == FM_DONE && j->bin && j->bin->refused_count) {
        fm_report_text(title, title_size, j->bin->mode == RB_RESTORE ? D_("files", N_("Restore")) : D_("files", N_("Delete")));
        if (j->bin->refused_count == 1)
            fm_report_text(text, size, "'%.80s' %s", j->bin->refused_name, rb_refusal_text(j->bin->refused_reason));
        else
            fm_report_text(text, size, D_("files", N_("'%.80s' %s\n\n%u items were skipped in all.")), j->bin->refused_name, rb_refusal_text(j->bin->refused_reason), j->bin->refused_count);
        *icon = DU_DLG_ICON_WARNING; return 1;
    }
    return 0;
}
static inline void fm_dialog_size(char *out, size_t n, uint64_t bytes)
{
    static const char *const units[] = {"KB", "MB", "GB", "TB"};
    if (bytes < 1024) { snprintf(out, n, D_("files", N_("%llu bytes")), (unsigned long long)bytes); return; }
    uint64_t scaled = bytes; unsigned u = 0;
    while (scaled >= 1024 * 1024 && u < 3) { scaled /= 1024; u++; }
    uint64_t hundredths = scaled * 100 / 1024;
    /* fx-w98audit: the regional decimal symbol, as in Properties and Details ("1,50 KB" in Italian). */
    const char *point = localeconv()->decimal_point;
    if (!point || !*point) point = ".";
    if (hundredths < 1000) snprintf(out, n, "%llu%s%02llu %s", (unsigned long long)(hundredths / 100), point, (unsigned long long)(hundredths % 100), units[u]);
    else if (hundredths < 10000) snprintf(out, n, "%llu%s%llu %s", (unsigned long long)(hundredths / 100), point, (unsigned long long)(hundredths % 100 / 10), units[u]);
    else snprintf(out, n, "%llu %s", (unsigned long long)(hundredths / 100), units[u]);
}

static inline void fm_dialog_time(char *out, size_t n, int64_t stamp)
{
    out[0]=0; time_t when=(time_t)stamp; struct tm t;
    /* fx-w98audit: local time (the system zone), as the Details view shows the same file; it was UTC. */
    if (stamp>0 && desk_localtime(&when,&t)) strftime(out,n,"%Y-%m-%d %H:%M",&t);
}
static inline int fm_replace_dialog(struct du_ui *ui, int id, const struct transfer_view *v)
{
    const char *const buttons[]={D_("files", N_("&Yes")),D_("files", N_("Yes to &All")),D_("files", N_("&No")),D_("files", N_("Cancel"))};
    char text[DU_DIALOG_TEXT], a1[48], a2[48], t1[24], t2[24];
    const char *name = fm_basename(v->target);
    if (v->prompt_dir)
        snprintf(text, sizeof(text), D_("files", N_("This folder already contains a folder named '%.120s'.\n\n"
                 "If files in the existing folder have the same names as files in\n"
                 "the folder you are copying, you will be asked before each one\n"
                 "is replaced. Do you still want to copy or move the folder?")), name);
    else {
        fm_dialog_size(a1, sizeof(a1), v->existing.size); fm_dialog_size(a2, sizeof(a2), v->meta.size);
        fm_dialog_time(t1, sizeof(t1), v->existing.modified); fm_dialog_time(t2, sizeof(t2), v->meta.modified);
        snprintf(text, sizeof(text), D_("files", N_("This folder already contains a file named '%.120s'.\n\n"
                 "Would you like to replace the existing file\n\t%s, modified %s\n\nwith this one?\n\t%s, modified %s")),
                 name, a1, t1[0] ? t1 : "-", a2, t2[0] ? t2 : "-");
    }
    return du_message(ui, id, v->prompt_dir ? D_("files", N_("Confirm Folder Replace")) : D_("files", N_("Confirm File Replace")), text,
                      DU_DLG_ICON_QUESTION, buttons, 4, 0, 3);
}
/* A bounded summary cannot name every retained descendant. Both front ends
 * follow it with one warning per original, on acknowledgement, not on a
 * timer that could replace a warning before it has been read. */
static inline void fm_job_report_begin(struct fm_job *j)
{
    j->kept_pending = (j->state == FM_FAILED || j->kept + j->kept_folders > 1) ? j->kept_items : NULL;
}
static inline int fm_job_report_next(struct fm_job *j, char *title, size_t title_size,
                                     char *text, size_t size, int *icon)
{
    struct fm_kept *item = j->kept_pending;
    if (!item) return 0;
    char where[FM_PATH]; fm_display_path(where, j->destination);
    fm_report_text(title, title_size, D_("files", N_("Moving Files")));
    fm_report_text(text, size, D_("files", N_("'%.60s' was copied to %.80s, but the original on %c: could not be deleted:\n%s\n\nBoth copies are kept.")),
        fm_basename(item->source), where, fm_drive_letter(item->source), fm_error_reason(item->error));
    *icon = DU_DLG_ICON_WARNING;
    j->kept_pending = item->next;
    return 1;
}

#endif
