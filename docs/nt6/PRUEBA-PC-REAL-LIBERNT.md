# Probar en el PC real lo portado de LiberNT

El PC real es H81, GT 710, Realtek 8136 y mas de 4 GB.

- **i386**: probada alli el 2026-12-29, todo funciona. Guarda esa ISO.
- **amd64**: probada alli ese dia. El driver de NVIDIA lleva el escritorio y se ve
  bien. Fueron cuatro ISO; que fallaba en cada una:
  [PC-REAL-AMD64-TDD.md](PC-REAL-AMD64-TDD.md).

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
5. ISO amd64: ver el apartado siguiente. El driver NTFS nuevo escribe, y repasa el diario del disco al
   montarlo: con los discos de Windows desconectados.

## Que mirar en el puerto serie de amd64

| Linea, en orden | Que dice |
|---|---|
| `set VBE mode 0x...` | la BIOS de la tarjeta puso el modo: ya no son 16 colores |
| `no software key yet, using` | la GT 710 ya no se rechaza por el registro |
| `starts when the first session is created` | la GPU espera a win32k, como en LiberNT |
| `POSTDISPLAY_ROLLBACK` | la GPU **no** arranco y sigue BasicDisplay |
| `desktop ready ... (detached)` | la GPU arranco y tiene el escritorio, sin monitor todavia |
| `committing without one` | no hay primaria del modo nuevo: el monitor **no** se encendera |
| `DrvEnableSurface ... cdd.dll` | el escritorio va por el driver nuevo |

Si sale `POSTDISPLAY_ROLLBACK`, lo que interesa es lo que haya entre `starts when`
y ella. Si no sale `set VBE mode`, la BIOS no funciono en el emulador del HAL y
el escritorio depende de que arranque la GPU. No hay sonido en amd64.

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
| `NT6_WDDM_LIBERNT` | ON | OFF | dxgkrnl y Direct3D 10 a 12 de LiberNT |
| `NT6_AMD64_SMP` | ON | - | nucleo y HAL multiprocesador |
| `NT6_I386_SHARE_THREADS` | - | ON | repartir hilos entre CPU |
| `NT6_NTFS_LIBERNT` | ON | OFF | NTFS con escritura |
| `NT6_STORPORT_LIBERNT` | ON | OFF | Storport y NVMe |
| `NT6_HID_LIBERNT` | ON | OFF | mandos de Xbox y Sony |
| `NT6_TASKMGR_LIBERNT` | ON | OFF | administrador de tareas |
| `NT6_DRIVER_SIGNING` | ON | OFF | comprobar firmas; por defecto solo avisa |

Las columnas son las de las ISO probadas y los valores por defecto. En un
directorio de compilacion que ya tenia la opcion manda lo que haya en su
`CMakeCache.txt`.

`NT6_BASICRENDER_DIR` apunta a la Mesa propia (`tools/nt6/mesa/build.sh`). Viene
vacia, y sin ella no hay Direct3D 11 y 12, OpenGL ni Vulkan por programa.
