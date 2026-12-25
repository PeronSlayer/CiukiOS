/* Disk Management on the shared toolkit. All disk I/O is worker-owned.
 * SPDX-License-Identifier: MIT */
#include "../../src/shared/device_text.h"
#include "../../sdk/sysroot-overlay/include/ciuki/sizefmt.h"
#include "diskmgmt.h"
#include "sysui.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "l10n.h"
static struct dm_region *selected(struct dm_app *a)
{ return a->selected>=0 && (unsigned)a->selected<a->snapshot.count ? &a->snapshot.region[a->selected] : NULL; }
static void controls(struct dm_app *a)
{
    struct dm_region *r=selected(a);
    int locked=a->busy || !a->host.administrator || a->editing;
    du_get(a->ui,DMV_NEW)->disabled=locked || !r || !r->free;
    du_get(a->ui,DMV_FORMAT)->disabled=locked || !r || r->free || r->container || r->system || r->active || r->mounted;
    du_get(a->ui,DMV_DELETE)->disabled=locked || !r || r->free || r->system || r->active;
    /* fx-diskresize: Resize/Move on a FAT16/FAT32 partition, the system
     * volume included (it is resized at the next start). */
    du_get(a->ui,DMV_RESIZE)->disabled=locked || !r || r->free || r->container || r->unformatted ||
        (r->filesystem!=16 && r->filesystem!=32);
    du_get(a->ui,DMV_REFRESH)->disabled=a->busy || a->editing;
    du_get(a->ui,DMV_LIST)->disabled=a->busy || a->editing;
    for(int id=DMV_SIZE;id<=DMV_CANCEL;id++) du_get(a->ui,id)->hidden=!a->editing;
    du_get(a->ui,DMV_HINT)->hidden=!a->editing;
    du_get(a->ui,DMV_BEFORE)->hidden=!a->editing || a->pending.op!=DM_RESIZE;
    du_get(a->ui,DMV_SIZE)->box.x=a->editing && a->pending.op==DM_RESIZE ? 124 : 12;
    if (a->editing && a->pending.op==DM_RESIZE) {
        for(int id=DMV_PRIMARY;id<=DMV_LOGICAL;id++) du_get(a->ui,id)->hidden=1;
        du_get(a->ui,DMV_LABEL)->hidden=1; du_get(a->ui,DMV_QUICK)->hidden=1;
        du_get(a->ui,DMV_SIZE)->hidden=0; du_get(a->ui,DMV_SIZE)->disabled=0;
        du_get(a->ui,DMV_BEFORE)->disabled=a->pending.region.system;
        char hint[160];
        snprintf(hint,sizeof(hint),_("Free space before (MB), new size (MB): from %u to %u MB in all."),
                 (a->snapshot.resize.min_sectors+2047u)/2048u,a->snapshot.resize.max_sectors/2048u);
        du_set_text(du_get(a->ui,DMV_HINT),hint);
    } else if (a->editing) {
        int creating=a->pending.op==DM_CREATE;
        for(int id=DMV_SIZE;id<=DMV_LOGICAL;id++) du_get(a->ui,id)->hidden=!creating;
        du_get(a->ui,DMV_LABEL)->hidden=creating; du_get(a->ui,DMV_QUICK)->hidden=creating;
        du_set_text(du_get(a->ui,DMV_HINT),creating ? _("Size (MB):") : _("FAT32 volume label:"));
        du_get(a->ui,DMV_SIZE)->disabled=a->pending.op!=DM_CREATE;
        du_get(a->ui,DMV_PRIMARY)->disabled=a->pending.op!=DM_CREATE || a->pending.region.logical;
        du_get(a->ui,DMV_EXTENDED)->disabled=du_get(a->ui,DMV_PRIMARY)->disabled;
        du_get(a->ui,DMV_LOGICAL)->disabled=a->pending.op!=DM_CREATE || !a->pending.region.logical;
        du_get(a->ui,DMV_LABEL)->disabled=a->pending.op!=DM_FORMAT;
        du_get(a->ui,DMV_QUICK)->disabled=a->pending.op!=DM_FORMAT;
    }
    sysui_text(a->ui,DMV_STATUS,a->message); a->ui->dirty=1;
}
static void rows(struct dm_app *a)
{
    for(unsigned i=0;i<a->snapshot.count;i++) {
        struct dm_region *r=&a->snapshot.region[i]; char (*c)[64]=a->cells[i];
        if(r->free) snprintf(c[0],64,_("Disk %u / free"),r->disk);
        else snprintf(c[0],64,r->logical ? _("Disk %u / logical %u") : _("Disk %u / partition %u"),r->disk,r->number);
        snprintf(c[1],64,"%c%s",r->letter ? r->letter : '-',r->letter ? ":" : "");
        snprintf(c[2],64,"%s",r->free ? (r->logical ? _("Free in extended") : _("Unallocated")) : r->container ? _("Extended") : r->label);
        if (r->unformatted) snprintf(c[3],64,"RAW");
        else if (r->filesystem==7) snprintf(c[3],64,"NTFS");
        else if (r->filesystem) snprintf(c[3],64,"FAT%u",r->filesystem);
        else snprintf(c[3],64,"%s",r->free || r->container ? "-" : _("Unknown"));
        ciuki_format_size(c[4],64,(uint64_t)r->sectors*512u);
        if (r->space_known) ciuki_format_size(c[5],64,(uint64_t)r->available);
        else snprintf(c[5],64,"%s",r->free ? c[4] : C_("disk space", "Unknown"));
        snprintf(c[6],64,"%s",r->system ? (r->active ? _("System, Active") : _("System")) : r->active ? _("Active") : r->free ? _("Free") : r->mounted ? _("Healthy (mounted)") : r->container ? _("Container") : r->unformatted ? _("Unformatted") : _("Unmounted"));
        for(unsigned k=0;k<7;k++) a->items[i].text[k]=c[k];
        a->items[i].selected=(int)i==a->selected;
    }
    struct du_widget *w=du_get(a->ui,DMV_LIST);
    w->items=a->items; w->count=a->snapshot.count; w->active=a->selected>=0 ? (unsigned)a->selected : 0;
    w->selection_active=a->selected>=0; controls(a);
}
static int begin(struct dm_app *a,const struct dm_request *q)
{
    int e=a->host.begin ? a->host.begin(a->host.ctx,q) : -ENOSYS;
    if (!e) {
        a->busy=1; a->running=q->op;
        snprintf(a->message,sizeof(a->message),"%s",q->op==DM_REFRESH || q->op==DM_RESIZE_QUERY ? _("Reading disks...") :
                 q->op==DM_RESIZE ? _("Resizing... This can take several minutes. Do not turn off the computer.") :
                 _("Working... Please wait before closing."));
    }
    else snprintf(a->message,sizeof(a->message),_("Cannot start disk operation (%d)."),e);
    controls(a); return e;
}
void dmv_poll(struct dm_app *a)
{
    if (!a->busy || !a->host.poll) return;
    int e=0,restart=0; char letter=0;
    int done=a->host.poll(a->host.ctx,&a->snapshot,&e,&letter,&restart);
    if (!done) return;
    a->busy=0; a->editing=0;
    if (done<0) e=done;
    enum dm_operation op=a->running;
    const struct dm_resize_answer *ra=&a->snapshot.resize;
    if (op==DM_RESIZE_QUERY && !e && ra->valid) {
        /* fx-diskresize: the limits are known; open the Resize/Move fields. */
        if (a->selected>=(int)a->snapshot.count) a->selected=-1;
        rows(a);
        struct dm_region *r=selected(a);
        if (r && ra->max_sectors>=ra->min_sectors) {
            a->pending=(struct dm_request){.op=DM_RESIZE,.region=*r,.identity=a->snapshot.disk[r->disk].id,
                .sectors=r->sectors,.new_start=r->start};
            a->editing=1;
            char size[32]; snprintf(size,sizeof(size),"%u",r->sectors/2048u);
            du_set_text(du_get(a->ui,DMV_SIZE),size); du_set_text(du_get(a->ui,DMV_BEFORE),"0");
            snprintf(a->message,sizeof(a->message),"%s",r->system ?
                _("C: keeps its start. CiukiOS resizes it the next time it starts.") :
                _("Move the start right with free space before; the data is kept."));
            controls(a);
            return;
        }
    }
    if (e && (op==DM_RESIZE || op==DM_RESIZE_QUERY) && ra->reason[0])
        snprintf(a->message,sizeof(a->message),_("Resize/Move refused (%d): %s."),e,ra->reason);
    else if (e) snprintf(a->message,sizeof(a->message),_("Operation refused or failed (%d). Refresh before retrying."),e);
    else if (op==DM_RESIZE && restart)
        snprintf(a->message,sizeof(a->message),"%s",_("The change is scheduled. CiukiOS resizes the partition the next time it starts: restart to complete it."));
    else if (op==DM_RESIZE)
        snprintf(a->message,sizeof(a->message),"%s",_("Resize/Move complete. The data on the partition is unchanged."));
    else if (letter) snprintf(a->message,sizeof(a->message),_("Format complete. The new drive is %c:."),letter);
    else {
        unsigned pending=DISK_SLOTS;
        for (unsigned d=0;d<DISK_SLOTS;d++) if (a->snapshot.resize_state[d]) pending=d;
        if (pending<DISK_SLOTS && a->snapshot.resize_state[pending]==CIUKI_RESIZE_FAILED)
            snprintf(a->message,sizeof(a->message),_("The resize scheduled on disk %u could not run at the last start (%d). The partition is unchanged."),
                     pending,a->snapshot.resize_error[pending]);
        else if (pending<DISK_SLOTS)
            snprintf(a->message,sizeof(a->message),_("A resize on disk %u is scheduled for the next start."),pending);
        else snprintf(a->message,sizeof(a->message),"%s",a->host.administrator ? _("Ready. Select unallocated space or an unmounted data partition.") : _("Administrator access required. Disk Management is read-only."));
    }
    if (a->selected>=(int)a->snapshot.count) a->selected=-1;
    rows(a);
    if (e || restart || letter || op==DM_RESIZE) sysui_box(a->ui,DMV_RESULT,_("Disk Management"),a->message,e ? DU_DLG_ICON_ERROR : DU_DLG_ICON_INFO);
}
static void paint(struct du_ui *u,void *ctx)
{
    /* upd13b: the graphical view as Windows 2000/XP Disk Management: one row per present disk, a box at the left (disk
     * number, size, model) and a block per partition with a coloured band over its drive, label, size and file system
     * (the list's cells); the legend follows the last disk. One disk drew a 13 px bar above an empty area and the
     * legend 130 px below it (upd13 self-test). Rows share the 138 px view: 44 px each, less with four disks. */
    struct dm_app *a=ctx; struct du_canvas *c=&u->canvas;
    unsigned present=0;
    for(unsigned d=0;d<DISK_SLOTS;d++) present+=a->snapshot.disk[d].present!=0;
    int row=present ? (138-18)/(int)present-4 : 44; if(row>44) row=44;
    int y=278, line=desk_font_line(desk_theme->font_ui)+1, two=row>=2*line+8;
    for(unsigned d=0;d<DISK_SLOTS;d++) {
        const struct disk_entry *disk=&a->snapshot.disk[d];
        if (!disk->present) continue;
        char title[40],cap[32]; ciuki_format_size(cap,sizeof(cap),(uint64_t)disk->id.sectors*512u);
        struct du_rect box={12,y,126,row}; du_fill(c,box,DU_FACE); du_outline(c,box,DU_SHADOW);
        snprintf(title,sizeof(title),_("Disk %u"),d);
        if (two) {
            du_text_fit(c,box.x+6,box.y+3,box.w-10,title,DU_INK);
            du_text_fit(c,box.x+6,box.y+3+line,box.w-10,cap,DU_INK);
            char model[41]; device_text_display(model,sizeof(model),disk->id.model,40);
            if (row>=3*line+6) du_text_fit(c,box.x+6,box.y+3+2*line,box.w-10,model,DU_GRAY);
        } else { char one[72]; snprintf(one,sizeof(one),"%s  %s",title,cap); du_text_fit(c,box.x+6,box.y+(row-line)/2,box.w-10,one,DU_INK); }
        struct du_rect bar={box.x+box.w+4,y,724-box.w-4,row}; du_fill(c,bar,DU_WINDOW); du_outline(c,bar,DU_SHADOW);
        uint64_t capacity=disk->id.sectors;
        for(unsigned i=0;capacity && i<a->snapshot.count;i++) {
            const struct dm_region *r=&a->snapshot.region[i]; if(r->disk!=d || r->container)continue;
            int inner=bar.w-2, x=bar.x+1+(int)((uint64_t)r->start*(uint64_t)inner/capacity),
                end=bar.x+1+(int)(((uint64_t)r->start+r->sectors)*(uint64_t)inner/capacity);
            if (end-x<3) end=x+3;
            struct du_rect b={x,bar.y+1,end-x,bar.h-2};
            uint32_t colour=r->free ? DU_DARK : r->system ? DU_ACCENT : r->logical ? 0x258350u : DU_SELECT;
            du_fill(c,(struct du_rect){b.x,b.y,b.w,5},colour);
            if (r->free) du_fill(c,(struct du_rect){b.x,b.y+5,b.w,b.h-5},desk_mix(DU_DARK,DU_WINDOW,40));
            const char (*cell)[64]=(const char (*)[64])a->cells[i];
            char first[96],second[96];
            if (r->free) snprintf(first,sizeof(first),"%s",cell[2]);
            else if (r->letter) snprintf(first,sizeof(first),"%s (%c:)",r->label[0] ? r->label : _("Local Disk"),r->letter);
            else snprintf(first,sizeof(first),"%s",r->label[0] ? r->label : cell[0]);
            snprintf(second,sizeof(second),r->free ? "%s" : "%s %s",cell[4],cell[3]);
            if (b.w>16) {
                if (two) {
                    du_text_fit(c,b.x+5,b.y+7,b.w-8,first,DU_INK);
                    du_text_fit(c,b.x+5,b.y+7+line,b.w-8,second,DU_INK);
                } else du_text_fit(c,b.x+5,b.y+5+(b.h-5-line)/2,b.w-8,first,DU_INK);
            }
            if (end<bar.x+bar.w-1) du_fill(c,(struct du_rect){end-1,b.y,1,b.h},DU_SHADOW);
            if ((int)i==a->selected) { du_outline(c,b,DU_SELECT); du_outline(c,(struct du_rect){b.x+1,b.y+1,b.w-2,b.h-2},DU_SELECT); }
        }
        y+=row+4;
    }
    if(!a->editing) {
        const char *names[]={_("System"),_("Data"),_("Logical"),_("Unallocated")};
        uint32_t colors[]={DU_ACCENT,DU_SELECT,0x258350u,DU_DARK};
        int ly=y+4>400 ? 400 : y+4;
        for(unsigned i=0;i<4;i++) {
            int x=12+(int)i*155;
            du_fill(c,(struct du_rect){x,ly+2,12,10},colors[i]);du_text(c,x+18,ly,names[i],DU_INK);
        }
    }
}
static void edit(struct dm_app *a,enum dm_operation op)
{
    struct dm_region *r=selected(a); if(!r || !a->host.administrator || a->busy)return;
    a->pending=(struct dm_request){.op=op,.region=*r,.identity=a->snapshot.disk[r->disk].id,
        .kind=r->logical ? PT_LOGICAL : PT_PRIMARY,.sectors=r->sectors,.flags=CIUKI_FORMAT_QUICK};
    a->editing=1;
    char size[32]; snprintf(size,sizeof(size),"%u",(r->sectors+2047u)/2048u);
    du_set_text(du_get(a->ui,DMV_SIZE),size);
    du_set_text(du_get(a->ui,DMV_LABEL),r->label);
    du_get(a->ui,DMV_PRIMARY)->value=!r->logical; du_get(a->ui,DMV_LOGICAL)->value=r->logical; du_get(a->ui,DMV_EXTENDED)->value=0;
    du_get(a->ui,DMV_QUICK)->value=1;
    snprintf(a->message,sizeof(a->message),"%s",op==DM_CREATE ? _("Size in MB (default: all free space). Choose primary or extended/logical.") : _("FAT32 label (up to 11 characters). Clear Quick for a full surface check."));
    controls(a);
}
static void confirm(struct dm_app *a)
{
    char text[440]; const struct dm_request *q=&a->pending;
    if (q->op==DM_RESIZE) {
        snprintf(text,sizeof(text),_("Resize/Move on disk %u: start LBA %u to %u, %u MB to %u MB?\n\n%s\nBack up important files before changing partitions."),
                 q->region.disk,q->region.start,q->new_start,q->region.sectors/2048u,q->sectors/2048u,
                 q->region.system ? _("C: is in use: CiukiOS resizes it the next time it starts, before anything else uses it.") :
                 _("The drive is taken offline while its data is moved; files on it stay as they are."));
        const char *buttons[]={C_("disk action","Resize"),_("Cancel")};
        du_message(a->ui,DMV_CONFIRM,_("Confirm partition operation"),text,DU_DLG_ICON_WARNING,buttons,2,1,1);
        return;
    }
    const char *action=q->op==DM_CREATE ? C_("disk action","Create") : q->op==DM_FORMAT ? C_("disk action","Format") : C_("disk action","Delete");
    snprintf(text,sizeof(text),q->op==DM_CREATE ? _("Create on disk %u, start LBA %u, %u MB?\n\n%s\nBack up important files before changing partitions.") :
        q->op==DM_FORMAT ? _("Format on disk %u, start LBA %u, %u MB?\n\n%s\nBack up important files before changing partitions.") :
        _("Delete on disk %u, start LBA %u, %u MB?\n\n%s\nBack up important files before changing partitions."),
        q->region.disk,q->region.start,(q->op==DM_CREATE ? q->sectors : q->region.sectors)/2048,
        q->op==DM_CREATE ? _("Existing partitions will be preserved. New data partitions still need Format.") : _("ALL data on the selected partition will be lost."));
    const char *buttons[]={action,_("Cancel")};
    du_message(a->ui,DMV_CONFIRM,_("Confirm partition operation"),text,DU_DLG_ICON_WARNING,buttons,2,1,1);
}
void dmv_event(struct du_ui *u,const struct du_event *e,void *ctx)
{
    struct dm_app *a=ctx;
    if (e->type==DU_EV_TICK) { dmv_poll(a); return; }
    if (a->busy) return;
    if (e->type==DU_EV_DIALOG) {
        if(e->id==DMV_CONFIRM && !e->index && a->host.administrator) { a->editing=0; begin(a,&a->pending); }
        return;
    }
    if (e->type==DU_EV_SELECT && e->id==DMV_LIST && !a->editing) { a->selected=e->index; rows(a); return; }
    if (e->type==DU_EV_CHANGE && a->editing) {
        if(e->id==DMV_PRIMARY || e->id==DMV_EXTENDED || e->id==DMV_LOGICAL)
            a->pending.kind=e->id==DMV_PRIMARY ? PT_PRIMARY : e->id==DMV_EXTENDED ? PT_EXTENDED : PT_LOGICAL;
        return;
    }
    if (e->type!=DU_EV_ACTIVATE) return;
    struct du_widget *w=du_get(u,e->id); if(w && (w->disabled || w->hidden))return;
    if(e->id==DMV_REFRESH) { struct dm_request q={.op=DM_REFRESH}; begin(a,&q); }
    if(!a->host.administrator)return;
    if(e->id==DMV_NEW)edit(a,DM_CREATE);
    if(e->id==DMV_FORMAT)edit(a,DM_FORMAT);
    if(e->id==DMV_RESIZE) {
        struct dm_region *r=selected(a); if(!r)return;
        struct dm_request q={.op=DM_RESIZE_QUERY,.region=*r,.identity=a->snapshot.disk[r->disk].id,.sectors=r->sectors,.new_start=r->start};
        begin(a,&q);
    }
    if(e->id==DMV_CANCEL) { a->editing=0; a->message[0]=0; controls(a); }
    if(e->id==DMV_DELETE) {
        struct dm_region *r=selected(a); if(!r)return;
        a->pending=(struct dm_request){.op=DM_DELETE,.region=*r,.identity=a->snapshot.disk[r->disk].id}; confirm(a);
    }
    if(e->id==DMV_PRIMARY || e->id==DMV_EXTENDED || e->id==DMV_LOGICAL) {
        a->pending.kind=e->id==DMV_PRIMARY ? PT_PRIMARY : e->id==DMV_EXTENDED ? PT_EXTENDED : PT_LOGICAL;
        for(int id=DMV_PRIMARY;id<=DMV_LOGICAL;id++) du_get(u,id)->value=id==e->id;
    }
    if(e->id==DMV_APPLY) {
        if(a->pending.op==DM_RESIZE) {
            char *end1,*end2; const char *before=du_get(u,DMV_BEFORE)->text,*size=du_get(u,DMV_SIZE)->text;
            unsigned long gap=strtoul(before,&end1,10),mib=strtoul(size,&end2,10);
            const struct dm_resize_answer *ra=&a->snapshot.resize;
            uint32_t current=a->pending.region.sectors,limit=ra->max_sectors;
            /* The whole remaining space or the current size are exact
             * sector counts; anything else is whole MiB. */
            uint64_t remaining=(uint64_t)gap*2048u<=limit ? limit-(uint64_t)gap*2048u : 0;
            uint32_t sectors=!gap && mib==current/2048u ? current : mib==remaining/2048u ? (uint32_t)remaining : (uint32_t)mib*2048u;
            if (!*before || *before=='-' || *end1 || !*size || *size=='-' || *end2 || !mib || gap>limit/2048u ||
                (a->pending.region.system && gap) || mib>limit/2048u || (uint64_t)gap*2048u+sectors>limit ||
                sectors<ra->min_sectors) {
                sysui_box(u,DMV_RESULT,_("Resize/Move"),_("Enter free space before and a new size within the limits shown."),DU_DLG_ICON_ERROR); return;
            }
            a->pending.new_start=a->pending.region.start+(uint32_t)gap*2048u;
            a->pending.sectors=sectors;
            confirm(a); return;
        }
        if(a->pending.op==DM_CREATE) {
            char *end; const char *text=du_get(u,DMV_SIZE)->text; unsigned long mib=strtoul(text,&end,10);
            uint32_t max=a->pending.region.sectors;
            if (!*text || *text=='-' || *end || !mib || mib>(max+2047u)/2048u ||
                (a->pending.kind!=PT_EXTENDED && mib<33)) {
                sysui_box(u,DMV_RESULT,_("New Partition"),_("Enter a valid size (at least 33 MB for FAT32) within this free region."),DU_DLG_ICON_ERROR); return;
            }
            a->pending.sectors=mib==(max+2047u)/2048u ? max : (uint32_t)mib*2048u;
        } else {
            const char *label=du_get(u,DMV_LABEL)->text;
            if(strlen(label)>11 || strpbrk(label,"*?.,;:/\\|+=<>[]\"")) {
                sysui_box(u,DMV_RESULT,_("Format"),_("Enter a valid FAT volume label of at most 11 characters."),DU_DLG_ICON_ERROR);return;
            }
            snprintf(a->pending.label,sizeof(a->pending.label),"%s",label);
            a->pending.flags=du_get(u,DMV_QUICK)->value ? CIUKI_FORMAT_QUICK : 0;
        }
        confirm(a);
    }
}
void dmv_init(struct dm_app *a,struct du_ui *u,const struct dm_host *h)
{
    memset(a,0,sizeof(*a));a->ui=u;a->host=*h;a->selected=-1;
    u->user=a;u->event=dmv_event;u->paint=paint;
    du_add(u,DU_BUTTON,DMV_NEW,(struct du_rect){12,10,148,26},_("New Partition..."));
    du_add(u,DU_BUTTON,DMV_FORMAT,(struct du_rect){168,10,110,26},_("Format..."));
    du_add(u,DU_BUTTON,DMV_DELETE,(struct du_rect){286,10,158,26},_("Delete Partition..."));
    du_add(u,DU_BUTTON,DMV_RESIZE,(struct du_rect){452,10,150,26},_("Resize/Move..."));
    du_add(u,DU_BUTTON,DMV_REFRESH,(struct du_rect){636,10,100,26},_("Refresh"));
    struct du_widget *w=du_add(u,DU_LISTVIEW,DMV_LIST,(struct du_rect){12,46,724,222},"");w->view=DU_DETAILS;w->column_count=7;
    const struct du_column columns[]={{_("Disk / Partition"),150,0},{_("Drive"),45,0},{_("Label"),144,0},{_("File system"),78,0},{_("Size"),78,1},{_("Free"),78,1},{_("Status"),140,0}};
    memcpy(w->columns,columns,sizeof(columns));
    for(unsigned i=0;i<7;i++){int need=du_text_width(w->columns[i].title)+14;if(w->columns[i].width<need)w->columns[i].width=need;}   /* fx-l10n: room for the sort arrow; English widths unchanged */
    du_add(u,DU_CANVAS,DMV_BAR,(struct du_rect){12,276,724,138},"");
    du_add(u,DU_EDIT,DMV_SIZE,(struct du_rect){12,427,100,24},"");
    du_add(u,DU_RADIO,DMV_PRIMARY,(struct du_rect){124,427,104,24},_("Primary"));
    du_add(u,DU_RADIO,DMV_EXTENDED,(struct du_rect){235,427,110,24},_("Extended"));
    du_add(u,DU_RADIO,DMV_LOGICAL,(struct du_rect){352,427,104,24},_("Logical"));
    du_add(u,DU_EDIT,DMV_LABEL,(struct du_rect){12,427,180,24},"");
    du_add(u,DU_CHECKBOX,DMV_QUICK,(struct du_rect){205,427,160,24},_("Quick format"));
    du_add(u,DU_BUTTON,DMV_APPLY,(struct du_rect){520,465,100,24},_("Apply..."));
    du_add(u,DU_BUTTON,DMV_CANCEL,(struct du_rect){636,465,100,24},_("Cancel"));
    du_add(u,DU_STATUS,DMV_STATUS,(struct du_rect){0,516,DM_WIDTH,44},"");
    du_add(u,DU_LABEL,DMV_HINT,(struct du_rect){12,412,724,14},"");
    du_add(u,DU_EDIT,DMV_BEFORE,(struct du_rect){12,427,100,24},"");
    controls(a);
    struct dm_request q={.op=DM_REFRESH};begin(a,&q);
}
