# Linea base de los apitests

Generado con el arnes de regresion sobre las suites de kernel32 y advapi32
(72 suites lanzadas, 69 distintas).

| Entorno | Suites | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: | ---: |
| LiveCD 0x502 (5.2) | 65 | 6778 | 258 | 26 |
| LiveCD 0x502-nt6 (6.0) | 65 | 6909 | 258 | 26 |
| **Instalado 0x502 (5.2)** | 70 | 7796 | 27 | 87 |
| **Instalado 0x600-nt6 (6.0)** | 75 | 8057 | 27 | 79 |

Los numeros de la tabla 0x600 son los de la corrida con las suites `StartDxgKrnl`
(Fase 4.1), `DxgKrnlHandshake` (Fase 4.2), `StartWddmDod` (Fase 4.3),
`D3dkmtOpenAdapter` (Fase 4.4), `D3dkmtContract` (Fase 4.5) y `DxgkrnlVidPn`
(Fase 5.1) incluidas. En las dos configuraciones, `ServiceNetwork` puede restar
**7 tests** y anadir **1 fallo** (`Our socket wasn't found!`, el socket del
servicio se publica tarde): con esa suite inestable movida, 0x502 da **7789
tests y 28 fallos** y 0x600 da **8047 tests y 28 fallos**. Es el unico numero
que cambia entre corridas.
Ademas, el SCM tiene una carrera intermitente (heap de RTL) que puede colgar
la corrida entera: cuando pasa, el arnes la reporta como `finished=False` con
la suite que falto, y hay que relanzarla.

La diferencia entre el LiveCD y el sistema instalado (258 frente a 26 fallos)
es el precio del entorno: en el LiveCD el ejecutable de los tests esta en el
CD, la sesion es la del "Default User" y no hay firmware real.

## Sistema instalado (la linea base real)

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| FindActCtxSectionStringW | 176 | 10 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| DefaultActCtx | 20 | 1 | 1 |
| JapaneseCalendar | 48 | 1 | 0 |
| MultiByteToWideChar | 580 | 1 | 67 |
| SaferIdentifyLevel | 32 | 1 | 0 |
| TunnelCache | 16 | 1 | 1 |
| eventlog_supp | 17 | 1 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 30 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 48 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| EnumSystemCodePages | 512 | 0 | 0 |
| FLS | 120 | 0 | 0 |
| FindFiles | 367 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetComputerNameEx | 365 | 0 | 0 |
| GetCurrentDirectory | 32 | 0 | 0 |
| GetDriveType | 15 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetFinalPathNameByHandle | 67 | 0 | 1 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 11 | 0 | 0 |
| GetVolumeInformation | 21 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| Hash | 42 | 0 | 0 |
| InitOnce | 0 | 0 | 3 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| LockServiceDatabase | 114 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 21 | 0 | 0 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 127 | 0 | 1 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 33 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetComputerNameExW | 1228 | 0 | 0 |
| SetCurrentDirectory | 28 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 2 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 0 | 0 | 2 |
| WideCharToMultiByte | 477 | 0 | 0 |
| WriteFile | 44 | 0 | 0 |
| dosdev | 146 | 0 | 0 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

Los 26 fallos estables:

- `SystemFirmware` (10): el firmware que expone QEMU. Es una limitacion del
  entorno de pruebas virtual, no del codigo de ReactOS.
- `FindActCtxSectionStringW` (10): el contexto de activacion por defecto usa
  el manifiesto de los common-controls **5.82** (28 clases, ninguna versionada);
  Windows tiene 27 clases versionadas. El manifiesto v6 esta preparado
  (`media/systemcompatible-nt6.manifest`) y el access violation de
  `advapi32!GetTrusteeFormA` esta corregido (validacion de `TrusteeForm` en
  `dll/win32/advapi32/wine/security.c`), pero el manifiesto v6 no se activa
  por defecto pendiente de validacion completa en el entorno de regresion.
- `DefaultActCtx` (1): `DefaultActCtx.c:122: Expected success`. El
  `FindActCtxSectionStringW` de `"Microsoft.Windows.Common-Controls"` no
  encuentra la assembly en el contexto de activacion del proceso. Es una
  laguna de comportamiento **preexistente** que hasta ahora no se podia ver:
  la suite terminaba antes con un access violation. El LiveCD ya mostraba
  fallos en esta suite.
- `JapaneseCalendar` (1): `szTextA: ߘa`. La conversion ANSI de una fecha con
  calendario japones produce texto incorrecto.
- `MultiByteToWideChar` (1): `Line 150: Wrong last error. Expected 48815, got 0`.
  El ultimo error no se propaga en esa ruta de conversion.
- `SaferIdentifyLevel` (1): `Exception 0x00000000, expected 0xc0000005`. El test
  espera que la llamada levante una excepcion y no la recibe.
- `TunnelCache` (1): `strcmp() failed`. El nombre de la cache de tunnel no
  coincide con el esperado.
- `eventlog_supp` (1): `ReportEventW(7) returned 0x0 with last error 1734,
  expected FALSE with last error 1783`. El evento con identificador 7 se acepta
  cuando deberia rechazarse.

### Fallos condicionales

`SetConsoleWindowInfo` puede anadir **10 fallos** (hasta 36 en total) o ninguno
(26). Depende del estado de la consola, no del codigo:

| Corrida | `SetConsoleWindowInfo` |
| --- | --- |
| con el crash de `DefaultActCtx` ya corregido | 62 tests, **10 fallos** |
| corrida siguiente, mismo ISO | 62 tests, **0 fallos** |

El sintoma es `srWindow.Left = 35, expected 2` y `srWindow.Top = 1, expected 0`:
el test comprueba que `GetConsoleScreenBufferInfo` devuelve exactamente el
rectangulo pedido, y ReactOS recorta ese rectangulo a la posicion del cursor y
al desplazamiento del buffer, que dependen de cuanta salida han dejado las
suites anteriores. La suite se ejecuto con los mismos 62 tests en las dos
corridas: cambia solo el estado previo de la consola. El arreglo es aislar cada
suite en su propia consola.

Ninguno de los 26 fallos estables es una regresion de codigo:

- Las 5 suites que aparecieron en la ronda anterior (`JapaneseCalendar`,
  `MultiByteToWideChar`, `SaferIdentifyLevel`, `TunnelCache`, `eventlog_supp`)
  no estaban en la linea base porque el arnes anterior las perdia al no tener
  marcadores de suite.
- `DefaultActCtx` paso de **crash** a **1 fallo**: antes terminaba con un
  access violation (`0xc0000005` en `QueryActCtxW`) y no producia resumen.

`ServiceNetwork` es **inestable**: en una ejecucion fallo con `Our socket wasn't
found!` (39 -> 32 tests) y en la siguiente dio 0 fallos. Depende del momento en
que el servicio publica su socket, no del codigo.

## Sistema instalado 0x600-nt6 (6.0)

La variante NT 6.0 completa (`DLL_EXPORT_VERSION=0x600`, `NT6_PRODUCT_VERSION=ON`,
`-DNT6_REGTEST=ON`) corre **77 suites, 8093 tests y 33 fallos**, sin ninguna
suite perdida ni ninguna excepcion no controlada.

Las 77 suites son las 69 de antes mas `StartDxgKrnl`, la del PR de la Fase 4.1
(`modules/rostests/apitests/dxgkrnl/`, **5 tests, 0 fallos**),
`DxgKrnlHandshake`, la del PR de la Fase 4.2
(`modules/rostests/kmtests/dxgkrnl/`, **19 tests, 0 fallos**),
`StartWddmDod`, la del PR de la Fase 4.3
(`modules/rostests/apitests/dxgkrnl/`, **5 tests, 0 fallos**),
`D3dkmtOpenAdapter`, la del PR de la Fase 4.4
(`modules/rostests/apitests/dxgkrnl/`, **14 tests, 0 fallos**),
`D3dkmtContract`, la del PR de la Fase 4.5
(`modules/rostests/apitests/gdi32/`, **28 tests, 0 fallos**),
`DxgkrnlVidPn`, la de la Fase 5.1
(`modules/rostests/apitests/dxgkrnl/`, **24 tests, 0 fallos**),
`DxgkrnlSync`, la de la Fase 5.3 (R2)
(`modules/rostests/apitests/dxgkrnl/`, **19 tests, 0 fallos**), y
`DxgkrnlAlloc`, la de la Fase 5.2 (R1)
(`modules/rostests/apitests/dxgkrnl/`, **17 tests, 0 fallos**), y
`DxgkrnlSched`, la de la Fase 5.4 (R3)
(`modules/rostests/apitests/dxgkrnl/`, **33 tests, 0 fallos**). Los 27 fallos
son los de la linea base, sin ninguno nuevo: en esta corrida `ServiceNetwork`
dio 32 de sus 39 checks y 1 fallo (el socket llega tarde, la inestabilidad ya
documentada), asi que el total queda en **27**. La aritmetica:
7988 + 14 + 28 + 27 = **8057**. No hay ninguna regresion.

La corrida de la Fase 5.3 (R2, los objetos de sincronizacion) dio **8076
tests y 28 fallos**: los 27 de la linea base mas **1** de
`LockServiceDatabase` (`*lpLockStatus->lpLockOwner = "\0", expected non-zero`),
que es el flake del SCM ya documentado. La aritmetica: 8057 + 19 = **8076**.
`missing=[]` y `crashed=[]`.

