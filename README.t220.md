# img-pvr — DDK 1.13 port for the Samsung Galaxy Tab A7 Lite (SM-T220)

Work-in-progress fork of [JimVulkan/img-pvr](https://github.com/JimVulkan/img-pvr) (Mesa's PowerVR Vulkan driver adapted to Imagination's DDK 1.11 kernel interface).

**Goal:** run the open Mesa PowerVR Vulkan driver (later Zink for GL/GLES) on the PowerVR **GE8320** of the MediaTek MT6765 in the SM-T220, under **postmarketOS** (musl, Linux, not Android), on the stock Samsung 4.19.191 kernel whose GPU driver is **DDK 1.13.5776728**. BVNC reported by the kernel: `22.87.104.18` (same silicon as upstream img-pvr's test device, which runs DDK 1.11.5425693).

## Status — connection and memory work on the tablet; jobs do not run yet

- [x] DDK 1.13 bridge described as the wire sees it and **proved** against the kernel sources: `tools/gen_bridge113.py` → `pvr_srv_bridge_ddk113.h` (121 command ids, 222 payloads), checked field by field by `probe/abi_check_ddk113.c` (1925 `_Static_assert`s). `make DDK=<tree> abi-check`.
- [x] `PVRSRV_MEMALLOCFLAGS_T` for 1.13 (`pvr_srv_memflags_ddk113.h`), likewise asserted.
- [x] `probe/pvrprobe`: enumerate render nodes, check the DRM driver name, one SRVCORE/CONNECT. Built static for aarch64/musl. **Run on the tablet (2026-12-23, postmarketOS, 4.19.191): `PVRSRV_OK`, BVNC `22.87.104.18`.**
- [x] `probe/pvrmem`: thirteen-step MM walk (heaps → context → heap → PMR → reserve → GPU map → CPU mmap → teardown), `--step`/`--stop-after`. **Run on the tablet: 10 heaps enumerated, all 13 steps pass on General, PDS, USC and General NON-4K, 40 repetitions, clean dmesg.** This proves mapping and CPU read-back only; the GPU has not touched that memory yet.
- [x] winsys: connection, memory and sync selected between DDK 1.11 and 1.13 (`-DPVR_SRV_DDK_VERSION=`, default 113).
- [ ] jobs (RGXTQ/RGXCMP/RGXTA3D). **Deliberately fail closed under 1.13** — see below. Nothing that submits work will run.
- [ ] Linux WSI without gralloc (CPU copy to X11/Wayland), Zink.

## Why the job bridges refuse to run under 1.13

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
KickTA3D2 312→272, CreateFreeList 52→60. The firmware-interface structs those
payloads carry (`pvr_rogue_fwif_ddk111.h`) have not been compared yet.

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

The open question is the job path: the RGX payloads and the firmware interface
they carry, against `generated/rogue/rgx*_bridge/` and `include/rogue/rgx_fwif*`
of DDK 1.13. Issues and PRs from humans or AI-assisted reviewers are welcome
**in this fork**.

## Notes on provenance and upstream

This work is AI-assisted (OpenAI Codex, Anthropic Claude, xAI Grok), reviewed by the repository owner. Mesa's Imagination maintainers [politely decline LLM-generated contributions](src/imagination/README.md); **nothing from this fork will be submitted upstream** to Mesa or Imagination. Not affiliated with or endorsed by Imagination Technologies, MediaTek, Samsung, Xiaomi or the Mesa project. Licensing follows the upstream files (mostly MIT); the DDK headers the generator reads are Dual MIT/GPLv2 and are not redistributed here.
