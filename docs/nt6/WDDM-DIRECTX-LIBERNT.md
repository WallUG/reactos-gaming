# Pila grafica de LiberNT: WDDM 3.2 y Direct3D 10 a 12

## Alcance

Con `NT6_WDDM_LIBERNT` el arbol compila la pila de LiberNT, basada en sus
fuentes GPL-3.0-or-later, con las cabeceras conservadas:

| Parte | Donde |
|---|---|
| dxgkrnl, dxgmms2, BasicRender, BasicDisplay | `drivers/directx/` |
| Rutinas de kernel posteriores a NT 6.0 | `ntoskrnl/nt10/`, `ntosnt10.c` |
| Puente de win32k y D3DKMT | `win32ss/`, `w32ksvcwddm.h` |
| cdd: el dibujo de GDI, a la pantalla | `win32ss/drivers/displays/cdd/` |
| d3d10, d3d10_1, d3d11, d3d12, dxgi, d3dumdrt, dxcompiler | `dll/directx/` |

La opcion viene **encendida en amd64 y apagada en i386**. Sin ella se compila lo
de siempre: `drivers/wddm/dxgkrnl` (WDDM 1.3/2.0), que mueve NVIDIA 365.19 en la
i386 del PC real, y los Direct3D de Wine sobre OpenGL. Los d3d8, d3d9 y ddraw de Wine no
cambian con la opcion.

## Por que una Mesa propia

Direct3D necesita un driver en modo usuario. El de software de LiberNT
(`softgpu`: llvmpipe y lavapipe) se publica ya compilado, pero sus binarios
comprueban en que sistema se ejecutan y se niegan a iniciar en otro. No se
parchean ni se falsea la version: `tools/nt6/mesa/build.sh` compila LLVM, vkd3d y
Mesa desde sus fuentes, para amd64 y para i386, y el resultado se indica con
`NT6_BASICRENDER_DIR`. Los ficheros de 32 bits van a `SysWOW64`.

## OpenGL y Vulkan

El mismo `basicrender_reg.inf` publica `OpenGLDriverName` y `VulkanDriverName`,
con sus variantes `Wow`. `opengl32` llega a `mesa_llvmpipe.dll` (OpenGL 4.6) y
`vulkan-1` a `vulkan_lvp.dll` (Vulkan 1.4). Si hay un driver de GPU, gana el suyo.

- `vulkan-1` llega a otra DLL por un reenvio, y `ntdll` no le daba indice de TLS:
  `LdrpInitializeTls` se llama ahora al iniciar cada DLL, como en LiberNT.
- En 32 bits, LLVM no registra los marcos del JIT: el formato es de DWARF.

## De la imagen a la pantalla

El camino comun de GDI, `SwapBuffers` por software y la presentacion de DXGI:

- La memoria de video de Bochs se escribia sin cache, 9 MB/s: ahora con
  WriteCombined. Depende de la PAT, ver `SMP-MEMORIA.md`.
- `StretchDIBits` copiaba la imagen cuatro veces. `IntCopyUserDIB`
  (`win32ss/gdi/ntgdi/dibobj.c`) la dibuja por bandas de 64 KB desde la memoria
  del programa. Solo 16, 24 y 32 bits sin cambio de tamano; `IsPlainDIB` de gdi32
  tiene que aceptar los mismos formatos.

| 800x600, QEMU, 64 bits | antes | ahora |
|---|---|---|
| StretchDIBits | 22 ms | 3,1 ms |
| SetDIBitsToDevice | 8,8 ms | 3,1 ms |
| SwapBuffers | 8,2 ms | 3,1 ms |

La primera columna ya tiene WriteCombined.

## Pruebas

- `tools/nt6/wddm/kmt.c`: D3DKMT, 20 pruebas por cada adaptador que haya.
- `tools/nt6/wddm/dx11.c`: sombreadores, computo, texturas, cadena de intercambio
  con ventana, 185 pruebas con dos adaptadores.
- `tools/nt6/wddm/dx12.c`: colas, vallas, computo y presentacion, 171 pruebas.
- `tools/nt6/wddm/gl.c` y `vk.c`: OpenGL, 56 pruebas; Vulkan, 272.
- `tools/nt6/wddm/pantalla.py`: arranque con la VGA, con una GPU que falla y por UEFI, 24
  pruebas; `modes.c`: cambios de modo. Ver `PC-REAL-AMD64-TDD.md`.
- `tools/nt6/gdi/dibits.c`: cada pixel y el tiempo frente a BitBlt, 73 pruebas.
- `tools/nt6/wddm/fps.c`: cuadros por segundo de cada API, sin sincronia vertical.

GREEN en QEMU, sin tarjeta grafica, con `softgpu`: todas sin fallos, en 64 bits
y en WoW64, en el sistema instalado en NVMe con dos CPU.

## Limites

- En el PC real la GT 710 lleva el escritorio desde el 2026-12-29. Falta probar
  alli Direct3D y OpenGL con el driver en modo usuario de NVIDIA.
- El kernel no reparte MSI: las interrupciones van siempre por linea.
- `Inbv` responde que no hay framebuffer GOP: se arranca de BIOS.
- PoFx no usa plazos de alta resolucion.