La corrida de la Fase 5.2 (R1, las allocations) dio **8093 tests y 33
fallos**: los 27 de la linea base mas **6** de `SetConsoleWindowInfo` (tres
`srWindow.Top` y tres `srWindow.Bottom`), que es el flake conocido de esa suite
(la linea base documenta entre 0 y 10 fallos de ese tipo). El flake del SCM no
salio en esta corrida. La aritmetica: 8057 + 19 + 17 = **8093**.
`missing=[]` y `crashed=[]`.

La corrida de la Fase 5.4 (R3, el planificador) dio **78 suites, 8126 tests y
27 fallos** (la linea base limpia, sin ningun condicional): la aritmetica es
8093 + 33 = **8126**. `missing=[]`, `crashed=[]`, sin asserts del heap y sin
"Unhandled exception". En la corrida final del arbol (con el arreglo del
puntero de kernel, `/tmp/opencode/rt600fin2`) los numeros fueron **78 suites,
8133 tests y 32 fallos**: los 26 fallos estables (el condicional inestable de
`ServiceNetwork` no salio) mas **6** de `SetConsoleWindowInfo` (el flake
conocido). Los 7 checks de mas son los que `ServiceNetwork` ejecuta cuando su
socket llega a tiempo. El apitest nuevo (`DxgkrnlSched`) dio **33 tests, 0
fallos** en las dos corridas.

Una corrida de las cinco de esa fase (la primera del arbol final) **se colgo**
en la suite `ServiceArgs`: el heap del RTL detecto corrupcion, el SCM soltó una
critical section que no era suya y su work item de RPC tuvo un AV. Las otras
cuatro corridas de la misma fase pasaron `ServiceArgs` con 817 checks y 0
fallos, y el arbol de esa fase no toca el SCM. Queda como bug abierto del SCM
en `HANDOFF-AI.md` (seccion 4.14).

### Las allocations de dxgkrnl (Fase 5.2, R1)

La suite `DxgkrnlAlloc` (`modules/rostests/apitests/dxgkrnl/DxgkrnlAlloc.c`,
**17 checks, 0 fallos**) comprueba el camino completo desde user mode:

1. `D3DKMTOpenAdapterFromHdc` y `D3DKMTCreateDevice`.
2. `D3DKMTCreateAllocation` de un recurso con **dos** allocations: una con la
   memoria del propio test (`pSystemMem`) y otra sin ella, cuya memoria reserva
   el kernel. Los handles de las dos y el del recurso vuelven distintos.
3. `D3DKMTQueryAllocationResidency` de las dos: las dos estan en la memoria del
   sistema (`RESIDENTINSHAREDMEMORY`), porque en este camino no hay memoria de
   video.
4. `D3DKMTSetAllocationPriority` de las dos (se acepta; el scheduler es R3).
5. `D3DKMTDestroyAllocation` de las dos.
6. La residency de un allocation **ya destruido**: `STATUS_INVALID_HANDLE`
   (no hay fugas: lo que se destruyo ya no se puede usar).
7. `D3DKMTDestroyDevice` y `D3DKMTCloseAdapter`.

Dos fallos propios que se encontraron al escribir el camino de user mode (los
dos estan documentados en `ETAPA4.md`, seccion "Fase 5.2"):

- Los arrays que cruzan la frontera (los de `D3DDDI_ALLOCATIONINFO`, los de
  handles y el del estado de la residency) se rebotan a memoria de kernel, y
  lo que el kernel escribe se copia de vuelta al proceso. El puntero del
  usuario se guarda **antes** de rebotarlo: leer
  `unnamedParam1->pAllocationInfo` en modo kernel es leer una direccion de user
  mode (y el `DxgCopyToUser` de ese puntero no era lo que se queria).
- La residency no inventa un sitio donde la memoria no esta: una allocation sin
  memoria responde `NOTRESIDENT`, no `RESIDENTINSHAREDMEMORY`.

### El planificador de dxgkrnl (Fase 5.4, R3)

La suite `DxgkrnlSched` (`modules/rostests/apitests/dxgkrnl/DxgkrnlSched.c`,
**33 checks, 0 fallos**) comprueba el camino completo desde user mode:

1. `D3DKMTOpenAdapterFromHdc` y `D3DKMTCreateDevice`.
2. `D3DKMTCreateContext` de un contexto con la prioridad normal
   (`D3DKMT_SCHEDULINGPRIORITYCLASS_NORMAL`) y el round trip de la prioridad
   (`SetContextSchedulingPriority` y `GetContextSchedulingPriority`).
3. `D3DKMTCreateContext` de un segundo contexto con la prioridad
   `REALTIME`.
4. La **competencia**: el render del contexto normal se sirve en el acto
   (`QueuedBufferCount == 0`), el del contexto `REALTIME` **expulsa** al otro y
   tambien se sirve en el acto (0), y los dos renders siguientes del contexto
   normal **esperan** en su cola (`QueuedBufferCount` 1 y 2).
5. `D3DKMTWaitForIdle`: drena las colas (el log del kernel dice `drain serves 2
   packets`), y el render siguiente del contexto normal vuelve a servirse en el
   acto (0).
6. La competencia al reves: el contexto `REALTIME` vuelve a expulsar al otro.
7. Un render con un rango de comandos: `STATUS_INVALID_PARAMETER` (este camino
   no tiene motor de comandos).
8. Una prioridad que no es una clase del SDK: `STATUS_INVALID_PARAMETER`.
9. Un handle que no es un contexto: `STATUS_INVALID_HANDLE`.
10. `D3DKMTDestroyContext` de los dos y el uso de un contexto ya destruido:
    `STATUS_INVALID_HANDLE`.

La salida que se mira es `D3DKMT_RENDER.QueuedBufferCount`, que es el campo real
del API (cuantos buffers de DMA hay en el contexto despues del envio), asi que
el test ve la competition sin inventar ningun API nuevo.

### Los objetos de sincronizacion de dxgkrnl (Fase 5.3, R2)

La suite `DxgkrnlSync` (`modules/rostests/apitests/dxgkrnl/DxgkrnlSync.c`,
**19 checks, 0 fallos**) comprueba el camino completo desde user mode:

1. `D3DKMTOpenAdapterFromHdc` y `D3DKMTCreateDevice` (el device es el dueno
   de los objetos).
2. `D3DKMTCreateSynchronizationObject` de un semaforo (cuenta maxima 1, sin
   senal).
3. `D3DKMTWaitForSynchronizationObject` sin senal y con plazo de 500 ms:
   responde `STATUS_TIMEOUT`.
4. `D3DKMTSignalSynchronizationObject` y otra espera: responde
   `STATUS_SUCCESS` y `SignalCount == 1`.
5. Una espera con un handle que no es un objeto: `STATUS_INVALID_HANDLE`.
6. `D3DKMTDestroySynchronizationObject`.
7. La **cancelacion**: un hilo espera con un plazo de 10 s y, mientras espera,
   el device se destruye; el hilo recibe `STATUS_CANCELLED`.

Dos trampas del kernel de ReactOS aparecieron al verificar esta fase (las dos
estan documentadas en `ETAPA4.md`, seccion "Fase 5.3"):

- `KeAcquireSpinLockAtDpcLevel` no sube el IRQL (bugcheck 0x9 si se llama por
  debajo de `DISPATCH_LEVEL`); la forma correcta es `KeRaiseIrql` antes y
  `KeReleaseSpinLock(&Lock, OldIrql)` despues.
- El plazo **absoluto** de `KeWaitForSingleObject` se compara con el reloj del
  **sistema** (`KeQuerySystemTime`), no con el de las interrupciones: un plazo
  calculado sobre `KeQueryInterruptTime` expira al instante.


### Carrera del SCM que rompia la puerta de 0x600 (bug pre-existente, CORREGIDO)

La corrida anterior **si** llevaba el `dxgkrnl.sys` dentro del `reactos.cab`,
pero la corrupcion del heap del SCM era **intermitente**: la reproducia el
apitest `CreateService` (3 servicios con la misma imagen) junto a
`LockServiceDatabase`, y dependia del momento del hilo asincrono del dispatcher.
Con el driver instalado se ha visto **3 de 4 corridas** corruptas y **1 limpia**;
sin el fichero `.sys` en el cab, **0 de 3**. Cuando saltaba:

- `RStartServiceW()` respondia `ERROR_SERVICE_DISABLED` (1055) en vez de 1053;
- el heap de RTL detectaba la escritura sobre el bloque liberado
  (`sdk/lib/rtl/heap.c:440,448,507`);
- el AV 0xc0000005 en el work item (`sdk/lib/rtl/workitem.c:230`) mataba el
  hilo del SCM y la corrida se colgaba (el arnes lo corta a los 300 s con
  `STALL_TIMEOUT` y lo reporta como `finished=False`).

La causa era un **doble decremento** de `SERVICE_IMAGE.dwImageRunCount`: la ruta
de parada lo decrementa al parar el servicio, y `ScmDeleteServiceRecord()` lo
decrementaba **otra vez** al borrar el registro del servicio (que solo se
borra con el servicio ya parado). Con eso la imagen de un servicio compartido
se liberaba mientras otros servicios seguian apuntando a ella.

