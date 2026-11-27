#include "../../../apps/mplayer/media.h"
#include "../../../apps/desktop/catalog.h"
#include "../../../apps/libdeskui/clipstore.h"
#include <stdlib.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    setbuf(stdout,NULL);
    assert(!strcmp(desk_catalog_file("/test.MID")->name,"mplayer"));
    assert(!strcmp(desk_catalog_file("/test.RMI")->name,"mplayer"));
    assert(!strcmp(desk_catalog_file("/test.AVI")->name,"mplayer"));
    assert(!strcmp(desk_catalog_file("/test.WAV")->name,"music"));
    struct mp_selection s={.rewind=1};mp_selection_open(&s,MP_AVI,100);
    assert(s.rewind && s.in==0 && s.out==99);
    s.position=20;assert(!mp_mark(&s,0));s.position=80;assert(!mp_mark(&s,1));
    s.position=81;assert(mp_mark(&s,0)==-ERANGE && s.in==20);
    s.position=19;assert(mp_mark(&s,1)==-ERANGE && s.out==80);
    assert(mp_pixel_position(100,0,101)==0 && mp_pixel_position(100,100,101)==99);
    assert(mp_pixel_position(0xffffffffu,100,101)==0xfffffffeu);
    assert(mp_pixel_position(100,50,101)==49);
    struct mp_reference ref;unsigned char drop[1024];size_t bytes=0;
    assert(!mp_copy_reference(&s,"/mnt/d/Caf\xc3\xa9.avi",&ref,drop,sizeof(drop),&bytes));
    assert(ref.version==1 && ref.size==sizeof(ref) && ref.in==20 && ref.out==80 && ref.kind==MP_AVI);
    assert(drop[0]==20 && drop[16]==1 && drop[20]=='D' && drop[22]==':' && drop[24]=='\\');
    assert(drop[32]==0xe9 && drop[33]==0);
    assert(!drop[bytes-1] && !drop[bytes-2] && !drop[bytes-3] && !drop[bytes-4]);
    struct clip_store store;clip_init(&store);
    struct desk_clip_wire w={.op=DESK_CLIP_REGISTER,.count=sizeof(MP_REFERENCE)-1},r;void *out=NULL;
    strcpy(w.name,MP_REFERENCE);assert(!clip_request(&store,1,&w,NULL,&r,&out));unsigned format=r.format;
    w=(struct desk_clip_wire){.op=DESK_CLIP_OPEN};assert(!clip_request(&store,1,&w,NULL,&r,&out));
    w.op=DESK_CLIP_EMPTY;assert(!clip_request(&store,1,&w,NULL,&r,&out));
    w=(struct desk_clip_wire){.op=DESK_CLIP_PUT,.format=DESK_CF_HDROP,.bytes=(unsigned)bytes};
    assert(!clip_request(&store,1,&w,drop,&r,&out));
    w.format=format;w.bytes=sizeof(ref);assert(!clip_request(&store,1,&w,&ref,&r,&out));
    w.op=DESK_CLIP_CLOSE;assert(!clip_request(&store,1,&w,NULL,&r,&out));
    clip_disconnect(&store,1);
    w=(struct desk_clip_wire){.op=DESK_CLIP_OPEN};assert(!clip_request(&store,2,&w,NULL,&r,&out));
    w=(struct desk_clip_wire){.op=DESK_CLIP_GET,.format=format};
    assert(!clip_request(&store,2,&w,NULL,&r,&out) && r.bytes==sizeof(ref));
    assert(!memcmp(out,&ref,sizeof(ref)));free(out);
    w.op=DESK_CLIP_CLOSE;assert(!clip_request(&store,2,&w,NULL,&r,&out));clip_destroy(&store);
    assert(mp_copy_reference(&s,"relative.mid",&ref,drop,sizeof(drop),&bytes)==-EINVAL);
    assert(mp_copy_reference(&s,"/bad\xc0\xaf.avi",&ref,drop,sizeof(drop),&bytes)==-EINVAL);
    assert(mp_copy_reference(&s,"/bad\xe0",&ref,drop,sizeof(drop),&bytes)==-EINVAL);
    assert(mp_copy_reference(&s,"/x.avi",&ref,drop,24,&bytes)==-ENOSPC);
    mp_selection_open(&s,MP_MIDI,0);assert(mp_mark(&s,0)==-ERANGE);
    puts("PASS selection boundaries, overflow and Unicode CF_HDROP reference");
}
