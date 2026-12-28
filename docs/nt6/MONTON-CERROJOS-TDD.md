# Monton y cerrojos de modo usuario

## Alcance

- `sdk/lib/rtl/heap*.c`: monton de LiberNT con LFH (cubos por tamano y por
  hilo) en lugar del anterior, incluido el arreglo propio de 0bd8f58335b.
- `sdk/lib/rtl/critical.c`: `LockCount` como en NT 6.0 (-1 libre, bit 0 con
  dueno, de 4 en 4 los que esperan), evento bajo demanda y error si falla la
  espera.
- `srw.c`, `waitaddress.c`, `park.h`: SRW, variables de condicion y espera por
  direccion sobre el evento con clave del nucleo.
- kernel32: `HeapWalk`, `HeapSummary`, montones ejecutables, `Local*`.

Prueba: `tools/nt6/perf/locks.c [segundos]`.

## RED

- 8 hilos con bloques de hasta 256 bytes: 17 mil bloques por segundo en amd64.
- Seccion critica con 4 hilos: 51 mil entradas por segundo, con hilos que no
  entraban nunca. 7 fallos de 363 en amd64 y 4 en WoW64.

## Implementacion y GREEN

- 363 pruebas, 0 fallos en amd64, WoW64 e i386 con 1, 2 y 4 procesadores.
- amd64, 2 procesadores: monton 16,3 millones de bloques por segundo y seccion
  critica 66 millones de entradas.
- Wine kernel32 heap entero, sin saltos: 40 fallos de 276795 en amd64.
- Al fallar la espera se lanza una excepcion, y eso destapo una carrera de
  umpnpmgr: usaba su lista de avisos antes de iniciarla.

## Limites

- Una seccion critica a cero, sin iniciar, cuenta como ocupada: quien la use
  asi recibe `STATUS_INVALID_HANDLE`. En el registro serie sale "Waiting on
  critical section".
- Quedan marcas de `HeapAlloc` y `GlobalReAlloc` distintas de Vista y la
  comprobacion de la cola en bloques grandes.
- `NtWaitForAlertByThreadId` es de Windows 8 y no existe aqui.
