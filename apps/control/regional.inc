/* G24: private snapshot, merged into the current settings only on Apply/OK.
 * SPDX-License-Identifier: MIT */
#include "l10n.h"   /* fx-l10n: Display language (the control text domain) */
enum { C_REG_TABS=1800, C_REG_PRESET, C_REG_APPLY, C_REG_OK, C_REG_CANCEL, C_REG_LANGUAGE,
       C_REG_FIELD=1820, C_REG_LABEL=1850, C_REG_NOTE=1880 };   /* fx-gap61 w32r3: 30 fields per block (REG_FIELDS is 26) */
static const char *const regional_labels[REG_FIELDS]={
    N_("Decimal symbol:"),N_("Digit grouping symbol:"),N_("Decimal digits:"),N_("Negative number format:"),
    N_("Grouping size:"),N_("Currency symbol:"),N_("Decimal symbol:"),N_("Digit grouping symbol:"),
    N_("Decimal digits:"),N_("Negative number format:"),N_("Position of currency symbol:"),
    N_("Short date:"),N_("Long date:"),N_("Time format:"),N_("AM symbol:"),N_("PM symbol:"),N_("Measurement system:"),
    /* fx-gap61 w32r3: the values SetLocaleInfo sets. Windows 98 Regional Settings shows the list
     * separator, the negative sign, the leading zeroes and the currency digit grouping; the others
     * (positive sign, first day and week, paper size, year-month picture) have no page and are kept. */
    N_("List separator:"),N_("Display leading zeroes:"),N_("Negative sign symbol:"),N_("Grouping size:"),
    N_("Positive sign symbol:"),N_("First day of week:"),N_("First week of year:"),N_("Paper size:"),N_("Year and month:")
};
/* The rows of the Number and Currency tabs after their contiguous range. */
static const unsigned regional_number_extra[]={REG_NEGSIGN,REG_LZERO,REG_LIST};
static const unsigned regional_currency_extra[]={REG_MON_GROUPING};
static int regional_dirty(struct cp_app *a)
{
    if(a->settings_reload_error || memcmp(&a->regional_edit,&a->cfg.regional,sizeof(a->regional_edit)) || a->regional_language!=a->regional_language_saved) return 1;
    for(unsigned k=0;k<REG_FIELDS;k++) {
        struct du_widget *w=du_get(a->ui,C_REG_FIELD+(int)k);
        if(w && w->kind!=DU_COMBO && strcmp(w->text,a->regional_edit.value[k])) return 1;
    }
    return 0;
}
static void regional_sync(struct cp_app *a)
{
    if(a->page!=CP_REGIONAL) return;
    struct du_widget *w=du_get(a->ui,C_REG_APPLY);
    if(w) { int disabled=a->regional_saving || !a->host.save || !regional_dirty(a);
        if(w->disabled!=disabled) { w->disabled=disabled; du_invalidate_widget(a->ui,w->id); } }
}
static int regional_pull(struct cp_app *a)
{
    struct regional r=a->regional_edit;
    for(unsigned i=0;i<REG_FIELDS;i++) {
        struct du_widget *w=du_get(a->ui,C_REG_FIELD+(int)i);
        if(!w || w->kind==DU_COMBO) continue;   /* the measurement list writes regional_edit on selection */
        if(!reg_valid(i,w->text)) { text(a,C_STATUS,_("Invalid regional format. Check the field and its allowed values.")); du_focus(a->ui,w->id); return 0; }
        reg_copy(r.value[i],w->text);
    }
    if(!reg_consistent(&r)) { text(a,C_STATUS,_("Decimal and grouping symbols must differ.")); return 0; }
    a->regional_edit=r; return 1;
}
/* Format orders: Microsoft LOCALE_INEGNUMBER (0-4), LOCALE_ICURRENCY (0-3) and LOCALE_INEGCURR (0-15),
 * https://learn.microsoft.com/en-us/windows/win32/intl/locale-inegnumber,
 * .../locale-icurrency, .../locale-inegcurr. '$' stands for the currency symbol, '.' for the decimal symbol. */
static const char *const regional_neg_number[5]={"(1.1)","-1.1","- 1.1","1.1-","1.1 -"};
static const char *const regional_pos_money[4]={"$1.1","1.1$","$ 1.1","1.1 $"};
static const char *const regional_neg_money[16]={"($1.1)","-$1.1","$-1.1","$1.1-","(1.1$)","-1.1$","1.1-$","1.1$-",
    "-1.1 $","-$ 1.1","1.1 $-","$ 1.1-","$ -1.1","1.1- $","($ 1.1)","(1.1 $)"};