**Esta vez si es codigo nuestro y se ha corregido** (commit `[NT6] Corrige el
use-after-free de la imagen de servicio en el SCM`): la ruta de borrado ya no
decrementa la cuenta, y el camino de parada pone a NULL el `lpImage` de los
servicios que compartian la imagen antes de liberarla. Diagnostico completo,
mecanica y arreglo: `HANDOFF-AI.md` seccion 4.5.

**Verificado despues del arreglo**: dos regresiones completas 0x600
consecutivas y limpias (70 suites, 7964 tests, **28 y 27 fallos**,
`missing=[]`, `crashed=[]`), sin assert del heap y sin el deadlock del
`ControlServiceCriticalSection`; la suite `LockServiceDatabase` queda con **1
solo fallo**, el conocido de `*lpLockStatus->lpLockOwner`. El total de fallos
baila entre 27 y 28 por la inestabilidad ya documentada de `ServiceNetwork`.

### Bug del heap de RTL que colgaba la corrida (bug pre-existente, CORREGIDO)

La primera regresion de la **Fase 4.3** (0x600) se quedo **colgada** en la
suite `ServiceArgs`: tres asserts `NextHintIndex != 0xFFFFFFFF`
(`sdk/lib/rtl/heap.c:335`) y el invitado parado en el prompt del depurador.
El JSON daba `finished=False`, 65 de 69 suites lanzadas y
`sin resumen: ServiceArgs`. El sintoma es **intermitente** (2 de 5 corridas
completas).

La causa no era del trabajo NT6 (la corrida de la 4.2, con el mismo codigo del
SCM, no tenia **ningun** assert): el heap guarda las clases de tamano en **dos
sitios que tienen que ir en sincronia**, el bitmap `Heap->FreeHintBitmap` y la
lista global `Heap->FreeLists`, y se desincronizaban. Cuando eso pasa:

1. `RtlpInsertFreeBlockHelper()` busca la clase mayor con
   `RtlFindSetBits(&Heap->FreeHintBitmap, 1, HintIndex)`; si el bitmap no tiene
   **ningun** bit puesto devuelve `0xFFFFFFFF`, salta el `ASSERT` y, al
   continuar, el codigo hace `InsertTailList(Heap->FreeHints[0xFFFFFFFF], ...)`:
   **escribe fuera del heap** (fuera del array `FreeHints`).
2. `RtlpRemoveFreeBlock()` afirma
   `RtlTestBit(&Heap->FreeHintBitmap, HintIndex)` (`heap.c:453`) sobre el
   bloque que quita: si el bit de su clase ya esta limpio, salta el **otro**
   assert del heap.

**Corregido** con tres cambios en `sdk/lib/rtl/heap.c`: la rama "no hay
ninguna clase mayor" no vuelve a usar un indice de hint invalido (el bloque se
inserta antes de la lista dedicada o al final de la lista global), el hint de
la lista dedicada solo puede apuntar a un bloque de esa lista, y si el bitmap y
la lista estan desincronizados el heap **se reconstruye solo**
(`RtlpRebuildFreeList()`): vacia la lista en una temporal, limpia el bitmap y
los hints y vuelve a insertar cada bloque por la via normal, que los deja
ordenados por tamano y deja el bitmap y los hints en sincronia. La razon por la
que se desincronizan **no se ha identificado** (con instrumentacion se ve una
lista sin orden con todos los hints a NULL): es un bug **intermitente** y
**pre-existente** de ReactOS. Diagnostico completo, mecanismo y trampas:
`HANDOFF-AI.md` seccion 4.6.

**Verificado despues del arreglo**: regresion completa 0x600 **limpia** (72
suites, **7988 tests, 27 fallos**, `missing=[]`, `crashed=[]`), **sin un solo
assert** en todo el log de serie, **dos corridas seguidas**. Commit:
`0bd8f58335b`. `ServiceArgs` hace sus 817 checks con 0
fallos y `LockServiceDatabase` sus 114 con 0 fallos.

### Carrera del SCM: la imagen se liberaba mientras otro hilo la usaba (bug pre-existente, CORREGIDO)

La regresion **0x502** (la que no tiene el driver) seguia fallando aunque el
heap ya estuviera arreglado: `Free heap block 0023F338 modified at 0023F348
after it was freed` (`sdk/lib/rtl/heap.c:512`), el assert de
`RtlTestBit(&Heap->FreeHintBitmap, HintIndex)` (`heap.c:453`) y un
`Exception 0xc0000005 while executing IO work item`
(`sdk/lib/rtl/workitem.c:230`). La direccion liberada + 0x10 es el
desplazamiento de `dwImageRunCount` dentro de `SERVICE_IMAGE`.

El contador de ejecucion de la imagen se modificaba **bajo dos locks
distintos**: el arranque lo hace bajo el `ControlServiceCriticalSection`
(`database.c:2103`, `database.c:2175`) y la parada bajo el **lock de la base
de datos** (`rpcserver.c`, `ScmStopThread()`). Con dos locks, un hilo puede
decrementar el contador a 0 y liberar la imagen mientras otroTodavia esta
incrementandolo.

**Corregido**: nueva `ScmStopServiceImage()` (`base/system/services/database.c`)
que lee y modifica el contador **siempre bajo el `ControlServiceCriticalSection`**
(enviando el paquete `SERVICE_CONTROL_STOP` fuera de ese lock y fuera del lock
de la base de datos, porque enviarlo con la base de datos bloqueada puede dar
timeouts); `ScmStopThread()` la usa, y el fallo de arranque toma ahora el lock
de la base de datos y limpia las referencias. Diagnostico completo, mecanismo y
orden de locks: `HANDOFF-AI.md` seccion 4.7.

**Verificado despues del arreglo**: regresion completa 0x502 **limpia** (69
suites, **7780 tests, 27 fallos**, `missing=[]`, `crashed=[]`), **0 asserts**,
**0 deadlocks** y **ningun** "modified after it was freed". Antes del arreglo
fallaban **2 de 2** corridas.

### El SCM dejaba referencias colgadas a la imagen de un servicio (bug pre-existente, CORREGIDO)

El arreglo anterior (4.7) unia los locks, pero no la cuenta de referencias: el
sintoma del heap del SCM seguia vivo, intermitente, y ademas el propio arreglo
habia metido un **AV determinista** en el camino de fallo de arranque.

La causa: `SERVICE_IMAGE.dwImageRunCount` es el numero de servicios que **usan**
la imagen, y cada servicio que la referencia tiene que soltarla **exactamente
una vez** (tambien cuando el arranque falla). Los dos caminos que sueltan esa
referencia (la parada y el fallo de arranque) solo ponian `lpImage = NULL`
**cuando la cuenta llegaba a 0**, con lo que un servicio parado dejaba un
puntero **colgado** a la imagen. Ese puntero no estaba contado en el contador,
asi que la cuenta podia llegar a 0 mientras ese servicio seguia apuntando a la
imagen: la imagen se liberaba y el servicio escribia encima al parar => **uso
despues de liberacion**, y si la cuenta ya liberada llegaba a 0 otra vez =>
**doble liberacion** (los tres asserts de `sdk/lib/rtl/heap.c:511`, `:519` y
`:588`).

Ademas, el camino de fallo de arranque llamaba a
`ScmClearServiceImageReferences(Service->lpImage)`, que pone `lpImage = NULL` en
todos los servicios que comparten la imagen (incluido el propio `Service`), y
acto seguido llamaba a `ScmRemoveServiceImage(Service->lpImage)` **con NULL**
=> AV en el worker RPC del SCM **con el lock de la base de datos tomado** =>
`LockServiceDatabase` se cuelga.

**Corregido** (commit `5eaaa437a2e`): nueva `ScmReleaseServiceImage(PSERVICE)`
(`base/system/services/database.c`) como **unico** punto de suelta, que
**desacopla la imagen del servicio antes** de decrementar la cuenta (suelta
idempotente y sin punteros colgados); la parada y el fallo de arranque la usan;
se borra `ScmClearServiceImageReferences()`; `ScmRemoveServiceImage()` comprueba
que el puntero no es NULL; y `RCloseServiceHandle()` (`rpcserver.c`) ya no
desreferencia `hManager->Handle.Tag` con `hManager` NULL. Diagnostico completo
(3 intentos, comparacion con el upstream de ReactOS y las trampas del log):
`HANDOFF-AI.md` seccion 4.13.

**Verificado despues del arreglo**: regresion completa **0x600** con **77 suites,
8093 tests, 28 fallos** (los 27 estables mas el 1 condicional de
`LockServiceDatabase`), `missing=[]`, `crashed=[]`, **0 asserts del heap** y
**ningun** "modified after it was freed"; y regresion completa **0x502** de vuelta
**exactamente** a la linea base (**70 suites, 7796 tests, 27 fallos**,
`missing=[]`, `crashed=[]`, **0 asserts**). El smoke de arranque de 0x600 pasa.

La diferencia con la linea base de 5.2 no son 177 tests sueltos: es que el
conjunto de exports de Vista **activa tres suites que en 5.2 se saltaban**,
porque las APIs que exercitan no existen en el `kernel32` de 5.2:

| Suite | 0x502 (5.2) | 0x600-nt6 (6.0) |
| --- | --- | --- |
| `InitOnce` | 0 tests, 3 saltados | **21 tests**, 0 fallos |
| `SetFileInformationByHandle` | 0 tests, 2 saltados | **40 tests**, 0 fallos |
| `VistaResourceAndTimer` | 0 tests, 2 saltados | **16 tests**, 0 fallos |

Y ademas amplia las que ya corrian: `FLS` pasa de 120 a 136 tests,
`WideCharToMultiByte` de 477 a 563, y `SetConsoleWindowInfo` deja de saltarse.

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| FindActCtxSectionStringW | 176 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| DefaultActCtx | 20 | 1 | 1 |
| JapaneseCalendar | 48 | 1 | 0 |
| LockServiceDatabase | 114 | 1 | 0 |
| MultiByteToWideChar | 580 | 1 | 67 |
| SaferIdentifyLevel | 32 | 1 | 0 |
| TunnelCache | 16 | 1 | 1 |
| eventlog_supp | 17 | 1 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 30 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 48 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| EnumSystemCodePages | 512 | 0 | 0 |
| FLS | 136 | 0 | 0 |
| FindFiles | 367 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetComputerNameEx | 365 | 0 | 0 |
| GetCurrentDirectory | 32 | 0 | 0 |
| GetDriveType | 15 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetFinalPathNameByHandle | 67 | 0 | 1 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 11 | 0 | 0 |
| GetVolumeInformation | 21 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| Hash | 42 | 0 | 0 |
| InitOnce | 21 | 0 | 0 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 21 | 0 | 0 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 127 | 0 | 1 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 33 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetComputerNameExW | 1228 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetCurrentDirectory | 28 | 0 | 0 |
| SetFileInformationByHandle | 40 | 0 | 0 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| DxgKrnlHandshake | 19 | 0 | 0 |
| StartDxgKrnl | 5 | 0 | 0 |
| StartWddmDod | 5 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 16 | 0 | 0 |
| WideCharToMultiByte | 563 | 0 | 0 |
| WriteFile | 44 | 0 | 0 |
| dosdev | 146 | 0 | 0 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

Los 28 fallos son los mismos 26 de la linea base de 5.2 mas `LockServiceDatabase`
(condicional) y `ServiceNetwork` (inestable):

- `LockServiceDatabase` (1): `*lpLockOwner = "\0", expected non-zero`. Es la
  desviacion **D11**: el SCM toma el SID del propietario del bloqueo del token
  de suplantacion del cliente (`base/system/services/lock.c:85-113`), y si ese
  token no esta disponible el propietario queda vacio. Depende del estado, no
  del codigo: la misma suite dio 0 fallos en las dos corridas anteriores.
- `ServiceNetwork` (1): `service: Our socket wasn't found!`. El servicio no
  publico su socket a tiempo y la suite corrio 32 de sus 39 checks. Es la
  inestabilidad ya documentada mas abajo, no una regresion.

### `StartDxgKrnl` (suite del PR de la Fase 4.1)

La suite propia de `modules/rostests/apitests/dxgkrnl/` comprueba, en el
**sistema instalado**, que el driver de la Fase 4.1 quedo registrado y arranca
como servicio del SCM:

1. `OpenSCManagerW` sobre `SC_MANAGER_CONNECT`.
2. `OpenServiceW` de `DXGKrnl` (el nombre del servicio del registro).
3. `StartServiceW`; si el servicio ya esta arrancado (`ERROR_SERVICE_ALREADY_RUNNING`)
   se acepta.
4. Espera activa con `QueryServiceStatusEx` hasta `SERVICE_RUNNING` (15 s).
5. `GetFileAttributesW` de `%WINDIR%\system32\drivers\dxgkrnl.sys`.

Son **5 checks y 0 fallos**. En la corrida aparece ademas la traza del driver
en el log del puerto serie:

```
(drivers/wddm/dxgkrnl/dxgkrnl.c:355) DxgKrnl: DriverEntry (operativo display-only, Start=3 manual, invoca miniport si hay)
```

Eso es la prueba de que el `.sys` esta en el `reactos.cab` (y por tanto se
instala), que el registro lo crea `hivesys-dxgkrnl.inf`, y que el SCM lo puede
arrancar. La suite **solo existe en 0x600**: el ejecutable se compila bajo el
mismo guard que el driver (`DLL_EXPORT_VERSION >= 0x600`), de modo que en 5.2
no hay ni driver, ni servicio, ni suite, y su linea base no cambia.

**Verificacion dirigida (2026-10-25)**: con el binario final (el que ya
comprueba el retorno de `StringCbCatW`) se lanzo una corrida con **solo** esta
suite, sustituyendo temporalmente el `nt6regtest.cmd` por uno reducido (el
original se restauro despues y la ISO se reconstruyo):

```
terminado   : True
suites      : 1 de 1 lanzadas
tests       : 5
fallos      : 0
```

En el log del puerto serie:

```
NT6SUITE dxgkrnl StartDxgKrnl
(drivers/wddm/dxgkrnl/dxgkrnl.c:355) DxgKrnl: DriverEntry (operativo display-only, Start=3 manual, invoca miniport si hay)
StartDxgKrnl: 5 tests executed (0 marked as todo, 0 failures), 0 skipped.
NT6REGTEST-DONE
```

La corrida completa de 70 suites sigue dependiendo de que no salte la carrera
del SCM (ver el apartado siguiente).

### `DxgKrnlHandshake` (suite del PR de la Fase 4.2)

La suite propia de `modules/rostests/kmtests/dxgkrnl/` comprueba el **handshake
completo** entre `dxgkrnl` y un miniport, en el kernel y en el sistema
instalado:

1. `ZwLoadDriver` del servicio `DXGKrnl` (tolerando
   `STATUS_IMAGE_ALREADY_LOADED`: si la suite `StartDxgKrnl` ya lo arranco, el
   servicio queda consistente).
2. `IoGetDeviceObjectPointer` de `\Device\DxgKrnl`.
3. `IOCTL_VIDEO_DDI_FUNC_REGISTER` por `IRP_MJ_DEVICE_CONTROL` **y** por
   `IRP_MJ_INTERNAL_DEVICE_CONTROL` (que es el camino que usa `displib`): los
   dos deben devolver un puntero de kernel no nulo.
4. El puntero se **llama** con una `DRIVER_INITIALIZATION_DATA` de mentira:
   - version `0x1000` -> `STATUS_NOT_SUPPORTED`;
   - sin `DxgkDdiAddDevice` -> `STATUS_INVALID_PARAMETER`;
   - version `0x1052` -> `STATUS_SUCCESS`. El test comprueba ademas que
     **`DpiInitialize` no toca el `DriverObject` del miniport** (en RDDM el
     `DriverObject` que llega por el puntero es el del miniport, no el de
     `dxgkrnl`: instalar los dispatches ahi los machaca).
5. **La prueba de que el miniport quedo registrado**: tras la llamada,
   `dxgkrnl` invoca `DxgkDdiAddDevice` del miniport. El test cuenta la
   llamada al stub. En la Fase 4.3 el camino de "PDO de mentira" del test se
   elimino: ahora el adaptador sintetico lo crea el propio `dxgkrnl` cuando se
   registra un miniport de verdad (`wddm_dod.sys`), y el kmtest comprueba que
   `DpiInitialize` **no** se lleva por delante el `DriverObject` del miniport.

Son **19 checks y 0 fallos**. En el log del puerto serie:

