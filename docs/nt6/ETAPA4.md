# Etapa 4 — Subsistema grafico y componentes de plataforma

Plan de ejecucion de la Etapa 4 del plan maestro
(`/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md`, lineas 94-105).

Estado: **planificado, ninguna fase ejecutada todavia**.
Ultima actualizacion: ronda 6 (cierre de la ronda 5 de la regresion NT6).

---

## 1. Objetivo y alcance

El plan maestro define la Etapa 4 asi:

> portar las diferencias que requieren coordinacion entre modo usuario y
> modo kernel, sin sustituir todavia el kernel.
>
> - Adaptar `win32k` y las interfaces graficas que realmente difieran.
> - Actualizar PnP, energia, gestion de dispositivos y componentes de
>   configuracion.
> - Preparar los cambios necesarios en la pila de almacenamiento, red, audio y
>   dispositivos.
> - Evaluar por separado WDDM, los controladores modernos y las nuevas
>   capacidades de administracion de memoria.

La cuarta linea es la que origina este plan. **WDDM se evalua por separado**, y
este documento es esa evaluacion, convertida en un plan ejecutable.

### Lo que esta Etapa NO es

No es la implementacion de WDDM completo. DxgKrnl en Windows real es un kernel
grafico completo: propiedad de adaptadores, VidPn, paginacion de allocations,
colas de flip, objetos de sincronizacion, planificador de GPU, TDR. Eso es
trabajo de meses y pertenece a la escala de la Etapa 6 (migracion del kernel).

Lo que **si** es esta Etapa es: dejar la arquitectura de graficos en NT6 de
forma correcta y verificable, empezando por que exista un `dxgkrnl.sys` real
que se registre y un miniport que se enganche a el, hasta que las syscalls
D3DKMT tengan un proveedor honesto.

### Los tres puntos del plan que quedan fuera de este documento

El segundo y el tercer punto del plan (PnP/energia/dispositivos, y
almacenamiento/red/audio) son un eje **independiente** de los graficos y se
planean aparte. Este documento cubre solo el primer punto (win32k e interfaces
graficas) mas la evaluacion de WDDM. La lista de stubs abiertos y las
desviaciones conocidas siguen en `MATRIZ-SOPORTE.md` y `INVENTARIO.md`.

---

## 2. Decision de diseño: el driver `dxgkrnl` es 0x600-only

**El driver `dxgkrnl.sys` solo existe en las builds con
`DLL_EXPORT_VERSION=0x600`. No se compila ni se instala en las builds 0x502.**

Motivos:

1. La migracion va hacia NT 6.0. NT5.2 no necesita un kernel grafico WDDM, y
   meterlo solo genera trabajo de mantenimiento sobre una variante que ya es
   la linea base de comparacion.
2. El `.spec` del driver usa `-version=0x600+` en todas sus exportaciones, que
   es el mecanismo de versionado que ya usa el resto del arbol.
3. `sdk/include/ddk/d3dkmddi.h` pasa de 241 a 2083 lineas al portarse, y esa
   cabecera entra por `win32ss/pch.h`, que es el precompilado de **todo**
   win32k. Meter WDDM en la build 5.2 amplia el radio de impacto de un cambio
   de cabeceras precisamente en la variante que no lo necesita.
4. Mantiene las cuatro configuraciones con significado limpio: 0x502 es "el
   NT5.2 de referencia" y 0x600 es "el NT6.0 con WDDM".

Consecuencia practica: `sc start dxgkrnl` en una build 0x502 dara
"service does not exist". Es el comportamiento correcto y esperado.

### Donde queda el codigo del port

Todo lo que se porte en la Etapa 4 vive en el arbol comun, protegido por el
mecanismo de versionado existente:

| Pieza | Versionado |
| --- | --- |
| `drivers/wddm/dxgkrnl/dxgkrnl.spec` | `-version=0x600+` en cada export |
| `drivers/wddm/dxgkrnl/CMakeLists.txt` | `remove_definitions(-D_WIN32_WINNT=0x502)` + `add_definitions(-D_WIN32_WINNT=0x600)`, como el prototipo original |
| `drivers/CMakeLists.txt` | `add_subdirectory(wddm)` incondicional, pero el driver no produce artefacto en 0x502 |

Verificar en cada build que `system32/drivers/dxgkrnl.sys` aparece en el ISO
0x600 y **no** en el ISO 0x502.

---

## 3. Estado real de partida (verificado, no supuesto)

Todo lo de esta seccion se comprobó ejecutando comandos sobre el arbol, no
leyendo documentacion previa.

### 3.1 Lo que hay en `reactos-gaming` hoy

