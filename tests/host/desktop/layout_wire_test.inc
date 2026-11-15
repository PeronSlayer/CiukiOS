/* Production hotkey -> input_state -> desk_queue -> desk_flush. The USER
 * fixture consumes these exact messages through desk_parse/u32_event. */
static void layout_wire_export(const char *path)
{
    row_name="fx-revfix desktop-to-USER locales"; wm_begin(WM_SOFTWARE,1);
    d.sh.cfg.keyboard=d.sh.cfg.keyboard_default=CFG_KEYS_US;
    d.sh.cfg.keyboard_mask=3; d.sh.cfg.layout_switch=CFG_SWITCH_ALT_SHIFT;
    int slots[3];
    for (unsigned k=0;k<3;k++) {
        slots[k]=wm_v3_window(DESK_V3_OVERLAPPED,-1,20+40*(int)k,40,180,100);
        assert(slots[k]>=0);
        struct desk_client *c=&d.clients[slots[k]]; struct ciuki_message identity;
        v3msg(&identity,DESK_V3_WIN32_HWND,8,c->v3_id,c->v3_generation);
        desk_put32(identity.data+16,100+k); desk_put32(identity.data+20,k==2 ? 72 : 71);
        assert(!desk_v3_receive(&d,v3_root,&identity));
    }
    desk_focus(&d,slots[0]); desk_flush(&d,v3_root); fake_sent=0;
    key(0x38,1); key(0x2a,1); key(0x2a,0); key(0x38,0);
    assert(d.sh.cfg.keyboard==CFG_KEYS_IT && d.sh.cfg.keyboard_default==CFG_KEYS_US);
    desk_flush(&d,v3_root);
    FILE *f=fopen(path,"wb"); assert(f);
    for (unsigned k=0;k<3;k++) {
        const struct desk_client *c=&d.clients[slots[k]];
        uint32_t identity[]={c->v3_id,c->v3_generation};
        assert(fwrite(identity,sizeof(identity),1,f)==1);
    }
    unsigned anchors=0,locales[3]={0};
    for (unsigned k=0;k<fake_sent;k++) {
        struct desk_packet p; assert(desk_parse(&fake_messages[k],0,NULL,&p));
        if (p.opcode!=DESK_INPUT_STATE) continue;
        assert(fwrite(&fake_messages[k],sizeof(fake_messages[k]),1,f)==1);
        if (!p.window_id) { anchors++; assert(!(p.flags&DESK_INPUT_THREAD_LAYOUT)); }
        for (unsigned w=0;w<3;w++) if (p.window_id==d.clients[slots[w]].v3_id) {
            assert(p.generation==d.clients[slots[w]].v3_generation && (p.flags&DESK_INPUT_THREAD_LAYOUT));
            assert(p.input_settings[0]==(w==2 ? CFG_KEYS_US : CFG_KEYS_IT));
            assert(p.input_settings[DESK_INPUT_DEFAULT_LAYOUT-1]==CFG_KEYS_US); locales[w]++;
        }
    }
    assert(!fclose(f));
    assert(anchors && locales[0] && !locales[1] && !locales[2]);
    wm_end();
    puts("PASS fx-revfix layout producer: real hotkey, anchor plus one window-scoped update for the selected GUI thread");
}
