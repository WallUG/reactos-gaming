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
