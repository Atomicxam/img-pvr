# img-pvr — DDK 1.13 port for the Samsung Galaxy Tab A7 Lite (SM-T220)

Work-in-progress fork of [JimVulkan/img-pvr](https://github.com/JimVulkan/img-pvr) (Mesa's PowerVR Vulkan driver adapted to Imagination's DDK 1.11 kernel interface).

**Goal:** run the open Mesa PowerVR Vulkan driver (with Zink for GL/GLES) on the PowerVR **GE8320** of the MediaTek MT6765 in the SM-T220, under **postmarketOS** (musl, Linux, not Android), on the stock Samsung 4.19.191 kernel whose GPU driver is **DDK 1.13.5776728**. BVNC reported by the kernel: `22.87.104.18` (same silicon as upstream img-pvr's test device, which runs DDK 1.11.5425693).

## Status: it draws a real desktop, still experimental

Running on one SM-T220 (postmarketOS, 4.19.191) as the daily desktop driver: GNOME Mobile, Phosh and GTK 4 apps.

- [x] Vulkan 1.3: compute, transfers, draws, dynamic rendering, persistent pipeline cache.
- [x] Wayland presentation, dma-buf import.
- [x] OpenGL 3.2 / GLES 3.1 through Zink. On the same scene Zink costs about 4-8 % over native Vulkan (800x600 window).
- [x] DDK 1.13 bridge proved against the kernel sources: `tools/gen_bridge113.py` writes `pvr_srv_bridge_ddk113.h`, checked by `probe/abi_check_ddk113.c`.
- [ ] Geometry and tessellation shaders.

Measured on the tablet, glmark2-es2 in an 800x600 window: score 206-207 before the last two changes, 243 after them.
The benchmark scenes and 400 random partial redraws gave the same image as the previous build.

### Known problems

- **GPU lockups.** In one evening of normal GNOME use with the current head, the kernel's hardware recovery counter went up by 29. The desktop survived. The cause is not known. `7f520dd` (skip tiles nothing is drawn to) is a suspect, not a confirmed culprit; `24531e9` is the last commit before it.
- **Set `PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1` and `PVR_T220_ENABLE_RENDER=1`**, otherwise the driver does not submit work.
- glibc programs (Flatpak) cannot load a musl build of this driver.

### Bugs found on the way that may matter elsewhere

- `textureSize()` on strided images read the wrong `baselevel` (`cab043b`).
- Two threads waiting on one fence: the first closed the descriptor, and the second reported `VK_ERROR_DEVICE_LOST` (`fff460b`).
- Depth load/store went past the end of attachments up to 16 pixels wide or high, which locked up the GPU (`8340c9d`).
- The full-screen invisible object that keeps the firmware alive also kept every tile busy, so partial redraws cost a full screen (`7f520dd`).

## Why the 1.13 jobs needed their own port

The RGX groups are not a renumbering, they are a different table, and the
functions the 1.11 code calls land on *other* functions:

| call the 1.11 code makes | id | what that id is in 1.13 |
| --- | --- | --- |
| `RGXTQ SubmitTransfer` | 2 | `RGXTQ SetTransferContextPriority` |
| `RGXCMP KickCDM` | 2 | `RGXCMP FlushComputeData` |
| `RGXTA3D CreateRenderTarget` | 2 | `RGXTA3D CreateZSBuffer` |
| `RGXTA3D CreateFreeList` | 8 | `RGXTA3D CreateRenderContext` |
| `RGXTA3D DestroyFreeList` | 9 | `RGXTA3D DestroyRenderContext` |
| `RGXTA3D CreateRenderContext` | 10 | `RGXTA3D SetRenderContextPriority` |
| `RGXTA3D KickTA3D` | 12 | `RGXTA3D RenderContextStalled` |

`SubmitTransfer`, `KickCDM`, `CreateRenderTarget`/`DestroyRenderTarget`,
`CreateHWRTData`/`DestroyHWRTData` and `GetPartialRenderCount` do not exist in
1.13 at all (HWRTData became HWRTDataSet). And every surviving job payload
changed size: CreateTransferContext 28→32, SubmitTransfer2 148→116,
CreateComputeContext 48→56, KickCDM2 104→92, CreateRenderContext 60→68,
KickTA3D2 312→272, CreateFreeList 52→60. The firmware
structs for 1.13 are in `pvr_rogue_fwif_ddk113.h`.

## Building and checking

```sh
# prove the generated bridge description against the kernel sources (read-only)
make -C probe DDK=/path/to/m1.13ED5776728 abi-check

# probes, host build (warnings only; the ioctls have no device to go to)
make -C probe

# probes, static aarch64/musl for postmarketOS
make -C probe SYSROOT=/path/to/alpine-aarch64-sysroot aarch64

# syntax-check the winsys for both DDK targets without configuring Mesa
tools/syntax_check_winsys.sh
```

Notes: `docs/t220/INFORME-factibilidad.md` (feasibility, Spanish) and
`docs/t220/H0-ABI.md` (first bridge/ABI map, superseded in places by the
generated header — trust the asserts, not the table).

## Reviews welcome

The open question is the GPU lockups described above. Issues and PRs from humans or AI-assisted reviewers are welcome
**in this fork**.

## Notes on provenance and upstream

This work is AI-assisted (OpenAI Codex, Anthropic Claude, xAI Grok), reviewed by the repository owner. Mesa's Imagination maintainers [politely decline LLM-generated contributions](src/imagination/README.md); **nothing from this fork will be submitted upstream** to Mesa or Imagination. Not affiliated with or endorsed by Imagination Technologies, MediaTek, Samsung, Xiaomi or the Mesa project. Licensing follows the upstream files (mostly MIT); the DDK headers the generator reads are Dual MIT/GPLv2 and are not redistributed here.
