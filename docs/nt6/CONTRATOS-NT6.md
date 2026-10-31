# Catalogo de contratos NT 5.2 -> NT 6.0

Diferencias verificadas en el arbol fuente. `NTDDI_VERSION < NTDDI_VISTA`
mantiene la ruta NT 5.2; `NTDDI_VERSION >= NTDDI_VISTA` selecciona la ruta
NT 6.0. Los contratos no se activan globalmente: `NT6_CONTRACTS=ON` y
`nt6_enable_contracts()` los habilitan por directorio/componente.

| ID | Contrato | NT 5.2 | NT 6.0 | Fuente | Verificacion |
| --- | --- | --- | --- | --- | --- |
| C1 | Version de producto | 5.2.3790.3959 | 6.0.6002.18005 | `sdk/include/psdk/ntverp.h:16` | resource + serial (S1.2) |
| C2 | `OB_OPEN_METHOD` | 5 argumentos, sin `AccessMode` | 6 argumentos, con `AccessMode` | `sdk/include/ndk/obtypes.h:178` | `nt6_contract_probe` |
| C3 | `PEB` campo 0x50 | `ReadOnlySharedMemoryHeap` | `HotpatchInformation` | `sdk/include/ndk/peb_teb.h:119` | `nt6_contract_probe` |
| C4 | `TEB` flags de debug | `InDbgPrint`, `HasFiberData` (BOOLEAN) | `DbgInDebugPrint`, `DbgHasFiberData` (bits) | `sdk/include/ndk/peb_teb.h:366`, `:447` | `nt6_contract_probe` |
| C5 | `KTHREAD` Vista | `Iopl`, sin `CycleTime`/`QuantumTarget` | `OtherPlatformFill`, `CycleTime` 0x10, `QuantumTarget` 0x20 | `sdk/include/ndk/ketypes.h:1699` | `winvista_x86.c` |
| C6 | `KUSER_SHARED_DATA` Vista | `TraceLogging` | `SharedDataFlags`, version en 0x26C/0x270 | `sdk/include/ndk/ketypes.h:648` | `winvista_x86.c` |
| C7 | `KPROCESS` base de paginas | `DirectoryTableBase[2]` | `DirectoryTableBase` + `Unused0` | `sdk/include/ndk/ketypes.h:2243` | union en el NDK, probe |
| C8 | `KDPC_DATA` lista | `LIST_ENTRY DpcListHead` | `KDPC_LIST DpcList` | `sdk/include/ndk/ketypes.h:1000` | probe |
| C9 | `ETHREAD`/`EPROCESS` Vista | layout NT 5.2 | `KeyedWaitSemaphore`, `RateControlApc`, `SpareUlong0`, `AlpcWaitSemaphore`; el tiempo de ciclo en `KTHREAD`/`KPROCESS` | `sdk/include/ndk/pstypes.h:1211` | union en el NDK, kmtest `PsProcessLayout` |
| C10 | `OBJECT_TYPE_INITIALIZER` | 0x4C, callbacks 0x2C-0x48 (x86) | mismos offsets, +`ObjectTypeFlags`/`ObjectTypeCode`; SP1 anade `RetainAccess` (0x50) | `sdk/include/ndk/obtypes.h:374` | probe ABI |
| C11 | Syscalls NT 6.0 | 297 syscalls | 22 adiciones (ALPC, keyed events, etc.) | `ntoskrnl/include/sysfuncs.h:301` | `tools/nt6/inventory.py` |
| C12 | `NtDrawText` | presente en `sysfuncs.h` | - | `ntoskrnl/include/sysfuncs.h:73` | `tools/nt6/inventory.py` |
| C13 | Version del loader | freeldr reporta 5.2 | freeldr reporta la version del kernel | `boot/freeldr/freeldr/ntldr/winldr.c:79` | arranque (S1.2) |
| C14 | Version lie del KSE | sin mecanismo (el motor no aplica exports) | el driver exento ve 5.2 aunque el sistema sea 6.0 | `ntoskrnl/kse/versionlie.c` | kmtest `PsGetVersion` |

## Notas por contrato

### C1 — Version de producto

`ntverp.h` sigue reportando 5.2.3790 por defecto. La variante
`NT6_PRODUCT_VERSION=ON` reporta 6.0.6002 sin cambiar `_WIN32_WINNT` ni los
contratos de las APIs.

**El shim KSE "versionlie" no protege al driver NVIDIA en este arbol.**
`ntoskrnl/kse/versionlie.c` sigue apuntando a `g_Win2k3SP2`, pero el motor KSE
de este arbol no instala los hooks de exportacion: `KsepGetShimForDriver()`
devuelve `STATUS_NOT_IMPLEMENTED` (`ntoskrnl/kse/kse.c:78`) y
`KsepGetShimCallbacksForDriver()` solo atiende `KseCollectionCallback`, no
`KseCollectionNtExport` (`kse.c:115`). Es decir, el shim se registra pero no
reescribe nada.

