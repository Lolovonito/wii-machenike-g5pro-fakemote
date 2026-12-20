# ✅ MAPEO CORRECTO VERIFICADO — Machenike G5 Pro (dongle `2345:E02F`) en Wii

> **ESTE ES EL MAPEO CORRECTO.**
> Verificado botón por botón el **2026-12-19** sobre el reporte XInput real del control (dongle 2.4G USB `VID:PID 2345:E02F`, modo XInput `00 14`, 20 bytes).
> **Es la fuente de verdad única del proyecto.** Sustituye cualquier tabla anterior que ubicaba botones en `byte 3` y `byte 5` (ese layout era incorrecto).
>
> - Documento canónico (repo): `docs/MAPEO_CORRECTO_G5PRO_WII.md`
> - Copia en Descargas: `~/Descargas/MAPEO_CORRECTO_G5PRO_WII_2026-12-19.md`
> - Fecha de verificación: **2026-12-19** (America/Mazatlan)
> - Consola: Wii `192.168.1.109`, cIOS 252 (rev 65535), `wii-debug-server` 0.10.3.

---

## 1. Cómo se verificó

- Captura controlada botón por botón con el dongle en la Wii:
  - `USB_READ_ID 2345 e02f 81 32 4` (lectura interrupt IN de 32 bytes en `ep 0x81`, 4 reportes por conexión, **sin handshake**).
  - Logs de la sesión: `g5pro_map2.log`, `g5pro_map3.log` y `g5pro_map.log` (temporales en `/tmp/opencode/`).
- Cada botón se mantuvo presionado/soltado de forma individual y se comparó el paquete completo con el reposo:
  - Reposo: `00 14 00 00 00 00 00 00 00 00 00 00 00 00 04 11 07 80 80 80`
  - Transferencia: se piden 32 bytes, el dongle devuelve **20 bytes** (`ret=20`).
- Verificación posterior con el servidor **0.10.3**: `/api/btn` y `USB_BTN` devuelven `ok:1`, `mode:"xinput"`, `raw:"0014..."` y la decodificación correcta.
- **Nota sobre handshake:** el write `01 03 06` al `ep 0x01` devuelve `-5` y deja las lecturas en `-5` en el mismo `fd`. **No se envía handshake**; el dongle ya entrega reportes XInput por sí solo. Las lecturas sin write funcionan (4/4 en la misma conexión).

---

## 2. Estructura del reporte XInput real (20 bytes)

| Byte(s) | Campo | Tipo / valor |
|---|---|---|
| `0` | `msg_type` | `0x00` |
| `1` | `msg_len` | `0x14` (20) |
| `2` | **Botones 1** | D-pad + START/BACK + L3/R3 (ver tabla 3) |
| `3` | **Botones 2** | L1/R1 + HOME + A/B/X/Y (ver tabla 4) |
| `4` | **Gatillo L2** | Analógico `0x00–0xFF` |
| `5` | **Gatillo R2** | Analógico `0x00–0xFF` |
| `6–7` | **LX** | `s16` little-endian; derecha positivo; centro `0` |
| `8–9` | **LY** | `s16` little-endian; arriba positivo; centro `0` |
| `10–11` | **RX** | `s16` little-endian; derecha positivo; centro `0` |
| `12–13` | **RY** | `s16` little-endian; arriba positivo; centro `0` |
| `14–19` | Cola | **No usar** para botones/ejes. En reposo suele ser `04 11 07 80 80 80`; varía con el estado/movimiento (p. ej. último byte `ff`). |

---

## 3. Byte 2 — D-pad, START, BACK, L3, R3

| Máscara | Botón físico |
|---|---|
| `0x01` | D-pad **ARRIBA** |
| `0x02` | D-pad **ABAJO** |
| `0x04` | D-pad **IZQUIERDA** |
| `0x08` | D-pad **DERECHA** |
| `0x10` | **START** (`+`) |
| `0x20` | **BACK** (`-`) |
| `0x40` | **L3** (clic stick izquierdo) |
| `0x80` | **R3** (clic stick derecho) |

---

## 4. Byte 3 — L1/R1, HOME y botones de cara (⚠️ A/B y X/Y invertidos)

