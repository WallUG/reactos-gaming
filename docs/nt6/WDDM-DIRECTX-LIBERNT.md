# Pila grafica de LiberNT: WDDM 3.2 y Direct3D 10 a 12

## Alcance

Con `NT6_WDDM_LIBERNT` el arbol compila la pila de LiberNT, basada en sus
fuentes GPL-3.0-or-later, con las cabeceras conservadas:

| Parte | Donde |
|---|---|
| dxgkrnl, dxgmms2, BasicRender, BasicDisplay | `drivers/directx/` |
| Rutinas de kernel posteriores a NT 6.0 | `ntoskrnl/nt10/`, `ntosnt10.c` |
| Puente de win32k y D3DKMT | `win32ss/`, `w32ksvcwddm.h` |
| d3d10, d3d10_1, d3d11, d3d12, dxgi, d3dumdrt, dxcompiler | `dll/directx/` |

La opcion esta **apagada por defecto**. Sin ella se compila lo de siempre:
`drivers/wddm/dxgkrnl` (WDDM 1.3/2.0), que es el que mueve NVIDIA 365.19 en el
PC real, y los Direct3D de Wine sobre OpenGL. Los d3d8, d3d9 y ddraw de Wine no
cambian con la opcion.

## Por que una Mesa propia

Direct3D necesita un driver en modo usuario. El de software de LiberNT
(`softgpu`: llvmpipe y lavapipe) se publica ya compilado, pero sus binarios
comprueban en que sistema se ejecutan y se niegan a iniciar en otro. No se
parchean ni se falsea la version: `tools/nt6/mesa/build.sh` compila LLVM, vkd3d y
Mesa desde sus fuentes, para amd64 y para i386, y el resultado se indica con
`NT6_BASICRENDER_DIR`. Los ficheros de 32 bits van a `SysWOW64`.

## Pruebas

- `tools/nt6/wddm/kmt.c`: D3DKMT, 20 pruebas.
- `tools/nt6/wddm/dx11.c`: sombreadores, computo, texturas, cadena de intercambio
  con ventana, 115 pruebas.
- `tools/nt6/wddm/dx12.c`: colas, vallas, computo y presentacion, 87 pruebas.

GREEN en QEMU, sin tarjeta grafica, con `softgpu`: las tres sin fallos, en 64 bits
y en WoW64, en el sistema instalado en NVMe con dos CPU.

## Limites

- No se ha probado con una GPU ni con el driver en modo usuario de NVIDIA. No
  encender la opcion en el PC real sin preparar antes otra forma de arrancar.
- El kernel no reparte MSI: las interrupciones van siempre por linea.
- `Inbv` responde que no hay framebuffer GOP: se arranca de BIOS.
- PoFx no usa plazos de alta resolucion.
