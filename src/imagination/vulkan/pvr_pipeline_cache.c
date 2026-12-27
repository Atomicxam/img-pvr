/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

/**
 * \file pvr_pipeline_cache.c
 *
 * \brief T220: real VkPipelineCache support (FASE13). See
 * pvr_pipeline_cache.h for the design.
 */

#include "pvr_pipeline_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pvr_descriptor_set.h"
#include "pvr_device.h"
#include "pvr_hw_pass.h"
#include "pvr_mrt.h"
#include "pvr_pass.h"
#include "pvr_csb.h"
#include "pvr_csb_enum_helpers.h"
#include "pvr_pipeline.h"
#include "pvr_sampler.h"

#include "util/blob.h"
#include "util/log.h"
#include "util/macros.h"
#include "util/mesa-blake3.h"
#include "util/os_misc.h"
#include "util/ralloc.h"
#include "util/bitscan.h"

#include "vk_descriptor_set_layout.h"
#include "vk_graphics_state.h"
#include "vk_pipeline.h"
#include "vk_pipeline_cache.h"
#include "vk_pipeline_layout.h"

/* ---------------------------------------------------------------------
 * usc_mrt_setup hashing (shared by the dynamic-rendering and the
 * VkRenderPass path).
 * ------------------------------------------------------------------- */

void pvr_mrt_setup_hash_update(struct mesa_blake3 *ctx,
                               const struct usc_mrt_setup *setup)
{
   uint32_t num_render_targets = setup ? setup->num_render_targets : 0;
   uint32_t num_output_regs = setup ? setup->num_output_regs : 0;
   uint32_t num_tile_buffers = setup ? setup->num_tile_buffers : 0;

   _mesa_blake3_update(ctx, &num_render_targets, sizeof(num_render_targets));
   _mesa_blake3_update(ctx, &num_output_regs, sizeof(num_output_regs));
   _mesa_blake3_update(ctx, &num_tile_buffers, sizeof(num_tile_buffers));

   for (uint32_t i = 0; i < num_render_targets; i++) {
      const struct usc_mrt_resource *res = &setup->mrt_resources[i];
      uint32_t type = res->type;
      uint32_t intermediate_size = res->intermediate_size;

      _mesa_blake3_update(ctx, &type, sizeof(type));
      _mesa_blake3_update(ctx, &intermediate_size, sizeof(intermediate_size));

      if (res->type == USC_MRT_RESOURCE_TYPE_OUTPUT_REG) {
         _mesa_blake3_update(ctx, &res->reg.output_reg, sizeof(res->reg.output_reg));
         _mesa_blake3_update(ctx, &res->reg.offset, sizeof(res->reg.offset));
      } else {
         _mesa_blake3_update(ctx, &res->mem.tile_buffer, sizeof(res->mem.tile_buffer));
         _mesa_blake3_update(ctx, &res->mem.offset_dw, sizeof(res->mem.offset_dw));
      }
   }
}

/* ---------------------------------------------------------------------
 * ycbcr detection (cache-bypass condition).
 * ------------------------------------------------------------------- */

bool pvr_pipeline_layout_has_ycbcr(struct vk_pipeline_layout *layout)
{
   for (uint32_t s = 0; s < layout->set_count; s++) {
      struct vk_descriptor_set_layout *vk_layout = layout->set_layouts[s];
      const struct pvr_descriptor_set_layout *set_layout;

      if (!vk_layout)
         continue;

      set_layout = vk_to_pvr_descriptor_set_layout(vk_layout);

      for (uint32_t b = 0; b < set_layout->binding_count; b++) {
         const struct pvr_descriptor_set_layout_binding *binding =
            &set_layout->bindings[b];

         for (uint32_t i = 0; i < binding->immutable_sampler_count; i++) {
            const struct pvr_sampler *sampler = binding->immutable_samplers[i];

            if (sampler && sampler->vk.ycbcr_conversion)
               return true;
         }
      }
   }

   return false;
}

/* True if every descriptor set layout in `layout` has a real (non-zero)
 * BLAKE3 hash. A zero hash means pvr_CreateDescriptorSetLayout() didn't
 * populate vk.blake3 for some reason (should never happen once this change
 * is in, but bypassing the cache is always safe, so check anyway).
 */
static bool pipeline_layout_blake3_ok(struct vk_pipeline_layout *layout)
{
   static const blake3_hash zero = { 0 };

   for (uint32_t s = 0; s < layout->set_count; s++) {
      struct vk_descriptor_set_layout *vk_layout = layout->set_layouts[s];

      if (!vk_layout)
         continue;

      if (!memcmp(vk_layout->blake3, zero, sizeof(zero)))
         return false;
   }

   return true;
}

static void hash_layout(struct mesa_blake3 *ctx, struct vk_pipeline_layout *layout)
{
   _mesa_blake3_update(ctx, &layout->set_count, sizeof(layout->set_count));

   for (uint32_t s = 0; s < layout->set_count; s++) {
      struct vk_descriptor_set_layout *vk_layout = layout->set_layouts[s];
      uint8_t present = vk_layout != NULL;

      _mesa_blake3_update(ctx, &present, sizeof(present));
      if (present)
         _mesa_blake3_update(ctx, vk_layout->blake3, sizeof(vk_layout->blake3));
   }

   _mesa_blake3_update(ctx, &layout->push_range_count, sizeof(layout->push_range_count));
   for (uint32_t r = 0; r < layout->push_range_count; r++) {
      const VkPushConstantRange *range = &layout->push_ranges[r];

      _mesa_blake3_update(ctx, &range->stageFlags, sizeof(range->stageFlags));
      _mesa_blake3_update(ctx, &range->offset, sizeof(range->offset));
      _mesa_blake3_update(ctx, &range->size, sizeof(range->size));
   }

   for (uint32_t s = 0; s < layout->set_count; s++) {
      _mesa_blake3_update(ctx,
                          &layout->dynamic_descriptor_offset[s],
                          sizeof(layout->dynamic_descriptor_offset[s]));
   }
}

/* ---------------------------------------------------------------------
 * Vertex input / color blend / multisample / dynamic-state hashing.
 * Every field is streamed individually -- never a raw struct -- so
 * compiler-inserted padding never ends up in the key.
 * ------------------------------------------------------------------- */

