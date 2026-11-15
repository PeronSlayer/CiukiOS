#include "../win32/media/mci_host.h"
#include <ciuki/abi.h>
#include "../../../apps/mplayer/media.h"
extern unsigned fm_bank_available;
static unsigned opened,closed,notes,resets,fail,stalled,partial,midi_preference=123;
static unsigned external_available,selected,native_count;
static uint8_t native_bytes[2048];
struct fx_midi_header {
    char *data;
    uint32_t bytes,recorded;
    uintptr_t user;
    uint32_t flags;
    struct fx_midi_header *next;
    uintptr_t reserved;
    uint32_t offset;
    uintptr_t extra[8];
};
extern uint32_t W32API midiOutGetNumDevs(void);
extern uint32_t W32API midiOutGetDevCapsA(uintptr_t,void *,uint32_t);
extern uint32_t W32API midiOutOpen(uintptr_t *,uint32_t,uintptr_t,uintptr_t,uint32_t);
extern uint32_t W32API midiOutGetID(uintptr_t,uint32_t *);
extern uint32_t W32API midiOutShortMsg(uintptr_t,uint32_t);
extern uint32_t W32API midiOutPrepareHeader(uintptr_t,void *,uint32_t);
extern uint32_t W32API midiOutUnprepareHeader(uintptr_t,void *,uint32_t);
extern uint32_t W32API midiOutLongMsg(uintptr_t,void *,uint32_t);
extern uint32_t W32API midiOutClose(uintptr_t);
extern uint32_t W32API midiOutSetVolume(uintptr_t,uint32_t);
extern uint32_t W32API midiOutGetVolume(uintptr_t,uint32_t *);
int wa_capture_native(uint32_t n,uintptr_t a,uintptr_t b,uintptr_t c,uintptr_t d)
{
    if(n==CIUKI_SYS_OPEN && !strcmp((void *)a,"/dev/mixer")) return 78;
    if(n==CIUKI_SYS_CLOSE && a==78) return 0;
    if(n==CIUKI_SYS_DEVCTL && a==78) {
        if(b==MIXER_ENUM_ENDPOINT){struct ciuki_audio_endpoint *q=(void *)c;if(q->index>1 || (q->index && !external_available))return -ENOENT;q->identity=q->index ? 456 : 123;return 0;}
        assert(b==MIXER_GET_DEFAULTS && d==sizeof(struct ciuki_audio_defaults));
        ((struct ciuki_audio_defaults *)c)->midi=midi_preference; return 0;
    }
    if(n==CIUKI_SYS_OPEN){assert(!strcmp((void *)a,"/dev/audio"));if(fail)return -ENODEV;opened++;return 77;}
    if(n==CIUKI_SYS_CLOSE){assert(a==77);closed++;return 0;}
    assert(n==CIUKI_SYS_DEVCTL && a==77);
    if(b==AUDIO_MIDI_SELECT){selected=((struct ciuki_audio_endpoint *)c)->identity;assert(selected==123 || selected==456);return 0;}
    if(b==AUDIO_RESET){resets++;return 0;}
    if(b==AUDIO_SET_GAIN){struct ciuki_audio_gain *v=(void *)c;
        assert(d==sizeof(*v) && v->version==1 && v->size==sizeof(*v) && v->left<=100 && v->right<=100);return 0;}
    assert(b==AUDIO_MIDI_WRITE && d==sizeof(struct ciuki_midi_data));
    struct ciuki_midi_data *v=(void *)c;assert(v->version==1 && v->bytes<=128);
    if(v->bytes==3 && (v->data[0]&0xf0)==0x90){
        if(!stalled++){return -EAGAIN;}
        if(!partial++){v->accepted=1;return 0;}
    }
    if(partial==1 && v->bytes==2 && v->data[0]==60){notes++;partial++;}
    if(external_available){assert(native_count+v->bytes<=sizeof(native_bytes));
    memcpy(native_bytes+native_count,v->data,v->bytes);native_count+=v->bytes;}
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
    fail=0;external_available=1;
    assert(midiOutGetNumDevs()==2);
    uint8_t caps[52];assert(!midiOutGetDevCapsA(1,caps,sizeof(caps)));
    assert(!strcmp((void *)(caps+8),"AudioPCI external MIDI port") && caps[40]==1 && !caps[42] && !caps[48]);
    uintptr_t output;assert(!midiOutOpen(&output,1,0,0,0) && selected==456);
    uint32_t id=99;assert(!midiOutGetID(output,&id) && id==1);
    assert(midiOutSetVolume(output,0)==8 && midiOutGetVolume(output,&id)==8);
    native_count=0;
    assert(!midiOutShortMsg(output,0xf8) && native_count==1 && native_bytes[0]==0xf8);
    assert(!midiOutShortMsg(output,0x0102f2) && native_count==4 && native_bytes[1]==0xf2 && native_bytes[2]==2 && native_bytes[3]==1);
    assert(midiOutShortMsg(output,0x80c0)==11);
    assert(!midiOutShortMsg(output,0x01c2) && !midiOutShortMsg(output,5));
    assert(native_count==8 && native_bytes[4]==0xc2 && native_bytes[5]==1 && native_bytes[6]==0xc2 && native_bytes[7]==5);
    uint8_t sysex[300];for(unsigned i=0;i<sizeof(sysex);i++)sysex[i]=i&127;
    sysex[0]=0xf0;sysex[1]=0x7d;sysex[299]=0xf7;
    struct fx_midi_header header={.data=(char *)sysex,.bytes=sizeof(sysex)};
    assert(!midiOutPrepareHeader(output,&header,sizeof(header)));
    assert(!midiOutLongMsg(output,&header,sizeof(header)));
    assert(native_count==8 && (header.flags&4));
    for(unsigned i=0;i<10;i++)advance(5);
    assert(native_count==308 && !memcmp(native_bytes+8,sysex,sizeof(sysex)) && (header.flags&1));
    assert(!midiOutUnprepareHeader(output,&header,sizeof(header)) && !midiOutClose(output));
    puts("PASS external MIDI endpoint/caps/selection, system short messages and 300-byte SysEx");
    wa_close(&engine);fclose(trace);puts("PASS absent SoundFont uses native FM; unavailable port reports failure; close releases notes");
}