> **Hallazgo clave:** el dongle entrega los botones de cara con **A↔B y X↔Y intercambiados** respecto al XInput estándar (layout tipo Switch). Se mapean por **etiqueta física** del control.

| Máscara | Botón físico | Nota |
|---|---|---|
| `0x01` | **L1** | Hombro izquierdo |
| `0x02` | **R1** | Hombro derecho |
| `0x04` | **HOME** | Guía/Home del mando (mantenerlo mucho tiempo apaga el control) |
| `0x10` | **B** | En XInput estándar sería A; aquí es el B físico |
| `0x20` | **A** | En XInput estándar sería B; aquí es el A físico |
| `0x40` | **Y** | En XInput estándar sería X; aquí es la Y física |
| `0x80` | **X** | En XInput estándar sería Y; aquí es la X física |

Resumen físico: **A=`0x20`, B=`0x10`, X=`0x80`, Y=`0x40`**.

- HOME se verificó 3 pulsaciones: `byte 3` pasa de `0x00` a `0x04` y de vuelta a `0x00` sin bits extra.
- Rebote observado: manteniendo solo **B** (`0x10`), a veces aparece `0x30` (bit de A fantasma) y en menor medida `0x14`/`0x94`. Es intermitente del firmware; no afecta el mapeo (en X, Y y el resto no se vio).
- **M1/M2 (macros):** no salen por el protocolo XInput; no son reportables por el dongle.

---

## 5. Gatillos analógicos (bytes 4–5)

| Byte | Gatillo | Rango | Medido |
|---|---|---|---|
| `4` | **L2** | `0x00–0xFF` | reposo `0x00`, a fondo `0xFF` |
| `5` | **R2** | `0x00–0xFF` | reposo `0x00`, a fondo `0xFF` |

- En el driver de FAKEMOTE se convierten en digitales con umbral `> 64` → `G5_BTN_L2` / `G5_BTN_R2` (mapeados a `LEFT_PADDLE1` / `RIGHT_PADDLE1`).
- En el servidor 0.10.3 se exponen crudos (`l2`, `r2`).

---

## 6. Sticks analógicos (bytes 6–13)

Todos son `s16` little-endian con centro en `0`, derecha/arriba positivos:

| Campo | Bytes | Medido |
|---|---|---|
| **LX** | `6–7` | derecha ≈ `+32128`/`+32384`; izquierda ≈ `-19328` en la prueba |
| **LY** | `8–9` | arriba `+32767`; abajo `0` (prueba) |
| **RX** | `10–11` | derecha `+32767` (verificado en `poll2` y `poll3`); izquierda `-7936` en la prueba |
| **RY** | `12–13` | arriba `+32767` (en la prueba de stick derecho el residual fue `2303` al moverlo a la derecha) |

Valores en reposo: `0000 0000 0000 0000`. Jitter leve en LX (`±640` aprox.).

---

## 7. Mapeo físico → lógico en FAKEMOTE (driver corregido)

El driver `fakemote/embedded-game-controller/embedded-game-controller/usb_drivers/machenike_g5pro.c` ya decodifica el layout real:

| Físico G5 Pro | Byte/máscara | Botón interno G5 | Botón EGC |
|---|---|---|---|
| D-pad arriba/abajo/izq/der | `byte2 0x01/0x02/0x04/0x08` | `G5_BTN_UP/DOWN/LEFT/RIGHT` | `DPAD_*` |
| START (`+`) | `byte2 0x10` | `G5_BTN_START` | `START` |
| BACK (`-`) | `byte2 0x20` | `G5_BTN_BACK` | `BACK` |
| L3 / R3 | `byte2 0x40 / 0x80` | `G5_BTN_L3 / R3` | `LEFT_STICK / RIGHT_STICK` |
| L1 / R1 | `byte3 0x01 / 0x02` | `G5_BTN_L1 / R1` | `LEFT_SHOULDER / RIGHT_SHOULDER` |
| HOME | `byte3 0x04` | `G5_BTN_HOME` | `GUIDE` → Wii `HOME` |
| **A físico** | `byte3 0x20` | `G5_BTN_SOUTH` | `SOUTH` (Wii A / Classic B) |
| **B físico** | `byte3 0x10` | `G5_BTN_EAST` | `EAST` (Wii B / Classic A) |
| **X físico** | `byte3 0x80` | `G5_BTN_WEST` | `WEST` (Wii TWO / Classic Y) |
| **Y físico** | `byte3 0x40` | `G5_BTN_NORTH` | `NORTH` (Wii ONE / Classic X) |
| L2 / R2 | `byte4 / byte5 > 64` | `G5_BTN_L2 / R2` | `LEFT_PADDLE1 / RIGHT_PADDLE1` |
| Sticks LX/LY/RX/RY | `bytes 6–13` | ejes EGC | `LEFTX/LEFTY/RIGHTX/RIGHTY` |

