/* Private F4 transport interface. SPDX-License-Identifier: GPL-2.0-only */
#ifndef CIUKI_AUDIO_BACKEND_H
#define CIUKI_AUDIO_BACKEND_H
#include <ciuki/ac97.h>
#include <ciuki/cmipci.h>
#include <ciuki/ledger.h>
#define AUDIO_HW_SLOTS 32u
#define AUDIO_HW_BYTES (AUDIO_HW_SLOTS * AUDIO_QUANTUM * sizeof(struct audio_frame))
enum audio_backend_kind {
    AUDIO_ICH=1, AUDIO_ES1370=2, AUDIO_ES1371=3, AUDIO_SB16=4,
    AUDIO_VIA686=5, AUDIO_VIA8233=6,
    AUDIO_MAESTRO1=7, AUDIO_MAESTRO2=8, AUDIO_MAESTRO2E=9,
    AUDIO_EMU10K1=10, AUDIO_EMU10K2=11, AUDIO_CMIPCI=12, AUDIO_YMFPCI=13,
    AUDIO_TRIDENT_DX=14, AUDIO_TRIDENT_NX=15, AUDIO_ALI5451=16,
    AUDIO_CS4281=17, AUDIO_CS46XX=18, AUDIO_MAESTRO3=19,
    AUDIO_SOLO1=20, AUDIO_AU8820=21, AUDIO_AU8830=22, AUDIO_AU8810=23,
    AUDIO_EMU10K1X=24, AUDIO_SIS7018=25
};
struct audio_transport {
    uint64_t published, retired, fetched, generation_fetched, frame_base;
    uint64_t fifo_errors, dma_halts, deadline_misses, irqs;
    uint32_t codec_id, rate;
    uint16_t power, master, pcm_volume, remaining, status;
    uint8_t slot, irq, prefetch, lvi;
    bool ready, running, quarantine, idle_tail, tail_drained;
};
struct audio_dma_device;
struct file_description;
struct audio_capture_ops {
    int (*start)(struct audio_dma_device *);
    int (*halt)(struct audio_dma_device *);
    int (*cursor)(struct audio_dma_device *, unsigned *);
    struct audio_frame (*sample)(struct audio_dma_device *, unsigned);
};
struct audio_capture {
    struct audio_frame *pcm;
    struct mm_pin pin, descriptor_pin;
    uint32_t phys, generation;
    uint64_t produced, consumed, observed, progressed;
    unsigned last_frame, pages, rate, phase;
    unsigned source; /* actual ADC source, including live mixer changes */
    uint16_t select, gain;
    uint16_t active_select, active_gain;
    uint32_t saved[4];
    bool running, failed, codec_changed;
    bool uncached; /* 440MX DMA cache lease, retained on uncertain stop */
    bool native16; /* SB16: ADC owns DMA5, DAC uses DMA1 */
};
struct audio_dma_ops {
    int (*prepare)(struct audio_dma_device *);
    int (*start)(struct audio_dma_device *, bool proof);
    int (*halt)(struct audio_dma_device *);
    int (*cursor)(struct audio_dma_device *, unsigned *frame);
    int (*mute)(struct audio_dma_device *, bool);
    bool (*ack)(struct audio_dma_device *);
    void (*inhibit)(struct audio_dma_device *);
};
/* Fixed cyclic transport; IRQ reads/acks only its source, inhibits it on
 * exhaustion. Thread context alone publishes, converts and retires buffers. */
