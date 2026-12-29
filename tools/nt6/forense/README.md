# Herramientas forenses del kernel

Codigo de diagnostico que **no forma parte del kernel**. Vive aqui a proposito: asi se
conserva el trabajo sin que nada lo compile ni lo ejecute en cada arranque.

## Por que NO esta en el kernel

`rwverify.c` estaba antes en `ntoskrnl/io/iomgr/rwverify.c`, sin trackear y sin estar en
ningun `CMakeLists.txt`. Es decir: **no se compilaba, no se enlazaba y no se ejecutaba
nunca**. Se movio aqui el 14 de noviembre de 2026.

Los motivos concretos:

1. **Valor operativo cero en su ubicacion anterior.** No estaba en ningun `CMakeLists.txt`,
   nadie llamaba a `IoRwVerifyInitialize()` y nunca estuvo en git. Compilaba bien (se
   verifico con los flags reales de `ntoskrnl`), pero era codigo muerto.
2. **Es codigo del kernel con un hilo permanente.** Si se enganchase, crearia un hilo del
   sistema que cada 30 segundos:
   - abre 7 ficheros del sistema (`ole32.dll`, `combase.dll`, `mlang.dll`, `gdiplus.dll`,
     `ntdll.dll`, `comctl32.dll` de `winsxs`, `ntoskrnl.exe`);
   - los lee **cacheado** y **sin cacheado** (`FILE_NO_INTERMEDIATE_BUFFERING`), hashea
     64 KB de cada lectura con FNV-1a y compara;
   - mapea cuatro de ellos como `SEC_IMAGE` y comprueba que el export requerido esta
     expuesto, vigilando despues la region del export por si cambia;
   - escribe por el puerto serie con `DPRINT1`.
   Eso es E/S pesada en segundo plano en cada arranque, con trazas por la consola del
   kernel. En este proyecto, una traza en el kernel ya ha roto el arranque mas de una vez
   (el prompt del KDB se queda sin salida y el `smoke.py` deja de pasar).
3. **Estaba fuera de sitio y arrastraba ruido.** Su presencia obligaba a repetir en seis
   documentos la regla "nunca hacer `git add` de `rwverify.c`" y dejaba `git status` sucio,
   con el riesgo de que un `git add -A` lo metiera en un commit por error.

## Que hacia

Diagnostico de **coherencia de cache del gestor de memoria**: si el contenido que devuelve
una lectura cacheada difiere del que devuelve la misma lectura sin cachear. El sintoma que
buscaba es que una DLL de `winsxs` o una de `system32` no expusiera un export, o lo
expusiera con contenido distinto segun como se leyese.

Los exports que vigilaba, por fichero:

| Fichero | Export |
|---|---|
| `\system32\ole32.dll` | `DestroyRunningObjectTable` |
| `\system32\combase.dll` | (ninguno, solo el hash) |
| `\system32\mlang.dll` | `GetGlobalFontLinkObject` |
| `\system32\gdiplus.dll` | `GdipCreateBitmapFromScan0` |
| `\system32\ntdll.dll` | (ninguno, solo el hash) |
| `\winsxs\x86_microsoft.windows.common-controls_6595b64144ccf1df_6.0.2600.2982_none_deadbeef\comctl32.dll` | `CreatePropertySheetPageW` |
| `\system32\ntoskrnl.exe` | (ninguno, solo el hash) |

## Como volver a activarlo (si el problema reaparece)

No se activa solo. Hay que hacer tres cosas, en este orden:

**1. Copiar el fichero al arbol del kernel:**

```bash
cp tools/nt6/forense/rwverify.c ntoskrnl/io/iomgr/rwverify.c
```

**2. Añadirlo al `CMakeLists.txt` de iomgr**, junto a los demas ficheros de ese directorio:

```cmake
list(APPEND IOMGR_SOURCES
    rwverify.c
)
```

**3. Engancharlo** desde el subsistema de E/S, llamandolo una vez al arrancar (por ejemplo al
final de `IopInitializeDriver` en `ntoskrnl/io/iomgr/driver.c`):

```c
IoRwVerifyInitialize();
```

`IoRwVerifyInitialize()` crea el hilo con `PsCreateSystemThread` y devuelve el estado. El
hilo espera `RWVERIFY_INITIAL_DELAY` (50 s) antes de la primera pasada y luego repite cada
`RWVERIFY_PERIOD` (30 s).

**4. Compilar y validar**, como cualquier otro cambio del kernel:

```bash
export PATH=/home/demox/RosBE/i386/bin:/home/demox/RosBE/bin:$PATH
ninja -C /home/demox/build-gaming-debug ntoskrnl
python3 tools/nt6/smoke.py --iso /home/demox/build-gaming-debug/bootcd.iso --timeout 180
```

En el log de serie saldria:

```
RWVERIFY: image open failed ... status 0x...
RWVERIFY: summary passes 10 mismatches 0
```

`mismatches 0` significa que la lectura cacheada y la no cacheada coinciden en todos los
ficheros. Un `mismatches` mayor que cero es el sintoma buscado.

## Si se activa, hay que quitarlo al terminar

Este codigo es de diagnostico, no de produccion. Si se usa, hay que revertir los tres
pasos de la seccion anterior en cuanto se tenga el dato, para que no se quede un hilo
haciendo E/S y escribiendo por el puerto serie en cada arranque.

## Copia de seguridad

Ademas de este fichero, hubo una copia en `/home/demox/rwverify.c.bak` (md5
`a9bedeae6da7c89c49655182b3a5f874`), fuera del repositorio.

## Relacion

- El estado vigente del proyecto esta en [`docs/nt6/ESTADO-ACTUAL.md`](../../../docs/nt6/ESTADO-ACTUAL.md).
- El crash del driver propietario de NVIDIA, que es el trabajo abierto actual, esta
  documentado en [`docs/nt6/CONTEXTO-DRIVER-NVIDIA.md`](../../../docs/nt6/CONTEXTO-DRIVER-NVIDIA.md) y **no tiene
  relacion con esta herramienta**: aquel es un fallo de datos en una lista de estructuras de
  16 bytes dentro del Resource Manager del driver.
