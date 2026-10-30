# Matriz de soporte y estado de la migracion

> Al empezar una sesion nueva (o al cambiar de modelo de IA), lee primero
> `docs/nt6/HANDOFF-AI.md`: es un prompt de traspaso autocontenido con el
> estado verificado, las reglas de trabajo y las trampas del entorno. Se
> actualiza al cerrar cada fase.

Estado a fecha de la ronda 3. Todo lo que se afirma aqui esta verificado con
las tres imagenes (`0x502`, `0x600`, `0x502-nt6`): las tres compilan y
arrancan a userland, y la sesion de la variante NT 6.0 es equivalente a la de
la base 5.2.

Nota de la ronda 4: la afirmacion anterior de que "las tres compilan" era
incorrecta para `0x600`. Al compilar de verdad esa configuracion aparecieron
dos fallos de enlace que solo se manifiestan con el conjunto de exports de
NT 6.0 (la aridad declarada en `kernel32.spec` para
`CheckForReadOnlyResource` y el uso del `GetDC` publico, que en user32 es
solo un forwarder, dentro de `user32_vista/dpi.c`). Los dos estan corregidos y
las tres configuraciones compilan y generan `bootcd.iso` de verdad.

Nota de la ronda 5: la variante NT 6.0 completa (`0x600` + `NT6_PRODUCT_VERSION`
+ `NT6_REGTEST`) tampoco arrancaba: el cargador de setup y la entrada de
arranque que escribe el instalador informaban de la version 5.2, y el kernel 6.0
bugchequeaba con `MISMATCHED_HAL` (0x79) al validar el bloque de parametros del
cargador (`ExpIsLoaderValid`, `ntoskrnl/ex/init.c:770-791`). Corregido en
`boot/freeldr/freeldr/ntldr/setupldr.c` y `base/setup/lib/utils/bldrsup.c`. Con eso la variante NT 6.0 instala, arranca y corre las 69 suites de regresion:
**7966 tests y 27 fallos**, frente a los 7787 tests y 26 fallos de 5.2.

Nota de la ronda 7 (Fase 4.4): win32k **engancha a `dxgkrnl` de verdad**
(`DxStartupDxgkInt()`, CORE-20027). El handshake es por
`IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE` (el driver exige llamante de kernel y
buffer en memoria de kernel), el **marshalling user/kernel lo hace win32k**
(el provider recibe siempre una copia del request en memoria de kernel) y el
provider de `dxgkrnl` devuelve un **token opaco** de adaptador, no un HANDLE de
NT. La suite nueva `D3dkmtOpenAdapter` da **14 checks y 0 fallos**. La linea
base actual es **73 suites, 8002 tests y 27 fallos** en la variante NT 6.0 y
**69 suites, 7780 tests y 27 fallos** en 5.2.

Nota de la ronda 6: evaluado el alcance de la Etapa 4 (graficos) contra los
tres prototipos existentes y corregidos los datos que estaban mal en esta
matriz. Decision tomada: **el driver `dxgkrnl` sera 0x600-only** (no se
compila ni se instala en las builds 0x502, porque la migracion va hacia NT
6.0 y la cabecera WDDM entra por el precompilado de todo win32k). El plan
detallado, con las 6 fases y sus criterios de aceptacion, esta en
`docs/nt6/ETAPA4.md`.

Nota de la ronda 7: ejecutada la **Fase 4.1** de la Etapa 4. El driver
`dxgkrnl.sys` compila, **se instala y arranca** en el sistema 0x600: el
servicio `DXGKrnl` llega a `SERVICE_RUNNING` y el driver imprime su `DriverEntry`
en el log del puerto serie. La prueba es la suite propia del PR
(`modules/rostests/apitests/dxgkrnl/`): **5 checks, 0 fallos**. La regresion
0x600 queda en **70 suites, 7964 tests y 28 fallos** (antes 69/7966/27): el
delta es la suite nueva mas la inestabilidad ya documentada de
`ServiceNetwork`, sin ninguna regresion. La build 0x502 no cambia: ni driver,
ni servicio, ni suite. Queda pendiente la Fase 4.2 (el contrato RDDM↔DxgKrnl
de verdad: `\Device\DxgKrnl` y el IOCTL `IOCTL_VIDEO_DDI_FUNC_REGISTER`).

Nota de la ronda 8: **Fase 4.1 cerrada**. Al ejecutar la regresion completa con
el driver dentro del cabinet, el SCM de ReactOS se caia por una carrera
**pre-existente** (no del trabajo NT6): `SERVICE_IMAGE.dwImageRunCount` se
decrementaba dos veces (al parar el servicio y otra vez al borrar su registro),
con lo que la imagen de un servicio compartido se liberaba mientras otros
servicios seguian apuntando a ella (use-after-free, detectado por el heap de
RTL en `heap.c:507`). **Corregido** en un commit propio (`[NT6] Corrige el
use-after-free de la imagen de servicio en el SCM`) y verificado con **dos
regresiones 0x600 limpias y consecutivas**: 70 suites, 7964 tests, 28 y 27
fallos (la suite `ServiceNetwork` es inestable), `missing=[]`, `crashed=[]`,
sin assert del heap y sin deadlock del `ControlServiceCriticalSection`. La linea
base de 0x502 (69 suites) no se ve afectada. Diagnostico, mecanica, arreglo y
trampas: `docs/nt6/HANDOFF-AI.md` seccion 4.5. Siguiente paso: **Fase 4.2**
(el contrato RDDM↔DxgKrnl de verdad: `\Device\DxgKrnl`, el IOCTL
`IOCTL_VIDEO_DDI_FUNC_REGISTER`, la funcion de entrada `DpiInitialize` y el
operador coma de `displib/Dxgk.c:82-84`).

Nota de la ronda 9: **Fase 4.2 cerrada**. `dxgkrnl` ya sirve el contrato de
`displib`: crea el device `\Device\DxgKrnl` (con su enlace simbolico) en su
`DriverEntry`, atiende `IOCTL_VIDEO_DDI_FUNC_REGISTER` devolviendo la direccion
de `DpiInitialize` (que es el cuerpo que ya existia dentro de `DxgkInitialize`,
extraido tal cual y en cdecl como lo declara `displib`), registra el dispatch
tambien en `IRP_MJ_INTERNAL_DEVICE_CONTROL` (que es el camino que usa
`displib`) y corrige el operador coma de `displib/Dxgk.c`. La prueba es un
**kmtest de kernel** (`modules/rostests/kmtests/dxgkrnl/`), porque el puntero
que devuelve el IOCTL es una direccion de kernel: hace el handshake entero
(cargar, abrir `\Device\DxgKrnl`, IOCTL por los dos caminos, llamar al
puntero) y comprueba que el miniport queda registrado viendo como `dxgkrnl`
invoca su `DxgkDdiAddDevice`: **19 checks, 0 fallos**. La regresion 0x600 queda
en **71 suites, 7983 tests y 27 fallos** (`missing=[]`, `crashed=[]`) y la de
0x502 **no cambia** (69 suites, 7780 tests, 27 fallos): la suite nueva va
guardada en el `.cmd` por la existencia del driver, que en 5.2 no esta. Smoke
0x600: `passed: true`. Siguiente paso: **Fase 4.3**, el miniport RDDM
display-only (`win32ss/drivers/displays/wddm_dod/`), que es la pieza que no
existe en ningun arbol.

Nota de la ronda 10: **Fase 4.3 cerrada**. El miniport RDDM display-only
(`win32ss/drivers/displays/wddm_dod/`, `wddm_dod.sys`) **existe de verdad** y
**se registra con `dxgkrnl`** por el contrato de `displib`: el servicio
`WddmDod` arranca, `displib` habla el IOCTL `IOCTL_VIDEO_DDI_FUNC_REGISTER`,
`DpiInitialize` acepta la version `0x300e` de la ruta KMDOD y `dxgkrnl`
invoca el `DxgkDdiAddDevice` y el `DxgkDdiStartDevice` **del miniport**: las
**dos mitades** hablan en el log del puerto serie (`registrado con dxgkrnl`).
La prueba es un apitest nuevo (`StartWddmDod`, **5 checks, 0 fallos**); la
corrida dirigida de las tres suites de graficos da **29 tests, 0 fallos**. La
regresion 0x600 queda en **72 suites, 7988 tests y 27 fallos**
(`missing=[]`, `crashed=[]`) y la de 0x502 **no cambia** (69 suites, 7780
tests, 27 fallos): el driver y el servicio son 0x600-only y la suite va
guardada en el `.cmd` por la existencia del `.sys`. Smoke 0x600: `passed: true`.

