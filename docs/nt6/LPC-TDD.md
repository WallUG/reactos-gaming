# LPC y CSRSS: procesos e hilos que mueren a media conversacion

## Alcance

Los puertos (`ntoskrnl/alpc`), CSRSS (`subsystems/csr/csrsrv`), el alta de los
procesos en win32k y el FS de los hilos de 32 bits en amd64. Todo programa habla
con CSRSS al empezar y al terminar, asi que un fallo aqui detiene el sistema o
deja procesos bloqueados de vez en cuando, sin relacion con el programa.

## RED

`tools/nt6/lpc/lpc.c`, en 64 y 32 bits:

- receptores muertos mientras esperan un mensaje;
- 3000 conexiones que mandan un aviso y cierran;
- hilos muertos a media peticion;
- 20 segundos de procesos creados y terminados mientras hablan con CSRSS.

Con el nucleo anterior el sistema se detiene en la primera parte. Al corregirla
salieron, por orden: win32k (acceso a 0x394), CSRSS (memoria liberada en
`CsrDestroyProcess`) y procesos de 32 bits bloqueados en una seccion critica.

## Implementacion y GREEN

| Donde | Que pasaba |
| --- | --- |
| `alpc` | Un aviso encolado leia el puerto que lo mando, ya liberado. El contexto se captura al enviar |
| `alpc` | Encolar, desencolar y despertar tenian carreras: ahora son tres funciones con el cerrojo tomado |
| `alpc` | Nadie avisaba al servidor del cierre (`LPC_PORT_CLOSED`), y la vista de memoria se quedaba en CSRSS |
| `win32k` | No se miraba si `PsSetProcessWin32Process` fallaba |
| `csrsrv` | El ultimo hilo se lleva el proceso mientras se recorre su lista (correccion de LiberNT) |
| `ke/amd64` | El TEB de 32 bits se elegia por el proceso al que el hilo esta adjunto, no por el suyo (LiberNT lo hace bien) |

GREEN:

| Sistema | Pruebas | Fallos | Procesos en 20 s |
| --- | --- | --- | --- |
| amd64, SMP 2 | 13 | 0 | 1601-1894 |
| WoW64, SMP 2 | 2 | 0 | 1602 |
| i386, SMP 2 | 13 | 0 | 1460 |
| i386, 1 CPU | 13 | 0 | 2024 |

## Limites

- `TerminateThread` no libera la pila del hilo muerto (LiberNT tampoco): la prueba
  usa pilas de 64 KB para no agotar el espacio de 32 bits.
- No se ha medido que la memoria de CSRSS se mantenga despues de miles de procesos.
- `NtAlpcConnectPort` asincrono retira la peticion enseguida. Cerrar el puerto de
  conexion no despierta a los clientes que todavia esperan que los acepten.
- Sin implementar: `NtReadRequestData`, `NtWriteRequestData`,
  `NtReplyWaitReplyPort` y `NtQueryInformationPort`.
