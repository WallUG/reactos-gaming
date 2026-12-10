# Evidencia TDD de los thunks y contextos IME

## Objetivo

Completar las rutas WoW64 de `NtUserBuildHimcList`, `NtUserGetImeHotKey`,
`NtUserGetImeInfoEx`, `NtUserSetImeInfoEx` y `NtUserLoadKeyboardLayoutEx`,
manteniendo el mismo comportamiento nativo y sin simular servicios ausentes.
`NtUserValidateHandleSecure` se añadió como dependencia demostrada por la prueba.

El banco es un ejecutable de consola compilado para amd64 e i386 y ejecutado por
`tools/nt6/wow64live.py` en QEMU. No hay un runner de paquetes ni cobertura de
líneas instrumentada para este banco.

## RED

Commit de la prueba: `284790ff8fb` (`[NT6] Tools: agregar la prueba wow64ime`).
Evidencia: `/tmp/opencode/wow64-ime-red-final/`.

Resultados antes de implementar:

- amd64: un fallo, la exportación ausente `NtUserValidateHandleSecure`; las demás
  rutas nativas pasan y Get/Set sin `IMEINFOEX` devuelven `FALSE`.
- i386: siete fallos. Los cuatro servicios inicialmente ejercitados sin thunk
  devuelven `0x80000100`; también fallan la exportación anterior y la destrucción
  del HIMC.

El primer GREEN (`/tmp/opencode/wow64-ime-green/`) dejó dos fallos solamente en
`ImmDestroyContext` y la validación posterior. La tabla compartida seguía siendo
leída como si sus punteros fueran i386. Se portaron entonces las consultas de
LiberNT para `Imm32DestroyInputContext`, `ImmLockClientImc` e
`ImmEnumInputContext`, y se añadió la comprobación pública de enumeración.

## Implementación y GREEN

Commit: `dba3c1185dd` (`[NT6] wow64win: completar los thunks y contextos IME`).

- Seis thunks nuevos, 498 en total en `wow64win`.
- `IMEINFOEX32` y sus conversiones se comparten con `IMMLOADLAYOUT`; los asserts
  comprueban 348 bytes i386 y la cola común de 344 bytes.
- `NtUserValidateHandleSecure` se exporta con su prototipo real de un handle.
- `QIC_ROS_CLIENTIMCDATA` devuelve datos solo al proceso dueño del HIMC.
- Las tres rutas imm32 anteriores dejan de leer `PIMC`/`dwClientImcData` desde la
  tabla compartida y usan `NtUserQueryInputContext`.

Construcción ejecutada:

```sh
ninja -C /home/demox/build-nt6-amd64 -j2 win32k imm32 wow64win win32u
ninja -C /home/demox/build-nt6-i386-check -j2 win32k imm32 user32 win32u
python3 -I tools/nt6/gen_wow64win.py --check
ninja -C /home/demox/build-nt6-amd64 -j2 bootcd
```

Los ejecutables se compilaron con:

```sh
/home/demox/RosBE/i386/bin/i686-w64-mingw32-gcc -O1 \
  -o /tmp/opencode/wow64ime.exe tools/nt6/wow64/wow64ime.c -limm32 -luser32
/home/demox/RosBE/amd64/bin/x86_64-w64-mingw32-gcc -O1 \
  -o /tmp/opencode/ime64.exe tools/nt6/wow64/wow64ime.c -limm32 -luser32
```

GREEN final: `/tmp/opencode/wow64-ime-green2/`, generado con el mismo banco y
`wow64live.py`. Resultados:

- `ime64.exe`: **0 fallos**.
- `wow64ime.exe`: **0 fallos**.
- `wow64gdi.exe`: **0 fallos**.
- `wow64ui.exe`: **0 fallos**.
- `wow64msg.exe`: `timer=48`, botón válido y `destroyed=1`.
- Notepad amd64 sigue abierto en `06-after.png`; no hay `Fatal System Error`,
  bugcheck ni mensajes `no 32-bit thunk` en el log.

## Garantías de la prueba

| Ruta | Comprobación | amd64 | WoW64 |
|---|---|---:|---:|
| `BuildHimcList` | El nuevo HIMC aparece y sus handles vuelven estrechados | PASS | PASS |
| `BuildHimcList` | Capacidad cero: `STATUS_BUFFER_TOO_SMALL` y recuento real | PASS | PASS |
| `ImmEnumInputContext` | El consumidor público encuentra el HIMC | PASS | PASS |
| `ImmDestroyContext` | Destruye y libera el contexto | PASS | PASS |
| `ValidateHandleSecure` | TRUE al crear, FALSE después de destruir | PASS | PASS |
| `GetImeHotKey` | Recupera modificadores, tecla y HKL; hotkey borrado al final | PASS | PASS |
| `GetImeInfoEx` | Sin datos nativos devuelve FALSE, no un NTSTATUS negativo tratado como TRUE | PASS | PASS |
| `SetImeInfoEx` | La ausencia equivalente también devuelve FALSE | PASS | PASS |
| `LoadKeyboardLayoutEx` | La KLID activa vuelve con la misma HKL | PASS | PASS |
| Layout | `IMEINFOEX`: 352 bytes amd64 y 348 i386 | PASS | PASS |

## Cobertura y límites conocidos

Las seis rutas nuevas se ejecutan. No se afirma un porcentaje de cobertura de
líneas porque este banco no lo mide.

- El entorno no proporciona una `IMEINFOEX` válida para la HKL US. Por tanto, el
  round-trip positivo Get/Set incluido en `wow64ime.c` **no se ejecutó** en esta
  corrida. Solo se validó el comportamiento compartido `FALSE` y, en compilación,
  los tamaños y la copia de la cola.
- La conversión positiva compartida con `IMMLOADLAYOUT` queda cubierta por las
  regresiones generales, pero no se obtuvo un documento IME real que la muestre.
- No se probaron todavía HKL de terceros, IME east-asian, concurrencia entre
  procesos/hilos ni punteros maliciosos en estos thunks.
- SMP sigue sin ser una validación real porque los AP amd64 no están arrancados.