struct audio_maestro_state {
    struct audio_dma_device *owner;
    uint16_t shadow[32], base[6], config[5], ring[3], record[2], dock[7];
    uint16_t host_irq; uint8_t assp[3]; /* fx-e500boot: firmware ASSP_CONTROL_A/B/C and host IRQ mask */
    uint32_t clock, capture_rate, capture_generation;
    uint64_t capture_observation, capture_produced, capture_consumed;
    unsigned capture_frame;
    bool saved, record_saved, dock_saved, e500, capture_running;
};
struct audio_dma_device {
    struct audio_transport state;
    struct audioroute_native *audioroute; /* private whole-controller owner */
    struct audio_maestro_state maestro_engine,maestro_sleep;
    unsigned maestro_sleep_capture_source;
    struct mm_pin playback_pins[3];
    uint64_t cursor_retry_since;
    bool cursor_retrying;
    char playback_owner[24];
    struct kmutex register_lock; /* whole DSP/codec transactions, thread context */
    struct ac97_io io;
    struct pci_func pci;
    struct ac97_codec_policy codec;
    int (*codec_read)(struct audio_dma_device *, uint16_t, uint16_t *);
    int (*codec_write)(struct audio_dma_device *, uint16_t, uint16_t);
    const struct audio_dma_ops *ops;
    const char *name, *reason;
    enum audio_backend_kind kind;
    uint16_t base, bytes, command, codec_saved[8];
    uint16_t audioroute_nam,audioroute_nam_bytes;
    uint16_t mixer_line_saved[3];
    uint16_t mixer_tone_saved, mixer_tone_value;
    bool mixer_tone_changed;
    uint8_t mixer_native_saved[6], mixer_switch_saved, mixer_boost_saved;
    unsigned mixer_native_mask;
    uint16_t mixer_ac97_boost_saved;
    bool mixer_boost_changed, mixer_switch_changed;
    unsigned mixer_line_mask;
    uint32_t phys, desc_phys, control, serial, saved_link, saved_legacy;
    uint32_t mmio_phys;
    volatile uint8_t *mmio;
    /* Optional register-bus adapter; absent on the native uncached mapping.
     * Host register models share io.cookie with the PCI/clock adapter. */
    uint32_t (*mmio_read)(void *, unsigned, unsigned);
    void (*mmio_write)(void *, unsigned, uint32_t, unsigned);
    uint32_t ymf_config48, ymf_config4c;
    bool ymf_link_changed;
    struct audio_frame *pcm;
    struct ac97_bd *desc;
    int claims[8];
    gen_t generations[8];
    uint64_t last_observation, last_progress, activation_deadline;
    unsigned last_frame, channel, codec_saved_count, dma_pages, desc_pages;
    struct {
        uint32_t hcfg, iocfg, capture_rate, capture_frame;
        uint64_t capture_tick, capture_produced, capture_consumed;
        bool capture_running, capture_failed, config_saved;
    } emu;
    bool touched, irq_attached, proving, inhibited, codec_changed;
    bool link_changed, legacy_changed;
    uint8_t ak[26], dsp_major, dsp_minor, saved_mixer[6];
    bool sb_playback8; /* same pinned arena, U8 ring only while/after ADC16 */
    struct cmipci_state cmi;
    /* Optional voice engines; audio_dev.c exposes copies, never DMA mappings. */
    const struct audio_capture_ops *capture_ops;
    int (*capture_source)(struct audio_dma_device *, unsigned);
    uint32_t capture_sources; /* zero uses the AC97 four-input set */
    struct file_description *capture_owner;
    bool capture_reserved; /* public fd reservation excludes diagnostic starts */
    int (*voice_codec_read)(struct audio_dma_device *, uint16_t, uint16_t *);
    int (*voice_codec_write)(struct audio_dma_device *, uint16_t, uint16_t);
    int (*voice_restore)(struct audio_dma_device *);
    struct audio_capture capture;
    const void *midi_owner;
    const void *midi_input_owner;
    bool midi_input_started;
    bool midi_input_suspended;
    uint8_t midi_tx[512];
    unsigned midi_head, midi_count;
    bool midi_irq_only;
    uint32_t voice_saved[4];
    unsigned voice_saved_count;
};
extern struct audio_dma_device audio_dma;
int ac97_platform_admit(struct audio_dma_device *);
int ac97_platform_resources(struct audio_dma_device *);
extern const struct audio_dma_ops audioroute_native_ops;
bool audioroute_native_match(const struct pci_func *,enum audio_backend_kind *);
int audioroute_native_resources(struct audio_dma_device *);
int audioroute_native_release(struct audio_dma_device *);
int audio_dma_master_locked(struct audio_dma_device *, const struct ciuki_mixer_master *);
int audio_lines_master(const struct ciuki_mixer_master *);
int audio_backend_suspend(void);
int audio_backend_resume(void);
bool audio_backend_resume_ready(void);
bool audio_backend_capture_active(void);
int sb16_midi_prepare(struct audio_dma_device *);
int sb16_restore(struct audio_dma_device *);
int audiomore_isapnp_init(const struct ac97_io *);
int audiomore_sb16_configure(struct audio_dma_device *);
int audiomore_sb16_restore(struct audio_dma_device *);
extern const struct audio_dma_ops es137x_ops, sb16_ops, via82xx_ops, cmipci_ops;
bool cmipci_match(const struct pci_func *, enum audio_backend_kind *);
extern const struct audio_dma_ops crystal_ops;
bool crystal_match(const struct pci_func *, enum audio_backend_kind *);
int crystal_resources(struct audio_dma_device *);
int crystal_release(struct audio_dma_device *);
static inline bool crystal_kind(enum audio_backend_kind k)
{ return k==AUDIO_CS4281 || k==AUDIO_CS46XX; }
/* Complete Solo-1/Vortex roots and the ISA PnP/AWE private adapter. */
extern const struct audio_dma_ops audiomore_ops;
bool audiomore_match(const struct pci_func *,enum audio_backend_kind *);
int audiomore_power_save(struct audio_dma_device *);
bool audiomore_awe_ready(struct audio_dma_device *);
int audiomore_resources(struct audio_dma_device *);
int audiomore_release(struct audio_dma_device *);
static inline bool audiomore_kind(enum audio_backend_kind k)
{ return k>=AUDIO_SOLO1 && k<=AUDIO_AU8810; }
static inline bool audiomore_mmio(enum audio_backend_kind k)
{ return k>=AUDIO_AU8820 && k<=AUDIO_AU8810; }
/* ESS Maestro3/Allegro/Canyon3D-2: unmodified Linux v6.12 maestro3.c. */
extern const struct audio_dma_ops maestro3_ops;
bool maestro3_match(const struct pci_func *, enum audio_backend_kind *);
int maestro3_release(struct audio_dma_device *);
extern const struct audio_dma_ops ymfpci_ops;
bool ymfpci_match(const struct pci_func *, enum audio_backend_kind *);
int ymfpci_resources(struct audio_dma_device *);
int ymfpci_codec_write(struct audio_dma_device *, uint16_t, uint16_t);
int ymfpci_release(struct audio_dma_device *);
extern const struct audio_dma_ops trident_ops, ali5451_ops;
bool trident_match(const struct pci_func *, enum audio_backend_kind *);
bool ali5451_match(const struct pci_func *, enum audio_backend_kind *);
bool es137x_match(const struct pci_func *, enum audio_backend_kind *);
bool via82xx_match(const struct pci_func *, enum audio_backend_kind *);
int es1370_mixer_write(struct audio_dma_device *,unsigned,unsigned);
/* Private dispatch for upstream Solo-1/Vortex MPU and AWE EMUX endpoints. */
bool audiomore_midi_ready(struct audio_dma_device *);
int audiomore_midi_open(struct audio_dma_device *,const void *);
int audiomore_midi_write(struct audio_dma_device *,const void *,uint8_t);
bool audiomore_midi_pending(struct audio_dma_device *,const void *);
void audiomore_midi_close(struct audio_dma_device *,const void *);
int audiomore_awe_load_patch(struct audio_dma_device *,const void *,size_t);
int es137x_midi_open(struct audio_dma_device *,const void *);
int es137x_midi_write(struct audio_dma_device *,const void *,uint8_t);
bool es137x_midi_pending(struct audio_dma_device *,const void *);
void es137x_midi_close(struct audio_dma_device *,const void *);
int audio_midi_port(uint32_t);
bool audiomore_midi_input_ready(struct audio_dma_device *);
int audiomore_midi_input_open(struct audio_dma_device *,const void *);
int audiomore_midi_input_read(struct audio_dma_device *,const void *,uint8_t *,unsigned);
void audiomore_midi_input_close(struct audio_dma_device *,const void *);
bool es137x_midi_input_ready(struct audio_dma_device *);
int es137x_midi_input_open(struct audio_dma_device *,const void *);
int es137x_midi_input_read(struct audio_dma_device *,const void *,uint8_t *,unsigned);
void es137x_midi_input_close(struct audio_dma_device *,const void *);
int es137x_codec_read(struct audio_dma_device *, uint16_t, uint16_t *);
int es137x_codec_write(struct audio_dma_device *, uint16_t, uint16_t);
int via82xx_codec_read(struct audio_dma_device *, uint16_t, uint16_t *);
int via82xx_codec_write(struct audio_dma_device *, uint16_t, uint16_t);
uint32_t audio_hw_read(struct audio_dma_device *, unsigned, unsigned);
void audio_hw_write(struct audio_dma_device *, unsigned, uint32_t, unsigned);
uint64_t audio_hw_deadline(struct audio_dma_device *, uint32_t ms);
int audio_hw_wait(struct audio_dma_device *, unsigned, uint32_t mask, uint32_t value, uint32_t ms);
uint32_t audio_pci_read(const struct ac97_io *, const struct pci_func *, unsigned);
void audio_pci_write(const struct ac97_io *, const struct pci_func *, unsigned, uint32_t, unsigned);
bool audio_pci_routed(const struct ac97_io *, const struct pci_func *);
int audio_dma_progress(struct audio_dma_device *);
int audio_dma_publish(struct audio_dma_device *, const struct audio_frame *);
int audio_dma_start(struct audio_dma_device *);
int audio_dma_stop(struct audio_dma_device *);
int audio_dma_prove(struct audio_dma_device *);
int audio_dma_codec_prepare(struct audio_dma_device *, int (*read)(struct audio_dma_device *,uint16_t,uint16_t *),
                            int (*write)(struct audio_dma_device *,uint16_t,uint16_t));