Modos de extensión con `BACK + START` (`-` + `+`): Wiimote plano → Wiimote+Nunchuk → Wii U Pro → Classic → Wiimote lateral.
`GUIDE` → `HOME` del Wiimote. Cambio de modo IR: `RIGHT_STICK + RIGHT_SHOULDER`.

---

## 8. Correcciones aplicadas y artefactos (2026-12-19)

| Artefacto | Estado | SHA-256 | Tamaño |
|---|---|---|---|
| `wii-debug-server` **0.10.3** (`sd:/apps/wii-debug-server/boot.dol`) | Subido y verificado | `2701cb76084f5929dc19995d96a89b56876c34e9d01de9f4704ebc8c794fa76c` | 540,448 B |
| `FAKEMOTE.app` (`sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`) | Subido y verificado; **falta reinstalar cIOS 252** | `58f4edcb4f752aec1919a25b6b978254aaae590a73c6b76f33c59c3e94805b0f` | 34,148 B, **5 PHDR** |

Cambios en `wii-debug-server` 0.10.3:
- Decodifica `byte 2` y `byte 3` reales (A/B/X/Y físicos), HOME en `byte 3 & 0x04`.
- Expone `l2`/`r2` crudos (`byte 4`/`byte 5`), sticks `bytes 6–13` y `raw` hex en `/api/btn` y `/api/usb`.
- Sin handshake en `USB_BTN`/`/api/btn`; reintenta lecturas ante `ret=-5` o frames basura (hasta 8 intentos).

Cambios en `FAKEMOTE`:
- `g5pro_xinput_report`/`parse_xinput_report` corregidos al layout real.
- Handshake eliminado del flujo del G5 Pro en XInput (el dongle ya emite reportes).

**Pendiente en consola:** reinstalar manualmente cIOS 252 (base 58, d2x-v11-beta3, slot 252, rev 65535) con este `FAKEMOTE.app` y probar juegos (Tenkaichi 3 en Classic, Kirby lateral, Smash Brawl).

---

## 9. Mapeos obsoletos (NO usar)

- ❌ `buf[3]` como D-pad/START/BACK/L3/R3 y `buf[5]` como L1/R1/HOME/A/B/X/Y (era el parser anterior de `wii-debug-server` y del driver FAKEMOTE).
- ❌ HOME en `buf[5] & 0x04`: en XInput real HOME está en **`buf[3] & 0x04`**.
- ❌ A=`0x10`, B=`0x20`, X=`0x40`, Y=`0x80`: en este dongle (layout tipo Switch) es **A=`0x20`, B=`0x10`, X=`0x80`, Y=`0x40`**.
- ❌ Enviar handshake `01 03 06` al `ep 0x01` antes de leer: devuelve `-5` y bloquea las lecturas en el mismo `fd`.

---

## 10. Frase de estado para retomar

> **Mapeo del Machenike G5 Pro en Wii: CORRECTO y VERIFICADO (2026-12-19).** Reporte XInput `00 14` de 20 bytes: botones en bytes 2–3 (A/B y X/Y tipo Switch), gatillos analógicos en bytes 4–5, sticks s16 LE en bytes 6–13. `wii-debug-server` 0.10.3 y `FAKEMOTE.app` `58f4edcb…` corregidos con este layout. Siguiente paso: reinstalar cIOS 252 con el `.app` nuevo y probar juegos.
