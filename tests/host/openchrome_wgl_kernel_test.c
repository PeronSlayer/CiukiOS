/* Same canonical DDX/master as the DRI fixture, now with actual WGL and
 * the production kernel Mesa driver/presenter. No 3D raster model is claimed.
 * SPDX-License-Identifier: MIT */
#include CHROME_DRI_MODEL_SOURCE
#include "src/kernel/drivers/video/unichrome/unichrome3d.h"
#include "src/kernel/drivers/video/drm/drm.h"
#include "drm_transport_model.h"
#include <ciuki/display_batch.h>
#include <sys/mman.h>
#include "xddx_legacy.h"

bool uc3d_precision_gate=true; /* Precision-policy input for already qualified-device calls. */
int __real_uc_ddx_xvmc_close(struct uc_engine *,struct chrome_application *,uint32_t);
static struct uc_engine *closing_media_engine;
static unsigned retirement_exclusions;
int __wrap_uc_ddx_xvmc_close(struct uc_engine *e,struct chrome_application *a,uint32_t pid)
{
    assert(!closing_media_engine);closing_media_engine=e;
    int error=__real_uc_ddx_xvmc_close(e,a,pid);
    closing_media_engine=NULL;
    if(error)fprintf(stderr,"media close error=%d away=%u safe=%u quarantined=%u fault=%s\n",error,
        e->session_away,e->cpu_safe,e->quarantined,xddx_current && xddx_current->fault ? xddx_current->fault : "none");
    return error;
}
int __real_chrome_port_application_retire(struct chrome_port *,struct chrome_application *,uint32_t);
int __wrap_chrome_port_application_retire(struct chrome_port *p,struct chrome_application *a,uint32_t pid)
{
    assert(closing_media_engine && uc_ddx_stop(closing_media_engine)==-EBUSY);
    retirement_exclusions++;
    int error=__real_chrome_port_application_retire(p,a,pid);
    if(error)fprintf(stderr,"original application retirement error=%d fault=%s\n",error,
        xddx_current && xddx_current->fault ? xddx_current->fault : "none");
    return error;
}

/* fx-chromerec Part 10 (review r7 finding 4): the X server's destroy of an
 * away lifetime fails after session_teardown_access re-acquired the legacy
 * leases (stopped_lifetime). */
int __real_chrome_port_destroy(struct chrome_port *);
static int destroy_error;
static unsigned destroy_refusals;
int __wrap_chrome_port_destroy(struct chrome_port *p)
{
    if (destroy_error) { destroy_refusals++;return destroy_error; }
    return __real_chrome_port_destroy(p);
}
void chrome_wgl_begin(unsigned,unsigned,int);
void chrome_wgl_draw(void);
void chrome_wgl_end(void);
int chrome_wgl_baseline(struct uc3d_device *);
static struct render3d_service *wgl_service;
static struct fb_device *wgl_frame;
static struct ciuki_drm_info wgl_layout;
static struct ciuki_w32_render3d_args wgl_active_file;
static bool wgl_entered,wgl_mapped;
static bool park_on_enter;
static unsigned full_presents,window_presents,wgl_commands;
static int retained_heap=-1;
static gen_t retained_heap_generation;
#ifdef CHROME_DOS_BROKER
static int foreign_span=-1;
static bool unused_span_idle(int handle,gen_t generation)
{
    return handle==foreign_span && claims[handle].generation==generation &&
        !strcmp(claims[handle].owner,"foreign-dos-test"); /* never mapped or submitted */
}
#endif
static int heap_session_error;        /* fx-chromerec Part 7 (review r4 finding 4) */
static unsigned heap_session_resumes,heap_teardown_resumes;
static bool heap_session_unsafe;     /* fx-chromerec Part 9: the refusal withdraws the certificate */
static int heap_session(struct uc_engine *e,bool resume)
{
    assert(e->session_away && e->render && retained_heap>=0);
    if (!resume) return 0;
    heap_session_resumes++;
    if (e->retiring) heap_teardown_resumes++;   /* stopped_lifetime's session_teardown_storage */
    if (heap_session_unsafe) e->cpu_safe=false;
    if (heap_session_error) return heap_session_error;
    return uc_ddx_session_lookup(e,"unichrome-3d",e->render->heap.first,e->render->heap.bytes,
        &retained_heap,&retained_heap_generation);
}
#ifdef CHROME_DOS_BROKER
/* fx-chromerec Part 7 (review r4 finding 4), amended by Part 8 (review r5
 * finding 1): the original heap authority cannot be adopted back (-ESTALE,
 * a permanent registry error) while the held DOS session is torn down.
 * Through the production watchdog the first abandon's ordinary stop
 * reaches session_teardown_storage and refuses non-transiently (-EIO), so
 * no heap is adopted and nothing is destroyed; the idle certificate proven
 * at the park stays (the error is CPU-only metadata), so the common
 * containment branch of fbdev_session_abandon returns a drawable desktop:
 * the held session ends, the grant suspension lifts and the console and the
 * CPU present work, unaccelerated. Once the error clears, the stop of the
 * contained lifetime finishes the teardown (the final stop below). */
static unsigned stale_teardown_cleared;
static void stale_teardown_abandon(struct uc_engine *e,struct fb_device *fb)
{
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    heap_session_error=-ESTALE;
    unsigned teardowns=heap_teardown_resumes,texts=chrome_display_text_calls();
    assert(chrome_display_end(fb)==-ESTALE && e->session_away && chrome_display_held());
    int error=0;
    unsigned state=CIUKI_DISPLAY_RECOVERY_NORMAL;
    for (unsigned i=0;i<200 && chrome_display_held();i++) state=chrome_display_watchdog(1,&error);
    bool drawable=!chrome_display_held() && chrome_display_console() && !chrome_display_suspended();
    if (!drawable)
        fprintf(stderr,"r5f1 state=%u error=%d failures=%u teardowns=%u quarantined=%u cpu_safe=%u held=%u\n",state,error,
            chrome_display_abandon_failures(),heap_teardown_resumes-teardowns,e->quarantined,e->cpu_safe,chrome_display_held());
    assert(drawable);
    *fb=*chrome_display_front();   /* the watchdog's return committed the desktop's frame */
    assert(state==CIUKI_DISPLAY_RECOVERY_NORMAL && !error && !chrome_display_abandon_failures());
    assert(chrome_display_text_calls()==texts);
    assert(e->session_away && e->quarantined && e->cpu_safe && !e->recovering && !e->retiring);
    /* One teardown-storage attempt, refused: no heap adopted (the 3D heap
     * claim is still the one the failed return re-acquired). */
    assert(heap_teardown_resumes==teardowns+1);
    unsigned heap_claims=0;
    for (unsigned i=0;i<claim_count;i++)
        if (claims[i].state==RS_ACTIVE && claims[i].owner && !strcmp(claims[i].owner,"unichrome-3d") &&
            claims[i].start==fb->phys+e->render->heap.first && claims[i].end-claims[i].start==e->render->heap.bytes) heap_claims++;
    assert(heap_claims==1);
    chrome_display_repaint();   /* the desktop's first frame after the return */
    chrome_display_cpu_present();
    assert(chrome_display_watchdog(200,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && heap_teardown_resumes==teardowns+1);
    puts("chromerec r5 finding 1: a permanent teardown-storage error (-ESTALE) keeps the idle certificate; the first abandon contains the lifetime (no heap adopted, nothing destroyed) and the desktop draws on the CPU, console and grant back PASS");
    heap_session_error=0;stale_teardown_cleared=heap_teardown_resumes;
    assert(!render3d_recovery_begin(wgl_service));
}
/* fx-chromerec Part 8 (review r5 finding 2) with the real VIA owner and the
 * production BIOS broker. The held session's return refuses, and its engine
 * cannot be proven idle (the parked certificate is withdrawn; the away owner
 * has no register lease to re-prove it), so every abandon is refused and the
 * terminal policy latches after three.
 *
 * held_text_ports, inverted by fx-chromerec Part 9 (review r6 finding 3):
 * the heap authority refuses (-ESTALE) after the owner took its VGA leases
 * back (session_access before render_session). The failed return is parked
 * again (session_return_unwind gives back COLOUR, MONO and the A0000h
 * window), so the common layer's check passes: the text step runs through
 * the production broker without quarantining the BIOS video family, and
 * F5 returns the owner on the same lease once the cause clears. */
static void held_text_ports(struct uc_engine *e,struct fb_device *fb)
{
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    /* Model: the engine cannot be proven idle; its certificate is withdrawn
     * when the heap refuses, after the legacy leases came back. They are
     * CPU-only and still release (legacy_idle, not the engine proof). */
    heap_session_error=-ESTALE;heap_session_unsafe=true;
    unsigned texts=chrome_display_text_calls(),contracts=chrome_display_contract_records();
    assert(chrome_display_end(fb)==-ESTALE && chrome_display_held() && !e->cpu_safe);
    const struct fb_device *front=chrome_display_front();
    assert(front->present && e->generation==front->generation);
    gen_t lease=front->generation;int lease_handle=front->handle;
    assert(chrome_bios_vga_free() && chrome_display_session_parked() && chrome_display_contract_records()==contracts);
    unsigned calls=chrome_bios_calls();
    int error=0;
    assert(chrome_display_watchdog(200,&error)==CIUKI_DISPLAY_RECOVERY_TEXT && error==-EIO);
    assert(chrome_display_text_calls()==texts+1 && chrome_bios_calls()>calls && !chrome_bios_video_quarantined());
    assert(chrome_display_held() && chrome_display_suspended() && chrome_display_abandon_failures()==3 && !e->cpu_safe);
    assert(!front->present && claims[lease_handle].state==RS_QUIESCING && claims[lease_handle].generation==lease);
    calls=chrome_bios_calls();
    assert(chrome_display_retry(fb)==-EIO && chrome_display_held() && chrome_display_text_calls()==texts+2);
    assert(chrome_bios_calls()>calls && !chrome_bios_video_quarantined() && chrome_bios_vga_free());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_TEXT);
    assert(chrome_display_contract_records()==contracts);
    heap_session_error=0;heap_session_unsafe=false;
    assert(!chrome_display_retry(fb) && !chrome_display_held());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    assert(claims[lease_handle].state==RS_ACTIVE && chrome_display_text_calls()==texts+2);
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r6 finding 3: VIA held session refused after its VGA leases came back is parked again (COLOUR, MONO, A0000h window released): the text step through the production broker, the BIOS video family usable, a refused F5 shows it again, F5 returns on the same lease, NORMAL PASS");
}
/* fx-chromerec Part 9 (review r6 finding 3): EnterVT refused after
 * xf86SetDesiredModes programmed the CRTC (viaRestoreVideo finds no valid
 * video save), and the same attempt's recovery fails (its copy test). The
 * failed return runs VIALeaveVT's register-only tail (chrome_port_vt_unwind):
 * the sequencer and CRTC register file equal the values captured just before
 * EnterVT, the legacy leases are released, and the latch shows the text step.
 * Once the causes clear, F5 returns through the owner's recovery on the same
 * lease. */