static unsigned regional_format_count(unsigned field)
{ return field==REG_NEGATIVE ? 5u : field==REG_MON_POSITIVE ? 4u : field==REG_MON_NEGATIVE ? 16u : 0u; }
static struct du_item *regional_format_items(struct cp_app *a,unsigned field)
{
    static char text[2][16][REG_VALUE*2+8]; static struct du_item items[2][16];
    unsigned slot=field==REG_NEGATIVE ? 0u : field==REG_MON_POSITIVE ? 0u : 1u, count=regional_format_count(field);
    const char *const *templates=field==REG_NEGATIVE ? regional_neg_number : field==REG_MON_POSITIVE ? regional_pos_money : regional_neg_money;
    const char *symbol=a->regional_edit.value[REG_SYMBOL];
    const char *decimal=a->regional_edit.value[field==REG_NEGATIVE ? REG_DECIMAL : REG_MON_DECIMAL];
    for(unsigned k=0;k<count;k++) {
        char *out=text[slot][k]; size_t n=0, room=sizeof(text[slot][k]);
        for(const char *t=templates[k];*t && n+1<room;t++) {
            const char *part=*t=='$' ? symbol : *t=='.' ? decimal : NULL;
            if(part) { size_t m=strlen(part); if(n+m>=room) break; memcpy(out+n,part,m); n+=m; }
            else out[n++]=*t;
        }
        out[n]=0; items[slot][k]=(struct du_item){.text={out}};
    }
    return items[slot];
}
/* Stored pictures stay private. Choices show the same fixed example date/time
 * in the selected region, not the host process locale (22 November 2001, 13:05:09). */
/* The pictures are shared with KERNEL32's EnumDateFormats/EnumTimeFormats
 * (regional_model.h reg_pictures_table), as Windows fills this page from them. */
