# ReactOS Gaming 1.0.0 — rama `feat/nt6-integration`

> Fork especializado de ReactOS orientado a **juegos, drivers WDDM reales y aplicaciones modernas** sobre núcleo **NT 6.0.6002 SP2 (Vista/7)**, **ACPI SMP multinúcleo** y hardware físico real.
>
> **Portal oficial de documentación y estado en vivo:** [wallug.github.io/reactos-gaming-docs](https://wallug.github.io/reactos-gaming-docs/)
>
> **Guía de compilación de inicio a fin:** [Construir ReactOS Gaming de Inicio a Fin](https://wallug.github.io/reactos-gaming-docs/dev/construir-inicio-a-fin)

---

## Hitos Confirmados en Hardware Real

Validado en placa física **BIOSTAR H81MHV3**, **Intel Core i3-4170 (ACPI SMP 4 hilos)**, **Gigabyte NVIDIA GeForce GT 710 (`10DE:128B`, subsys `1458:400A`, GK208B Kepler 2.0)**, **Realtek ALC662 HD Audio** y **Realtek RTL8136/8168 (`10EC:8136`)**:

- **Presentación del escritorio 100% por GPU y cambio de resolución en vivo cerrado al 100%:** el escritorio GDI ya no depende de copias CPU/PRAMIN (`D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE` Blit hardware), el cambio dinámico de resolución en vivo está cerrado al 100% con rollback `LastGood`, reciclaje/coalescing de rangos VRAM/apertura y empaquetado automático de `nvlddmkm.sys` + `nvoglv32.dll` en `reactos.cab`.
- **Aplicaciones 3D abriendo y presentando por OpenGL hardware:** programas 3D reales (`GPU Caps Viewer / Tessellation`, `NvStereoUtilityOGL`) abren, renderizan y presentan directamente sobre el ICD propietario `nvoglv32.dll` en la GT 710 física con recorte de ventanas por región visible (`pSrcSubRects`), invalidación limpia del escritorio al ocultar/minimizar/cerrar y **cursor por hardware WDDM** (`DxgkDdiSetPointerShape` / `DxgkDdiSetPointerPosition`) visible encima de cualquier ventana 3D.
- **Cliente Steam 2026 GUI operativo en hardware real (25–60 FPS):** inicio de sesión, lista y chat de amigos, tienda/portada, noticias y biblioteca completa sin parches en los binarios (`afd.sys` >8 KB, `WSPDisconnectEx`, `uxtheme` Dark Mode Win10, `VadDevicePhysicalMemory` y fallback GDI de swapchain en WineD3D), junto a **Google Chrome 158** (multipestaña SMP, YouTube y descargas), **VLC 3.0.23** y **SteamCMD**.
- **Btrfs listo para usuarios finales (>4 GiB) e Instalador GUI multi-partición:** el instalador gráfico permite crear y formatear varias particiones con distintos formatos (`C:` FAT32 + `D:` Btrfs) en una sola instalación; `btrfs.sys` arranca de serie (`BOOT_START`), usa **CRC32C por hardware SSE4.2** detectado por CPUID, reporta `"NTFS"` a juegos/apps Win32 normales (manteniendo `"Btrfs"` para el OS y utilidades) y elimina el `BugCheck 0xCA` al crear/formatear volúmenes.
- **Compositor DWM experimental (`win32ss/dwm/milcore`):** puertas **G2, G3 y G4 cerradas**, superficies compartidas por ventana y composición de escena persistente NT 6.1 reducida con z-order, clipping HRGN y arbitraje de scanout.
- **Audio HD nativo limpio y apagado PnP correcto:** `hdaudbus.sys` + `RTKVHDA.sys` + `portcls` WaveRT + `wdmaud` sin distorsión en Realtek ALC662 y apagado ACPI en post-orden (hijos antes que padres en `ntoskrnl/po/power.c`) sin assert con `HDAudBus.sys`.
- **Red NDIS 6.0 y USB 2.0 Hot-Plug:** shim NDIS 6.0 integrado en `ndis.sys` (`rtlh86.sys` / `e1000n6.sys`), loopback IPv6, AFD >8 KB / `WSPDisconnectEx` y hot-plug USB 2.0 corregido sin deadlocks ni asserts al expulsar unidades.

---

## Compatibilidad de GPUs NVIDIA (Driver WDDM 365.19 x86)

El soporte WDDM de ReactOS Gaming se desarrolla y valida sobre el paquete propietario **NVIDIA GeForce 365.19 WHQL (32-bit x86, WDDM 1.x — mayo 2016)** (`nvlddmkm.sys` + `nvoglv32.dll`).

> **GPU de referencia validada físicamente:** **Gigabyte NVIDIA GeForce GT 710** (chip **GK208B**, arquitectura **Kepler 2.0**, `PCI\VEN_10DE&DEV_128B&SUBSYS_400A1458&REV_A1`).
> Actualmente `boot/bootdata/hivesys-nvlddmkm.inf` enlaza automáticamente el ID `PCI\VEN_10DE&DEV_128B`; para probar otros modelos soportados por el driver 365.19 basta añadir su `PCI\VEN_10DE&DEV_XXXX` en `CriticalDeviceDatabase`.

| Familia / Arquitectura | Era | Series y modelos cubiertos por el driver 365.19 | Estado en ReactOS Gaming | Notas técnicas |
|---|---|---|---|---|
| **Kepler 2.0 (GK208B)** | 2014–2016 | **NVIDIA GeForce GT 710** (`10DE:128B` — modelo validado: **Gigabyte `1458:400A`**) | **Validada en HW real** | Escritorio 100% GPU (`SHADOWSURFACE`), OpenGL 3D real (`nvoglv32.dll`), recorte `pSrcSubRects` y cursor por hardware WDDM. |
| **Kepler (GK104 / GK106 / GK107 / GK110 / GK208)** | 2012–2016 | **GeForce 600 / 700 / TITAN:** GT 630/640 (Kepler), GTX 650 / 650 Ti / 650 Ti BOOST, GTX 660 / 660 Ti, GTX 670, GTX 680, GTX 690, GT 720, GT 730 (Kepler), GT 740, GTX 760 / 760 Ti, GTX 770, GTX 780 / 780 Ti, GTX TITAN / TITAN Black / TITAN Z | **Teóricamente compatible** *(sin probar en HW real)* | Mayor probabilidad de compatibilidad directa: comparte motor de display, paginación y formato PTE con la GT 710 (GK208). |
| **Maxwell 1.ª y 2.ª gen. (GM107 / GM200 / GM204 / GM206)** | 2014–2016 | **GeForce 700 (GM107) / 900 / TITAN X:** GTX 745, GTX 750, GTX 750 Ti, GTX 950, GTX 960, GTX 970, GTX 980, GTX 980 Ti, GTX TITAN X (Maxwell) | **Teóricamente compatible por driver** *(sin probar en HW real)* | Incluida en 365.19 x86; requiere añadir Device ID y validar comportamiento de paginación/firmware en HW real. |
| **Fermi (GF100–GF119)** | 2010–2012 | **GeForce 400 / 500 / OEM 600–700:** GT 420 / 430 / 440, GTS 450, GTX 460 / 465 / 470 / 480, GeForce 510, GT 520 / 530 / 545, GTX 550 Ti / 555 / 560 / 560 Ti / 570 / 580 / 590, GeForce 605, GT 610 / 620 / 630 (Fermi), GT 705 / 730 (Fermi) | **Teóricamente compatible por driver** *(sin probar en HW real)* | Soportada oficialmente por 365.19 x86; arquitectura anterior a Kepler, puede requerir ajustes menores en `dxgkrnl`. |
| **Tesla (GeForce 8 / 9 / 100 / 200 / 300)** | 2006–2009 | G80–GT218 (8800, 9800, GT 210/220/240, GTX 260–295, serie 300) | **No soportada por 365.19** | Quedaron en la rama legacy 342.xx (no están en `nvlddmkm.sys` 365.19). Fallback automático a VESA/VBE 32-bit. |
| **Pascal y posteriores (GTX 10 / 16 / RTX 20–40+)** | 2016–actual | GP10x, TU10x, GA10x, AD10x (GTX 1050–1080 Ti, serie 16/20/30/40) | **No soportada por 365.19** | Requieren drivers ≥ 368.xx / WDDM 2.x. Fallback automático a VESA/VBE 32-bit (`vgapnp.sys` + `framebuf.dll`). |

---

## Estado de Subsistemas (Resumen)

| Área | Avance | Estado | Detalle |
|------|--------|--------|---------|
| Dual Kernel NT 5.2 / NT 6.0.6002 + SMP | 88% | Beta | Kernel `NT 6.0.6002 SP2`, ACPI SMP 4 hilos, apagado PnP *bottom-up*, PAT WC y API Sets. |
| Driver WDDM NVIDIA 365.19 + Escritorio GPU | 80% | Beta | Escritorio 100% GPU sin PRAMIN, **cambio de resolución en vivo 100%**, cursor HW y reciclaje VRAM. |
| OpenGL ICD (`nvoglv32`) + DXGI / WineD3D | 58% | Beta | Apps 3D por OpenGL hardware en GT 710; DXGI SwapChain2/3, fallback GDI y versión WDDM `31.0.x.x`. |
| DWM Compositor (`milcore` / `dxgcompositor`) | 58% | Experimental | G2, G3 y G4 cerradas; escena NT 6.1 reducida y arbitraje de scanout. |
| Audio HD (`hdaudbus` / `RTKVHDA` / WASAPI) | 82% | Usable | Reproducción limpia en Intel H81 + ALC662 real y apagado PnP limpio sin assert. |
| Red NDIS 6.0 + TCP/IP + AFD | 82% | Usable | `rtlh86.sys` / `e1000n6.sys`, IPv6 loopback, envíos stream AFD >8 KB y `WSPDisconnectEx`. |
| Almacenamiento Btrfs (>4 GiB) + USB Hot-Plug | 84% | Usable | Btrfs RW `BOOT_START`, SSE4.2 CRC32C, reporte `"NTFS"` a apps, setup GUI multi-partición y USB 2.0 hot-plug. |
| Steam 2026 GUI / Chrome 158 / VLC / SteamCMD | 85% | Beta / Usable | **Steam 2026 GUI completo (25–60 FPS en GT 710)**, Chrome 158 multipestaña/descargas y VLC 3.0.23. |

Consulta el detalle completo por módulo, línea de tiempo y matriz de compatibilidad en [wallug.github.io/reactos-gaming-docs](https://wallug.github.io/reactos-gaming-docs/).

---

## Compilación Rápida (Linux / WSL2 con RosBE)

> Para la guía completa paso a paso (instalación de RosBE desde cero, todas las flags CMake, pruebas en QEMU, flasheo en USB y depuración serie en PC real), consulta [Construir ReactOS Gaming de Inicio a Fin](https://wallug.github.io/reactos-gaming-docs/dev/construir-inicio-a-fin).

```bash
# 1. Clonar la rama principal de desarrollo
git clone -b feat/nt6-integration https://github.com/WallUG/reactos-gaming.git
cd reactos-gaming

# 2. Añadir RosBE al PATH (usa el CMake incluido en RosBE, no el del sistema)
export PATH="$HOME/RosBE/i386/bin:$HOME/RosBE/bin:$PATH"

# 3. Configurar con CMake + Ninja (perfil NT 6.0 con NVIDIA WDDM y DWM)
cmake -G Ninja \
  -S . -B ../build-reactos-gaming \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake \
  -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Release \
  -DDLL_EXPORT_VERSION=0x600 \
  -DNT6_PRODUCT_VERSION=ON \
  -DNT6_NVIDIA_DRIVER=ON \
  -DNT6_REALTEK_HDA=ON \
  -DNT6_REALTEK_NET=ON \
  -DDWM=ON \
  -DDBG=ON \
  -DKDBG=ON \
  -DENABLE_CCACHE=1 \
  -DENABLE_ROSTESTS=1 \
  -DENABLE_ROSAPPS=1

# 4. Compilar la ISO bootable (bootcd.iso)
ninja -C ../build-reactos-gaming bootcd -j$(nproc)
```

Opciones principales:
- `-DNT6_NVIDIA_DRIVER=ON|OFF`: incluye o excluye el paquete WDDM NVIDIA (`nvlddmkm.sys`, `nvoglv32.dll`, `.inf`).
- `-DNT6_REALTEK_HDA=ON|OFF`: incluye el driver de función HD Audio Realtek (`RTKVHDA.sys`).
- `-DNT6_REALTEK_NET=ON|OFF`: incluye el driver de red NDIS 6.0 Realtek (`rtlh86.sys`).
- `-DDWM=ON|OFF`: habilita o deshabilita el compositor experimental DWM (`dwm.exe` / `milcore.dll`).
- `-DDBG=ON -DKDBG=ON`: requerido actualmente para compilar con trazas y depurador serie (`115200 8N1`).

---

## Validación y Herramientas (`tools/nt6/`)

Antes de llevar una imagen a hardware real, valida siempre en QEMU con el smoke test:

```bash
python3 tools/nt6/smoke.py --iso ../build-reactos-gaming/bootcd.iso --timeout 180
```

| Script | Propósito |
|---|---|
| `tools/nt6/smoke.py` | Validación obligatoria de arranque en QEMU y clasificación de log serie. |
| `tools/nt6/regtest.py` | Arnés de regresión headless para suites NT6 y `rostests`. |
| `tools/nt6/apprun.py` | Ejecución automatizada de aplicaciones Win32 en invitado QEMU. |
| `tools/nt6/audiorun.py` | Prueba automatizada de la pila HDAudio/WaveRT en QEMU. |
| `tools/nt6/ndis6run.py` | Validación del shim NDIS 6.0 con `e1000n6.sys` / red virtual. |
| `tools/nt6/bench-nvidia.py` | Banco QEMU con `pci-testdev` (GT 710 simulada) y control KDB. |
| `tools/nt6/hwlog.py` | Análisis de logs serie capturados desde la máquina física. |
| `tools/nt6/compare_sessions.py` | Comparativa entre dos logs de sesión por marcadores y errores. |
| `tools/nt6/forense/rwverify.c` | Diagnóstico forense de coherencia de caché del gestor de memoria (ver `tools/nt6/forense/README.md`). |

---

## Reglas de Desarrollo

1. **Frontera DDI limpia:** no adaptar el núcleo NT para un driver propietario concreto; la compatibilidad WDDM vive en `drivers/wddm/dxgkrnl/`.
2. **Sin trazas ni SEH en manejadores de excepciones del núcleo** (`KiCheckForSListFault`, `KiTrap0EHandler`).
3. **Generar siempre ISOs con Ninja (`ninja bootcd`)**, nunca manualmente con `xorriso`.
4. **Validar en QEMU (`smoke.py`) antes de probar en PC física.**
5. **Revisar cada cambio antes de hacer commit** (no usar `git add -A` a ciegas).

---

<p align=center>
  <a href="https://reactos.org/">
    <img alt="ReactOS" src="https://reactos.org/wiki/images/0/02/ReactOS_logo.png">
  </a>
</p>

## About Upstream ReactOS

ReactOS is an Open Source effort to develop a quality operating system compatible with applications and drivers written for the Microsoft Windows NT family of operating systems.

- License: [GNU GPL 2.0](COPYING)
- Upstream website: [reactos.org](https://reactos.org/)
- Base branch: `ReactOS-Longhorn-Initiative/reactos` (`Longhorn-ReactOS-Stable`)

### Product quality warning

**ReactOS Gaming is experimental alpha/beta software under active development.** Always test first in a virtual machine (QEMU) or on dedicated test hardware without sensitive data.

### Contributing & Legal Notice

If you have seen proprietary Microsoft Windows source code (including Windows Research Kernel or leaks), your contribution cannot be accepted due to copyright restrictions. See [CONTRIBUTING.md](CONTRIBUTING.md) for details.