static uint8_t entry_seq[256],entry_crtc[256],mode_seq[256],mode_crtc[256];
static unsigned entry_captures;
static int capture_session(struct uc_engine *e,bool resume)
{
    if (resume) { memcpy(entry_seq,seq,sizeof(seq));memcpy(entry_crtc,crtc,sizeof(crtc));entry_captures++; }
    return heap_session(e,resume);
}
static void held_text_enter(struct uc_engine *e,struct fb_device *fb)
{
    int (*render_session)(struct uc_engine *,bool)=e->render_session;
    assert(render_session==heap_session);
    e->render_session=capture_session;
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    ScrnInfoPtr scrn=xddx_current->current->scrn;
    VIAPTR(scrn)->video_regs_valid=FALSE;   /* EnterVT's viaRestoreVideo refuses */
    uc_replay_recovery_hang(true);recovery_skip_copy=true;   /* its recovery fails */
    unsigned texts=chrome_display_text_calls(),contracts=chrome_display_contract_records(),captures=entry_captures;
    unsigned records=recovery_records;
    int ended=chrome_display_end(fb);
    assert(ended<0 && chrome_display_held() && entry_captures==captures+1);
    /* The failed recovery was logged with the mode EnterVT programmed. */
    assert(recovery_records>records);
    assert(memcmp(logged_seq,entry_seq,sizeof(seq)) || memcmp(logged_crtc,entry_crtc,sizeof(crtc)));
    memcpy(mode_seq,logged_seq,sizeof(seq));memcpy(mode_crtc,logged_crtc,sizeof(crtc));
    assert(!memcmp(seq,entry_seq,sizeof(seq)) && !memcmp(crtc,entry_crtc,sizeof(crtc)));
    assert(!VIAPTR(scrn)->native_vt_saved);
    assert(xddx_current->state==XDDX_AWAY && xddx_current->fault && !xddx_current->recovering && !xddx_current->fault_hold);
    const struct fb_device *front=chrome_display_front();
    assert(front->present && e->generation==front->generation);
    gen_t lease=front->generation;int lease_handle=front->handle;
    assert(chrome_bios_vga_free() && chrome_display_session_parked() && chrome_display_contract_records()==contracts);
    e->cpu_safe=false;   /* model: the engine cannot be proven idle */
    unsigned calls=chrome_bios_calls();
    int error=0;
    assert(chrome_display_watchdog(200,&error)==CIUKI_DISPLAY_RECOVERY_TEXT);
    assert(chrome_display_text_calls()==texts+1 && chrome_bios_calls()>calls && !chrome_bios_video_quarantined());
    assert(chrome_display_held() && chrome_display_suspended() && !front->present);
    assert(claims[lease_handle].state==RS_QUIESCING && claims[lease_handle].generation==lease);
    /* A refused F5 (the recovery still fails) unwinds again: text step. */
    calls=chrome_bios_calls();
    assert(chrome_display_retry(fb)<0 && chrome_display_held() && chrome_display_text_calls()==texts+2);
    assert(chrome_bios_calls()>calls && !chrome_bios_video_quarantined() && chrome_bios_vga_free());
    assert(chrome_display_contract_records()==contracts);
    /* The recovery's copy test passes and its decoder storage reads idle
     * (the model the other canonical recoveries use). */
    recovery_skip_copy=false;xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    int retried=chrome_display_retry(fb);
    if (retried || chrome_display_held())
        fprintf(stderr,"r6f3 enter retry=%d held=%u fault=%s state=%u quarantined=%u\n",retried,chrome_display_held(),
            xddx_current && xddx_current->fault ? xddx_current->fault : "none",xddx_current ? xddx_current->state : 99u,e->quarantined);
    assert(!retried && !chrome_display_held());
    xvmc_storage_model=false;
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    assert(claims[lease_handle].state==RS_ACTIVE && !xddx_current->fault && xddx_current->state==XDDX_ACTIVE);
    /* The recovery-certified return programmed the mode again
     * (chrome_port_vt_reenter): the register file is the one the refused
     * EnterVT programmed, and the next LeaveVT restores the entry state. */
    /* fx-chromerec Part 10 (review r7 finding 6b): plus xddx_enter's
     * colormap step (xddx_vt_colormap), whose LoadPalette selects the 8-bit
     * LUT (3C5.15[7], viaIGA1SetPaletteLUTResolution, upstream
     * via_display.c:224 and :3875) as after an ordinary EnterVT. */
    assert(seq[0x15]==(mode_seq[0x15]|0x80));
    mode_seq[0x15]|=0x80;
    assert(!memcmp(seq,mode_seq,sizeof(seq)) && !memcmp(crtc,mode_crtc,sizeof(crtc)));
    assert(VIAPTR(scrn)->native_vt_saved && !VIAPTR(scrn)->native_vt_failed);
    e->render_session=render_session;
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r6 finding 3: VIA EnterVT refused after xf86SetDesiredModes with a failing recovery: VIALeaveVT's register-only tail restores the sequencer/CRTC file captured before EnterVT, the leases are released, the text step runs, a refused F5 shows it again, and F5 returns through recovery on the same lease with the mode programmed again (EnterVT's register head), NORMAL PASS");
}
/* fx-chromerec Part 9 (review r6 finding 5): the unwind released the ports
 * but the A0000h window's release is refused. The video BIOS would meet
 * unichrome-ddx's window lease (claim_video claims A0000h-BFFFFh too) and
 * quarantine the BIOS video family, so the common layer's check refuses the
 * text step: a session_contract record per failed return, BLOCKED, the frame
 * kept and the family usable; F5 returns on the same lease once the causes
 * clear. */
static void held_text_window(struct uc_engine *e,struct fb_device *fb)
{
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    heap_session_error=-ESTALE;window_release_refusal=true;
    unsigned texts=chrome_display_text_calls(),contracts=chrome_display_contract_records(),refusals=window_release_refusals;
    assert(chrome_display_end(fb)==-ESTALE && chrome_display_held() && window_release_refusals==refusals+1);
    assert(!chrome_bios_vga_free() && !chrome_display_session_parked() && chrome_display_contract_records()==contracts+1);
    const struct fb_device *front=chrome_display_front();
    assert(front->present && e->generation==front->generation);
    gen_t lease=front->generation;int lease_handle=front->handle;
    e->cpu_safe=false;   /* model: the engine cannot be proven idle */
    unsigned calls=chrome_bios_calls(),notices=chrome_display_frame_notices();
    int error=0;
    assert(chrome_display_watchdog(200,&error)==CIUKI_DISPLAY_RECOVERY_BLOCKED && error==-EIO);
    /* fx-chromerec Part 11 (review r8 finding 3): the latch draws the frame
     * notice (Part 10), never a refused text call. */
    assert(chrome_display_frame_notices()==notices+1 && !chrome_display_text_refusals());
    assert(chrome_display_text_calls()==texts && chrome_bios_calls()==calls && !chrome_bios_video_quarantined());
    assert(chrome_display_held() && chrome_display_suspended() && chrome_display_abandon_failures()==3);
    assert(front->present && front->generation==lease && claims[lease_handle].state==RS_ACTIVE);
    assert(chrome_display_contract_records()-contracts==window_release_refusals-refusals);
    heap_session_error=0;window_release_refusal=false;
    assert(!chrome_display_retry(fb) && !chrome_display_held());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    assert(chrome_bios_calls()==calls && !chrome_bios_video_quarantined());
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r6 finding 5: VIA return whose A0000h window lease cannot be released: the window check refuses the video BIOS (a session_contract record per failed return, BLOCKED, frame kept, BIOS video family usable), F5 returns on the same lease, NORMAL PASS");
}
/* held_text_parked: the owner's native access refuses (-ESTALE) before it
 * takes its VGA ports back. The terminal policy shows the text step through
 * the production broker; a refused F5 sets the desktop mode with the
 * ordinary firmware switch (the broker refuses a second
 * biosvm_video_fullscreen_end), restores the withdrawn lease and shows the
 * text step again; when the cause clears, F5 returns the retained owner on
 * the lease generation it was rebound to (NORMAL). */
static int access_session_error;
static int access_session_refuse(struct uc_engine *s,bool resume)
{ (void)s;return resume ? access_session_error : 0; }
static void held_text_parked(struct uc_engine *e,struct fb_device *fb)
{
    int (*access_session)(struct uc_engine *,bool)=e->access_session;
    assert(!access_session);
    e->access_session=access_session_refuse;
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    access_session_error=-ESTALE;
    unsigned texts=chrome_display_text_calls();
    assert(chrome_display_end(fb)==-ESTALE && chrome_display_held());
    const struct fb_device *front=chrome_display_front();
    assert(front->present && e->generation==front->generation);
    gen_t lease=front->generation;int lease_handle=front->handle;
    assert(chrome_bios_vga_free());
    e->cpu_safe=false;   /* model: the engine cannot be proven idle */
    unsigned calls=chrome_bios_calls();
    int error=0;
    assert(chrome_display_watchdog(200,&error)==CIUKI_DISPLAY_RECOVERY_TEXT && error==-EIO);
    assert(chrome_display_text_calls()==texts+1 && chrome_bios_calls()>calls && !chrome_bios_video_quarantined());
    assert(chrome_display_held() && chrome_display_suspended() && !chrome_display_console());
    assert(chrome_display_abandon_failures()==3 && e->session_away && !e->cpu_safe);
    assert(!front->present && claims[lease_handle].state==RS_QUIESCING && claims[lease_handle].generation==lease);
    calls=chrome_bios_calls();
    assert(chrome_display_retry(fb)==-EIO && chrome_display_held() && chrome_display_text_calls()==texts+2);
    assert(chrome_bios_calls()>calls && !chrome_bios_video_quarantined());
    assert(!front->present && front->generation==lease && e->generation==lease);
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_TEXT);
    access_session_error=0;
    assert(!chrome_display_retry(fb) && !chrome_display_held());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    assert(claims[lease_handle].state==RS_ACTIVE && chrome_display_text_calls()==texts+2);
    e->access_session=access_session;
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r5 finding 2: VIA held session with parked VGA ports and an unprovable engine shows the text step through the production broker, a refused F5 shows it again after the ordinary firmware switch, and the return restores the same lease generation, NORMAL PASS");
}
/* fx-chromerec Part 10 (review r7 finding 1, probe P1b on the VIA owner):
 * the park's session_storage_park refuses once (the DOS session's CPU span
 * claim), so the park is partial (-EINPROGRESS) and the entry rolls back.
 * fbdev completes the park through session(ctx,NULL) before it asks for the
 * return; the return refuses before EnterVT (the heap authority, with the
 * engine certificate withdrawn) and is parked again. The latch shows the
 * text step through the production broker: TEXT, no session_contract
 * record, no refused BIOS call. F5 returns once the cause clears. */
static void held_text_partial(struct uc_engine *e,struct fb_device *fb)
{
    dos_session_claim_refusal=true;
    heap_session_error=-ESTALE;heap_session_unsafe=true;
    unsigned texts=chrome_display_text_calls(),contracts=chrome_display_contract_records();
    unsigned refusals=chrome_display_text_refusals(),notices=chrome_display_frame_notices();
    assert(chrome_display_begin_held()<0 && chrome_display_held() && !dos_session_claim_refusal);
    assert(e->session_away && !chrome_display_partial() && chrome_display_session_parked() && chrome_bios_vga_free());
    assert(chrome_display_contract_records()==contracts);
    const struct fb_device *front=chrome_display_front();
    gen_t lease=front->generation;
    unsigned calls=chrome_bios_calls();
    int error=0;
    assert(chrome_display_watchdog(200,&error)==CIUKI_DISPLAY_RECOVERY_TEXT && error==-EIO);
    assert(chrome_display_text_calls()==texts+1 && chrome_bios_calls()>calls && !chrome_bios_video_quarantined());
    assert(chrome_display_text_refusals()==refusals && chrome_display_frame_notices()==notices);
    assert(chrome_display_contract_records()==contracts && chrome_display_held() && !front->present);
    heap_session_error=0;heap_session_unsafe=false;
    assert(!chrome_display_retry(fb) && !chrome_display_held());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r7 finding 1: VIA park refused once in session_storage_park (partial), completed by fbdev before the return, the return refused and parked again: TEXT at the latch through the production broker, no contract record, no refused BIOS call, F5 NORMAL PASS");
}
/* fx-chromerec Part 10 (review r7 finding 2, Decision 1 adopted): the VIA
 * return fails after EnterVT completed (the resident rows refuse), so the
 * device is entered: VIA reports -EALREADY, its legacy leases stay held, no
 * session_contract record. The engine cannot be proven idle (a pinned page
 * defeats uc_via_cpu_idle after the provider ABORT), so every abandon is
 * refused. The latch draws
 * the recovery notice with the CPU into the committed frame: BLOCKED, no
 * BIOS call, the BIOS video family usable. A refused F5 draws it again;
 * once the cause clears F5 returns, NORMAL. */
