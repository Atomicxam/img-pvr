# Estudio de factibilidad: carril C' (PowerVR libre) para SM-T220

Fecha: 2026-12-20. Evaluación estática de árboles locales. No se ejecutó código GPU, no se usó pmbootstrap y no se accedió a la tablet.

## Dictamen

**GO condicionado para un prototipo de enumeración Vulkan; NO-GO todavía para aceleración gráfica de escritorio/presentación directa.** La coincidencia del BVNC es excelente: el kernel de la T220 contiene expresamente GE8320 `22.87.104.18`, que `img-pvr` ya habilita. Sin embargo, el port está fijado explícitamente a ABI de Services DDK 1.11.5425693 y el kernel de la T220 expone DDK 1.13.5776728. La coincidencia del BVNC no elimina el trabajo de adaptar protocolo userspace/kernel y órdenes firmware.

Primer objetivo: compilar el ICD para Alpine/musl y conseguir que `vulkaninfo` enumere la GPU desde `/dev/dri/renderD128` en pmOS. No requiere compositor ni gralloc. Después validar conexión, memoria y una sumisión mínima antes de abordar la presentación.

## Material inspeccionado

- Clon `~/t220_gpu_c/img-pvr`, HEAD `9e1c027` (`PowerVR Vulkan for Rogue GPUs on DDK 1.11 ...`).
- Kernel `~/t220_postmarketos/kernel_samsung_gta7litewifi`, driver en `drivers/gpu/mediatek/gpu_rgx/m1.15ED6070602/` (el nombre del directorio no es la versión Services; el árbol corresponde al DDK reportado 1.13.5776728).
- Firmware `~/.local/var/pmbootstrap/cache_git/pmaports/temp/t220-firmware/t220-vendor-firmware.tar`, contiene `firmware/rgx.fw`.
- No compilé ni probé el ICD: falta verificar ABI 1.13 y build Linux sin gralloc. Las conclusiones de compilación son evaluación de fuente/configuración, no resultado de build.

## 1. Dependencias del DDK y comparación 1.11 → 1.13

`img-pvr` incluye un winsys Services específico de DDK en `src/imagination/vulkan/winsys/pvrsrvkm/`:

1. **Bridge/UAPI Services.** `pvr_srv_bridge.h`, `pvr_srv_bridge_ddk111.h`, `pvr_srv_bridge.c` definen IDs, números de operación, ioctl DRM, versiones, flags de conexión, layouts y offsets de requests/replies. Operaciones usadas incluyen `SRVCORE` (connect/disconnect/multicore), `MM` (PMR, heaps/map/unmap), `DMABUF`, `RGXTQ` (transfer submit), `RGXCMP` (compute kick), `RGXTA3D` (render context/kick) y `RGXHWPERF` (BVNC/features). El código dice expresamente que CONNECT de 1.11 no devuelve BVNC y lo obtiene por HWPerf; hay que comprobar firma y respuesta en 1.13.
2. **Paquetes de firmware y job setup.** `fw-api/pvr_rogue_fwif_ddk111.h` define paquetes TA/3D/transfer/CDM con asserts: TA 128 bytes, 3D 328, transfer 208 y compute 64; fija offsets de registros y campos HWRT. `pvr_arch_srv_job_{render,compute,transfer}.c` y `pvr_srv_job_{render,compute,transfer}.c` rellenan esos paquetes y serializan kicks. Deben coincidir byte por byte con kernel y firmware T220.
3. **Protocolo UM/KM/FW común.** `fw-api/pvr_rogue_fwif{,_shared,_rf}.h`, bridges MM/sync y estructuras CCB, sync, memoria/importación fijan objetos y sincronización compartidos.
4. **Features por BVNC.** El port traduce BVNC a `pvr_device_info` y usa `src/imagination/common/device_info/ge8320.h`; kernel usa `hwdefs/rogue/km/rgx_bvnc_table_km.h`, `cores/rgxcore_km_*.h` y `configs/rgxconfig_km_*.h`. Aunque coincide el BVNC, verificar overrides y bits de features de esa configuración.

