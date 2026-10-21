# Arnes de pruebas de regresion

Ejecuta de verdad las suites de test en un invitado sin interfaz y recoge los
resultados del log de serie.

## Por que

Hasta ahora los tests de las rondas anteriores (kmtest `PsGetVersion`, apitests
`SetFileInformationByHandle`, `VistaResourceAndTimer`,
`ConvertSecurityDescriptor` y `apisetredir`) se **compilaban** pero no se
ejecutaban. Sin ejecutarlos, el arnes no puede afirmar que el shim del KSE, la
conversion de descriptores, la redireccion de API sets o las API de Vista de
file-info funcionan: solo que compilan.

Este arnes cierra ese hueco y es la puerta de regresion que necesitan los
trabajos de riesgo que quedan (Etapa 3, la migracion de los contratos del
kernel y las Etapas 4 y 5).

## Como funciona

1. La imagen se construye con `-DNT6_REGTEST=ON`. Eso anade:
   - `boot/bootdata/livecd/nt6regtest.inf`: una entrada en la clave `Run` del
     registro del LiveCD que lanza `nt6regtest.cmd` al arrancar el entorno
     vivo.
   - `boot/bootdata/livecd/nt6regtest.cmd`: ejecuta cada suite con
     `dbgprint --process`, que manda la salida del proceso al puerto de
     depuracion del kernel, es decir, al puerto serie.
   - Ninguna de las dos cosas toca las imagenes normales: solo entran cuando la
     opcion esta activa.
2. `tools/nt6/regtest.py` arranca esa imagen en QEMU sin interfaz, con el
   puerto serie a un fichero, y espera a que aparezca el marcador
   `NT6REGTEST-DONE`.
3. El log de serie se analiza: el framework de tests imprime una linea de
   resumen por test

   ```
   <nombre>: <n> tests executed (<n> marked as todo, <n> failures), <n> skipped.
   ```

   y las lineas `Test failed: ...` con el detalle de cada fallo.

## Uso

```sh
# Construir la imagen de regresion (una vez; el resto es incremental)
cmake -G Ninja -S . -B /home/demox/build-nt6-regtest \
  -DCMAKE_TOOLCHAIN_FILE=toolchain-gcc.cmake -DARCH=i386 \
  -DCMAKE_BUILD_TYPE=Debug -DENABLE_CCACHE=0 -DDLL_EXPORT_VERSION=0x502 \
  -DENABLE_ROSTESTS=1 -DENABLE_ROSAPPS=1 -DNT6_REGTEST=ON
ninja -C /home/demox/build-nt6-regtest bootcd

# Ejecutar las suites
python3 tools/nt6/regtest.py \
  --iso /home/demox/build-nt6-regtest/bootcd.iso \
  --json docs/nt6/regtest.json
```

El comando devuelve 0 si todas las suites pasan, 1 si alguna falla y 2 si la
tanda no llego a terminarse.

## Diagnóstico: por qué el LiveCD no lanza el arnés

Se probaron cuatro vías de arranque desde el entorno vivo del LiveCD:

| Vía | Resultado |
| --- | --- |
| Clave `Run` del registro | no se procesa: el shell no llega a arrancar |
| Servicio del SCM | no arranca: el SCM usa su propia base de datos (`services.db`), no el registro |
| `BootExecute` del Session Manager | **se ejecuta**, pero SMSS solo acepta imágenes *nativas*: `cmd.exe` da `STATUS_INVALID_IMAGE_FORMAT` (0xc000007b) |
| Valor `Shell` de Winlogon | el LiveCD usa su propio `userinit` (`base/system/userinit/livecd.c`), que muestra un diálogo "Instalar / Ejecutar LiveCD" y no lee ese valor |

La causa de fondo son dos problemas del entorno vivo:

1. **`userinit` del LiveCD** espera a que alguien pulse un botón, así que el shell
   no se lanza nunca. Con `-display none` el diálogo es invisible y el
   entorno se queda a medias.
2. **El shell no puede crear sus ventanas**: el registro de clases da
   `Class "6.0.2600.2982!Static" not found`. Es la activacion SxS de
   **comctl32 v6**: la/store en la imagen existe
   (`reactos\winsxs\x86_microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982_none_deadbeef`),
   pero el `comctl32.dll` que se instala ahi es el clasico, que no registra las
   clases versionadas. Es un bug de compatibilidad de la Etapa 2 (API sets y
   SxS), y es el siguiente paso natural: **arreglar la activacion SxS de
   comctl32 v6**, que ademas es visible (el escritorio del LiveCD no arranca).

Mientras tanto, el flujo que si funciona es el de la ISO de regresion
(instalacion desatendida + `GuiRunOnce`), que necesita un escritorio
funcionando.

## Limitaciones

- La imagen del arnes es el **entorno vivo** del LiveCD, no una instalacion: no
  cubre el arranque de la instalacion ni el cambio de usuario. Para eso esta la
  ISO de regresion (`bootcdregtest`), que instala de forma desatendida, pero
  tarda mucho mas y su salida va a la consola y no al puerto de serie.
- El kmtest necesita arrancar su driver (`kmtest_drv.sys`); el `kmtest.exe` lo
  crea y lo arranca solo.
