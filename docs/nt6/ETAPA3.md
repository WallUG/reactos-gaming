# Etapa 3 — Servicios y subsistemas de usuario

Objetivo de la etapa, segun el plan: adaptar `services.exe`, `lsass.exe`,
`winlogon.exe` y `smss.exe` donde haya diferencias relevantes, y verificar que
los cambios de las bibliotecas no alteran el inicio de sesion ni la
estabilidad del escritorio.

## Verificacion de la sesion (hecha en esta ronda)

El criterio de aceptacion de la etapa ("arranque, sesion, gestion de
servicios, autenticacion y ejecucion de aplicaciones") se ha convertido en una
comprobacion automatica:

- `tools/nt6/smoke.py --profile session` exige los marcadores de la sesion
  (`SMSS`, `winlogon.exe`, `services.c`, `EventLog service`) en el log de
  serie, no solo la llegada al modo usuario.
- `tools/nt6/compare_sessions.py` compara el log de la baseline 5.2 con el de
  la variante NT 6.0: marcadores que falten, clases de error nuevas y clases
  resueltas.

Resultado con las imagenes de esta ronda:

```
baseline  : 350 lineas
candidato : 351 lineas
marcadores que faltan en el candidato : ninguno
clases de error nuevas en el candidato : ninguna
clases de error resueltas             : ninguna
RESULTADO: equivalente
```

La sesion de la variante NT 6.0 es equivalente a la de la base 5.2: los
mismos marcadores y ninguna clase de error nueva.

## Inventario de huecos reales

### 1. Contrato de configuracion del servicio (Vista)

`base/system/services/rpcserver.c:5452` (y el equivalente en ANSI) implementa
cinco niveles de `ChangeServiceConfig2`/`QueryServiceConfig2`:

| Nivel | Nombre | Estado |
| --- | --- | --- |
| 1 | `SERVICE_CONFIG_FAILURE_ACTIONS` | implementado |
| 2 | `SERVICE_CONFIG_DESCRIPTION` | implementado |
| 3 | `SERVICE_CONFIG_DELAYED_AUTO_START_INFO` | implementado |
| 4 | `SERVICE_CONFIG_FAILURE_ACTIONS_FLAG` | implementado |
| 5 | `SERVICE_CONFIG_SERVICE_SID_INFO` | implementado |
| 6 | `SERVICE_CONFIG_REQUIRED_PRIVILEGES_INFO` | implementado |
| 7 | `SERVICE_CONFIG_PRESHUTDOWN_INFO` | implementado |

Los niveles 3, 4, 5, 6 y 7 se almacenan como valores de registro bajo
`HKLM\System\CurrentControlSet\Services\<servicio>`:

| Nivel | Valor de registro | Tipo | Campo |
| --- | --- | --- | --- |
| 3 | `DelayedAutoStart` | REG_DWORD | `fDelayedAutoStart` (BOOL) |
| 4 | `FailureActionsOnNonCrashFailures` | REG_DWORD | `fFailureActionsOnNonCrashFailures` (BOOL) |
| 5 | `ServiceSidType` | REG_DWORD | `dwServiceSidType` (DWORD) |
| 6 | `RequiredPrivileges` | REG_MULTI_SZ | `pmszRequiredPrivileges` (LPSTR/LPWSTR) |
| 7 | `PreshutdownTimeout` | REG_DWORD | `dwPreshutdownTimeout` (DWORD) |

Todos siguen el mismo patrón que los niveles 1 y 2: validación de rango,
`ScmOpenServiceKey`, `RegQueryValueExW`/`RegSetValueExW`, y `ScmUnlockDatabase`.
El test de API en `modules/rostests/apitests/advapi32/QueryServiceConfig2.c`
cubre los niveles 1 a 7 en la variante `W` y 1 a 6 en la variante `A` (la `A`
aún no cubre `PRESHUTDOWN_INFO`).

Los niveles 1 a 7 de `ChangeServiceConfig2`/`QueryServiceConfig2` están
implementados en el SCM. Lo que queda abierto no es el contrato del SCM sino
su efecto: el token del servicio todavía no lleva el SID de servicio (hueco 2
de más abajo), lo que es de riesgo alto y necesita validación en el target
con la GT710.

### 2. SID de servicio por servicio

Windows Vista da a cada servicio un SID propio (`S-1-5-80-...`) en su token.
En este arbol no existe: el shim KSE cubre otras cosas y el SCM no lo anade.
Los SID de cuenta de servicio si existen (`WinServiceSid` en
`base/services/nfsd/acl.c:487`), que es otra cosa.

### 3. Arranque por disparador

Los servicios con *trigger* (por ejemplo un punto de escucha RPC) no arrancan
solos. El SCM no tiene la tabla de disparadores.

### 4. Lo que ya esta cubierto

- `svchost` con grupos de servicios (`-k netsvcs`): implementado
  (`base/services/svchost/svchost.c:116`).
- `QueryServiceStatusEx` con `SC_STATUS_PROCESS_INFO`: implementado
  (`base/system/services/rpcserver.c`).
- `SERVICE_FAILURE_ACTIONS`: implementado.
- `smminit` con un condicional `NTDDI_VERSION > NTDDI_WIN7SP1`
  (`base/system/smss/sminit.c:945`).

### 5. WMI y administracion

`wmisvc` existe (`base/services/wmisvc`), pero los contratos WMI de Vista
(por ejemplo los que necesitan los servicios para publicar sus datos con los
nombres de clase de Windows 6.0) no se han revisado. Queda para una ronda
posterior, con el componente de WMI presente.

## Orden recomendado

0. **El cuelgue de `ServiceArgs` por corrupcion del heap** (1 de cada 5
   corridas completas). No es un bug del SCM: es la raiz sin identificar de la
   4.6 del handoff (el heap de RTL), con el SCM de disparador, y esta
   **definida** en `HANDOFF-AI.md` seccion 7 ("La siguiente fase"). Es lo
   primero porque ensucia la puerta de verificacion de todo lo demas: cuelga
   la regresion entera y la hace perder.
1. **SID de servicio por servicio** — el SCM ya acepta y almacena
   `SERVICE_CONFIG_SERVICE_SID_INFO` (nivel 5), pero el token del servicio no
   lleva el SID. Requiere el camino del token y validación en el target con
   la GT710.
2. **Disparadores de servicio** — el SCM no tiene la tabla de disparadores, así
   que los servicios con *trigger* no arrancan solos. Menos impacto inmediato.
3. **Contratos WMI** — depende de lo que se priorice.

Los dos primeros necesitan el PC de pruebas con la GT710 para su validación
final (que es justamente lo que bloquea la fase F1).
