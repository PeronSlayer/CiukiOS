/* SPDX-License-Identifier: MIT
 * fx-chromeh6 part 4: see chrome9_compat.h.  chrome9_u_init_pipe_screen_caps()
 * is Mesa 26.2.2 u_init_pipe_screen_caps() (src/gallium/auxiliary/util/
 * u_screen.c:41-197, Copyright 2018 Broadcom, MIT) with its record passed
 * explicitly; chrome9_tgsi_exec_init_shader_caps() is Mesa 26.2.2
 * tgsi_exec_init_shader_caps() (tgsi/tgsi_exec.h:436-460, MIT; the
 * TGSI_EXEC_* limits are equal in 21.3.9 and 26.2.2, PIPE_MAX_SHADER_IMAGES is
 * 32 in 21.3.9 and 64 in 26.2.2 and only bounds a cap the driver zeroes).
 * chrome9_create_surface() and chrome9_surface_destroy() are the 21.3.9
 * hooks the 26.2.2 driver lacks, as 21.3.9 softpipe implements them
 * (drivers/softpipe/sp_texture.c:290-342, MIT).
 * chrome9_u_default_clear_texture() is Mesa 26.2.2 u_default_clear_texture()
 * and util_clear_texture_as_surface() (util/u_surface.c:592-695, MIT) on
 * 21.3.9's created surfaces; its software fallback is 21.3.9
 * util_clear_texture(), 26.2.2 util_clear_texture_sw() without the 64-bit
 * integer formats this driver never allocates.
 *
 * The three query switches are generated from the 21.3.9 enums
 * (p_defines.h:733 pipe_cap, 1032 pipe_capf, 1046 pipe_shader_cap): a cap
 * whose lower-case name is a 26.2.2 record field returns that field, renamed
 * caps return their 26.2.2 successor, and caps that 26.2.2 removed return the
 * behaviour 26.2.2 hard-codes (named) or the 21.3.9 u_screen.c default, which
 * equals 26.2.2's state-tracker behaviour for a NIR driver without them. */
#include <assert.h>
#include <string.h>

#include "pipe/p_context.h"
#include "pipe/p_screen.h"
#include "pipe/p_state.h"
#include "draw/draw_fs.h"
#include "draw/draw_private.h"
#include "tgsi/tgsi_exec.h"
#include "util/format/u_format.h"
#include "util/u_debug.h"
#include "util/u_inlines.h"
#include "util/u_surface.h"
#include "util/u_math.h"
#include "util/u_memory.h"
#include "util/hash_table.h"
#include "util/ralloc.h"
#include "chrome9_compat.h"

#ifdef HAVE_LIBDRM
#include <xf86drm.h>
#endif

void
chrome9_u_init_pipe_screen_caps(struct pipe_screen *pscreen,
                                struct pipe_caps *caps,
                                const struct pipe_shader_caps *fs_caps,
                                const struct pipe_shader_caps *gs_caps,
                                int fd, int accel)
{
   caps->accelerated = accel;
   caps->graphics = true;
   caps->gl_clamp = true;
   caps->max_render_targets = true;
   caps->mixed_colorbuffer_formats = true;
   caps->dithering = true;

   caps->supported_prim_modes_with_restart =
   caps->supported_prim_modes = BITFIELD_MASK(PIPE_PRIM_MAX);

   /* GL 3.x minimum value. */
   caps->min_texel_offset = -8;
   caps->max_texel_offset = 7;

   /* GL_EXT_transform_feedback minimum value. */
   caps->max_stream_output_separate_components = 4;
   caps->max_stream_output_interleaved_components = 64;

   /* Minimum GLSL level implemented by gallium drivers. */
   caps->glsl_feature_level =
   caps->glsl_feature_level_compatibility = 120;

   caps->vertex_input_alignment = PIPE_VERTEX_INPUT_ALIGNMENT_NONE;

   /* GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT default value. */
   caps->constant_buffer_offset_alignment = 1;

   /* GL_ARB_map_buffer_alignment minimum value. All drivers expose the extension. */
   caps->min_map_buffer_alignment = 64;

   /* GL_EXT_texture_buffer minimum value. */
   caps->texture_buffer_offset_alignment = 256;

   caps->texture_transfer_modes = PIPE_TEXTURE_TRANSFER_BLIT;

   /* GL_EXT_texture_buffer minimum value. */
   caps->max_texel_buffer_elements = 65536;

   caps->max_viewports = 1;

   caps->endianness = PIPE_ENDIAN_LITTLE;

   /* All new drivers should support persistent/coherent mappings. This CAP
    * should only be unset by layered drivers whose host drivers cannot support
    * coherent mappings.
    */
   caps->buffer_map_persistent_coherent = true;

   caps->min_texture_gather_offset = -8;
   caps->max_texture_gather_offset = 7;

   caps->vendor_id =
   caps->device_id = 0xffffffff;

   /* GL minimum value */
   caps->max_vertex_attrib_stride = 2048;

   /* All drivers should expose this cap, as it is required for applications to
    * be able to efficiently compile GL shaders from multiple threads during
    * load.
    */
   caps->shareable_shaders = true;

   caps->multi_draw_indirect_partial_stride = true;

   /* GLES 2.0 minimum value */
   caps->rasterizer_subpixel_bits = 4;

   caps->prefer_back_buffer_reuse = true;

   /* Drivers generally support this, and it reduces GL overhead just to
    * throw an error when buffers are mapped.
    */
   caps->allow_mapped_buffers_during_execution = true;

   /* Don't unset this unless your driver can do better, like using nir_opt_large_constants() */
   caps->prefer_imm_arrays_as_constbuf = true;

   caps->max_gs_invocations = 32;

   caps->max_shader_buffer_size = 1 << 27;

   caps->max_vertex_element_src_offset = 2047;

   caps->dest_surface_srgb_control = true;

   caps->max_varyings = 8;

   caps->throttle = true;

#ifdef HAVE_LIBDRM
   /* 26.2.2 asks pscreen->get_screen_fd(), which 21.3.9 lacks. */
   if (fd != -1) {
      uint64_t cap;
      if (drmGetCap(fd, DRM_CAP_PRIME, &cap) == 0)
         caps->dmabuf = cap;
   }
#else
   (void)fd;
#endif

   /* Enables ARB_shadow */
   caps->texture_shadow_map = true;

   caps->native_fp32_depth = true;

   caps->flatshade = true;
   caps->alpha_test = true;
   caps->point_size_fixed = true;
   caps->two_sided_color = true;
   caps->clip_planes = 1;

   caps->max_vertex_buffers = 16;

   caps->nir_images_as_deref = true;

   caps->packed_stream_output = true;

   caps->gl_begin_end_buffer_size = 512 * 1024;

   caps->texrect = true;

   caps->allow_dynamic_vao_fastpath = true;

   caps->max_constant_buffer_size = fs_caps->max_const_buffer0_size;

   /* accel=0: on CPU, always disabled
    * accel>0: on GPU, enable by default, user can disable it manually
    * accel<0: unknown, disable by default, user can enable it manually
    */
   caps->hardware_gl_select =
      !!accel && debug_get_bool_option("MESA_HW_ACCEL_SELECT", accel > 0) &&
      /* internal geometry shader need indirect array access */
      gs_caps->indirect_temp_addr &&
      /* internal geometry shader need SSBO support */
      gs_caps->max_shader_buffers;

   caps->query_timestamp_bits = 64;

   /* this is expected of gallium drivers, but some just don't support it */
   caps->texture_sampler_independent = true;

   caps->performance_monitor =
      pscreen->get_driver_query_info && pscreen->get_driver_query_group_info &&
      pscreen->get_driver_query_group_info(pscreen, 0, NULL) != 0;

   caps->min_vma =
   caps->max_vma = 0;

   caps->max_label_length = 256;
   caps->max_texture_mb = 1024;

   caps->prefer_persp = false;
}

