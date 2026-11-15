/* Read exact production desktop packets, rather than fabricating a state
 * packet here. Transport fixtures may give the two ends different wire IDs. */
static void desktop_thread_locales(void)
{
  const char *path=getenv("CIUKI_LAYOUT_WIRE_PATH"); if (!path) return;
  FILE *f=fopen(path,"rb"); CHECK(f);
  struct u32_thread *t=u32_thread(),*other=u32_thread_for(8181);
  CHECK(t && other && t!=other);
  UINT saved[DESK_INPUT_VALUES]; for (UINT k=0;k<DESK_INPUT_VALUES;k++) saved[k]=shared_input[k];
  shared_input[0]=shared_input[DESK_INPUT_DEFAULT_LAYOUT-1]=CIUKI_LAYOUT_US;
  shared_input[DESK_INPUT_INSTALLED-1]=3; u32_input_snapshot(shared_input);
  t->keyboard_layout=other->keyboard_layout=CIUKI_LAYOUT_US+1;
  uint32_t identity[3][2]; CHECK(fread(identity,sizeof(identity),1,f)==1);
  UINT saved_wires[U32_WINDOWS];
  for (UINT i=0;i<U32_WINDOWS;i++) {
    saved_wires[i]=u32_windows[i].wire;
    for (UINT k=0;k<3;k++) if (u32_windows[i].wire==identity[k][0]) u32_windows[i].wire=0;
  }
  struct u32_window *w[3]; UINT old_wire[3],old_gen[3];
  for (UINT i=0;i<3;i++) {
    HWND h=CreateWindowExA(0,"USER fixture","locale wire",WS_CAPTION,20,20,80,60,0,0,0,0);
    w[i]=u32_window(h); CHECK(w[i]);
    old_wire[i]=w[i]->wire; old_gen[i]=w[i]->generation;
    w[i]->wire=identity[i][0]; w[i]->generation=identity[i][1]; w[i]->tid=i==2 ? other->id : t->id;
  }
  struct ciuki_message m; UINT anchors=0,locales[3]={0};
  while (fread(&m,sizeof(m),1,f)==1) {
    struct desk_packet p; CHECK(desk_parse(&m,0,0,&p) && p.opcode==DESK_INPUT_STATE);
    if (!p.window_id) anchors++;
    for (UINT i=0;i<3;i++) if (p.window_id==w[i]->wire) locales[i]++;
    u32_event(&p);
  }
  CHECK(feof(f) && !ferror(f) && !fclose(f));
  CHECK(anchors && locales[0] && !locales[1] && !locales[2]);
  CHECK(GetKeyboardLayout(0)==0x04100410 && GetKeyboardLayout(other->id)==0x04090409);
  CHECK(u32_thread_layout(t)==CIUKI_LAYOUT_IT && u32_thread_layout(other)==CIUKI_LAYOUT_US);
  CHECK(MapVirtualKeyA(0x1a,1)==0xba);
  uint8_t keys[256]={0}; uint16_t text=0;
  CHECK(ToAscii(0xba,0x1a,keys,&text,0)==1 && text==0xe8);
  CHECK(shared_input[0]==CIUKI_LAYOUT_US && shared_input[DESK_INPUT_DEFAULT_LAYOUT-1]==CIUKI_LAYOUT_US);
  for (UINT i=0;i<3;i++) {
    w[i]->wire=old_wire[i]; w[i]->generation=old_gen[i]; w[i]->tid=t->id;
    CHECK(DestroyWindow(w[i]->handle));
  }
  for (UINT i=0;i<U32_WINDOWS;i++) if (u32_windows[i].handle) u32_windows[i].wire=saved_wires[i];
  for (UINT k=0;k<DESK_INPUT_VALUES;k++) shared_input[k]=saved[k];
  u32_input_snapshot(shared_input); u32_keyboard_reset(); other->id=0; discard();
  puts("PASS fx-revfix desktop-to-USER: real packets, same-thread HKL, independent thread, MapVirtualKey, ToAscii and unchanged default");
}