static int regional_picture_slot(unsigned field)
{ return field==REG_DATE ? 0 : field==REG_LONG_DATE ? 1 : field==REG_TIME ? 2 : -1; }
static void regional_example(const struct regional *r,const char *picture,char *out,size_t cap)
{
    size_t used=0; int quote=0;
    while(*picture && used+1<cap) {
        char token=*picture++; unsigned n=1;
        if(token=='\'') { if(*picture=='\'') picture++; else { quote=!quote; continue; } }
        else if(!quote) while(*picture==token) { picture++; n++; }
        const char *part=NULL; char number[16];
        if(!quote) switch(token) {
        case 'd': part=n<3 ? "22" : n==3 ? (r->italian ? "gio" : "Thu") : (r->italian ? "giovedì" : "Thursday"); break; /* l10n-ignore: region sample */
        case 'M': part=n<3 ? "11" : n==3 ? (r->italian ? "nov" : "Nov") : (r->italian ? "novembre" : "November"); break; /* l10n-ignore: region sample */
        case 'y': part=n==1 ? "1" : n==2 ? "01" : "2001"; break;
        case 'H': part="13"; break;
        case 'h': part=n<2 ? "1" : "01"; break;
        case 'm': part=n<2 ? "5" : "05"; break;
        case 's': part=n<2 ? "9" : "09"; break;
        case 't': part=r->value[REG_PM]; if(n==1) { number[0]=*part;number[1]=0;part=number; } break;
        }
        if(part) { size_t bytes=strlen(part); if(bytes>=cap-used) break; memcpy(out+used,part,bytes);used+=bytes; }
        else while(n-- && used+1<cap) out[used++]=token;
    }
    out[used]=0;
}
static void regional_picture_build(struct cp_app *a,unsigned field,int y)
{
    int slot=regional_picture_slot(field); unsigned n=0,selected=0;
    const char *current=a->regional_edit.value[field];
    while(reg_pictures_table()[slot][n]) {
        const char *picture=reg_pictures_table()[slot][n];
        reg_copy(a->regional_picture_values[slot][n],picture);
        regional_example(&a->regional_edit,picture,a->regional_picture_text[slot][n],sizeof(a->regional_picture_text[slot][n]));
        a->regional_pictures[slot][n]=(struct du_item){.text={a->regional_picture_text[slot][n]}};
        if(!strcmp(current,picture)) { selected=n; } n++;
    }
    const char *extra[]={a->cfg.regional.value[field],current};
    for(unsigned k=0;k<2;k++) {
        unsigned at=0;while(at<n && strcmp(a->regional_picture_values[slot][at],extra[k])) at++;
        if(at==n) {
            reg_copy(a->regional_picture_values[slot][n],extra[k]);
            regional_example(&a->regional_edit,extra[k],a->regional_picture_text[slot][n],sizeof(a->regional_picture_text[slot][n]));
            a->regional_pictures[slot][n]=(struct du_item){.text={a->regional_picture_text[slot][n]}};n++;
        }
        if(!strcmp(extra[k],current)) { selected=at; }
    }
    struct du_widget *w=du_get(a->ui,C_REG_FIELD+(int)field);
    if(!w) w=add(a,DU_COMBO,C_REG_FIELD+(int)field,280,y,232,24,"");
    du_combo_set(w,a->regional_pictures[slot],n,selected);
}
static void regional_build(struct cp_app *a)
{
    const char *const tabs[]={_("Region"),_("Number"),_("Currency"),_("Time"),_("Date")};
    for(unsigned i=0;i<5;i++) a->regional_tabs[i].text[0]=tabs[i];
    struct du_widget *w=du_get(a->ui,C_TABS);
    w->id=C_REG_TABS; w->items=a->regional_tabs; w->count=5; w->active=a->regional_tab;
    /* fx-w98ui (design language, "Command row"): OK, Cancel, Apply from left to right, as on
     * Display Properties; Regional Settings used to put Apply between OK and Cancel. */
    w=du_get(a->ui,C_CLOSE); w->id=C_REG_CANCEL; du_set_text(w,_("Cancel")); w->box.x=CP_WIDTH-184;
    add(a,DU_BUTTON,C_REG_OK,CP_WIDTH-272,CP_HEIGHT-34,80,24,"OK")->def=1;
    add(a,DU_BUTTON,C_REG_APPLY,CP_WIDTH-96,CP_HEIGHT-34,88,24,_("Apply"));
    /* fx-resize: the command row stays in the bottom right corner with Cancel (C_CLOSE's anchors). */
    du_anchor(a->ui,C_REG_OK,DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM); du_anchor(a->ui,C_REG_APPLY,DU_ANCHOR_RIGHT|DU_ANCHOR_BOTTOM);
    if(!a->regional_tab) {
        add(a,DU_LABEL,C_REG_NOTE,24,48,500,18,_("Select a region to reset all formats to its defaults."));
        a->regional_presets[0].text[0]=_("English (United States)");
        a->regional_presets[1].text[0]=_("Italian (Italy)");
        w=add(a,DU_LISTVIEW,C_REG_PRESET,24,80,500,76,"");
        w->items=a->regional_presets; w->count=2; w->active=(unsigned)a->regional_edit.italian;
        w->column_count=1; w->columns[0]=(struct du_column){_("Region"),470,0}; w->view=DU_DETAILS;
        /* fx-l10n: Windows XP "Language used in menus and dialogs": the
         * user's UI language, applied at the next logon. Each language is
         * named in its own language, as Windows lists them. */
        add(a,DU_LABEL,C_REG_NOTE+1,24,170,254,18,_("Display language:"));
        a->regional_languages[CIUKI_LANG_EN].text[0]="English"; /* l10n-ignore: language names are shown in their own language */
        a->regional_languages[CIUKI_LANG_IT].text[0]="Italiano"; /* l10n-ignore: language names are shown in their own language */
        w=add(a,DU_COMBO,C_REG_LANGUAGE,292,166,220,24,"");
        w->items=a->regional_languages; w->count=CIUKI_LANG_COUNT; w->value=a->regional_language;
        add(a,DU_LABEL,C_REG_NOTE+2,24,196,500,18,_("Takes effect the next time you log on. Keyboard layout is set separately."));
        add(a,DU_LABEL,C_REG_LABEL+REG_MEASURE,24,222,254,18,_(regional_labels[REG_MEASURE]));
        /* fx-cpfunc (reference fx-w98ui): a choice between named systems, not a 0/1 field. */
        a->regional_measures[0].text[0]=_("Metric"); a->regional_measures[1].text[0]=_("U.S.");
        w=add(a,DU_COMBO,C_REG_FIELD+REG_MEASURE,292,218,220,24,"");
        du_combo_set(w,a->regional_measures,2,!strcmp(a->regional_edit.value[REG_MEASURE],"1"));
    } else {
        unsigned first=a->regional_tab==1?REG_DECIMAL:a->regional_tab==2?REG_SYMBOL:a->regional_tab==3?REG_TIME:REG_DATE;
        unsigned end=a->regional_tab==1?REG_SYMBOL:a->regional_tab==2?REG_DATE:a->regional_tab==3?REG_MEASURE:REG_TIME;
        unsigned rows[12],row_count=0;
        for(unsigned i=first;i<end;i++) rows[row_count++]=i;
        if(a->regional_tab==1) for(unsigned k=0;k<sizeof(regional_number_extra)/sizeof(*regional_number_extra);k++) rows[row_count++]=regional_number_extra[k];
        if(a->regional_tab==2) for(unsigned k=0;k<sizeof(regional_currency_extra)/sizeof(*regional_currency_extra);k++) rows[row_count++]=regional_currency_extra[k];
        int y=48;
        for(unsigned r=0;r<row_count;r++,y+=34) {
            unsigned i=rows[r];
            add(a,DU_LABEL,C_REG_LABEL+(int)i,24,y+4,250,18,_(regional_labels[i]));
            unsigned count=regional_format_count(i);
            if(regional_picture_slot(i)>=0) regional_picture_build(a,i,y);
            else if(i==REG_LZERO) {
                /* Windows 98: "Display leading zeroes", 0.7 or .7 (LOCALE_ILZERO 1 or 0). */
                static struct du_item zeroes[2]={{.text={".7"}},{.text={"0.7"}}};
                struct du_widget *f=add(a,DU_COMBO,C_REG_FIELD+(int)i,280,y,232,24,"");
                du_combo_set(f,zeroes,2,a->regional_edit.value[i][0]=='0' ? 0u : 1u);
            } else if(i==REG_DIGITS || i==REG_MON_DIGITS || i==REG_GROUPING || i==REG_MON_GROUPING) {
                for(unsigned k=0;k<10;k++) {
                    snprintf(a->regional_number_text[k],sizeof(a->regional_number_text[k]),"%u",k);
                    a->regional_numbers[k]=(struct du_item){.text={a->regional_number_text[k]}};
                    a->regional_groups[k]=(struct du_item){.text={k ? a->regional_number_text[k] : _("None")}};
                }
                struct du_widget *f=add(a,DU_COMBO,C_REG_FIELD+(int)i,280,y,232,24,"");
                du_combo_set(f,i==REG_GROUPING || i==REG_MON_GROUPING ? a->regional_groups : a->regional_numbers,10,(unsigned)atoi(a->regional_edit.value[i]));
            } else if(count) {
                /* fx-cpfunc: a format order is chosen from examples drawn with the current symbols, as
                 * Windows 98 Regional Settings does (it was an edit field taking 0-4 / 0-3 / 0-15 with an
                 * encoding table below it). */
                struct du_item *items=regional_format_items(a,i);
                int value=atoi(a->regional_edit.value[i]); if(value<0 || (unsigned)value>=count) value=0;
                struct du_widget *f=add(a,DU_COMBO,C_REG_FIELD+(int)i,280,y,232,24,""); du_combo_set(f,items,count,(unsigned)value);
            } else add(a,DU_EDIT,C_REG_FIELD+(int)i,280,y,232,22,a->regional_edit.value[i]);
        }
        if(a->regional_tab>=3) add(a,DU_LABEL,C_REG_NOTE,24,222,510,38,_("Choose how the example date or time should appear."));
    }
}
static void regional_save(struct cp_app *a,int accept)
{
    if(!regional_pull(a)) return;
    if(!regional_dirty(a)) { if(accept) a->quit=1; return; }
    if(a->settings_reload_error && !memcmp(&a->regional_edit,&a->cfg.regional,sizeof(a->regional_edit)) &&
        a->regional_language==a->regional_language_saved) {
        cp_settings_reload_result(a,!a->host.apply || a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0));
        text(a,C_STATUS,a->settings_reload_error ? _("Settings saved. Choose Apply to retry updating the desktop.") : _("Settings saved and applied."));
        regional_sync(a); if(!a->settings_reload_error && accept) a->quit=1; return;
    }
    static struct ciuki_settings current; static char out[CFG_TEXT_MAX];
    if (load_for_save(a,&current)) return;
    if(a->regional_edit.italian!=a->cfg.regional.italian) current.regional.italian=a->regional_edit.italian;
    for(unsigned k=0;k<REG_FIELDS;k++) if(strcmp(a->regional_edit.value[k],a->cfg.regional.value[k]))
        reg_copy(current.regional.value[k],a->regional_edit.value[k]);
    if(!reg_consistent(&current.regional)) {
        if(a->host.settings_end) a->host.settings_end(a->host.ctx);
        text(a,C_STATUS,_("Decimal and grouping symbols must differ.")); return;
    }
    /* fx-l10n: write ui_language only when the user changed it, so the
     * machine default (Setup) keeps applying to everyone who never chose. */
    if(a->regional_language!=a->regional_language_saved &&
       cim_cfg_store(current.extra,sizeof(current.extra),a->regional_language==CIUKI_LANG_IT ? "it" : "en")) {
        if(a->host.settings_end) a->host.settings_end(a->host.ctx);
        text(a,C_STATUS,_("Regional settings could not be saved.")); return;
    }
    size_t n=cfg_format(&current,out,sizeof(out));
    if(save_settings(a,out,n)) { text(a,C_STATUS,_("Regional settings could not be saved.")); return; }
    a->cfg_loaded=1;
    a->regional_pending=current.regional;
    a->regional_accept=accept;
    a->regional_saving=a->host.save_async;
    if(a->host.apply) a->host.apply(a->host.ctx,DESK_SETTINGS_RELOAD,0,0);
    if(!a->regional_saving) { a->regional_language_saved=a->regional_language; a->cfg.regional=a->regional_edit=a->regional_pending; a->regional_accept=0; if(accept) a->quit=1; }
    text(a,C_STATUS,a->regional_saving?_("Saving regional settings..."):_("Regional settings saved."));
}
static int regional_event(struct cp_app *a,const struct du_event *e)
{
    if(a->page!=CP_REGIONAL) return 0;
    if(a->regional_saving && e->type!=DU_EV_TICK) {
        if((e->type==DU_EV_ACTIVATE && e->id==C_REG_CANCEL) || (e->type==DU_EV_KEY && e->key==DU_KEY_ESC)) cp_close(a);
        return 1;
    }
    if(e->type==DU_EV_KEY && e->key==DU_KEY_ENTER) { regional_save(a,1); return 1; }
    if(e->type==DU_EV_ACTIVATE && e->id==C_REG_CANCEL) { cp_close(a); return 1; }
    if(e->type==DU_EV_ACTIVATE && (e->id==C_REG_APPLY||e->id==C_REG_OK)) { regional_save(a,e->id==C_REG_OK); return 1; }
    if(e->type==DU_EV_SELECT && e->id==C_REG_TABS && e->index>=0 && e->index<5) {
        if(regional_pull(a)) { a->regional_tab=(unsigned)e->index; build(a); } return 1;
    }
    if(e->type==DU_EV_CHANGE && (e->id==C_REG_FIELD+REG_AM || e->id==C_REG_FIELD+REG_PM)) {
        struct du_widget *w=du_get(a->ui,e->id); unsigned field=(unsigned)(e->id-C_REG_FIELD);
        if(w && reg_valid(field,w->text)) {
            reg_copy(a->regional_edit.value[field],w->text); regional_picture_build(a,REG_TIME,48);
            du_invalidate_widget(a->ui,C_REG_FIELD+REG_TIME);
        }
        return 1;
    }
    if(e->type==DU_EV_SELECT && e->id==C_REG_LANGUAGE && e->index>=0 && e->index<CIUKI_LANG_COUNT) {
        a->regional_language=e->index; return 1;
    }
    if(e->type==DU_EV_SELECT && e->id>=C_REG_FIELD && e->id<C_REG_FIELD+REG_FIELDS) {
        unsigned field=(unsigned)(e->id-C_REG_FIELD); int slot=regional_picture_slot(field);
        struct du_widget *w=du_get(a->ui,e->id);
        if(!w || w->kind!=DU_COMBO || e->index<0 || (unsigned)e->index>=w->count) return 1;
        if(slot>=0) {
            reg_copy(a->regional_edit.value[field],a->regional_picture_values[slot][e->index]);
        } else { char v[4]; snprintf(v,sizeof(v),"%u",(unsigned)e->index); reg_copy(a->regional_edit.value[field],v); }
        return 1;
    }
    if(e->type==DU_EV_SELECT && e->id==C_REG_PRESET && e->index>=0 && e->index<2) {
        reg_defaults(&a->regional_edit,e->index); build(a); return 1;
    }
    return 0;
}
