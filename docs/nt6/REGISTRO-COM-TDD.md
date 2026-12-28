# Evidencia TDD: registro con varios hilos, COM de 32 bits y objetos con nombre

## Alcance

Tres fallos que solo aparecen en un sistema amd64 instalado o con varias CPU:

- el registro se corrompia con varios hilos escribiendo a la vez;
- los programas de 32 bits no tenian ninguna clase COM registrada;
- los programas del usuario no veian los objetos con nombre de los servicios.

## Pruebas

| Prueba | Que hace |
|---|---|
| `tools/nt6/registry/threads.c` | 8 hilos crean, cambian y borran claves; otro vuelca. `check`, tras reiniciar, comprueba lo escrito |
| `tools/nt6/vista/com32.c` | Crea objetos COM del sistema desde i386 y amd64 |
| `tools/nt6/vista/toolhelp.c` | Procesos, hilos y modulos, tambien de un proceso WoW64 desde amd64 |

Se compilan con mingw para i386 y amd64 y se ejecutan en la LiveCD y en un
disco instalado.

## RED

- Registro: bugcheck 0x50 en `HvpGetCellData`, llamado desde `CmpParseKey`, a
  los pocos segundos. Tambien al registrar varias DLL a la vez.
- Tras corregirlo, asercion `HvIsCellDirty(Hive, NewCell)` en `cmapi.c`: las
  celdas que cruzan un limite de 4 KB no se marcaban enteras y no llegaban al
  disco.
- COM: ninguna clase en 32 bits. Al registrar a mano una DLL de 32 bits, su
  `CLSID` sustituia al nativo y fallaba COM en 64 bits (0x80070005).
- Objetos con nombre: `OpenEvent` de un evento de `services.exe` devolvia error
  2, y lo que creaba el usuario iba a `\BaseNamedObjects\Restricted`.
  `OpenSCManager` esperaba tres minutos.
- Toolhelp: `Process32First` devolvia `Process]` en vez de `[System Process]`.

## Implementacion

- `sdk/lib/cmlib`: `HvLockHiveWriter` serializa la reserva de celdas y el mapa de
  bloques sucios; la tabla de bloques vieja se conserva hasta liberar el hive;
  `HvMarkCellDirty` usa el tamano real de la celda.
- `ntoskrnl/config/cmlazy.c`: el volcado diferido toma el cerrojo en exclusiva y
  detecta los errores de escritura (trataba un BOOLEAN como NTSTATUS).
- `ntoskrnl/config/cmsysini.c`: crea las cinco claves de
  `Classes\Wow6432Node` que `wow64.dll` separa.
- `dll/win32/syssetup/install.c`: un `regsvr32` de SysWOW64 por DLL y una segunda
  pasada para las que dependen de otra posterior.
- `subsystems/win/basesrv/init.c`: si `\BaseNamedObjects` ya existia, porque lo
  creo `dxgkrnl`, le pone su descriptor de seguridad.
- `win32ss/user/ntuser/shutdown.c`: un apagado pedido por un programa cierra antes
  la sesion.
- `tlhelp32.h` y `toolhelp.c`: tipos de 64 bits y `TH32CS_SNAPMODULE32`.

LiberNT ya tenia resueltos el tamano de la celda, el descriptor de basesrv, el
apagado y Toolhelp: se siguio su solucion. Su gestor de configuracion esta
reescrito, asi que los cerrojos del registro son propios de este arbol.

## GREEN

- Registro, disco instalado: 23160 claves, 58 volcados, 0 fallos; tras reiniciar,
  320 claves de control correctas.
- `com32.c`: 17 pruebas en cada arquitectura, 0 fallos.
- `toolhelp.c`: 11 pruebas en amd64 y 8 en i386, 0 fallos.
- `shutdown /r` cierra los programas, despues los servicios, y reinicia.

## Limites

- `cryptdlg.dll` no se registra en 32 ni en 64 bits.
- La lista de montones de Toolhelp sigue vacia.
- Sin validar en el PC real.
