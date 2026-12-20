# img-pvr — DDK 1.13 port for the Samsung Galaxy Tab A7 Lite (SM-T220)

Work-in-progress fork of [JimVulkan/img-pvr](https://github.com/JimVulkan/img-pvr) (Mesa's PowerVR Vulkan driver adapted to Imagination's proprietary DDK 1.11 kernel interface).

**Goal:** run the open Mesa PowerVR Vulkan driver (later Zink for GL/GLES) on the PowerVR **GE8320** of the MediaTek MT6765 in the SM-T220, under **postmarketOS** (musl, Linux, not Android), on the stock Samsung 4.19.191 kernel whose GPU driver is **DDK 1.13.5776728**. BVNC reported by the kernel: `22.87.104.18` (same as upstream img-pvr's test device).

## Status — NOT SAFE TO RUN YET

- [x] CONNECT: version/BVNC unpacking for DDK 1.13 (`t220-ddk113` branch)
- [x] Opt-in bridge tracing: `PVR_SRV_TRACE_BRIDGES=1`
- [x] `probe/pvrprobe.c`: standalone CONNECT-only probe (no Mesa)
- [ ] `DRM_SRVKM_INIT`, MM (heaps/PMR/map) and SYNC bridges still use **1.11** IDs/structs → may oops the kernel. **Do not run `vulkaninfo`.**
- [ ] Linux WSI without gralloc (CPU copy to X11/Wayland), Zink

Notes: `docs/t220/INFORME-factibilidad.md` (feasibility, in Spanish) and `docs/t220/H0-ABI.md` (bridge/ABI map 1.11 → 1.13).

## Reviews welcome

Bridge-by-bridge review against DDK 1.13 sources (`generated/rogue/common_*_bridge.h`, `server_*_bridge.c`) is the main open task. Issues/PRs from humans or AI-assisted reviewers are welcome **in this fork**.

## Notes on provenance and upstream

This work is AI-assisted (OpenAI Codex, Anthropic Claude, xAI Grok), reviewed by the repository owner. Mesa's Imagination maintainers [politely decline LLM-generated contributions](src/imagination/README.md); **nothing from this fork will be submitted upstream** to Mesa or Imagination. Not affiliated with or endorsed by Imagination Technologies, MediaTek, Samsung, Xiaomi or the Mesa project. Licensing follows the upstream files (mostly MIT).