void
chrome9_tgsi_exec_init_shader_caps(struct pipe_shader_caps *caps)
{
   caps->max_instructions =
   caps->max_alu_instructions =
   caps->max_tex_instructions =
   caps->max_tex_indirections = INT_MAX;
   caps->max_control_flow_depth = TGSI_EXEC_MAX_NESTING;
   caps->max_inputs = TGSI_EXEC_MAX_INPUT_ATTRIBS;
   caps->max_outputs = 32;
   caps->max_const_buffer0_size = TGSI_EXEC_MAX_CONST_BUFFER_SIZE;
   caps->max_const_buffers = PIPE_MAX_CONSTANT_BUFFERS;
   caps->max_temps = TGSI_EXEC_NUM_TEMPS;
   caps->cont_supported = true;
   caps->indirect_temp_addr = true;
   caps->indirect_const_addr = true;
   caps->subroutines = true;
   caps->integers = true;
   caps->max_texture_samplers = PIPE_MAX_SAMPLERS;
   caps->max_sampler_views = PIPE_MAX_SHADER_SAMPLER_VIEWS;
   caps->supported_irs = 1 << PIPE_SHADER_IR_TGSI;
   caps->tgsi_sqrt_supported = true;
   caps->tgsi_any_inout_decl_range = true;
   caps->max_shader_buffers = PIPE_MAX_SHADER_BUFFERS;
   caps->max_shader_images = PIPE_MAX_SHADER_IMAGES;
}

