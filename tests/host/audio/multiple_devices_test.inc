/* Two independent AudioPCI register models; production rings, pin records,
 * mixer, preferred routing, simultaneous capture and power transitions. */
static void test_multiple_audio_devices(void)
{
    unsigned baseline=pages_used;
    memset(&audio,0,sizeof(audio));memset(auxiliary,0,AUDIO_AUX_MAX*sizeof(*auxiliary));auxiliary_count=0;backend_selected=true;
    second_setup(AUDIO_ES1370,0);audio.master.left=audio.master.right=100;
    audio_dma.pci.dev=3;audio.backend_pci=audio_dma.pci;CHECK(!backend_dma_init(&audio_dma));
    struct audio_dma_device primary=audio_dma;struct second_hw primary_hw=second;struct audio_state primary_audio=audio;
    second_setup(AUDIO_ES1370,0);struct second_hw other=second;
    struct playback_aux *aux=&auxiliary[0];aux->device=audio_dma;auxiliary_count=1;
    audio_dma=primary;second=primary_hw;audio=primary_audio;
    struct audio_dma_device *d=&aux->device;other.d=d;d->io.cookie=&other;d->base=0x1400;d->pci.dev=4;
    memcpy(d->playback_owner,"audio-00:04.0",14);second_claim_next=24;
    CHECK(!backend_dma_init(d));aux->admitted=true;audio.ready=true;
    CHECK(d->phys && d->phys!=audio_dma.phys && d->pcm!=audio_dma.pcm && d->claims[1]!=audio_dma.claims[1]);
    CHECK(d->playback_pins[0].first_pfn!=audio_dma.playback_pins[0].first_pfn);
    CHECK(audio.caps.backend==AUDIO_ES1370 && audio.backend_pci.dev==3);
    struct ciuki_audio_endpoint midi_aux={.role=CIUKI_ENDPOINT_MIDI,.index=2};
    CHECK(!audio_endpoint_control(&midi_aux) && audio_midi_port(midi_aux.identity)==2 && midi_aux.source==2);
    const unsigned char owner=1;CHECK(!es137x_midi_open(d,&owner) && !es137x_midi_write(d,&owner,0x90) && other.uart_bytes[other.uart_count-1]==0x90);es137x_midi_close(d,&owner);
    struct ciuki_audio_endpoint main_ep={.role=CIUKI_ENDPOINT_PLAYBACK},other_ep={.role=CIUKI_ENDPOINT_PLAYBACK,.index=1};
    CHECK(!audio_endpoint_control(&main_ep) && !audio_endpoint_control(&other_ep));CHECK(main_ep.identity!=other_ep.identity && main_ep.selected && !other_ep.selected);
    struct audio_stream *first,*second_stream,*preferred;
    CHECK(!audio_stream_open(&first) && !audio_stream_open(&second_stream));second_stream->playback_endpoint=1;
    first->rate=audio_stream_output_rate(first);second_stream->rate=audio_stream_output_rate(second_stream);
    struct audio_frame a[256],b[256],out[256];for(unsigned i=0;i<256;i++){a[i]=(struct audio_frame){1000,-2000};b[i]=(struct audio_frame){3000,-4000};}
    CHECK(audio_stream_enqueue(first,a,sizeof(a))==(int)sizeof(a));CHECK(audio_stream_enqueue(second_stream,b,sizeof(b))==(int)sizeof(b));
    audio_mix(out,256);CHECK(out[0].left==1000 && out[0].right==-2000 && first->consumed==256 && !second_stream->consumed);
    audio_playback_service();CHECK(d->state.running && !second_stream->consumed);
    second_sleep(&other,6);audio_playback_service();CHECK(second_stream->consumed==256 && first->consumed==256);
    unsigned lead=audio_gap_lead(AUDIO_GAP_BUDGET_US,d->state.rate);
    CHECK(d->pcm[lead*AUDIO_QUANTUM].left==3000 && d->pcm[lead*AUDIO_QUANTUM].right==-4000);
    CHECK(first->last_output==256 && second_stream->last_output>first->last_output && audio.output==256);
    audio.defaults=(struct ciuki_audio_defaults){.version=1,.size=sizeof(audio.defaults),.playback=other_ep.identity};
    CHECK(!audio_stream_open(&preferred) && preferred->playback_endpoint==1 && first->playback_endpoint==0);
    uint32_t mic_primary=0,mic_aux=0;
    CHECK(!audio_capture_open(&audio_dma,&mic_primary) && !audio_capture_open(d,&mic_aux) && mic_primary!=mic_aux);
    CHECK(audio_dma.capture.phys!=d->capture.phys && audio_dma.claims[6]!=d->claims[6]);
    CHECK(!audio_capture_source(d,mic_aux,CIUKI_CAPTURE_CD) && d->capture.source==CIUKI_CAPTURE_CD && audio_dma.capture.source==CIUKI_CAPTURE_LINE);
    second_sleep(&second,10);second_sleep(&other,10);struct audio_frame captured[128];
    CHECK(audio_capture_read(&audio_dma,mic_primary,captured,128)==128 && captured[0].left==1234);
    CHECK(audio_capture_read(d,mic_aux,captured,128)==128 && captured[0].right==-2345);
    CHECK(!audio_capture_close(&audio_dma,mic_primary) && d->capture.running);CHECK(!audio_capture_close(d,mic_aux));
    audio.initialized=true;CHECK(!audio_backend_suspend() && !audio_dma.state.ready && !d->state.ready);
    CHECK(!audio_backend_resume() && audio_dma.state.ready && d->state.ready && !d->state.quarantine);
    aux->error=-EIO;struct stream_wait failed_wait={second_stream,second_stream->generation,true};
    CHECK(stream_ready(&failed_wait) && stream_wait(second_stream,second_stream->generation,true)==-EIO);aux->error=0;
    audio.quarantined=true;unsigned retained_pages=pages_used;struct audio_stream *rejected=NULL;
    CHECK(audio_stream_open(&rejected)==-EIO && !rejected && pages_used==retained_pages);
    CHECK(first->playback_endpoint==0 && preferred->playback_endpoint==1);audio.quarantined=false;
    audio_stream_close(first);audio_stream_close(second_stream);audio_stream_close(preferred);
    audio_backend_shutdown();CHECK(!audio.quarantined && pages_used==baseline && !d->phys && !audio_dma.phys);
    auxiliary_count=0;memset(auxiliary,0,AUDIO_AUX_MAX*sizeof(*auxiliary));audio.defaults=(struct ciuki_audio_defaults){0};
    puts("PASS multiple real audio transports: independent claims/pins/DMA/registers, stream mixes/clocks/preferences, simultaneous capture, suspend/resume and teardown");
}
