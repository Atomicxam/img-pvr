# H0 — ABI de papel para `img-pvr` y Services DDK 1.13.5776728

Fecha: 2026-12-20. Rama local `ddk113` en `~/t220_gpu_c/img-pvr`. Sin acceso a la tablet, sin `pmbootstrap`, sin submits ni push.

## Resultado

**H0 no queda cerrado y H2 todavía no es seguro.** El cambio de conexión identifica una incompatibilidad confirmada y deja el árbol preparado para continuar; la capa de puentes de MM/sync sigue usando IDs y structs 1.11. No se debe instalar ni ejecutar este ICD aún. La comparación completa campo/offset por todas las operaciones está pendiente: no presento los structs homónimos como ABI compatible sin verificarlo.

## Matriz de recorrido y puentes

Los IDs de grupo PVR se toman de `pvr_srv_bridge.h` (1.11) y del `PVRSRV_BRIDGE_*` del header `generated/rogue/<grupo>_bridge/common_<grupo>_bridge.h` (1.13). La columna “campos” identifica los structs de entrada y salida ddk111; los nombres de campos están en `pvr_srv_bridge_ddk111.h`. Los headers 1.13 correspondientes son fuente autoritativa para concluir offsets.

| Etapa | Grupo/función 1.11 → 1.13 | IN/OUT en el cliente 1.11 | Uso y estado |
|---|---|---|---|
| DRM init | ioctl DRM_SRVKM_INIT (cmd 5) | `drm_srvkm_init_data` | Antes de Services connect; aún no adaptado contra init 1.13. |
| Connect | SRVCORE 1 / CONNECT 0 → SRVCORE 1 / CONNECT 0 | IN (16 packed): flags u32@0, build options u32@4, DDK version u32@8, build u32@12. OUT 1.11 (17 packed): arch u8@0, capability u32@1, PVR bridges u32@5, RGX bridges u32@9, error u32@13. OUT 1.13: arch u8@0, capability u32@1, packed BVNC u64@5, error u32@13 (total 17). | IDs iguales. IN igual. El cambio aplicado usa `ui64PackedBvnc` y elimina HWPerf query. |
| Device/BVNC | 1.11 RGXHWPERF 134 / GETHWPERFBVNCFEATUREFLAGS 4 → 1.13 no requerido | 1.11 IN placeholder u32; OUT string[24], feature flags u32, units[4], error u32, todo packed | Se elimina del flujo. 1.13 entrega BVNC empaquetado en CONNECT; las feature flags runtime no se piden en el camino actual. |
| Sync primitive block | SYNC 2 / ALLOCSYNCPRIMITIVEBLOCK 0; FREE 1 | OUT alloc: handle u64, VA u32, block size u32, PMR handle u64, error u32 (24 bytes packed). FREE IN handle u64; OUT error u32. | Se usa al crear winsys/sync. Mantiene IDs ddk111; ABI 1.13 no certificada. |
| Heap count/details | MM 6 / HEAPCFGHEAPCOUNT 30, HEAPCFGHEAPDETAILS 32 | Consultar structs `ddk111_in/out_heapcfgheapcount` y `...heapdetails` en header de bridge | Cuenta y propiedades de heaps al inicializar el winsys; ABI 1.13 pendiente. |
| Devmem context/heap | MM 6 / DEVMEMINTCTXCREATE 15, CTXDESTROY 16, HEAPCREATE 17, HEAPDESTROY 18 | IN/OUT correspondientes en `pvr_srv_bridge_ddk111.h` | Init crea el contexto y heaps internos; ABI pendiente. |
| Reserva y mapeo de rango | MM 6 / RESERVERANGE 21, UNRESERVERANGE 22, MAPPAGES 24, UNMAPPAGES 25 | Structs ddk111 de mismo nombre | Usados en asignación/mapeo de BO y PMR. La enumeración Vulkan puede activar asignaciones internas; validar layouts 1.13 antes de H2. |
| PMR | MM 6 / PHYSMEMNEWRAMBACKEDLOCKEDPMR 10, DEVMEMINTMAPPMR 19, UNMAPPMR 20, PMRUNREFUNLOCKPMR 8 | Structs ddk111 de PMR/map | Necesarios para memoria de dispositivo; no quedan adaptados. |
| DMA-BUF | DMABUF 11 / IMPORT 0, EXPORT 2 | Structs ddk111 de import/export | Fuera del camino mínimo headless; no se debe invocar en prueba inicial. |
| Timelines/jobs | RGXTQ 128, RGXCMP 129, RGXTA3D 130 | Create/destroy context y kick 1.11 | No usar en H2. **No adaptados**, no llamar submit/kick. |

> Nota de corrección: `OUT_CONNECT` 1.13 ocupa 17 bytes packed (1+4+8+4), con offsets 0,1,5,13. El struct 1.11 del header fuente ocupa también 17 bytes, pero los campos 5..12 tienen semántica distinta. `CONNECT` no valida solo el tamaño: compara versión/build/options en `PVRSRVConnectKM` y devuelve error si no concuerdan.

