# Copyright © 2017 Intel Corporation
# SPDX-License-Identifier: MIT
#
# t220: minimal port. Upstream src/loader/meson.build also builds libloader/libloader_x11 (DRI,
# X11 paths) which this fork never ported (no src/loader/loader.c, loader_dri_helper.c, no x11
# platform). We only need libloader_wayland_helper for the Vulkan WSI Wayland platform, used by
# src/vulkan/wsi/wsi_common_wayland.c's explicit-sync/presentation-feedback paths. Protocol XML
# paths are resolved directly from wayland-protocols' pkgdatadir instead of mod_wl.find_protocol
# (version-dependent helper in the unstable-wayland Meson module) to avoid depending on its exact
# signature; the keys match what src/vulkan/wsi/meson.build already expects in this tree.

inc_loader = include_directories('.')

if with_platform_wayland
  dep_wl_protocols = dependency('wayland-protocols', version : '>= 1.50')
  wl_protocols_dir = dep_wl_protocols.get_variable(pkgconfig : 'pkgdatadir')

  wp_xml = {
    'fifo-v1': join_paths(wl_protocols_dir, 'staging/fifo/fifo-v1.xml'),
    'commit-timing-v1': join_paths(wl_protocols_dir, 'staging/commit-timing/commit-timing-v1.xml'),
    'linux-dmabuf-unstable-v1': join_paths(wl_protocols_dir, 'unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml'),
    'presentation-time': join_paths(wl_protocols_dir, 'stable/presentation-time/presentation-time.xml'),
    'tearing-control-v1': join_paths(wl_protocols_dir, 'staging/tearing-control/tearing-control-v1.xml'),
    'linux-drm-syncobj-v1': join_paths(wl_protocols_dir, 'staging/linux-drm-syncobj/linux-drm-syncobj-v1.xml'),
    'color-management-v1': join_paths(wl_protocols_dir, 'staging/color-management/color-management-v1.xml'),
  }
  wp_files = {}
  foreach name, xml : wp_xml
    wp_files += {name : mod_wl.scan_xml(xml)}
  endforeach

  libloader_wayland_helper = static_library(
    'loader_wayland_helper',
    'loader_wayland_helper.c',
    wp_files['presentation-time'],
    gnu_symbol_visibility : 'hidden',
    include_directories : [inc_include, inc_src],
    dependencies : [
      idep_mesautil,
      dep_wayland_client,
    ],
    build_by_default : false,
  )
else
  libloader_wayland_helper = []
endif
