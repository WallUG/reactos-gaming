# Cifrado y firmas: bcrypt, crypt32 y wintrust

## Alcance

`bcrypt`, `ncrypt`, `rsaenh`, `dssenh`, `crypt32`, `wintrust` y las raices de
`boot/bootdata/caroots.inf`. Es la base para comprobar la firma de los drivers.

## RED

`tools/nt6/trust/trust.c`, con catalogos y una raiz de prueba que hace
`catalog.py`. Ficheros reales: `SteamSetup.exe`, `D3DCompiler_47.dll` y
`nvlddmkm.sys`.

Antes, `WinVerifyTrust` rechazaba toda firma buena: faltaban las raices de firma de
codigo, SHA-256 en los proveedores y la politica de drivers.

## Implementacion y GREEN

- **SymCrypt** (MIT) en `sdk/lib/3rdparty`, como en LiberNT. `bcrypt`, `ncrypt`,
  `rsaenh` y `dssenh` usan esta sola implementacion.
- **crypt32 y wintrust** de LiberNT, con sus cabeceras.
- **221 raices** en AuthRoot, de Mozilla y del programa de Microsoft.

| Sistema | Prueba | Resultado |
| --- | --- | --- |
| amd64 y WoW64, instalado en disco | `trust.c` | 37 pruebas, 0 fallos en cada uno |
| i386, LiveCD, 1 y 2 CPU | `trust.c` | 37 pruebas, 2 fallos: ver Limites |
| amd64, instalado en disco | Wine `crypt32:store`, `crypt32:chain`, `wintrust:crypt`, `wintrust:softpub` | 0 fallos |

Defectos de LiberNT que aqui estan corregidos:

- `CryptCATAdminEnumCatalogFromHash` abria los catalogos con un proveedor sin
  SHA-256 y no encontraba ninguno de los firmados hoy.
- Una raiz borrada seguia siendo de confianza en los procesos que ya la habian
  leido.

## Limites

- Todo lo de aqui es en modo usuario. Lo que hace el nucleo con los drivers que carga
  esta en `FIRMAS-DRIVERS-TDD.md`.
- En la LiveCD no se pueden instalar catalogos (`AddCatalog` da 3): el directorio del
  sistema es de solo lectura. Son los 2 fallos de i386, que no se ha probado
  instalado en disco.
- `nvlddmkm.sys` valida como fichero firmado, pero no con la politica de drivers, que
  pide firma de Microsoft. Es lo esperado: la que lleva es de NVIDIA.
- No hay consulta de revocacion por red en las pruebas.