int
chrome9_caps_param(const struct pipe_caps *caps, enum pipe_cap cap)
{
   switch (cap) {
   case PIPE_CAP_GRAPHICS:
      return caps->graphics;
   case PIPE_CAP_NPOT_TEXTURES:
      return caps->npot_textures;
   case PIPE_CAP_MAX_DUAL_SOURCE_RENDER_TARGETS:
      return caps->max_dual_source_render_targets;
   case PIPE_CAP_ANISOTROPIC_FILTER:
      return caps->anisotropic_filter;
   case PIPE_CAP_POINT_SPRITE: /* Mesa 26.2.2 st_context.c has no lower_texcoord_replace: every driver takes sprite coordinates (Chrome9 through draw's wide-point stage) */
      return 1;
   case PIPE_CAP_MAX_RENDER_TARGETS:
      return caps->max_render_targets;
   case PIPE_CAP_OCCLUSION_QUERY:
      return caps->occlusion_query;
   case PIPE_CAP_QUERY_TIME_ELAPSED:
      return caps->query_time_elapsed;
   case PIPE_CAP_TEXTURE_SHADOW_MAP:
      return caps->texture_shadow_map;
   case PIPE_CAP_TEXTURE_SWIZZLE:
      return caps->texture_swizzle;
   case PIPE_CAP_MAX_TEXTURE_2D_SIZE:
      return caps->max_texture_2d_size;
   case PIPE_CAP_MAX_TEXTURE_3D_LEVELS:
      return caps->max_texture_3d_levels;
   case PIPE_CAP_MAX_TEXTURE_CUBE_LEVELS:
      return caps->max_texture_cube_levels;
   case PIPE_CAP_TEXTURE_MIRROR_CLAMP:
      return caps->texture_mirror_clamp;
   case PIPE_CAP_BLEND_EQUATION_SEPARATE:
      return caps->blend_equation_separate;
   case PIPE_CAP_MAX_STREAM_OUTPUT_BUFFERS:
      return caps->max_stream_output_buffers;
   case PIPE_CAP_PRIMITIVE_RESTART:
      return caps->primitive_restart;
   case PIPE_CAP_PRIMITIVE_RESTART_FIXED_INDEX:
      return caps->primitive_restart_fixed_index;
   case PIPE_CAP_INDEP_BLEND_ENABLE:
      return caps->indep_blend_enable;
   case PIPE_CAP_INDEP_BLEND_FUNC:
      return caps->indep_blend_func;
   case PIPE_CAP_MAX_TEXTURE_ARRAY_LAYERS:
      return caps->max_texture_array_layers;
   case PIPE_CAP_TGSI_FS_COORD_ORIGIN_UPPER_LEFT:
      return caps->fs_coord_origin_upper_left;
   case PIPE_CAP_TGSI_FS_COORD_ORIGIN_LOWER_LEFT:
      return caps->fs_coord_origin_lower_left;
   case PIPE_CAP_TGSI_FS_COORD_PIXEL_CENTER_HALF_INTEGER:
      return caps->fs_coord_pixel_center_half_integer;
   case PIPE_CAP_TGSI_FS_COORD_PIXEL_CENTER_INTEGER:
      return caps->fs_coord_pixel_center_integer;
   case PIPE_CAP_DEPTH_CLIP_DISABLE:
      return caps->depth_clip_disable;
   case PIPE_CAP_DEPTH_CLIP_DISABLE_SEPARATE:
      return caps->depth_clip_disable_separate;
   case PIPE_CAP_DEPTH_CLAMP_ENABLE:
      return caps->depth_clamp_enable;
   case PIPE_CAP_SHADER_STENCIL_EXPORT:
      return caps->shader_stencil_export;
   case PIPE_CAP_TGSI_INSTANCEID:
      return caps->vs_instanceid;
   case PIPE_CAP_VERTEX_ELEMENT_INSTANCE_DIVISOR:
      return caps->vertex_element_instance_divisor;
   case PIPE_CAP_FRAGMENT_COLOR_CLAMPED:
      return caps->fragment_color_clamped;
   case PIPE_CAP_MIXED_COLORBUFFER_FORMATS:
      return caps->mixed_colorbuffer_formats;
   case PIPE_CAP_SEAMLESS_CUBE_MAP:
      return caps->seamless_cube_map;
   case PIPE_CAP_SEAMLESS_CUBE_MAP_PER_TEXTURE:
      return caps->seamless_cube_map_per_texture;
   case PIPE_CAP_MIN_TEXEL_OFFSET:
      return caps->min_texel_offset;
   case PIPE_CAP_MAX_TEXEL_OFFSET:
      return caps->max_texel_offset;
   case PIPE_CAP_CONDITIONAL_RENDER:
      return caps->conditional_render;
   case PIPE_CAP_TEXTURE_BARRIER:
      return caps->texture_barrier;
   case PIPE_CAP_MAX_STREAM_OUTPUT_SEPARATE_COMPONENTS:
      return caps->max_stream_output_separate_components;
   case PIPE_CAP_MAX_STREAM_OUTPUT_INTERLEAVED_COMPONENTS:
      return caps->max_stream_output_interleaved_components;
   case PIPE_CAP_STREAM_OUTPUT_PAUSE_RESUME:
      return caps->stream_output_pause_resume;
   case PIPE_CAP_TGSI_CAN_COMPACT_CONSTANTS:
      return caps->tgsi_can_compact_constants;
   case PIPE_CAP_VERTEX_COLOR_UNCLAMPED:
      return caps->vertex_color_unclamped;
   case PIPE_CAP_VERTEX_COLOR_CLAMPED:
      return caps->vertex_color_clamped;
   case PIPE_CAP_GLSL_FEATURE_LEVEL:
      return caps->glsl_feature_level;
   case PIPE_CAP_GLSL_FEATURE_LEVEL_COMPATIBILITY:
      return caps->glsl_feature_level_compatibility;
   case PIPE_CAP_ESSL_FEATURE_LEVEL:
      return caps->essl_feature_level;
   case PIPE_CAP_QUADS_FOLLOW_PROVOKING_VERTEX_CONVENTION:
      return caps->quads_follow_provoking_vertex_convention;
   case PIPE_CAP_USER_VERTEX_BUFFERS:
      return caps->user_vertex_buffers;
   case PIPE_CAP_VERTEX_BUFFER_OFFSET_4BYTE_ALIGNED_ONLY: /* 26.2.2 vertex_input_alignment (p_defines.h:642) replaced the three 4BYTE_ALIGNED_ONLY caps */
      return caps->vertex_input_alignment != PIPE_VERTEX_INPUT_ALIGNMENT_NONE;
   case PIPE_CAP_VERTEX_BUFFER_STRIDE_4BYTE_ALIGNED_ONLY: /* as above */
      return caps->vertex_input_alignment != PIPE_VERTEX_INPUT_ALIGNMENT_NONE;
   case PIPE_CAP_VERTEX_ELEMENT_SRC_OFFSET_4BYTE_ALIGNED_ONLY: /* as above */
      return caps->vertex_input_alignment != PIPE_VERTEX_INPUT_ALIGNMENT_NONE;
   case PIPE_CAP_COMPUTE:
      return caps->compute;
   case PIPE_CAP_CONSTANT_BUFFER_OFFSET_ALIGNMENT:
      return caps->constant_buffer_offset_alignment;
   case PIPE_CAP_START_INSTANCE:
      return caps->start_instance;
   case PIPE_CAP_QUERY_TIMESTAMP:
      return caps->query_timestamp;
   case PIPE_CAP_TEXTURE_MULTISAMPLE:
      return caps->texture_multisample;
   case PIPE_CAP_MIN_MAP_BUFFER_ALIGNMENT:
      return caps->min_map_buffer_alignment;
   case PIPE_CAP_CUBE_MAP_ARRAY:
      return caps->cube_map_array;
   case PIPE_CAP_TEXTURE_BUFFER_OBJECTS:
      return caps->texture_buffer_objects;
   case PIPE_CAP_TEXTURE_BUFFER_OFFSET_ALIGNMENT:
      return caps->texture_buffer_offset_alignment;
   case PIPE_CAP_BUFFER_SAMPLER_VIEW_RGBA_ONLY:
      return caps->buffer_sampler_view_rgba_only;
   case PIPE_CAP_TGSI_TEXCOORD:
      return caps->tgsi_texcoord;
   case PIPE_CAP_TEXTURE_BUFFER_SAMPLER:
      return 0;
   case PIPE_CAP_PREFER_BLIT_BASED_TEXTURE_TRANSFER: /* 26.2.2 texture_transfer_modes replaced it */
      return !!(caps->texture_transfer_modes & PIPE_TEXTURE_TRANSFER_BLIT);
   case PIPE_CAP_QUERY_PIPELINE_STATISTICS:
      return caps->query_pipeline_statistics;
   case PIPE_CAP_TEXTURE_BORDER_COLOR_QUIRK:
      return caps->texture_border_color_quirk;
   case PIPE_CAP_MAX_TEXTURE_BUFFER_SIZE:
      return caps->max_texel_buffer_elements;
   case PIPE_CAP_MAX_VIEWPORTS:
      return caps->max_viewports;
   case PIPE_CAP_ENDIANNESS:
      return caps->endianness;
   case PIPE_CAP_MIXED_FRAMEBUFFER_SIZES:
      return caps->mixed_framebuffer_sizes;
   case PIPE_CAP_TGSI_VS_LAYER_VIEWPORT:
      return caps->vs_layer_viewport;
   case PIPE_CAP_MAX_GEOMETRY_OUTPUT_VERTICES:
      return caps->max_geometry_output_vertices;
   case PIPE_CAP_MAX_GEOMETRY_TOTAL_OUTPUT_COMPONENTS:
      return caps->max_geometry_total_output_components;
   case PIPE_CAP_MAX_TEXTURE_GATHER_COMPONENTS:
      return caps->max_texture_gather_components;
   case PIPE_CAP_TEXTURE_GATHER_SM5:
      return caps->texture_gather_sm5;
   case PIPE_CAP_BUFFER_MAP_PERSISTENT_COHERENT:
      return caps->buffer_map_persistent_coherent;
   case PIPE_CAP_FAKE_SW_MSAA:
      return caps->fake_sw_msaa;
   case PIPE_CAP_TEXTURE_QUERY_LOD:
      return caps->texture_query_lod;
   case PIPE_CAP_MIN_TEXTURE_GATHER_OFFSET:
      return caps->min_texture_gather_offset;
   case PIPE_CAP_MAX_TEXTURE_GATHER_OFFSET:
      return caps->max_texture_gather_offset;
   case PIPE_CAP_SAMPLE_SHADING:
      return caps->sample_shading;
   case PIPE_CAP_TEXTURE_GATHER_OFFSETS:
      return caps->texture_gather_offsets;
   case PIPE_CAP_TGSI_VS_WINDOW_SPACE_POSITION:
      return caps->vs_window_space_position;
   case PIPE_CAP_MAX_VERTEX_STREAMS:
      return caps->max_vertex_streams;
   case PIPE_CAP_DRAW_INDIRECT:
      return caps->draw_indirect;
   case PIPE_CAP_TGSI_FS_FINE_DERIVATIVE:
      return caps->fs_fine_derivative;
   case PIPE_CAP_VENDOR_ID:
      return caps->vendor_id;
   case PIPE_CAP_DEVICE_ID:
      return caps->device_id;
   case PIPE_CAP_ACCELERATED:
      return caps->accelerated;
   case PIPE_CAP_VIDEO_MEMORY:
      return caps->video_memory;
   case PIPE_CAP_UMA:
      return caps->uma;
   case PIPE_CAP_CONDITIONAL_RENDER_INVERTED:
      return caps->conditional_render_inverted;
   case PIPE_CAP_MAX_VERTEX_ATTRIB_STRIDE:
      return caps->max_vertex_attrib_stride;
   case PIPE_CAP_SAMPLER_VIEW_TARGET:
      return caps->sampler_view_target;
   case PIPE_CAP_CLIP_HALFZ:
      return caps->clip_halfz;
   case PIPE_CAP_VERTEXID_NOBASE:
      return 0;
   case PIPE_CAP_POLYGON_OFFSET_CLAMP:
      return caps->polygon_offset_clamp;
   case PIPE_CAP_MULTISAMPLE_Z_RESOLVE:
      return caps->multisample_z_resolve;
   case PIPE_CAP_RESOURCE_FROM_USER_MEMORY:
      return caps->resource_from_user_memory;
   case PIPE_CAP_RESOURCE_FROM_USER_MEMORY_COMPUTE_ONLY:
      return caps->resource_from_user_memory_compute_only;
   case PIPE_CAP_DEVICE_RESET_STATUS_QUERY:
      return caps->device_reset_status_query;
   case PIPE_CAP_MAX_SHADER_PATCH_VARYINGS:
      return caps->max_shader_patch_varyings;
   case PIPE_CAP_TEXTURE_FLOAT_LINEAR:
      return caps->texture_float_linear;
   case PIPE_CAP_TEXTURE_HALF_FLOAT_LINEAR:
      return caps->texture_half_float_linear;
   case PIPE_CAP_DEPTH_BOUNDS_TEST:
      return caps->depth_bounds_test;
   case PIPE_CAP_TGSI_TXQS:
      return caps->texture_query_samples;
   case PIPE_CAP_FORCE_PERSAMPLE_INTERP:
      return caps->force_persample_interp;
   case PIPE_CAP_SHAREABLE_SHADERS:
      return caps->shareable_shaders;
   case PIPE_CAP_COPY_BETWEEN_COMPRESSED_AND_PLAIN_FORMATS:
      return caps->copy_between_compressed_and_plain_formats;
   case PIPE_CAP_CLEAR_TEXTURE: /* 26.2.2 exposes ARB_clear_texture on every driver, with u_default_clear_texture when pipe->clear_texture is NULL; chrome9_context.c installs the ported default (adapted hunk) */
      return 1;
   case PIPE_CAP_CLEAR_SCISSORED:
      return caps->clear_scissored;
   case PIPE_CAP_DRAW_PARAMETERS:
      return caps->draw_parameters;
   case PIPE_CAP_TGSI_PACK_HALF_FLOAT:
      return caps->shader_pack_half_float;
   case PIPE_CAP_MULTI_DRAW_INDIRECT:
      return caps->multi_draw_indirect;
   case PIPE_CAP_MULTI_DRAW_INDIRECT_PARAMS:
      return caps->multi_draw_indirect_params;
   case PIPE_CAP_TGSI_FS_POSITION_IS_SYSVAL:
      return caps->fs_position_is_sysval;
   case PIPE_CAP_TGSI_FS_POINT_IS_SYSVAL:
      return caps->fs_point_is_sysval;
   case PIPE_CAP_TGSI_FS_FACE_IS_INTEGER_SYSVAL:
      return caps->fs_face_is_integer_sysval;
   case PIPE_CAP_SHADER_BUFFER_OFFSET_ALIGNMENT:
      return caps->shader_buffer_offset_alignment;
   case PIPE_CAP_INVALIDATE_BUFFER:
      return caps->invalidate_buffer;
   case PIPE_CAP_GENERATE_MIPMAP:
      return caps->generate_mipmap;
   case PIPE_CAP_STRING_MARKER:
      return caps->string_marker;
   case PIPE_CAP_SURFACE_REINTERPRET_BLOCKS:
      return caps->surface_reinterpret_blocks;
   case PIPE_CAP_QUERY_BUFFER_OBJECT:
      return caps->query_buffer_object;
   case PIPE_CAP_QUERY_MEMORY_INFO:
      return caps->query_memory_info;
   case PIPE_CAP_PCI_GROUP:
      return caps->pci_group;
   case PIPE_CAP_PCI_BUS:
      return caps->pci_bus;
   case PIPE_CAP_PCI_DEVICE:
      return caps->pci_device;
   case PIPE_CAP_PCI_FUNCTION:
      return caps->pci_function;
   case PIPE_CAP_FRAMEBUFFER_NO_ATTACHMENT:
      return caps->framebuffer_no_attachment;
   case PIPE_CAP_ROBUST_BUFFER_ACCESS_BEHAVIOR:
      return caps->robust_buffer_access_behavior;
   case PIPE_CAP_CULL_DISTANCE:
      return caps->cull_distance;
   case PIPE_CAP_TGSI_VOTE:
      return caps->shader_group_vote;
   case PIPE_CAP_MAX_WINDOW_RECTANGLES:
      return caps->max_window_rectangles;
   case PIPE_CAP_POLYGON_OFFSET_UNITS_UNSCALED:
      return 0;
   case PIPE_CAP_VIEWPORT_SUBPIXEL_BITS:
      return caps->viewport_subpixel_bits;
   case PIPE_CAP_RASTERIZER_SUBPIXEL_BITS:
      return caps->rasterizer_subpixel_bits;
   case PIPE_CAP_MIXED_COLOR_DEPTH_BITS:
      return caps->mixed_color_depth_bits;
   case PIPE_CAP_TGSI_ARRAY_COMPONENTS:
      return caps->shader_array_components;
   case PIPE_CAP_STREAM_OUTPUT_INTERLEAVE_BUFFERS:
      return caps->stream_output_interleave_buffers;
   case PIPE_CAP_TGSI_CAN_READ_OUTPUTS:
      return 0;
   case PIPE_CAP_NATIVE_FENCE_FD:
      return caps->native_fence_fd;
   case PIPE_CAP_GLSL_OPTIMIZE_CONSERVATIVELY:
      return 1;
   case PIPE_CAP_GLSL_TESS_LEVELS_AS_INPUTS:
      return caps->glsl_tess_levels_as_inputs;
   case PIPE_CAP_FBFETCH:
      return caps->fbfetch;
   case PIPE_CAP_TGSI_MUL_ZERO_WINS:
      return caps->legacy_math_rules;
   case PIPE_CAP_DOUBLES:
      return caps->doubles;
   case PIPE_CAP_INT64:
      return caps->int64;
   case PIPE_CAP_INT64_DIVMOD:
      return 0;
   case PIPE_CAP_TGSI_TEX_TXF_LZ:
      return 0;
   case PIPE_CAP_TGSI_CLOCK:
      return caps->shader_clock;
   case PIPE_CAP_POLYGON_MODE_FILL_RECTANGLE:
      return caps->polygon_mode_fill_rectangle;
   case PIPE_CAP_SPARSE_BUFFER_PAGE_SIZE:
      return caps->sparse_buffer_page_size;
   case PIPE_CAP_TGSI_BALLOT:
      return caps->shader_ballot;
   case PIPE_CAP_TGSI_TES_LAYER_VIEWPORT:
      return caps->tes_layer_viewport;
   case PIPE_CAP_CAN_BIND_CONST_BUFFER_AS_VERTEX:
      return caps->can_bind_const_buffer_as_vertex;
   case PIPE_CAP_ALLOW_MAPPED_BUFFERS_DURING_EXECUTION:
      return caps->allow_mapped_buffers_during_execution;
   case PIPE_CAP_POST_DEPTH_COVERAGE:
      return caps->post_depth_coverage;
   case PIPE_CAP_BINDLESS_TEXTURE:
      return caps->bindless_texture;
   case PIPE_CAP_NIR_SAMPLERS_AS_DEREF:
      return caps->nir_samplers_as_deref;
   case PIPE_CAP_QUERY_SO_OVERFLOW:
      return caps->query_so_overflow;
   case PIPE_CAP_MEMOBJ:
      return caps->memobj;
   case PIPE_CAP_LOAD_CONSTBUF:
      return caps->load_constbuf;
   case PIPE_CAP_TGSI_ANY_REG_AS_ADDRESS:
      return 0;
   case PIPE_CAP_TILE_RASTER_ORDER:
      return caps->tile_raster_order;
   case PIPE_CAP_MAX_COMBINED_SHADER_OUTPUT_RESOURCES:
      return caps->max_combined_shader_output_resources;
   case PIPE_CAP_FRAMEBUFFER_MSAA_CONSTRAINTS:
      return caps->framebuffer_msaa_constraints;
   case PIPE_CAP_SIGNED_VERTEX_BUFFER_OFFSET:
      return caps->signed_vertex_buffer_offset;
   case PIPE_CAP_CONTEXT_PRIORITY_MASK:
      return caps->context_priority_mask;
   case PIPE_CAP_FENCE_SIGNAL:
      return caps->fence_signal;
   case PIPE_CAP_CONSTBUF0_FLAGS:
      return caps->constbuf0_flags;
   case PIPE_CAP_PACKED_UNIFORMS:
      return caps->packed_uniforms;
   case PIPE_CAP_CONSERVATIVE_RASTER_POST_SNAP_TRIANGLES:
      return caps->conservative_raster_post_snap_triangles;
   case PIPE_CAP_CONSERVATIVE_RASTER_POST_SNAP_POINTS_LINES:
      return caps->conservative_raster_post_snap_points_lines;
   case PIPE_CAP_CONSERVATIVE_RASTER_PRE_SNAP_TRIANGLES:
      return caps->conservative_raster_pre_snap_triangles;
   case PIPE_CAP_CONSERVATIVE_RASTER_PRE_SNAP_POINTS_LINES:
      return caps->conservative_raster_pre_snap_points_lines;
   case PIPE_CAP_MAX_CONSERVATIVE_RASTER_SUBPIXEL_PRECISION_BIAS:
      return caps->max_conservative_raster_subpixel_precision_bias;
   case PIPE_CAP_CONSERVATIVE_RASTER_POST_DEPTH_COVERAGE:
      return caps->conservative_raster_post_depth_coverage;
   case PIPE_CAP_CONSERVATIVE_RASTER_INNER_COVERAGE:
      return caps->conservative_raster_inner_coverage;
   case PIPE_CAP_PROGRAMMABLE_SAMPLE_LOCATIONS:
      return caps->programmable_sample_locations;
   case PIPE_CAP_MAX_GS_INVOCATIONS:
      return caps->max_gs_invocations;
   case PIPE_CAP_MAX_SHADER_BUFFER_SIZE:
      return caps->max_shader_buffer_size;
   case PIPE_CAP_TEXTURE_MIRROR_CLAMP_TO_EDGE:
      return caps->texture_mirror_clamp_to_edge;
   case PIPE_CAP_MAX_COMBINED_SHADER_BUFFERS:
      return caps->max_combined_shader_buffers;
   case PIPE_CAP_MAX_COMBINED_HW_ATOMIC_COUNTERS:
      return caps->max_combined_hw_atomic_counters;
   case PIPE_CAP_MAX_COMBINED_HW_ATOMIC_COUNTER_BUFFERS:
      return caps->max_combined_hw_atomic_counter_buffers;
   case PIPE_CAP_MAX_TEXTURE_UPLOAD_MEMORY_BUDGET:
      return caps->max_texture_upload_memory_budget;
   case PIPE_CAP_MAX_VERTEX_ELEMENT_SRC_OFFSET:
      return caps->max_vertex_element_src_offset;
   case PIPE_CAP_SURFACE_SAMPLE_COUNT:
      return caps->surface_sample_count;
   case PIPE_CAP_TGSI_ATOMFADD:
      return caps->image_atomic_float_add;
   case PIPE_CAP_QUERY_PIPELINE_STATISTICS_SINGLE:
      return caps->query_pipeline_statistics_single;
   case PIPE_CAP_RGB_OVERRIDE_DST_ALPHA_BLEND:
      return 0;
   case PIPE_CAP_DEST_SURFACE_SRGB_CONTROL:
      return caps->dest_surface_srgb_control;
   case PIPE_CAP_NIR_COMPACT_ARRAYS:
      return 0;
   case PIPE_CAP_MAX_VARYINGS:
      return caps->max_varyings;
   case PIPE_CAP_COMPUTE_GRID_INFO_LAST_BLOCK:
      return caps->compute_grid_info_last_block;
   case PIPE_CAP_COMPUTE_SHADER_DERIVATIVES:
      return caps->compute_shader_derivatives;
   case PIPE_CAP_TGSI_SKIP_SHRINK_IO_ARRAYS:
      return 0;
   case PIPE_CAP_IMAGE_LOAD_FORMATTED:
      return caps->image_load_formatted;
   case PIPE_CAP_THROTTLE:
      return caps->throttle;
   case PIPE_CAP_DMABUF:
      return caps->dmabuf;
   case PIPE_CAP_PREFER_COMPUTE_FOR_MULTIMEDIA:
      return caps->prefer_compute_for_multimedia;
   case PIPE_CAP_FRAGMENT_SHADER_INTERLOCK:
      return caps->fragment_shader_interlock;
   case PIPE_CAP_FBFETCH_COHERENT:
      return caps->fbfetch_coherent;
   case PIPE_CAP_CS_DERIVED_SYSTEM_VALUES_SUPPORTED:
      return 0;
   case PIPE_CAP_ATOMIC_FLOAT_MINMAX:
      return caps->atomic_float_minmax;
   case PIPE_CAP_TGSI_DIV:
      return 0;
   case PIPE_CAP_FRAGMENT_SHADER_TEXTURE_LOD:
      return caps->fragment_shader_texture_lod;
   case PIPE_CAP_FRAGMENT_SHADER_DERIVATIVES:
      return caps->fragment_shader_derivatives;
   case PIPE_CAP_VERTEX_SHADER_SATURATE:
      return 0;
   case PIPE_CAP_TEXTURE_SHADOW_LOD:
      return caps->texture_shadow_lod;
   case PIPE_CAP_SHADER_SAMPLES_IDENTICAL:
      return caps->shader_samples_identical;
   case PIPE_CAP_TGSI_ATOMINC_WRAP:
      return caps->image_atomic_inc_wrap;
   case PIPE_CAP_PREFER_IMM_ARRAYS_AS_CONSTBUF:
      return caps->prefer_imm_arrays_as_constbuf;
   case PIPE_CAP_GL_SPIRV:
      return caps->gl_spirv;
   case PIPE_CAP_GL_SPIRV_VARIABLE_POINTERS:
      return caps->gl_spirv_variable_pointers;
   case PIPE_CAP_DEMOTE_TO_HELPER_INVOCATION:
      return caps->demote_to_helper_invocation;
   case PIPE_CAP_TGSI_TG4_COMPONENT_IN_SWIZZLE:
      return caps->tgsi_tg4_component_in_swizzle;
   case PIPE_CAP_FLATSHADE:
      return caps->flatshade;
   case PIPE_CAP_ALPHA_TEST:
      return caps->alpha_test;
   case PIPE_CAP_POINT_SIZE_FIXED: /* 26.2.2 point_size_fixed is the lowering mode; 21.3.9 st lowers when the cap is 0 */
      return caps->point_size_fixed != PIPE_POINT_SIZE_LOWER_ALWAYS;
   case PIPE_CAP_TWO_SIDED_COLOR:
      return caps->two_sided_color;
   case PIPE_CAP_CLIP_PLANES:
      return caps->clip_planes;
   case PIPE_CAP_MAX_VERTEX_BUFFERS:
      return caps->max_vertex_buffers;
   case PIPE_CAP_OPENCL_INTEGER_FUNCTIONS:
      return caps->opencl_integer_functions;
   case PIPE_CAP_INTEGER_MULTIPLY_32X16:
      return caps->integer_multiply_32x16;
   case PIPE_CAP_FRONTEND_NOOP:
      return caps->frontend_noop;
   case PIPE_CAP_NIR_IMAGES_AS_DEREF:
      return caps->nir_images_as_deref;
   case PIPE_CAP_PACKED_STREAM_OUTPUT:
      return caps->packed_stream_output;
   case PIPE_CAP_VIEWPORT_TRANSFORM_LOWERED:
      return caps->viewport_transform_lowered;
   case PIPE_CAP_PSIZ_CLAMPED:
      return caps->psiz_clamped;
   case PIPE_CAP_GL_BEGIN_END_BUFFER_SIZE:
      return caps->gl_begin_end_buffer_size;
   case PIPE_CAP_VIEWPORT_SWIZZLE:
      return caps->viewport_swizzle;
   case PIPE_CAP_SYSTEM_SVM:
      return caps->system_svm;
   case PIPE_CAP_VIEWPORT_MASK:
      return caps->viewport_mask;
   case PIPE_CAP_ALPHA_TO_COVERAGE_DITHER_CONTROL:
      return caps->alpha_to_coverage_dither_control;
   case PIPE_CAP_MAP_UNSYNCHRONIZED_THREAD_SAFE:
      return caps->map_unsynchronized_thread_safe;
   case PIPE_CAP_GLSL_ZERO_INIT:
      return caps->glsl_zero_init;
   case PIPE_CAP_BLEND_EQUATION_ADVANCED:
      return caps->blend_equation_advanced;
   case PIPE_CAP_NIR_ATOMICS_AS_DEREF:
      return caps->nir_atomics_as_deref;
   case PIPE_CAP_NO_CLIP_ON_COPY_TEX:
      return caps->no_clip_on_copy_tex;
   case PIPE_CAP_MAX_TEXTURE_MB:
      return caps->max_texture_mb;
   case PIPE_CAP_SHADER_ATOMIC_INT64:
      return caps->shader_atomic_int64;
   case PIPE_CAP_DEVICE_PROTECTED_CONTENT:
      return caps->device_protected_context;
   case PIPE_CAP_PREFER_REAL_BUFFER_IN_CONSTBUF0:
      return caps->prefer_real_buffer_in_constbuf0;
   case PIPE_CAP_GL_CLAMP:
      return caps->gl_clamp;
   case PIPE_CAP_TEXRECT:
      return caps->texrect;
   case PIPE_CAP_SAMPLER_REDUCTION_MINMAX:
      return caps->sampler_reduction_minmax;
   case PIPE_CAP_SAMPLER_REDUCTION_MINMAX_ARB:
      return caps->sampler_reduction_minmax_arb;
   case PIPE_CAP_ALLOW_DYNAMIC_VAO_FASTPATH:
      return caps->allow_dynamic_vao_fastpath;
   case PIPE_CAP_EMULATE_NONFIXED_PRIMITIVE_RESTART:
      return caps->emulate_nonfixed_primitive_restart;
   case PIPE_CAP_SUPPORTED_PRIM_MODES:
      return caps->supported_prim_modes;
   case PIPE_CAP_SUPPORTED_PRIM_MODES_WITH_RESTART:
      return caps->supported_prim_modes_with_restart;
   case PIPE_CAP_PREFER_BACK_BUFFER_REUSE:
      return caps->prefer_back_buffer_reuse;
   case PIPE_CAP_DRAW_VERTEX_STATE:
      return caps->draw_vertex_state;
   default:
      return 0;
   }
}

