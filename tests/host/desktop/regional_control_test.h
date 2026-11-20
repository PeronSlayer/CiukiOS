/* G24 production Control Panel and settings parser. SPDX-License-Identifier: MIT */
static void regional_select(int id,int index)
{ struct du_event e={.type=DU_EV_SELECT,.id=id,.index=index}; u.event(&u,&e,u.user); }
static void regional_page(void)
{
    static struct ciuki_settings settings;
    cfg_defaults(&settings); strcpy(settings.extra,"future_key=kept\n");
    saved_n=cfg_format(&settings,saved,sizeof(saved));
    assert(saved_n && cp_page_index("regional")==CP_REGIONAL);
    attach(CP_REGIONAL);
    assert(!a.regional_edit.italian && du_get(&u,1800)->count==5);
    unsigned before=saves;
    regional_select(1801,1); assert(a.regional_edit.italian && saves==before);
    for(int tab=0;tab<5;tab++) {
        regional_select(1800,tab); du_render(&u);
        for(unsigned i=0;i<REG_FIELDS;i++) {
            struct du_widget *w=du_get(&u,1820+(int)i);
            if(w) assert(w->box.x>=24 && w->box.y>=44 && w->box.x+w->box.w<=CP_WIDTH-24 && w->box.y+w->box.h<CP_HEIGHT-64);
        }
    }
    /* fx-cpfunc: the measurement system is a drop-down list of named systems (it was a "0=metric,
     * 1=US" edit field); the selection stages until Apply like every other field. */
    regional_select(1800,0);
    { struct du_widget *m=du_get(&u,1820+REG_MEASURE); assert(m && m->kind==DU_COMBO && m->count==2 && !strchr(du_get(&u,1850+REG_MEASURE)->text,'=')); }
    regional_select(1820+REG_MEASURE,1); assert(!strcmp(a.regional_edit.value[REG_MEASURE],"1") && saves==before);
    /* Format orders are drop-down lists of examples (Win98 Regional Settings), not 0-4/0-3/0-15 fields. */
    regional_select(1800,2);
    { struct du_widget *pos=du_get(&u,1820+REG_MON_POSITIVE),*neg=du_get(&u,1820+REG_MON_NEGATIVE);
      assert(pos && neg && pos->kind==DU_COMBO && neg->kind==DU_COMBO && pos->count==4 && neg->count==16);
      assert(strstr(neg->items[0].text[0],a.regional_edit.value[REG_SYMBOL])); }
    /* fx-gap61 w32r3: the currency digit grouping is its own drop-down (SetLocaleInfo SMONGROUPING). */
    { struct du_widget *g=du_get(&u,1820+REG_MON_GROUPING); assert(g && g->kind==DU_COMBO && g->count==10); }
    regional_select(1820+REG_MON_GROUPING,2); assert(!strcmp(a.regional_edit.value[REG_MON_GROUPING],"2") && saves==before);
    regional_select(1800,1);
    { struct du_widget *neg=du_get(&u,1820+REG_NEGATIVE); assert(neg && neg->kind==DU_COMBO && neg->count==5); }
    regional_select(1820+REG_NEGATIVE,3); assert(!strcmp(a.regional_edit.value[REG_NEGATIVE],"3") && saves==before);
    regional_select(1800,1); regional_select(1820+REG_DIGITS,3);
    /* fx-gap61 w32r3: the negative sign, the leading zeroes and the list separator (Windows 98 Number page). */
    { struct du_widget *l=du_get(&u,1820+REG_LIST),*n=du_get(&u,1820+REG_NEGSIGN),*z=du_get(&u,1820+REG_LZERO);
      assert(l && l->kind==DU_EDIT && n && n->kind==DU_EDIT && z && z->kind==DU_COMBO && z->count==2 && !strcmp(z->items[0].text[0],".7"));
      du_set_text(l,"|"); du_set_text(n,"~"); regional_select(1820+REG_LZERO,0); assert(!strcmp(a.regional_edit.value[REG_LZERO],"0")); }
    du_set_text(du_get(&u,1820+REG_DECIMAL),".");
    at_click_widget(&u,1802); assert(saves==before && strstr(du_get(&u,3)->text,"must differ"));
    du_set_text(du_get(&u,1820+REG_DECIMAL),",");
    du_set_text(du_get(&u,1820+REG_THOUSAND)," ");
    /* An unrelated edit after the panel opened must survive Apply. */
    settings.mouse_speed=9; settings.mouse_swap=1; settings.pointer_scheme=2; settings.repeat_delay=3; saved_n=cfg_format(&settings,saved,sizeof(saved));
    at_click_widget(&u,1802); assert(saves==before+1 && !a.quit);
    cfg_defaults(&settings); assert(!cfg_parse(&settings,saved,saved_n));
    assert(settings.regional.italian && !strcmp(settings.regional.value[REG_DIGITS],"3") && !strcmp(settings.regional.value[REG_MEASURE],"1") && !strcmp(settings.regional.value[REG_NEGATIVE],"3"));
    assert(!strcmp(settings.regional.value[REG_LIST],"|") && !strcmp(settings.regional.value[REG_NEGSIGN],"~") &&
           !strcmp(settings.regional.value[REG_LZERO],"0") && !strcmp(settings.regional.value[REG_MON_GROUPING],"2"));
    assert(!strcmp(settings.regional.value[REG_YEARMONTH],"MMMM yyyy") && !strcmp(settings.regional.value[REG_PAPER],"9"));   /* the unseen fields keep the Italian defaults */
    assert(settings.mouse_swap==1 && settings.pointer_scheme==2 && settings.repeat_delay==3);
    assert(!strcmp(settings.regional.value[REG_THOUSAND]," ") && settings.mouse_speed==9 && strstr(settings.extra,"future_key=kept"));
    regional_select(1800,4); regional_select(1820+REG_DATE,4);
    regional_select(1800,3); regional_select(1820+REG_TIME,4);
    at_click_widget(&u,1804); assert(a.quit && saves==before+1); cp_detach(&a);
    attach(CP_REGIONAL); assert(!strcmp(a.regional_edit.value[REG_DATE],"dd/MM/yyyy"));
    regional_select(1800,4); before=saves;
    assert(du_get(&u,1820+REG_DATE)->kind==DU_COMBO);
    regional_select(1820+REG_DATE,-1); assert(saves==before && !a.quit);
    regional_select(1820+REG_DATE,4); save_error=1;
    at_click_widget(&u,1803); assert(!a.quit && !a.regional_saving && saves==before);
    save_error=0; a.host.save_async=1; at_click_widget(&u,1803);
    assert(a.regional_saving && !a.quit && a.regional_accept);
    cp_open(&a,CP_HOME); assert(a.page==CP_REGIONAL); assert(!cp_close(&a));
    cp_settings_saved(&a,EROFS); assert(!a.quit && !a.regional_saving && !a.regional_accept);
    du_dialog_close(&u); at_click_widget(&u,1803);
    cp_settings_saved(&a,0); assert(a.quit); cp_detach(&a);
    attach(CP_REGIONAL); assert(!strcmp(a.regional_edit.value[REG_DATE],"yyyy-MM-dd")); cp_detach(&a);
    /* Parser: bad keys, malformed pictures, control bytes and conflicting
     * symbols retain safe values; unknown keys survive a round trip. */
    cfg_defaults(&settings);
    const char *bad="regional_locale=it_IT\nregional_digits=99\nregional_date=yyyy-%x\nregional_time=HH:mm 'bad\nregional_currency=bad\001\nregional_decimal=.\nregional_thousand=.\n";
    assert(cfg_parse(&settings,bad,strlen(bad))==4);
    assert(reg_consistent(&settings.regional) && !strcmp(settings.regional.value[REG_DIGITS],"2"));
    assert(!settings.regional.value[REG_THOUSAND][0]);
    /* fx-l10n: Display language. Apply without touching it writes no
     * ui_language line (the machine default keeps applying); choosing
     * Italiano stores the user's own choice in the session's desktop.cfg. */
    cfg_defaults(&settings); saved_n=cfg_format(&settings,saved,sizeof(saved)); save_error=0;
    attach(CP_REGIONAL); a.host.save_async=0;
    assert(du_get(&u,1805) && du_get(&u,1805)->kind==DU_COMBO && du_get(&u,1805)->count==2);
    at_click_widget(&u,1802); assert(!strstr(saved,"ui_language="));
    regional_select(1805,1); at_click_widget(&u,1802); assert(strstr(saved,"ui_language=it\n"));
    regional_select(1805,0); at_click_widget(&u,1803); assert(strstr(saved,"ui_language=en\n") && !strstr(saved,"ui_language=it"));
    cp_detach(&a);
    puts("PASS G24 Regional Settings: defaults, edits, merge, Apply/Cancel/OK, failures, validation, round trip");
    puts("PASS fx-l10n Display language: per-user ui_language only when chosen");
}
