/* EMU8000 independent numeric register/DRAM fixture, real PnP + EMUX roots. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../../src/kernel/drivers/audiomore/compat/awe_linux.h"
#include <sound/emu8000.h>
static unsigned awe_io_read(unsigned,unsigned);
static void awe_io_write(unsigned,unsigned,unsigned);
#define CIUKI_AWE_INTEGRATED
#include "isapnp_test.c"
#undef CHECK
#define CHECK(x) do{if(!(x)){fprintf(stderr,"AWE FAIL %d: %s\n",__LINE__,#x);exit(1);}}while(0)
extern void crystal_host_reset_resources(void);
static struct {unsigned reg[4][256],cmd,refresh,reads,writes,notes;unsigned char mixer[256],index;unsigned short ram[262144];bool stale,stuck;} a;
static unsigned awe_io_read(unsigned port,unsigned width)
{
 CHECK(width==1 || width==2);a.reads++;if(port==0x225)return a.mixer[a.index];
 if(port==0xe22)return (a.refresh++&1) ? 0 : 0x1000;
 unsigned bank=port==0x620 || port==0x622 ? 0 : port==0xa20 ? 1 : port==0xa22 ? 2 : 3;
 if(bank==1 && a.cmd==0x3d)return 0x58;
 if(bank==1 && a.cmd==0x3e)return 3;
 if(bank==1 && a.cmd==0x3a) {
  if(a.stale){a.stale=false;return 0;}
  unsigned addr=a.reg[1][0x34]++;
  return a.ram[(addr-0x200000)&262143];
 }
 unsigned value=a.reg[bank][a.cmd];
 if(port==0x622 || (port==0xa22 && (a.cmd==0x34 || a.cmd==0x36)))value=a.reg[bank==2 ? 1 : 0][a.cmd]>>16;
 if(a.stuck && (a.cmd==0x34 || a.cmd==0x36) && port==0xa22)value|=0x8000;
 return value&65535;
}
static void awe_io_write(unsigned port,unsigned value,unsigned width)
{
 CHECK(width==1 || width==2);a.writes++;if(port==0x224){a.index=value;return;}if(port==0x225){a.mixer[a.index]=value;return;}
 if(port==0xe22){a.cmd=value&255;return;}
 unsigned bank=port==0x620 || port==0x622 ? 0 : port==0xa20 ? 1 : port==0xa22 ? 2 : 3;
 if(bank==1 && a.cmd==0x3a){unsigned addr=a.reg[1][0x36]++;a.ram[(addr-0x200000)&262143]=value;return;}
 if(port==0x622 || (port==0xa22 && (a.cmd<=0x37 && a.cmd>=0x29))) {
  bank=port==0xa22 ? 1 : 0;a.reg[bank][a.cmd]=(a.reg[bank][a.cmd]&65535)|(value<<16);
  if(a.cmd==0x34)a.stale=true;
 } else a.reg[bank][a.cmd]=(a.reg[bank][a.cmd]&0xffff0000u)|(value&65535);
 if(bank==1 && a.cmd>=0xa0 && a.cmd<0xbe && value!=0x80 && value!=0x807f)a.notes++;
}
static void patch(struct soundfont_patch_info *p,unsigned type,size_t bytes)
{*p=(struct soundfont_patch_info){.key=SNDRV_OSS_SOUNDFONT_PATCH,.type=type,.len=(int)bytes};}
void audiomore_awe_model_test(void)
{
 crystal_host_reset_resources();memset(&audio_dma,0,sizeof(audio_dma));memset(&f,0,sizeof(f));memset(&a,0,sizeof(a));setup();
 struct audio_dma_device *d=&audio_dma;d->kind=AUDIO_SB16;d->base=0x220;d->name="sb16";d->state.ready=true;
 d->io=(struct ac97_io){0,io_read,io_write,now,sleep_ms};
 for(unsigned i=0;i<8;i++)d->claims[i]=-1;
 int scan=audiomore_isapnp_init(&d->io);if(scan)fprintf(stderr,"AWE PnP=%d assigned=%u accesses=%u cards=%p failed=%u\n",scan,f.assignments,f.accesses,(void *)audiomore_pnp_cards,audiomore_pnp_failed());CHECK(!scan);
 lease(d,0,RES_PORT,0x220,16);lease(d,1,RES_IRQ,5,1);lease(d,2,RES_DMA,1,1);lease(d,3,RES_DMA,5,1);
 int e=audiomore_sb16_configure(d);
 if(e)fprintf(stderr,"AWE init=%d budget=%u accesses=%u/%u cmd=%x\n",e,32768u,a.reads,a.writes,a.cmd);
 CHECK(!e && audiomore_awe_ready(d));
 audio.lines_initialized=false;audio.ready=true;
 CHECK(!sb16_midi_prepare(d) && a.mixer[0x34]==0xf8 && a.mixer[0x35]==0xf8);
 struct ciuki_mixer_line line={.version=1,.size=sizeof(line),.line=CIUKI_MIXER_MIDI,.left=25,.right=75};
 CHECK(!audio_line_control(&line,true) && a.mixer[0x34]==0x38 && a.mixer[0x35]==0xb8);
 line.available=0;line.mute=1;CHECK(!audio_line_control(&line,true) && !a.mixer[0x34] && !a.mixer[0x35]);
 d->saved_mixer[4]=0x48;d->saved_mixer[5]=0x68;CHECK(!sb16_restore(d) && a.mixer[0x34]==0x48 && a.mixer[0x35]==0x68);

 struct {struct soundfont_patch_info p;struct soundfont_open_parm v;} open={0};patch(&open.p,SNDRV_SFNT_OPEN_PATCH,sizeof(open.v));
 CHECK(!audiomore_awe_load_patch(d,&open,sizeof(open)));
 struct {struct soundfont_patch_info p;struct soundfont_sample_info s;short data[16];} sample={0};
 patch(&sample.p,SNDRV_SFNT_LOAD_DATA,sizeof(sample)-sizeof(sample.p));sample.s.sample=1;sample.s.size=16;sample.s.end=16;sample.s.loopstart=0;sample.s.loopend=15;
 for(unsigned i=0;i<16;i++)sample.data[i]=(short)(i*101-700);
 CHECK(audiomore_awe_load_patch(d,&sample,sizeof(sample)-1)==-EINVAL);
 CHECK(!audiomore_awe_load_patch(d,&sample,sizeof(sample)));
 for(unsigned i=0;i<16;i++)CHECK(a.ram[i]==(unsigned short)sample.data[i]);
 struct {struct soundfont_patch_info p;struct soundfont_voice_rec_hdr h;struct soundfont_voice_info v;} info={0};
 patch(&info.p,SNDRV_SFNT_LOAD_INFO,sizeof(info)-sizeof(info.p));info.h.nvoices=1;
 info.v=(struct soundfont_voice_info){.sample=1,.root=60,.low=0,.high=127,.vellow=0,.velhigh=127,.fixkey=-1,.fixvel=-1,.pan=-1,.fixpan=-1,.amplitude=127,.scaleTuning=100,.mode=SNDRV_SFNT_MODE_INIT_PARM};
 CHECK(!audiomore_awe_load_patch(d,&info,sizeof(info)));
 struct soundfont_patch_info close;patch(&close,SNDRV_SFNT_CLOSE_PATCH,0);CHECK(!audiomore_awe_load_patch(d,&close,sizeof(close)));
 static const unsigned char events[]={0xc0,0,0x90,60,100,0xb0,7,80,0xe0,0,80,0x80,60,0};
 CHECK(!audiomore_midi_open(d,&a));unsigned before=a.notes;
 for(unsigned i=0;i<sizeof(events);i++)CHECK(!audiomore_midi_write(d,&a,events[i]));
 CHECK(a.notes>before);audiomore_midi_close(d,&a);
 CHECK(!audiomore_sb16_restore(d));CHECK(!audiomore_awe_ready(d) && !f.cards[0].cfg[1][0x30]);
 a.stuck=true;int failed=audiomore_sb16_configure(d);CHECK(failed==-ETIMEDOUT);a.stuck=false;
 CHECK(!audiomore_sb16_restore(d));
 puts("EMU8000 PnP/DRAM/SFNT upload/native MIDI note/control/release, physical synth gain/mute/restore, malformed patch and stuck-memory bound PASS");
}