static void held_notice_entered(struct uc_engine *e,struct fb_device *fb)
{
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    unsigned rows=e->resident_end;
    native_row_error=-EIO;e->resident_end=fb->height;
    unsigned texts=chrome_display_text_calls(),contracts=chrome_display_contract_records();
    unsigned refusals=chrome_display_text_refusals(),notices=chrome_display_frame_notices();
    assert(chrome_display_end(fb)==-EALREADY && chrome_display_held() && !chrome_display_session_parked());
    assert(!chrome_bios_vga_free() && chrome_display_contract_records()==contracts);
    const struct fb_device *front=chrome_display_front();
    assert(front->present && e->generation==front->generation);
    gen_t lease=front->generation;
    uc_replay_park_obstruction(1);
    unsigned calls=chrome_bios_calls();
    int error=0;
    unsigned state=chrome_display_watchdog(200,&error);
    if (state!=CIUKI_DISPLAY_RECOVERY_BLOCKED || chrome_display_frame_notices()!=notices+1)
        fprintf(stderr,"r7f2 state=%u error=%d notices=%u held=%u failures=%u cpu_safe=%u quarantined=%u\n",state,error,
            chrome_display_frame_notices()-notices,chrome_display_held(),chrome_display_abandon_failures(),e->cpu_safe,e->quarantined);
    assert(state==CIUKI_DISPLAY_RECOVERY_BLOCKED && chrome_display_frame_notices()==notices+1);
    assert(strstr(chrome_display_frame_notice(),"Press F5 to retry graphics"));
    assert(chrome_bios_calls()==calls && !chrome_bios_video_quarantined() && chrome_display_text_calls()==texts);
    assert(chrome_display_text_refusals()==refusals && chrome_display_contract_records()==contracts);
    assert(chrome_display_held() && front->present && front->generation==lease && !chrome_display_console());
    assert(chrome_display_retry(fb)<0 && chrome_display_frame_notices()==notices+2 && chrome_bios_calls()==calls);
    /* The cause clears: the retried return runs the owner's recovery (the
     * provider ABORT ended the deferred transaction), whose decoder storage
     * reads idle (the model the other canonical recoveries use). */
    native_row_error=0;e->resident_end=rows;uc_replay_park_obstruction(0);
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    int retried=chrome_display_retry(fb);
    xvmc_storage_model=false;
    if (retried || chrome_display_held() || e->quarantined)
        fprintf(stderr,"r7f2 heal retry=%d held=%u fault=%s cpu_safe=%u quarantined=%u\n",retried,chrome_display_held(),
            xddx_current && xddx_current->fault ? xddx_current->fault : "none",e->cpu_safe,e->quarantined);
    assert(!retried && !chrome_display_held());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    assert(chrome_bios_calls()==calls && !chrome_bios_video_quarantined());
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r7 finding 2: VIA return failed after EnterVT with an unprovable engine: -EALREADY (no contract record), the recovery notice drawn into the committed frame at the latch (BLOCKED, no BIOS call), a refused F5 draws it again, F5 returns once the cause clears, NORMAL PASS");
}
/* fx-chromerec Part 10 (review r7 finding 5): an earlier attempt's unwind
 * tail faults (registers dirty, leases kept), and the next attempt refuses
 * before EnterVT (the retry recovery fails again). The unwind is keyed by
 * the durable state (AWAY, EnterVT's snapshot still owed): the CRTC and
 * sequencer files equal the values captured before the first EnterVT, then
 * the leases are released. F5 returns once the recovery passes. */
static void held_unwind_fault(struct uc_engine *e,struct fb_device *fb)
{
    int (*render_session)(struct uc_engine *,bool)=e->render_session;
    e->render_session=capture_session;
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    ScrnInfoPtr scrn=xddx_current->current->scrn;
    VIAPTR(scrn)->video_regs_valid=FALSE;   /* EnterVT's viaRestoreVideo refuses */
    uc_replay_recovery_hang(true);recovery_skip_copy=true;   /* its recovery fails */
    unwind_fault_once=true;   /* the unwind tail faults */
    unsigned contracts=chrome_display_contract_records(),captures=entry_captures;
    assert(chrome_display_end(fb)<0 && chrome_display_held() && !unwind_fault_once && entry_captures==captures+1);
    assert(!chrome_bios_vga_free() && !chrome_display_session_parked() && chrome_display_contract_records()==contracts+1);
    assert(VIAPTR(scrn)->native_vt_saved && xddx_current->state==XDDX_AWAY);
    assert(memcmp(seq,entry_seq,sizeof(seq)) || memcmp(crtc,entry_crtc,sizeof(crtc)));   /* dirty */
    /* The next attempt (F5): the retry recovery refuses before EnterVT. */
    assert(chrome_display_retry(fb)<0 && chrome_display_held() && entry_captures==captures+1);
    assert(!memcmp(seq,entry_seq,sizeof(seq)) && !memcmp(crtc,entry_crtc,sizeof(crtc)));
    assert(!VIAPTR(scrn)->native_vt_saved && chrome_bios_vga_free() && chrome_display_session_parked());
    assert(chrome_display_contract_records()==contracts+1);
    recovery_skip_copy=false;xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    assert(!chrome_display_retry(fb) && !chrome_display_held());
    xvmc_storage_model=false;
    int error=0;
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(!e->session_away && e->cpu_safe && !e->quarantined && xddx_current->state==XDDX_ACTIVE);
    assert(VIAPTR(scrn)->native_vt_saved && !VIAPTR(scrn)->native_vt_failed);
    e->render_session=render_session;
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r7 finding 5: a faulted unwind tail followed by a retry refused before EnterVT restores the sequencer/CRTC file captured before the first EnterVT, then releases the leases (unwind keyed by AWAY + the owed snapshot); F5 returns once the recovery passes PASS");
}
/* fx-chromerec Part 10 (review r7 finding 6): EnterVT stops while saving
 * (no mode programmed) and the same attempt's recovery passes. The return
 * programs the mode with EnterVT's register head (chrome_port_vt_reenter)
 * and runs xddx_enter's colormap step (xddx_vt_colormap: the palette's DAC
 * writes): the register file equals the one an ordinary return leaves. */
static void held_enter_reenter(struct uc_engine *e,struct fb_device *fb)
{
    ScrnInfoPtr scrn=xddx_current->current->scrn;
    /* Reference: an ordinary return of the same mode. */
    assert(!chrome_display_begin() && e->session_away);
    assert(!chrome_display_end(fb));
    chrome_display_repaint();
    static uint8_t ref_seq[256],ref_crtc[256];
    memcpy(ref_seq,seq,sizeof(seq));memcpy(ref_crtc,crtc,sizeof(crtc));
    assert(!chrome_display_begin() && e->session_away);
    assert(memcmp(seq,ref_seq,sizeof(seq)) || memcmp(crtc,ref_crtc,sizeof(crtc)));   /* LeaveVT restored */
    enter_save_fault_once=true;
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    unsigned dacs=dac_writes;
    int ended=chrome_display_end(fb);
    xvmc_storage_model=false;
    if (ended) fprintf(stderr,"r7f6 end=%d fault=%s\n",ended,xddx_current && xddx_current->fault ? xddx_current->fault : "none");
    assert(!ended && !chrome_display_held() && !enter_save_fault_once);
    assert(!memcmp(seq,ref_seq,sizeof(seq)) && !memcmp(crtc,ref_crtc,sizeof(crtc)));
    assert(VIAPTR(scrn)->native_vt_saved && !VIAPTR(scrn)->native_vt_failed && dac_writes>dacs);
    assert(!e->session_away && e->cpu_safe && !e->quarantined && xddx_current->state==XDDX_ACTIVE);
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r7 finding 6: EnterVT stopped while saving with a passing in-attempt recovery: the return programs the mode with EnterVT's register head (the register file of an ordinary return) and loads the colormap (CMapEnterVT through xddx_vt_colormap) PASS");
}
/* fx-chromerec Part 11 (review r8 finding 1): EnterVT completes (vtSema,
 * ACTIVE) and xddx_enter's DRI1 ENTER_VERIFY then fails: a pinned page left
 * by a hang that outlived the DOS session (via_drm/ddx.c ENTER_VERIFY -5).
 * The same attempt's recovery fails too (hung engine: its copy test), and
 * xddx_recover restores the ACTIVE state. The device is entered, not parked:
 * -EALREADY, the legacy leases stay held (the video BIOS never meets the
 * registers EnterVT programmed), no session_contract record, and the unwind
 * owes nothing it may run here (its backstop refuses an entered server).
 * The engine cannot be proven idle (the pin defeats uc_via_cpu_idle), so
 * every abandon is refused and the latch draws the recovery notice into the
 * committed frame: BLOCKED, one notice, no BIOS call. Once the pin and the
 * engine are healed, F5 returns through the owner's recovery, NORMAL. */