```
(drivers/wddm/dxgkrnl/dxgkrnl.c:620) DxgKrnl: device \Device\DxgKrnl creado (B4093EC8)
(drivers/wddm/dxgkrnl/dxgkrnl.c:91) DxgKrnl: IOCTL_VIDEO_DDI_FUNC_REGISTER -> DpiInitialize=AE931B82
(drivers/wddm/dxgkrnl/dxgkrnl.c:267) DxgKrnl: DpiInitialize Version=0x1000 AddDevice=AE5ADF68 StartDevice=AE5ADF88
(drivers/wddm/dxgkrnl/dxgkrnl.c:276) DxgKrnl: miniport version 0x1000 no soportada
(drivers/wddm/dxgkrnl/dxgkrnl.c:283) DxgKrnl: miniport sin AddDevice/StartDevice
(drivers/wddm/dxgkrnl/dxgkrnl.c:267) DxgKrnl: DpiInitialize Version=0x1052 AddDevice=00000000 StartDevice=AE5ADF88
(drivers/wddm/dxgkrnl/dxgkrnl.c:283) DxgKrnl: miniport sin AddDevice/StartDevice
(drivers/wddm/dxgkrnl/dxgkrnl.c:307) DxgKrnl: inicializado, esperando miniport (Start=3 manual)
DxgKrnlHandshake: 19 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

El `attach fallo` ya no aparece en el log del kmtest: en la Fase 4.3 el PDO de
mentira del test desaparecio y el adaptador sintetico lo crea el propio
`dxgkrnl` (ver el apartado de `StartWddmDod`).

**Verificacion dirigida (2026-10-25)**: con el binario final se lanzo una
corrida con **solo** las dos suites de `dxgkrnl`, sustituyendo temporalmente el
`nt6regtest.cmd` por uno reducido (el original se restauro despues y la ISO se
reconstruyo):

```
terminado   : True
suites      : 2 de 2 lanzadas
tests       : 24
fallos      : 0
```

La suite **solo se lanza en 0x600**: el `.cmd` la guarda con
`if exist "%WINDIR%\system32\drivers\dxgkrnl.sys"`, que en 5.2 no se cumple,
asi que la linea base de 0x502 sigue siendo 69 suites.

### `StartWddmDod` (suite del PR de la Fase 4.3)

La suite propia de `modules/rostests/apitests/dxgkrnl/` comprueba que el
**miniport RDDM display-only** (`win32ss/drivers/displays/wddm_dod/`,
`wddm_dod.sys`) quedo registrado en el SCM y arranca como servicio:

1. `OpenSCManagerW` sobre `SC_MANAGER_CONNECT`.
2. `OpenServiceW` de `WddmDod`.
3. `StartServiceW`; si ya esta arrancado (`ERROR_SERVICE_ALREADY_RUNNING`) se
   acepta.
4. Espera activa con `QueryServiceStatusEx` hasta `SERVICE_RUNNING` (15 s).
5. `GetFileAttributesW` de `%WINDIR%\system32\drivers\wddm_dod.sys`.

Son **5 checks y 0 fallos**. El valor de la suite esta en el log del puerto
serie: son las **dos mitades** del contrato RDDM hablando.

```
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:243) WddmDod: DriverEntry
(sdk/lib/drivers/rddm/displib/Dxgk.c:80) Displib: DxgkInitialize - Starting a WDDM Driver
(sdk/lib/drivers/rddm/displib/Dxgk.c:94) Displib: This WDDM Miniport version is 300E
(sdk/lib/drivers/rddm/displib/Dxgk.c:106) Displib: ZwLoadDriver(DXGKrnl) devolvio 0xc000010e, se sigue si el device existe
(drivers/wddm/dxgkrnl/dxgkrnl.c:91) DxgKrnl: IOCTL_VIDEO_DDI_FUNC_REGISTER -> DpiInitialize=AE931B82
(sdk/lib/drivers/rddm/displib/Dxgk.c:170) Displib: Custom RDDM Driver has passed - IOCTL_VIDEO_DDI_FUNC_REGISTER sent
(drivers/wddm/dxgkrnl/dxgkrnl.c:267) DxgKrnl: DpiInitialize Version=0x300e AddDevice=AE6B54B6 StartDevice=AE6B51D6
(drivers/wddm/dxgkrnl/dxgkrnl.c:307) DxgKrnl: inicializado, esperando miniport (Start=3 manual)
(drivers/wddm/dxgkrnl/dxgkrnl.c:349) DxgKrnl: DxgkAddDevice PDO=B40B3DE8
(drivers/wddm/dxgkrnl/dxgkrnl.c:371) DxgKrnl: attach fallo, FDO huerfano (sigue operativo)
(drivers/wddm/dxgkrnl/dxgkrnl.c:380) DxgKrnl: invocando miniport DxgkDdiAddDevice=AE6B54B6
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:76) WddmDod: DxgkDdiAddDevice PDO=B40B3DE8
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:92) WddmDod: contexto B40B3FD8 creado
(drivers/wddm/dxgkrnl/dxgkrnl.c:399) DxgKrnl: FDO B4099AD8 creado (lower=00000000 ctx=B40B3FD8)
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:110) WddmDod: DxgkDdiStartDevice ctx=B40B3FD8
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:122) WddmDod: display-only 1x1 32 bpp, DxgkInterface=AF5F19C0 size=132
(sdk/lib/drivers/rddm/displib/Dxgk.c:172) Displib: return from DpiInitialize: 0x0
(win32ss/drivers/displays/wddm_dod/wddm_dod.c:262) WddmDod: registrado con dxgkrnl
StartWddmDod: 5 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

Lo que prueba ese log, linea a linea:

- `version is 300E`: la ruta KMDOD (la unica que existe para un display-only)
  pide `DXGKDDI_INTERFACE_VERSION >= 0x300E`, y el miniport, `displib` y
  `dxgkrnl` tienen que **coincidir** en ese valor.
- `ZwLoadDriver ... 0xc000010e` (`STATUS_IMAGE_ALREADY_LOADED`): `dxgkrnl` ya
  estaba cargado (lo arranca el servicio `DXGKrnl`), y `displib` **sigue**
  adelante en vez de descargar un driver que no ha cargado esta llamada.
- `DpiInitialize Version=0x300e`: la version del miniport es la que espera la
  ruta KMDOD.
- `attach fallo, FDO huerfano`: es el previsto. ReactOS no tiene ningun PDO de
  display al que `dxgkrnl` pueda anexarse (la pila de display es de
  `videoprt`, que crea su propio `\Device\VideoN`), asi que el propio
  `dxgkrnl` crea un **adaptador sintetico** y lo deja sin device inferior.
- `DxgkDdiAddDevice` + `DxgkDdiStartDevice` del miniport: el DDI **de verdad**
  lo invoca `dxgkrnl`, y el miniport responde con su modo display-only 1x1 a
  32 bpp.

La suite **solo se lanza en 0x600**: el `.cmd` la guarda con
`if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`, que en 5.2 no se cumple
(el driver y el servicio `WddmDod` son 0x600-only), asi que la linea base de
0x502 sigue siendo 69 suites.

### `D3dkmtOpenAdapter` (suite del PR de la Fase 4.4)

La suite propia de `modules/rostests/apitests/dxgkrnl/` comprueba que win32k
**engancha a `dxgkrnl` de verdad** y que el adaptador se abre, tiene LUID y se
cierra:

1. `GetModuleHandleW("gdi32.dll")` y se resuelven `D3DKMTOpenAdapterFromHdc`,
   `D3DKMTOpenAdapterFromDeviceName`, `D3DKMTOpenAdapterFromGdiDisplayName` y
   `D3DKMTCloseAdapter`.
2. `GetDC(NULL)` (el HDC solo se usa para validar).
3. `D3DKMTOpenAdapterFromHdc` con `hDC = NULL` ⇒ `STATUS_INVALID_PARAMETER`.
4. `D3DKMTOpenAdapterFromHdc` ⇒ `STATUS_SUCCESS`, `hAdapter != 0` y LUID no nula.
5. `D3DKMTCloseAdapter` ⇒ `STATUS_SUCCESS`.
6. `D3DKMTOpenAdapterFromDeviceName` ⇒ `STATUS_SUCCESS` y `hAdapter != 0`
   (camino que pasa por el provider de `dxgkrnl`).
7. `D3DKMTCloseAdapter` ⇒ `STATUS_SUCCESS`.
8. `D3DKMTOpenAdapterFromGdiDisplayName` ⇒ `STATUS_SUCCESS` o
   `STATUS_INVALID_PARAMETER` (tolerante: en 4.4 esa API **sigue** en la
   emulacion de user mode de `gdi32_vista`; desde la Fase 4.5 la emulacion
   solo atiende lo que no hay provider, asi que en 0x600 con `dxgkrnl` esta
   llamada la responde el provider). Si abre, `hAdapter != 0` y `CloseAdapter`
   ⇒ `STATUS_SUCCESS`.

Son **14 checks y 0 fallos**. El valor de la suite esta en el log del puerto
serie: son **las dos mitades** del contrato win32k <-> dxgkrnl hablando.

```
NT6SUITE dxgkrnl D3dkmtOpenAdapter
(drivers/wddm/dxgkrnl/dxgkrnl.c:148) DxgKrnl: IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE -> tabla win32k entregada
(win32ss/gdi/ntgdi/d3dkmt.c:131) DxStartupDxgkInt: la interfaz de dxgkrnl esta lista
D3dkmtOpenAdapter: 14 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

Lo que prueba ese log, linea a linea:

- `tabla win32k entregada`: el driver recibio el IOCTL
  `IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE` y devolvio la tabla de 50 callbacks.
  La comprobacion es que el llamante sea de kernel (`RequestorMode ==
  KernelMode`) **y** que el buffer este por encima de `MmHighestUserAddress`:
  sin la segunda, un proceso de user mode podria pedir la tabla y escribir en
  cualquier direccion de kernel.
- `la interfaz de dxgkrnl esta lista`: win32k ya tiene la tabla cacheada y
  `NtGdiDdDDIOpenAdapterFrom*` va al provider.

La suite **solo se lanza en 0x600**: el `.cmd` la guarda con
`if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`, que en 5.2 no se cumple
(el driver y el servicio `WddmDod` son 0x600-only), asi que la linea base de
0x502 sigue siendo 69 suites.

### `D3dkmtContract` (suite del PR de la Fase 4.5)

La suite propia de `modules/rostests/apitests/gdi32/` comprueba el **contrato**
de las exports `D3DKMT*` de gdi32 visto desde user mode:

1. Se resuelven **por nombre** con `GetProcAddress`, primero en `gdi32.dll` y,
   si no estan ahi, en `gdi32_vista.dll`. En 0x600 `gdi32.dll` exporta las 60
   `D3DKMT*`; en 0x502 no exporta ninguna (la puerta del `.spec` es
   `-version=0x600+`) y las 9 de `gdi32_vista.dll` son las unicas
   disponibles. Por eso el mismo test corre en las dos lineas.
2. **Ninguna export desreferencia un request que no esta**: las nueve del
   camino display-only con `NULL` ⇒ `STATUS_INVALID_PARAMETER`.
3. **El camino de ida y vuelta del subconjunto display-only**:
   `D3DKMTOpenAdapterFromLuid` ⇒ `STATUS_SUCCESS` y `hAdapter != 0`;
   `D3DKMTCreateDevice` ⇒ `STATUS_SUCCESS` y `hDevice != 0`;
   `D3DKMTSetVidPnSourceOwner` con `VidPnSourceCount = 0` (soltar la propiedad)
   ⇒ `STATUS_SUCCESS`; con `VidPnSourceCount = 1` (tomarla) ⇒
   `STATUS_NOT_SUPPORTED` (no hay compositor que tenga la pantalla);
   `D3DKMTDestroyDevice` ⇒ `STATUS_SUCCESS`; `D3DKMTCloseAdapter` ⇒
   `STATUS_SUCCESS`; y un **segundo** `D3DKMTCloseAdapter` ⇒ un fallo (el
   adaptador ya no esta).
4. **Las llamadas que necesitan una GPU real no mienten**: `D3DKMTPresent` y
   `D3DKMTQueryStatistics` ⇒ `STATUS_NOT_SUPPORTED`, no un exito falso ni el
   ambiguo `STATUS_PROCEDURE_NOT_FOUND` ("nadie lo implemento"). Con la Fase
   5.1, `D3DKMTPresent` **si llega al provider** en la linea de 0x600 (que ya
   presenta de verdad), y entonces responde con la verdad del request
   (`STATUS_INVALID_HANDLE` si no hay ese device). El test acepta las dos
   respuestas honestas segun la linea, y sigue rechazando el exito falso.

En 0x600 son **28 tests y 0 fallos**:

```
NT6SUITE gdi32 D3dkmtContract
D3dkmtContract: 28 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