## Validación KM / opciones

`generated/rogue/srvcore_bridge/server_srvcore_bridge.c` pasa `ui32Flags`, `ui32ClientBuildOptions`, `ui32ClientDDKVersion` y `ui32ClientDDKBuild` a `PVRSRVConnectKM`; ese KM rellena arch, capability flags y packed BVNC. `include/volcanic/rgx_options.h` define KM bits 0–4 y 6–11 y bit UM 31. El valor cliente configurado es `0x80000fdf`; no hay base para conservar el valor 1.11 `0x80002810`.

La validación DRM previa de Mesa ahora espera 1.13. El build number y versión de Services enviados por CONNECT ahora son 5776728 y 1.13. La tabla de operación no cambia por subir el número: los bridges MM y sync requieren revisión individual de IDs, miembros/offsets y semántica KM.

## Qué revisará `vulkaninfo`

Para enumeración básica el loader abre `/dev/dri/renderD128`; `pvr_srv_winsys_create` comprueba nombre/versión DRM, ejecuta DRM_SRVKM_INIT y Services CONNECT. El código luego pide propiedades Vulkan a nivel userspace y puede crear heaps/contextos y sync primitives durante el winsys/device init. No se ha demostrado que todas esas creaciones queden fuera de `vkEnumeratePhysicalDevices`; por tanto, antes de ejecutar hay que auditar `pvr_srv_winsys_create` completo y actualizar MM/sync. No habilitar `VK_TRACE`, demos ni creación de device si no se quiere más actividad. Este branch no autoriza ningún ioctl de submit; las funciones RGXTQ/RGXCMP/RGXTA3D quedan prohibidas.

## Build

Intenté Meson nativo con `-Dvulkan-drivers=imagination -Dplatforms= -Dgallium-drivers=`. Sin `-Dllvm=disabled`, configuración falla porque no está `LLVMSPIRVLib`; al desactivar LLVM, Meson rechaza la configuración porque este checkout exige LLVM para CLC. No hay `aarch64-linux-gnu-gcc`, toolchain musl, qemu-aarch64, debootstrap ni apk en PATH. No se produjo `libvulkan_powervr_mesa.so` ni ICD JSON. Hace falta instalar/proveer LLVM SPIR-V dev, compiler/linker AArch64 y sysroot Debian arm64 o Alpine musl, y reconfigurar con cross file. No se crearon chroot/sysroot.

## Archivos tocados

- `pvr_srv_bridge_ddk111.h`: OUT_CONNECT retorna packed BVNC u64 en el offset 5 de la respuesta de 1.13.
- `pvr_srv_bridge.c`: usa directamente el BVNC de CONNECT en vez del HWPerf GETHWPERFBVNC.
- `pvr_srv_bridge.h`: versión/build 1.13.5776728 y build options KM/UM derivadas de `rgx_options.h`.
- `pvr_srv.c`: comentario de la comprobación DRM actualizado.

El header todavía se llama `ddk111` y el resto de sus structs continúan 1.11: esta es una transición incompleta, deliberadamente no una afirmación de compatibilidad.

## Recorrido ioctl previo a la primera prueba (revisión H2)

Orden del código actual, antes de cualquier envío de trabajo. Los nombres son el grupo/función Services de 1.13; el ioctl Linux que los transporta es `DRM_IOCTL_PVR_SRVKM` (cmd DRM 6; los subcomandos van en el payload), precedido por `DRM_IOCTL_PVR_SRVKM_INIT` (cmd DRM 5).

| Orden | Bridge / función | Motivo |
|---:|---|---|
| 1 | DRM cmd 5 `SRVKM_INIT` | Inicializa módulo Services en el fd DRM. |
| 2 | SRVCORE 1 `CONNECT` | Negocia versión/build y devuelve BVNC. |
| 3 | MM 6 `HEAPCFGHEAPCOUNT` (30) | Cuenta heaps para crear el contexto. |
| 4 | MM 6 `DEVMEMINTCTXCREATE` (15) | Crea contexto de memoria cliente. |
| 5… | MM 6 `HEAPCFGHEAPDETAILS` (32), una por heap | Enumera nombres, base, tamaño y página; el código puede consultar una vez para contar/clasificar y otra al inicializar heaps. |
| siguientes | MM 6 `DEVMEMINTHEAPCREATE` (17), por cada heap seleccionado | Crea heaps privados de cliente. |
| último | SYNC 2 `ALLOCSYNCPRIMITIVEBLOCK` (0) | Reserva el bloque de sync primitives al terminar `pvr_srv_winsys_create`. |