static void held_entered_verify(struct uc_engine *e,struct fb_device *fb)
{
    assert(!chrome_display_begin() && e->session_away && !e->quarantined);
    ScrnInfoPtr scrn=xddx_current->current->scrn;
    enter_verify_obstruction=true;
    uc_replay_recovery_hang(true);recovery_skip_copy=true;   /* its recovery fails */
    unsigned texts=chrome_display_text_calls(),contracts=chrome_display_contract_records();
    unsigned refusals=chrome_display_text_refusals(),notices=chrome_display_frame_notices();
    unsigned records=recovery_records;
    int ended=chrome_display_end(fb);
    if (ended!=-EALREADY) {
        /* Diagnostic only (the reverted control): what the latch does with
         * the device this failed return left behind. */
        fprintf(stderr,"r8f1 end=%d vga_free=%u parked=%u state=%u saved=%u contracts=+%u fault=%s\n",ended,
            chrome_bios_vga_free(),chrome_display_session_parked(),xddx_current->state,VIAPTR(scrn)->native_vt_saved,
            chrome_display_contract_records()-contracts,xddx_current->fault ? xddx_current->fault : "none");
        unsigned before=chrome_bios_calls(),shown=chrome_display_text_calls();
        e->cpu_safe=false;int error=0;
        unsigned state=chrome_display_watchdog(200,&error);
        fprintf(stderr,"r8f1 latch state=%u error=%d bios_calls=+%u text_calls=+%u notices=+%u\n",state,error,
            chrome_bios_calls()-before,chrome_display_text_calls()-shown,chrome_display_frame_notices()-notices);
    }
    assert(ended==-EALREADY && !enter_verify_obstruction && chrome_display_held() && recovery_records>records);
    assert(xddx_current->state==XDDX_ACTIVE && VIAPTR(scrn)->native_vt_saved && xddx_current->fault);
    assert(!chrome_bios_vga_free() && !chrome_display_session_parked() && chrome_display_contract_records()==contracts);
    /* The backstop: an ACTIVE server owes no register-only unwind. */
    assert(resident_port && chrome_port_vt_unwind(resident_port)==-16 && VIAPTR(scrn)->native_vt_saved);
    const struct fb_device *front=chrome_display_front();
    assert(front->present && e->generation==front->generation);
    gen_t lease=front->generation;
    e->cpu_safe=false;   /* model: the engine cannot be proven idle */
    unsigned calls=chrome_bios_calls();
    int error=0;
    unsigned state=chrome_display_watchdog(200,&error);
    if (state!=CIUKI_DISPLAY_RECOVERY_BLOCKED || chrome_display_frame_notices()!=notices+1 || chrome_bios_calls()!=calls)
        fprintf(stderr,"r8f1 latch state=%u error=%d notices=%u bios=%u texts=%u failures=%u cpu_safe=%u\n",state,error,
            chrome_display_frame_notices()-notices,chrome_bios_calls()-calls,chrome_display_text_calls()-texts,
            chrome_display_abandon_failures(),e->cpu_safe);
    assert(state==CIUKI_DISPLAY_RECOVERY_BLOCKED && chrome_display_frame_notices()==notices+1);
    assert(chrome_bios_calls()==calls && !chrome_bios_video_quarantined() && chrome_display_text_calls()==texts);
    assert(chrome_display_text_refusals()==refusals && chrome_display_contract_records()==contracts);
    assert(chrome_display_held() && front->present && front->generation==lease && !chrome_bios_vga_free());
    /* Healed: the pin is gone and the recovery's copy test passes (its
     * decoder storage reads idle, as the other canonical recoveries). */
    uc_replay_park_obstruction(0);recovery_skip_copy=false;
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    int retried=chrome_display_retry(fb);
    xvmc_storage_model=false;
    if (retried || chrome_display_held() || e->quarantined)
        fprintf(stderr,"r8f1 heal retry=%d held=%u fault=%s cpu_safe=%u quarantined=%u\n",retried,chrome_display_held(),
            xddx_current && xddx_current->fault ? xddx_current->fault : "none",e->cpu_safe,e->quarantined);
    assert(!retried && !chrome_display_held());
    assert(chrome_display_watchdog(0,&error)==CIUKI_DISPLAY_RECOVERY_NORMAL && !error);
    assert(fb->generation==lease && e->generation==lease && !e->session_away && e->cpu_safe && !e->quarantined);
    assert(chrome_bios_calls()==calls && !chrome_bios_video_quarantined() && xddx_current->state==XDDX_ACTIVE);
    chrome_display_repaint();
    assert(!chrome_display_text_refusals());
    puts("chromerec r8 finding 1: VIA EnterVT completed and its DRI1 ENTER_VERIFY failed (pinned page) with a failing recovery: entered (-EALREADY), leases held, no contract record, the unwind's backstop refuses the ACTIVE server, the frame notice at the latch (BLOCKED, no BIOS call), F5 NORMAL once healed PASS");
}
#endif
static bool retired_idle(int h,gen_t generation)
{ (void)h;(void)generation;return !wgl_service && !wgl_entered && !wgl_mapped; }
static bool closed_heap_idle(int handle,gen_t generation)
{
    return handle==retained_heap && generation==retained_heap_generation &&
        wgl_service && !wgl_service->drm && !wgl_entered && !wgl_mapped && bound_engine->cpu_safe;
}
static uint32_t mem_read(void *ctx,uint32_t at,unsigned bytes)
{ (void)ctx;assert(bytes<=4 && at+bytes<=8u<<20);uint32_t v=0;memcpy(&v,pixels+at,bytes);return v; }
static void mem_write(void *ctx,uint32_t at,uint32_t value,unsigned bytes)
{ (void)ctx;assert(bytes<=4 && at+bytes<=8u<<20);memcpy(pixels+at,&value,bytes); }
static bool mem_valid(void *ctx) { return generation_valid(ctx,((struct uc_engine *)ctx)->generation); }
static int mem_enter(void *ctx,uint32_t generation)
{
    if(!generation_valid(ctx,generation))return -ESTALE;
    assert(!wgl_entered);
    if(park_on_enter) { park_on_enter=false;retained_vt_leave(); }
    wgl_entered=true;return 0;
}
static void mem_leave(void *ctx) { assert(ctx==bound_engine && wgl_entered);wgl_entered=false; }
static void engine_write(void *ctx,unsigned reg,uint32_t value)
{
    (void)ctx;assert(!uc_test_physical_write(0xd0000000+reg,32,value));
    /* Literal 2D foreground fill, also used by the real owner's one-pixel
     * restoration check. Copy execution is already in the shared fixture. */
    if(reg || value!=0xf0002001u)return;
    unsigned cpp=(registers[1]&0x300)==0x300?4:2;
    unsigned pitch=((registers[0x38/4]>>16)&0x7fff)*8;
    unsigned w=(registers[0x10/4]&65535)+1,h=(registers[0x10/4]>>16)+1;
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)
        mem_write(NULL,(registers[0x34/4]<<3)+y*pitch+x*cpp,registers[0x18/4],cpp);
}
static void *sarea_create(void *p) { assert(p==uc_via_sarea(bound_engine->drm));return p; }
static int sarea_control(void *p,uint32_t pid,uint32_t op,void *data,uint32_t bytes)
{
    assert(pid==10 && p==uc_via_sarea(bound_engine->drm));
    if(op==CIUKI_DRM_IOCTL_MAP) {
        assert(bytes==sizeof(struct ciuki_drm_map) && !wgl_mapped);
        struct ciuki_drm_map *m=data;assert(!m->offset && m->bytes==8192 && m->prot==3);
        m->address=(uintptr_t)p;wgl_mapped=true;
    } else {
        assert(op==CIUKI_DRM_IOCTL_UNMAP && bytes==sizeof(struct ciuki_drm_unmap) && wgl_mapped);
        assert(((struct ciuki_drm_unmap *)data)->address==(uintptr_t)p);wgl_mapped=false;
    }
    return 0;
}
static int sarea_close(void *p)
{
    assert(p==uc_via_sarea(bound_engine->drm));
#ifdef CHROME_REAL_PLATFORM
    /* shared_map.c drm_shared_map_close revokes an exited/stopped client's
     * still-live VMA; normal WGL deletion unmaps it before close instead. */
    wgl_mapped=false;
#else
    assert(!wgl_mapped);
#endif
    return 0;
}
static bool model_qualified(void *ctx,uint32_t generation)
{
    struct uc3d_device *d=ctx;
    return d->qualified && d->fullsize_qualified && d->perspective_qualified && !d->lost &&
        !d->engine->session_away &&
        generation_valid(d->engine,generation);
}
/* Review r1 findings 2 and 6 (fx-chromefin part 9). The production media
 * exclusion is linked: unichrome3d_owner.c uc3d_media_enter / uc3d_media_leave,
 * extracted unchanged by the recipe, over fbdev's presenter section. These
 * fakes keep drivers/fbdev.c's refusals: fbdev_render3d_enter answers -EBUSY
 * while a mode change is set (live() is false while changing), while the
 * section is held, or for another generation. fbdev_stop_task also holds
 * for recovery, power and batch stops with mode_stop false (review r2). */
static bool fb_changing,fb_stopping,fb_held,fb_stop_owner;
static unsigned fb_enters,fb_leaves,fb_refusals;
#ifdef CHROME_REAL_PLATFORM
#include "openchrome_recovery.h"
#endif
int fbdev_render3d_enter(uint32_t generation)
{
#ifdef CHROME_REAL_PLATFORM
    int e=chrome_recovery_enter(generation);
    if(e){fb_refusals++;return e;}
    fb_held=true;fb_enters++;return 0;
#else
    if(fb_changing || fb_held || generation!=wgl_frame->generation){fb_refusals++;return -EBUSY;}
    fb_held=true;fb_enters++;return 0;
#endif
}
void fbdev_render3d_leave(void) {
    assert(fb_held);fb_held=false;fb_leaves++;
#ifdef CHROME_REAL_PLATFORM
    chrome_recovery_leave();
#endif
}
bool fbdev_change_stopping(void) { return fb_stopping; }
bool fbdev_stop_task(void) {
#ifdef CHROME_REAL_PLATFORM
    return chrome_recovery_stop_task();
#else
    return fb_stop_owner;
#endif
}
/* The fake compositor and the transport's windowed routing
 * (openchrome_wgl_display.c around the production display_drawable.c). */
void chrome_window_frame(const struct fb_device *);
void chrome_window_presentable(bool);
bool chrome_window_locked(void);
int chrome_window_publish(uint32_t *,int,int,unsigned,unsigned,unsigned,const int32_t (*)[4]);
int chrome_window_destroy(uint32_t);
int chrome_window_route(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
                        const struct fb_device *);
int chrome_window_unclipped(struct render3d_service *,uint32_t,struct ciuki_w32_render3d_args *,void *,uint32_t,
                            const struct fb_device *);
unsigned chrome_window_routed(void);
bool chrome_window_client_gone(uint32_t,uint32_t,uint32_t);
/* The copied transport's user addresses are 32-bit (drm_transport_model.h:
 * a user address is the pointer itself), so the client's records live in a
 * low mapping. */
#define USER_ARENA (64u<<10)
#define USER_PAYLOAD 1024u
static uint8_t *user_arena;
static void user_arena_map(void)
{
    int flags=MAP_PRIVATE|MAP_ANONYMOUS;
#ifdef MAP_32BIT
    flags|=MAP_32BIT;
#endif
    void *p=mmap(NULL,USER_ARENA,PROT_READ|PROT_WRITE,flags,-1,0);
    assert(p!=MAP_FAILED && (uintptr_t)p+USER_ARENA<=UINT32_MAX);
    user_arena=p;
}
static uint32_t user_address(const void *p) { return (uint32_t)(uintptr_t)p; }
static uint32_t window_token;
static const int32_t window_boxes[2][4]={{16,16,48,80},{48,16,80,48}};
struct media_exchange {
    struct ciuki_w32_render3d_args args;
    uint32_t pid, format;
    unsigned reads, writes, subpicture;
    bool window, read_fault, write_fault, dos_cycle;
};
/* One CONTROL_REF through the copied transport (drm_model_dispatch,
 * render3d_transport.c direct_control): the ioctl record, its argument and
 * the data range are user memory; the argument is copied in, the family's
 * reply bytes (drm_control_out) are copied back after every answer. bytes is
 * what the client stores in its range, data_bytes/data_address what the
 * ioctl record names. */
static int media_raw(struct media_exchange *m,const struct ciuki_drm_xvmc *argument,const void *data,
                     uint32_t bytes,uint32_t data_bytes,bool data_address)
{
    struct ciuki_drm_ioctl_ref *ref=(void *)user_arena;
    struct ciuki_drm_xvmc *copy=(void *)(user_arena+256);
    uint8_t *payload=user_arena+USER_PAYLOAD;
    assert(bytes<=USER_ARENA-USER_PAYLOAD);
    *copy=*argument;
    if(bytes)memcpy(payload,data,bytes);
    *ref=(struct ciuki_drm_ioctl_ref){.argument_address=user_address(copy),.argument_bytes=sizeof(*copy),
        .data_address=data_address?user_address(payload):0,.data_bytes=data_bytes};
    m->args.kind=CIUKI_DRM_CONTROL_REF;m->args.resource=CIUKI_DRM_IOCTL_XVMC;
    m->args.bytes=sizeof(*ref);m->args.format=m->format;
    /* fx-recland (fx-chromerec Part 3): render3d_transport.c kept_route
     * carries a kept client's request to its current generation. */
    uint32_t carried=drm_kept_generation(wgl_service,m->pid,&m->args);
    if(carried)m->args.generation=carried;
    uint64_t read=drm_model.data_read,written=drm_model.data_written;
    drm_model.fault_read=m->read_fault;drm_model.fault_write=m->write_fault;
    int error=drm_model_dispatch(wgl_service,m->pid,&m->args,ref,wgl_frame,!m->window);
    drm_model.fault_read=drm_model.fault_write=false;
    m->reads+=drm_model.data_read!=read;m->writes+=drm_model.data_written!=written;
    return error;
}
static int media_call(void *ctx,struct ciuki_drm_xvmc *r,void *data,unsigned bytes)
{
    struct media_exchange *m=ctx;
    int error=media_raw(m,r,data,bytes,bytes,bytes!=0);
    memcpy(r,user_arena+256,sizeof(*r));
    if(bytes)memcpy(data,user_arena+USER_PAYLOAD,bytes);
    if(!error && r->operation==CIUKI_XVMC_CREATE_SUBPICTURE)m->subpicture=r->object;
#ifdef CHROME_DOS_BROKER
    if(!error && !m->dos_cycle && r->operation==CIUKI_XVMC_MATRIX) {
        m->dos_cycle=true;
        VIAPtr via=VIAPTR(xddx_current->current->scrn);
        unsigned contexts=via->xvmc.nContexts,surfaces=via->xvmc.nSurfaces;
        assert(contexts && surfaces && drm_client_kept(wgl_service));
        uint32_t epoch=wgl_service->backend->lease_epoch(wgl_service->device),old=wgl_frame->generation;
        int begun=chrome_display_begin();
        if (begun) for (unsigned i=0;i<claim_count;i++) if (claims[i].state!=RS_RELEASED)
            fprintf(stderr,"claim %u %s state=%u range=%x-%x\n",i,claims[i].owner,claims[i].state,claims[i].start,claims[i].end);
        assert(!begun && chrome_bios_leases());
        memset(pixels,0xd3,8u<<20);
        memset(uc_via_sarea(bound_engine->drm),0xa5,8192);
        int returned=chrome_display_end(wgl_frame);
        if (returned) {
            struct uc_via_stats stats;uc_via_stats_get(bound_engine->drm,&stats);
            fprintf(stderr,"r3 media DOS return=%d fault=%s away=%u paused=%u lost=%u state=%u defer=%u recovery=%u\n",
                returned,xddx_fault(xddx_current),bound_engine->session_away,stats.clients_paused,stats.lost,
                xddx_current->state,xddx_current->dri1_return_deferred,xddx_current->dri1_return_recovery);
        }
        assert(!returned && wgl_frame->generation!=old);
        assert(epoch==wgl_service->backend->lease_epoch(wgl_service->device));
        assert(contexts==via->xvmc.nContexts && surfaces==via->xvmc.nSurfaces);
        assert(drm_carry(wgl_service,wgl_frame->generation)==DRM_CARRY_MOVED);
        /* fx-recland: a windowed client's drawable is live again once the
         * desktop republishes it at the new generation (display_drawable.c:
         * "the desktop refreshes its grant"); the integration's windowed
         * requests go through the drawable module (drm_model.route). */
        if(m->window)assert(!chrome_window_publish(&window_token,16,16,128,128,2,window_boxes));
        uint8_t restored[64]={0};
        struct ciuki_drm_xvmc copy={.version=1,.operation=CIUKI_XVMC_COPY,
            .object=m->subpicture,.count=1,.bytes=sizeof(restored)};
        assert(!media_call(m,&copy,restored,sizeof(restored)));
        for(unsigned i=0;i<sizeof(restored);i++)assert(restored[i]==0x39);
    }
#endif
    return error;
}
static unsigned host_blocks;   /* live render3d host allocations (wgl_service->host) */
static void *host_allocate(void *ctx,size_t n) { (void)ctx;void *p=calloc(1,n);if(p)host_blocks++;return p; }
static void host_free(void *ctx,void *p) { (void)ctx;if(p){assert(host_blocks);host_blocks--;}free(p); }
struct media_baseline { unsigned held,host,memory,dix,files; uint32_t contexts; };
static unsigned dix_clients(void)
{ unsigned n=0;for(unsigned i=1;i<256;i++)n+=xddx_client_generation(i)!=0;return n; }
static struct media_baseline media_baseline(void)
{
    return (struct media_baseline){active_claims(),host_blocks,live,dix_clients(),
        application_drm_files(),application_module_contexts()};
}
/* A retired media file: no client, no session, nothing held. Claims, host
 * blocks, X server memory, DIX client slots, the connections' DRM files and
 * module contexts are back at the pre-OPEN baseline and the original overlay
 * cache (HQVMem) is returned. */