La primera regresion de esta fase, ademas, destapo un **bug pre-existente del
heap de RTL** (`sdk/lib/rtl/heap.c:342`): el heap guarda las clases de tamano
en el bitmap `FreeHintBitmap` y en la lista global `FreeLists`, y los dos se
desincronizaban de forma **intermitente** (2 de 5 corridas). Cuando eso pasa,
la busqueda de la clase mayor devuelve `0xFFFFFFFF` y el codigo escribia
**fuera del heap** (`Heap->FreeHints[0xFFFFFFFF]`), con lo que el heap se
corrompia y la corrida se colgaba con tres asserts. **Corregido**: esa rama
no vuelve a usar un indice de hint invalido y, si el bitmap y la lista estan
desincronizados, el heap **se reconstruye solo**
(`RtlpRebuildFreeList()`). La razon por la que se desincronizan no se ha
identificado. Diagnostico completo: `docs/nt6/HANDOFF-AI.md` seccion 4.6.

La regresion **0x502** destapo ademas una **carrera del SCM** (tambien
pre-existente): el contador de ejecucion de la imagen de un servicio se
modificaba bajo **dos locks distintos** (la seccion critica del control en el
arranque, el lock de la base de datos en la parada), y la imagen se liberaba
mientras otro hilo la usaba. **Corregido** con `ScmStopServiceImage()`: el
contador se lee y se modifica **siempre bajo el `ControlServiceCriticalSection`**
y el paquete `SERVICE_CONTROL_STOP` se envia fuera de ese lock. Con el
arreglo, 0x502 vuelve a la linea base. Diagnostico completo:
`docs/nt6/HANDOFF-AI.md` seccion 4.7. Siguiente paso: **Fase 4.4**,
que win32k enganche a `dxgkrnl` de verdad (`DxStartupDxgkInt()`, CORE-20027).

## Configuraciones

| Nombre | `DLL_EXPORT_VERSION` | Version de producto | Contratos NT 6.0 | Manifiesto |
| --- | --- | --- | --- | --- |
| `0x502` | `0x502` | 5.2.3790 | no | `baseline-0x502.json` |
| `0x600` | `0x600` | 5.2.3790 | no | `baseline-0x600.json` |
| `0x502-nt6` | `0x502` | 6.0.6002 | no | `baseline-0x502-nt6.json` |
| `0x600-nt6` | `0x600` | 6.0.6002 | no | `baseline-0x600.json` (mismo conjunto de exports) |
| `0x600-contracts` | `0x600` | 5.2.3790 | si (probe) | - |

## Lo que funciona

| Area | Estado | Verificacion |
| --- | --- | --- |
| Compilacion reproducible (i386, Debug) | las 4 configuraciones | `ninja bootcd` |
| Arranque hasta modo usuario | las 4 | `tools/nt6/smoke.py` |
| Regresion sobre el sistema instalado | 0x502 y 0x600-nt6 | `tools/nt6/regtest.py --two-stages` |
| Sesion y gestion de servicios | equivalente en 5.2 y 6.0 | `tools/nt6/compare_sessions.py` |
| Version de producto conmutable | 5.2 por defecto, 6.0 opcional | `NT6_PRODUCT_VERSION` |
| Version lie del KSE | operativo por modulo del llamante | kmtest `PsGetVersion` |
| Contratos NT 6.0 del NDK | expresados y verificados | probe `nt6_contract_probe` |
| API sets | redireccion a modulos existentes | test `apisetredir` |
| File-info de Vista (Get/Set) | operativo | apitest `SetFileInformationByHandle` (40 tests, 0 fallos) |
| Enumeracion de recursos y temporizador de Vista | operativo | apitest `VistaResourceAndTimer` (16 tests, 0 fallos) |
| Conversores de descriptor/mascara | operativo (sin expandir grupos) | apitest `ConvertSecurityDescriptor` |
| Driver `dxgkrnl` | instalado y arrancando en 0x600 | apitest `StartDxgKrnl` (5 checks, 0 fallos) |
| Contrato `dxgkrnl` <-> miniport (RDDM) | operativo: `\Device\DxgKrnl` + `IOCTL_VIDEO_DDI_FUNC_REGISTER` + `DpiInitialize` | kmtest `DxgKrnlHandshake` (19 checks, 0 fallos) |
| Miniport RDDM display-only | registrado con `dxgkrnl`: `DxgkDdiAddDevice` + `DxgkDdiStartDevice` invoked de verdad | apitest `StartWddmDod` (5 checks, 0 fallos) |
| win32k enganchado a `dxgkrnl` | handshake por `IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE` + tabla de 50 callbacks + marshalling user/kernel en win32k | apitest `D3dkmtOpenAdapter` (14 checks, 0 fallos) |
| Path de VidPn display-only | `SetVidPnSourceOwner` real: el kernel commitea el VidPn y presenta la fuente contra el miniport, que valida el commit contra su display (640x480x32) y copia al framebuffer | apitest `DxgkrnlVidPn` (27 checks, 0 fallos) + log de serie |
| Path de presentacion con modelo debuffers (R4a) | el kernel entrega al miniport la **superficie por referencia**, con su geometria y los rectangulos, **sin copiar los pixeles** a la pantalla; el miniport la registra y la deja observable | apitest `DxgkrnlPresentSurface` (34 checks, 0 fallos en la regresion 0x600) |
| Propiedades de dispositivo por DEVPKEY | operativas de punta a punta: kernel, servicio PnP, `setupapi` y `cfgmgr32`, con lectura y escritura | apitest `PnpDevProps` (22 checks, 0 fallos en la regresion 0x600) |
| Numeracion de procesadores del kernel | `KeGetProcessorNumberFromIndex` y `KeGetProcessorIndexFromNumber` operativas y exportadas con 0x600 | kmtest `KeProcessorNumber` (14 checks, 0 fallos en la regresion 0x600) |
| Enumeracion de procesadores con grupos | `KeQueryActiveGroupCount`, `KeQueryMaximumGroupCount`, `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCountEx`, `KeQueryGroupAffinity`, `KeGetCurrentProcessorNumberEx` y `KeQueryMaximumProcessorCount` operativas y exportadas con 0x600 | kmtest `KeProcessorGroup` (22 checks, 0 fallos en la regresion 0x600) |
| Afinidad por hilo | `KeSetSystemAffinityThreadEx`, `KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread` y `KeRevertToUserGroupAffinityThread` operativas y exportadas con 0x600, con el contrato de transicion (la llamada de sistema devuelve la afinidad anterior y la de reversa la restaura) | kmtest `KeThreadAffinity` (22 checks, 0 fallos en la regresion 0x600) |
| Nodos de procesador | `KeQueryNodeActiveAffinity`, `KeQueryNodeMaximumProcessorCount`, `KeQueryHighestNodeNumber` y `KeGetCurrentNodeNumber` operativas y exportadas con 0x600, con la afinidad y el contador de los activos del nodo y el rechazo sin excepciones de un nodo inexistente | kmtest `KeProcessorNode` (23 checks, 0 fallos en la regresion 0x600) |
| Relaciones entre procesadores | `KeQueryLogicalProcessorRelationship` operativa y exportada con 0x600, con el contrato de buffer de dos llamadas (sondeo con `Information == NULL` y relleno), una entrada por relacion con su propio `Size`, y el rechazo de la cache y de las relaciones que este arbol no tiene | kmtest `KeLogicalProcessorRelationship` (111 checks, 0 fallos en la regresion 0x600) |
| Avisos de processor hot-add | `KeRegisterProcessorChangeCallback` y `KeDeregisterProcessorChangeCallback` operativas y exportadas con 0x600, con el aviso en dos rondas de los procesadores que ya existen (`KE_PROCESSOR_CHANGE_ADD_EXISTING`), la ronda de fallo cuando el callback informa de un error y el rechazo sin excepciones de un handle invalido | kmtest `KeProcessorChangeCallback` (42 checks, 0 fallos en la regresion 0x600) |
| DPC dirigido a un procesador concreto | `KeSetTargetProcessorDpcEx` operativa y exportada con 0x600, con el rechazo sin excepciones de un grupo que no existe, de un numero fuera de rango, de un procesador apagado y de un puntero nulo, y con el efecto exacto de la legacy (`Dpc->Number` = numero del procesador + `MAXIMUM_PROCESSORS`) | kmtest `KeTargetProcessorDpc` (24 checks, 0 fallos en la regresion 0x600) |
| Estado extendido de los registros | `KeSaveExtendedProcessorState` y `KeRestoreExtendedProcessorState` operativas y exportadas con 0x600, con el round trip real del estado legacy (x87 + SSE), el rechazo sin excepciones de una mascara fuera de la legacy, el rechazo de un puntero nulo en el guardado y la liberacion del area reservada | kmtest `KeExtendedProcessorState` (47 checks, 0 fallos en la regresion 0x600) |