No se llama `GETMULTICOREINFO` (1.11 se sustituyó por el supuesto GE8320 de un core), ni `SYNCPRIMSET` durante enumerate/create normal. En `vkAllocateMemory` se agregan, por asignación, MM 6 `PHYSMEMNEWRAMBACKEDLOCKEDPMR` (10), `DEVMEMINTRESERVERANGE` (21), `DEVMEMINTMAPPMR` (19) o `DEVMEMINTMAPPAGES` (24); al liberar: `DEVMEMINTUNMAPPMR` (20) o `DEVMEMINTUNMAPPAGES` (25), `DEVMEMINTUNRESERVERANGE` (22), y `PMRUNREFUNLOCKPMR` (8). El camino normal no usa DMABUF.

**Estado ABI:** la secuencia anterior ya está identificada, pero no se certifican aún layouts/semántica de los wrappers ddk111 contra todos los structs 1.13. Por eso no debe ejecutarse H2 ni `vkAllocateMemory`. Quedan para comparación campo/offset, en particular `HEAPCFGHEAPDETAILS`, `DEVMEMINTCTXCREATE`, `DEVMEMINTHEAPCREATE`, alloc/free sync, PMR, reserve/map/unmap y error/handle widths. Connect no valida los demás payloads.

## Sonda autónoma `probe/pvrprobe.c`

La sonda abre `/dev/dri/renderD128` con `O_RDWR|O_CLOEXEC` y ejecuta una sola llamada: `ioctl(fd, _IOWR('d', 0x40, struct srvkm_cmd), &cmd)`, equivalente a `DRM_IOCTL_SRVKM_CMD` (`DRM_COMMAND_BASE + DRM_SRVKM_CMD`, cmd DRM 0; número ioctl x86_64 `0xc0206440`). El payload lleva `bridge_id=1` (SRVCORE), `bridge_func_id=0` (CONNECT), IN de 16 bytes y OUT packed de 17 bytes. No hace `DRM_IOCTL_SRVKM_INIT`, no consulta HWPerf ni emite ningún otro ioctl. `--dry` no abre el render node y solo imprime el payload. CONNECT realiza negociación/creación de conexión en Services; por tanto solo se considera aceptable como prueba inicial controlada y no como consulta de solo lectura.

Compilación nativa x86_64 verificada: `cc -std=c11 -Wall -Wextra -Werror`. La compilación estática cruzada con `clang --target=aarch64-linux-musl` no está disponible con los headers/sysroot instalados (fallan headers glibc host, `__float128` y el tamaño de puntero); queda `probe/Makefile` para un toolchain con sysroot musl.

## Verificación completa de payloads MM/SYNC — pendiente

Se verificó en los headers generados 1.13 que SYNC alloc/free conservan IDs 0/1, y MM conserva los IDs 8, 10, 15–22, 24–25 y 30/32 para las operaciones indicadas. Los tamaños de structs ddk111 no certifican que los payloads homónimos 1.13 coincidan. Esta tabla deja explícito lo que falta: leer ambos lados, comparar campos/offsets y compilar asserts x86_64 contra las definiciones reales/stubs fieles antes de marcar OK.

| Bridge | ID 1.11 | ID 1.13 | IN/OUT 1.11 | IN/OUT 1.13 | Estado |
|---|---:|---:|---:|---:|---|
| MM.HEAPCFGHEAPCOUNT | 29 | 30 | 4/8 | — | pendiente |
| MM.HEAPCFGHEAPDETAILS | 31 | 32 | 20/40 | — | pendiente |
| MM.DEVMEMINTCTXCREATE/DESTROY | 16/17 | 15/16 | 4/24; 8/4 | — | pendiente |
| MM.DEVMEMINTHEAPCREATE/DESTROY | 18/19 | 17/18 | 28/12; 8/4 | — | pendiente |
| MM.PHYSMEMNEWRAMBACKEDLOCKEDPMR | 10 | 10 | 52/12 | — | pendiente |
| MM.PMRUNREFUNLOCKPMR | 8 | 8 | 8/4 | — | pendiente |
| MM.DEVMEMINTMAPPMR/UNMAPPMR | 20/21 | 19/20 | 28/12; 8/4 | — | pendiente |
| MM.DEVMEMINTRESERVERANGE/UNRESERVERANGE | 22/23 | 21/22 | 24/12; 8/4 | — | pendiente |
| MM.DEVMEMINTMAPPAGES/UNMAPPAGES | 25/26 | 24/25 | 36/4; 20/4 | — | pendiente |
| SYNC.ALLOCSYNCPRIMITIVEBLOCK/FREE | 0/1 | 0/1 | 4/24; 8/4 | — | pendiente |

Los tamaños 1.11 son `sizeof` de structs packed locales; los tamaños 1.13 quedan deliberadamente sin estimar hasta compilar comprobaciones `_Static_assert` contra los headers 1.13 (incluyendo sus tipos dependientes). No se realizaron cambios a bridges del driver.