static void media_settled(const struct media_baseline *b)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    struct media_baseline now=media_baseline();
    if(memcmp(&now,b,sizeof(now)))
        fprintf(stderr,"media baseline claims=%u/%u host=%u/%u memory=%u/%u dix=%u/%u files=%u/%u contexts=%u/%u\n",
            now.held,b->held,now.host,b->host,now.memory,b->memory,now.dix,b->dix,now.files,b->files,
            now.contexts,b->contexts);
    assert(!memcmp(&now,b,sizeof(now)));
    assert(!wgl_service->drm && !wgl_entered && !wgl_service->media_open && !fb_held && fb_enters==fb_leaves);
    assert(!via->xvmc.nContexts && !via->xvmc.nSurfaces && !via->swov.HQVMem && !chrome_window_locked());
}
static void media_open(struct media_exchange *m,bool window)
{
    *m=(struct media_exchange){.window=window,.pid=10,.args={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .resource=CIUKI_DRM_IOCTL_XVMC,.token=window?window_token:11,.generation=wgl_frame->generation,
        .width=window?128:640,.height=window?128:480,.format=wgl_frame->bpp}};
    struct ciuki_drm_info info={0};m->args.bytes=sizeof(info);
    /* A windowed client is no lease: its OPEN goes through the drawable
     * module to drm_dispatch (window_open), the lease's to drm_dispatch_lease. */
    drm_model.route=window?chrome_window_route:NULL;
    unsigned routed=chrome_window_routed();
    assert(!drm_model_dispatch(wgl_service,10,&m->args,&info,wgl_frame,!window));
    assert(chrome_window_routed()==routed+window);
    assert(!info.front && !info.back && !info.texture && !info.texture_bytes && !info.heap_bytes && !info.flags);
    assert(wgl_service->drm && m->args.context);
}
static int media_close(struct media_exchange *m)
{
    m->args.kind=CIUKI_DRM_CLOSE;m->args.bytes=0;m->args.format=0;
    return drm_model_dispatch(wgl_service,10,&m->args,NULL,wgl_frame,!m->window);
}
static uint32_t media_context(struct media_exchange *m,uint32_t *surface)
{
    struct ciuki_drm_xvmc r={.version=CIUKI_XVMC_VERSION,.operation=CIUKI_XVMC_CREATE_CONTEXT,
        .width=64,.height=64,.format=FOURCC_YV12};
    assert(!media_call(m,&r,NULL,0));uint32_t parent=r.object;
    r=(struct ciuki_drm_xvmc){.version=1,.operation=CIUKI_XVMC_CREATE_SURFACE,.context=parent};
    assert(!media_call(m,&r,NULL,0));*surface=r.object;
    return parent;
}
/* Review r1 finding 6: the channel's refusals with exact codes, none of
 * which reaches the decoder or changes a claim, a context or a copy. */
static void media_refusals(struct media_exchange *m)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    unsigned held=active_claims(),commands=decoder_commands,contexts=via->xvmc.nContexts,writes=m->writes;
    uint8_t discovery[512]={0};
    struct ciuki_drm_xvmc q={.version=1,.operation=CIUKI_XVMC_QUERY_VERSION,.bytes=sizeof(discovery)};
    struct ciuki_xvmc_matrix matrix={0};
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_MATRIX,.bytes=sizeof(matrix)};
    /* User copies (ua_read/ua_write): -EFAULT, nothing written back. */
    unsigned reads=m->reads;
    m->read_fault=true;assert(media_call(m,&r,&matrix,sizeof(matrix))==-EFAULT && m->reads==reads);m->read_fault=false;
    m->write_fault=true;assert(media_call(m,&q,discovery,sizeof(discovery))==-EFAULT);m->write_fault=false;
    assert(m->writes==writes);
    /* mesa_owner.c control_ref: the record and its range. */
    assert(media_raw(m,&q,discovery,sizeof(discovery),sizeof(discovery)-4,true)==-EINVAL);
    q.bytes=R3D_RAM_LIMIT+1;assert(media_raw(m,&q,NULL,0,R3D_RAM_LIMIT+1,true)==-EINVAL);
    q.bytes=sizeof(discovery);assert(media_raw(m,&q,discovery,sizeof(discovery),sizeof(discovery),false)==-EINVAL);
    m->format=1;assert(media_call(m,&q,discovery,sizeof(discovery))==-EINVAL);m->format=0;
    /* Another process, another file: drm.c's client check (or the drawable
     * module's ownership check), never the family. */
    m->pid=11;assert(media_call(m,&q,discovery,sizeof(discovery))==-EACCES);m->pid=10;
    m->args.context++;assert(media_call(m,&q,discovery,sizeof(discovery))==-EACCES);m->args.context--;
    if(m->window) {
        /* A windowed client's request that did not take the drawable
         * module's clip (mesa_owner.c: no trusted clip, -EACCES). */
        drm_model.route=chrome_window_unclipped;
        assert(media_call(m,&q,discovery,sizeof(discovery))==-EACCES);
        drm_model.route=chrome_window_route;
    }
    assert(decoder_commands==commands && active_claims()==held && via->xvmc.nContexts==contexts && m->writes==writes);
    assert(!media_call(m,&q,discovery,sizeof(discovery)) && discovery[0]==1 && m->writes==writes+1);
}
/* Review r1 finding 6: the windowed clip comes from the drawable module:
 * place() of the published boxes, and count 0 for a hidden window or one
 * that is not presentable. */
static void media_window_clips(struct media_exchange *m,uint32_t surface)
{
    struct uc3d_device *d=wgl_service->device;
    struct ciuki_drm_xvmc r={.version=1,.operation=CIUKI_XVMC_PRESENT,.object=surface,
        .src_width=64,.src_height=64,.dst_width=64,.dst_height=64,.flags=XVMC_FRAME_PICTURE};
    xvmc_hqv_status=9;
    assert(!media_call(m,&r,NULL,0) && !d->xvmc_clip_valid);
    assert(d->xvmc_window.x==16 && d->xvmc_window.y==16 && d->xvmc_window.count==2);
    for(unsigned i=0;i<2;i++)
        assert(d->xvmc_window.box[i].x1==window_boxes[i][0] && d->xvmc_window.box[i].y1==window_boxes[i][1] &&
               d->xvmc_window.box[i].x2==window_boxes[i][2] && d->xvmc_window.box[i].y2==window_boxes[i][3]);
    assert(!chrome_window_publish(&window_token,16,16,128,128,0,NULL));
    int hidden=media_call(m,&r,NULL,0);
    assert(d->xvmc_window.count==0 && !d->xvmc_clip_valid);
    assert(!chrome_window_publish(&window_token,16,16,128,128,2,window_boxes));
    chrome_window_presentable(false);
    int withdrawn=media_call(m,&r,NULL,0);
    assert(d->xvmc_window.count==0 && withdrawn==hidden);
    chrome_window_presentable(true);
    assert(!hidden);
    r.operation=CIUKI_XVMC_HIDE;assert(!media_call(m,&r,NULL,0));
    r.operation=CIUKI_XVMC_STATUS;assert(!media_call(m,&r,NULL,0) && !r.result);
}
/* Review r1 finding 2: fbdev's mode change and its lease revoke stop the 3D
 * service through the same accelerator stop: change_begin sets changing and
 * takes the presenter, then accel_stop -> stop_adapter -> uc3d_owner_stop ->
 * render3d_close(consumer) -> drm_close_excluded -> close_device. Only that
 * stop (fbdev_stop_task) retires the session without the presenter
 * section; any other refusal keeps it for a retry. */
