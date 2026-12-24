/*
 * Copyright © 2026 Imagination Technologies Ltd.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef PVR_PIPELINE_CACHE_H
#define PVR_PIPELINE_CACHE_H

/**
 * \file pvr_pipeline_cache.h
 *
 * \brief T220: real VkPipelineCache support (FASE13).
 *
 * Mesa's generic `vk_pipeline_cache` already exists in this tree but the
 * driver never looked anything up in it ("XCLIPSE: nothing is ever found in
 * a pipeline cache" in pvr_arch_pipeline.c). On this device the USC/PCO
 * compile (NIR -> pco_shader -> binary) is 60% of the time to draw the first
 * frame of a GTK4+Vulkan app and ~45% of the time spent per redraw while
 * scrolling, because every vkCreateGraphicsPipelines() recompiles from
 * scratch even though GTK passes the same 36-byte VkPipelineCache every
 * time.
 *
 * This file adds a real, in-memory, per-stage cache on top of
 * `vk_pipeline_cache`:
 *
 *  - The key is a 32-byte BLAKE3 hash of *every* input the compile reads:
 *    the SPIR-V/entry/specialization of *all* active stages (not just the
 *    one being cached) via the existing `vk_pipeline_hash_shader_stage()`,
 *    the four device features consulted in `pvr_early_init_shader_data()`,
 *    multiview, the vertex input state, the attachment formats and the
 *    render-target allocation (`usc_mrt_setup`, hashed field-by-field,
 *    never as a raw struct because it is heap-allocated and has no defined
 *    padding), the color-blend and multisample state, the full dynamic
 *    bitset, and a BLAKE3 hash per descriptor set layout
 *    (`vk_descriptor_set_layout::blake3`, populated in pvr_descriptor_set.c
 *    as part of this change) plus the push constant ranges.
 *
 *    Hashing *all* active stages into *every* stage's key (not just that
 *    stage's own SPIR-V) is deliberate: pco_link_nir()/pco_rev_link_nir()
 *    make each stage's compiled output depend on its neighbours (varying
 *    slot assignment, etc), so a per-stage key that only covered that one
 *    stage could reuse a vertex shader compiled against a different
 *    fragment shader and produce a wrong image. Keying the whole pipeline's
 *    signature and tagging each stored object with its stage index is the
 *    conservative, correct choice; it costs some reuse (changing the
 *    fragment shader invalidates the vertex shader's cache entry too) but
 *    never produces a mismatched pair.
 *
 *  - Pipelines that are hard to capture completely are *never* looked up or
 *    stored: VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR /
 *    _CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR (the cached path has no NIR
 *    and no grouped pco_shader, so nir_shader_as_str()/pco_get_pvr_stats()
 *    can't run), any descriptor set layout with an immutable sampler that
 *    has a VkSamplerYcbcrConversion attached (not modelled in the key), and
 *    any stage whose compiled pco_data has vs.xfb_info set (transform
 *    feedback): storing is simply skipped for those, so they always miss
 *    and always compile, which is always correct.
 *
 *  - The cached object is in-memory only for now (no serialize/deserialize,
 *    so it is never written to vk_pipeline_cache's disk cache and never
 *    exported by vkGetPipelineCacheData()). That is a deliberate scope cut:
 *    the measured problem (first-frame and per-redraw latency within one
 *    running process) only needs the in-memory cache to survive for the
 *    lifetime of the VkPipelineCache object GTK creates once at startup.
 *    Disk persistence across process restarts is future work, see
 *    FASE13-codigo-20261224.md.
 *
 *  - PVR_T220_CACHE_CHECK=1 makes every cache hit *also* recompile from
 *    scratch and compares the result byte-for-byte (binary) and
 *    field-by-field (pco_data, never a raw memcmp, since pco_data has
 *    padding and the desc_sets[].bindings/xfb_info pointers): any
 *    difference prints a diagnostic and aborts. This is meant to be run
 *    against glmark2 (full, --validate), gltest, vkcube,
 *    nautilus/gnome-control-center/Nautilus "Other locations" before
 *    trusting the cache at all; see the FASE13 report for the exact runs.
 */

#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#include "compiler/shader_enums.h"
#include "pco/pco.h"
#include "pco/pco_data.h"
#include "pvr_pds.h"
#include "util/mesa-blake3.h"

struct vk_pipeline_cache;
struct vk_pipeline_layout;
struct vk_graphics_pipeline_state;
struct usc_mrt_setup;
struct pvr_device;
struct pvr_graphics_pipeline;