| Elemento | Ubicacion | Estado |
| --- | --- | --- |
| Tabla de syscalls GDI | `win32ss/w32ksvc32.h` | 742 entradas; 437 `Gdi*`; **57 `GdiDdDDI*`** |
| Implementacion kernel de D3DKMT | `win32ss/gdi/ntgdi/d3dkmt.c` | 55 `NtGdiDdDDI*`, **todas stub** |
| Implementacion kernel complementaria | `win32ss/reactx/ntddraw/d3dkmt.c` | 2 mas (`Create/DestroyDCFromMemory`), implementacion real. 55+2=57, la tabla cuadra |
| Exports user-mode | `win32ss/gdi/gdi32/gdi32.spec` | **60 exports `D3DKMT*`** con `-version=0x600+` |
| Emulacion user-mode | `win32ss/gdi/gdi32_vista/d3dkmt.c` | solo **8 de 60**; **52 caen en el stub del kernel** |
| `win32u.dll` | `win32ss/win32u/` | 375 exports `NtGdi*`, **0 `NtGdiDdDDI*`**, **nadie lo importa**; sus stubs usan `SyscallId=HEX(1000)` |
| `DxStartupDxgkInt()` | `win32ss/gdi/ntgdi/d3dkmt.c:25-32` | stub vacio (TODO CORE-20027) |
| DxgKrnl | `drivers/wddm/` | **no existe** |
| RDDM (`displib`) | `sdk/lib/drivers/rddm/` | **no existe** |
| Cabecera WDDM RTM | `sdk/include/ddk/d3dkmddi.h` | 241 lineas (recortada); la version real son 2083 |
| `dispmprt.h` | `sdk/include/ddk/` | **no existe** |
| Milcore / DWM | `win32ss/dwm/` | 1294 ficheros, **ya presente y ya compila** (`milcore.dll` se produce) |
| Wine DirectX | `dll/directx/wine/` | `d3d9`, `d3d10`, `d3d11`, `d3d12`, `wined3d`, `dxgi` presentes. `vkd3d` **si existe**, en `sdk/lib/vkd3d/` (27 fuentes), pero es una **libreria estatica** (`libvkd3d.a`) que se enlaza dentro de `d3d12.dll` y `wined3d.dll`: no hay ningun `vkd3d.dll` en la imagen |

### 3.2 Lo que hay en las 55 syscalls D3DKMT del kernel

Ninguna es una implementacion real:

- **48** devuelven `STATUS_PROCEDURE_NOT_FOUND` de forma explicita.
- **4** devuelven `return 1` (STATUS_UNKNOWN): `GetProcessSchedulingPriorityClass`,
  `SetProcessSchedulingPriorityClass`, `SharedPrimaryLockNotification`,
  `SharedPrimaryUnLockNotification`.
- **2** devuelven `return 0` (STATUS_SUCCESS) **sin rellenar la estructura de
  salida**: `OpenAdapterFromGdiDisplayName` y `OpenAdapterFromHdc`. Esto es
  peor que un fallo: el llamante cree que fue bien y recibe un handle basura.
  Es el bug mas grave de esta area.
- **1** es correcto: `CheckExclusiveOwnership` devuelve `FALSE` porque no hay
  DWM con ownership exclusivo.

### 3.3 Los tres prototipos del usuario y su estado real

| Prototipo | Ruta | Que aporta | Estado |
| --- | --- | --- | --- |
| `ReactOS-NT6.0` | `/home/demox/ReactOS-NT6.0` | `drivers/wddm/dxgkrnl/` (366+109 lineas), servicio DXGKrnl en `hivesys.inf` | **nunca compilado**: es el unico arbol que incluye `drivers/wddm` y **no tiene directorio de build**. No hay ningun log de build en todo `/home/demox` que mencione dxgkrnl |
| `reactos-Wddm-Win32k-Branch` | `/home/demox/reactos-Wddm-Win32k-Branch` | `sdk/lib/drivers/rddm/displib/` (196 lineas), `dispmprt.h` (1828), `d3dkmddi.h` (2083) | **compila** (build del 2026-09-07, tras 12 errores en milcore swlib la noche anterior) pero **sin `drivers/wddm`**: su ISO no contiene DxgKrnl |
| `build-Wddm-Win32k` | `/home/demox/build-Wddm-Win32k` | build dir de la rama Branch (`CMAKE_HOME_DIRECTORY` lo confirma) | ISO del 2026-09-07, 0 artefactos dxgkrnl |

Relacion con `reactos-gaming`: los tres tienen **historial git disjunto** del
repo actual (`reactos-gaming` son 89483 commits desde "Initial revision";
`ReactOS-NT6.0` tiene su propia rama `NT6.0-real`). Lo que hay que portar son
ficheros sueltos, no historia.