## Desviaciones conocidas

| # | Desviacion | Impacto | Donde |
| --- | --- | --- | --- |
| D1 | El shim KSE "versionlie" no protege al driver NVIDIA: el motor no instala hooks de exportacion | En la variante NT 6.0 el driver ve 6.0 | `docs/nt6/KSE-VERSIONLIE.md` |
| D2 | `ETHREAD` (0x2B0) y `EPROCESS` (0x278) son mas grandes que en Windows NT 6.0 (0x2A0/0x270) | Ninguno mientras el kernel no migre | `docs/nt6/CONTRATOS-NT6.md` |
| D3 | La conversion de ACL no expande los grupos del fiduciario | Puede diferir del resultado de Windows | `docs/nt6/ETAPA2.md` |
| D4 | 348 API sets apuntan a componentes que ReactOS no tiene | Esas API sets no estan disponibles | `docs/nt6/APISETS.md` |
| D5 | Resuelto: el SCM acepta y almacena los niveles 1 a 7 de `ChangeServiceConfig2`/`QueryServiceConfig2` | Ninguno en el contrato del SCM. El token del servicio aun no lleva el SID (hueco 2 de `docs/nt6/ETAPA3.md`) | `docs/nt6/ETAPA3.md` |
| D6 | El nombre normalizado es la ruta NT (`\Device\...`), no `\??\C:\...` | Formato, no contenido | `docs/nt6/ETAPA2.md` |
| D7 | El escritorio del LiveCD no arranca en modo desatendido: el `userinit` del LiveCD espera un dialogo | Resuelto: el modo desatendido (`IsLiveCDHeadless()`) arranca la sesion sin dialogos | `docs/nt6/REGTEST.md` |
| D8 | El error `Class "6.0.2600.2982!Static" not found` al crear las ventanas del shell | Ninguno: user32 lo recupera con el fallback `RegisterClassNameW` de comctl32 | `docs/nt6/REGTEST.md` |
| D9 | La instalacion dejaba las hives del sistema instalado vacias (`CmpNoWrite` en un arranque de setup) | Resuelto: el sistema instalado arranca | `docs/nt6/REGTEST.md` |
| D10 | El OOBE (`syssetup`) del sistema instalado mostraba ventanas modales | Resuelto: en un setup desatendido no muestra dialogos y el arnes corre sobre el sistema instalado | `docs/nt6/REGTEST.md` |
| D11 | El SCM no informa de quien tiene bloqueada la base de datos (`QueryServiceLockStatus` devuelve el propietario nulo) | El que bloquea no se puede saber; el resto de la suite ya pasa | `docs/nt6/BASELINE-TESTS.md` |
| D12 | El runtime RPC no limpia el ultimo error cuando la llamada tiene exito | Resuelto: ahora una llamada RPC correcta deja el ultimo error a ERROR_SUCCESS | `docs/nt6/BASELINE-TESTS.md` |
| D13 | El contexto de activacion implicito usa el manifiesto de los common-controls 5.82 (28 clases, ninguna versionada) | Las clases de comctl32 v6 no se redirigen; el D7 sigue abierto. El manifiesto con la version 6 esta preparado (media/systemcompatible-nt6.manifest) y el access violation de advapi32!GetTrusteeFormA esta corregido (validacion de TrusteeForm en wine/security.c), pero el manifiesto v6 no se activa por defecto pendiente de validacion completa en el entorno de regresion | `docs/nt6/BASELINE-TESTS.md` |
| D14 | Resuelto: la configuracion `0x600` no enlazaba (`CheckForReadOnlyResource@8` no definido, `GetDC@4` sin resolver en `user32_vista/dpi.c`) | Ninguno: ambos fallos de enlace estan corregidos y las tres configuraciones compilan | `docs/nt6/ETAPA2.md` |
| D15 | Resuelto: la variante NT 6.0 completa bugchequeaba con `MISMATCHED_HAL` (0x79) al arrancar: el cargador de setup y la entrada de arranque que escribe el instalador informaban de la version 5.2 a un kernel 6.0 | Ninguno: `setupldr.c` y `bldrsup.c` informan ya de la version del producto que se compilo, y la variante NT 6.0 instala y arranca | `docs/nt6/REGTEST.md` |
| D16 | La maquina de desarrollo **no tiene GPU PCI**: el host no expone ninguna clase `03` en `/sys/bus/pci/devices` y el arnes arranca en `qemu-system-i386 -M pc` sin `-vga`, o sea con el stdvga de QEMU | El segmento R7 (miniport real) **no se puede verificar aqui**. Decidido: la tuberia D3D12 se verifica con **lavapipe** (el host ya tiene `lvp_icd.json`, Vulkan por software) y la GPU fisica (GT 710 con adaptador serie) queda como segunda via, para fidelidad de hardware (rates, fences de reloj, TDR real) | `docs/nt6/WDDM-ROADMAP.md` |
| D17 | `win32u.dll` exporta **375** `NtGdi*` que **nadie importa**, y sus stubs usan `SyscallId=HEX(1000)`, que el kernel no atiende | Decision D-4 del roadmap: se documenta y **no se cablea**. Mover 375 syscalls tiene un radio de impacto enorme y no aporta nada al camino de WDDM | `docs/nt6/WDDM-ROADMAP.md` |
| D18 | El **escritorio no se dibuja por `dxgkrnl`**, y no se puede todavia: ReactOS no tiene compositor ni paso de presentacion del escritorio (GDI escribe directo al framebuffer del driver de display, `win32ss/drivers/displays/vga/vgavideo`), asi que no hay superficie de redireccion que pueda llamar a `NtGdiDdDDIPresent` | La presentacion por el path nuevo la dispara el kernel tras un commit correcto (verificable ✓). La integracion con el compositor pertenece a los segmentos R4/R5 del roadmap | `docs/nt6/WDDM-ROADMAP.md` |
| D19 | El almacen de las propiedades de dispositivo por DEVPKEY es la **clave de instancia del registro** (`HKLM\SYSTEM\CurrentControlSet\Enum\<clase>\<instancia>`), no una base de datos de propiedades del kernel como en Windows Vista | Ninguno para el contrato: el valor que se lee y el que se escribe es el del registro, y el servicio PnP lo expone en modo usuario. La tabla cubre 14 DEVPKEY; las demas dan `STATUS_NOT_SUPPORTED` | `docs/nt6/ETAPA5.md` seccion 2.4 |
| D20 | El RPC del servicio PnP solo transfiere **64 KB** por llamada (`PNP_MAX_PROP_SIZE` = 65534), frente al limite de 1 MB del kernel | Una propiedad mas grande que 64 KB no se puede leer: el cliente limita el tamano que anuncia y devuelve `ERROR_INVALID_DATA` (`CR_INVALID_DATA`) en vez de `ERROR_INSUFFICIENT_BUFFER` con un tamano que no se puede pedir. Ninguna de las 14 DEVPKEY del arbol llega a ese tamano | `docs/nt6/ETAPA5.md` seccion 2.7 |
| D21 | La convencion de tamanos del IDL del RPC PnP no es uniforme: la operacion 13 (`PNP_GetDeviceRegProp`) usa `size_is(*pulTransferLen)` y la 65 (`PNP_GetDevicePropertyData`) usa `size_is(*pulLength)` | Ninguno: cada operacion usa exactamente el puntero que su IDL declara como `size_is`, y los clientes in-tree envian el mismo valor en los dos punteros. No se unifica para no cambiar el protocolo de una operacion preexistente | `docs/nt6/ETAPA5.md` seccion 2.7 |
| D22 | `CM_Locate_DevNodeW()` copia el id de instancia a `WCHAR DeviceIdBuffer[MAX_DEVICE_ID_LEN]` con `lstrcpyW()`, sin comprobar la longitud (fallo preexistente, ajeno a la rebanada de DEVPKEY) | Un id de instancia de exactamente `MAX_DEVICE_ID_LEN` caracteres desborda ese buffer de pila. **No se arregla en esta rebanada**; queda anotado como riesgo | `dll/win32/setupapi/cfgmgr.c` |
| D23 | ReactOS **no tiene grupos de procesadores**: la numeracion de procesadores del kernel usa siempre el grupo 0, y un `PROCESSOR_NUMBER` con otro grupo es un numero invalido | En Windows 7 con mas de 64 procesadores hay grupos de verdad, y la numeracion de un procesador mayor de 64 no cabe en un `UCHAR`. Con la decision actual, `KeGetProcessorNumberFromIndex` solo da indices validos por debajo de 64 | `docs/nt6/ETAPA6.md` seccion 2.3 |
| D24 | El centinela de error de `KeGetProcessorIndexFromNumber` es `MAXIMUM_PROCESSORS` **del arbol** (32 en x86, porque `KAFFINITY` es de 32 bits), no el 64 del WDK de Windows | Un cliente que compare contra el 64 del WDK no detecta el error. El valor de retorno del arbol es coherente con su propia `KAFFINITY` | `docs/nt6/ETAPA6.md` seccion 2.3 |
| D25 | Las primitivas de la familia de procesadores con grupos (`KeGetProcessorNumberFromIndex`, `KeGetProcessorIndexFromNumber`, `KeQueryActiveGroupCount`, `KeQueryMaximumGroupCount`, `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCountEx`, `KeQueryGroupAffinity` y `KeGetCurrentProcessorNumberEx`) son **APIs de Windows 7** en el SDK de Windows (estan bajo `#if (NTDDI_VERSION >= NTDDI_WIN7)`), pero el proyecto solo tiene dos conjuntos de exportaciones (`0x502` y `0x600`) | Se exportan con `-version=0x600+`, o sea que una imagen que se presenta como NT 6.0 las tiene y la de 5.2 no. El WDF del arbol es el unico consumidor in-tree que las llama (y las busca por nombre, asi que exportarlas cambia su comportamiento: D26) | `docs/nt6/ETAPA6.md` seccion 2.3 |
| D26 | `KeQueryActiveProcessorCountEx` y `KeQueryMaximumProcessorCountEx` aceptan el valor especial `ALL_PROCESSOR_GROUPS` (`0xFFFF`) y devuelven la suma de todos los grupos, como en Windows; con un solo grupo es el mismo valor que el del grupo 0. `KeQueryGroupAffinity` **no** lo acepta y devuelve 0 | Sin ese caso, el WDF del arbol (`sdk/lib/drivers/wdf/kmdf/src/core/fxbugcheckcallback.cpp:1038`) recibe 0 de `KeQueryMaximumProcessorCountEx(ALL_PROCESSOR_GROUPS)`, reserva 0 bytes y el kernel cae en la asercion `NumberOfBytes != 0` de `ExAllocatePoolWithTag` al cargar `cdrom.sys`. Exportar una API cambia el comportamiento de los consumidores in-tree que la buscan por nombre | `docs/nt6/ETAPA6.md` seccion 3.3 |
| D27 | `KeMaximumProcessors` estaba definida solo bajo `CONFIG_SMP`, pero el LiveCD de la regresion arranca el kernel **monoprocessor** (`ntoskrnl.exe`, el que reporta "1 System Processor") | La variable se define ahora en todas las configuraciones, porque `KeQueryMaximumProcessorCount` y `KeQueryMaximumProcessorCountEx` tienen que poder devolverla. Su valor sigue siendo `MAXIMUM_PROCESSORS` | `docs/nt6/ETAPA6.md` seccion 3.3 |
| D28 | `KeQueryMaximumProcessorCount` es una API **anterior a Windows 7** (esta en el bloque legado `SINGLE_GROUP_LEGACY_API` de `sdk/include/xdk/kefuncs.h`), pero el proyecto solo tiene dos conjuntos de exportaciones | Va con `-version=0x600+` como las otras seis, porque el criterio de la rebanada es que el conjunto de exports de 5.2 **no cambia**. Un consumidor que esperaria encontrarla en el kernel de 5.2 no la encuentra | `docs/nt6/ETAPA6.md` seccion 3.3 |
| D29 | Un `Group != 0` en `KeSetSystemGroupAffinityThread` o en `KeRevertToUserGroupAffinityThread` se **rechaza sin excepciones y sin hacer nada**: no se toca la afinidad anterior del llamador, ni `Thread->Affinity`, ni `SystemAffinityActive` | La funcion devuelve `VOID`, asi que no puede devolver un estado, y una excepcion en una API del kernel llamada desde un driver acabaria en un bugcheck del invitado. El rechazo es un `if` normal, **no** un `ASSERT`, asi que el comportamiento es el mismo con el kernel de depuracion y con el de produccion. En Windows 7 con grupos de verdad el grupo 1 si existe | `docs/nt6/ETAPA6.md` seccion 4.3 |
| D30 | Las variantes `Ex` y de grupo (`KeSetSystemAffinityThreadEx`, `KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread` y `KeRevertToUserGroupAffinityThread`) aceptan hasta `DISPATCH_LEVEL`, aunque el SDK de Windows las anote hasta `APC_LEVEL` | Ninguno: el propio kernel las llama a ese nivel (`ntoskrnl/ke/dpc.c`, `ntoskrnl/ke/clock.c`, `ntoskrnl/ke/i386/irqobj.c`), igual que las legacy. Ser mas permisivo que el SDK no rompe a nadie que lo respete | `docs/nt6/ETAPA6.md` seccion 4.3 |
| D31 | Un nodo distinto de 0 en `KeQueryNodeActiveAffinity` se **rechaza sin excepciones y sin hacer nada**: no se escribe ni la afinidad ni el contador, que se quedan como los dejo el llamador | La funcion devuelve `VOID`, asi que no puede devolver un estado, y una excepcion en una API del kernel llamada desde un driver acabaria en un bugcheck del invitado. El rechazo es un `if` normal, **no** un `ASSERT`, asi que el comportamiento es el mismo con el kernel de depuracion y con el de produccion. `KeQueryNodeMaximumProcessorCount` si puede devolver un estado, y por eso devuelve 0. En Windows 7 con nodos de verdad el nodo 1 si existe | `docs/nt6/ETAPA6.md` seccion 5.3 |
| D32 | `KeQueryNodeMaximumProcessorCount(0)` devuelve la **capacidad** del nodo (`KeMaximumProcessors`), no el numero de procesadores activos | Es el mismo criterio que `KeQueryMaximumProcessorCountEx(0)` (D25) y deja la pareja (maximo, activo) coherente con la de los grupos: el maximo es la capacidad y el activo es lo que hay encendido, que es lo que da `KeQueryNodeActiveAffinity`. En Windows 7 con nodos de verdad, el nodo 0 tiene capacidad para un grupo entero (64 procesadores en x64) aunque solo haya algunos encendidos | `docs/nt6/ETAPA6.md` seccion 5.3 |
| D33 | Las dos primitivas de nodos que estaban en la biblioteca estatica `ntoskrnl_vista` (`KeQueryHighestNodeNumber` y `KeGetCurrentNodeNumber`) se **mueven al kernel**, que es quien las exporta. Las copias estaticas se quedan **solo en la linea de 5.2** | El `.spec` es lo que decide que se exporta, asi que hasta ahora el kernel tenia el codigo enlazado pero no lo exportaba, y los drivers en-tree usaban la copia estatica. El kernel de 5.2 **no** exporta estas APIs (el conjunto de exports de 5.2 no cambia) y `classpnp` las llama **por enlace**, no por nombre, asi que sin las copias estaticas la build de 5.2 no enlaza: `undefined reference to KeQueryHighestNodeNumber@0`. Las copias se compilan por eso solo con `DLL_EXPORT_VERSION < 0x600` | `docs/nt6/ETAPA6.md` seccion 5.8 |
| D34 | La llamada de sondeo de `KeQueryLogicalProcessorRelationship` (la que se hace con `Information == NULL`) devuelve `STATUS_INFO_LENGTH_MISMATCH`, **como documenta Microsoft**, y no `STATUS_BUFFER_TOO_SMALL` | Ninguno para un consumidor escrito contra Windows: la pagina de Microsoft Learn de la funcion dice que el sondeo "writes the required buffer size to *Length and returns STATUS_INFO_LENGTH_MISMATCH", y el ejemplo del WDK comprueba ese codigo con `NT_ASSERT`. Con el borrador de esta rebanada (que pedia `STATUS_BUFFER_TOO_SMALL`) un consumidor de Windows veria un estado que no espera | `docs/nt6/ETAPA6.md` seccion 6.3 |
| D35 | Con el buffer **demasiado pequeno**, `KeQueryLogicalProcessorRelationship` devuelve `STATUS_BUFFER_TOO_SMALL` y escribe el tamano que hace falta, en vez del `STATUS_INFO_LENGTH_MISMATCH` que usa Windows para ese caso | Windows usa el mismo codigo para el sondeo y para el buffer pequeno; aqui se distinguen los dos casos. Los dos son estados de fallo, asi que un consumidor que compruebe `NT_SUCCESS` no nota la diferencia, pero uno que compare con `STATUS_INFO_LENGTH_MISMATCH` en la segunda llamada si la nota | `docs/nt6/ETAPA6.md` seccion 6.3 |
| D36 | El arbol **no tiene topologia de CPU**: no hay deteccion de SMT, ni de nucleos, ni de paquetes, ni de caches. La semantica de las relaciones es "un nucleo por procesador" (la mascara de `RelationProcessorCore` es la de **un** solo procesador), "un paquete" (la de `RelationProcessorPackage` es la de **todos**), "un grupo" y "un nodo", y `RelationCache` se rechaza con `STATUS_NOT_SUPPORTED` | Un consumidor que espere SMT, varios paquetes, varios dies o la topologia de cache no la encuentra. La topologia de cache no se expone al kernel en este arbol: solo hay `ntoskrnl/ke/x86x64/cpuinfo.c`, que usa CPUID para el comando del depurador `cpuinfo` y no es una API del kernel | `docs/nt6/ETAPA6.md` seccion 6.3 |
| D37 | `RelationProcessorDie`, `RelationNumaNodeEx`, `RelationProcessorModule` y cualquier valor de `LOGICAL_PROCESSOR_RELATIONSHIP` desconocido se rechazan con `STATUS_INVALID_PARAMETER` | En Windows esas relaciones existen (los dies, los modulos y los nodos extendidos), pero este arbol no tiene ninguna de las tres, asi que no hay nada que informar. El rechazo es un `if` normal, sin excepciones y sin `ASSERT` | `docs/nt6/ETAPA6.md` seccion 6.3 |
| D38 | Los contadores de `PROCESSOR_GROUP_INFO` (`MaximumProcessorCount` y `ActiveProcessorCount`) son `UCHAR`, asi que el truncado es **explicito** en el codigo del kernel (`(UCHAR)KeMaximumProcessors` y `(UCHAR)KiCountActiveProcessors()`) y lo comprueba la prueba | `KeMaximumProcessors` es 32 en x86 y 64 en x64, y los dos caben en un `UCHAR`, asi que el truncado no pierde nada hoy. Si el arbol llegara a mas de 255 procesadores por grupo, el valor reportado se truncaria | `docs/nt6/ETAPA6.md` seccion 6.3 |
| D39 | El campo `Size` de cada entrada de `SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX` es la **cabecera** (`Relationship` + `Size`) mas la **carga util** de esa entrada, no el `sizeof` de la union entera | Es lo que hace Windows: una entrada de nucleo mide la cabecera mas `sizeof(PROCESSOR_RELATIONSHIP)`, y la de grupo la cabecera mas `sizeof(GROUP_RELATIONSHIP)`. Medirlo con `sizeof` y no a mano evita que el tamano se desincronice del de las estructuras | `docs/nt6/ETAPA6.md` seccion 6.3 |
| D40 | El kernel rellena el contexto de la notificacion de los avisos de processor hot-add (`KE_PROCESSOR_CHANGE_NOTIFY_CONTEXT`) con el layout del **nivel de SDK de la API** (`NTDDI_WS08` = `NTDDI_WIN7`), que **incluye** el miembro `ProcNumber` (16 bytes), aunque la estructura que ve el propio kernel (compilado con `_WIN32_WINNT=0x502`) no lo tenga (12 bytes) | Ninguno para el llamante: el prototipo de `KeRegisterProcessorChangeCallback` y el miembro `ProcNumber` estan detras de la **misma** guarda de version (`NTDDI_VERSION >= NTDDI_WS08` y `>= NTDDI_WIN7`, las dos `0x06010000`), asi que cualquier llamante que pueda llamar a la API espera la estructura de 16 bytes. El kernel define su propio layout de 16 bytes (`KI_PROCESSOR_CHANGE_NOTIFY_CONTEXT`) y le pasa el puntero; el driver de la suite lo comprueba con `C_ASSERT` (`sizeof == 16` y `ProcNumber` en el offset 12) | `docs/nt6/ETAPA6.md` seccion 7.3 |
| D41 | Este kernel **no tiene processor hot-add**: `KeNumberProcessors` y `KeActiveProcessors` se fijan en el arranque y no cambian. El aviso de un procesador **nuevo** (la pareja `KeProcessorAddStartNotify` / `KeProcessorAddCompleteNotify` fuera del camino del registro) **no llega nunca** | Un consumidor que se registre para enterarse de que se anade un procesador se queda esperando. El camino de `KE_PROCESSOR_CHANGE_ADD_EXISTING` (los procesadores que ya existen, en dos rondas) si funciona, y es el unico que se puede ver en este arbol | `docs/nt6/ETAPA6.md` seccion 7.3 |
| D42 | `KeDeregisterProcessorChangeCallback` con un handle que **no** es del kernel (o `NULL`) **no hace nada**: ni excepcion, ni estado, ni crash | La funcion devuelve `VOID`, asi que no puede informar del error, y una excepcion en una API del kernel llamada desde un driver acabaria en un bugcheck del invitado (mismo criterio que D29 y D31). El rechazo es un `if` normal, **no** un `ASSERT`. En Windows el handle invalido tambien es un error de programacion, pero el kernel no puede avisar de ello | `docs/nt6/ETAPA6.md` seccion 7.3 |
| D43 | El handle que devuelve `KeRegisterProcessorChangeCallback` es **la propia entrada del registro** (el puntero a su `LIST_ENTRY`), reservada en el pool no paginado con la etiqueta `TAG_KPCC` y liberada al deregistrar | Ninguno: el llamador no puede interpretar el handle, solo lo pasa de vuelta, como en Windows. El registro esta protegido con un spin lock del kernel, y la notificacion se hace **fuera** del lock y en el IRQL del llamante, porque el typedef del callback es `_IRQL_requires_same_` | `docs/nt6/ETAPA6.md` seccion 7.3 |
| D44 | El **grupo** del `PROCESSOR_NUMBER` que se pasa a `KeSetTargetProcessorDpcEx` tiene que ser el **0**: este kernel no tiene grupos de procesadores (D23), asi que un `Group != 0` se rechaza con `STATUS_INVALID_PARAMETER` | La funcion devuelve `NTSTATUS`, asi que puede devolver el error en vez de dejar que el DPC se quede con un destino que no existe. El rechazo es un `if` normal, **no** un `ASSERT`, asi que el comportamiento es el mismo con el kernel de depuracion y con el de produccion. En Windows 7 con grupos de verdad el grupo 1 si existe | `docs/nt6/ETAPA6.md` seccion 8.3 |
| D45 | Un `Dpc == NULL` en `KeSetTargetProcessorDpcEx` se **rechaza con `STATUS_INVALID_PARAMETER`** en vez de tocar memoria nula | La funcion devuelve `NTSTATUS`, asi que puede informar del error, y una excepcion en el kernel acabaria en un bugcheck del invitado (mismo criterio que D29, D31 y D42). En Windows el puntero nulo se tocaria y el proceso terminaria en un crash | `docs/nt6/ETAPA6.md` seccion 8.3 |
| D46 | El **numero** del procesador que se pasa a `KeSetTargetProcessorDpcEx` tiene que ser el de un procesador **activo** (su bit tiene que estar puesto en `KeActiveProcessors`): un procesador apagado no puede ejecutar un DPC, asi que se rechaza con `STATUS_INVALID_PARAMETER` | La comprobacion se hace con la mascara de los activos, no con `MAXIMUM_PROCESSORS`: en este arbol hay 32 processors posibles pero solo estan encendidos los que el arranque ha iniciado. Un consumidor que dirige un DPC a un processor apagado recibe un estado de error en vez de un DPC que no se ejecutaria nunca | `docs/nt6/ETAPA6.md` seccion 8.3 |
| D47 | `KeSaveExtendedProcessorState` con `XStateSave == NULL` se **rechaza con `STATUS_INVALID_PARAMETER`**, y la comprobacion va **antes** de la de la mascara, asi que una llamada con mascara 0 y puntero nulo tambien se rechaza. `KeRestoreExtendedProcessorState` con puntero nulo **no hace nada** | La funcion de guardado devuelve `NTSTATUS`, asi que puede informar del error, y una excepcion en el kernel acabaria en un bugcheck del invitado (mismo criterio que D29, D31, D42 y D45). La de restauracion devuelve `VOID`, asi que no puede informar: el rechazo es silencioso, con un `if` normal y **sin** `ASSERT` | `docs/nt6/ETAPA6.md` seccion 9.3 |
| D48 | Las caracteristicas **fuera de la legacy** (AVX, MPX, AVX-512, AMX...) se rechazan con `STATUS_NOT_SUPPORTED` en `KeSaveExtendedProcessorState` | Este kernel **no implementa XSAVE**: solo detecta y configura las caracteristicas en amd64 (`ntoskrnl/ke/amd64/xstate.c`), y en i386 no hay soporte siquiera. Es una desviacion **honesta**: la funcion dice lo que no puede hacer en vez de fingir que ha guardado el estado. En Windows estas primitivas si guardan el estado extendido completo | `docs/nt6/ETAPA6.md` seccion 9.3 |
| D49 | El estado legacy se guarda con `FXSAVE`, que guarda **siempre** el x87 y el SSE juntos, asi que una mascara con solo uno de los dos bits legacy guarda los dos; el contexto se limpia **despues** de restaurar, y un contexto que no sea legacy o cuya area no sea la que reservo el kernel se **ignora** (no se restaura y no se libera) | Ninguno para el uso normal (la pareja de Windows hace lo mismo con el contexto). El contexto se limpia para que un segundo `KeRestoreExtendedProcessorState` del mismo contexto no libere dos veces la misma area, y el area se comprueba contra la reserva (con un valor magico) para que un contexto fabricado por el llamante no haga que el kernel libere un puntero arbitrario | `docs/nt6/ETAPA6.md` seccion 9.3 |
| D50 | El area que recibe el llamador contiene el estado legacy en el **formato del FXSAVE** (los registros x87 en huecos de 10 bytes) y no en el del XSAVE (huecos de 16 bytes y cabecera de 64 bytes), y la cabecera del area se deja a cero | Este kernel no implementa la instruccion `XSAVE`, asi que no puede producir un area con el formato del XSAVE. Un driver que interprete el area con el layout del XSAVE leeria mal los registros x87. El contexto **no se puede copiar** (una copia liberaria la misma area dos veces) y el estado tiene que restaurarse **en el mismo hilo** que lo guardo | `docs/nt6/ETAPA6.md` seccion 9.3 |
| D51 | El DDI del miniport para la presentacion por superficies es una **extension de ReactOS** (`DxgkDdiPresentSurface`, con `DXGKARG_PRESENT_SURFACE`), no el `DxgkDdiPresent` de Windows | `DXGKARG_PRESENT` no esta **definida** en el SDK de este arbol (solo declarada) y el `DxgkDdiPresent` de Windows es el DDI de un miniport **con GPU**, con un contrato (comando de presentacion, listas de planos, sincronizacion con la GPU) que un miniport display-only no puede cumplir. La extension conserva el nombre y la idea de Windows sin inventar un contrato de GPU: es una desviacion consciente y documentada | `docs/nt6/ETAPA6.md` seccion 10.3 |
| D52 | El kernel **no copia** la superficie: se la entrega al miniport **por referencia**, con su geometria y los rectangulos. Por eso el miniport **no la escanea**: es memoria del usuario y tocarla en modo kernel seria un fallo; lo que hace es registrarla | El escaneo real de la superficie es trabajo del compositor (R4b, E6.11). En Windows, con un miniport con GPU, el kernel tampoco copia los pixeles: los entrega en un comando de presentacion y es el driver quien los copia a la memoria de video. Aqui se reproduce esa division: la copia la hace quien escanea, no el kernel | `docs/nt6/ETAPA6.md` seccion 10.3 |
| D53 | `D3DKMTGetPresentHistory` y `D3DKMTFlipOverlay` contestan `STATUS_NOT_SUPPORTED` en vez de `STATUS_PROCEDURE_NOT_FOUND` | **El estado que ve el usuario no cambia**: la emulacion de `gdi32` traduce `STATUS_PROCEDURE_NOT_FOUND` a `STATUS_NOT_SUPPORTED`, asi que las dos respuestas le llegan igual (y el apitest `D3dkmtContract` sigue verde). Lo que cambia es que el kernel deja de fingir que no conoce la llamada: ahora sabe que no hay overlays (la creacion de overlays no esta implementada) y que no hay modelo de flip ni compositor, asi que no hay historico que dar | `docs/nt6/ETAPA6.md` seccion 10.3 |

