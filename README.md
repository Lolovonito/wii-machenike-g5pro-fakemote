# Wii + Machenike G5 Pro (Fakemote / Nintendont)

Proyecto para hacer funcionar el control **Machenike G5 Pro** (dongle 2.4G USB, `VID:PID 2345:E02F`) al 100% en una Nintendo Wii, tanto en **juegos de Wii** (vía Fakemote/cIOS) como en **juegos de GameCube** (vía Nintendont). Incluye driver, configs, debug server y documentación completa de diagnóstico.

> **Estado real (confirmado en hardware):** funciona en el **menú de USB Loader GX** y en **juegos de GameCube (Nintendont)**. Para **juegos de Wii** falta un paso manual en consola: **reinstalar el cIOS 252** con el `FAKEMOTE.app` nuevo (el módulo ya está en la SD). Ver [Pasos pendientes en consola](#pasos-pendientes-en-consola).

## Resumen ejecutivo

| Área | Estado | Nota |
|---|---|---|
| Detección USB del dongle (`2345:E02F`) | OK | Visible en USB Loader GX y por `wii-cli usb-scan`. |
| GameCube (Nintendont) | OK confirmado | Usa `.ini` directo (`sd:/controllers/`). |
| Menú USB Loader GX | OK confirmado | USB HID del loader detecta el mando. |
| Juegos Wii (Fakemote + cIOS 252) | **Pendiente reinstalar cIOS 252** | El `FAKEMOTE.app` nuevo ya está en la SD; hay que reinstalar el slot 252. |
| Smash Bros Brawl (Wii) | Pendiente misma reinstalación | Además requiere `ios=252`, `autoios=1` (CUSTOM), `iosreloadblock=1`. |
| Star Fox 64 (WAD/VC/N64) | No usa Fakemote/cIOS 252 | VC/N64 no pasa por cIOS 252; depende del modo del control, no de este driver. |

## Hardware / entorno

- Consola Wii, IP LAN observada: `192.168.1.109`.
- Debug server TCP puerto `7331` (`wii-cli`: `/home/ada/Proyectos/wii-tools/bin/wii-cli`).
- cIOS objetivo: **d2x-v11-beta3, base 58, slot 252, revisión 65535**.
- Dongle (modo reportado): `VID=2345 PID=E02F` (Machenike G5 Pro 2.4G). También se contempló `2345:E02E` / `0079:181C`.
- SD lista para copiar: `sd-ready/`.

## Hallazgo raíz (el que hizo funcionar el mando)

El dongle `2345:E02F` expone varias interfaces HID/USB:

- **if#0**: vendor `ff/5d/01` (EP 0x81/0x01) — XInput-like/vendor.
- **if#1**: HID `03/01/02` (EP 0x82) — **teclado/ratón** (reports 2/5/6).
- **if#2**: HID `03/01/00` (EP 0x83) — **GAMEPAD real** (report ID `0x04`, 32 bytes). 

La lectura `04 11 07 ...` que parecía venir de EP 0x82 en realidad salía del **gamepad if#2** (en USB HID de Wii el endpoint se maneja por interfaz; lecturas/escaneo pueden confundir si se adjunta la interfaz equivocada). El driver/backend estaba adjuntando/leyendo la interfaz equivocada.

### Corrección aplicada

1. **`embedded-game-controller/backends/ogc.c`**: para `2345:E02F` se adjunta la **interfaz HID 2** (gamepad) y no la 1 (ratón). Se mantiene el filtro de if#0 para E02E.
2. **`embedded-game-controller/usb_drivers/machenike_g5pro.c`**: parsea **report HID `0x04`** (32 bytes) con ejes y botones; no usa handshake XInput para esta ruta.
3. **`sd-ready/controllers/2345_E02E.ini` y `2345_E02F.ini`**: perfiles Nintendont con `Polltype=1`, `DPAD=1`, `DigitalLR=1`, `MultiIn=1`, `MultiInValue=04` y mapeo por bytes del report `0x04`.
4. **`usbloader_gx_cfg/GXGlobal.cfg` / `GXGameSettings.cfg`**: `LoaderIOS=252`, `cios=252`, `NINUSBHID=1`; **`autoios=1` (CUSTOM, no AUTO)**.

## Mapeo del report HID 0x04 (gamepad E02F, 32 bytes)

Layout confirmado por capturas (DeepSeek Harness + pruebas):

```
byte 0: 0x04 (Report ID)
byte 1: 0x11
byte 2: 0x07
byte 3: LX (0x00 izq .. 0x80 centro .. 0xFF der)
byte 4: LY (0x00 arr .. 0x80 centro .. 0xFF aba)
byte 5: RX
byte 6: RY
byte 7: botones cara  (bit0=A, bit1=B, bit2=X, bit3=Y)
byte 8: botones       (bit3=START, bit4=L1, bit5=L2, bit6=HOME, bit7=R1)
byte 9: botones       (bit0=L3, bit1=R3, bit4=BACK, bit5=R2; otros observados)
```

Mapeo Nintendont (ejemplo `2345_E02F.ini`):
- A=`7,01` B=`7,02` X=`7,04` Y=`7,08`
- L=`8,10` R=`8,80` Z(R2)=`8,20` L2=`8,20` (según preferencia)
- Start=`8,08` Back/Minus=`9,10` Home/Power=`8,40`
- Sticks: `StickX=3 StickY=4 CStickX=5 CStickY=6`

> Nota: el mapeo exacto de L2/R2/L3/R3 puede ajustarse fino con capturas reales; la base funcional (caras, sticks, start/home/shoulders) está confirmada.

## Configuración USB Loader GX (importante)

En USB Loader GX:
- `GAME_IOS_AUTO = 0`
- `GAME_IOS_CUSTOM = 1`

Por eso **`autoios` debe ser `1` (CUSTOM)**. Poner `0` activa AUTO y el loader puede elegir otro cIOS por juego (p. ej. base 56 para Smash) que **no tiene FAKEMOTE**, aunque el menú use 252. Esto explicaba el síntoma “funciona en menú / no en juego”.

Config aplicada:
- `GXGlobal.cfg`: `LoaderIOS=252`, `cios=252`, `autoios=1`, `BlockIOSReload=2` (Auto), `NINUSBHID=1`.
- `GXGameSettings.cfg` (S72E01/RSBE01): `ios:252; autoios:1; iosreloadblock:1; vipatch:1; patchFix480p:1; ocarina:0` (RSBE01).

## Pasos pendientes en consola

1. **Reinstalar cIOS 252** (paso manual, no automatizable desde aquí):
   - Homebrew Channel → **d2x cIOS Installer**.
   - Base **58**, cIOS **d2x-v11-beta3**, slot **252**, revisión **65535**.
   - Instalar (usa `sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`, ya actualizado).
2. Abrir USB Loader GX y lanzar juego de Wii con **IOS 252 + Auto IOS = Custom** (`iosreloadblock=1`).
3. Probar botones/sticks en juego. Si algo falla, abrir **Wii Debug Server** (HBC, IOS252) y ver `[TEST USB]` / usar `wii-cli`.

## Wii Debug Server (diagnóstico)

- Fuente: `wii-debug-server/source/main.c` (v0.7.1, IOS252).
- Pantalla: muestra estado; el monitor USB en vivo se quitó del loop principal por estabilidad (conflicto con FAKEMOTE/USB). Diagnóstico por red con `wii-cli`.
- Comandos útiles: `ping`, `usb-scan`, `usb-hid-desc`, `usb-read`, `usb-read-all`, `wpad-status`, `tmd 00000001000000fc`, `ios-info`.

Compilar (ejemplo):
```bash
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
export PATH="$DEVKITPPC/bin:$DEVKITPRO/tools/bin:$PATH"
make -C wii-debug-server
```

## Estructura del repo

- `fakemote/` — submódulo/fuente Fakemote + `embedded-game-controller`.
- `machenike-g5pro/` — notas, estado y copia de drivers usados.
- `sd-ready/` — archivos listos para SD (configs/controllers/apps).
- `usbloader_gx_cfg/` — configs de USB Loader GX.
- `wii-debug-server/` — servidor de depuración.
- `docs/CONTEXTO_COMPLETO.md` — contexto íntegro (esta sesión + sesión DeepSeek Harness).
- `docs/SESION_DEEPSEEK_HARNESS.md` — resumen detallado de la sesión DSH revisada.

## Builds / hashes conocidos

- FAKEMOTE funcional (driver HID 0x04 if#2): `2aa9159a89ab70395c2289a5a7d19fec80ddb6684378c4813f344bf92e31c796` (31360 bytes).
- FAKEMOTE previo en SD/cIOS (viejo): 31260/31264 bytes (no contiene el fix if#2/report 0x04 completo).
- cIOS 252 TMD observado antes de reinstalar: `ios=252 ver=65535`.

## Seguridad / notas

- No subir tokens/credenciales. El token de DeepSeek Harness fue usado solo localmente para autenticar; no se guarda en el repo.
- `wii-cli put` puede fallar con `Resource temporarily unavailable (os error 11)`; preferir copiar por SD montada cuando aplique.

## Créditos / contexto

- Fakemote / embedded-game-controller (upstream).
- Diagnóstico y pruebas: sesión local OpenCode + sesión DeepSeek Harness (`session-f81c3d12-462b-4dc3-9d27-fc5dc7503a1b`, revisada desde `.dsh` local).
