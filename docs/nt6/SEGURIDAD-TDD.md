# Seguridad del registro, tokens y procesos restringidos

## Alcance

La seguridad de las claves del registro, los tokens de `CreateRestrictedToken` y los
procesos que nacen con uno. De esto depende la caja de arena de Chrome. Antes no
habia ninguna de las tres cosas: cualquiera podia escribir en cualquier clave y un
token "sin Administradores" seguia siendo de administrador.

## RED

| Prueba | Antes |
| --- | --- |
| `tools/nt6/registry/keysec.c` | 53 pruebas, 25 fallos |
| `tools/nt6/registry/savebusy.c` | guardar SOFTWARE en la LiveCD paraba el nucleo |
| `tools/nt6/security/tokens.c` | 38 pruebas, 19 fallos; un hijo restringido tumbaba `csrss` |
| `tools/nt6/wow64/wow64redir.c` | 31 pruebas, 15 fallos en WoW64; ampliada, 49 y 4 |

## Implementacion y GREEN

- **Registro** (`ntoskrnl/config`): celdas de seguridad compartidas, con cuenta, y la
  comprobacion al abrir. Una clave sin celda obedece a la de su antecesora mas cercana.
- **Tokens** (`ntoskrnl/se/tokenlif.c`, `tokenadj.c`): se comparan los SID y no sus
  direcciones, y los SID restrictivos se cruzan con los normales.
- **Procesos** (`ntoskrnl/ps`): un proceso y un hilo tienen todos los derechos sobre si
  mismos, como en Windows desde Vista. Antes, crear un hilo podia dejar al proceso sin
  derechos para crear mas.
- **csrss**: un error grave de un hilo que no conoce ya no lo tumba.
- **MkHive**: escribia mal la celda de un valor repetido. El hive SOFTWARE de la LiveCD
  salia corrupto.
- **WoW64**: la redireccion de System32 se puede apagar y encender, y
  `GetSystemDirectory` devuelve System32, como en Windows.

| Sistema | keysec | savebusy | tokens | wow64redir |
| --- | --- | --- | --- | --- |
| i386, SMP 2, LiveCD | 56/0 | 272/0 | 55/0 | nativo, 2/0 |
| amd64, SMP 2, LiveCD | 56/0 | 350/0 | 55/0 | nativo, 2/0 |
| WoW64, SMP 2, LiveCD | 56/0 | - | 55/0 | 49/0 |
| amd64 instalado | 59/0 | 305/0 | 39/0 | - |
| WoW64 en ese sistema | 59/0 | 327/0 | 39/0 | 49/0 |

En el sistema instalado `tokens` hace menos pruebas porque no es SYSTEM. Chrome 158 de
32 bits abre example.com en el disco en espanol de i386 con SMP 2, con sus procesos
restringidos de verdad.

## Limites

- No hay niveles de integridad. Chrome los pide y sigue sin ellos.
- SAM y SECURITY no estan reservados a SYSTEM.
- Un programa que escribia donde no debia puede fallar desde ahora.
- En el PC real no se ha probado.
