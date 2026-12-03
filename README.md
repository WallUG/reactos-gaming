# ReactOS Gaming 1.0.0 — rama `feat/nt6-integration`

> Fork especializado de ReactOS orientado a **juegos, drivers WDDM reales y aplicaciones modernas** sobre núcleo **NT 6.0.6002 SP2 (Vista/7)**, **ACPI SMP multinúcleo** y hardware físico real.
>
> **Portal oficial de documentación y estado en vivo:** [wallug.github.io/reactos-gaming-docs](https://wallug.github.io/reactos-gaming-docs/)
>
> **Guía de compilación de inicio a fin:** [Construir ReactOS Gaming de Inicio a Fin](https://wallug.github.io/reactos-gaming-docs/dev/construir-inicio-a-fin)

---

## Hitos Confirmados en Hardware Real

Validado en placa física **BIOSTAR H81MHV3**, **Intel Core i3-4170 (ACPI SMP 4 hilos)**, **NVIDIA GeForce GT 710 (`10DE:128B`)**, **Realtek ALC662 HD Audio** y **Realtek RTL8136/8168 (`10EC:8136`)**:

- **Presentación del escritorio 100% por GPU (fin del modo híbrido):** el escritorio GDI ya no depende de copias CPU/PRAMIN; toda la presentación en pantalla se ejecuta por hardware GPU NVIDIA mediante `D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE` y el motor Blit (`SHADOW NVIDIA OK`).
- **Aplicaciones 3D abriendo y presentando por OpenGL hardware:** programas 3D reales (`GPU Caps Viewer / Tessellation`, `NvStereoUtilityOGL`) abren, renderizan y presentan directamente sobre el ICD propietario `nvoglv32.dll` en la GT 710 física con recorte GDI/OpenGL, movimiento, redimensionado y pantalla completa.
- **Compositor DWM experimental (`win32ss/dwm/milcore`):** puertas **G2, G3 y G4 cerradas**, superficies compartidas por ventana y composición de escena persistente con z-order, clipping HRGN y arbitraje de scanout.
- **Audio HD nativo limpio:** `hdaudbus.sys` + `RTKVHDA.sys` + `portcls` WaveRT + `wdmaud` en hardware real (Realtek ALC662) sin distorsión.
- **Red NDIS 6.0:** shim NDIS 6.0 integrado en `ndis.sys` con soporte para `rtlh86.sys` y `e1000n6.sys`, más loopback IPv6 y AFD/Winsock extendido.
- **Aplicaciones modernas:** **Google Chrome 158** (multipestaña SMP, YouTube y descargas), **VLC 3.x** con reproducción multimedia y **SteamCMD / Steam x32 WebUI**.

---

## Estado de Subsistemas (Resumen)

| Área | Avance | Estado | Detalle |
|------|--------|--------|---------|
| Dual Kernel NT 5.2 / NT 6.0.6002 + SMP | 88% | Beta | Kernel `NT 6.0.6002 SP2`, ACPI SMP 4 hilos en HW real, PAT WC y API Sets. |
| Driver WDDM NVIDIA 365.19 + Escritorio GPU | 72% | Beta | Carga completa, `DxgkDdiStartDevice`, scanout HDMI/VGA y presentación 100% GPU sin PRAMIN. |
| OpenGL ICD Hardware (`nvoglv32.dll`) | 70% | Beta | Aplicaciones 3D abren y presentan por GPU real en GT 710; teardown P5 en refinamiento. |
| DWM Compositor (`milcore` / `dxgcompositor`) | 55% | Experimental | G2, G3 y G4 cerradas; escena persistente y arbitraje de scanout en validación física. |
| Audio HD (`hdaudbus` / `RTKVHDA` / WASAPI) | 85% | Usable | Reproducción limpia en Intel H81 + ALC662 real y QEMU HDA/AC97. |
| Red NDIS 6.0 + TCP/IP + AFD | 78% | Usable | `rtlh86.sys` / `e1000n6.sys`, IPv6 loopback, DNS y descargas estables. |
| Chrome 158 / VLC / SteamCMD | 75% | Usable | Chrome 158 multipestaña y descargas OK; cliente GUI Steam x32 (`steamwebhelper`) en progreso. |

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
