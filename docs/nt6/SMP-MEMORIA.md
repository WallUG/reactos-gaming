# Varias CPU y rendimiento de la memoria

## Alcance

Opciones, las dos encendidas:

- `NT6_AMD64_SMP`: `ntoskrnl.exe` y `hal.dll` de amd64 arrancan todas las CPU.
  `/NUMPROC=1` u `/ONECPU` se quedan con una.
- `NT6_I386_SHARE_THREADS`: `ntkrnlmp.exe` de i386 reparte los hilos entre las
  CPU. `OFF` vuelve al planificador anterior.

El trampolin de arranque y parte del HAL vienen de LiberNT. En amd64 las entradas
del menu de la LiveCD con `halmacpi.dll` no sirven: la normal ya es la de varias
CPU.

## Pruebas

En `tools/nt6/`: `smp` (planificador y DPC), `slist`, `cache`, `tls` y `vista`. Se
ejecutan en i386, amd64 y WoW64.

## RED y GREEN

| Que | Antes | Ahora |
|---|---|---|
| Esperar a un hilo que termina, amd64 | 16,7 ms | 0,2 ms |
| Calculo repartido, 2 CPU, amd64 | - | 1,9 veces |
| Calculo repartido, 4 CPU, i386 | 1,0 | 3,9 veces |
| Pedir, tocar y soltar 256 KB, 2 CPU | 589 /s | 18631 /s |
| Reloj de alta resolucion en i386 MP | saltos de 14 ms | continuo |
| DPC a otra CPU | hasta 15,6 ms | unos 100 us |

Las DPC y el reparto se midieron en QEMU dentro de WSL, donde cada aviso entre
CPU cuesta unos 58 us por la virtualizacion anidada.

## i386 con varias CPU: hilo actual y APC

Al repartir los hilos, dos fallos antiguos pasaron de raros a seguros con ocho
hilos escribiendo en el registro:

- `KeGetCurrentThread` leia la PCR y luego el hilo. Si el hilo cambiaba de CPU en
  medio, obtenia el de otra: 0x00000001 (`APC_INDEX_MISMATCH`). Ahora es una sola
  lectura de `fs`. `NtCallbackReturn`, `NtRaiseException` y `ApicLowerIrql` tenian
  el mismo problema con un puntero a la PCR.
- La interrupcion de APC mandaba su EOI con las interrupciones ya abiertas. El
  hilo podia seguir en otra CPU y mandarlo alli; la primera dejaba de recibir APC
  y las peticiones de E/S acababan sobre un evento que ya no existia. Puede pasar
  tambien con una CPU si el HAL es el de APIC.

GREEN con una, dos y cuatro CPU: registro, memoria, toolhelp, session, slist,
vista y fat, 0 fallos.

## Relevo de hilos entre procesadores

Quien cambia a un hilo espera a que su procesador anterior salga de su pila
(`SwapBusy`). Con tres o mas procesadores, A podia pasar de T1 a T2 mientras B
pasaba de T2 a T1, y los dos esperaban para siempre. Prueba:
`tools/nt6/smp/relevo.c`; RED en i386 con 4 procesadores, una de cada tres o
cuatro ejecuciones.

Como en LiberNT (`Running` y `ReadyTransition`), un hilo que aun no ha salido
no se mueve: quien lo prepara deja una nota y su procesador lo coloca al
terminar. Aqui la nota es un tercer valor de `SwapBusy` y no hace falta el
cerrojo del PRCB. GREEN en 7 de 7 ejecuciones i386, y en amd64 y WoW64.

## Vaciado de la TLB en i386

`ActiveProcessors` se mantiene en cada cambio de proceso y los vaciados de
direcciones de usuario solo interrumpen a los procesadores de esa mascara. Con
2 procesadores, cambiar la proteccion de 256 paginas pasa de 8186 a 24 us.

## Cache de la memoria

Las paginas libres se marcaban sin cache y se ponian a cero a unos 100 MB/s. Un
mapeo en modo usuario pasaba a no cacheable, tambien el de la memoria de la GPU.
Ahora la base de PFN lleva el tipo de cache de cada pagina, y WriteCombined
combina de verdad: en amd64 los mapeos usaban el indice equivocado de la PAT.

| | indice 0 | 1 | 2 | 3 |
|---|---|---|---|---|
| PAT amd64 | WB | WC | UC- | UC |
| PAT i386 | WB | WT | WC | UC |

## Contadores de memoria

`tools/nt6/vista/memcount.c`. La memoria comprometida no se contaba al reservar y
comprometer a la vez, y la privada no aparecia en el conjunto de trabajo. Se
llevan ya las dos. Las paginas privadas se cuentan aparte
(`Vm.WorkingSetPrivateSize`), asi que las decisiones de recorte no cambian.

## Limites

- El reloj supone un TSC invariable y sincronizado entre CPU.
- En i386 los avisos entre CPU tardan unos 415 us en QEMU, el cuadruple que en
  amd64. Sin investigar.
- Con muchos hilos sobre el mismo cerrojo el rendimiento cae al anadir CPU:
  `registry/threads.c` crea 32000 claves por segundo con una, 7000 con dos y 900
  con cuatro en amd64. Un solo hilo en cuatro CPU hace 14000. En QEMU cada
  despertar cuesta mucho; falta medirlo en un equipo real.
- `MiReleaseSystemPtes` vacia la TLB en todas las CPU.
- DPC con hilo propio (threaded DPC) sin implementar.
- **Sin validar en el PC real.** Si algo falla en i386, los cambios que hay que
  mirar primero son la cache de la memoria, el reloj del HAL APIC y el reparto de
  hilos. Cada uno esta en su commit.
