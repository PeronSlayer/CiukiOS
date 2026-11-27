/* SPDX-License-Identifier: MIT */
#include "../../../../apps/libdeskui/deskui.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
void ciuki_layout_audit(const struct du_widget *,unsigned,struct du_rect);
static unsigned overlaps, bounds, labels, lines, columns;
void ciuki_text_audit(const char *kind,const char *text,size_t chars,int x,int y,int w,int h,int cx,int cy,int cw,int ch)
{
    (void)text;(void)chars;(void)x;(void)y;(void)w;(void)h;(void)cx;(void)cy;(void)cw;(void)ch;
    if(!strcmp(kind,"layout:overlap"))overlaps++;
    if(!strcmp(kind,"layout:bounds"))bounds++;
    if(!strcmp(kind,"layout:label"))labels++;
    if(!strcmp(kind,"layout:lines"))lines++;
    if(!strcmp(kind,"layout:column"))columns++;
}
static struct du_widget widgets[4];
static void audit(unsigned n) {ciuki_layout_audit(widgets,n,(struct du_rect){0,0,560,436});}
void overlap_fixture(void)
{
    widgets[0]=(struct du_widget){.kind=DU_BUTTON,.id=1,.box={8,324,200,24}};
    widgets[1]=(struct du_widget){.kind=DU_LABEL,.id=2,.box={8,336,500,18}};
    du_set_text(&widgets[1],"The original note overlaps the network password button.");
    audit(2);assert(overlaps==1);
    widgets[1].box.y=352;audit(2);assert(overlaps==1);
    widgets[0]=(struct du_widget){.kind=DU_GROUP,.box={8,8,500,100}};
    widgets[1].box=(struct du_rect){16,32,400,18};audit(2);assert(overlaps==1);
    widgets[1].box.x=490;audit(2);assert(overlaps==2 && bounds==1);
    widgets[1].hidden=1;audit(2);assert(overlaps==2 && bounds==1);
    widgets[0]=(struct du_widget){.kind=DU_LABEL,.box={8,8,20,16}};du_set_text(widgets,"An English label is too wide too.");
    audit(1);assert(labels==1);
    widgets[0].box.h=2*(desk_font_line(desk_theme->font_ui)+1);audit(1);assert(lines==1);
    static struct du_item items[]={{.text={"WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW","Administrator"}}};
    widgets[0]=(struct du_widget){.kind=DU_LISTVIEW,.box={8,8,200,100},.items=items,.count=1,.column_count=2,
        .columns={{"Name",90,0},{"Type",100,0}}};
    audit(1);assert(columns==1 || columns==2);
    unsigned before=columns;widgets[0].columns[0].width=500;audit(1);assert(columns>before); /* viewport still clips */
    puts("PASS overlap gate: sibling intersection, real containment, hidden controls, bounds, labels, lines, fixture columns and viewport");
}
