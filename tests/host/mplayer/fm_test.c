#include "../win32/media/mci_host.h"
#include <ciuki/abi.h>
#include "../../../apps/mplayer/media.h"
extern unsigned fm_bank_available;
static unsigned opened,closed,notes,resets,fail,stalled,partial,midi_preference=123;
int wa_capture_native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d)
{
    if(n==CIUKI_SYS_OPEN && !strcmp((void *)a,"/dev/mixer")) return 78;
    if(n==CIUKI_SYS_CLOSE && a==78) return 0;
    if(n==CIUKI_SYS_DEVCTL && a==78) {
        assert(b==MIXER_GET_DEFAULTS && d==sizeof(struct ciuki_audio_defaults));
        ((struct ciuki_audio_defaults *)c)->midi=midi_preference; return 0;
    }
    if(n==CIUKI_SYS_OPEN){assert(!strcmp((void *)a,"/dev/audio"));if(fail)return -ENODEV;opened++;return 77;}
    if(n==CIUKI_SYS_CLOSE){assert(a==77);closed++;return 0;}
    assert(n==CIUKI_SYS_DEVCTL && a==77);
    if(b==AUDIO_RESET){resets++;return 0;}
    assert(b==AUDIO_MIDI_WRITE && d==sizeof(struct ciuki_midi_data));
    struct ciuki_midi_data *v=(void *)c;assert(v->version==1 && v->bytes<=128);
    if(v->bytes==3 && (v->data[0]&0xf0)==0x90){
        if(!stalled++){return -EAGAIN;}
        if(!partial++){v->accepted=1;return 0;}
    }
    if(partial==1 && v->bytes==2 && v->data[0]==60){notes++;partial++;}
    v->accepted=v->bytes;return 0;
}
int main(int argc,char **argv)
{
    setbuf(stdout,NULL);assert(argc==2 && !hf_chdir(argv[1]));trace=tmpfile();assert(trace);
    fm_bank_available=1; /* saved native endpoint wins even with a usable bank */
    assert(!mciSendStringA("open song.mid alias m",0,0,0));
    assert(!mciSendStringA("play m",0,0,0));
    for(unsigned i=0;i<40;i++){advance(5);mci_service_pass();}
    assert(opened==1 && notes==1 && stalled && partial==2);
    assert(!mciSendStringA("pause m",0,0,0));
    assert(!mciSendStringA("seek m to 500",0,0,0));
    assert(!mciSendStringA("close m",0,0,0));
    for(unsigned i=0;i<10;i++){advance(5);mci_service_pass();}
    assert(resets && closed==opened && !live_allocations);
    midi_preference=0; /* automatic reopens the existing SoundFont path */
    assert(!mciSendStringA("open song.mid alias auto",0,0,0));
    assert(!mciSendStringA("play auto",0,0,0));
    assert(opened==closed);
    assert(!mciSendStringA("close auto",0,0,0));
    for(unsigned i=0;i<10;i++){advance(5);mci_service_pass();}
    fm_bank_available=0; midi_preference=123; /* override even the cached bank */
    fail=1;assert(!mciSendStringA("open song.mid alias n",0,0,0));
    assert(mciSendStringA("play n",0,0,0)!=0);
    assert(!mciSendStringA("close n",0,0,0));
    wa_close(&engine);fclose(trace);puts("PASS absent SoundFont uses native FM; unavailable port reports failure; close releases notes");
}