static void hash_vertex_input(struct mesa_blake3 *ctx,
                              const struct vk_vertex_input_state *vi)
{
   uint8_t present = vi != NULL;

   _mesa_blake3_update(ctx, &present, sizeof(present));
   if (!present)
      return;

   _mesa_blake3_update(ctx, &vi->bindings_valid, sizeof(vi->bindings_valid));
   u_foreach_bit (b, vi->bindings_valid) {
      const struct vk_vertex_binding_state *vb = &vi->bindings[b];

      _mesa_blake3_update(ctx, &vb->stride, sizeof(vb->stride));
      _mesa_blake3_update(ctx, &vb->input_rate, sizeof(vb->input_rate));
      _mesa_blake3_update(ctx, &vb->divisor, sizeof(vb->divisor));
   }

   _mesa_blake3_update(ctx, &vi->attributes_valid, sizeof(vi->attributes_valid));
   u_foreach_bit (a, vi->attributes_valid) {
      const struct vk_vertex_attribute_state *va = &vi->attributes[a];

      _mesa_blake3_update(ctx, &va->binding, sizeof(va->binding));
      _mesa_blake3_update(ctx, &va->format, sizeof(va->format));
      _mesa_blake3_update(ctx, &va->offset, sizeof(va->offset));
   }
}

static void
hash_blend_attachment(struct mesa_blake3 *ctx,
                      const struct vk_color_blend_attachment_state *rt)
{
   _mesa_blake3_update(ctx, &rt->blend_enable, sizeof(rt->blend_enable));
   _mesa_blake3_update(ctx, &rt->src_color_blend_factor, sizeof(rt->src_color_blend_factor));
   _mesa_blake3_update(ctx, &rt->dst_color_blend_factor, sizeof(rt->dst_color_blend_factor));
   _mesa_blake3_update(ctx, &rt->src_alpha_blend_factor, sizeof(rt->src_alpha_blend_factor));
   _mesa_blake3_update(ctx, &rt->dst_alpha_blend_factor, sizeof(rt->dst_alpha_blend_factor));
   _mesa_blake3_update(ctx, &rt->write_mask, sizeof(rt->write_mask));
   _mesa_blake3_update(ctx, &rt->color_blend_op, sizeof(rt->color_blend_op));
   _mesa_blake3_update(ctx, &rt->alpha_blend_op, sizeof(rt->alpha_blend_op));
   _mesa_blake3_update(ctx, &rt->src_premultiplied, sizeof(rt->src_premultiplied));
   _mesa_blake3_update(ctx, &rt->dst_premultiplied, sizeof(rt->dst_premultiplied));
   _mesa_blake3_update(ctx, &rt->blend_overlap, sizeof(rt->blend_overlap));
   _mesa_blake3_update(ctx, &rt->clamp_results, sizeof(rt->clamp_results));
}

static void hash_cb_state(struct mesa_blake3 *ctx,
                          const struct vk_color_blend_state *cb)
{
   uint8_t present = cb != NULL;

   _mesa_blake3_update(ctx, &present, sizeof(present));
   if (!present)
      return;

   _mesa_blake3_update(ctx, &cb->logic_op_enable, sizeof(cb->logic_op_enable));
   _mesa_blake3_update(ctx, &cb->logic_op, sizeof(cb->logic_op));
   _mesa_blake3_update(ctx, &cb->attachment_count, sizeof(cb->attachment_count));
   _mesa_blake3_update(ctx, &cb->color_write_enables, sizeof(cb->color_write_enables));
   _mesa_blake3_update(ctx, cb->blend_constants, sizeof(cb->blend_constants));

   for (uint32_t i = 0; i < cb->attachment_count; i++)
      hash_blend_attachment(ctx, &cb->attachments[i]);
}

static void hash_ms_state(struct mesa_blake3 *ctx,
                          const struct vk_multisample_state *ms)
{
   uint8_t present = ms != NULL;

   _mesa_blake3_update(ctx, &present, sizeof(present));
   if (!present)
      return;

   _mesa_blake3_update(ctx, &ms->rasterization_samples, sizeof(ms->rasterization_samples));
   _mesa_blake3_update(ctx, &ms->sample_shading_enable, sizeof(ms->sample_shading_enable));
   _mesa_blake3_update(ctx, &ms->min_sample_shading, sizeof(ms->min_sample_shading));
   _mesa_blake3_update(ctx, &ms->sample_mask, sizeof(ms->sample_mask));
   _mesa_blake3_update(ctx, &ms->alpha_to_coverage_enable, sizeof(ms->alpha_to_coverage_enable));
   _mesa_blake3_update(ctx, &ms->alpha_to_one_enable, sizeof(ms->alpha_to_one_enable));
   _mesa_blake3_update(ctx, &ms->sample_locations_enable, sizeof(ms->sample_locations_enable));

   uint8_t has_locations = ms->sample_locations != NULL;
   _mesa_blake3_update(ctx, &has_locations, sizeof(has_locations));
   if (has_locations) {
      const struct vk_sample_locations_state *sl = ms->sample_locations;

      _mesa_blake3_update(ctx, &sl->per_pixel, sizeof(sl->per_pixel));
      _mesa_blake3_update(ctx, &sl->grid_size, sizeof(sl->grid_size));
      _mesa_blake3_update(ctx, sl->locations, sizeof(sl->locations));
   }
}

/* ---------------------------------------------------------------------
 * Attachment formats / render-target allocation.
 * ------------------------------------------------------------------- */

static void hash_attachments_dynamic_rendering(struct mesa_blake3 *ctx,
                                                const struct vk_render_pass_state *rp,
                                                const struct usc_mrt_setup *mrt_setup)
{
   _mesa_blake3_update(ctx, &rp->color_attachment_count, sizeof(rp->color_attachment_count));
   _mesa_blake3_update(ctx,
                       rp->color_attachment_formats,
                       sizeof(VkFormat) * rp->color_attachment_count);
   _mesa_blake3_update(ctx, &rp->depth_attachment_format, sizeof(rp->depth_attachment_format));
   _mesa_blake3_update(ctx, &rp->stencil_attachment_format, sizeof(rp->stencil_attachment_format));

   pvr_mrt_setup_hash_update(ctx, mrt_setup);
}

