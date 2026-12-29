# Presentar por la GPU en Steam y Chrome

## Alcance

Steam y Chrome dibujan desde un proceso de GPU en una ventana de otro proceso.
En el PC real (`DIAGNOSTICO-GDI-STEAM.md`) el ICD de NVIDIA rechaza esa ventana
y wined3d presentaba por GDI: ~3550 ms por 120 fotogramas frente a 15-160 ms
por OpenGL.

Codigo: `win32ss/gdi/ntgdi/d3dkmt.c`, `dll/directx/wine/wined3d`,
`dll/opengl/opengl32` y `drivers/wddm/dxgkrnl`. Pruebas en `tools/nt6/wddm`:
`xpresent.c`, `xwined3d.c` con el ICD estricto `strictgl.c` (rechaza ventanas
ajenas, como el de NVIDIA), `glctx.c`, `dmaring.c` y `fps.c`.

## RED

| Prueba | Antes |
|---|---|
| `xpresent` | `D3DKMTPresent` no llegaba a la ventana ajena |
| `xwined3d` | todos los fotogramas por GDI |
| `glctx` en amd64 y WoW64 | 26 fallos y caida del proceso |
| `xwined3d draw` | 8 fallos de 81: solo se pintaba una esquina |
| `dmaring` | 5 fallos de 267: ordenes reescritas con la GPU leyendolas |

## Implementacion y GREEN

- wined3d dibuja en una ventana oculta de su proceso y la marca con la
  propiedad `ReactOSPresentTarget`; win32k presenta en la ventana que nombra, y
  avisa con `ReactOSPresentDone`. `WINE_D3D_CONFIG=PresentProxy=0` lo apaga.
- `wglMakeCurrent` daba exito sin cambiar de ventana cuando el contexto ya era
  del hilo, y wined3d dibujaba siempre en su ventana interna. Ahora suelta y
  vuelve a fijar el contexto, como LiberNT.
- Con OpenGL por programa y sin sincronia vertical es mas rapido presentar por
  GDI: `SoftwareGdiPresent`, activo por defecto. No afecta a una GPU real.
- El anillo de bufferes de DMA no reutiliza uno que la GPU no ha terminado, y
  cada hilo espera su valla con su propio evento.

| Prueba | i386 | amd64 | WoW64 |
|---|---|---|---|
| `glctx` | 148/0 | 148/0 | 148/0 |
| `xwined3d`, seis modos | 804/0 | - | - |
| `xpresent` | 33/0 | - | - |
| `dmaring` | 20153/0 en el anfitrion | | |

Chrome 158 en el banco fiel (i386, espanol, 2 CPU) compone la pagina entera con
Direct3D 11 por esta ruta con `NT6_FORCE_MESA=1`.

## Limites

- Falta el PC real: solo alli se sabe si el ICD 365.19 presenta desde una
  ventana oculta.
- `xpresent` y `xwined3d` necesitan `d3dkmt.c`; con `NT6_WDDM_LIBERNT` se
  compila `d3dkmtwin.c`, que no conoce la propiedad.
- La GPU de QEMU solo prueba el arranque del controlador, no el anillo de DMA.
- La traza `GAMING-PERF fps` sale cada 120 fotogramas: por un puerto serie lento
  parece un tiron en `fps`.