float
chrome9_caps_paramf(const struct pipe_caps *caps, enum pipe_capf cap)
{
   switch (cap) {
   case PIPE_CAPF_MAX_LINE_WIDTH:
      return caps->max_line_width;
   case PIPE_CAPF_MAX_LINE_WIDTH_AA:
      return caps->max_line_width_aa;
   case PIPE_CAPF_MAX_POINT_WIDTH:
      return caps->max_point_size;
   case PIPE_CAPF_MAX_POINT_WIDTH_AA:
      return caps->max_point_size_aa;
   case PIPE_CAPF_MAX_TEXTURE_ANISOTROPY:
      return caps->max_texture_anisotropy;
   case PIPE_CAPF_MAX_TEXTURE_LOD_BIAS:
      return caps->max_texture_lod_bias;
   case PIPE_CAPF_MIN_CONSERVATIVE_RASTER_DILATE:
      return caps->min_conservative_raster_dilate;
   case PIPE_CAPF_MAX_CONSERVATIVE_RASTER_DILATE:
      return caps->max_conservative_raster_dilate;
   case PIPE_CAPF_CONSERVATIVE_RASTER_DILATE_GRANULARITY:
      return caps->conservative_raster_dilate_granularity;
   default:
      return 0.0f;
   }
}

int
chrome9_caps_shader_param(const struct pipe_shader_caps *caps,
                          enum pipe_shader_cap cap)
{
   switch (cap) {
   case PIPE_SHADER_CAP_MAX_INSTRUCTIONS:
      return caps->max_instructions;
   case PIPE_SHADER_CAP_MAX_ALU_INSTRUCTIONS:
      return caps->max_alu_instructions;
   case PIPE_SHADER_CAP_MAX_TEX_INSTRUCTIONS:
      return caps->max_tex_instructions;
   case PIPE_SHADER_CAP_MAX_TEX_INDIRECTIONS:
      return caps->max_tex_indirections;
   case PIPE_SHADER_CAP_MAX_CONTROL_FLOW_DEPTH:
      return caps->max_control_flow_depth;
   case PIPE_SHADER_CAP_MAX_INPUTS:
      return caps->max_inputs;
   case PIPE_SHADER_CAP_MAX_OUTPUTS:
      return caps->max_outputs;
   case PIPE_SHADER_CAP_MAX_CONST_BUFFER_SIZE:
      return caps->max_const_buffer0_size;
   case PIPE_SHADER_CAP_MAX_CONST_BUFFERS:
      return caps->max_const_buffers;
   case PIPE_SHADER_CAP_MAX_TEMPS:
      return caps->max_temps;
   case PIPE_SHADER_CAP_TGSI_CONT_SUPPORTED:
      return caps->cont_supported;
   case PIPE_SHADER_CAP_INDIRECT_INPUT_ADDR:
      return 0;
   case PIPE_SHADER_CAP_INDIRECT_OUTPUT_ADDR:
      return 0;
   case PIPE_SHADER_CAP_INDIRECT_TEMP_ADDR:
      return caps->indirect_temp_addr;
   case PIPE_SHADER_CAP_INDIRECT_CONST_ADDR:
      return caps->indirect_const_addr;
   case PIPE_SHADER_CAP_SUBROUTINES:
      return caps->subroutines;
   case PIPE_SHADER_CAP_INTEGERS:
      return caps->integers;
   case PIPE_SHADER_CAP_INT64_ATOMICS:
      return caps->int64_atomics;
   case PIPE_SHADER_CAP_FP16:
      return caps->fp16;
   case PIPE_SHADER_CAP_FP16_DERIVATIVES:
      return caps->fp16_derivatives;
   case PIPE_SHADER_CAP_FP16_CONST_BUFFERS:
      return caps->fp16_const_buffers;
   case PIPE_SHADER_CAP_INT16:
      return caps->int16;
   case PIPE_SHADER_CAP_GLSL_16BIT_CONSTS:
      return caps->glsl_16bit_consts;
   case PIPE_SHADER_CAP_MAX_TEXTURE_SAMPLERS:
      return caps->max_texture_samplers;
   case PIPE_SHADER_CAP_PREFERRED_IR:
      return (caps->supported_irs & (1 << PIPE_SHADER_IR_NIR)) ?
             PIPE_SHADER_IR_NIR : PIPE_SHADER_IR_TGSI;
   case PIPE_SHADER_CAP_TGSI_SQRT_SUPPORTED:
      return caps->tgsi_sqrt_supported;
   case PIPE_SHADER_CAP_MAX_SAMPLER_VIEWS:
      return caps->max_sampler_views;
   case PIPE_SHADER_CAP_TGSI_DROUND_SUPPORTED:
      return 0;
   case PIPE_SHADER_CAP_TGSI_DFRACEXP_DLDEXP_SUPPORTED:
      return 0;
   case PIPE_SHADER_CAP_TGSI_FMA_SUPPORTED:
      return 0;
   case PIPE_SHADER_CAP_TGSI_ANY_INOUT_DECL_RANGE:
      return caps->tgsi_any_inout_decl_range;
   case PIPE_SHADER_CAP_MAX_UNROLL_ITERATIONS_HINT:
      return 0;
   case PIPE_SHADER_CAP_MAX_SHADER_BUFFERS:
      return caps->max_shader_buffers;
   case PIPE_SHADER_CAP_SUPPORTED_IRS:
      return caps->supported_irs;
   case PIPE_SHADER_CAP_MAX_SHADER_IMAGES:
      return caps->max_shader_images;
   case PIPE_SHADER_CAP_LOWER_IF_THRESHOLD:
      return 0;
   case PIPE_SHADER_CAP_TGSI_SKIP_MERGE_REGISTERS:
      return 0;
   case PIPE_SHADER_CAP_TGSI_LDEXP_SUPPORTED:
      return 0;
   case PIPE_SHADER_CAP_MAX_HW_ATOMIC_COUNTERS:
      return caps->max_hw_atomic_counters;
   case PIPE_SHADER_CAP_MAX_HW_ATOMIC_COUNTER_BUFFERS:
      return caps->max_hw_atomic_counter_buffers;
   default:
      return 0;
   }
}