static void hash_attachments_render_pass(struct mesa_blake3 *ctx,
                                         const struct pvr_render_pass *pass,
                                         const struct pvr_render_subpass *subpass,
                                         const struct pvr_renderpass_hwsetup_subpass *hw_subpass)
{
   _mesa_blake3_update(ctx, &subpass->color_count, sizeof(subpass->color_count));
   for (uint32_t i = 0; i < subpass->color_count; i++) {
      uint32_t idx = subpass->color_attachments[i];

      _mesa_blake3_update(ctx, &idx, sizeof(idx));
      if (idx != VK_ATTACHMENT_UNUSED) {
         _mesa_blake3_update(ctx,
                             &pass->attachments[idx].vk_format,
                             sizeof(pass->attachments[idx].vk_format));
      }
   }

   _mesa_blake3_update(ctx, &subpass->depth_stencil_attachment, sizeof(subpass->depth_stencil_attachment));
   if (subpass->depth_stencil_attachment != VK_ATTACHMENT_UNUSED) {
      uint32_t idx = subpass->depth_stencil_attachment;

      _mesa_blake3_update(ctx,
                          &pass->attachments[idx].vk_format,
                          sizeof(pass->attachments[idx].vk_format));
      _mesa_blake3_update(ctx,
                          &pass->attachments[idx].aspects,
                          sizeof(pass->attachments[idx].aspects));
   }

   _mesa_blake3_update(ctx, &subpass->input_count, sizeof(subpass->input_count));
   for (uint32_t i = 0; i < subpass->input_count; i++) {
      uint32_t idx = subpass->input_attachments[i].attachment_idx;

      _mesa_blake3_update(ctx, &idx, sizeof(idx));
      if (idx != VK_ATTACHMENT_UNUSED) {
         _mesa_blake3_update(ctx,
                             &pass->attachments[idx].vk_format,
                             sizeof(pass->attachments[idx].vk_format));
         _mesa_blake3_update(ctx,
                             &hw_subpass->input_access[i].type,
                             sizeof(hw_subpass->input_access[i].type));
         _mesa_blake3_update(ctx,
                             &hw_subpass->input_access[i].on_chip_rt,
                             sizeof(hw_subpass->input_access[i].on_chip_rt));
      }
   }

   _mesa_blake3_update(ctx, &hw_subpass->z_replicate, sizeof(hw_subpass->z_replicate));

   pvr_mrt_setup_hash_update(ctx, &hw_subpass->setup);
}

/* ---------------------------------------------------------------------
 * Per-stage SPIR-V hashing. Every active stage goes into every key (see
 * the file-level comment for why).
 * ------------------------------------------------------------------- */

static void hash_stage(struct mesa_blake3 *ctx,
                       VkPipelineCreateFlags2KHR pipeline_flags,
                       const VkPipelineShaderStageCreateInfo *stage_info)
{
   uint8_t present = stage_info != NULL;

   _mesa_blake3_update(ctx, &present, sizeof(present));
   if (!present)
      return;

   unsigned char stage_hash[BLAKE3_OUT_LEN];

   /* rstate = NULL: this driver does not support VK_EXT_pipeline_robustness,
    * so robustness can only vary through the four device features hashed
    * below (device-global, never per-stage here).
    */
   vk_pipeline_hash_shader_stage(pipeline_flags, stage_info, NULL, stage_hash);
   _mesa_blake3_update(ctx, stage_hash, sizeof(stage_hash));
}

static void hash_device_features(struct mesa_blake3 *ctx, struct pvr_device *device)
{
   uint8_t feat_bits =
      (device->vk.enabled_features.robustBufferAccess ? 1 : 0) |
      (device->vk.enabled_features.nullDescriptor ? 2 : 0) |
      (device->vk.enabled_features.image2DViewOf3D ? 4 : 0) |
      (device->vk.enabled_features.imageSlicedViewOf3D ? 8 : 0) |
      (device->vk.enabled_features.sampler2DViewOf3D ? 16 : 0);

   _mesa_blake3_update(ctx, &feat_bits, sizeof(feat_bits));
}

/* ---------------------------------------------------------------------
 * Public key builders.
 * ------------------------------------------------------------------- */

void pvr_graphics_pipeline_cache_key(struct pvr_device *device,
                                     const VkGraphicsPipelineCreateInfo *pCreateInfo,
                                     const struct pvr_graphics_pipeline *gfx_pipeline,
                                     const struct vk_graphics_pipeline_state *state,
                                     const struct usc_mrt_setup *mrt_setup,
                                     bool fs_active,
                                     struct pvr_pipeline_cache_key *key)
{
   struct vk_pipeline_layout *layout = gfx_pipeline->base.layout;
   const VkPipelineCreateFlags2KHR pipeline_flags = gfx_pipeline->base.pipeline_flags;

   key->valid = false;

   /* Bypass conditions decided entirely from data available before any NIR
    * work -- see the file-level comment for why each one is unsafe to
    * cache with this key.
    *
    * NB: this driver never actually populates pvr_pipeline::pipeline_flags
    * (pvr_pipeline_init() leaves it at the zalloc()'d 0; the KHR2 flags it
    * would carry -- VIEW_INDEX_FROM_DEVICE_INDEX/UNALIGNED_DISPATCH -- are
    * unused by this driver today, see vk_pipeline_hash_shader_stage()'s own
    * masking). The capture-statistics/internal-representations bits that
    * matter here are checked directly off pCreateInfo->flags below,
    * exactly like pvr_graphics_pipeline_compile() itself does (it never
    * reads pipeline_flags for this either).
    */
   if (pCreateInfo->flags & (VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR |
                            VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR)) {
      return;
   }

   if (pvr_pipeline_layout_has_ycbcr(layout))
      return;

   if (!pipeline_layout_blake3_ok(layout))
      return;

   struct mesa_blake3 ctx;
   _mesa_blake3_init(&ctx);

   for (mesa_shader_stage stage = 0; stage < MESA_SHADER_STAGES; stage++) {
      size_t stage_index = gfx_pipeline->stage_indices[stage];

      if (stage == MESA_SHADER_FRAGMENT && stage_index == (size_t) ~0 && fs_active) {
         /* Rogue-architecture devices always need a pixel/fragment output
          * program; when the app didn't provide one, the driver generates
          * a fixed, parameterless passthrough NIR shader
          * (pvr_usc_fs_pfo_passthrough_nir()) that is identical on every
          * pipeline that needs it. Hash a fixed marker instead of a
          * (nonexistent) SPIR-V hash -- this is what lets every
          * depth/stencil-only pipeline on this chip share the same
          * fragment-stage cache entry.
          */
         uint8_t tag = 2;
         _mesa_blake3_update(&ctx, &tag, sizeof(tag));
         continue;
      }

      const VkPipelineShaderStageCreateInfo *stage_info =
         stage_index == (size_t) ~0 ? NULL : &pCreateInfo->pStages[stage_index];

      hash_stage(&ctx, pipeline_flags, stage_info);
   }