Consecuencia: en la variante NT 6.0 todo el sistema (modo usuario via
`Peb->OSMajorVersion`, modo kernel via `PsGetVersion`/`RtlGetVersion` y
`SharedUserData->NtMajorVersion`) reporta 6.0.6002, **tambien el driver
NVIDIA**. La variante NT 6.0 es un experimento y no debe desplegarse sobre el
target de gaming: la base 0x502 sigue siendo la del driver GT710/Halo.

A diferencia del arbol de referencia (`ReactOS-NT6.0/sdk/include/psdk/ntverp.h`,
que deriva la version de `NTDDI_VERSION >= NTDDI_VISTA`), aqui la version de
producto no se deriva del contrato de APIs. Motivo: en este arbol hay
componentes que compilan con `_WIN32_WINNT=0x600` en su propio directorio
(`kernelbase`, `mfplat`, `apphelp`, ...), y atarlos a `NTDDI_VERSION` haria que
la base 0x502 reportase versiones mezcladas sin cambiar el contrato global.
La version de producto y el contrato de APIs quedan separados y se activan por
opciones distintas.

### C2 — Object open callback

Windows Vista **anade** `KPROCESSOR_MODE AccessMode` a `OB_OPEN_METHOD`; NT 5.1
y 5.2 no lo tienen. El arbol de ReactOS implementa la forma Vista: el header
NDK declara 6 argumentos y el kernel los pasa en `ntoskrnl/ob/obhandle.c:1011`
y `:1241` (`ProbeMode`/`AccessMode`).

Consecuencia: ReactOS no implementa hoy la forma NT 5.2 de ese callback. Las
formas NT 5.2 estan expresadas en el kmtest del arbol
(`modules/rostests/kmtests/ntos_ob/ObTypes.hpp`: `OB_OPEN_METHOD_WS03` con 5
argumentos y `GrantedAccess` por valor, `OB_SECURITY_METHOD_WS03` con 8
argumentos) y el probe las replica como `NT6_OB_OPEN_METHOD_WS03` y
`NT6_OB_SECURITY_METHOD_WS03`. Adoptar la forma WS03 en el kernel es trabajo
de Etapa 5/6: cambiaria el contrato para los drivers que registren un
`OpenProcedure` y no se hace en Etapa 1.

El probe comprueba que la forma implementada es la Vista (una funcion de 6
argumentos es asignable a `OB_OPEN_METHOD` y una de 9 a `OB_SECURITY_METHOD`) y
replica localmente las formas WS03 de `ObTypes.hpp` como referencia para la
migracion del kernel.

### C10 — OBJECT_TYPE_INITIALIZER

En x86, el layout de ReactOS (0x4C, callbacks desde 0x2C) **coincide con el de
Windows NT 5.2**. La diferencia con Vista esta en la cabecera de la
estructura: Vista sustituye los bytes sueltos de flags por un union
`ObjectTypeFlags` y anade `ObjectTypeCode` en 0x04, lo que desplaza
`InvalidAttributes`, `GenericMapping` y `ValidAccessMask`; los callbacks se
quedan en los mismos offsets. Vista SP1 anade `RetainAccess` en 0x20 y ahi si
se desplazan los callbacks (la estructura pasa a 0x50).

Los tres layouts quedan expresados en el NDK como `OBJECT_TYPE_INITIALIZER`
(el activo, forma 5.2), `OBJECT_TYPE_INITIALIZER_VISTA` y
`OBJECT_TYPE_INITIALIZER_VISTASP1`, con las aserciones de offset y tamano en
el probe.

**Aviso sobre la referencia del kmtest**: los comentarios de
`modules/rostests/kmtests/ntos_ob/ObTypes.hpp` describen el layout **x64**
(los punteros ocupan 8 bytes y los callbacks van de 0x30 a 0x68 con saltos de
8). Sus structs se renombraron a `KMT_OBJECT_TYPE_INITIALIZER_*` para que no
choquen con los typedef del NDK, que son la fuente canonica y son x86.

### C13 — Version del loader

`ntoskrnl/ex/init.c:781` rechaza un loader cuya version principal no coincida
con la del kernel. freeldr reportaba 5.2 fijo, de modo que un kernel 6.0
bugcheaba con `MISMATCHED_HAL`. `WinLdrSetExtensionVersion()` hace que el
loader reporte la version de producto del kernel. La migracion completa del
loader (paths VISTA en vez de WS03) sigue siendo Etapa 5/6.

### C3/C4 — PEB y TEB

`HotpatchInformation` sustituye a `ReadOnlySharedMemoryHeap` en el mismo
offset (0x50 en x86). Los flags de debug pasan de campos BOOLEAN a bits de
`SameTebFlags`. El probe compila acceso a los campos Vista; no declara
compatibilidad con los nombres NT 5.2.

### C5/C6 — KTHREAD y KUSER_SHARED_DATA

`winvista_x86.c` ya valida offsets exactos de `KTHREAD` y
`KUSER_SHARED_DATA` contra el layout Vista x86. El probe agrega la version en
0x26C/0x270. No se modifican los offsets existentes.

### C7/C8 — KPROCESS y KDPC_DATA