### Diferencias comprobadas

- En `pvr_srv_bridge.h`, el port fija `PVR_SRV_VERSION_MAJ=1`, `MIN=11`, `BUILD=5425693`; el kernel es `1.13.5776728`. El handshake de versión ya es incompatible potencial; cambiar los tres números no demuestra compatibilidad.
- Kernel tiene bridges generados bajo `generated/rogue/` (`common_*_bridge.h`, `server_*_bridge.c`) para `mm`, `dmabuf`, `rgxta3d`, `rgxtq`, `rgxcmp`, `sync`, `srvcore` y otros (`cache`, `cmm`, `htbuffer`, `pvrtl`, `rgxkicksync`, `rgxsignals`, etc.). El port lleva su descripción 1.11 propia, no incluye esos headers. Hay que comparar cada operación y layout realmente usado.
- Kernel expone `include/rogue/rgx_fwif_km.h` y headers shared. El port incluye `pvr_rogue_fwif_ddk111.h`, que documenta que 1.11 no lleva el prefijo `cmd_common/cmd_ta_3d_shared` presente en interfaces posteriores, además de supuestos de registros/heaps. Adaptar job setup implica revisar empaquetado, no solo nombres de headers.
- Las fuentes KM de `generated/rogue/*_bridge` y `services/server/devices/rogue/` permiten extraer firmas/campos. No generé un diff automático exhaustivo campo-a-campo; H0 debe producirlo para operaciones alcanzadas desde init, PMR, sync y submit.
- Un bridge mal formado puede ser rechazado, corromper estado u oops-ear el kernel. Un FWIF/kick incorrecto puede colgar RGX o activar watchdog. Riesgo mayor al enviar trabajos que al consultar capacidades.

Estimación para un port a 1.13 por una persona con experiencia en Mesa/Services: **4–8 semanas hasta render offscreen básico**, alta incertidumbre. Solo enumeración: días a 2 semanas si el delta inicial es acotado. Orientativo: mapa de bridges 3–6 días; handshake, requests/replies, sync/PMR 1–2 semanas; FWIF/job setup 1–3 semanas; pruebas y endurecimiento 1–2 semanas. No incluye PRIME/display.

## 2. BVNC

**El kernel contiene el BVNC exacto.** `hwdefs/rogue/km/rgx_bvnc_table_km.h` tiene la entrada `22.87.104.18` (línea 358); `hwdefs/rogue/km/cores/rgxcore_km_22.87.104.18.h` define B=22, V=87, N=104, C=18. Coincide exactamente —no solo es cercano— con el BVNC GE8320/Redmi 9C que `img-pvr` habilita en `pvr_physical_device.c`.

Esto prueba que el driver construido tiene esa configuración en su tabla; el registro runtime aportado confirma inicialización RGX. Para conocer el BVNC runtime inequívoco se puede consultar HWPerf/driver cuando conecte el ICD. El tar tiene `firmware/rgx.fw`, pero `strings` no mostró BVNC legible; eso no descarta metadata binaria. La comprobación firmware-vs-driver que hace `services/server/devices/rogue/rgxinit.c` es la fuente fiable. No modificar ni reinstalar firmware.

## 3. Linux, WSI, Zink y musl

### Presentación

- `VK_KHR_display`/DRM display requiere ruta KMS y buffer presentable/importable. El DRM de pantalla (`card0`) es otro driver, ofrece dumb buffers vmalloc y no PRIME/dma-buf; RGX está en `card1`/`renderD128`. Sin importación/copia no se unen. Direct-to-display no es el primer objetivo.
- Para empezar: Vulkan offscreen; opcionalmente `VK_EXT_headless_surface` para probar swapchain sin pantalla. Headless no presenta píxeles.
- Mesa WSI X11/Wayland tiene rutas software. En este árbol `wsi_common_x11.c` soporta SHM/XPutImage con `wsi_dev->sw`; Wayland tiene ruta shm/copy. Puede copiar al buffer del compositor, a costo de CPU. No está probado que el ICD PVR active automáticamente ese modo; habrá que revisar la inicialización de `wsi_device` o añadir selección explícita y probar sincronización.
- Este checkout no trae `src/gallium/drivers/zink`, así que no se pueden verificar desde aquí las capacidades Vulkan requeridas por Zink frente a `pvr_physical_device.c`. Auditar Zink de la misma versión Mesa y sus requisitos de Vulkan/extensiones después del ICD básico. Zink es hito posterior, no criterio de enumeración.

