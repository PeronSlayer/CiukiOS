/* SPDX-License-Identifier: GPL-2.0-only
 * fx-i915 round 11 (port plan P4a; docs/design/f7-family-intel-gen2-gen3.md
 * section 22): the upstream functions the compiled Linux v6.1.100 display
 * units (build.py DISPLAY) reference whose own units are not compiled: the
 * display of later generations (PCH/FDI, DDI, DP and MST, HDMI, DSI, PSR,
 * DRRS, DSB, VRR, DSC, HDCP, DMC, the shared DPLL manager, the SKL
 * watermarks and scalers, universal planes, IPS, the Type-C and combo PHYs,
 * VLV/CHV sideband, pcode, audio), the other generations' interrupt
 * handlers (gt/intel_gt_irq.c) and, until plan P4e, the overlay. In the
 * kinds of excluded.c:
 *
 *  ABSENT    a generic path calls it on every platform and the upstream
 *            function returns at once on gen2/gen3 (the condition is cited
 *            from the unit named in the section comment); the stand-in
 *            returns the same value. Not a fault.
 *  UPSTREAM  a small function gen2/gen3 do run (the panel power sequencer of
 *            a GMCH chip, pure predicates and table lookups): the upstream
 *            body, cited, for the gen2/gen3 branch.
 *  EXCLUDED  a path gen2/gen3 never take (the caller's own platform test,
 *            a function table of another platform, an output type that does
 *            not exist here): reaching one is a port fault (logged; the
 *            device is faulted, no panic).
 *
 * Every call site was read in the vendored units (third_party/
 * linux-i915-6.1.100) to classify these; the host model runs the probe,
 * the mode sets and the teardown on every admitted chip with a reached
 * EXCLUDED stand-in as a test failure (tests/host/i915_port_test.c). */
#include "port.h"
#include "gt/intel_gt.h"
#include "gt/intel_gt_irq.h"
#include "gt/intel_rps.h"
#include "gem/i915_gem_object.h"
#include "gem/i915_gem_shrinker.h"
#include "gem/i915_gem_ttm_pm.h"
#include "intel_pcode.h"
#include "intel_runtime_pm.h"
#include "vlv_sideband.h"
#include "display/intel_display_types.h"
#include "display/intel_de.h"
#include "display/intel_lvds.h"
#include "display/g4x_dp.h"
#include "display/g4x_hdmi.h"
#include "display/hsw_ips.h"
#include "display/icl_dsi.h"
#include "display/intel_audio.h"
#include "display/intel_combo_phy.h"
#include "display/intel_ddi.h"
#include "display/intel_ddi_buf_trans.h"
#include "display/intel_dkl_phy.h"
#include "display/intel_dmc.h"
#include "display/intel_dp.h"
#include "display/intel_dp_aux_backlight.h"
#include "display/intel_dp_mst.h"
#include "display/intel_dpio_phy.h"
#include "display/intel_dpll_mgr.h"
#include "display/intel_dpt.h"
#include "display/intel_drrs.h"
#include "display/intel_dsb.h"
#include "display/intel_dsi_dcs_backlight.h"
#include "display/intel_fdi.h"
#include "display/intel_hdcp.h"
#include "display/intel_hdmi.h"
#include "display/intel_lpe_audio.h"
#include "display/intel_overlay.h"
#include "display/intel_pch_display.h"
#include "display/intel_pch_refclk.h"
#include "display/intel_pps.h"
#include "display/intel_psr.h"
#include "display/intel_snps_phy.h"
#include "display/intel_tc.h"
#include "display/intel_vdsc.h"
#include "display/intel_vrr.h"
#include "display/skl_scaler.h"
#include "display/skl_universal_plane.h"
#include "display/skl_watermark.h"
#include "display/vlv_dsi.h"
#include "display/vlv_dsi_pll.h"
#include <drm/display/drm_dp_helper.h>
#include <drm/display/drm_dp_mst_helper.h>
#include <drm/display/drm_dsc_helper.h>
#include <drm/drm_edid.h>

static void excluded(const char *what)
{
    ciuki_i915_log("[i915] excluded display path reached: %s\n", what);
    ciuki_i915_fault("excluded_path");
}