/* Mesa 26.2.2 util/format/u_format.h util_format_as_renderable(): an
 * integer format of the same block size, absent from 21.3.9. */
static enum pipe_format
chrome9_format_as_renderable(enum pipe_format format)
{
   switch (util_format_get_blocksizebits(format)) {
   case 128:
      return PIPE_FORMAT_R32G32B32A32_UINT;
   case 96:
      return PIPE_FORMAT_R32G32B32_UINT;
   case 64:
      return PIPE_FORMAT_R32G32_UINT;
   case 48:
      return PIPE_FORMAT_R16G16B16_UINT;
   case 32:
      return PIPE_FORMAT_R32_UINT;
   case 24:
      return PIPE_FORMAT_R8G8B8_UINT;
   case 16:
      return PIPE_FORMAT_R16_UINT;
   case 8:
      return PIPE_FORMAT_R8_UINT;
   default:
      return PIPE_FORMAT_NONE;
   }
}

/* Mesa 26.2.2 util_clear_texture_as_surface() with a 21.3.9 surface: 26.2.2
 * passes a pipe_surface template by value, 21.3.9's clear hooks take a
 * surface made by create_surface(). */
static bool
chrome9_clear_texture_as_surface(struct pipe_context *pipe,
                                 struct pipe_resource *res,
                                 unsigned level,
                                 const struct pipe_box *box,
                                 const void *data)
{
   struct pipe_surface tmpl, *surf;
   enum pipe_format format = res->format;

   if (util_format_is_depth_or_stencil(format)) {
      if (!pipe->clear_depth_stencil)
         return false;
   } else {
      if (!pipe->clear_render_target)
         return false;

      if (!pipe->screen->is_format_supported(pipe->screen, format,
                  res->target, 0, 0,
                  PIPE_BIND_RENDER_TARGET)) {
         format = chrome9_format_as_renderable(format);

         if (format == PIPE_FORMAT_NONE)
            return false;

         if (!pipe->screen->is_format_supported(pipe->screen, format,
                     res->target, 0, 0,
                     PIPE_BIND_RENDER_TARGET))
            return false;
      }
   }

   u_surface_default_template(&tmpl, res);
   tmpl.format = format;
   tmpl.u.tex.level = level;
   tmpl.u.tex.first_layer = box->z;
   tmpl.u.tex.last_layer = box->z + box->depth - 1;
   surf = pipe->create_surface(pipe, res, &tmpl);
   if (!surf)
      return false;

   if (util_format_is_depth_or_stencil(format)) {
      float depth = 0;
      uint8_t stencil = 0;
      unsigned clear = 0;
      const struct util_format_description *desc =
         util_format_description(format);

      if (util_format_has_depth(desc)) {
         clear |= PIPE_CLEAR_DEPTH;
         util_format_unpack_z_float(format, &depth, data, 1);
      }
      if (util_format_has_stencil(desc)) {
         clear |= PIPE_CLEAR_STENCIL;
         util_format_unpack_s_8uint(format, &stencil, data, 1);
      }
      pipe->clear_depth_stencil(pipe, surf, clear, depth, stencil,
                                box->x, box->y, box->width, box->height,
                                false);
   } else {
      union pipe_color_union color;
      util_format_unpack_rgba(format, color.ui, data, 1);
      pipe->clear_render_target(pipe, surf, &color, box->x, box->y,
                                box->width, box->height, false);
   }
   pipe_surface_reference(&surf, NULL);
   return true;
}