static bool stop_retire_service(void *ctx) { return !render3d_close(ctx); }
static void stop_retired_service(void *ctx)
{ assert(!((struct render3d_service *)ctx)->drm); }
static void restore_engine(const struct uc_engine *saved)
{
    struct uc_engine *e=bound_engine;
    e->quarantined=saved->quarantined;e->active=saved->active;e->verified_write=saved->verified_write;
    e->resident_first=saved->resident_first;e->resident_end=saved->resident_end;e->reason=saved->reason;
    e->cpu_safe=saved->cpu_safe;
}
static void media_change_stop(const char *what,const struct media_baseline *b,bool ordinary,bool quarantined)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    struct uc3d_device *d=wgl_service->device;
    unsigned contexts=via->xvmc.nContexts,surfaces=via->xvmc.nSurfaces,refusals=fb_refusals,held=active_claims();
    assert(wgl_service->drm && d->consumer==wgl_service);
    struct uc_engine saved=*bound_engine;
    if(quarantined) {
        uc_engine_quarantine(bound_engine,"batch completion failure");
        /* Production stop_adapter sync succeeds before client retirement. */
        fb_stop_owner=true;
        assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
        fb_stop_owner=false;
        assert(bound_engine->quarantined && !bound_engine->active);
    }
    fb_changing=true;
    assert(render3d_close(wgl_service)==-EBUSY && fb_refusals==refusals+1);
    assert(wgl_service->drm && wgl_service->admission && d->consumer==wgl_service);
    assert(via->xvmc.nContexts==contexts && via->xvmc.nSurfaces==surfaces && active_claims()==held);
    fb_stop_owner=true;fb_stopping=ordinary;
    if(quarantined) {
        bound_engine->cpu_safe=false;
        assert(render3d_close(wgl_service)==-EACCES && wgl_service->drm);
        assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
        /* The production fence state machine must leave RECOVERING when
         * the real DDX/Mesa close succeeds; the recovery callback models
         * fbdev's stop bracket. Real fbdev owns the separate batch tests. */
        struct display_batch fence={.reply={.state=CIUKI_FENCE_RECOVERING,.error=-EIO,
            .flags=CIUKI_FENCE_PARTIAL_DIRTY}};
        struct display_batch_ops ops={.ctx=wgl_service,.recover=stop_retire_service,.end=stop_retired_service};
        fb_stop_owner=false;
        assert(!display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_RECOVERING);
        fb_stop_owner=true;
        assert(display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_STOPPED &&
               (fence.reply.flags&CIUKI_FENCE_CPU_SAFE));
    } else assert(!render3d_close(wgl_service));
    fb_changing=fb_stopping=fb_stop_owner=false;
    assert(!wgl_service->admission && !d->consumer && fb_refusals==refusals+(quarantined?4:2));
    media_settled(b);
    if(quarantined) {
        assert(bound_engine->quarantined && !bound_engine->active);
        restore_engine(&saved); /* fixture-only next activation */
    }
    /* The next mode's service: the fixture re-admits the same one. */
    wgl_service->admission=true;d->consumer=wgl_service;
    printf("XvMC media file under a %s: refused while another change holds the presenter, retired by the change's own accelerator stop, baseline restored PASS\n",what);
}
static void media_file(bool window)
{
    VIAPtr via=VIAPTR(xddx_current->current->scrn);
    if(window) {
        chrome_window_frame(wgl_frame);
        assert(!chrome_window_publish(&window_token,16,16,128,128,2,window_boxes) && window_token);
    }
    struct media_baseline b=media_baseline();
    struct media_exchange m;
    media_open(&m,window);
    xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
    application_exercise(media_call,&m);
    assert(m.reads && m.writes && !via->xvmc.nContexts && !via->xvmc.nSurfaces);
    /* fx-chromerec Part 3: across a retained VT leave the file's request
     * waits (-EAGAIN) with nothing written back and no quarantine or fault;
     * after EnterVT the same request is answered. */
    retained_vt_leave();
    uint8_t version_reply[32];memset(version_reply,0xa5,sizeof(version_reply));
    struct ciuki_drm_xvmc query={.version=1,.operation=CIUKI_XVMC_QUERY_VERSION,.bytes=sizeof(version_reply)};
    assert(media_call(&m,&query,version_reply,sizeof(version_reply))==-EAGAIN &&
        !wgl_service->quarantined && !xddx_current->fault);
    for(unsigned i=0;i<sizeof(version_reply);i++)assert(version_reply[i]==0xa5);
    retained_vt_enter();
    assert(!media_call(&m,&query,version_reply,sizeof(version_reply)) && version_reply[0]==1);
    uint32_t surface,parent=media_context(&m,&surface);(void)parent;
    media_refusals(&m);
    if(window)media_window_clips(&m,surface);
    /* A live file retains its session/master and refuses DOS before
     * changing scanout or releasing any display claim. */
    unsigned held=active_claims(),aliases=live_aliases;
    assert(uc_ddx_stop(bound_engine)==-EBUSY && active_claims()==held && live_aliases==aliases);
    if(!window) {
        refuse_allocator_free=true;
        assert(media_close(&m)<0 && wgl_service->drm);
        assert(via->native_vt_failed && active_claims()==held && via->swov.HQVMem);
        xddx_fault_clear(xddx_current);
        assert(media_close(&m)<0 && active_claims()==held);
        /* Fixture-only independent stop; the production owner has no hang
         * recovery path and cannot clear quarantine this way. */
        refuse_allocator_free=false;assert(!module_quiesce(bound_engine));
        xddx_fault_clear(xddx_current);via->native_vt_failed=FALSE;via->xv_surface_quarantined=FALSE;
        xddx_current->engine_timeouts=0;
        /* An ordinary task's close on an engine quarantined meanwhile
         * (no stop-task exception) refuses with -EACCES, which drm.c does
         * not treat as transient: the exited client's reap quarantines the
         * service (close_refused) and keeps the client. */
        struct uc_engine saved=*bound_engine;
        uc_engine_quarantine(bound_engine,"chromefin_fixture");
        assert(media_close(&m)==-EACCES && wgl_service->drm && fb_enters==fb_leaves);
        drm_reap(wgl_service,chrome_window_client_gone);
        assert(wgl_service->quarantined && !wgl_service->admission && wgl_service->close_refused && wgl_service->drm);
        /* Fixture-only restoration: production has no path back from either quarantine. */
        restore_engine(&saved);
        wgl_service->quarantined=false;wgl_service->close_refused=false;wgl_service->admission=true;
        media_change_stop("lease revoke",&b,true,false);
    } else {
        media_change_stop("display mode change",&b,true,false);
        /* Recovery admission also covers an orphaned revoke and kmod
         * hand-back. Quarantine recovery, power/batch and shutdown-settle stops hold the same presenter authority
         * while mode_stop (fb_stopping) stays false. Each keeps another
         * task's close refused, then retires on the actual stop task. Batch
         * and quarantine recovery first quarantine the real DDX engine;
         * only the stop's fresh cpu_safe proof admits the client teardown
         * through the DRI authority (r4; production-parity predicate, r5).
         * This fixture's callback runs no DDX stop: the whole production
         * stop on a quarantined engine is openchrome_recovery_test.h. */
        const char *stops[]={"recovery/orphaned revoke/kmod hand-back","quarantine recovery","power stop","batch-recovery stop","shutdown settle"};
        for(unsigned i=0;i<sizeof(stops)/sizeof(stops[0]);i++) {
            media_open(&m,true);media_context(&m,&surface);
            media_change_stop(stops[i],&b,false,i==1 || i==3);
        }
        /* The windowed client's exit: drm_reap closes the file with its
         * session (render3d_transport.c reap_live false). */
        media_open(&m,true);
        media_context(&m,&surface);
        drm_reap(wgl_service,chrome_window_client_gone);
        assert(!wgl_service->quarantined && wgl_service->admission);
        media_settled(&b);
        drm_model.route=NULL;
        assert(!chrome_window_destroy(window_token));window_token=0;
    }
    xvmc_storage_model=false;
    printf("Authenticated XvMC %s media file: copied transport, %s, refusal table, file-owned retirement to the pre-OPEN baseline PASS\n",
        window?"windowed":"lease",window?"drawable-module clip (boxes, hidden, withdrawn)":"full-screen clip");
}
static void mesa_quarantine_stop(const char *what)
{
    struct uc3d_device *d=wgl_service->device;
    struct media_baseline b=media_baseline();
    struct ciuki_w32_render3d_args a={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
        .token=11,.generation=wgl_frame->generation,.width=128,.height=128,
        .format=wgl_frame->bpp,.levels=wgl_frame->bpp==16?16:24,.bytes=sizeof(struct ciuki_drm_info)};
    struct ciuki_drm_info info;
    assert(!drm_model_dispatch(wgl_service,10,&a,&info,wgl_frame,true) && wgl_service->drm);
    struct uc_engine saved=*bound_engine;
    uc_engine_quarantine(bound_engine,"batch completion failure");
    fb_stop_owner=true;
    assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
    fb_stop_owner=false;
    fb_changing=true;
    assert(render3d_close(wgl_service)==-EIO && wgl_service->drm && !d->lost);
    fb_stop_owner=true;bound_engine->cpu_safe=false;
    assert(render3d_close(wgl_service)==-EIO && wgl_service->drm && !d->lost);
    assert(!bound_engine->ops.sync(bound_engine) && bound_engine->cpu_safe);
    struct display_batch fence={.reply={.state=CIUKI_FENCE_RECOVERING,.error=-EIO,
        .flags=CIUKI_FENCE_PARTIAL_DIRTY}};
    struct display_batch_ops ops={.ctx=wgl_service,.recover=stop_retire_service,.end=stop_retired_service};
    fb_stop_owner=false;
    assert(!display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_RECOVERING);
    fb_stop_owner=true;
    assert(display_batch_recover(&fence,&ops) && fence.reply.state==CIUKI_FENCE_STOPPED &&
           (fence.reply.flags&CIUKI_FENCE_CPU_SAFE));
    fb_changing=fb_stop_owner=false;
    assert(!d->consumer && !wgl_service->admission && !d->lost && bound_engine->quarantined && !bound_engine->active);
    assert(!wgl_mapped && !wgl_entered && !fb_held && fb_enters==fb_leaves);
    media_settled(&b);
    restore_engine(&saved);wgl_service->admission=true;d->consumer=wgl_service;
    printf("Mesa %s: another task/unsafe stop refused, idle-proven stop retired, fence STOPPED, baseline restored PASS\n",what);
}
/* Known plane pixels exercise the real presenter separately from command
 * acceptance. The regulator does not model triangle rasterization. */
static uint32_t pattern(unsigned x,unsigned y)
{ return wgl_frame->bpp==16?(uint16_t)(x*17+y*31+1):0xff000000u|(x*17+y*31+1); }
static void present_pixels(unsigned plane)
{
    unsigned cpp=wgl_frame->bpp/8;
    assert(plane==CIUKI_DRM_FRONT || plane==CIUKI_DRM_BACK);
    uint32_t first=plane==CIUKI_DRM_BACK?wgl_layout.back:wgl_layout.front;
    memset(pixels,0xa5,wgl_frame->size);
    for(unsigned y=0;y<wgl_layout.height;y++)for(unsigned x=0;x<wgl_layout.width;x++)
        mem_write(NULL,first+y*wgl_layout.color_pitch+x*cpp,pattern(x,y),cpp);
}
static void check_pixels(bool window)
{
    unsigned cpp=wgl_frame->bpp/8;
    for(unsigned y=0;y<wgl_frame->height;y++)for(unsigned x=0;x<wgl_frame->width;x++) {
        bool visible=!window || x<320 || y<240;
        uint32_t expected=visible?pattern(x,y):cpp==2?0xa5a5u:0xa5a5a5a5u;
        assert(mem_read(NULL,y*wgl_frame->pitch+x*cpp,cpp)==expected);
    }
}
int chrome_wgl_exchange(struct ciuki_w32_render3d_args *a,void *data)
{
    uint32_t carried=drm_kept_generation(wgl_service,10,a);
    if(carried)a->generation=carried;
    bool window=a->token==21 && a->generation==wgl_frame->generation;
    bool lease=(a->token==11 && a->generation==wgl_frame->generation) || window;
    if(a->kind==CIUKI_DRM_PRESENT_WINDOW && window) {
        struct render3d_window w={.x=0,.y=0,.count=2,.flags=R3D_WINDOW_RELEASE,
            .box={{0,0,320,480},{320,0,640,240}}};
        present_pixels(a->resource);int e=drm_present_window(wgl_service,10,a,wgl_frame,&w);
        assert(!e);check_pixels(true);window_presents++;return e;
    }
    if(window && (a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE))return -EACCES;
    bool presenting=a->kind==CIUKI_DRM_PRESENT || a->kind==CIUKI_DRM_PRESENT_PLANE;
    if(presenting)present_pixels(a->kind==CIUKI_DRM_PRESENT?CIUKI_DRM_FRONT:a->resource);
    int e=drm_model_dispatch(wgl_service,10,a,data,wgl_frame,lease);
    if(!e && a->kind==CIUKI_DRM_OPEN) {
        memcpy(&wgl_layout,data,sizeof(wgl_layout));wgl_active_file=*a;
    }
    if(!e && (a->kind==CIUKI_DRM_CONTROL || a->kind==CIUKI_DRM_CONTROL_REF))wgl_commands++;
    if(!e && presenting){check_pixels(false);full_presents++;}
    return e;
}
#ifdef CHROME_REAL_PLATFORM
#include "openchrome_recovery_platform.h"
#include "openchrome_recovery_test.h"
#else
/* fx-chromerec Part 7 (review r4 finding 1): the client's DRI lock context
 * (CORE_ADD_CTX names the file's existing context), and its own kernel UNLOCK
 * while every ordinary request is refused: a waiter published CONT on the
 * held word, so the release depends on this UNLOCK (Linux v6.1.100
 * drm_legacy_unlock is DRM_AUTH only). */