#ifdef __cplusplus
extern "C" {
#endif

/* 32-byte BLAKE3 pipeline signature + 1 byte stage tag. `valid` is false
 * when this pipeline must bypass the cache entirely (see file comment);
 * every other field/function below is then a correctly-behaving no-op.
 */
struct pvr_pipeline_cache_key {
   bool valid;
   uint8_t bytes[32];
};

/* Hashes a usc_mrt_setup field-by-field (never as a raw struct: it is
 * heap-allocated via vk_alloc()/rzalloc() with no defined padding, and the
 * mrt_resources array is a separate allocation). Shared by both the
 * dynamic-rendering and the VkRenderPass path (pass->hw_setup->
 * renders[].subpasses[].setup uses the exact same type).
 */
void pvr_mrt_setup_hash_update(struct mesa_blake3 *ctx,
                               const struct usc_mrt_setup *setup);

/* True if the pipeline layout has an immutable sampler with a
 * VkSamplerYcbcrConversion anywhere: those pipelines always bypass the
 * cache (see file comment).
 */
bool pvr_pipeline_layout_has_ycbcr(struct vk_pipeline_layout *layout);

/* Builds the combined key for a graphics pipeline about to be compiled.
 * `mrt_setup` must be the already-resolved dynamic-rendering setup when
 * pCreateInfo->renderPass is VK_NULL_HANDLE, and is ignored otherwise (the
 * legacy-renderpass setup is read straight from pass/subpass/hw_subpass).
 * `fs_active` is whether this pipeline will have *any* fragment program --
 * true for a real fragment stage, but also true when
 * pvr_build_fs_passthrough() says the architecture needs the synthetic PFO
 * passthrough shader even though the app gave none (Rogue). Pass exactly
 * what pvr_graphics_pipeline_compile() is about to do, not just whether
 * stage_indices[MESA_SHADER_FRAGMENT] is set.
 * Sets key->valid = false (and leaves key->bytes untouched) for anything
 * that must bypass the cache.
 */
void pvr_graphics_pipeline_cache_key(
   struct pvr_device *device,
   const VkGraphicsPipelineCreateInfo *pCreateInfo,
   const struct pvr_graphics_pipeline *gfx_pipeline,
   const struct vk_graphics_pipeline_state *state,
   const struct usc_mrt_setup *mrt_setup,
   bool fs_active,
   struct pvr_pipeline_cache_key *key);

void pvr_compute_pipeline_cache_key(struct pvr_device *device,
                                    VkPipelineCreateFlags2KHR pipeline_flags,
                                    const VkComputePipelineCreateInfo *pCreateInfo,
                                    struct vk_pipeline_layout *layout,
                                    struct pvr_pipeline_cache_key *key);

/* One cached stage's compiler output, enough to upload it and generate the
 * PDS programs around it without ever touching NIR again. Owned by the
 * caller; free with pvr_cached_stage_finish().
 */
struct pvr_cached_stage {
   pco_data data;
   uint32_t binary_size;
   void *binary;

   /* Fragment stages only: the coefficient-loading program as computed by
    * pvr_graphics_pipeline_setup_fragment_coeff_program(), *before* it is
    * generated/uploaded (data_segment/data_size/code_size/temps_used are
    * zeroed here -- pvr_pds_coeff_program_create_and_upload() derives those
    * fresh from the rest of the fields regardless of whether they came from
    * a compile or the cache, so reusing the struct is safe).
    */
   bool has_coeff_program;
   struct pvr_pds_coeff_loading_program coeff_program;
   bool is_passthrough;
};

/* Looks up one stage of `key`'s pipeline. Returns true and fills *out (with
 * a private deep copy, see pvr_cached_stage_finish()) on a hit. `cache` may
 * be NULL (plain miss, e.g. the app passed VK_NULL_HANDLE). */
bool pvr_pipeline_cache_lookup_stage(struct pvr_device *device,
                                     struct vk_pipeline_cache *cache,
                                     const struct pvr_pipeline_cache_key *key,
                                     mesa_shader_stage stage,
                                     struct pvr_cached_stage *out);

/* Stores one stage's freshly compiled output. No-op if `cache` is NULL,
 * `key->valid` is false, or `data->vs.xfb_info`/`data->fs.xfb_info` (the
 * union only has vs/fs/cs, so this only actually applies to the vertex
 * stage) is non-NULL -- see file comment. */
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
   bool is_passthrough);

void pvr_cached_stage_finish(struct pvr_cached_stage *stage);

/* Wraps a cached stage's binary+data in a pco_shader good enough for the
 * handful of call sites that still need one (pvr_gpu_upload_usc() via
 * pco_shader_binary_data/size(), pvr_pds_fragment_program_create() via
 * pco_shader_data()): no NIR, no IR, nothing else is valid. Owned by
 * mem_ctx. */
pco_shader *pvr_cached_stage_to_pco_shader(pco_ctx *ctx,
                                           mesa_shader_stage stage,
                                           const struct pvr_cached_stage *cached,
                                           void *mem_ctx);

/* True once, cheaply (reads the env var once and caches the result). */
bool pvr_pipeline_cache_check_enabled(void);

/* PVR_T220_CACHE_CHECK=1 only: compares a stage that was just recompiled
 * (even though the cache already had a hit for it) against the cached
 * version field-by-field; aborts with a diagnostic on any mismatch. No-op
 * if the env var isn't set. `stage_name` is used only in the diagnostic. */
void pvr_pipeline_cache_check(const char *stage_name,
                              mesa_shader_stage stage,
                              const struct pvr_cached_stage *cached,
                              const pco_data *fresh_data,
                              const void *fresh_binary,
                              uint32_t fresh_binary_size,
                              bool fresh_has_coeff_program,
                              const struct pvr_pds_coeff_loading_program *fresh_coeff_program,
                              bool fresh_is_passthrough);

#ifdef __cplusplus
}
#endif

#endif /* PVR_PIPELINE_CACHE_H */