### Alpine/musl aarch64

La configuración Linux de Mesa no está intrínsecamente condicionada a glibc; Android/bionic y gralloc están en paths separados. El winsys `pvrsrvkm` no parece requerir gralloc en Linux. **Es probable que compile en musl**, con dependencias (LLVM/SPIR-V, libdrm, Python/Meson y headers) y posibles ajustes de build. No lo he probado. Construir nativamente en Alpine aarch64 debería bastar; no es el riesgo principal frente a ABI DDK.

## 4. Riesgo y plan por hitos

Hasta validar el protocolo, limitarse a inspección y builds. No probar submit en tablet sin ventana de recuperación y autorización de su dueño. Bridge ABI errónea puede causar oops/watchdog; un hang RGX puede dejar la sesión inutilizable.

1. **H0 — ABI de papel (2–5 días):** mapear cada bridge 1.11 alcanzado en init/PMR/heap/sync/query contra `generated/rogue/common_*_bridge.h` y `server_*_bridge.c` 1.13; anotar IDs, tamaños, offsets, flags y asserts. Resultado verificable: matriz completa sin tocar dispositivo.
2. **H1 — build Linux/musl aarch64 (1–5 días):** configurar Mesa solo Vulkan PVR y dependencias Alpine; compilar ICD y `vulkaninfo`. Resultado: artefactos y carga del loader en entorno de build.
3. **H2 — enumerate sin jobs (días–2 semanas):** adaptar connect/version/query de 1.13 y ejecutar `vulkaninfo` en pmOS; confirmar GE8320 vía `/dev/dri/renderD128`. **Primer hito verificable recomendado.** Sin render ni ioctl submit.
4. **H3 — memoria y sync (1–2 semanas):** PMR/maps/sync/fences, pruebas pequeñas y limpieza, primero en banco con recuperación.
5. **H4 — primer job offscreen (1–3 semanas):** transfer/compute mínimo, luego triangle/readback y repetibilidad; validar FWIF 1.13 y estabilidad.
6. **H5 — presentación Linux (1–3 semanas extra):** X11/Wayland con CPU copy y medición. KMS directo solo con PRIME/importación o interfaz de copia RGX-display. Zink tras auditar/cerrar extensiones y features.

Avanzar si H0 da un subconjunto razonable, H2 enumera sin errores y firmware es compatible. Parar/revisar si cambian ampliamente PMR/sync, hacen falta clientes kernel ausentes, falla compatibilidad FW o hay oops/watchdog. BVNC igual no implica DDK compatible.

## Fuentes locales

- `img-pvr/src/imagination/vulkan/winsys/pvrsrvkm/pvr_srv_bridge.h`, `pvr_srv_bridge_ddk111.h`
- `img-pvr/src/imagination/vulkan/winsys/pvrsrvkm/fw-api/pvr_rogue_fwif_ddk111.h`
- `img-pvr/src/imagination/vulkan/winsys/pvrsrvkm/pvr_arch_srv_job_{render,compute,transfer}.c`
- Kernel `drivers/gpu/mediatek/gpu_rgx/m1.15ED6070602/generated/rogue/`
- Kernel `.../include/rogue/rgx_fwif_km.h`, `.../hwdefs/rogue/km/rgx_bvnc_table_km.h`, `.../hwdefs/rogue/km/cores/rgxcore_km_22.87.104.18.h`
- Mesa WSI `img-pvr/src/vulkan/wsi/wsi_common_{x11,wayland,headless}.c`