   hash_device_features(&ctx, device);

   bool multiview;
   if (pCreateInfo->renderPass) {
      VK_FROM_HANDLE(pvr_render_pass, pass, pCreateInfo->renderPass);
      multiview = pass->multiview_enabled;
   } else {
      /* Matches pvr_early_init_shader_data()'s non-renderpass branch: it
       * reads VkPipelineRenderingCreateInfo::viewMask, which is exactly
       * what vk_multiview_state::view_mask is filled from for this driver
       * (pvr_rendering_info_setup()).
       */
      multiview = state->mv && state->mv->view_mask != 0;
   }
   _mesa_blake3_update(&ctx, &multiview, sizeof(multiview));

   hash_vertex_input(&ctx, state->vi);
   hash_cb_state(&ctx, state->cb);
   hash_ms_state(&ctx, state->ms);

   _mesa_blake3_update(&ctx, state->dynamic, sizeof(state->dynamic));

   if (pCreateInfo->renderPass) {
      VK_FROM_HANDLE(pvr_render_pass, pass, pCreateInfo->renderPass);
      const struct pvr_render_subpass *subpass = &pass->subpasses[pCreateInfo->subpass];
      const struct pvr_renderpass_hw_map *subpass_map =
         &pass->hw_setup->subpass_map[pCreateInfo->subpass];
      const struct pvr_renderpass_hwsetup_subpass *hw_subpass =
         &pass->hw_setup->renders[subpass_map->render].subpasses[subpass_map->subpass];

      hash_attachments_render_pass(&ctx, pass, subpass, hw_subpass);
   } else {
      if (!state->rp) {
         /* Shouldn't happen for a graphics pipeline that has any fragment
          * output on this driver, but bypass rather than guess. */
         return;
      }

      hash_attachments_dynamic_rendering(&ctx, state->rp, mrt_setup);
   }

   hash_layout(&ctx, layout);

   blake3_hash digest;
   _mesa_blake3_final(&ctx, digest);
   STATIC_ASSERT(sizeof(key->bytes) == sizeof(digest));
   memcpy(key->bytes, digest, sizeof(key->bytes));
   key->valid = true;
}

void pvr_compute_pipeline_cache_key(struct pvr_device *device,
                                    VkPipelineCreateFlags2KHR pipeline_flags,
                                    const VkComputePipelineCreateInfo *pCreateInfo,
                                    struct vk_pipeline_layout *layout,
                                    struct pvr_pipeline_cache_key *key)
{
   key->valid = false;

   /* See the matching comment in pvr_graphics_pipeline_cache_key(): checked
    * off pCreateInfo->flags directly, exactly like
    * pvr_compute_pipeline_compile() itself does.
    */
   if (pCreateInfo->flags & (VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR |
                            VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR)) {
      return;
   }

   if (pvr_pipeline_layout_has_ycbcr(layout))
      return;

   if (!pipeline_layout_blake3_ok(layout))
      return;

   struct mesa_blake3 ctx;
   _mesa_blake3_init(&ctx);

   hash_stage(&ctx, pipeline_flags, &pCreateInfo->stage);
   hash_device_features(&ctx, device);
   hash_layout(&ctx, layout);

   blake3_hash digest;
   _mesa_blake3_final(&ctx, digest);
   memcpy(key->bytes, digest, sizeof(key->bytes));
   key->valid = true;
}

/* ---------------------------------------------------------------------
 * Cache object: one compiled stage. Serializable, so it also reaches the
 * disk cache and vkGetPipelineCacheData() and survives the process.
 * ------------------------------------------------------------------- */

struct pvr_pipeline_cache_object {
   struct vk_pipeline_cache_object base;

   mesa_shader_stage stage;
   pco_data data;
   uint32_t binary_size;
   void *binary;

   bool has_coeff_program;
   struct pvr_pds_coeff_loading_program coeff_program;
   bool is_passthrough;
};

static void
pvr_pipeline_cache_object_destroy(UNUSED struct vk_device *device,
                                  struct vk_pipeline_cache_object *object)
{
   struct pvr_pipeline_cache_object *obj =
      container_of(object, struct pvr_pipeline_cache_object, base);

   /* key_data and the deep copies below (desc_sets[].bindings, binary) are
    * all ralloc children of `obj` -- one free is enough.
    */
   ralloc_free(obj);
}

static bool
pvr_pipeline_cache_object_serialize(struct vk_pipeline_cache_object *object,
                                    struct blob *blob);

static struct vk_pipeline_cache_object *
pvr_pipeline_cache_object_deserialize(struct vk_pipeline_cache *cache,
                                      const void *key_data,
                                      size_t key_size,
                                      struct blob_reader *blob);

static const struct vk_pipeline_cache_object_ops pvr_pipeline_cache_object_ops = {
   .serialize = pvr_pipeline_cache_object_serialize,
   .deserialize = pvr_pipeline_cache_object_deserialize,
   .destroy = pvr_pipeline_cache_object_destroy,
};

static void build_cache_key_data(uint8_t out[33],
                                 const struct pvr_pipeline_cache_key *key,
                                 mesa_shader_stage stage)
{
   memcpy(out, key->bytes, sizeof(key->bytes));
   out[32] = (uint8_t) stage;
}

/* Deep-copies desc_sets[].bindings out of `data` (which may be about to be
 * freed, e.g. the pipeline's own shader_mem_ctx) into fresh, independently
 * owned arrays parented to `mem_ctx`. xfb_info is asserted NULL: pipelines
 * that use transform feedback never reach this path (see the
 * `data->vs.xfb_info` check in pvr_pipeline_cache_store_stage()).
 */
static bool deep_copy_desc_sets(void *mem_ctx, pco_data *data)
{
   for (uint32_t s = 0; s < ARRAY_SIZE(data->common.desc_sets); s++) {
      pco_descriptor_set_data *dst = &data->common.desc_sets[s];

      if (!dst->bindings)
         continue;

      pco_binding_data *copy =
         rzalloc_array_size(mem_ctx, sizeof(*copy), dst->binding_count);
      if (!copy)
         return false;

      memcpy(copy, dst->bindings, sizeof(*copy) * dst->binding_count);
      dst->bindings = copy;
   }

   return true;
}