Lo que **ya esta dentro** de `reactos-gaming` y no hay que portar: los 1294
ficheros de `win32ss/dwm/` (milcore/DWM), `wined3d`, `d3dukmdt.h`,
`d3dkmthk.h`, `ntddvdeo.h` y `sdk/include/reactos/drivers/directx/dxg.h`
(identicos en los tres arboles).

### 3.4 El hallazgo que condiciona el plan: las dos mitades no encajan

El prototipo `dxgkrnl` y el prototipo `displib` implementan **modelos de
integracion opuestos**:

| | Modelo `displib` (RDDM de upstream ReactOS) | Modelo `dxgkrnl` (prototipo) |
| --- | --- | --- |
| Quien carga a quien | el **miniport** carga dxgkrnl (`ZwLoadDriver`, `displib/Dxgk.c:97`) | **win32k** lo cargaria via la export `DxgkInitialize` (ruta `DxStartupDxgkInt`) |
| Punto de enganche | device `\Device\DxgKrnl` + `IOCTL_VIDEO_DDI_FUNC_REGISTER`, que devuelve el puntero `DpiInitialize` | global `g_MiniportInitData` |
| Lo tiene el prototipo | - | **No**: su FDO se crea con nombre `NULL` (`dxgkrnl.c:254-260`) y `DxgkDispatchDeviceControl` solo reenvia o devuelve `STATUS_INVALID_DEVICE_REQUEST` (`dxgkrnl.c:44-56`) |

Adoptamos el **modelo `displib`**: es el de upstream ReactOS, el IOCTL ya esta
definido, y es el coherente con que el driver de display sea quien engancha el
adaptador. `IOCTL_VIDEO_DDI_FUNC_REGISTER` es
`CTL_CODE(FILE_DEVICE_VIDEO, 0xF, METHOD_NEITHER, FILE_ANY_ACCESS)`
(`sdk/include/reactos/rddm/rddm_private.h:11`).

La reconciliacion son tres piezas, ninguna dificil:

1. Crear el device `\Device\DxgKrnl` en dxgkrnl, ademas del FDO del adaptador.
2. `DxgkDispatchDeviceControl` atiende `IOCTL_VIDEO_DDI_FUNC_REGISTER` y
   escribe en el buffer la direccion de `DpiInitialize`.
3. `DpiInitialize` es **el cuerpo que ya existe** en `DxgkInitialize`
   (`dxgkrnl.c:189-241`): ya valida la version del miniport y ya rellena
   `g_MiniportInitData`. Solo hay que exponerlo por puntero.

Bug a corregir de paso: `displib/Dxgk.c:82-84` usa **operador coma**
(`if (!DriverObject, !RegistryPath)`), asi que en realidad solo comprueba
`RegistryPath`.

---

## 4. Fases

Cada fase es un PR. El orden importa: cada una deja al arbol en un estado
verificable.

### Fase 4.1 — PR1 · Portar el esqueleto · HITO: compila y carga

**Objetivo**: que `dxgkrnl.sys` exista, compile y se pueda cargar. Es el hito
que convierte la afirmacion "dxgkrnl operativo display-only (no esqueleto)" del
commit `bbdd0ae3a22` en un hecho verificado.

Ficheros a portar:

| Fichero en `reactos-gaming` | Origen | Lineas | Accion |
| --- | --- | --- | --- |
| `drivers/wddm/CMakeLists.txt` | `ReactOS-NT6.0` | 1 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.c` | `ReactOS-NT6.0` | 366 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.h` | `ReactOS-NT6.0` | 30 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.spec` | `ReactOS-NT6.0` | 44 | nuevo |
| `drivers/wddm/dxgkrnl/dxgkrnl.rc` | `ReactOS-NT6.0` | 5 | nuevo |
| `drivers/wddm/dxgkrnl/CMakeLists.txt` | `ReactOS-NT6.0` | 30 | nuevo |
| `sdk/include/ddk/d3dkmddi.h` | Branch | 241 -> 2083 | **reemplazar, sin condiciones** (ver abajo) |
| `sdk/include/ddk/dispmprt.h` | Branch | 1828 | nuevo |
| `sdk/include/reactos/rddm/rddm_private.h` | Branch | 13 | nuevo |
| `sdk/lib/drivers/rddm/CMakeLists.txt` | Branch | 9 | nuevo |
| `sdk/lib/drivers/rddm/displib/CMakeLists.txt` | Branch | 10 | nuevo |
| `sdk/lib/drivers/rddm/displib/Dxgk.c` | Branch | 166 | nuevo, con la convencion de llamada corregida (ver abajo) |
| `drivers/CMakeLists.txt` | - | - | `+add_subdirectory(wddm)` |
| `sdk/lib/CMakeLists.txt` | - | - | `+add_subdirectory(drivers/rddm)` |
| `boot/bootdata/hivesys.inf` | `ReactOS-NT6.0:2241-2249` | 9 | servicio DXGKrnl, Start=3, grupo "Video Init" |
| `boot/bootdata/hivesys-dxgkrnl.inf` | - | 15 | **nuevo**: el servicio en un `.inf` aparte, solo en 0x600 |
| `modules/rostests/apitests/dxgkrnl/` | - | 3 | **nuevo**: test propio del PR, solo en 0x600 |

Riesgos que hay que atacar **en el primer build**, no "sobre la marcha":

- `d3dkmddi.h` de 241 a 2083 lineas: solo 4 ficheros lo incluyen
  (`win32ss/gdi/gdi32_vista/d3dkmt.c`, `win32ss/pch.h`,
  `drivers/wdm/audio/hdaudbus/driver.h`, `sdk/include/reactos/rddm/rxgkinterface.h`),
  pero `win32ss/pch.h` es el precompilado de todo win32k. La version larga
  redefine `DXGK_ALLOCATIONINFO` y afines, que **ya existen** en
  `sdk/include/psdk/d3dukmdt.h`: redefiniciones previsibles.
- `dispmprt.h` convive con el modelo de display actual (`videoprt.h`): revisar
  colision de simbolos.
- El prototipo **nunca se compiló**: el primer build puede sacar errores que su
  autor nunca vio. Tratar el PR1 como exploratorio, no como port mecanico.

**Lo que resulto al ejecutar el build** (todo verificado, no supuesto):

- **El riesgo de las redefiniciones era infundado**: los 241 lineas del
  `d3dkmddi.h` de `reactos-gaming` son un **subconjunto estricto** de los 2083
  de la rama Branch (un bloque de 297 lineas al principio y otro de 1545 al
  final). 0 redefiniciones, 0 simbolos en comun con `d3dukmdt.h`, `video.h`,
  `d3dkmthk.h` ni `rxgkinterface.h`. Por eso el header se sustituye **de forma
  incondicional**: el motivo de que el *driver* sea 0x600-only es el conjunto de
  exports, no el radio de impacto de la cabecera.
- `sdk/include/ddk/video.h` **si existe** (lo usa `dispmprt.h`), y
  `sdk/include/ddk/videoprt.h` **no**: el `videoprt.h` de ReactOS es privado
  (`win32ss/drivers/videoprt/videoprt.h`). Sin colision.
- `sdk/include/reactos/rddm/rxgkinterface.h` **ya existia** en `reactos-gaming`
  (upstream ReactOS) e incluye `<d3dkmddi.h>`. Usa `NTSTATUS` **sin `NTAPI`**
  en todos los callbacks de DxgKrnl: la convencion del arbol es **cdecl**.
- **`displib` nunca se compilo**, ni en la rama de origen: su directorio de
  objetos en `build-Wddm-Win32k` esta vacio. Es codigo sin compilar nunca.
- **Conflicto de convencion de llamada**: `dispmprt.h:1801-1806` declara
  `DxgkInitialize` **sin `NTAPI`** (cdecl) y `displib/Dxgk.c` la definia **con
  `NTAPI`** (stdcall): tipos incompatibles. Al enlazar, ademas, el `.spec`
  exportaba `DxgkInitialize@12` y el simbolo real era `DxgkInitialize` sin
  sufijo (`cannot export DxgkInitialize@12: symbol not defined`). El `.spec`
  declara `@ cdecl` y **se queda asi**; lo que hay que corregir es el `NTAPI`
  de las dos definiciones de `displib/Dxgk.c` y el del puntero local
  `DpiInitialize`.
- **`DPRINT` no imprime nada** con `#define NDEBUG`: `sdk/include/reactos/debug.h`
  compila `DPRINT` a nada y deja `DPRINT1` vivo. Todo el trazo del driver se
  ha pasado a `DPRINT1`, que si llega al log de serie.
- El `.spec` exporta 27 simbolos con `-version=0x600+`: 1 real
  (`DxgkInitialize`) y 26 stubs `@ stub`. Los stubs son exports con la firma
  correcta que devuelven `__wine_spec_unimplemented_stub`: **no son
  implementaciones**.
