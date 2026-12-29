# Drivers y herramientas portados de LiberNT

Cada parte tiene su opcion de CMake en `sdk/cmake/config.cmake`. Estan encendidas
en amd64 y apagadas en i386, que conserva la configuracion validada en el PC real.

| Opcion | Que cambia | Probado con |
|---|---|---|
| `NT6_STORPORT_LIBERNT` | `storport.sys` y `stornvme.sys` | QEMU, instalacion completa |
| `NT6_NTFS_LIBERNT` | NTFS con escritura y `$LogFile` | `tools/nt6/ntfs/`, 948 pruebas |
| `NT6_HID_LIBERNT` | hidclass, hidusb, kbdhid, mouhid, mandos | carga, sin mando real |
| `NT6_TASKMGR_LIBERNT` | administrador de tareas | sistema instalado |

`basicnet`, Ethernet para Intel PRO/100 y Realtek, se compila siempre. Su INF usa
solo identificadores compatibles: un driver propio de la tarjeta gana.

`e1000e`, Ethernet de Intel en PCI Express, tambien se compila siempre. No
sustituye a nada: las tarjetas PCI antiguas siguen con `e1000`.

## Ethernet Intel (e1000e)

Driver NDIS 6 sobre nuestra NDIS. Lleva 82574, 82576, 82577, I218, I219, I225 e
I226, con las variantes "V" de las placas de sobremesa, que LiberNT no tenia.

| Prueba (`tools/nt6/net`, 6 pruebas) | Antes | Ahora |
|---|---|---|
| amd64, 82574 (`-nic user,model=e1000e`) | sin red, 4 fallos | 0 fallos |
| amd64 y WoW64, 82576 (`model=igb`) | asercion al iniciar | 0 fallos |
| i386 con 2 CPU, 82574 | sin red | 0 fallos |
| `e1000` clasico, amd64, WoW64 e i386 | 0 fallos | 0 fallos |

Instalado en amd64: DHCP, quitar y poner el cable con trafico, y reiniciar.

Se separa de LiberNT en esto:

- La pausa espera a los envios pendientes. Alli devolvia el control con tramas en
  la tarjeta, y nuestra NDIS lo comprueba.
- Un envio de varios bloques se completa una sola vez, con el ultimo.
- La 82576 deja la cola 0 encendida al reiniciarse: se apaga antes de programarla.
- Los OID y estructuras que inventaba su cabecera son ahora los de Windows.
- Sin calculo de sumas en la tarjeta ni varias colas: nuestra NDIS no los negocia.

**Solo se ha probado con las tarjetas que emula QEMU** (82574 y 82576). El resto
compila y sale de LiberNT, pero falta verlo en una tarjeta real. La del PC de
pruebas es Realtek y no usa este driver.

## NVMe

Setup no veia el disco: el cargador no llega a lo que va dentro del `.cab`
(`NO_CAB`) y el servicio tiene que estar en el hive de Setup
(`stornvme_reg.inf`). Con las dos cosas la instalacion desatendida en espanol
termina en un disco NVMe, con dos CPU y 2 GB.

## NTFS

**Escribe en discos de Windows de verdad**, y al montar puede reproducir el
`$LogFile`. No probar con un disco con datos sin copia.

Se separa de LiberNT en un punto: `IRP_MJ_QUERY_SECURITY` no comprueba
`READ_CONTROL`, porque Ob ya lo ha hecho en el identificador.

Falta formatear, `chkdsk`, instalar y arrancar desde NTFS. La escritura con cache
va a 18 MB/s.

## USB xHCI

No se incluye. La pila USB de LiberNT ya se porto en `45c8c01d7d5` y se revirtio en
`b87704eec2e` porque dejaba el PC real sin teclado ni raton en amd64.