/* On-disk format: raw structs with every pointer cleared, then the pointed-to
 * data. Raw structs are fine here because pipelineCacheUUID and the disk cache
 * key both include the build id, so only this exact build reads them back.
 */
#define PVR_PIPELINE_CACHE_MAGIC 0x54323230u /* "T220" */

static bool
pvr_pipeline_cache_object_serialize(struct vk_pipeline_cache_object *object,
                                    struct blob *blob)
{
   const struct pvr_pipeline_cache_object *obj =
      container_of(object, struct pvr_pipeline_cache_object, base);
   pco_data data = obj->data;

   for (uint32_t s = 0; s < ARRAY_SIZE(data.common.desc_sets); s++)
      data.common.desc_sets[s].bindings = NULL;

   blob_write_uint32(blob, PVR_PIPELINE_CACHE_MAGIC);
   blob_write_uint32(blob, obj->stage);
   blob_write_uint32(blob, obj->has_coeff_program);
   blob_write_uint32(blob, obj->is_passthrough);
   blob_write_uint32(blob, obj->binary_size);
   blob_write_bytes(blob, &data, sizeof(data));
   blob_write_bytes(blob, &obj->coeff_program, sizeof(obj->coeff_program));

   for (uint32_t s = 0; s < ARRAY_SIZE(data.common.desc_sets); s++) {
      const pco_descriptor_set_data *set = &obj->data.common.desc_sets[s];
      const uint32_t count = set->bindings ? set->binding_count : 0;

      blob_write_uint32(blob, set->bindings != NULL);
      if (count)
         blob_write_bytes(blob, set->bindings, sizeof(*set->bindings) * count);
   }

   blob_write_bytes(blob, obj->binary, obj->binary_size);

   return !blob->out_of_memory;
}

static struct vk_pipeline_cache_object *
pvr_pipeline_cache_object_deserialize(struct vk_pipeline_cache *cache,
                                      const void *key_data,
                                      size_t key_size,
                                      struct blob_reader *blob)
{
   struct pvr_pipeline_cache_object *obj;
   uint8_t *key_copy;

   if (blob_read_uint32(blob) != PVR_PIPELINE_CACHE_MAGIC)
      return NULL;

   obj = rzalloc_size(NULL, sizeof(*obj));
   if (!obj)
      return NULL;

   key_copy = ralloc_array_size(obj, 1, key_size);
   if (!key_copy)
      goto fail;
   memcpy(key_copy, key_data, key_size);

   vk_pipeline_cache_object_init(cache->base.device,
                                 &obj->base,
                                 &pvr_pipeline_cache_object_ops,
                                 key_copy,
                                 key_size);

   obj->stage = blob_read_uint32(blob);
   obj->has_coeff_program = blob_read_uint32(blob);
   obj->is_passthrough = blob_read_uint32(blob);
   obj->binary_size = blob_read_uint32(blob);
   blob_copy_bytes(blob, &obj->data, sizeof(obj->data));
   blob_copy_bytes(blob, &obj->coeff_program, sizeof(obj->coeff_program));
   obj->coeff_program.data_segment = NULL;

   if (blob->overrun)
      goto fail;

   for (uint32_t s = 0; s < ARRAY_SIZE(obj->data.common.desc_sets); s++) {
      pco_descriptor_set_data *set = &obj->data.common.desc_sets[s];
      const bool present = blob_read_uint32(blob);
      const size_t size = sizeof(*set->bindings) * (size_t)set->binding_count;
      const void *src;

      set->bindings = NULL;
      if (!present)
         continue;

      /* Bounds-checked by the reader before anything is allocated. */
      src = blob_read_bytes(blob, size);
      if (blob->overrun)
         goto fail;

      set->bindings = rzalloc_array_size(obj,
                                         sizeof(*set->bindings),
                                         set->binding_count);
      if (!set->bindings)
         goto fail;
      if (size)
         memcpy(set->bindings, src, size);
   }

   const void *binary = blob_read_bytes(blob, obj->binary_size);
   if (blob->overrun)
      goto fail;

   obj->binary = ralloc_size(obj, obj->binary_size ? obj->binary_size : 1);
   if (!obj->binary)
      goto fail;
   if (obj->binary_size)
      memcpy(obj->binary, binary, obj->binary_size);

   return &obj->base;

fail:
   ralloc_free(obj);
   return NULL;
}

void pvr_pipeline_cache_store_stage(
   struct pvr_device *device,
   struct vk_pipeline_cache *cache,
   const struct pvr_pipeline_cache_key *key,
   mesa_shader_stage stage,
   const pco_data *data,
   const void *binary,
   uint32_t binary_size,
   bool has_coeff_program,
   const struct pvr_pds_coeff_loading_program *coeff_program,
   bool is_passthrough)
{
   if (!cache || !key->valid)
      return;

   /* Transform feedback: nir_xfb_info's lifetime is not modelled by this
    * cache (see file comment). Only look at it for the vertex stage: vs, fs
    * and cs share a union, so for the others these bytes are something else.
    */
   if (stage == MESA_SHADER_VERTEX && data->vs.xfb_info != NULL)
      return;

   struct pvr_pipeline_cache_object *obj = rzalloc_size(NULL, sizeof(*obj));
   if (!obj)
      return;

   uint8_t *key_data = ralloc_array_size(obj, 1, 33);
   if (!key_data) {
      ralloc_free(obj);
      return;
   }
   build_cache_key_data(key_data, key, stage);

   vk_pipeline_cache_object_init(&device->vk,
                                 &obj->base,
                                 &pvr_pipeline_cache_object_ops,
                                 key_data,
                                 33);

   obj->stage = stage;
   obj->data = *data;

   if (!deep_copy_desc_sets(obj, &obj->data)) {
      ralloc_free(obj);
      return;
   }

   obj->binary_size = binary_size;
   obj->binary = ralloc_size(obj, binary_size ? binary_size : 1);
   if (!obj->binary) {
      ralloc_free(obj);
      return;
   }
   if (binary_size)
      memcpy(obj->binary, binary, binary_size);

   obj->has_coeff_program = has_coeff_program;
   if (has_coeff_program) {
      obj->coeff_program = *coeff_program;
      /* Only the fields set by
       * pvr_graphics_pipeline_setup_fragment_coeff_program() are valid at
       * this point; data_segment/data_size/code_size/temps_used are filled
       * in later by pvr_pds_coeff_program_create_and_upload(), which reads
       * none of them as input. Zero them explicitly so nothing stale is
       * ever read back.
       */
      obj->coeff_program.data_segment = NULL;
      obj->coeff_program.data_size = 0;
      obj->coeff_program.code_size = 0;
      obj->coeff_program.temps_used = 0;
   }
   obj->is_passthrough = is_passthrough;

   struct vk_pipeline_cache_object *inserted =
      vk_pipeline_cache_add_object(cache, &obj->base);
   vk_pipeline_cache_object_unref(&device->vk, inserted);
}

