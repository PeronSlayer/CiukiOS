/* Exercise exactly the production MCI PLAY endpoint converter from the COM
 * graph fixture; unused renderer imports are discarded by section GC.
 * SPDX-License-Identifier: LGPL-2.1-or-later */
#include "../../../../sdk/win32/audio/mciavi.c"
#include <assert.h>
uint32_t graph_mci_endpoint(uint32_t ms,uint32_t *frame) {
  struct avi a={.frames=2,.scale=1,.rate=25,.time_format=MCI_FORMAT_MILLISECONDS};
  return to_frame(&a,ms,frame);
}

void graph_mci_boundaries(void) {
  const uint32_t rates[]={25,30,30000},scales[]={1,1,1001};
  for(unsigned i=0;i<3;i++) {
    struct avi a={.frames=2,.scale=scales[i],.rate=rates[i],.time_format=MCI_FORMAT_MILLISECONDS};
    uint32_t length=ms_of(&a,2),out=99;
    for(uint32_t ms=0;ms<length;ms++) {
      assert(!to_frame(&a,ms,&out));
      assert(out==(uint64_t)ms*rates[i]/(scales[i]*1000u));
    }
    assert(!to_seek_frame(&a,ms_of(&a,1),&out) && out==1);
    assert(to_frame(&a,length+40,&out)==MCIERR_OUTOFRANGE);
    a.time_format=MCI_FORMAT_FRAMES;
    assert(!to_frame(&a,1,&out) && out==1);
    assert(to_frame(&a,2,&out)==MCIERR_OUTOFRANGE);
  }
}

/* fx-d3d89 round 4: the production avivideo window procedure's message drain
 * (IVideoWindow::put_MessageDrain), driven by the COM graph fixture. */
int graph_mci_drain(uintptr_t window,uint32_t msg,uintptr_t wp,intptr_t lp) {
  return avi_drain(window,msg,wp,lp);
}
