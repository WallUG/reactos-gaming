# Comportamientos que dependen de la version del sistema

Cuando el build declara la version de producto 6.0.6002 (opcion
`NT6_PRODUCT_VERSION=ON`), todas las ramas "version >= 6" del codigo de modo
usuario toman el camino de Windows Vista. La encuesta siguiente es el
inventario completo de esos caminos: con la version 6.0 se activan, y con la
base 5.2 siguen como estaban.

La regla aplicada: **si el sistema declara ser Vista, su comportamiento tiene
que ser el de Vista**. Ninguno de los caminos de la lista necesita un cambio
de codigo; lo que hace falta es saber cuales son los que se ven.

## Inventario

| Fichero | Comprobacion | Camino NT 5.2 | Camino Vista |
| --- | --- | --- | --- |
| `dll/win32/shell32/shlexec.cpp:130` | `LOBYTE(GetVersion()) >= 6` | Los hooks de `ShellExecuteHooks` se ejecutan | Se ignoran, salvo que la politica `EnableShellExecuteHooks` lo permita |
| `dll/win32/shell32/CDefaultContextMenu.cpp:343` | `LOBYTE(GetVersion()) < 6` | Error de parametros invalidos | `ERROR_NO_ASSOCIATION` |
| `dll/win32/shell32/CDefaultContextMenu.cpp:1411` | `LOBYTE(GetVersion()) < 6` | Se acepta el prefijo `E` | Se ignoran los verbos con prefijo `E` |
| `dll/win32/shell32/CShellDispatch.cpp:257` | `LOBYTE(GetVersion()) < 6` | `SHELL32_RunControlPanel` | `ShellExecuteW` con la ruta dada |
| `dll/win32/shell32/shlfileop.cpp:2180` | `LOBYTE(GetVersion()) >= 6` | Error original | Se traduce el error de copia de archivo |
| `dll/win32/shell32/CShellLink.cpp:937` | `LOBYTE(GetVersion()) > 6` | Sin banderas extra | Banderas de shell link de Windows 7 o superior |
| `dll/win32/shell32/wine/shellord.c:1697` | `LOBYTE(GetVersion()) >= 6` | `SHELL32_RunControlPanel` | Idem (el codigo esta desactivado con `__REACTOS__`) |
| `dll/win32/browseui/shellbrowser.cpp:3990` | `LOBYTE(GetVersion()) < 6` | Navegar al padre | Atrás, y adelante si no hay atras |
| `dll/win32/shlwapi/assoc.c:168` | `LOBYTE(GetVersion()) < 6` | Formato antiguo de la consulta | Formato de Vista |
| `dll/win32/shlwapi/assoc.c:629`, `:733` | `LOBYTE(GetVersion()) < 6` | La longitud es un puntero | La longitud es un valor |
| `dll/win32/shlwapi/utils.cpp:43` | `GetVersion()` | Rutas de sistema de ficheros por version | Rutas de Vista |
| `dll/win32/shlwapi/querysrc.cpp:108` | `GetVersion()` | Origen de la consulta segun version | Origen de Vista |
| `dll/win32/shlwapi/thread.c:73`, `ordinal.c:2563` | `GetVersion() & 0x80000000` | forked de Win31 | Sin cambio (son de Win31) |
| `dll/win32/comctl32/listbox.c:115`, `combo.c:60` | `LOWORD(GetVersion()) == 0x0a03` | Win 3.1 | Sin cambio (son de Win31) |
| `dll/win32/comctl32/imagelist.c:125` | `LOBYTE(GetVersion())` | Comportamiento 5.2 | Comportamiento 6.0 |
| `dll/win32/ole32/stg_prop.c:759` | `LOWORD(GetVersion())` | Version del sistema en las propiedades | Idem |
| `dll/win32/oleaut32/oleaut.c:645` | `GetVersion() & 0x8000ffff` | Tabla de versiones | Idem (solo Win31/3.51) |
| `dll/win32/msvcrt/data.c:419` | `GetVersionExW()` | `__winver` de 5.2 | `__winver` de 6.0 |
| `sdk/lib/rtl/product.c:29` | `OSMajorVersion < 6` | `RtlGetProductInfo` devuelve `FALSE` | Devuelve `PRODUCT_BUSINESS` (6.0) o `PRODUCT_PROFESSIONAL` |

## Los que hay que vigilar

Los tres con efecto observable para el usuario y para las aplicaciones:

1. **`ShellExecuteHooks` (`shlexec.cpp:130`)** — en Vista los hooks de
   `HKLM\Explorer\ShellExecuteHooks` estan desactivados por defecto. En la
   variante NT 6.0 es lo correcto, pero una aplicacion o un servicio que
   dependa de un hook registrado ahi dejara de ejecutarlo. Es el cambio con
   mas riesgo de la lista, porque afecta a la ejecucion de procesos.
2. **`RtlGetProductInfo` (`product.c:29`)** — el valor depende de la version
   *compilada*, no de la version reportada en tiempo de ejecucion. Con el
   build NT 6.0 devuelve `PRODUCT_BUSINESS`, que es lo que corresponde a
   Windows Vista. Sin cambios en el codigo.
3. **`__winver` de msvcrt (`data.c:419`)** — el C runtime toma la version del
   sistema en tiempo de ejecucion, asi que en la variante NT 6.0 las rutas de
   datos de localizacion son las de Vista. Correcto, pero afecta a donde
   busca el runtime los datos de idioma.

## Comprobacion

```sh
# 5.2 -> la version que ve el codigo de usuario
python3 tools/nt6/smoke.py --iso <build-0x502>/bootcd.iso --expect-nt-version 5.2

# 6.0 -> la version que ve el codigo de usuario
python3 tools/nt6/smoke.py --iso <build-0x502-nt6>/bootcd.iso --expect-nt-version 6.0
```

El valor que consulta el codigo de usuario es el que devuelve
`RtlGetVersion` en modo usuario, que lee el PEB, que el kernel rellena con
`NtMajorVersion` (`ntoskrnl/mm/ARM3/procsup.c:655`). La linea
`NT version %lu.%lu build %lu` del log del kernel confirma el valor.