bool pvr_pipeline_cache_lookup_stage(struct pvr_device *device,
                                     struct vk_pipeline_cache *cache,
                                     const struct pvr_pipeline_cache_key *key,
                                     mesa_shader_stage stage,
                                     struct pvr_cached_stage *out)
{
   uint8_t key_data[33];
   bool cache_hit;

   if (!cache || !key->valid)
      return false;

   build_cache_key_data(key_data, key, stage);

   struct vk_pipeline_cache_object *object =
      vk_pipeline_cache_lookup_object(cache,
                                      key_data,
                                      sizeof(key_data),
                                      &pvr_pipeline_cache_object_ops,
                                      &cache_hit);
   if (!object)
      return false;

   struct pvr_pipeline_cache_object *obj =
      container_of(object, struct pvr_pipeline_cache_object, base);

   if (obj->stage != stage) {
      vk_pipeline_cache_object_unref(&device->vk, object);
      return false;
   }

   memset(out, 0, sizeof(*out));
   out->data = obj->data;

   /* NULL parent: each binding array becomes its own independent
    * top-level ralloc allocation, matching exactly how
    * pvr_init_descriptors() allocates them for a freshly compiled
    * pipeline and how pvr_cached_stage_finish() frees them individually.
    */
   if (!deep_copy_desc_sets(NULL, &out->data)) {
      /* Rare OOM-only failure path: report a cache miss (safe/correct)
       * rather than risk a dangling pointer. Any arrays already copied
       * before the failure are independent top-level allocations and are
       * intentionally leaked here (OOM path, not worth the bookkeeping). */
      vk_pipeline_cache_object_unref(&device->vk, object);
      return false;
   }

   out->binary_size = obj->binary_size;
   out->binary = malloc(obj->binary_size ? obj->binary_size : 1);
   if (!out->binary) {
      pvr_cached_stage_finish(out);
      vk_pipeline_cache_object_unref(&device->vk, object);
      return false;
   }
   if (obj->binary_size)
      memcpy(out->binary, obj->binary, obj->binary_size);

   out->has_coeff_program = obj->has_coeff_program;
   out->coeff_program = obj->coeff_program;
   out->is_passthrough = obj->is_passthrough;

   vk_pipeline_cache_object_unref(&device->vk, object);
   return true;
}

void pvr_cached_stage_finish(struct pvr_cached_stage *stage)
{
   /* data.common.desc_sets[].bindings were allocated with
    * rzalloc_array_size(NULL, ...) via deep_copy_desc_sets(), matching
    * exactly how pvr_init_descriptors() allocates them for a freshly
    * compiled pipeline (see pvr_pipeline_destroy_shader_data(), which frees
    * them the same way regardless of whether they came from a compile or
    * the cache).
    */
   for (uint32_t s = 0; s < ARRAY_SIZE(stage->data.common.desc_sets); s++)
      ralloc_free(stage->data.common.desc_sets[s].bindings);

   free(stage->binary);
   memset(stage, 0, sizeof(*stage));
}

pco_shader *pvr_cached_stage_to_pco_shader(pco_ctx *ctx,
                                           mesa_shader_stage stage,
                                           const struct pvr_cached_stage *cached,
                                           void *mem_ctx)
{
   return pco_shader_import(ctx, stage, &cached->data, cached->binary,
                            cached->binary_size, mem_ctx);
}

/* ---------------------------------------------------------------------
 * PVR_T220_CACHE_CHECK=1
 * ------------------------------------------------------------------- */

bool pvr_pipeline_cache_check_enabled(void)
{
   static int enabled = -1;

   if (enabled < 0)
      enabled = os_get_option("PVR_T220_CACHE_CHECK") ? 1 : 0;

   return enabled == 1;
}

static bool range_eq(pco_range a, pco_range b)
{
   return a.start == b.start && a.count == b.count && a.stride == b.stride;
}

#define CHECK_FIELD(label, a, b)                                        \
   do {                                                                 \
      if (memcmp(&(a), &(b), sizeof(a))) {                              \
         mesa_loge("T220 CACHE CHECK: pipeline cache mismatch in %s "    \
                   "(stage %s)",                                       \
                   label,                                               \
                   stage_name);                                         \
         abort();                                                       \
      }                                                                 \
   } while (0)

#define CHECK_RANGE(label, a, b)                                        \
   do {                                                                 \
      if (!range_eq((a), (b))) {                                        \
         mesa_loge("T220 CACHE CHECK: pipeline cache mismatch in %s "    \
                   "(stage %s)",                                       \
                   label,                                               \
                   stage_name);                                         \
         abort();                                                       \
      }                                                                 \
   } while (0)

