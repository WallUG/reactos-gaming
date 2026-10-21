# Auditoria de API sets

## Como funciona la resolucion

1. El LDR de ntdll resuelve el nombre del modulo importado. Si el proceso
   declara una version de compatibilidad de Windows 7 o superior en su
   manifiesto, se activa la redireccion de API sets
   (`dll/ntdll/rtl/libsupp.c`, `LdrpApisetVersion()`), que consulta la tabla
   `sdk/lib/apisets/apisets.table.c`.
2. La tabla mapea cada nombre `api-ms-*` a un **modulo anfitrion**. El LDR
   redirige el nombre del modulo a ese anfitrion y busca ahi la funcion
   importada.
3. Que se active depende de `RosGetProcessCompatVersion()`
   (`sdk/include/reactos/compat_undoc.h`), que lee el PEB: lo rellena el
   apphelp cuando el manifiesto del proceso declara un GUID de compatibilidad
   (`{35138b9a-...}` Win7, `{4a2f28e3-...}` Win8, etc.,
   `dll/ntdll/ldr/ldrinit.c:1723`).

## Hallazgo: la tabla comiteada estaba obsoleta

La tabla del arbol se genero con un mapa de redirecciones antiguo
(`kernel.appcore.dll` -> `kernelbase.dll`), pero el generador actual
(`sdk/lib/apisets/update.py`) ya define:

```python
REDIRECT_HOSTS = {
    'kernelbase.dll': 'kernel32.dll',
    'kernel.appcore.dll': 'kernel32.dll',
    'combase.dll': 'ole32.dll',
    'ucrtbase.dll': 'msvcrt.dll',
    ...
}
```

La tabla comiteada seguia usando `kernelbase.dll` como anfitrion de 277
entradas, **pero en este arbol no existe `kernelbase.dll`**: el modulo se
llama `kernelbase_ros.dll` (`dll/win32/kernelbase/`). Con la tabla tal cual,
cualquier aplicacion que importase `api-ms-win-core-*` (o que hiciese
`LoadLibrary` de ese nombre) recibia `STATUS_DLL_NOT_FOUND` (0xc0000135) al
intentar cargar el anfitrion inexistente.

Medicion sobre la tabla y los modulos presentes en la imagen:

| | Antes | Ahora |
| --- | ---: | ---: |
| Entradas de la tabla | 1076 | 1060 |
| Anfitriones distintos | 269 | 268 |
| Anfitriones que no existen en la imagen | 193 | 192 |
| Entradas afectadas por anfitriones inexistentes | 625 | 348 |

La correccion aplicada (286 entradas redirigidas segun el mapa del generador)
deja el resto en 348 entradas que apuntan a componentes que **ReactOS no
tiene** (`sechost.dll`, `twinapi.appcore.dll`, `windows.storage.dll`, ...): en
esos casos la API set no esta disponible, que es el comportamiento correcto.

## Correccion aplicada

Se aplico el mapa `REDIRECT_HOSTS` del generador a la tabla comiteada:

| Anfitrion | Nuevo anfitrion | Entradas |
| --- | --- | ---: |
| `kernelbase.dll` | `kernel32.dll` | 277 |
| `combase.dll` | `ole32.dll` | 9 |
| `ucrtbase.dll` | `msvcrt.dll` | 1 |

Cada entrada conserva el anfitrion original como comentario, igual que hace
el generador.

## Test

`modules/rostests/apitests/apisetredir/` es un binario de prueba con el
manifiesto de Windows 7 embebido (`CREATEPROCESS_MANIFEST_RESOURCE_ID`), que
es lo que activa la redireccion. Comprueba dos familias que existen en la
tabla y cuyos anfitriones exportan la funcion:

| API set | Anfitrion | Funcion comprobada |
| --- | --- | --- |
| `api-ms-win-core-atoms-l1-1-0` | `kernel32.dll` | `AddAtomW` |
| `api-ms-win-core-com-l1-1-0` | `ole32.dll` | `CoInitializeEx` |

El test se ejecuta en el flujo de pruebas de ReactOS (`apisetredir_apitest`).
Su ejecucion automatizada requiere la ISO de regresion (`bootcdregtest`), que
todavia no se integra en este repositorio.

## Pendiente

- Regenerar la tabla completa con `sdk/lib/apisets/update.py`: el conjunto de
  datos de apisets.info actual es mas grande que el comiteado e incluiria las
  API sets de Windows 10/11. Se deja pendiente para no mezclar una
  actualizacion de datos con la correccion del bug.
- Los anfitriones que ReactOS no tiene (348 entradas) no se pueden satisfacer;
  para las familias de Windows 10/11 haria falta decidir si se implementa el
  componente o se deja la API set sin soporte.