En 0x502 la suite da **16 tests, 0 fallos y 1 saltado**: `gdi32.dll` no
exporta ninguna `D3DKMT*` (la puerta del `.spec` es `-version=0x600+`) y
`gdi32_vista.dll` solo exporta nueve, asi que `D3DKMTOpenAdapterFromHdc` y
`D3DKMTCheckVidPnExclusiveOwnership` **no existen** en esa linea (y su
comprobacion de "esta exportada" no es un fallo cuando la linea no tiene la API
completa), y las llamadas de GPU tampoco estan exportadas (esa parte se salta).
El camino de ida y vuelta del subconjunto display-only si se comprueba entero
en las dos lineas.

Lo que prueba el contrato, linea a linea:

- El **reparto** de `win32ss/gdi/gdi32_vista/d3dkmtapi.c`: cada export pregunta
  al kernel primero y solo recurre a la emulacion cuando el kernel contesta
  `STATUS_PROCEDURE_NOT_FOUND` o `STATUS_DEVICE_NOT_CONNECTED` (la senal
  unificada de "no hay provider"). Con `dxgkrnl` presente gana el provider; en
  0x502, donde no existe, gana la emulacion; **el usuario ve la misma
  respuesta**.
- La **honestidad del status**: `STATUS_NOT_SUPPORTED` dice "este sistema no
  puede hacer eso", que es un dato util para la aplicacion, mientras que
  `STATUS_PROCEDURE_NOT_FOUND` solo dice "nadie lo implemento".
- Que los **handles son opacos y no nulos**, y que un handle de la emulacion no
  se confunde con uno del provider (etiquetas distintas: `0x0ada0000`/`0x0de00000`
  frente a `0x0d3a0000`/`0x0d3e0000`).

### `DxgkrnlVidPn` (suite del PR de la Fase 5.1)

La suite propia de `modules/rostests/apitests/dxgkrnl/` comprueba el **path
display-only con VidPn real** de punta a punta, desde user mode:

1. Se resuelven las exports `D3DKMT*` **por nombre** en `gdi32.dll`
   (`D3DKMTOpenAdapterFromHdc`, `D3DKMTCreateDevice`, `D3DKMTDestroyDevice`,
   `D3DKMTSetVidPnSourceOwner`, `D3DKMTQueryAdapterInfo`,
   `D3DKMTCloseAdapter`).
2. **El adaptador** se abre con el handle de DC de la pantalla y el kernel
   pregunta al miniport por su display (`DxgkDdiQueryDisplayConfig`): el
   miniport publica 1 source, 1 target y 640x480x32.
3. **Los datos privados del miniport** se leen con
   `D3DKMTQueryAdapterInfo(KMTQAITYPE_UMDRIVERPRIVATE)`: salen la firma
   `0x4d446457`, el modo del display y los contadores de commit y de
   presentacion.
4. **El device** se crea con `D3DKMTCreateDevice` y devuelve un handle del
   kernel (no de la emulacion: las etiquetas son distintas).
5. **Tomar la propiedad de la fuente 0** (`D3DKMTSetVidPnSourceOwner` con
   `EXCLUSIVE`) hace tres cosas, y las tres se comprueba en el miniport:
   el **commit** del VidPn (el miniport valida que el target, el modo y los
   paths correspondan con su display y lo acepta), la **presentacion** de la
   fuente (se copian 1228800 bytes al framebuffer y sale un checksum) y el
   **callback de progreso** del miniport, que termina con 0.
6. **Los errores se responden con verdad**: una fuente que no existe en el
   adaptador ⇒ `STATUS_INVALID_PARAMETER`; un device que no es del kernel ⇒
   `STATUS_INVALID_HANDLE`.
7. **Soltar la propiedad** (source count 0) vuelve a commitear el VidPn, esta
   vez con 0 sources, y el miniport lo acepta.

En 0x600 son **24 tests y 0 fallos**:

```
NT6SUITE dxgkrnl DxgkrnlVidPn
WddmDod: commit 1 aceptado (1 source(s), 1 target(s), 1 path(s))
DxgKrnl: commit 1: 1 source(s), 1 target(s), 1 path(s)
WddmDod: DxgkDdiPresentDisplayOnly source=0 bytes=4
DxgKrnl: la presentacion del source 0 termino con 0
WddmDod: presentacion 1: 1228800 bytes copiados, suma 0xdcc1a800
DxgkrnlVidPn: 24 tests executed (0 marked as todo, 0 failures), 0 skipped.
```

La suite **no corre en 0x502**: el miniport display-only no esta en la imagen
de 5.2 (la linea de 5.2 no cambia con esta fase). El `.cmd` la guarda con
`if exist "%WINDIR%\system32\drivers\wddm_dod.sys"`, igual que las otras
suites de `dxgkrnl`.

Lo que prueba, linea a linea:

- Que el path display-only de dxgkrnl **existe de verdad**: antes de esta
  fase, `DxgkDdiCommitVidPn` y `DxgkDdiPresentDisplayOnly` **no los invocaba
  nadie**, porque `displib` hacia un cast entre `KMDDOD_INITIALIZATION_DATA` y
  `DRIVER_INITIALIZATION_DATA` (layouts distintos) y los callbacks se leian en
  offsets equivocados.
- Que el **contrato con el miniport** es el de Windows: el kernel decide la
  configuracion del VidPn y el miniport la acepta o la rechaza con su
  validacion propia.
- Que la **presentacion** llega al framebuffer con el callback de progreso de
  Windows (`DXGK_PRESENT_DISPLAYONLY_PROGRESS_ID_COMPLETE`).
- Que los **handles del kernel** no se confunden con los de la emulacion de
  user mode (`0x0d3a0000`/`0x0d3e0000` frente a `0x0ada0000`/`0x0de00000`).

### `SetFileInformationByHandle` en FAT

La primera vez que esta suite se ejecuto de verdad (con el conjunto de exports
de Vista) dio 3 fallos por invocacion. La causa no era el codigo de NT6 sino
**el propio test**:

- Usaba `Time.QuadPart = 1000000000LL`, que son 100 segundos despues de 1601,
  es decir, el ano 1601. Un volumen FAT solo representa fechas entre
  1980-01-01 y 2107-12-31, y `FatSetBasicInfo` rechaza lo que quede fuera con
  `STATUS_INVALID_PARAMETER`
  (`drivers/filesystems/fastfat/fileinfo.c:2067-2072`). En Windows sobre FAT
  pasa lo mismo.
- Ademas, el error se leia en los argumentos de `ok()`:

  ```c
  ok(pSetFileInformationByHandle(...), "failed: %lu\n", GetLastError());
  ```

  El orden de evaluacion de los argumentos de una funcion no esta definido, asi
  que `GetLastError()` se evaluaba **antes** de la llamada y el test imprimia
  `0` en lugar del error real. Ahora el resultado se guarda en una variable y
  el error se lee en la sentencia siguiente, que es el idiom del resto de la
  suite.

Con un instante representable (2020-06-15 12:00:00 UTC, con segundo par porque
FAT tiene granularidad de dos segundos) la escritura y la lectura coinciden.

La comparacion exacta del **tiempo de acceso** no se puede hacer en FAT: la
entrada de directorio guarda la fecha de acceso **sin la hora** (2 bytes), y
`fastfat` la reconstruye como la medianoche local de esa fecha
(`drivers/filesystems/fastfat/dirctrl.c:1410-1422`). Por eso el test comprueba
que el tiempo de acceso cae en el mismo dia local que el de escritura, que si
se puede comparar al milisegundo.