void
chrome9_u_default_clear_texture(struct pipe_context *pipe,
                                struct pipe_resource *tex,
                                unsigned level,
                                const struct pipe_box *box,
                                const void *data)
{
   struct pipe_screen *screen = pipe->screen;
   bool cleared = false;
   assert(data != NULL);

   bool has_layers =
      screen->get_param(screen, PIPE_CAP_TGSI_INSTANCEID) &&
      screen->get_param(screen, PIPE_CAP_TGSI_VS_LAYER_VIEWPORT);

   if (has_layers) {
      cleared = chrome9_clear_texture_as_surface(pipe, tex, level,
                                                 box, data);
   } else {
      struct pipe_box layer = *box;
      layer.depth = 1;
      int l;
      for (l = box->z; l < box->z + box->depth; l++) {
         layer.z = l;
         cleared |= chrome9_clear_texture_as_surface(pipe, tex, level,
                                                     &layer, data);
         if (!cleared) {
            /* If one layer is cleared, all layers should also be clearable.
             * Therefore, if we fail on any later other than the first, it
             * is a bug somewhere.
             */
            assert(l == box->z);
            break;
         }
      }
   }

   /* Fallback to clearing it in SW if the HW paths failed. */
   if (!cleared)
      util_clear_texture(pipe, tex, level, box, data);
}

