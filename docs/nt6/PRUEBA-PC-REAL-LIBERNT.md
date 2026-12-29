# Probar la rama feat/nt6-dxgk-libernt en el PC real

Todo lo de esta rama se ha probado en QEMU. En el PC real (H81, GT 710,
Realtek 8136, mas de 4 GB) no ha arrancado nunca. Guarda la ISO i386 que hoy
funciona antes de probar.

Los commits se buscan por el asunto: `git log --oneline --grep="<asunto>"`.

## Orden

Cada paso supone que el anterior va bien.

1. ISO i386: arranca, llega al escritorio, hay red y carga `nvlddmkm`.
2. Un juego de OpenGL o Direct3D 9 en ventana propia, que ya funcionaba.
3. Steam y Chrome, que es lo que deberia mejorar. En el puerto serie:
   - bien: `The GPU presents on window ... of another process`.
   - mal: `SetPixelFormat ... failed` sin esa linea despues.
4. Repetir Steam con `WINE_D3D_CONFIG=PresentProxy=0`: es la ruta vieja, por
   GDI. Comparar los tiempos `present ... ms total` de `GAMING-PERF fps`.
5. ISO amd64. El driver NTFS nuevo escribe, y repasa el diario del disco al
   montarlo: con los discos de Windows desconectados.

## Si algo falla en i386

Revertir un commit cada vez, empezando por el primero de la fila.

| Sintoma | Commit |
|---|---|
| No arranca con varias CPU | `Planificador i386`, `HAL i386 APIC`, `HAL i386: el mismo contador` |
| Se para al cambiar mucho de hilo | `Ke SMP: no mover un hilo`, `Ke i386 SMP: vaciar la TLB` |
| Imagen corrupta o lenta sin 3D | `Mm: memoria libre con cache`, `Win32k: imagenes a la pantalla` |
| Parada en `mm/` al abrir o cerrar un juego | `Mm: soltar todas las tablas`, `Mm: no crear tablas de paginas vacias` |
| Steam o Chrome en negro | `Wined3d: presentar por la GPU`, `Opengl32: cambiar de verdad` |
| Se cuelga o parpadea con 3D | `DxgKrnl: no reescribir las ordenes`, `DxgKrnl: cada hilo espera` |
| Ventanas que no se pintan | `Win32k: la cuenta de pintados` |
| Sin red | `NDIS: serializar`, `AFD: peticiones`, `TCPIP: consultas` |
| Programas que no abren o se cierran solos | `Rtl: secciones criticas`, `Rtl: SRW`, `Rtl: monton` |
| Acceso denegado donde antes no | `Se: hacer que los tokens`, `Cm: guardar la seguridad` |
| Ajustes que se pierden al reiniciar | `Cm: escritores simultaneos`, `Cc y FASTFAT` |

`Wined3d: presentar por la GPU` no hace falta revertirlo: `PresentProxy=0` lo
apaga. Para quitarlo del todo hay que revertir antes `Wined3d: presentar por
GDI cuando OpenGL`, que toca los mismos ficheros. Los demas de la tabla se
revierten sin conflictos uno a uno; no se ha compilado cada combinacion.

## Opciones de CMake

| Opcion | amd64 | i386 | Que hace |
|---|---|---|---|
| `NT6_WDDM_LIBERNT` | OFF | OFF | dxgkrnl y Direct3D 10 a 12 de LiberNT |
| `NT6_AMD64_SMP` | ON | - | nucleo y HAL multiprocesador |
| `NT6_I386_SHARE_THREADS` | - | ON | repartir hilos entre CPU |
| `NT6_NTFS_LIBERNT` | ON | OFF | NTFS con escritura |
| `NT6_STORPORT_LIBERNT` | ON | OFF | Storport y NVMe |
| `NT6_HID_LIBERNT` | ON | OFF | mandos de Xbox y Sony |
| `NT6_TASKMGR_LIBERNT` | ON | OFF | administrador de tareas |
| `NT6_DRIVER_SIGNING` | ON | OFF | comprobar firmas; por defecto solo avisa |

`NT6_MESA_DIR` apunta a la Mesa propia (`tools/nt6/mesa/build.sh`), sin la cual
no hay OpenGL ni Vulkan por programa.
