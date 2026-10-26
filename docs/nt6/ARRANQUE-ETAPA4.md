# Mensaje de arranque: Fase 4.1 (Etapa 4, graficos)

Copia este bloque entero y pegalo en la sesion nueva, despues de un `/compact`
o al cambiar de modelo.

---

Continua con la **Etapa 4 (subsistema grafico)** del proyecto ReactOS
NT5.2 -> NT6.0. El plan ya esta decidido y documentado; no lo reevalues, ejec.

**FUENTE DE VERDAD** (leela antes de tocar nada):

- `docs/nt6/ETAPA4.md` — plan de ejecucion de la fase. **La seccion 4 es la
  lista de fases**; la seccion 5, las puertas de verificacion; la seccion 6,
  la estrategia de agentes.
- `docs/nt6/WDDM-ROADMAP.md` — camino a WDDM completo con GPU (R0 a R7).
- `docs/nt6/MATRIZ-SOPORTE.md` — estado global y desviaciones (D1..D15).
- `docs/nt6/HANDOFF-AI.md` — **reglas de trabajo (seccion 2) y trampas del
  entorno (seccion 5)**. Esta parte es obligatoria aunque el resto no lo leas.
- Commit de referencia: `3db65fbdeca`.

**PROXIMO PASO INMEDIATO: Fase 4.1 (PR1)** de `docs/nt6/ETAPA4.md`.

Objetivo: portar el esqueleto de DxgKrnl mas `displib` mas las cabeceras WDDM
RTM, con el **HITO de que compile y que `dxgkrnl.sys` cargue en el arranque**.

Decision vigente, ya registrada: **el driver `dxgkrnl` es 0x600-only**. No se
compila ni se instala en las builds 0x502. Verificar en cada build que
`system32/drivers/dxgkrnl.sys` aparece en el ISO 0x600 y **no** en el 0x502.

**PROTOTIPOS A PORTAR** (fuente, fuera del repo):

- `/home/demox/ReactOS-NT6.0` -> `drivers/wddm/dxgkrnl/*` (475 lineas) y el
  servicio DXGKrnl en `boot/bootdata/hivesys.inf:2241-2249`.
- `/home/demox/reactos-Wddm-Win32k-Branch` -> `sdk/lib/drivers/rddm/displib/*`
  (196), `sdk/include/ddk/dispmprt.h` (1828) y `sdk/include/ddk/d3dkmddi.h`
  (2083 lineas, frente a las 241 recortadas del arbol actual).

Aviso importante: **el prototipo de dxgkrnl nunca se ha compilado**. No hay
directorio de build en ese arbol ni un solo log de build en todo `/home/demox`
que lo mencione. Tratalo como exploratorio, no como port mecanico: se espera
que el primer build saque errores que su autor nunca vio.

Y el hallazgo que condiciona el plan: **las dos mitades del prototipo no
encajan**. `displib` espera que el miniport cargue dxgkrnl y se registre via
`\Device\DxgKrnl` + `IOCTL_VIDEO_DDI_FUNC_REGISTER`; el prototipo de dxgkrnl
espera que win32k lo llame por la export `DxgkInitialize` y que el miniport se
registre por el global `g_MiniportInitData`. Se adopta el modelo de `displib`.
La seccion 3.4 de `ETAPA4.md` tiene el detalle.

**USA ECC:**

1. Carga la skill `change-impact` antes de editar. El PR1 cambia
   `d3dkmddi.h` de 241 a 2083 lineas, y esa cabecera entra por
   `win32ss/pch.h`, el precompilado de **todo** win32k: hay que medir el radio
   de impacto antes de tocar, no despues.
2. Carga `agentic-engineering` para operar el flujo, y `verification-loop` para
   las puertas finales.
3. **Agentes: uno a la vez, nunca dos en vuelo.** El limite de contexto del
   modelo (~250k) hace que un agente que hereda un contexto grande falle con
   `Bad Request: Invalid request`. Cada brief debe ser autocontenido, con
   rutas y numeros de linea exactos, y un **techo de lectura explicito**
   ("no leas mas de estos ficheros").
   Perfiles: `architect` para reconciliar las dos mitades si aparece
   ambiguedad, `cpp-reviewer` para el C de drivers (memoria y contrato del
   IOCTL), `security-reviewer` para el IOCTL (es un limite kernel/user),
   `tdd-guide` para el test del handshake.
   **La sesion principal re-verifica siempre**: ningun diff de agente se
   acepta sin recompilar y sin re-ejecutar las puertas.
4. Carga `conventional-commit-review` antes de commitear.

**PUERTAS DE VERIFICACION** (obligatorias en cada PR, `ETAPA4.md` seccion 5):

- Las cuatro configuraciones compilan. Ojo: los fallos de enlace de la
  variante 0x600 **solo** aparecen con `DLL_EXPORT_VERSION=0x600`; compilar
  0x502 no prueba que compile 0x600.
- `python3 tools/nt6/smoke.py --iso <iso> --profile session --timeout 180
  --json-out <json>` -> `passed: true`.
- `python3 tools/nt6/regtest.py --iso <iso> --two-stages --timeout 1200
  --json <json> --serial-log <log> --work-dir <dir>` -> 74 suites,
  **>= 8030 tests, <= 27 fallos**, `missing=[]`, `crashed=[]`. Referencia:
  `docs/nt6/regtest-baseline.json`, clave `0x600-nt6-instalado`. La variante
  0x502 tiene su propia linea base: **70 suites, >= 7796 tests, <= 27
  fallos**.
- El test propio del PR.
- `git status` y `git diff` revisados antes de commitear; stagear solo lo
  intencionado.

**REGLAS INNEGOCIABLES** (resumen; la version completa esta en
`HANDOFF-AI.md` seccion 2):

- **Nada se afirma sin evidencia ejecutada.** Si no lo has ejecutado en esta
  sesion, no lo escribas en la documentacion.
- Antes de tocar codigo, tres pasos: leer el camino de llamada completo,
  seguir el patron existente del arbol, y escribir el criterio de aceptacion
  antes del cambio.
- Prohibido: exportar una API a un stub, inventar una API de Windows, dar por
  bueno un test que se salta, y tocar mas de un sitio "por si acaso".
- **No comentes codigo** salvo que te lo pidan explicitamente.
- **Solo commit cuando te lo pidan.** Identidad: `WallUG
  <gustavo.garciagom@ug.edu.ec>`. Estilo: `[NT6] <resumen en espanol>` con un
  cuerpo que explique el por que y referencias `archivo:linea`.
- `ntoskrnl/io/iomgr/rwverify.c` sigue untracked a proposito: **no lo toques
  ni lo commitees**.

Empieza por la Fase 4.1 y no avances a la 4.2 hasta que el hito de la 4.1
esté verificado.