int audio_dma_codec_mute(struct audio_dma_device *, bool, int (*write)(struct audio_dma_device *,uint16_t,uint16_t));
struct audio_dma_device *audio_playback_device(unsigned);
bool audio_capture_claim_idle(int,gen_t) __attribute__((weak));
int audio_capture_resolve(uint32_t,struct audio_dma_device **,unsigned *) __attribute__((weak));
int audio_capture_enumerate(struct ciuki_audio_endpoint *) __attribute__((weak));
int audio_backend_init(void);
void audio_backend_snapshot(struct audio_transport *);
void audio_backend_idle(bool);
void audio_backend_rebase(uint64_t);
int audio_backend_progress(void);
int audio_backend_publish(const struct audio_frame *);
int audio_backend_start(void);
int audio_backend_stop(void);
int audio_backend_master(const struct ciuki_mixer_master *);
void audio_backend_shutdown(void);
void audio_backend_deadline(void);
/* Private capture v1. Buffers are kernel-owned; frames, never bytes. */
int audio_capture_open(struct audio_dma_device *, uint32_t *generation);
int audio_capture_read(struct audio_dma_device *, uint32_t generation,
                       struct audio_frame *, unsigned frames);
int audio_capture_close(struct audio_dma_device *, uint32_t generation);
int audio_capture_source(struct audio_dma_device *, uint32_t generation, unsigned source);
int audio_capture_shutdown(struct audio_dma_device *);
static inline bool audio_capture_has_source(const struct audio_dma_device *d, unsigned source)
{ return d->capture_ops && source <= CIUKI_CAPTURE_MIX &&
    (!d->capture_sources || (d->capture_sources & (1u << source))); }
void ac97_capture_attach(void);
uint32_t audio_voice_mask(const struct audio_dma_device *);
int audio_voice_cursor(struct audio_dma_device *, unsigned voice, unsigned *frame);
void audio_voice_program(struct audio_dma_device *, unsigned voice, uint32_t phys,
                         unsigned frames, bool muted, bool capture);
int audio_voice_halt(struct audio_dma_device *, unsigned start, unsigned stop,
                     unsigned enable, unsigned pending, uint32_t mask, unsigned voice);
int audio_voice_codec_verify(struct audio_dma_device *, uint16_t, uint16_t);
uint64_t audio_voice_codec_begin(struct audio_dma_device *);
int audio_voice_codec_end(struct audio_dma_device *, uint64_t saved, int error);
#endif