static uint32_t wgl_lock_context;
static unsigned paused_unlocks;
static void wgl_lock_context_query(void)
{
    struct ciuki_w32_render3d_args q=wgl_active_file;
    q.kind=CIUKI_DRM_CONTROL;q.resource=0xc0086420u;q.bytes=8;q.format=0;
    uint32_t record[2]={0};
    assert(!chrome_wgl_exchange(&q,record) && record[0]);
    wgl_lock_context=record[0];
}
static void holder_unlock(struct ciuki_w32_render3d_args a)
{
    volatile unsigned *word=&((XF86DRISAREAPtr)uc_via_sarea(bound_engine->drm))->lock.lock;
    unsigned saved=*word;
    *word=_DRM_LOCK_HELD|_DRM_LOCK_CONT|wgl_lock_context;
    uint32_t record[2]={wgl_lock_context,0};
    a.kind=CIUKI_DRM_CONTROL;a.resource=UC_VIA_CORE_UNLOCK;a.bytes=sizeof(record);a.format=0;
    int e=chrome_wgl_exchange(&a,record);
    if (e || *word!=wgl_lock_context) fprintf(stderr,"r4f1 paused=%u unlock=%d word=%#x\n",wgl_service->drm_paused,e,*word);
    assert(!e && *word==wgl_lock_context);
    if (wgl_service->drm_paused) paused_unlocks++;
    *word=saved;
}
static void paused_client_checks(bool window)
{
#ifdef CHROME_DOS_BROKER
    assert(chrome_display_try_render()==-EAGAIN);
#endif
    struct ciuki_w32_render3d_args a=wgl_active_file;
    uint32_t carried=drm_kept_generation(wgl_service,10,&a);
    if (wgl_service->drm_paused) assert(carried && !wgl_service->admission);
    if(carried)a.generation=carried;
    a.kind=CIUKI_DRM_CONTROL;a.resource=DRM_VIA_FLUSH;a.bytes=0;a.format=0;
    holder_unlock(a);
    if (wgl_service->drm_paused) {
        assert(chrome_wgl_exchange(&a,NULL)==-EAGAIN);
        assert(drm_wait_vblank(wgl_service,10,&a,&(struct ciuki_drm_wait_vblank){0},NULL,NULL)==-EAGAIN);
        assert(drm_ages(wgl_service,10,&a,&(struct ciuki_drm_ages){0})==-EAGAIN);
        assert(drm_window_clip(wgl_service,10,&a,&(struct render3d_window){0})==-EAGAIN);
    }
    assert(drm_dispatch_lease(wgl_service,10,&a,NULL,0,wgl_frame)==-EAGAIN);
    if(window) {
        struct render3d_window w={.count=1,.box={{0,0,320,240}}};
        a.resource=CIUKI_DRM_FRONT;
        assert(drm_present_window(wgl_service,10,&a,wgl_frame,&w)==-EAGAIN);
    } else {
        a.kind=CIUKI_DRM_PRESENT_PLANE;a.resource=CIUKI_DRM_FRONT;
        assert(drm_dispatch_lease(wgl_service,10,&a,NULL,0,wgl_frame)==-EAGAIN);
    }
    a.kind=CIUKI_DRM_CLOSE;a.resource=0;
    assert(drm_dispatch_lease(wgl_service,10,&a,NULL,0,wgl_frame)==(wgl_service->drm_paused ? -EAGAIN : -EBUSY));
    assert(wgl_service->drm && !wgl_service->quarantined && !xddx_current->fault);
}
int main(int argc,char **argv)
{
    unsigned bpp=argc==2 && !strcmp(argv[1],"desktop16")?16:32,cpp=bpp/8;
#ifdef CHROME_DOS_BROKER
    chrome_bios_init(bpp);
#endif
    unsigned baseline=active_claims();
    g_boot.display.vram_bytes=8u<<20;
    struct fb_device fb={.present=true,.mode_id=bpp==16?0x111:0x112,.phys=0xe0000000,.mapped=uc_replay_native_vram(),
        .size=640*480*cpp,.pitch=640*cpp,.width=640,.height=480,.bpp=bpp,
        .red_pos=16,.red_size=8,.green_pos=8,.green_size=8,.blue_size=8};
    if(bpp==16){fb.red_pos=11;fb.red_size=5;fb.green_pos=5;fb.green_size=6;fb.blue_size=5;}
    fb.handle=registry_claim(RES_MMIO,fb.phys,fb.phys+fb.size,"fbdev",false);
    fb.generation=claims[fb.handle].generation;assert(!registry_activate(fb.handle,fb.generation));
    struct uc_io io={NULL,io_read,engine_write,indexed,now,drain,valid,indexed_write};
    struct uc_engine e={0};wgl_frame=&fb;user_arena_map();
    for(unsigned cycle=0;cycle<3;cycle++) {
        assert(!uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u<<20));
        assert(!uc_ddx_probe(&e));
#ifdef CHROME_DOS_BROKER
        chrome_display_bind(&fb,&e.ops);
#endif
        e.drm_map_create=sarea_create;e.drm_map_control=sarea_control;e.drm_map_close=sarea_close;
        unsigned end=fb.size;
        for(unsigned i=0;i<claim_count;i++)if(claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
            claims[i].start>=fb.phys && claims[i].end<=fb.phys+(8u<<20) && end<claims[i].end-fb.phys)
            end=claims[i].end-fb.phys;
        end=(end+4095u)&~4095u;
        struct uc3d_device d={.engine=&e,.generation=e.generation,.mode_width=640,.mode_height=480,
            .heap={end,(8u<<20)-end},.mesa_chipset=0x3108,
            .qualified=true,.fullsize_qualified=true,.perspective_qualified=true,
            .memory={&e,mem_read,mem_write,mem_enter,mem_leave,mem_valid}};
        assert(!chrome_wgl_baseline(&d));
        struct render3d_backend backend=*uc3d_backend();backend.qualified=model_qualified;
        wgl_service=calloc(1,sizeof(*wgl_service));assert(wgl_service);
        wgl_service->backend=&backend;wgl_service->device=&d;wgl_service->admission=true;
        wgl_service->generation=e.generation;wgl_service->heap_first=end;wgl_service->heap_end=8u<<20;
        wgl_service->host=(struct render3d_host){.alloc=host_allocate,.free=host_free};
        d.consumer=wgl_service;
        e.render=&d;
        media_file(false);media_file(true);
        assert(!drm_model.route);
#ifdef CHROME_DOS_BROKER
        foreign_span=registry_claim(RES_MMIO,fb.phys+end,fb.phys+(8u<<20),"foreign-dos-test",false);
        assert(foreign_span>=0 && !registry_activate(foreign_span,claims[foreign_span].generation));
        unsigned foreign_claims=active_claims(),foreign_aliases=live_aliases,foreign_calls=chrome_bios_calls();
        assert(chrome_display_begin()==-EBUSY && !e.session_away && !e.quarantined);
        assert(active_claims()==foreign_claims && live_aliases==foreign_aliases && chrome_bios_calls()==foreign_calls);
        assert(!registry_quiesce(foreign_span,claims[foreign_span].generation,unused_span_idle));
        assert(!registry_release(foreign_span,claims[foreign_span].generation));foreign_span=-1;
#endif
        int heap=registry_claim(RES_MMIO,fb.phys+end,fb.phys+(8u<<20),"unichrome-3d",false);
        assert(heap>=0 && !registry_activate(heap,claims[heap].generation));
        mesa_quarantine_stop("batch-recovery stop");
        mesa_quarantine_stop("quarantine recovery");
        retained_heap=heap;retained_heap_generation=claims[heap].generation;e.render_session=heap_session;
        for(unsigned window=0;window<2;window++) {
            chrome_wgl_begin(bpp,e.generation,window);chrome_wgl_draw();
            wgl_lock_context_query();
            void *original_file=wgl_service->drm;
            recovery_live(&e,false);
            assert(wgl_service->drm==original_file && !d.lost && !wgl_service->quarantined);
            unsigned held=active_claims(),aliases=live_aliases;
            assert(uc_ddx_stop(&e)==-EBUSY && active_claims()==held && live_aliases==aliases && !e.quarantined);
#ifdef CHROME_DOS_BROKER
            unsigned calls=chrome_bios_calls();
            if (!cycle && !window) {
                size_t backing=page_live_bytes;
                uint32_t generation_before=e.generation;
                xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
                uc_replay_recovery_drop_marker(true);uc_replay_recovery_hang(true);
                assert(chrome_display_begin()!=0 && !e.session_away && chrome_bios_calls()==calls);
                assert(xddx_current->recovery_failed && wgl_service->drm==original_file);
                uc_replay_recovery_drop_marker(false);
                assert(!chrome_display_recover() && e.generation==generation_before && e.active && !e.quarantined);
                assert(page_live_bytes==backing && active_claims()==held && live_aliases==aliases && chrome_bios_calls()==calls);
                xvmc_storage_model=false;
            }
            uint32_t epoch=backend.lease_epoch(&d),old=fb.generation;
            gen_t old_heap_generation=retained_heap_generation;
            assert(epoch && drm_client_kept(wgl_service));
            size_t live_bytes=page_live_bytes;
            unsigned nodes=page_nodes;
            for(unsigned cut=1;cut<=3;cut++) {
                page_fail_at=page_calls+cut;
                assert(chrome_display_begin()!=0 && !e.session_away && !e.quarantined);
                assert(active_claims()==held && live_aliases==aliases && chrome_bios_calls()==calls);
                assert(page_live_bytes==live_bytes && page_nodes==nodes);
            }
            page_fail_at=0;page_run_limit=1u<<20;
            if (!cycle && !window) for (unsigned failure=1;failure<=4;failure++) {
                if (failure<=2) {uc_replay_ensure_irq();park_obstruction=failure;}
                else if (failure==3) session_release_refusal=true;
                else chrome_bios_refuse_session_claim();
                size_t backing=page_live_bytes;
                uint32_t generation_before=e.generation;
                assert(chrome_display_begin()!=0);
                assert(!e.session_away && !e.quarantined && e.active && !xddx_current->fault);
                assert(!park_obstruction && !session_release_refusal && wgl_service->drm==original_file);
                assert(e.generation==generation_before && chrome_bios_calls()==calls);
                assert(page_live_bytes==backing && active_claims()==held && live_aliases==aliases);
                chrome_display_repaint();
                chrome_wgl_draw();
            }
            uint8_t *saved=malloc(d.heap.bytes);assert(saved);
            memcpy(saved,pixels+d.heap.first,d.heap.bytes);
            assert(!(window?chrome_display_begin_vbe():chrome_display_begin()) &&
                chrome_bios_calls()>calls && chrome_bios_leases());
            assert(e.session_away && !e.quarantined && backend.lease_epoch(&d)==epoch);
            /* registry_valid also recognizes a quiescing record. The old
             * real framebuffer is quiescing while DOS owns VGA, so its
             * unchanged tuple is not a certificate for native return. */
            unsigned before_maps=map_calls,before_claims=active_claims();
            assert(claims[fb.handle].state==RS_QUIESCING && registry_valid(fb.handle,fb.generation));
            assert(e.ops.session(&e,&fb)==-EACCES);
            assert(map_calls==before_maps && active_claims()==before_claims && e.session_away && !e.quarantined);
            for (unsigned i=0;i<claim_count;i++) if (claims[i].state==RS_ACTIVE && claims[i].type==RES_MMIO &&
                claims[i].owner && !strncmp(claims[i].owner,"unichrome",9))
                assert(!strcmp(claims[i].owner,"unichrome-dos-session"));
            /* The renderer's pending new generation is written just before
             * outer publication. It cannot revoke the suspended old client
             * or qualify the new generation while the away flag is held. */
            gen_t pending_generation=d.generation;
            d.generation=old+1;
            assert(backend.drm_qualified(&d,old) && !backend.drm_qualified(&d,old+1));
            d.generation=pending_generation;
            assert(!registry_valid(retained_heap,old_heap_generation));
            assert(e.ops.session_aperture(&e,fb.phys+fb.size,(8u<<20)-fb.size)==(int)((8u<<20)-fb.size));
            assert(e.ops.session_aperture(&e,fb.phys,fb.size)==-EACCES);
            assert(e.ops.session_aperture(&e,fb.phys+(8u<<20)-4096,8192)==4096);
            assert(e.ops.session_aperture(&e,fb.phys+(8u<<20),4096)==-EACCES);
            paused_client_checks(window!=0);
            memset(pixels,0xd3,8u<<20); /* guest may overwrite all video RAM */
            memset(uc_via_sarea(e.drm),0xa5,8192);
            fail_mapping=map_calls+1;
            assert(chrome_display_end(&fb)==-ENOMEM && e.session_away && !e.quarantined);
            unsigned returned_calls=chrome_bios_calls();
            paused_client_checks(window!=0);
            fail_mapping=0;
            if (!cycle && !window) {
                xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
                uc_replay_recovery_hang(false);
                assert(chrome_display_end(&fb)<0 && e.session_away && e.quarantined);
                assert(chrome_bios_calls()==returned_calls && wgl_service->drm==original_file);
                uc_replay_recovery_hang(true);
            }
            if (cycle==1) {
                unsigned rows=e.resident_end;
                native_row_error=-EBUSY;e.resident_end=fb.height;
                /* fx-chromerec Part 10: entered after EnterVT: -EALREADY. */
                assert(chrome_display_end(&fb)==-EALREADY && e.session_away && !e.quarantined);
                assert(chrome_adapter_stop(&e)==-EBUSY && !wgl_service->admission && wgl_service->drm_paused);
                paused_client_checks(window!=0);
                assert(wgl_service->drm==original_file);
                native_row_error=0;e.resident_end=rows;
            }
            assert(!chrome_display_end(&fb));
            assert(!wgl_service->drm_paused && wgl_service->admission && wgl_service->drm==original_file);
            xvmc_storage_model=false;
            assert(chrome_bios_calls()==returned_calls);
            page_run_limit=0;
            assert(fb.generation!=old && e.generation==fb.generation && d.generation==fb.generation);
            assert(!e.session_away && !e.quarantined && backend.lease_epoch(&d)==epoch);
            assert(retained_heap_generation!=old_heap_generation && registry_valid(retained_heap,retained_heap_generation));
            assert(!memcmp(saved,pixels+d.heap.first,d.heap.bytes));free(saved);
            assert(drm_carry(wgl_service,fb.generation)==DRM_CARRY_MOVED);
            assert(active_claims()==held && live_aliases==aliases);
            chrome_wgl_draw();
#endif
            /* The request passed its first admission check, then its owner
             * acquisition waited behind a complete VT suspension. It must
             * return EAGAIN before saving or writing device state. */
            struct ciuki_w32_render3d_args raced=wgl_active_file;
            uint32_t current_generation=drm_kept_generation(wgl_service,10,&raced);
            if(current_generation)raced.generation=current_generation;
            raced.kind=CIUKI_DRM_CONTROL;raced.resource=DRM_VIA_FLUSH;raced.bytes=0;raced.format=0;
            park_on_enter=true;
            assert(drm_dispatch_lease(wgl_service,10,&raced,NULL,0,wgl_frame)==-EAGAIN);
            assert(!park_on_enter && !wgl_entered && !d.lost && !e.quarantined && !wgl_service->quarantined);
            retained_vt_enter();
            struct fb_rect rect={0,0,8,8};assert(!e.ops.copy_rect(&e,&rect,16,16));
            for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)
                assert(mem_read(NULL,(y+16)*fb.pitch+(x+16)*cpp,cpp)==pattern(x,y));
            ScrnInfoPtr s=xddx_current->current->scrn;
            retained_vt_leave();assert(!s->vtSema && !uc_via_ring_ready(e.drm));
            paused_client_checks(window!=0);
            retained_vt_enter();
            chrome_wgl_draw();chrome_wgl_end();
            assert(!wgl_service->drm && !wgl_mapped && !wgl_entered && !d.lost && !e.quarantined);
        }
        assert(wgl_commands && full_presents==
#ifdef CHROME_DOS_BROKER
            3*(cycle+1)+4 && window_presents==3*(cycle+1));