- **En el invitado el driver carga de verdad**: el servicio `DXGKrnl` llega a
  `SERVICE_RUNNING` y el log de serie muestra
  `(drivers/wddm/dxgkrnl/dxgkrnl.c:355) DxgKrnl: DriverEntry (operativo display-only, Start=3 manual, invoca miniport si hay)`.
  Para que eso ocurriera hizo falta resolver **dos trampas de instalacion**:
  - El `.sys` con `add_cd_file(... NO_CAB ...)` queda **suelto en el CD y no se
    instala**: el servicio fallaba con `ERROR_FILE_NOT_FOUND` (2) al arrancarlo.
    Sin `NO_CAB` va en el cabinet `reactos.cab` (directorio `3` =
    `system32\drivers`) y el instalador lo copia a `%WINDIR%\system32\drivers`.
  - Un apitest de ReactOS se registra con la macro **`START_TEST(nombre)`**
    (secciones `.test$A`/`.test$B<nombre>` del linker, ordenadas por
    `modules/rostests/test-section.lds`), no con un array manual: un test
    escrito a mano **compila, enlaza y no se encuentra nunca**
    (`Fatal: test 'X' does not exist.`).
  - Y un tercer detalle: un `.cmd` auxiliar con la suite **tampoco** se
    instala, asi que la suite se lanza desde `nt6regtest.cmd` (que si esta en
    el cab) **guardada por la existencia del ejecutable**.

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en `build-nt6-600` **y** en `build-nt6-502`.
2. El ISO 0x600 contiene `system32/drivers/dxgkrnl.sys`; el ISO 0x502 **no**.
3. Arranque: el serial log muestra `DxgKrnl: DriverEntry`, **sin bugcheck**, y
   el servicio `DXGKrnl` queda en `RUNNING` (verificado con la API del SCM,
   `StartServiceW` + `QueryServiceStatusEx`, desde
   `modules/rostests/apitests/dxgkrnl/`).
   - **Correccion respecto al plan original**: la linea `DxgkInitialize
     Version=...` **no puede aparecer en la 4.1**. `DxgkInitialize` solo la
     llama un miniport, a traves del IOCTL `IOCTL_VIDEO_DDI_FUNC_REGISTER`, y
     el miniport no existe hasta la 4.3. `DriverEntry` no la llama. Esa traza
     pasa a ser criterio de la **4.3**.
4. `smoke.py --profile session` devuelve `passed: true`.
5. Regresion 0x600-nt6: **70 suites** (69 + la nueva `StartDxgKrnl`),
   **>= 7964 tests**, **<= 28 fallos**, `missing=[]`, `crashed=[]`. La suite
   nueva solo se lanza en los builds con el driver, de modo que la linea base de
   0x502 sigue siendo **69 suites**. Los 28 fallos son los 27 de antes mas el
   de `ServiceNetwork`, que es inestable (el socket del servicio se publica
   tarde: `Our socket wasn't found!`, 7 tests menos y 1 fallo mas). La aritmetica
   cuadra: 7966 − 7 + 5 = 7964 y 27 + 1 = 28. **Verificado** el 2026-10-25.
   - **Aviso (2026-10-25)**: la primera vez que se lanzo la corrida completa con
     el driver dentro del cabinet, el SCM de ReactOS se caia: una carrera al
     liberar la imagen de un servicio compartido (`SERVICE_IMAGE.dwImageRunCount`
     se decrementaba dos veces: al parar el servicio y otra vez al borrar su
     registro) dejaba punteros colgantes y el heap de RTL lo detectaba
     (`heap.c:440,448,507`), con un AV posterior en el work item del SCM
     (`workitem.c:230`) que colgaba la corrida. **Es un bug pre-existente del
     SCM de ReactOS, no del driver**, y **ya esta corregido** en un commit
     propio (`[NT6] Corrige el use-after-free de la imagen de servicio en el
     SCM`): diagnostico, mecanismo y arreglo en `HANDOFF-AI.md` seccion 4.5.
     La linea base de 0x502 (69 suites) y el smoke de 0x600 no se ven afectados.
     **Verificado despues del arreglo**: dos regresiones completas 0x600
     consecutivas y limpias (70 suites, 7964 tests, 28 y 27 fallos,
     `missing=[]`, `crashed=[]`), sin assert del heap y sin deadlock del
     `ControlServiceCriticalSection`. El numero de fallos baila entre 27 y 28
     por la inestabilidad conocida de `ServiceNetwork`. Con el mismo binario:
     regresion 0x502 **69 suites, 7780 tests, 27 fallos**, `missing=[]`,
     `crashed=[]`, y smoke de 0x600 `passed: true`.

### Fase 4.2 — PR2 · dxgkrnl sirve el contrato de displib

Las tres piezas de la seccion 3.4, mas la correccion del operador coma en
`displib/Dxgk.c:82-84`.