struct pipe_surface *
chrome9_create_surface(struct pipe_context *pipe,
                       struct pipe_resource *pt,
                       const struct pipe_surface *surf_tmpl)
{
   struct pipe_surface *ps;

   ps = CALLOC_STRUCT(pipe_surface);
   if (ps) {
      pipe_reference_init(&ps->reference, 1);
      pipe_resource_reference(&ps->texture, pt);
      ps->context = pipe;
      ps->format = surf_tmpl->format;
      ps->nr_samples = surf_tmpl->nr_samples;
      if (pt->target != PIPE_BUFFER) {
         assert(surf_tmpl->u.tex.level <= pt->last_level);
         ps->width = u_minify(pt->width0, surf_tmpl->u.tex.level);
         ps->height = u_minify(pt->height0, surf_tmpl->u.tex.level);
         ps->u.tex.level = surf_tmpl->u.tex.level;
         ps->u.tex.first_layer = surf_tmpl->u.tex.first_layer;
         ps->u.tex.last_layer = surf_tmpl->u.tex.last_layer;
      }
      else {
         /* setting width as number of elements should get us correct renderbuffer width */
         ps->width = surf_tmpl->u.buf.last_element - surf_tmpl->u.buf.first_element + 1;
         ps->height = pt->height0;
         ps->u.buf.first_element = surf_tmpl->u.buf.first_element;
         ps->u.buf.last_element = surf_tmpl->u.buf.last_element;
         assert(ps->u.buf.first_element <= ps->u.buf.last_element);
         assert(ps->u.buf.last_element < ps->width);
      }
   }
   return ps;
}