## Fases del plan

| Etapa | Estado | Notas |
| --- | --- | --- |
| 0 — Inventario y congelacion | hecha | baseline, inventario, smoke |
| 1 — Contratos NT 6.0 y compatibilidad dual | hecha | selector, probe, catalogo, version gate |
| 2 — Bibliotecas de usuario | empezada | 5 familias de API de Vista; 114 stubs de kernel32 y 120 de advapi32 siguen abiertos |
| 3 — Servicios y subsistemas | auditada | sesion verificada; 5 huecos de contrato documentados |
| 4 — Subsistema grafico | en curso | APIs DPI de user32_vista implementadas (GetDpiForSystem, GetDpiForWindow, IsProcessDPIAware, SetProcessDPIAware, SetProcessDpiAwarenessContext, GetProcessDpiAwarenessInternal, SetProcessDpiAwarenessInternal, GetDpiForMonitorInternal, LogicalToPhysicalPoint). La tabla de syscalls de win32k (`win32ss/w32ksvc32.h`) declara **57** entradas `GdiDdDDI*`: 55 implementadas en `win32ss/gdi/ntgdi/d3dkmt.c` y 2 en `win32ss/reactx/ntddraw/d3dkmt.c`. Las **Fases 4.1, 4.2 y 4.3 estan cerradas** y con ellas el driver, el contrato con el miniport y el miniport display-only. La **Fase 4.4 esta cerrada**: `DxStartupDxgkInt()` (CORE-20027) ya no es un stub vacio, win32k pide la tabla de callbacks por `IOCTL_VIDEO_DDI_FUNC_GET_INTERFACE` y **toda** llamada D3DKMT pasa por un provider (los 44 forwarders genericos con las macros `DXG_FORWARD_IN`/`DXG_FORWARD_INOUT`, que ademas hacen el marshalling user/kernel; los que necesitan rebote explicito, con rebote). El provider de `dxgkrnl` (`drivers/wddm/dxgkrnl/wddminterface.c`) devuelve un **token opaco** de adaptador (no un HANDLE de NT) y `STATUS_PROCEDURE_NOT_FOUND` para lo que todavia no implementa, que es lo que deja trabajar a la emulacion de user mode de `gdi32_vista`. De las 60 exports user-mode `D3DKMT*` de `gdi32.spec` (`-version=0x600+`), 8 tienen emulacion propia y las demas llegan al kernel. La **Fase 4.5 esta cerrada** y hace el reparto por API ("dxgkrnl o emulacion"): el codigo vive en el fuente compartido `win32ss/gdi/gdi32_vista/d3dkmtapi.c` (wined3d importa las 9 de `gdi32_vista.dll` por nombre), cada export pregunta al kernel primero y solo recurre a la emulacion cuando el kernel contesta `STATUS_PROCEDURE_NOT_FOUND` o `STATUS_DEVICE_NOT_CONNECTED`. El subconjunto display-only se emula (10 APIs: las 8 con syscall mas `QueryVideoMemoryInfo` y `CheckVidPnExclusiveOwnership`, que no tienen syscall y se responden en user mode) y el subconjunto que necesita estado real de GPU responde `STATUS_NOT_SUPPORTED` (47 APIs), que dice "este sistema no puede hacer eso" en vez del ambiguo "nadie lo implemento". La **Fase 4.6 esta cerrada**: `docs/nt6/WDDM-ROADMAP.md` es el plan de largo plazo con el punto de partida verificado (9 de 50 callbacks del provider implementados, 7 `DxgkDdi*` en el miniport, y el hecho de que ni win32k ni dxgkrnl usan todavia el path de presentacion), las decisiones tomadas (D3D12 por `vkd3d-proton` + ICD de Vulkan sobre WDDM, R7 verificado con lavapipe, `win32u` documentado) y la **Fase 5.1 = R0 (VidPn propio)** como siguiente paso ejecutable. La **R4a** (el path de presentacion display-only con **modelo de buffers**: el kernel entrega la superficie al miniport **por referencia**, sin copiar los pixeles a la pantalla) esta **cerrada** con la rebanada **E6.10** de la Etapa 6 (`docs/nt6/ETAPA6.md` seccion 10), con la suite propia `DxgkrnlPresentSurface` (34 checks, 0 fallos); queda la **R4b** (el handover con el compositor de `milcore`), la **R5** (el ownership exclusivo real) y la **R7** (la GPU de verdad). Plan de ejecucion en `docs/nt6/ETAPA4.md` |
| 5 — Controladores y servicios del ejecutivo | empezada | La **Fase 5.1 (R0) esta cerrada**: `dxgkrnl` tiene un gestor de VidPn por adaptador (`drivers/wddm/dxgkrnl/dxgvidpn.c`), `SetVidPnSourceOwner` commitea el VidPn y presenta la fuente, el miniport valida el commit contra su display real y copia al framebuffer, y el apitest propio `DxgkrnlVidPn` lo comprueba. De paso se corrigieron tres fallos de fondo: el cast roto de `displib` (hacia que `CommitVidPn` y `PresentDisplayOnly` se leyeran en offsets equivocados), el marshalling de los syscalls D3DKMT (no copiaba el resultado de vuelta y el kernel y user mode median el struct de forma distinta: 64 bytes contra 36), y el `ERESOURCE` del estado del VidPn (ReactOS lo exige por encima de `APC_LEVEL`; por debajo, la regresion se cuelga en el depurador). La **R1** (allocations) ya esta cerrada (Fase 5.2): cuatro de los seis callbacks de allocations los implementa el kernel (`drivers/wddm/dxgkrnl/dxgalloc.c`), con la memoria que reserva el kernel para las allocations sin memoria del usuario, la residency que responde con verdad (`RESIDENTINSHAREDMEMORY` o `NOTRESIDENT`, porque en este camino no hay memoria de video) y sin fugas (apitest propio `DxgkrnlAlloc`, 17 checks, 0 fallos); `OpenResource` y `QueryResourceInfo` siguen en `STATUS_NOT_SUPPORTED` porque son el camino del global share. La **R2** (sincronizacion) ya esta cerrada (Fase 5.3): los cuatro callbacks de los objetos de sincronizacion los implementa el kernel (`drivers/wddm/dxgkrnl/dxgsync.c`), con timeout y cancelacion correctos desde user mode (apitest propio `DxgkrnlSync`, 19 checks, 0 fallos). Ademas, la **rebanada de propiedades de dispositivo por DEVPKEY** (la primera de la Etapa 5 del plan, `docs/nt6/ETAPA5.md`) esta **cerrada**: el kernel (`IoGetDevicePropertyData` e `IoSetDevicePropertyData`, con una tabla de 14 DEVPKEY sobre la clave de instancia del registro), el servicio PnP (operaciones 65 y 66 del RPC), `setupapi` (`SetupDiGetDevicePropertyW` y `SetupDiSetDevicePropertyW`) y `cfgmgr32` (`CM_Get_DevNode_PropertyW` y `CM_Set_DevNode_PropertyW`) dan el mismo valor, con ida y vuelta de la escritura, y la suite propia `PnpDevProps` lo comprueba (22 checks, 0 fallos en la regresion 0x600). Las desviaciones que introduce estan en D19 a D22. Siguiente: la maquina de estados de `IRP_MN_START_DEVICE` y el inventario por driver |
| 6 — Migracion del kernel | empezada | La primera rebanada (**E6.1**) esta **cerrada**: el kernel implementa la numeracion de procesadores (`KeGetProcessorNumberFromIndex` y `KeGetProcessorIndexFromNumber`, en `ntoskrnl/ke/processor.c`, exportadas con `-version=0x600+`), con la suite propia `KeProcessorNumber` (kmtest, 14 checks, 0 fallos en la regresion 0x600). La segunda rebanada (**E6.2**) esta **cerrada** tambien: la enumeracion de procesadores con grupos (`KeQueryActiveGroupCount`, `KeQueryMaximumGroupCount`, `KeQueryActiveProcessorCountEx`, `KeQueryMaximumProcessorCountEx`, `KeQueryGroupAffinity`, `KeGetCurrentProcessorNumberEx` y `KeQueryMaximumProcessorCount`), exportadas con `-version=0x600+`, con la suite propia `KeProcessorGroup` (kmtest, 22 checks, 0 fallos en la regresion 0x600). La tercera rebanada (**E6.3**) esta **cerrada** tambien: la **afinidad por hilo** (`KeSetSystemAffinityThreadEx`, `KeRevertToUserAffinityThreadEx`, `KeSetSystemGroupAffinityThread` y `KeRevertToUserGroupAffinityThread`), en `ntoskrnl/ke/thrdobj.c`, exportadas con `-version=0x600+`, con el contrato de transicion (la llamada de sistema devuelve la afinidad anterior y la de reversa la restaura) y con la suite propia `KeThreadAffinity` (kmtest, 22 checks, 0 fallos en la regresion 0x600). La cuarta rebanada (**E6.4**) esta **cerrada** tambien: los **nodos de procesador** (`KeQueryNodeActiveAffinity`, `KeQueryNodeMaximumProcessorCount`, `KeQueryHighestNodeNumber` y `KeGetCurrentNodeNumber`), en `ntoskrnl/ke/processor.c`, exportadas con `-version=0x600+`, con la **migracion** de las dos que estaban en la biblioteca estatica `ntoskrnl_vista` (D33) y con la suite propia `KeProcessorNode` (kmtest, 23 checks, 0 fallos en la regresion 0x600). La quinta rebanada (**E6.5**) esta **cerrada** tambien: las **relaciones entre procesadores** (`KeQueryLogicalProcessorRelationship`), en `ntoskrnl/ke/processor.c`, exportada con `-version=0x600+`, con el contrato de buffer de dos llamadas (el sondeo devuelve `STATUS_INFO_LENGTH_MISMATCH`), una entrada por relacion con su propio `Size` y el rechazo de la cache y de las relaciones que este arbol no tiene, con la suite propia `KeLogicalProcessorRelationship` (kmtest, 111 checks, 0 fallos en la regresion 0x600). La sexta rebanada (**E6.6**) esta **cerrada** tambien: los **avisos de processor hot-add** (`KeRegisterProcessorChangeCallback` y `KeDeregisterProcessorChangeCallback`), en `ntoskrnl/ke/processor.c`, exportadas con `-version=0x600+`, con el aviso en **dos rondas** de los procesadores que ya existen (`KE_PROCESSOR_CHANGE_ADD_EXISTING`), la **ronda de fallo** cuando el callback informa de un error, el handle como la propia entrada del registro y el rechazo sin excepciones de un handle invalido, con la suite propia `KeProcessorChangeCallback` (kmtest, 42 checks, 0 fallos en la regresion 0x600). La septima rebanada (**E6.7**) esta **cerrada** tambien: el **DPC dirigido** (`KeSetTargetProcessorDpcEx`), en `ntoskrnl/ke/dpc.c`, exportada con `-version=0x600+`, con el efecto exacto de la legacy (`Dpc->Number` = numero del procesador + `MAXIMUM_PROCESSORS`) y con el rechazo sin excepciones de un grupo que no existe, de un numero fuera de rango, de un procesador apagado y de un puntero nulo, con la suite propia `KeTargetProcessorDpc` (kmtest, 24 checks, 0 fallos en la regresion 0x600). Las desviaciones D23-D46 documentan que el arbol no tiene grupos de procesadores, que el centinela de error es `MAXIMUM_PROCESSORS` del arbol, el caso `ALL_PROCESSOR_GROUPS` que exige el WDF, que `KeMaximumProcessors` tiene que existir en todas las configuraciones, el rechazo sin excepciones de un grupo inexistente (D29), el nivel de IRQL mas permisivo de las variantes `Ex` y de grupo (D30), el rechazo sin excepciones de un nodo inexistente (D31), que el maximo de un nodo es su capacidad y no el numero de activos (D32), la migracion de la biblioteca estatica al kernel (D33), el codigo de estado del sondeo de las relaciones (D34), el del buffer demasiado pequeno (D35), la ausencia de topologia de CPU (D36), el rechazo de los dies, los modulos y los nodos extendidos (D37), el truncado explicito a `UCHAR` de los contadores de grupo (D38) y el significado del `Size` de cada entrada (D39), el layout del contexto de la notificacion (D40), la ausencia de processor hot-add (D41), el rechazo sin excepciones de un handle invalido (D42) y el handle como la propia entrada del registro (D43), el grupo obligatorio del DPC dirigido (D44), el rechazo de un DPC nulo (D45) y la exigencia de que el procesador destino este activo (D46), el rechazo de un puntero nulo en el guardado del estado extendido (D47), el rechazo de las caracteristicas fuera de la legacy (D48), el contexto limpio despues de restaurar y el contexto ajeno ignorado (D49) y el formato del FXSAVE en el area del estado extendido (D50). La octava rebanada (**E6.8**) esta **cerrada** tambien: el **estado extendido de los registros** (`KeSaveExtendedProcessorState` y `KeRestoreExtendedProcessorState`), en `ntoskrnl/ke/processor.c`, exportadas con `-version=0x600+`, con el round trip real del estado legacy (x87 + SSE) con `FXSAVE`/`FXRSTOR`, el area alineada a 16 bytes y con un valor magico que permite ignorar un contexto ajeno, y con la suite propia `KeExtendedProcessorState` (kmtest, 0 fallos en la regresion 0x600). El inventario deprimido de la etapa son 37 primitivas `Ke*` declaradas en `sdk/include/xdk/kefuncs.h` que el kernel no exporta, de las cuales E6.1 a E6.8 han cerrado **veintitres**; lo que queda ya no es de la familia de grupos, nodos, relaciones, callbacks de processor, DPC dirigido ni estado extendido: son primitivas de timers, de caches y de contadores de hardware. La rebanada de la cola **E6.10 (R4a)** esta **cerrada** tambien: el **path de presentacion display-only con modelo de buffers** (`drivers/wddm/dxgkrnl/dxgpresent.c`, nuevo), en el que el kernel entrega al miniport la **superficie por referencia**, con su geometria y los rectangulos, **sin copiar los pixeles** a la pantalla, y en el que los cuatro stubs de presentacion (`InvalidateActiveVidPn`, `PollDisplayChildren`, `FlipOverlay` y `GetPresentHistory`) dejan de ser no-ops, con la suite propia `DxgkrnlPresentSurface` (34 checks, 0 fallos en la regresion 0x600). Las desviaciones **D51 a D53** documentan el DDI nuevo del miniport, el modelo de buffers y el codigo de estado de los dos stubs. Ver `docs/nt6/ETAPA6.md` |
| 7 — Integracion y consolidacion | no empezada | |