**Criterios**: un test que haga el handshake completo (cargar, abrir
`\Device\DxgKrnl`, IOCTL) y verifique que devuelve un puntero ejecutable y que
llamarlo registra el miniport en `g_MiniportInitData`.

**Lo que resulto al ejecutarlo** (verificado, no supuesto):

- **El device de control se crea en `DriverEntry`**, no en `AddDevice`: el
  miniport lo necesita **antes** de que exista ningun adaptador (`\Device\
  DxgKrnl` + el enlace simbolico `\DosDevices\DxgKrnl` para el acceso de
  usuario). El FDO del adaptador sigue siendo lo que crea `DxgkAddDevice`,
  con nombre `NULL` como estaba. El unload borra el enlace y el device.
- **`DpiInitialize` es el cuerpo que ya existia** en `DxgkInitialize`
  (`dxgkrnl.c:236-287`): se extrajo tal cual a una funcion estatica y
  `DxgkInitialize` (el export) la llama. El puntero que devuelve el IOCTL es
  la direccion de `DpiInitialize`, con la **convencion cdecl** que declara
  `displib` (`NTSTATUS (*DpiInitialize)(PDRIVER_OBJECT, PUNICODE_STRING,
  PDRIVER_INITIALIZATION_DATA)`), no `NTAPI`.
- **El IOCTL es `METHOD_NEITHER`**, asi que el buffer es un puntero crudo: el
  driver lo escribe tal cual si el solicitante es de kernel (el miniport lo
  es) y lo sondea con `ProbeForWrite` si el solicitante es de usuario. El
  dispatch se registra **tambien** en `IRP_MJ_INTERNAL_DEVICE_CONTROL`, que es
  lo que construye `displib` (`IoBuildDeviceIoControlRequest(..., TRUE, ...)`
  es una llamada interna, no de usuario).
- **La version del miniport se valida con una sola comparacion**: el codigo
  anterior era `Version < DXGKDDI_INTERFACE_VERSION_VISTA && Version < 0x1052`,
  que es la misma prueba dos veces (`DXGKDDI_INTERFACE_VERSION_VISTA` es
  `0x1052`). Ahora es `Version < DXGKDDI_INTERFACE_VERSION_VISTA`.
- **El operador coma de `displib/Dxgk.c`** (`if (!DriverObject, !RegistryPath)`)
  era un bug: solo comprobaba `RegistryPath`. Ahora es `||`.
- **El test es un kmtest de kernel** (`modules/rostests/kmtests/dxgkrnl/`),
  porque el puntero que devuelve el IOCTL es una **direccion de kernel** que
  el modo de usuario no puede llamar. El driver de test hace el handshake
  entero: carga `DXGKrnl` con `ZwLoadDriver` (tolerando
  `STATUS_IMAGE_ALREADY_LOADED`), abre `\Device\DxgKrnl` con
  `IoGetDeviceObjectPointer`, pide el puntero por el IOCTL (por
  `IRP_MJ_DEVICE_CONTROL` y por `IRP_MJ_INTERNAL_DEVICE_CONTROL`) y lo llama.
- **Como se verifica que el miniport quedo registrado en
  `g_MiniportInitData`**: la copia es interna de `dxgkrnl.sys`, asi que no se
  puede leer desde fuera. La prueba es su **efecto observable**: tras la
  llamada, `dxgkrnl` invoca `DxgkDdiAddDevice` del miniport, y el stub del
  test cuenta la llamada. Para provocarlo sin un adaptador de display real,
  el test crea un PDO de mentira (sin `DO_DEVICE_INITIALIZING`, para que el
  attach falle sin riesgo) y llama al `AddDevice` que `DpiInitialize` instalo
  en su `DriverObject`. Los devices que aparecen (el FDO de `dxgkrnl` y el
  PDO de mentira) se borran al final.
- El test **restaura** el `DriverObject` que `DpiInitialize` secuestra
  (`AddDevice`, `DriverUnload`), porque el miniport de verdad es quien debe
  seguir siendo el dueno de su driver object.

**Criterios de aceptacion (hito)**:

1. `ninja` termina sin errores en las cuatro configuraciones.
2. Corrida dirigida: **2 suites, 24 tests, 0 fallos** (`StartDxgKrnl` 5 tests y
   `DxgKrnlHandshake` 19 tests, 0 fallos en las dos). El log de serie muestra
   el handshake entero: `device \Device\DxgKrnl creado`, dos veces
   `IOCTL_VIDEO_DDI_FUNC_REGISTER -> DpiInitialize=...`, el rechazo de la
   version `0x1000`, el rechazo del miniport sin `AddDevice`, el
   `DpiInitialize` con `Version=0x1052`, el `attach fallo` previsto y la
   llamada al `DxgkDdiAddDevice` del miniport (`ctx=D0D0D0D0`).