#else
            2*(cycle+1) && window_presents==2*(cycle+1));
#endif
        if (cycle==2) {
            if (bpp==16) {
                assert(!module_quiesce(&e));
                assert(!registry_quiesce(retained_heap,retained_heap_generation,closed_heap_idle));
                assert(!registry_release(retained_heap,retained_heap_generation));
                retained_heap=-1;e.render_session=NULL;
            }
            /* Explicit CLOSE after a failed certificate. Its original
             * kernel Mesa file has no userspace mapping in this case. */
            struct ciuki_w32_render3d_args dead={.action=CIUKI_R3D_DRM,.kind=CIUKI_DRM_OPEN,
                .token=11,.generation=e.generation,.width=640,.height=480,.format=bpp,.levels=bpp==16?16:24,
                .resource=bpp==16?CIUKI_DRM_IOCTL_XVMC:0};
            struct ciuki_drm_info info={0};dead.bytes=sizeof(info);
            assert(!drm_dispatch_lease(wgl_service,10,&dead,&info,sizeof(info),&fb));
            if (bpp==16) {
                struct media_exchange dying={.args=dead,.pid=10};   /* fx-recland: the integration's media_raw sends m->pid */
                xvmc_storage_model=true;xvmc_mpeg_status=0x204;xvmc_hqv_status=0;
                application_exercise(media_call,&dying);
                /* fx-recland: the dying file keeps a live decoder context and
                 * surface (fx-chromefin Part 8 client endpoint), so the CLOSE
                 * after the failed recovery below retires a live endpoint
                 * CPU-only (fx-chromerec Part 4, chrome_application.h
                 * application_client_ready in the retirement scope). */
                uint32_t dying_surface;media_context(&dying,&dying_surface);
            }
#ifdef CHROME_DOS_BROKER
            bool stale_teardown=getenv("CHROME_TEARDOWN_STALE")!=NULL;
            if (getenv("CHROME_HELD_TEXT")) {   /* fx-chromerec Parts 8 and 9 */
                held_text_ports(&e,&fb);held_text_parked(&e,&fb);
                held_text_enter(&e,&fb);held_text_window(&e,&fb);
            }
            if (getenv("CHROME_HELD_P10")) {   /* fx-chromerec Part 10 */
                held_text_partial(&e,&fb);held_notice_entered(&e,&fb);
                held_unwind_fault(&e,&fb);held_enter_reenter(&e,&fb);
                held_entered_verify(&e,&fb);   /* fx-chromerec Part 11 */
            }
            if (stale_teardown) stale_teardown_abandon(&e,&fb);
            else
#endif
            if (getenv("CHROME_PARKED_TEARDOWN")) {
                assert(!e.ops.session(&e,NULL) && e.session_away);
                assert(uc_ddx_stop(&e)==-EIO && e.session_away && e.cpu_safe && e.quarantined);
                assert(!render3d_recovery_begin(wgl_service));
            } else {
                assert(!render3d_recovery_begin(wgl_service));
                uc_replay_recovery_hang(true);recovery_skip_copy=true;
                assert(uc_ddx_recover(&e)<0 && e.cpu_safe && e.quarantined);
            }
            assert(!render3d_recovery_end(wgl_service,false) && wgl_service->recovery_pending);
            dead.kind=CIUKI_DRM_CLOSE;dead.bytes=0;
            /* direct_control/kept_route carries the authenticated original
             * file tuple after a brokered DOS generation change. */
            uint32_t carried=drm_kept_generation(wgl_service,10,&dead);
            if (carried) dead.generation=carried;
            int closed=drm_dispatch(wgl_service,10,&dead,NULL,0,&fb,false);
            if (closed) fprintf(stderr,"r3 explicit close=%d pending=%u failed=%u attempting=%u args_gen=%u service_gen=%u context=%u token=%u\n",
                closed,wgl_service->recovery_pending,wgl_service->recovery_failed,wgl_service->recovery_attempting,
                dead.generation,wgl_service->generation,dead.context,dead.token);
            assert(!closed);
            assert(!wgl_service->drm);
#ifdef CHROME_DOS_BROKER
            /* fx-chromerec Part 10 (review r7 finding 4): the contained away
             * lifetime's stop re-acquires the legacy leases
             * (session_teardown_access) and its destroy fails: VIA gives
             * COLOUR, MONO and the A0000h window back before returning
             * (session_teardown_release), so the video BIOS never meets
             * them; the next stop takes them again and completes. */
            if (stale_teardown) {
                destroy_error=-EIO;
                unsigned destroys=destroy_refusals;
                /* fx-chromerec Part 11 (review r8 finding 4): while the
                 * A0000h window's release keeps being refused, every
                 * retried stop fails the same way; the refused release is
                 * logged once, when its result changes. */
                window_release_refusal=true;
                unsigned releases=teardown_release_records,windows=window_release_refusals;
                for (unsigned i=0;i<3;i++) {
                    int kept=uc_ddx_stop(&e);
                    assert(kept==-EIO && e.session_away && e.quarantined && e.cpu_safe && !chrome_bios_vga_free());
                }
                assert(destroy_refusals==destroys+3 && window_release_refusals==windows+3);
                assert(teardown_release_records==releases+1);
                window_release_refusal=false;destroys=destroy_refusals;
                puts("chromerec r8 finding 4: a refused legacy release of the contained VIA lifetime's failed teardown is logged once across three retried stops PASS");
                int failed=uc_ddx_stop(&e);
                assert(failed==-EIO && destroy_refusals==destroys+1 && e.session_away && e.quarantined && e.cpu_safe);
                assert(chrome_bios_vga_free() && binding && e.drm && xddx_current);
                destroy_error=0;
                puts("chromerec r7 finding 4: the contained VIA lifetime's teardown failing in chrome_port_destroy after re-acquiring the legacy leases gives them back (the video BIOS range is free); the next stop takes them again and completes PASS");
            }
#endif
            int stopped_error=uc_ddx_stop(&e);
            if(stopped_error)fprintf(stderr,"failed-lifetime stop=%d fault=%s binding=%u module=%u\n",
                stopped_error,xddx_current && xddx_current->fault ? xddx_current->fault : "none",binding!=NULL,e.drm!=NULL);
            assert(!stopped_error && !binding && !e.drm && !xddx_current);
#ifdef CHROME_DOS_BROKER
            /* fx-chromerec Part 8 (review r5 finding 1): the contained
             * lifetime's stop adopted the heap once the error cleared. */
            if (stale_teardown) assert(heap_teardown_resumes==stale_teardown_cleared+1);
#endif
            assert(!uc_ddx_stop(&e)); /* completed stop never revisits the freed transport */
            if (bpp==16) {
                assert(retirement_exclusions);
                puts("r1 finding 6: owner-transition exclusion during media retirement PASS");
            }
            wgl_service->hardware_retired=true;
            assert(!render3d_close(wgl_service));
            recovery_skip_copy=false;
            xvmc_storage_model=false;
            puts("r1 finding 6: canonical failed recovery, process exit, actual Mesa/media file reap, ordinary DDX stop and complete master/module unbind PASS");
        }
        free(wgl_service);wgl_service=NULL;d.consumer=NULL;
        if (retained_heap>=0) {
            assert(!registry_quiesce(retained_heap,retained_heap_generation,retired_idle));
            assert(!registry_release(retained_heap,retained_heap_generation));
        }
        e.render_session=NULL;retained_heap=-1;
#ifdef CHROME_DOS_BROKER
        if (cycle!=2) {
        assert(!chrome_display_begin() && chrome_bios_leases());
        unsigned firmware_claims=active_claims(),calls=chrome_bios_calls();
        assert(uc_ddx_start(&e,&functions[3],&fb,&io,(uint8_t *)registers,8u<<20)<0);
        assert(active_claims()==firmware_claims && e.session_away && !e.quarantined);
        assert(chrome_bios_calls()==calls); /* conflicting native start never invokes firmware */
        int restored=chrome_display_end(&fb);
        assert(!restored && !uc_ddx_stop(&e));uc_ddx_module_release();
        assert(!page_nodes && !page_live_bytes);
        if(restored || active_claims()!=baseline+1) {
            fprintf(stderr,"DOS return result=%d claims=%u\n",restored,active_claims());
            for(unsigned i=0;i<claim_count;i++)if(claims[i].state!=RS_RELEASED)
                fprintf(stderr,"claim %u %s state=%u range=%x-%x\n",i,claims[i].owner,claims[i].state,claims[i].start,claims[i].end);
        }
        assert(!restored && active_claims()==baseline+1);
        } else {
            uc_ddx_module_release();
            assert(!page_nodes && !page_live_bytes && active_claims()==baseline+1);
        }
#else
        assert(!uc_ddx_stop(&e));uc_ddx_module_release();
        assert(active_claims()==baseline+1 && !live_aliases && !reserved_windows);
#endif
    }
    assert(!registry_quiesce(fb.handle,fb.generation,retired_idle));
    assert(!registry_release(fb.handle,fb.generation));
    assert(active_claims()==baseline);
#ifdef CHROME_DOS_BROKER
    /* fx-chromerec Part 11 (review r8 finding 3): no firmware text call was
     * refused anywhere in this run (display_test.c also checks it at exit). */
    assert(!chrome_display_text_refusals());
    chrome_bios_finish();
    chrome_display_finish();
    assert(paused_unlocks);
    printf("chromerec r4 finding 1: the real VIA module's holder UNLOCK through the transport model admitted while the service is paused (%u cases), word back to ctx PASS\n",paused_unlocks);
    puts("Canonical OpenChrome WGL/DOS: actual display/fbdev/BIOS broker/VESA/one registry, retained decoder/WGL files, VRAM/SAREA overwrite, allocation cuts, mapping retry, exclusive VGA and fresh-generation return PASS");
#endif
    assert(!munmap(user_arena,USER_ARENA));user_arena=NULL;
    printf("Canonical OpenChrome WGL %u bpp: real frontend/Mesa/copied DRM/module/presenter, full/window pixels, HC/2D restore, native Copy, live-client VT, busy close and three generations PASS\n",bpp);
}
#endif