static void check_common_data(const char *stage_name,
                              const pco_common_data *a,
                              const pco_common_data *b)
{
   for (uint32_t i = 0; i < ARRAY_SIZE(a->sys_vals); i++)
      CHECK_RANGE("common.sys_vals[]", a->sys_vals[i], b->sys_vals[i]);

   for (uint32_t s = 0; s < ARRAY_SIZE(a->desc_sets); s++) {
      CHECK_RANGE("common.desc_sets[].range", a->desc_sets[s].range, b->desc_sets[s].range);
      CHECK_RANGE("common.desc_sets[].dynamic_range",
                 a->desc_sets[s].dynamic_range,
                 b->desc_sets[s].dynamic_range);
      CHECK_FIELD("common.desc_sets[].binding_count",
                 a->desc_sets[s].binding_count,
                 b->desc_sets[s].binding_count);
      CHECK_FIELD("common.desc_sets[].used", a->desc_sets[s].used, b->desc_sets[s].used);

      for (uint32_t bi = 0; bi < a->desc_sets[s].binding_count; bi++) {
         const pco_binding_data *ba = &a->desc_sets[s].bindings[bi];
         const pco_binding_data *bb = &b->desc_sets[s].bindings[bi];

         CHECK_RANGE("common.desc_sets[].bindings[].range", ba->range, bb->range);
         CHECK_FIELD("common.desc_sets[].bindings[].used", ba->used, bb->used);
         CHECK_FIELD("common.desc_sets[].bindings[].is_img_smp", ba->is_img_smp, bb->is_img_smp);
         CHECK_FIELD("common.desc_sets[].bindings[].is_inline_ubo",
                    ba->is_inline_ubo,
                    bb->is_inline_ubo);
      }
   }

   CHECK_RANGE("common.push_consts.range", a->push_consts.range, b->push_consts.range);
   CHECK_FIELD("common.push_consts.used", a->push_consts.used, b->push_consts.used);
   CHECK_RANGE("common.point_sampler", a->point_sampler, b->point_sampler);
   CHECK_RANGE("common.ia_sampler", a->ia_sampler, b->ia_sampler);

   CHECK_FIELD("common.temps", a->temps, b->temps);
   CHECK_FIELD("common.vtxins", a->vtxins, b->vtxins);
   CHECK_FIELD("common.interns", a->interns, b->interns);
   CHECK_FIELD("common.spilled_temps", a->spilled_temps, b->spilled_temps);
   CHECK_RANGE("common.spill_info", a->spill_info, b->spill_info);
   CHECK_FIELD("common.scratch", a->scratch, b->scratch);
   CHECK_RANGE("common.scratch_info", a->scratch_info, b->scratch_info);
   CHECK_FIELD("common.coeffs", a->coeffs, b->coeffs);
   CHECK_FIELD("common.shareds", a->shareds, b->shareds);
   CHECK_FIELD("common.entry_offset", a->entry_offset, b->entry_offset);

   CHECK_FIELD("common.uses.atomics", a->uses.atomics, b->uses.atomics);
   CHECK_FIELD("common.uses.barriers", a->uses.barriers, b->uses.barriers);
   CHECK_FIELD("common.uses.side_effects", a->uses.side_effects, b->uses.side_effects);
   CHECK_FIELD("common.uses.empty", a->uses.empty, b->uses.empty);
   CHECK_FIELD("common.uses.point_sampler", a->uses.point_sampler, b->uses.point_sampler);
   CHECK_FIELD("common.uses.ia_sampler", a->uses.ia_sampler, b->uses.ia_sampler);
   CHECK_FIELD("common.uses.usclib", a->uses.usclib, b->uses.usclib);

   CHECK_FIELD("common.robust_buffer_access", a->robust_buffer_access, b->robust_buffer_access);
   CHECK_FIELD("common.null_descriptor", a->null_descriptor, b->null_descriptor);
   CHECK_FIELD("common.image_2d_view_of_3d", a->image_2d_view_of_3d, b->image_2d_view_of_3d);
   CHECK_FIELD("common.sampler_2d_view_of_3d", a->sampler_2d_view_of_3d, b->sampler_2d_view_of_3d);
   CHECK_FIELD("common.image_sliced_view_of_3d",
              a->image_sliced_view_of_3d,
              b->image_sliced_view_of_3d);
   CHECK_FIELD("common.multiview", a->multiview, b->multiview);
}

static void check_vs_data(const char *stage_name, const pco_vs_data *a, const pco_vs_data *b)
{
   for (uint32_t i = 0; i < ARRAY_SIZE(a->attribs); i++)
      CHECK_RANGE("vs.attribs[]", a->attribs[i], b->attribs[i]);

   CHECK_FIELD("vs.attrib_formats", a->attrib_formats, b->attrib_formats);

   for (uint32_t i = 0; i < ARRAY_SIZE(a->varyings); i++)
      CHECK_RANGE("vs.varyings[]", a->varyings[i], b->varyings[i]);

   CHECK_FIELD("vs.clip_count", a->clip_count, b->clip_count);
   CHECK_FIELD("vs.cull_count", a->cull_count, b->cull_count);

   /* xfb_info is always NULL on both sides: xfb pipelines never reach the
    * cache (pvr_pipeline_cache_store_stage() refuses to store them).
    */
   CHECK_FIELD("vs.xfb_info (expected NULL)", a->xfb_info, b->xfb_info);

   CHECK_FIELD("vs.f32_smooth", a->f32_smooth, b->f32_smooth);
   CHECK_FIELD("vs.f32_flat", a->f32_flat, b->f32_flat);
   CHECK_FIELD("vs.f32_npc", a->f32_npc, b->f32_npc);
   CHECK_FIELD("vs.f16_smooth", a->f16_smooth, b->f16_smooth);
   CHECK_FIELD("vs.f16_flat", a->f16_flat, b->f16_flat);
   CHECK_FIELD("vs.f16_npc", a->f16_npc, b->f16_npc);
   CHECK_FIELD("vs.vtxouts", a->vtxouts, b->vtxouts);
}