3. Regresion 0x600: **71 suites** (70 + la nueva), **>= 7983 tests**,
   **<= 28 fallos**, `missing=[]`, `crashed=[]`. La linea base de 0x502 sigue
   siendo **69 suites**: el test se lanza con la guarda
   `if exist "%WINDIR%\system32\drivers\dxgkrnl.sys"`, que en 0x502 no se
   cumple.
4. Smoke 0x600: `passed: true`.

**Lo que queda fuera de esta fase** (con honestidad): `displib` sigue sin
enlazarse con nadie. Su camino de `ZwLoadDriver` exige que `dxgkrnl` **no**
este cargado, asi que el test hace el handshake a mano en vez de llamar a
`displib::DxgkInitialize`; el miniport real de la 4.3 es quien hara ese
llamado. En la 4.2 tampoco hay adaptador de display, asi que el FDO de
`dxgkrnl` se queda sin lower y el `DxgkDdiStartDevice` del miniport no llega
a invoked (el stub solo cubre `AddDevice`).

### Fase 4.3 — PR3 · El miniport RDDM display-only

La pieza que falta en los tres arboles: **no existe ningun driver de display
que use RDDM**. `drivers/video` no existe en ningun arbol; los drivers de
display de ReactOS viven en `win32ss/drivers/displays/` (`vga`, `vga_new`) y
los miniports en `win32ss/drivers/miniport/`.

Ubicacion nueva: **`win32ss/drivers/displays/wddm_dod/`**, modelado sobre
`vga_new` mas `displib`.

- Entra por `DxgkInitializeDisplayOnlyDriver` (ruta KMDOD,
  `displib/Dxgk.c:156-164`), que exige
  `DXGKDDI_INTERFACE_VERSION >= DXGKDDI_INTERFACE_VERSION_WIN8`.
- Juego minimo de DDI: `DxgkDdiAddDevice`, `DxgkDdiStartDevice`,
  `DxgkDdiStopDevice`, `DxgkDdiRemoveDevice`, `DxgkDdiQueryAdapterInfo`,
  `DxgkDdiQueryDisplayConfig`, `DxgkDdiSetVidPnSourceOwner`,
  `DxgkDdiCommitVidPn`, `DxgkDdiWaitForVerticalBlankEvent`.
- Display-only: un VidPn source y un VidPn target, modo 1x1 o el del
  framebuffer existente.
- Registro en `hivesys.inf` (Start=3, grupo "Video Init").

**Criterios**: `sc start` del miniport -> se registra con dxgkrnl via el IOCTL
-> dxgkrnl invoca `DxgkDdiAddDevice` y `DxgkDdiStartDevice` -> aparecen en el
serial log las trazas de **ambas** mitades.

**Costura a resolver explicitamente**: el PnP del driver de display de ReactOS
es el de `videoprt`, no el de DxgKrnl. Hay que decidir como se enlaza el
miniport con el PDO de display y como conviven los dos caminos de
presentacion.

### Fase 4.4 — PR4 · win32k engancha a dxgkrnl (CORE-20027)

`DxStartupDxgkInt()` (`win32ss/gdi/ntgdi/d3dkmt.c:25-32`) deja de ser un stub
vacio: abrir `\Device\DxgKrnl`, hacer el IOCTL, obtener la interfaz. El
TODO original dice exactamente eso: "Let DxgKrnl know it's time to start all
adapters, and obtain the win32k<->dxgkrnl interface via an IOCTRL".

**Criterios**: `NtGdiDdDDIOpenAdapterFromHdc` deja de ser un stub y devuelve un
adaptador real; el resto de las 57 syscalls tienen ya un proveedor al que
preguntar.

### Fase 4.5 — PR5 · E4.1 + E4.2: contrato honesto y emulacion completa

Esta fase es la que hace que **los juegos funcionen**, y no necesita dxgkrnl.

- **E4.1 (contrato)**: los 4 `return 1` pasan a `STATUS_PROCEDURE_NOT_FOUND`;
  los 2 `return 0` sin rellenar la struct se corrigen (el bug del handle
  basura en `OpenAdapterFromHdc` y `OpenAdapterFromGdiDisplayName`); el resto
  queda coherente.
- **E4.2 (emulacion)**: las 52 exports user-mode sin emulacion pasan a
  emulacion coherente con el patron `D3DKMTEmu*` ya existente, o a
  `STATUS_NOT_SUPPORTED` explicito cuando la API exija estado real de GPU.
  **Decision a tomar aqui con los datos de 4.3 y 4.4**: para el subconjunto
  display-only puede delegarse en dxgkrnl en vez de emularse.