void
chrome9_surface_destroy(struct pipe_context *pipe,
                        struct pipe_surface *surf)
{
   (void)pipe;
   assert(surf->texture);
   pipe_resource_reference(&surf->texture, NULL);
   FREE(surf);
}

/* Mesa 26.2.2 _mesa_hash_table_u64_create's ownership (mesa26.h): the
 * 21.3.9 table, created without a context, destroyed with 21.3.9's own
 * _mesa_hash_table_u64_destroy (its keys first) when mem_ctx is freed. */
static void
chrome9_hash_table_u64_release(void *owner)
{
   _mesa_hash_table_u64_destroy(*(struct hash_table_u64 **)owner);
}

struct hash_table_u64 *
chrome9_hash_table_u64_create(void *mem_ctx)
{
   struct hash_table_u64 *ht = (_mesa_hash_table_u64_create)(NULL);

   if (!ht || !mem_ctx)
      return ht;
   struct hash_table_u64 **owner = ralloc(mem_ctx, struct hash_table_u64 *);
   if (!owner) {
      _mesa_hash_table_u64_destroy(ht);
      return NULL;
   }
   *owner = ht;
   ralloc_set_destructor(owner, chrome9_hash_table_u64_release);
   return ht;
}

/* fx-chromeh6 part 6 (sprite scenario): 21.3.9 draw_create_fragment_shader
 * (draw_fs.c:44-64) followed by the scan the LLVM-less build leaves empty,
 * with the arguments of draw_fs.c as sdk/gallium/patches/0004 (upstream
 * patches/mesa-draw-fs-texcoord.patch) has it: the inputs named as
 * nir_to_tgsi names the VS outputs, GENERIC n for TEXn without
 * tgsi_texcoord, so the wide point stage matches sprite_coord_enable. The
 * scan runs on the shader the driver received, before its own lowering, as
 * upstream's does inside draw_create_fragment_shader. See mesa26.h. */
struct draw_fragment_shader *
chrome9_draw_create_fragment_shader(struct draw_context *draw,
                                    const struct pipe_shader_state *shader)
{
   struct draw_fragment_shader *dfs = (draw_create_fragment_shader)(draw, shader);

   if (dfs && shader->type == PIPE_SHADER_IR_NIR)
      chrome9_nir_tgsi_scan_shader(shader->ir.nir, &dfs->info,
                                   draw->pipe->screen->get_param(draw->pipe->screen,
                                                                 PIPE_CAP_TGSI_TEXCOORD));
   return dfs;
}