## Que falta para la siguiente ronda

1. **PC de pruebas con la GT710**: deja de ser bloqueante (ver D16: la
   tuberia D3D12 se verifica con lavapipe sin intervencion) y pasa a ser la
   via de **fidelidad de hardware**: rates de frames reales, fences con reloj
   de hardware y TDR con un cuelgue real. Tambien desbloquea F1 (lie por
   proceso para el componente de modo usuario del driver) y la validacion
   real de D1 y de las fases 4 a 6.
2. **Ejecucion automatizada de los apitests**: ya funciona, tanto en el
   entorno vivo del LiveCD como sobre el sistema instalado (7796 tests, 27 fallos
   estables en 5.2; 8030 tests, 27 fallos en la variante NT 6.0:
   `docs/nt6/BASELINE-TESTS.md`). Queda por mirar esos fallos (que son los que
   no dependen del entorno) y por cubrir las suites que solo existen en la
   variante NT 6.0.
3. **Etapa 2 y 3**: siguen abiertas las 114 APIs de kernel32 y 120 de advapi32
   pendientes, y los huecos de contrato de la Etapa 3. El arnes da el ciclo de
   prueba automatico que faltaba para avanzarlas sin depender del PC de
   pruebas.
4. **Cerrar los stubs de kernel32 y advapi32** (234 en total) por prioridad de
   uso real.