- **Test**: extender `modules/rostests/apitests/win32u/win32u_vista/` para
  recorrer las 57 syscalls y comprobar que el status es coherente y que
  ninguna estructura de salida queda sin rellenar.

**Criterios**: la suite `win32u_vista` pasa de 0 a N checks reales; la
regresion 0x600-nt6 no empeora; DXGI/D3D11/D3D12 enumeran un adaptador.

### Fase 4.6 · Documentacion del camino a WDDM completo

Ver `WDDM-ROADMAP.md` en este mismo directorio.

---

## 5. Puertas de verificacion (obligatorias en cada PR)

1. Las cuatro configuraciones compilan. Recordar: los fallos de enlace de la
   variante 0x600 **solo** aparecen con `DLL_EXPORT_VERSION=0x600`, asi que
   compilar 0x502 no prueba que compile 0x600.
2. `python3 tools/nt6/smoke.py --iso <iso> --profile session --timeout 180
   --json-out <json>` -> `passed: true`.
3. Regresion sobre el sistema instalado:
   `python3 tools/nt6/regtest.py --iso <iso> --two-stages --timeout 1200
   --json <json> --serial-log <log> --work-dir <dir>` -> 70 suites,
   >= 7964 tests, <= 28 fallos, `missing=[]`, `crashed=[]`.
   Referencia de linea base: `regtest-baseline.json`, clave
   `0x600-nt6-instalado`.
   - La variante 0x502 tiene su propia linea base: **69 suites, >= 7780 tests,
     <= 27 fallos**, `missing=[]`, `crashed=[]`.
   - Si la regresion se cuelga, el arnes la corta a los 300 s sin crecer el log
     (`STALL_TIMEOUT`) y la reporta como `finished=False` con la suite que
     faltaba en `sin resumen`: eso es un **cuelgue real**, no un timeout.
4. El test propio del PR.
5. `git status` y `git diff` revisados antes de commitear; stagear solo lo
   intencionado.

---

## 6. Estrategia de agentes

El limite de contexto del modelo (~250k) hace que los agentes que heredan un
contexto grande fallen con `Bad Request: Invalid request`. Reglas:

- **Un agente por PR, en serie.** Nunca dos agentes en vuelo.
- El brief es **autocontenido**: rutas y numeros de linea exactos, el
  objetivo, los criterios de aceptacion y **un techo de lectura explicito**
  ("no leas mas de estos ficheros").
- Perfiles: `architect` para la fase 4.2 (la reconciliacion de los dos
  modelos), `cpp-reviewer` para el C de drivers (memoria y contrato del
  IOCTL), `security-reviewer` para la fase 4.2 (el IOCTL es un limite
  kernel/user), `tdd-guide` para el test del handshake.
- En el brief, prohibido: inventar APIs WDDM que no esten en las cabeceras
  portadas, y escribir documentacion.
- **La sesion principal re-verifica siempre**: ningun diff de agente se acepta
  sin recompilar y sin re-ejecutar las puertas de la seccion 5.

---

## 7. Riesgos transversales

| Riesgo | Mitigacion |
| --- | --- |
| `d3dkmddi.h` entra por el PCH de todo win32k | Regresion completa obligatoria en cada PR, no solo en el final |
| El prototipo nunca se compilo | El PR1 se trata como exploratorio; se espera que salgan errores |
| Colision de `dispmprt.h` con `videoprt.h` | Revisar en el primer build; si choca, aislar por versionado |
| Los 52 exports muertos los detecta una app, no un test | Test propio en la fase 4.5 que recorra las 57 syscalls |
| El PnP de display de ReactOS y el de DxgKrnl son distintos | Costura a resolver explicitamente en la fase 4.3, no se improvisa |
| `ntoskrnl/io/iomgr/rwverify.c` sigue untracked | No tocarlo, no commitearlo. Es debris de una sesion anterior |

---

## 8. Documentos relacionados

- `MATRIZ-SOPORTE.md` — estado por area y desviaciones (D1..D15)
- `BASELINE-TESTS.md` — linea base de la regresion
- `REGTEST.md` — como se ejecuta el arnes
- `regtest-baseline.json` — baseline machine-readable
- `WDDM-ROADMAP.md` — camino a WDDM completo con GPU
- `HANDOFF-AI.md` — prompt de traspaso para sesiones con otro modelo
- `/home/demox/PLAN_INTEGRACION_NT5.2_TO_NT6.0.md` — plan maestro