static void check_fs_data(const char *stage_name, const pco_fs_data *a, const pco_fs_data *b)
{
   for (uint32_t i = 0; i < ARRAY_SIZE(a->varyings); i++)
      CHECK_RANGE("fs.varyings[]", a->varyings[i], b->varyings[i]);

   for (uint32_t i = 0; i < ARRAY_SIZE(a->outputs); i++)
      CHECK_RANGE("fs.outputs[]", a->outputs[i], b->outputs[i]);

   CHECK_FIELD("fs.output_tile_buffers", a->output_tile_buffers, b->output_tile_buffers);
   CHECK_FIELD("fs.output_formats", a->output_formats, b->output_formats);

   for (uint32_t i = 0; i < ARRAY_SIZE(a->ias_onchip); i++)
      CHECK_RANGE("fs.ias_onchip[]", a->ias_onchip[i], b->ias_onchip[i]);

   CHECK_FIELD("fs.ia_formats", a->ia_formats, b->ia_formats);
   CHECK_FIELD("fs.ia_tile_buffers", a->ia_tile_buffers, b->ia_tile_buffers);
   CHECK_FIELD("fs.ia_has_stencil", a->ia_has_stencil, b->ia_has_stencil);
   CHECK_FIELD("fs.num_tile_buffers", a->num_tile_buffers, b->num_tile_buffers);
   CHECK_RANGE("fs.meta", a->meta, b->meta);
   CHECK_FIELD("fs.z_replicate", a->z_replicate, b->z_replicate);

   /* nir_lower_blend_options / blend_consts* / sample_locations /
    * rasterization_samples / tile_buffers: compared as raw blocks. They
    * are fully determined by vk_color_blend_state/vk_multisample_state and
    * output_formats, which are already covered above and in the pipeline
    * key, so in practice they never differ on a real cache hit; a false
    * abort here (if any inter-compile padding ever differed) is a
    * CHECK-mode-only inconvenience, never a production correctness risk
    * (CHECK mode is diagnostic-only, see file comment).
    */
   CHECK_FIELD("fs.blend_opts (raw)", a->blend_opts, b->blend_opts);
   CHECK_RANGE("fs.blend_consts", a->blend_consts, b->blend_consts);
   CHECK_FIELD("fs.blend_consts_needed", a->blend_consts_needed, b->blend_consts_needed);
   CHECK_FIELD("fs.rasterization_samples", a->rasterization_samples, b->rasterization_samples);
   CHECK_RANGE("fs.tile_buffers", a->tile_buffers, b->tile_buffers);
   CHECK_RANGE("fs.sample_locations", a->sample_locations, b->sample_locations);
   CHECK_FIELD("fs.view_index_slot", a->view_index_slot, b->view_index_slot);

   CHECK_FIELD("fs.uses.w", a->uses.w, b->uses.w);
   CHECK_FIELD("fs.uses.z", a->uses.z, b->uses.z);
   CHECK_FIELD("fs.uses.pntc", a->uses.pntc, b->uses.pntc);
   CHECK_FIELD("fs.uses.phase_change", a->uses.phase_change, b->uses.phase_change);
   CHECK_FIELD("fs.uses.fbfetch", a->uses.fbfetch, b->uses.fbfetch);
   CHECK_FIELD("fs.uses.depth_feedback", a->uses.depth_feedback, b->uses.depth_feedback);
   CHECK_FIELD("fs.uses.discard", a->uses.discard, b->uses.discard);
   CHECK_FIELD("fs.uses.sample_shading", a->uses.sample_shading, b->uses.sample_shading);
   CHECK_FIELD("fs.uses.sample_locations", a->uses.sample_locations, b->uses.sample_locations);
   CHECK_FIELD("fs.uses.alpha_to_coverage", a->uses.alpha_to_coverage, b->uses.alpha_to_coverage);
   CHECK_FIELD("fs.uses.olchk_skip", a->uses.olchk_skip, b->uses.olchk_skip);
   CHECK_FIELD("fs.meta_present.color_write_enable",
              a->meta_present.color_write_enable,
              b->meta_present.color_write_enable);
}

static void check_cs_data(const char *stage_name, const pco_cs_data *a, const pco_cs_data *b)
{
   CHECK_FIELD("cs.workgroup_size", a->workgroup_size, b->workgroup_size);
   CHECK_RANGE("cs.shmem", a->shmem, b->shmem);
   CHECK_FIELD("cs.zero_shmem", a->zero_shmem, b->zero_shmem);
   CHECK_FIELD("cs.global_shmem", a->global_shmem, b->global_shmem);
}

void pvr_pipeline_cache_check(
   const char *stage_name,
   mesa_shader_stage stage,
   const struct pvr_cached_stage *cached,
   const pco_data *fresh_data,
   const void *fresh_binary,
   uint32_t fresh_binary_size,
   bool fresh_has_coeff_program,
   const struct pvr_pds_coeff_loading_program *fresh_coeff_program,
   bool fresh_is_passthrough)
{
   if (!pvr_pipeline_cache_check_enabled())
      return;

   if (cached->binary_size != fresh_binary_size ||
       memcmp(cached->binary, fresh_binary, fresh_binary_size)) {
      mesa_loge("T220 CACHE CHECK: binary mismatch (stage %s): "
               "cached %u bytes, fresh %u bytes",
               stage_name,
               cached->binary_size,
               fresh_binary_size);
      abort();
   }

   check_common_data(stage_name, &cached->data.common, &fresh_data->common);

   switch (stage) {
   case MESA_SHADER_VERTEX:
      check_vs_data(stage_name, &cached->data.vs, &fresh_data->vs);
      break;
   case MESA_SHADER_FRAGMENT:
      check_fs_data(stage_name, &cached->data.fs, &fresh_data->fs);
      break;
   case MESA_SHADER_COMPUTE:
      check_cs_data(stage_name, &cached->data.cs, &fresh_data->cs);
      break;
   default:
      break;
   }

   if (cached->has_coeff_program != fresh_has_coeff_program) {
      mesa_loge("T220 CACHE CHECK: coeff program presence mismatch (stage %s)",
               stage_name);
      abort();
   }

   if (cached->has_coeff_program) {
      CHECK_FIELD("coeff.num_fpu_iterators",
                 cached->coeff_program.num_fpu_iterators,
                 fresh_coeff_program->num_fpu_iterators);
      CHECK_FIELD("coeff.FPU_iterators",
                 cached->coeff_program.FPU_iterators,
                 fresh_coeff_program->FPU_iterators);
      CHECK_FIELD("coeff.destination",
                 cached->coeff_program.destination,
                 fresh_coeff_program->destination);
      CHECK_FIELD("coeff.flat_iter_mask",
                 cached->coeff_program.flat_iter_mask,
                 fresh_coeff_program->flat_iter_mask);
      CHECK_FIELD("coeff.dout_src_offsets",
                 cached->coeff_program.dout_src_offsets,
                 fresh_coeff_program->dout_src_offsets);
      CHECK_FIELD("coeff.z_iterator",
                 cached->coeff_program.z_iterator,
                 fresh_coeff_program->z_iterator);
      CHECK_FIELD("coeff.dout_z_iterator_offset",
                 cached->coeff_program.dout_z_iterator_offset,
                 fresh_coeff_program->dout_z_iterator_offset);
   }

   if (cached->is_passthrough != fresh_is_passthrough) {
      mesa_loge("T220 CACHE CHECK: is_passthrough mismatch (stage %s)", stage_name);
      abort();
   }
}