/* ---- display/g4x_dp.h ---- */
bool g4x_dp_init(struct drm_i915_private *dev_priv, i915_reg_t output_reg, enum port port) { excluded("g4x_dp_init"); return false; }
/* ---- display/g4x_hdmi.h ---- */
void g4x_hdmi_init(struct drm_i915_private *dev_priv, i915_reg_t hdmi_reg, enum port port) { excluded("g4x_hdmi_init"); }
/* ---- display/hsw_ips.h ---- */
bool hsw_crtc_state_ips_capable(const struct intel_crtc_state *crtc_state) { excluded("hsw_crtc_state_ips_capable"); return false; }
bool hsw_crtc_supports_ips(struct intel_crtc *crtc) { excluded("hsw_crtc_supports_ips"); return false; }
int hsw_ips_compute_config(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("hsw_ips_compute_config"); return -ENODEV; }
/* ABSENT: hsw_ips.c: !crtc_state->ips_enabled. */
bool hsw_ips_disable(const struct intel_crtc_state *crtc_state) { return false; }
void hsw_ips_get_config(struct intel_crtc_state *crtc_state) { excluded("hsw_ips_get_config"); }
/* ABSENT: hsw_ips.c: !new_crtc_state->ips_enabled. */
void hsw_ips_post_update(struct intel_atomic_state *state, struct intel_crtc *crtc) { }
/* ABSENT: hsw_ips.c: !old_crtc_state->ips_enabled. */
bool hsw_ips_pre_update(struct intel_atomic_state *state, struct intel_crtc *crtc) { return false; }
/* ---- display/icl_dsi.h ---- */
void icl_dsi_frame_update(struct intel_crtc_state *crtc_state) { excluded("icl_dsi_frame_update"); }
void icl_dsi_init(struct drm_i915_private *i915) { excluded("icl_dsi_init"); }
/* ---- display/intel_audio.h ---- */
/* ABSENT: intel_audio.c: IS_DG2 only. */
void intel_audio_cdclk_change_post(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_audio.c: IS_DG2 only. */
void intel_audio_cdclk_change_pre(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_audio.c: nothing was registered. */
void intel_audio_deinit(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_audio.c: no audio codec hooks before G4X. */
void intel_audio_hooks_init(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_audio.c: the HDMI/DP audio component; no such output. */
void intel_audio_init(struct drm_i915_private *dev_priv) { }
/* ---- display/intel_combo_phy.h ---- */
void intel_combo_phy_init(struct drm_i915_private *dev_priv) { excluded("intel_combo_phy_init"); }
void intel_combo_phy_uninit(struct drm_i915_private *dev_priv) { excluded("intel_combo_phy_uninit"); }
/* ---- display/intel_ddi.h ---- */
void hsw_ddi_disable_clock(struct intel_encoder *encoder) { excluded("hsw_ddi_disable_clock"); }
void hsw_ddi_enable_clock(struct intel_encoder *encoder, const struct intel_crtc_state *crtc_state) { excluded("hsw_ddi_enable_clock"); }
void hsw_ddi_get_config(struct intel_encoder *encoder, struct intel_crtc_state *crtc_state) { excluded("hsw_ddi_get_config"); }
bool hsw_ddi_is_clock_enabled(struct intel_encoder *encoder) { excluded("hsw_ddi_is_clock_enabled"); return false; }
void intel_ddi_disable_pipe_clock(const struct intel_crtc_state *crtc_state) { excluded("intel_ddi_disable_pipe_clock"); }
void intel_ddi_disable_transcoder_func(const struct intel_crtc_state *crtc_state) { excluded("intel_ddi_disable_transcoder_func"); }
void intel_ddi_enable_pipe_clock(struct intel_encoder *encoder, const struct intel_crtc_state *crtc_state) { excluded("intel_ddi_enable_pipe_clock"); }
void intel_ddi_enable_transcoder_func(struct intel_encoder *encoder, const struct intel_crtc_state *crtc_state) { excluded("intel_ddi_enable_transcoder_func"); }
bool intel_ddi_get_hw_state(struct intel_encoder *encoder, enum pipe *pipe) { excluded("intel_ddi_get_hw_state"); return false; }
void intel_ddi_init(struct drm_i915_private *dev_priv, enum port port) { excluded("intel_ddi_init"); }
void intel_ddi_sanitize_encoder_pll_mapping(struct intel_encoder *encoder) { excluded("intel_ddi_sanitize_encoder_pll_mapping"); }
/* ---- display/intel_ddi_buf_trans.h ---- */
void intel_ddi_buf_trans_init(struct intel_encoder *encoder) { excluded("intel_ddi_buf_trans_init"); }
/* ---- display/intel_dkl_phy.h ---- */
u32 intel_dkl_phy_read(struct drm_i915_private *i915, i915_reg_t reg, int ln) { excluded("intel_dkl_phy_read"); return 0; }
/* ---- display/intel_dmc.h ---- */
void assert_dmc_loaded(struct drm_i915_private *i915) { excluded("assert_dmc_loaded"); }
void intel_dmc_disable_program(struct drm_i915_private *i915) { excluded("intel_dmc_disable_program"); }
/* ABSENT: intel_dmc.c: no DMC. */
bool intel_dmc_has_payload(struct drm_i915_private *i915) { return false; }
void intel_dmc_load_program(struct drm_i915_private *i915) { excluded("intel_dmc_load_program"); }
/* ABSENT: intel_dmc.c: !HAS_DMC. */
void intel_dmc_ucode_fini(struct drm_i915_private *i915) { }
/* ABSENT: intel_dmc.c: !HAS_DMC (the work item it initialises is never queued). */
void intel_dmc_ucode_init(struct drm_i915_private *i915) { }
/* ---- display/intel_dp.h ---- */
bool intel_dp_is_port_edp(struct drm_i915_private *dev_priv, enum port port) { excluded("intel_dp_is_port_edp"); return false; }
u32 intel_dp_mode_to_fec_clock(u32 mode_clock) { excluded("intel_dp_mode_to_fec_clock"); return 0; }
/* ABSENT: intel_dp.c: !HAS_DP_MST. */
void intel_dp_mst_suspend(struct drm_i915_private *dev_priv) { }
/* ---- display/intel_dp_aux_backlight.h ---- */
int intel_dp_aux_init_backlight_funcs(struct intel_connector *intel_connector) { excluded("intel_dp_aux_init_backlight_funcs"); return -ENODEV; }
/* ---- display/intel_dp_mst.h ---- */
/* ABSENT: intel_dp_mst.c 1068-1095: no connector has an mst_port. */
int intel_dp_mst_add_topology_state_for_crtc(struct intel_atomic_state *state, struct intel_crtc *crtc) { return 0; }
bool intel_dp_mst_is_slave_trans(const struct intel_crtc_state *crtc_state)
{
    /* intel_dp_mst.c 1011-1015, verbatim (a pure predicate of the state). */
    return crtc_state->mst_master_transcoder != INVALID_TRANSCODER &&
           crtc_state->mst_master_transcoder != crtc_state->cpu_transcoder;
}
/* ---- display/intel_dpio_phy.h ---- */
void bxt_ddi_phy_init(struct drm_i915_private *dev_priv, enum dpio_phy phy) { excluded("bxt_ddi_phy_init"); }
bool bxt_ddi_phy_is_enabled(struct drm_i915_private *dev_priv, enum dpio_phy phy) { excluded("bxt_ddi_phy_is_enabled"); return false; }
void bxt_ddi_phy_uninit(struct drm_i915_private *dev_priv, enum dpio_phy phy) { excluded("bxt_ddi_phy_uninit"); }
bool bxt_ddi_phy_verify_state(struct drm_i915_private *dev_priv, enum dpio_phy phy) { excluded("bxt_ddi_phy_verify_state"); return false; }
/* ---- display/intel_dpll_mgr.h ---- */
void assert_shared_dpll(struct drm_i915_private *dev_priv, struct intel_shared_dpll *pll, bool state) { excluded("assert_shared_dpll"); }
int intel_compute_shared_dplls(struct intel_atomic_state *state, struct intel_crtc *crtc, struct intel_encoder *encoder) { excluded("intel_compute_shared_dplls"); return -ENODEV; }
/* ABSENT: intel_dpll_mgr.c: crtc_state->shared_dpll is NULL. */
void intel_disable_shared_dpll(const struct intel_crtc_state *crtc_state) { }
void intel_dpll_dump_hw_state(struct drm_i915_private *dev_priv, const struct intel_dpll_hw_state *hw_state)
{
    /* intel_dpll_mgr.c 4464-4475: the fallback "for platforms that don't
     * use the shared dpll infrastructure". */
    drm_dbg_kms(&dev_priv->drm, "dpll_hw_state: dpll: 0x%x, dpll_md: 0x%x, fp0: 0x%x, fp1: 0x%x\n",
                hw_state->dpll, hw_state->dpll_md, hw_state->fp0, hw_state->fp1);
}
/* ABSENT: intel_dpll_mgr.c: num_shared_dpll is 0. */
void intel_dpll_readout_hw_state(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_dpll_mgr.c: num_shared_dpll is 0. */
void intel_dpll_sanitize_state(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_dpll_mgr.c: no dpll manager. */
void intel_dpll_update_ref_clks(struct drm_i915_private *dev_priv) { }
void intel_enable_shared_dpll(const struct intel_crtc_state *crtc_state) { excluded("intel_enable_shared_dpll"); }
/* ABSENT: intel_dpll_mgr.c: no dpll manager ("called for every platform having a compute_clock hook"). */
void intel_release_shared_dplls(struct intel_atomic_state *state, struct intel_crtc *crtc) { }
int intel_reserve_shared_dplls(struct intel_atomic_state *state, struct intel_crtc *crtc, struct intel_encoder *encoder) { excluded("intel_reserve_shared_dplls"); return -ENODEV; }
void intel_shared_dpll_init(struct drm_i915_private *dev_priv)
{
    /* intel_dpll_mgr.c 4195-4215: no platform manager matches gen2/gen3. */
    dev_priv->display.dpll.num_shared_dpll = 0;
}
/* ABSENT: intel_dpll_mgr.c: neither state has a shared_dpll. */
void intel_shared_dpll_state_verify(struct intel_crtc *crtc, struct intel_crtc_state *old_crtc_state, struct intel_crtc_state *new_crtc_state) { }
/* ABSENT: intel_dpll_mgr.c: !state->dpll_set. */
void intel_shared_dpll_swap_state(struct intel_atomic_state *state) { }
/* ABSENT: intel_dpll_mgr.c: num_shared_dpll is 0. */
void intel_shared_dpll_verify_disabled(struct drm_i915_private *i915) { }
/* ---- display/intel_dpt.h ---- */
struct i915_address_space *intel_dpt_create(struct intel_framebuffer *fb) { excluded("intel_dpt_create"); return NULL; }
void intel_dpt_destroy(struct i915_address_space *vm) { excluded("intel_dpt_destroy"); }
struct i915_vma *intel_dpt_pin(struct i915_address_space *vm) { excluded("intel_dpt_pin"); return NULL; }
void intel_dpt_unpin(struct i915_address_space *vm) { excluded("intel_dpt_unpin"); }
/* ---- display/intel_drrs.h ---- */
void intel_crtc_drrs_init(struct intel_crtc *crtc)
{
    /* intel_drrs.c 294-299 without the downclock work (its function is the
     * unit's own; never queued: no panel has DRRS, intel_drrs_activate). */
    mutex_init(&crtc->drrs.mutex);
    crtc->drrs.cpu_transcoder = INVALID_TRANSCODER;
}
/* ABSENT: intel_drrs.c: !crtc_state->has_drrs. */
void intel_drrs_activate(const struct intel_crtc_state *crtc_state) { }
/* ABSENT: intel_drrs.c: !crtc_state->has_drrs. */
void intel_drrs_deactivate(const struct intel_crtc_state *crtc_state) { }
/* ABSENT: intel_drrs.c: no CRTC has DRRS frontbuffer bits. */
void intel_drrs_flush(struct drm_i915_private *dev_priv, unsigned int frontbuffer_bits) { }
/* ABSENT: intel_drrs.c: no CRTC has DRRS frontbuffer bits. */
void intel_drrs_invalidate(struct drm_i915_private *dev_priv, unsigned int frontbuffer_bits) { }
const char *intel_drrs_type_str(enum drrs_type drrs_type)
{
    /* intel_drrs.c 50-62, verbatim (intel_panel_init prints it). */
    static const char * const str[] = {
        [DRRS_TYPE_NONE] = "none",
        [DRRS_TYPE_STATIC] = "static",
        [DRRS_TYPE_SEAMLESS] = "seamless",
    };

    if (drrs_type >= ARRAY_SIZE(str))
        return "<invalid>";

    return str[drrs_type];
}
/* ---- display/intel_dsb.h ---- */
/* ABSENT: intel_dsb.c: no crtc_state->dsb. */
void intel_dsb_cleanup(struct intel_crtc_state *crtc_state) { }
void intel_dsb_commit(const struct intel_crtc_state *crtc_state) { excluded("intel_dsb_commit"); }
void intel_dsb_indexed_reg_write(const struct intel_crtc_state *crtc_state, i915_reg_t reg, u32 val) { excluded("intel_dsb_indexed_reg_write"); }
/* ABSENT: intel_dsb.c: !HAS_DSB. */
void intel_dsb_prepare(struct intel_crtc_state *crtc_state) { }
void intel_dsb_reg_write(const struct intel_crtc_state *crtc_state, i915_reg_t reg, u32 val) { excluded("intel_dsb_reg_write"); }
/* ---- display/intel_dsi_dcs_backlight.h ---- */
int intel_dsi_dcs_init_backlight_funcs(struct intel_connector *intel_connector) { excluded("intel_dsi_dcs_init_backlight_funcs"); return -ENODEV; }
/* ---- display/intel_fdi.h ---- */
void assert_fdi_rx_disabled(struct drm_i915_private *i915, enum pipe pipe) { excluded("assert_fdi_rx_disabled"); }
void assert_fdi_rx_pll_disabled(struct drm_i915_private *i915, enum pipe pipe) { excluded("assert_fdi_rx_pll_disabled"); }
void assert_fdi_rx_pll_enabled(struct drm_i915_private *i915, enum pipe pipe) { excluded("assert_fdi_rx_pll_enabled"); }
void assert_fdi_tx_disabled(struct drm_i915_private *i915, enum pipe pipe) { excluded("assert_fdi_tx_disabled"); }
void assert_fdi_tx_pll_enabled(struct drm_i915_private *i915, enum pipe pipe) { excluded("assert_fdi_tx_pll_enabled"); }
void hsw_fdi_disable(struct intel_encoder *encoder) { excluded("hsw_fdi_disable"); }
void hsw_fdi_link_train(struct intel_encoder *encoder, const struct intel_crtc_state *crtc_state) { excluded("hsw_fdi_link_train"); }
int ilk_fdi_compute_config(struct intel_crtc *intel_crtc, struct intel_crtc_state *pipe_config) { excluded("ilk_fdi_compute_config"); return -ENODEV; }
/* ABSENT: intel_fdi.c: ILK/SNB/IVB only. */
void intel_fdi_init_hook(struct drm_i915_private *dev_priv) { }
int intel_fdi_link_freq(struct drm_i915_private *i915, const struct intel_crtc_state *pipe_config) { excluded("intel_fdi_link_freq"); return -ENODEV; }
/* ABSENT: intel_fdi.c: ILK/SNB/IVB only. */
void intel_fdi_pll_freq_update(struct drm_i915_private *i915) { }
/* ---- display/intel_hdcp.h ---- */
/* ABSENT: intel_hdcp.c 2484-2523: no connector has the content-protection property, so old and new values are equal. */
void intel_hdcp_atomic_check(struct drm_connector *connector, struct drm_connector_state *old_state, struct drm_connector_state *new_state) { }
/* ABSENT: intel_hdcp.c: no hdcp->shim. */
void intel_hdcp_cleanup(struct intel_connector *connector) { }
/* ABSENT: intel_hdcp.c: the component was never added. */
void intel_hdcp_component_fini(struct drm_i915_private *dev_priv) { }
/* ABSENT: intel_hdcp.c: !is_hdcp2_supported. */
void intel_hdcp_component_init(struct drm_i915_private *dev_priv) { }
/* ---- display/intel_hdmi.h ---- */
u32 intel_hdmi_infoframe_enable(unsigned int type)
{
    /* intel_hdmi.c 580-600, verbatim but for one (int) cast the glue's
     * -Wsign-compare asks for: the bit of an infoframe type in
     * crtc_state->infoframes.enable (intel_pipe_config_compare and the state
     * dump test it on every platform). */
    static const u8 infoframe_type_to_idx[] = {
        HDMI_PACKET_TYPE_GENERAL_CONTROL,
        HDMI_PACKET_TYPE_GAMUT_METADATA,
        DP_SDP_VSC,
        HDMI_INFOFRAME_TYPE_AVI,
        HDMI_INFOFRAME_TYPE_SPD,
        HDMI_INFOFRAME_TYPE_VENDOR,
        HDMI_INFOFRAME_TYPE_DRM,
    };
    int i;

    for (i = 0; i < (int)ARRAY_SIZE(infoframe_type_to_idx); i++) {
        if (infoframe_type_to_idx[i] == type)
            return BIT(i);
    }

    return 0;
}
bool intel_hdmi_limited_color_range(const struct intel_crtc_state *crtc_state, const struct drm_connector_state *conn_state)
{
    /* intel_hdmi.c 2148-2174, verbatim (SDVO HDMI outputs:
     * intel_sdvo_limited_color_range). */
    const struct intel_digital_connector_state *intel_conn_state =
        to_intel_digital_connector_state(conn_state);
    const struct drm_display_mode *adjusted_mode =
        &crtc_state->hw.adjusted_mode;

    /*
     * Our YCbCr output is always limited range.
     * crtc_state->limited_color_range only applies to RGB,
     * and it must never be set for YCbCr or we risk setting
     * some conflicting bits in PIPECONF which will mess up
     * the colors on the monitor.
     */
    if (crtc_state->output_format != INTEL_OUTPUT_FORMAT_RGB)
        return false;

    if (intel_conn_state->broadcast_rgb == INTEL_BROADCAST_RGB_AUTO) {
        /* See CEA-861-E - 5.1 Default Encoding Parameters */
        return crtc_state->has_hdmi_sink &&
            drm_default_rgb_quant_range(adjusted_mode) ==
            HDMI_QUANTIZATION_RANGE_LIMITED;
    } else {
        return intel_conn_state->broadcast_rgb == INTEL_BROADCAST_RGB_LIMITED;
    }
}
/* ---- display/intel_lpe_audio.h ---- */
void intel_lpe_audio_irq_handler(struct drm_i915_private *dev_priv) { excluded("intel_lpe_audio_irq_handler"); }
/* ---- display/intel_overlay.h ---- */
/* ABSENT: no overlay object. */
void intel_overlay_cleanup(struct drm_i915_private *dev_priv) { }
/* ABSENT: deferred to P4e: display.overlay stays NULL, as upstream without HAS_OVERLAY. */
void intel_overlay_setup(struct drm_i915_private *dev_priv) { }
int intel_overlay_switch_off(struct intel_overlay *overlay) { excluded("intel_overlay_switch_off"); return -ENODEV; }
/* ---- display/intel_pch_display.h ---- */
void ilk_pch_disable(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("ilk_pch_disable"); }
void ilk_pch_enable(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("ilk_pch_enable"); }
void ilk_pch_get_config(struct intel_crtc_state *crtc_state) { excluded("ilk_pch_get_config"); }
void ilk_pch_post_disable(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("ilk_pch_post_disable"); }
void ilk_pch_pre_enable(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("ilk_pch_pre_enable"); }
enum pipe intel_crtc_pch_transcoder(struct intel_crtc *crtc) { excluded("intel_crtc_pch_transcoder"); return 0; }
/* ABSENT: intel_pch_display.c 22-27: PCH IBX/CPT/LPT-H only. */
bool intel_has_pch_trancoder(struct drm_i915_private *i915, enum pipe pch_transcoder) { return false; }
/* ABSENT: intel_pch_display.c: HAS_PCH_IBX only. */
void intel_pch_sanitize(struct drm_i915_private *i915) { }
void lpt_pch_disable(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("lpt_pch_disable"); }
void lpt_pch_enable(struct intel_atomic_state *state, struct intel_crtc *crtc) { excluded("lpt_pch_enable"); }
void lpt_pch_get_config(struct intel_crtc_state *crtc_state) { excluded("lpt_pch_get_config"); }
/* ---- display/intel_pch_refclk.h ---- */
/* ABSENT: intel_pch_refclk.c: PCH IBX/CPT/LPT only. */
void intel_init_pch_refclk(struct drm_i915_private *dev_priv) { }
void lpt_disable_clkout_dp(struct drm_i915_private *dev_priv) { excluded("lpt_disable_clkout_dp"); }
int lpt_iclkip(const struct intel_crtc_state *crtc_state) { excluded("lpt_iclkip"); return -ENODEV; }
/* ---- display/intel_pps.h ---- */
void assert_pps_unlocked(struct drm_i915_private *i915, enum pipe pipe)
{
    /* intel_pps.c 1498-1554, the branch of a chip without PCH that is not
     * VLV/CHV (i9xx_enable_pll asserts it on the mobile chips). */
    struct drm_i915_private *dev_priv = i915;
    enum pipe panel_pipe = INVALID_PIPE;
    bool locked = true;
    u32 port_sel, val;

    if (drm_WARN_ON(&dev_priv->drm, HAS_DDI(dev_priv)))
        return;

    port_sel = intel_de_read(dev_priv, PP_ON_DELAYS(0)) & PANEL_PORT_SELECT_MASK;
    drm_WARN_ON(&dev_priv->drm, port_sel != PANEL_PORT_SELECT_LVDS);
    intel_lvds_port_enabled(dev_priv, LVDS, &panel_pipe);

    val = intel_de_read(dev_priv, PP_CONTROL(0));
    if (!(val & PANEL_POWER_ON) ||
        ((val & PANEL_UNLOCK_MASK) == PANEL_UNLOCK_REGS))
        locked = false;

    I915_STATE_WARN(panel_pipe == pipe && locked,
                    "panel assertion failure, pipe %c regs locked\n",
                    pipe_name(pipe));
}
void intel_pps_backlight_power(struct intel_connector *connector, bool enable) { excluded("intel_pps_backlight_power"); }
void intel_pps_reset_all(struct drm_i915_private *i915) { excluded("intel_pps_reset_all"); }
void intel_pps_setup(struct drm_i915_private *i915)
{
    /* intel_pps.c 1488-1496: the panel power sequencer of a GMCH chip
     * (the LVDS code addresses PP_STATUS/PP_CONTROL through it). */
    i915->display.pps.mmio_base = PPS_BASE;
}
void intel_pps_unlock_regs_wa(struct drm_i915_private *i915)
{
    /* intel_pps.c 1464-1486 for a chip that is neither DDI nor VLV/CHV: one
     * sequencer ("to be sure apply it everywhere where registers can be
     * write protected"). */
    struct drm_i915_private *dev_priv = i915;   /* the register macros name it */
    u32 val;

    if (!HAS_DISPLAY(dev_priv) || HAS_DDI(dev_priv))
        return;

    val = intel_de_read(dev_priv, PP_CONTROL(0));
    val = (val & ~PANEL_UNLOCK_MASK) | PANEL_UNLOCK_REGS;
    intel_de_write(dev_priv, PP_CONTROL(0), val);
}
/* ---- display/intel_psr.h ---- */
/* ABSENT: intel_psr.c: !crtc_state->enable_psr2_sel_fetch. */
void intel_psr2_disable_plane_sel_fetch(struct intel_plane *plane, const struct intel_crtc_state *crtc_state) { }
/* ABSENT: intel_psr.c: !crtc_state->enable_psr2_sel_fetch. */
void intel_psr2_program_plane_sel_fetch(struct intel_plane *plane, const struct intel_crtc_state *crtc_state, const struct intel_plane_state *plane_state, int color_plane) { }
/* ABSENT: intel_psr.c: !crtc_state->enable_psr2_sel_fetch. */
void intel_psr2_program_trans_man_trk_ctl(const struct intel_crtc_state *crtc_state) { }
/* ABSENT: intel_psr.c: !crtc_state->enable_psr2_sel_fetch. */
int intel_psr2_sel_fetch_update(struct intel_atomic_state *state, struct intel_crtc *crtc) { return 0; }
/* ABSENT: intel_psr.c: no encoder with PSR. */
void intel_psr_flush(struct drm_i915_private *dev_priv, unsigned frontbuffer_bits, enum fb_op_origin origin) { }
/* ABSENT: intel_psr.c: no encoder with PSR. */
void intel_psr_invalidate(struct drm_i915_private *dev_priv, unsigned frontbuffer_bits, enum fb_op_origin origin) { }
void intel_psr_irq_handler(struct intel_dp *intel_dp, u32 psr_iir) { excluded("intel_psr_irq_handler"); }
/* ABSENT: intel_psr.c: !crtc_state->has_psr. */
void intel_psr_lock(const struct intel_crtc_state *crtc_state) { }
void intel_psr_pause(struct intel_dp *intel_dp) { excluded("intel_psr_pause"); }
/* ABSENT: intel_psr.c: !HAS_PSR. */
void intel_psr_post_plane_update(const struct intel_atomic_state *state) { }
/* ABSENT: intel_psr.c: !HAS_PSR. */
void intel_psr_pre_plane_update(struct intel_atomic_state *state, struct intel_crtc *crtc) { }
void intel_psr_resume(struct intel_dp *intel_dp) { excluded("intel_psr_resume"); }
/* ABSENT: intel_psr.c: !crtc_state->has_psr. */
void intel_psr_unlock(const struct intel_crtc_state *crtc_state) { }
/* ABSENT: intel_psr.c: !new_crtc_state->has_psr. */
void intel_psr_wait_for_idle_locked(const struct intel_crtc_state *new_crtc_state) { }
/* ---- display/intel_snps_phy.h ---- */
int intel_mpllb_calc_state(struct intel_crtc_state *crtc_state, struct intel_encoder *encoder) { excluded("intel_mpllb_calc_state"); return -ENODEV; }
/* ABSENT: intel_snps_phy.c: !IS_DG2. */
void intel_mpllb_state_verify(struct intel_atomic_state *state, struct intel_crtc_state *new_crtc_state) { }
void intel_snps_phy_wait_for_calibration(struct drm_i915_private *dev_priv) { excluded("intel_snps_phy_wait_for_calibration"); }
/* ---- display/intel_tc.h ---- */
bool intel_tc_cold_requires_aux_pw(struct intel_digital_port *dig_port) { excluded("intel_tc_cold_requires_aux_pw"); return false; }
bool intel_tc_port_in_tbt_alt_mode(struct intel_digital_port *dig_port) { excluded("intel_tc_port_in_tbt_alt_mode"); return false; }
/* ---- display/intel_vdsc.h ---- */
void intel_dsc_enable(const struct intel_crtc_state *crtc_state) { excluded("intel_dsc_enable"); }
void intel_dsc_get_config(struct intel_crtc_state *crtc_state) { excluded("intel_dsc_get_config"); }
enum intel_display_power_domain intel_dsc_power_domain(struct intel_crtc *crtc, enum transcoder cpu_transcoder) { excluded("intel_dsc_power_domain"); return 0; }
void intel_uncompressed_joiner_enable(const struct intel_crtc_state *crtc_state) { excluded("intel_uncompressed_joiner_enable"); }
/* ---- display/intel_vrr.h ---- */
/* ABSENT: intel_vrr.c: no CRTC changes uapi.vrr_enabled (no VRR property). */
void intel_vrr_check_modeset(struct intel_atomic_state *state) { }
void intel_vrr_get_config(struct intel_crtc *crtc, struct intel_crtc_state *crtc_state) { excluded("intel_vrr_get_config"); }
bool intel_vrr_is_push_sent(const struct intel_crtc_state *crtc_state) { excluded("intel_vrr_is_push_sent"); return false; }
/* ABSENT: intel_vrr.c: !crtc_state->vrr.enable. */
void intel_vrr_send_push(const struct intel_crtc_state *crtc_state) { }
/* ABSENT: only a debug print reads it without vrr.enable (intel_crtc_state_dump.c 245). */
int intel_vrr_vmax_vblank_start(const struct intel_crtc_state *crtc_state) { return 0; }
/* ABSENT: only a debug print reads it without vrr.enable (intel_crtc_state_dump.c 244). */
int intel_vrr_vmin_vblank_start(const struct intel_crtc_state *crtc_state) { return 0; }
/* ---- display/skl_scaler.h ---- */
int intel_atomic_setup_scalers(struct drm_i915_private *dev_priv, struct intel_crtc *intel_crtc, struct intel_crtc_state *crtc_state) { excluded("intel_atomic_setup_scalers"); return -ENODEV; }
void skl_detach_scalers(const struct intel_crtc_state *crtc_state) { excluded("skl_detach_scalers"); }
void skl_pfit_enable(const struct intel_crtc_state *crtc_state) { excluded("skl_pfit_enable"); }
int skl_update_scaler_crtc(struct intel_crtc_state *crtc_state) { excluded("skl_update_scaler_crtc"); return -ENODEV; }
int skl_update_scaler_plane(struct intel_crtc_state *crtc_state, struct intel_plane_state *plane_state) { excluded("skl_update_scaler_plane"); return -ENODEV; }
/* ---- display/skl_universal_plane.h ---- */
bool icl_is_hdr_plane(struct drm_i915_private *dev_priv, enum plane_id plane_id) { excluded("icl_is_hdr_plane"); return false; }
bool icl_is_nv12_y_plane(struct drm_i915_private *dev_priv, enum plane_id plane_id) { excluded("icl_is_nv12_y_plane"); return false; }
void skl_get_initial_plane_config(struct intel_crtc *crtc, struct intel_initial_plane_config *plane_config) { excluded("skl_get_initial_plane_config"); }
struct intel_plane *skl_universal_plane_create(struct drm_i915_private *dev_priv, enum pipe pipe, enum plane_id plane_id) { excluded("skl_universal_plane_create"); return NULL; }
/* ---- display/skl_watermark.h ---- */
bool intel_can_enable_sagv(struct drm_i915_private *i915, const struct intel_bw_state *bw_state) { excluded("intel_can_enable_sagv"); return false; }
static struct intel_global_state *intel_dbuf_duplicate_state(struct intel_global_obj *obj)
{
    struct intel_dbuf_state *dbuf_state;

    dbuf_state = kmemdup(obj->state, sizeof(*dbuf_state), GFP_KERNEL);
    if (!dbuf_state)
        return NULL;

    return &dbuf_state->base;
}
static void intel_dbuf_destroy_state(struct intel_global_obj *obj,
                                     struct intel_global_state *state)
{
    kfree(state);
}
static const struct intel_global_state_funcs intel_dbuf_funcs = {
    .atomic_duplicate_state = intel_dbuf_duplicate_state,
    .atomic_destroy_state = intel_dbuf_destroy_state,
};
int intel_dbuf_init(struct drm_i915_private *i915)
{
    /* skl_watermark.c 3300-3320 and 3335-3348, verbatim: the DBUF global
     * state exists on every platform (intel_modeset_setup.c records the
     * active pipes in it, 106 and 454), though only display 9+ computes
     * with it. */
    struct intel_dbuf_state *dbuf_state;

    dbuf_state = kzalloc(sizeof(*dbuf_state), GFP_KERNEL);
    if (!dbuf_state)
        return -ENOMEM;

    intel_atomic_global_obj_init(i915, &i915->display.dbuf.obj,
                                 &dbuf_state->base, &intel_dbuf_funcs);

    return 0;
}
/* ABSENT: skl_watermark.c: no DBUF state in the atomic state. */
void intel_dbuf_post_plane_update(struct intel_atomic_state *state) { }
/* ABSENT: skl_watermark.c: no DBUF state in the atomic state. */
void intel_dbuf_pre_plane_update(struct intel_atomic_state *state) { }
u8 intel_enabled_dbuf_slices_mask(struct drm_i915_private *i915) { excluded("intel_enabled_dbuf_slices_mask"); return 0; }
/* ABSENT: skl_watermark.c: !HAS_MBUS_JOINING. */
void intel_mbus_dbox_update(struct intel_atomic_state *state) { }
/* ABSENT: skl_watermark.c: !intel_has_sagv (display 9+). */
void intel_sagv_post_plane_update(struct intel_atomic_state *state) { }
/* ABSENT: skl_watermark.c: !intel_has_sagv (display 9+). */
void intel_sagv_pre_plane_update(struct intel_atomic_state *state) { }
/* ABSENT: skl_watermark.c: DISPLAY_VER < 9. */
void intel_wm_state_verify(struct intel_crtc *crtc, struct intel_crtc_state *new_crtc_state) { }
bool skl_ddb_allocation_overlaps(const struct skl_ddb_entry *ddb, const struct skl_ddb_entry *entries, int num_entries, int ignore_idx) { excluded("skl_ddb_allocation_overlaps"); return false; }
u32 skl_ddb_dbuf_slice_mask(struct drm_i915_private *i915, const struct skl_ddb_entry *entry) { excluded("skl_ddb_dbuf_slice_mask"); return 0; }
bool skl_watermark_ipc_enabled(struct drm_i915_private *i915) { excluded("skl_watermark_ipc_enabled"); return false; }
/* ABSENT: skl_watermark.c: !HAS_IPC. */
void skl_watermark_ipc_init(struct drm_i915_private *i915) { }
/* ABSENT: skl_watermark.c: !HAS_IPC. */
void skl_watermark_ipc_update(struct drm_i915_private *i915) { }
void skl_wm_get_hw_state(struct drm_i915_private *i915) { excluded("skl_wm_get_hw_state"); }
void skl_wm_init(struct drm_i915_private *i915) { excluded("skl_wm_init"); }
void skl_wm_sanitize(struct drm_i915_private *i915) { excluded("skl_wm_sanitize"); }
void skl_write_cursor_wm(struct intel_plane *plane, const struct intel_crtc_state *crtc_state) { excluded("skl_write_cursor_wm"); }
/* ---- display/vlv_dsi.h ---- */
void vlv_dsi_init(struct drm_i915_private *dev_priv) { excluded("vlv_dsi_init"); }
/* ---- display/vlv_dsi_pll.h ---- */
void assert_dsi_pll_enabled(struct drm_i915_private *i915) { excluded("assert_dsi_pll_enabled"); }
bool bxt_dsi_pll_is_enabled(struct drm_i915_private *dev_priv) { excluded("bxt_dsi_pll_is_enabled"); return false; }
/* ---- gem/i915_gem_object.h ---- */
/* ABSENT: gem/i915_gem_shmem.c: no object of the port has shmem pages (region.c); i915_gem_object_attach_phys then answers -EINVAL. */
bool i915_gem_object_is_shmem(const struct drm_i915_gem_object *obj) { return false; }
void i915_gem_object_put_pages_shmem(struct drm_i915_gem_object *obj, struct sg_table *pages) { excluded("i915_gem_object_put_pages_shmem"); }
/* ---- gem/i915_gem_shrinker.h ---- */
/* ABSENT: gem/i915_gem_shrinker.c: nothing is reclaimable (excluded.c i915_gem_shrink). */
unsigned long i915_gem_shrink_all(struct drm_i915_private *i915) { return 0; }
/* ---- gem/i915_gem_ttm_pm.h ---- */
int i915_ttm_backup_region(struct intel_memory_region *mr, u32 flags) { excluded("i915_ttm_backup_region"); return -ENODEV; }
void i915_ttm_recover_region(struct intel_memory_region *mr) { excluded("i915_ttm_recover_region"); }
int i915_ttm_restore_region(struct intel_memory_region *mr, u32 flags) { excluded("i915_ttm_restore_region"); return -ENODEV; }
/* ---- gt/intel_gt_irq.h ---- */
void gen11_gt_irq_handler(struct intel_gt *gt, const u32 master_ctl) { excluded("gen11_gt_irq_handler"); }
void gen11_gt_irq_postinstall(struct intel_gt *gt) { excluded("gen11_gt_irq_postinstall"); }
void gen11_gt_irq_reset(struct intel_gt *gt) { excluded("gen11_gt_irq_reset"); }
void gen5_gt_irq_handler(struct intel_gt *gt, u32 gt_iir) { excluded("gen5_gt_irq_handler"); }
void gen5_gt_irq_postinstall(struct intel_gt *gt) { excluded("gen5_gt_irq_postinstall"); }
void gen5_gt_irq_reset(struct intel_gt *gt) { excluded("gen5_gt_irq_reset"); }
void gen6_gt_irq_handler(struct intel_gt *gt, u32 gt_iir) { excluded("gen6_gt_irq_handler"); }
void gen8_gt_irq_handler(struct intel_gt *gt, u32 master_ctl) { excluded("gen8_gt_irq_handler"); }
void gen8_gt_irq_postinstall(struct intel_gt *gt) { excluded("gen8_gt_irq_postinstall"); }
void gen8_gt_irq_reset(struct intel_gt *gt) { excluded("gen8_gt_irq_reset"); }
/* ---- gt/intel_rps.h ---- */
void gen5_rps_irq_handler(struct intel_rps *rps) { excluded("gen5_rps_irq_handler"); }
void gen6_rps_irq_handler(struct intel_rps *rps, u32 pm_iir) { excluded("gen6_rps_irq_handler"); }
/* ABSENT: gt/intel_rps.c: GRAPHICS_VER < 6. */
void intel_rps_mark_interactive(struct intel_rps *rps, bool interactive) { }
/* ---- intel_pcode.h ---- */
int skl_pcode_request(struct intel_uncore *uncore, u32 mbox, u32 request, u32 reply_mask, u32 reply, int timeout_base_ms) { excluded("skl_pcode_request"); return -ENODEV; }
int snb_pcode_read(struct intel_uncore *uncore, u32 mbox, u32 *val, u32 *val1) { excluded("snb_pcode_read"); return -ENODEV; }
int snb_pcode_write_timeout(struct intel_uncore *uncore, u32 mbox, u32 val, int fast_timeout_us, int slow_timeout_ms) { excluded("snb_pcode_write_timeout"); return -ENODEV; }
/* ---- intel_runtime_pm.h ---- */
intel_wakeref_t intel_runtime_pm_get_raw(struct intel_runtime_pm *rpm) { return -1; }   /* granted, as intel_runtime_pm_get (excluded.c) */
/* ABSENT: intel_runtime_pm.c: the device stays powered (excluded.c). */
void intel_runtime_pm_put_raw(struct intel_runtime_pm *rpm, intel_wakeref_t wref) { }
/* ---- vlv_sideband.h ---- */
u32 vlv_bunit_read(struct drm_i915_private *i915, u32 reg) { excluded("vlv_bunit_read"); return 0; }
void vlv_bunit_write(struct drm_i915_private *i915, u32 reg, u32 val) { excluded("vlv_bunit_write"); }
u32 vlv_cck_read(struct drm_i915_private *i915, u32 reg) { excluded("vlv_cck_read"); return 0; }
void vlv_cck_write(struct drm_i915_private *i915, u32 reg, u32 val) { excluded("vlv_cck_write"); }
u32 vlv_dpio_read(struct drm_i915_private *i915, enum pipe pipe, int reg) { excluded("vlv_dpio_read"); return 0; }
void vlv_dpio_write(struct drm_i915_private *i915, enum pipe pipe, int reg, u32 val) { excluded("vlv_dpio_write"); }
void vlv_iosf_sb_get(struct drm_i915_private *i915, unsigned long ports) { excluded("vlv_iosf_sb_get"); }
void vlv_iosf_sb_put(struct drm_i915_private *i915, unsigned long ports) { excluded("vlv_iosf_sb_put"); }
u32 vlv_punit_read(struct drm_i915_private *i915, u32 addr) { excluded("vlv_punit_read"); return 0; }
int vlv_punit_write(struct drm_i915_private *i915, u32 addr, u32 val) { excluded("vlv_punit_write"); return -ENODEV; }
/* ---- drm/display/drm_dp_helper.h ---- */
/* ABSENT: a log helper. */
void drm_dp_vsc_sdp_log(const char *level, struct device *dev, const struct drm_dp_vsc_sdp *vsc) { }
/* ---- drm/display/drm_dp_mst_helper.h ---- */
/* ABSENT: drm_dp_mst_topology.c: no MST topology state in any atomic state. */
int drm_dp_mst_atomic_check(struct drm_atomic_state *state) { return 0; }
/* ABSENT: the atomic_commit_setup hook: no MST topology state. */
int drm_dp_mst_atomic_setup_commit(struct drm_atomic_state *state) { return 0; }
/* ABSENT: no MST topology state. */
void drm_dp_mst_atomic_wait_for_dependencies(struct drm_atomic_state *state) { }
void drm_dp_mst_put_port_malloc(struct drm_dp_mst_port *port) { excluded("drm_dp_mst_put_port_malloc"); }
/* ---- drm/display/drm_dsc_helper.h ---- */
int drm_dsc_dp_rc_buffer_size(u8 rc_buffer_block_size, u8 rc_buffer_size)
{
    /* drivers/gpu/drm/display/drm_dsc_helper.c 61-77, verbatim (the VBT
     * parser's fill_dsc: data-driven, so answered rather than excluded). */
    int size = 1024 * (rc_buffer_size + 1);

    switch (rc_buffer_block_size) {
    case DP_DSC_RC_BUF_BLK_SIZE_1:
        return 1 * size;
    case DP_DSC_RC_BUF_BLK_SIZE_4:
        return 4 * size;
    case DP_DSC_RC_BUF_BLK_SIZE_16:
        return 16 * size;
    case DP_DSC_RC_BUF_BLK_SIZE_64:
        return 64 * size;
    default:
        return 0;
    }
}