5. **Etapa 4 (graficos)**: las **Fases 4.1, 4.2, 4.3, 4.4 y 4.5 estan
   cerradas** (`dxgkrnl.sys` compila, se instala y arranca en 0x600; suite propia
   5/5; kmtest del handshake 19/19; apitest del miniport 5/5; apitest de la
   apertura de adaptador 14/14; apitest del contrato D3DKMT 28/28; regresion
   74 suites, 8030 tests, 27 fallos, `missing=[]`, `crashed=[]`, sin asserts del
   heap; 0x502 sube a 70 suites, 7796 tests, 27 fallos). El miniport RDDM
   display-only (`win32ss/drivers/displays/wddm_dod/`) ya se registra con
   `dxgkrnl` y recibe su `AddDevice`/`StartDevice`; la costura con `videoprt`
   se resolvio con un **adaptador sintetico** que crea el propio `dxgkrnl`
   (ReactOS no tiene PDO de display para el). Con la 4.4, **win32k engancha a
   `dxgkrnl` de verdad** (`DxStartupDxgkInt()`, CORE-20027): handshake por
   IOCTL, tabla de 50 callbacks, marshalling user/kernel en win32k y un
   provider en `dxgkrnl` que devuelve un token opaco de adaptador. Con la 4.5,
   **el contrato de user mode es honesto y completo**: las 60 exports
   `D3DKMT*` de `gdi32.dll` pasan por una capa de reparto que pregunta al
   kernel primero y, si no hay provider, emula el subconjunto display-only
   (8 APIs) o responde `STATUS_NOT_SUPPORTED` para las 47 que necesitan estado
   real de GPU; el provider de `dxgkrnl` tambien implementa ya el subconjunto
   de dispositivos (`CreateDevice`, `DestroyDevice`, `SetVidPnSourceOwner`) con
   su propia tabla de tokens. Continua con la **Fase 4.6** (documentacion del
   camino a WDDM completo) y con lo que falta de GPU real. El plan completo esta
   en `docs/nt6/ETAPA4.md` y el camino a WDDM completo con GPU en
   `docs/nt6/WDDM-ROADMAP.md`.
6. **`win32u.dll`**: exporta 375 `NtGdi*` pero **nadie lo importa** y sus stubs
   usan `SyscallId=HEX(1000)`, que el kernel no atiende. Decidir si se cablea
   (mover 375 syscalls, radio de impacto enorme) o se deja documentado como no
   funcional.