El layout Vista es compatible en tamano con la ruta ReactOS, pero ReactOS usa
`DirectoryTableBase[2]` y `LIST_ENTRY` en el kernel. Antes de activar NT 6.0
en `ntoskrnl` hacen falta overlays como los del arbol de referencia
(`ReactOS-NT6.0/sdk/include/ndk/ketypes.h`), no un simple cambio de rama.

### C7/C8/C9 — Estructuras del kernel

Los campos Vista (`KeyedWaitSemaphore`, `RateControlApc`, `SpareUlong0`,
`AlpcWaitSemaphore`) existen bajo `NTDDI_LONGHORN`. Lo que se ha hecho en esta
fase es **unificar lo unificable y fijar lo que se aparta**:

Uniones en el NDK (mismo tamano que antes, los dos nombres disponibles):

- `KTHREAD`: `OtherPlatformFill` (Vista) y `Iopl` (ReactOS) en el mismo byte.
- `KPROCESS`: `DirectoryTableBase` (Vista), `Unused0` (Vista) y
  `DirectoryTableBaseArray[2]` (ReactOS, lo usa el gestor de memoria ARM3
  para la tabla de paginas del hiperespacio) en el mismo slot de 8 bytes.
- `ETHREAD`: `SpareUlong0` (Vista) y `GrantedAccess` (ReactOS).
- `EPROCESS`: `ExceptionPort` junto a `ExceptionPortData`/`Value`/`State`, y
  `RotateInProgress` (ReactOS) junto a `HyperSpaceLock`.

El layout NT 6.0 de los dos objetos **ya es exacto** (E6.13): el tiempo de
ciclo vive en el `KTHREAD` y en el `KPROCESS`, como en Windows, y el hack que
ReactOS tenia en el `ETHREAD` y en el `EPROCESS` desaparece.

| Estructura | ReactOS (path NT 6.0) | Windows NT 6.0 | Motivo |
| --- | --- | --- | --- |
| `ETHREAD` | 0x2A0 | 0x2A0 | sin desviacion: el tiempo de ciclo esta en el `KTHREAD` (0x10 y 0x18) |
| `EPROCESS` | 0x270 | 0x270 | sin desviacion: el tiempo de ciclo esta en el `KPROCESS` (0x78) |

Los offsets que el contrato fija (los comprueba la suite propia
`PsProcessLayout`, kmtest, en la regresion 0x600):

| Miembro | Offset |
| --- | --- |
| `KTHREAD.CycleTime` | 0x10 |
| `KTHREAD.HighCycleTime` | 0x18 |
| `KPROCESS.CycleTime` | 0x78 |
| `ETHREAD.KeyedWaitSemaphore` | 0x214 |
| `ETHREAD.ImpersonationInfo` | 0x228 |
| `ETHREAD.RateControlApc` | 0x23C |
| `ETHREAD.SpareUlong0` y `ETHREAD.GrantedAccess` | 0x25C |
| `ETHREAD.AlpcWaitSemaphore` | 0x280 |
| `ETHREAD.ThreadName` | 0x298 |
| `EPROCESS.ExceptionPort` | 0xE8 |
| `EPROCESS.RotateInProgress` y `EPROCESS.HyperSpaceLock` | 0xFC |
| `EPROCESS.Cookie` | 0x268 |

Lo que queda fuera del contrato NT 6.0 es el **kernel**, que se compila con el
nivel de NDK de 5.2 (`-DNTDDI_VERSION=0x05020400`) y por tanto sigue con el
juego de miembros de 5.2 en el `ETHREAD` (0x290) y el `EPROCESS` (0x280), con
el tiempo de ciclo al final del `KTHREAD` (D64 y D65 de
`docs/nt6/MATRIZ-SOPORTE.md`). Migrar el kernel al juego de miembros de Vista
es otra rebanada.

### C11/C12 — Syscalls

`sysfuncs.h` contiene 297 entradas NT 5.2 y 22 adiciones NT 6.0.
`sysfuncs.lst` lista 296 y omite `NtDrawText`; el inventario lo reporta. La
tabla activa es `sysfuncs.h`; `ntdll_nt6.S` salta las NT 5.2 para asignar los
IDs NT 6.0.

### C2 (cont.) — Object security callback

La firma Vista tiene 9 argumentos y la NT 5.2 tiene 8. ReactOS implementa la
de 9 (`OB_SECURITY_METHOD`), y la de 8 queda de referencia en el kmtest
(`OB_SECURITY_METHOD_WS03`) y en el probe. El arbol de referencia corrige las
llamadas de `ObpDeleteObject` y `NtQueryObject` (`ReactOS-NT6.0` commit
`5c01b03`); en este arbol las llamadas ya pasan los 9 argumentos, y quedara
por verificar al compilar `ntoskrnl` con contratos NT 6.0.

## Verificacion

```sh
python3 tools/nt6/inventory.py --graph <build>/dependencies.graphml
ninja -C <build-contracts> nt6_contract_probe
ninja -C <build-0x502> ndk_tests
ninja -C <build-0x600> ndk_tests
```

El probe `sdk/include/ndk/tests/nt6/nt6_contracts_x86.c` solo se construye con
`-DNT6_CONTRACTS=ON` y compila con `_WIN32_WINNT=0x600` en su directorio.