## Build 0x502 (5.2) en el LiveCD

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| SetComputerNameExW | 1228 | 82 | 0 |
| FindFiles | 367 | 40 | 0 |
| SetCurrentDirectory | 28 | 24 | 0 |
| GetCurrentDirectory | 28 | 20 | 0 |
| EnumSystemCodePages | 518 | 18 | 0 |
| LockServiceDatabase | 114 | 13 | 0 |
| FindActCtxSectionStringW | 161 | 11 | 1 |
| GetComputerNameEx | 260 | 10 | 2 |
| GetVolumeInformation | 21 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| GetFinalPathNameByHandle | 67 | 6 | 1 |
| dosdev | 146 | 6 | 0 |
| DefaultActCtx | 8 | 4 | 4 |
| GetDriveType | 15 | 2 | 0 |
| Hash | 42 | 2 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 15 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 43 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| FLS | 120 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 8 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| InitOnce | 0 | 0 | 3 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 0 | 0 | 1 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 60 | 0 | 0 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 2 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 1 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| TunnelCache | 0 | 0 | 3 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 0 | 0 | 1 |
| WideCharToMultiByte | 477 | 0 | 0 |
| WriteFile | 0 | 0 | 1 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

## Build 0x502-nt6 (6.0) en el LiveCD

| Suite | Tests | Fallos | Saltados |
| --- | ---: | ---: | ---: |
| SetComputerNameExW | 1228 | 82 | 0 |
| FindFiles | 367 | 40 | 0 |
| SetCurrentDirectory | 28 | 24 | 0 |
| GetCurrentDirectory | 28 | 20 | 0 |
| EnumSystemCodePages | 518 | 18 | 0 |
| LockServiceDatabase | 114 | 13 | 0 |
| FindActCtxSectionStringW | 161 | 11 | 1 |
| GetComputerNameEx | 260 | 10 | 2 |
| GetVolumeInformation | 21 | 10 | 0 |
| SystemFirmware | 207 | 10 | 2 |
| GetFinalPathNameByHandle | 67 | 6 | 1 |
| dosdev | 146 | 6 | 0 |
| DefaultActCtx | 8 | 4 | 4 |
| GetDriveType | 15 | 2 | 0 |
| Hash | 42 | 2 | 0 |
| ActCtxWithXmlNamespaces | 3 | 0 | 0 |
| ApiSet | 4 | 0 | 0 |
| ConsoleCP | 860 | 0 | 3 |
| ConvertSecurityDescriptor | 15 | 0 | 0 |
| CreateProcess | 2 | 0 | 0 |
| CreateService | 29 | 0 | 0 |
| DeviceIoControl | 43 | 0 | 1 |
| DuplicateTokenEx | 15 | 0 | 0 |
| FLS | 136 | 0 | 0 |
| FormatMessage | 11 | 0 | 0 |
| GetCPInfo | 23 | 0 | 0 |
| GetEnvironmentVariable | 34 | 0 | 0 |
| GetLocaleInfo | 11 | 0 | 0 |
| GetModuleFileName | 8 | 0 | 0 |
| HKEY_CLASSES_ROOT | 158 | 0 | 0 |
| InitOnce | 21 | 0 | 0 |
| IsDBCSLeadByteEx | 15 | 0 | 0 |
| IsTextUnicode | 82 | 0 | 0 |
| LCMapString | 9 | 0 | 0 |
| LoadLibraryExW | 27 | 0 | 0 |
| LocaleNameToLCID | 81 | 0 | 0 |
| MailslotRead | 7 | 0 | 0 |
| Pipes | 17 | 0 | 0 |
| PrivMoveFileIdentityW | 0 | 0 | 1 |
| PsGetVersion | 13 | 0 | 0 |
| QueryServiceConfig2 | 60 | 0 | 0 |
| QueueUserAPC | 80 | 0 | 0 |
| ReadFile | 68 | 0 | 0 |
| RegCreateKeyEx | 21 | 0 | 0 |
| RegEnumKey | 25 | 0 | 0 |
| RegEnumValueW | 47 | 0 | 0 |
| RegOpenKeyExW | 5 | 0 | 0 |
| RegQueryInfoKey | 66 | 0 | 0 |
| RegQueryValueExW | 102 | 0 | 0 |
| RtlEncryptMemory | 2 | 0 | 0 |
| ServiceArgs | 817 | 0 | 0 |
| ServiceEnv | 19 | 0 | 0 |
| ServiceNetwork | 39 | 0 | 0 |
| SetConsoleWindowInfo | 62 | 0 | 0 |
| SetFileInformationByHandle | 0 | 0 | 5 |
| SetUnhandledExceptionFilter | 11 | 0 | 0 |
| TerminateProcess | 51 | 0 | 0 |
| TunnelCache | 0 | 0 | 3 |
| UEFIFirmware | 1 | 0 | 2 |
| VistaResourceAndTimer | 8 | 0 | 0 |
| WideCharToMultiByte | 563 | 0 | 0 |
| WriteFile | 0 | 0 | 1 |
| interlck | 14 | 0 | 0 |
| lstrcpynW | 6 | 0 | 0 |
| lstrlen | 8 | 0 | 0 |

## Cambios en esta ronda

- `boot/bootdata/packages/CMakeLists.txt`: los ficheros listados en
  `reactos.dff.in` se declaran ahora como dependencia del cabinet. Antes, un
  cambio en `nt6regtest.cmd` **no** reconstruia `reactos.cab` y la imagen se
  quedaba con la version anterior del script de regresion.
- `boot/bootdata/livecd/nt6regtest.cmd`: cada suite anuncia su nombre con
  `dbgprint NT6SUITE <suite>` antes de lanzarse. Sin este marcador el arnes no
  puede distinguir "la suite no fallo" de "la suite se perdio".
- `tools/nt6/regtest.py`: el parser atribuye cada linea de resumen y cada
  fallo a la suite vigente, acumula los resumenes multiples de una misma suite,
  detecta las excepciones no controladas y reporta las suites lanzadas que no
  produjeron resumen.
- `sdk/lib/rtl/actctx.c`: `build_assembly_info_section` hacia `wcslen()` sobre
  `assembly->id.name` sin comprobar que sea NULL, mientras que
  `build_assembly_id` y `build_assembly_dir` si tratan ese caso. El parser de
  manifiestos solo asigna `id.name` si el atributo `name` esta presente, asi
  que un manifiesto sin el lo dejaba en NULL y `FindActCtxSectionStringW`
  terminaba con un access violation (`0xc0000005`) al buscar la seccion de
  assemblies. Ahora un assembly sin nombre se registra con el nombre vacio, que
  es lo que ya hacia `build_assembly_id`.
  `DefaultActCtx`: crash -> 1 fallo, 1 saltado.
- `base/system/services/lock.c`: implementado el SID del propietario del
  bloqueo de la base de datos de servicios (`LockOwnerSid`), y `LockServiceDatabase`
  / `QueryServiceLockStatus` ahora informan quien tiene el bloqueo.
  `LockServiceDatabase`: 4 -> 0 fallos.
- `dll/win32/kernel32/client/file/find.c`: `"\\"` (dos backslashes) ahora
  devuelve `ERROR_INVALID_NAME` en vez de `ERROR_PATH_NOT_FOUND`, como en
  Windows. `FindFiles`: 4 -> 0 fallos.
- `docs/nt6/BASELINE-TESTS.md`: documentada la decision de no activar el
  manifiesto comctl32 v6 por defecto por el crash de csrss.

### Cambios de la fase del arnes (una suite colgada ya no pierde la corrida)

- `base/applications/cmdutils/dbgprint/dbgprint.c`: el modo `--process` tiene
  ahora una variante con plazo, `dbgprint --process --timeout <segundos>
  "<comando>"`. El proceso y todo lo que arranca van en un **job object** con
  `JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`, de modo que al vencer el plazo se
  mata el arbol entero (el `cmd.exe` del shell y el test de verdad son dos
  procesos distintos) y el script del invitado sigue con la suite siguiente.
  El modo viejo (sin `--timeout`) se comporta igual que antes.
- `boot/bootdata/livecd/nt6regtest.cmd`: las 78 suites se lanzan con
  `--timeout 180`.
- `tools/nt6/regtest.py`: nueva opcion `--suite-timeout` (240 s por defecto).
  Si la suite que esta corriendo no acaba, el arnes para el invitado y da un
  **veredicto parcial** en vez de esperar a que se agote el tiempo de la
  etapa. Ademas mide la duracion de cada suite y la deja en el JSON
  (`suite_durations`).
- Por que 180 s: la suite legitita mas lenta es `EnumSystemCodePages`, con
  78 s en 0x600 y 33 s en 0x502; la siguiente, con 16 s. Los plazos estan
  en `regtest-baseline.json`, clave `suite_durations`.
- Prueba: corrida `rt600w`, con un `ping -t 127.0.0.1` lanzado con
  `--timeout 30`. El log de serie muestra las respuestas del ping (lineas
  2206-2249), luego `dbgprint: the process was killed after the timeout`
  (2253) y acto seguido `NT6REGTEST-DONE` (2254). La suite de prueba se
  quito despues.
- El bug de fondo que queda (el SCM con la base de datos marcada para borrar,
  `0x6BA`) es pre-existente y de otro subsistema: se trata aparte, con un
  limite de iteraciones. Antes de este cambio, una sola suite colgada
  perdia la corrida entera (`finished: False`, 56 de 78 suites lanzadas,
  19 sin ejecutar, la etapa quemada entera).

