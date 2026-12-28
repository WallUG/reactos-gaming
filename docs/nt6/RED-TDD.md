# Red: multiprocesador y programas de 32 bits en amd64

## Alcance

NDIS, AFD, TCPIP, `msafd` y `mswsock`. Es lo que usan Chrome y Steam, que es un
programa de 32 bits.

## RED

- `tools/nt6/net/net.c`: cuatro hilos con datagramas y cuatro conexiones TCP de
  8 MB, comparando el contenido. Contesta `echo.py` en el anfitrion.
- `tools/nt6/net/sock.c`: `select`, `WSAEventSelect`, `AcceptEx`, `ConnectEx`,
  sondeos directos a `\Device\Afd`, `iphlpapi`, y cuatro hilos de sondeos que
  vencen mientras llegan datos.

| Sistema | Antes |
| --- | --- |
| amd64, SMP 2 | La red se para para siempre a los pocos segundos ("All TX descriptors are full") |
| WoW64 | Ningun envio, recepcion ni `accept` funciona (10022). `iphlpapi` no ve adaptadores |

## Implementacion y GREEN

- **NDIS**: un cerrojo por adaptador para los controladores NDIS 5 que no piden
  `NDIS_ATTRIBUTE_DESERIALIZE`. `MiniEnter`/`MiniLeave` al bajar al controlador,
  `MiniSuspend`/`MiniResume` al subir a los protocolos. Los de NDIS 6 no lo usan.
- **AFD**: `lock.c`, `select.c` y `listen.c` convierten las peticiones de 32 bits.
  `select.c` es el de LiberNT, con un solo dueno por sondeo.
- **TCPIP**: posicion del contexto en las consultas de 32 bits.
- **MSAFD/MSWSOCK**: `SIO_BASE_HANDLE`, `GetAcceptExSockaddrs`.

GREEN, 63 y 6 pruebas sin fallos en amd64 SMP 2, amd64 con 1 CPU, WoW64, e i386 con
1 y 2 CPU.

En que se separa de LiberNT: su NDIS tampoco serializa, y su `SOCK_SHARED_INFO`
mide distinto en 32 y 64 bits, con lo que `SO_UPDATE_ACCEPT_CONTEXT` falla en WoW64.

## Limites

- Rendimiento medido solo en QEMU con KVM anidado y e1000 emulada: 1,3 a 2,4 MB/s de
  ida y vuelta, igual con 1 y con 2 CPU. No dice nada del PC real.
- `AcceptEx` con `dwReceiveDataLength` no espera el primer bloque de datos: termina
  al conectar, con 0 bytes. LiberNT si lo hace.
- `TransmitFile` y `WSARecvMsg` no estan implementados en AFD.
- El controlador Realtek del PC real (10EC:8136) no se ha probado con estos cambios.