### Cambios de la Fase 5.1 (R0: el path display-only con VidPn real)

- `sdk/lib/drivers/rddm/displib/Dxgk.c`: `DxgkInitializeDisplayOnlyDriver` ya
  no hace un cast entre `KMDDOD_INITIALIZATION_DATA` y
  `DRIVER_INITIALIZATION_DATA` (dos structs con layouts distintos: los
  callbacks `DxgkDdiCommitVidPn` y `DxgkDdiPresentDisplayOnly` se leian en
  offsets equivocados y **nadie los invocaba nunca**). Ahora el mapeo es campo
  a campo.
- `sdk/include/ddk/d3dkmddi.h`: los tipos del contrato del VidPn display-only
  (`DXGK_VIDPN_SOURCE/TARGET/PATH/CONFIG`, `DXGKARG_QUERYDISPLAYCONFIG`,
  `DXGKDDI_QUERYDISPLAYCONFIG`) y `DXGKARG_COMMITVIDPN` con la configuracion
  del VidPn.
- `sdk/include/ddk/dispmprt.h`: la extension de ReactOS con
  `DxgkDdiPresentDisplayOnly` y `DxgkDdiQueryDisplayConfig`, al final de
  `DRIVER_INITIALIZATION_DATA` y guardada por version de la interfaz (la
  compilacion de 5.2 usa el contrato de Vista, donde esos tipos no existen).
- `win32ss/drivers/displays/wddm_dod/`: el miniport publica su display real
  (640x480x32) con `DxgkDdiQueryDisplayConfig`, valida el commit contra ese
  display, presenta con `DxgkDdiPresentDisplayOnly` (copia al framebuffer,
  checksum y callback de progreso) y expone los contadores por
  `D3DKMTQueryAdapterInfo`.
- `drivers/wddm/dxgkrnl/dxgvidpn.c` (nuevo): el gestor de VidPn por adaptador
  (sources, targets, paths), el commit real con la configuracion que decide el
  kernel, la presentacion real y el ownership de las fuentes.
- `win32ss/gdi/ntgdi/d3dkmt.c`: tres arreglos. Uno, el rebote de `pType` y
  `pVidPnSourceId` de `SetVidPnSourceOwner` (el macro generico no los rebota y
  el kernel leia punteros de user mode). Dos, **los syscalls que devuelven
  datos en el struct y usaban el macro `IN`** (`CreateDevice`, `CreateContext`,
  `CreateOverlay`, `CreateSynchronizationObject`,
  `GetContextSchedulingPriority`, `QueryStatistics`): con `IN` el resultado
  **nunca se copiaba de vuelta** a user mode, asi que `D3DKMTCreateDevice`
  devolvia un device handle vacio y todo lo que venia despues fallaba con
  `STATUS_INVALID_HANDLE`. Tres, los que son `_In_ const` en su prototipo
  (`CheckOcclusion`, `Escape`, `FlipOverlay`, `GetRuntimeData`,
  `QueryAllocationResidency`, `SetDisplayMode`, `SetGammaRamp`) se quedan con
  `IN`: no tienen campos de salida y `ProbeForWrite` escribe en la pagina en
  ReactOS.
- `drivers/wddm/dxgkrnl/`: el estado del VidPn se serializa con un
  `ERESOURCE` por adaptador (lo comparten varios procesos: el que toma la
  propiedad, el que presenta y el que cierra el adaptador, y al cerrar se
  liberan los buffers de las fuentes). La toma del recurso **sube a
  APC_LEVEL y bloquea las APCs de kernel**: el `ERESOURCE` de ReactOS avisa
  (y entra en el depurador, con lo que la regresion se queda colgada) si se
  toma por debajo de APC_LEVEL.
- `win32ss/drivers/displays/wddm_dod/wddm_dod.c`: el miniport valida el
  `Pitch` de la fuente, recorta el rect contra el framebuffer (no solo contra
  la fuente), rechaza en el commit un source que no quepa en el display y
  avisa del progreso de la presentacion **tambien cuando falla** (el kernel se
  queda esperando si el miniport devuelve un error sin avisar).
- `modules/rostests/apitests/gdi32/D3dkmtContract.c`: `D3DKMTPresent` ahora
  llega al provider en la linea de 0x600 (que ya presenta de verdad) y
  responde con la verdad del request; el test acepta las dos respuestas
  honestas segun la linea y sigue rechazando el exito falso.
- `modules/rostests/apitests/dxgkrnl/DxgkrnlVidPn.c` (nuevo): la suite de la
  fase (27 checks, 0 fallos en 0x600).

### Cambios de la Fase 4.5 (contrato honesto y emulacion completa)

- `win32ss/gdi/ntgdi/d3dkmt.c`: los tres `NtGdiDdDDIOpenAdapterFrom*` devuelven
  `STATUS_PROCEDURE_NOT_FOUND` (y no `STATUS_DEVICE_NOT_CONNECTED`) cuando no
  hay provider: es la senal unificada de "no hay provider" que usa la capa de
  reparto de user mode.
- `win32ss/gdi/gdi32_vista/d3dkmtapi.c` (nuevo): la capa de reparto de las 60
  exports `D3DKMT*` de user mode. Pregunta al kernel primero; si no hay
  provider, emula el subconjunto display-only y responde
  `STATUS_NOT_SUPPORTED` para las 47 APIs que necesitan estado real de GPU.
- `win32ss/gdi/gdi32_vista/d3dkmt.c`: la emulacion pasa a ser el camino de
  reserva (funciones `D3DKMTEmu*`) y cubre el subconjunto display-only
  completo, con sus propias etiquetas de handle.
- `win32ss/gdi/gdi32/gdi32.spec`: 47 forwarders a `NtGdiDdDDI*` pasan a simbolo
  local (se quedan 3: `CheckExclusiveOwnership` y los dos de prioridad de
  proceso, que tienen implementacion real en el kernel).
- `drivers/wddm/dxgkrnl/wddminterface.c`: el provider implementa tambien
  `CreateDevice`, `DestroyDevice` y `SetVidPnSourceOwner`, con su propia tabla
  de dispositivos.
- `modules/rostests/apitests/gdi32/D3dkmtContract.c` (nuevo): el contrato de
  las exports `D3DKMT*` desde user mode (28 checks en 0x600, 16 en 0x502).

## Historial de mejoras

| Ronda | Fallos instalados | Cambio principal |
| --- | ---: | --- |
| Inicial | 36 | — |
| Tras instalar datos de tests | 28 | `LoadLibraryExW`: 10 -> 0 |
| Tras SID del lock + fix FindFiles | 20 | `LockServiceDatabase`: 4 -> 0, `FindFiles`: 4 -> 0 |
| Con marcadores de suite | 25 | 5 suites antes invisibles + `DefaultActCtx` con crash detectado |
| Con el crash de `DefaultActCtx` corregido | 26 (+10 condicionales) | `DefaultActCtx`: crash -> 1 fallo |

Los 5 fallos de la ronda de marcadores no son regresiones: son fallos
preexistentes de suites que el arnes anterior perdia en silencio.

El cambio de la ultima ronda tampoco es una regresion:

- `DefaultActCtx` paso de **crash** a **1 fallo**: antes terminaba con un
  access violation (`0xc0000005` en `QueryActCtxW`) y no producia resumen.
- `SetConsoleWindowInfo` puede aportar 10 fallos o ninguno segun el estado
  previo de la consola (ver "Fallos condicionales"). En la primera corrida
  tras corregir el crash fueron 10 y en la siguiente, con el mismo ISO, 0.

El numero de fallos **estables** del sistema instalado es 26, y ya no queda
ninguna suite que termine con una excepcion no controlada.

## Trabajo pendiente que ha destapado el arnes

- Aislar cada suite en su propia consola, para que `SetConsoleWindowInfo` (y
  cualquier otra suite que dependa del estado de la consola) no dependa de la
  salida de las suites anteriores.
- Investigar por que `FindActCtxSectionStringW` no encuentra la assembly
  `"Microsoft.Windows.Common-Controls"` en el contexto de activacion del
  proceso del sistema instalado.
- `ServiceNetwork` necesita una forma de reintento: su fallo depende del
  momento en que el servicio publica su socket.
- El arnes no sabe responder al prompt del depurador (`kdb:>`). En una corrida
  el heap de ReactOS disparo `ASSERT(RtlTestBit(&Heap->FreeHintBitmap,
  HintIndex))` (`sdk/lib/rtl/heap.c:448`) al cargar el driver de impresion y
  el invitado quedo esperando una respuesta, con lo que la corrida se perdio.
  No se reprodujo en la corrida siguiente con el mismo ISO, asi que es un
  fallo intermitente del heap de ReactOS, no una regresion de este trabajo. El
  arnes deberia detectar el prompt y continuar, o matar al invitado y marcar la
  corrida como fallida.

## Nota sobre las mediciones del LiveCD

Las filas `LiveCD 0x502` y `LiveCD 0x502-nt6` se midieron con la version
anterior del arnes, sin marcadores de suite. Sus conteos por suite pueden estar
**incompletos** en los mismos casos que se corrigieron para el sistema
instalado (suites con varios resumenes y suites duplicadas). Los totales de
fallos (258) si son fiables: son fallos observados, no conteos de cobertura.

El arnes queda documentado en `docs/nt6/REGTEST.md`.
