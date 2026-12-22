# Wii + Machenike G5 Pro (Fakemote / Nintendont)

Proyecto para usar el control **Machenike G5 Pro** (dongle 2.4G USB, `VID:PID 2345:E02F`) en una Nintendo Wii: juegos de Wii vía **Fakemote/cIOS 252**, juegos de GameCube vía **Nintendont**, y diagnóstico por red con **Wii Debug Server**.

## Estado real (2026-12-20)

- **Dragon Ball Z: Budokai Tenkaichi 3 (`RDSE70`)**: el G5 se detecta como Classic Controller y aparece **un solo jugador** (corregido el doble Wiimote del build anterior). Hay un crash menor a media partida aún sin diagnosticar.
- **GameCube (Nintendont)** y **menú de USB Loader GX**: funcionan.
- **Pendiente 1 — Kirby's Dream Collection (`S72E01`)**: ningún botón responde. El override automático a Wiimote lateral (`WIIMOTE_EXT_NONE` + `sideways=true`) todavía no funciona en el juego; falta diagnosticar.
- **Pendiente 2 — GC + G5 simultáneos**: ambos controles manejan al jugador 1 en Tenkaichi 3 y en USB Loader GX. Se busca que cada control sea un jugador independiente.
- **Pendiente 3 — Smash Bros Brawl (`RSBE01`)**: error de "insertar disco" sin diagnosticar.
- **Star Fox 64 (WAD/VC)**: no pasa por cIOS 252/Fakemote; depende del modo del control.

### Builds vigentes

| Artefacto | SHA-256 | Tamaño | Notas |
|---|---|---|---|
| `FAKEMOTE.app` (base, probado) | `eb78023d8528d5bcc22c7ef5a7750fa6ac1c3cfa1e9cb5d3e7c1fb1c2aaa35f2` | 34,308 B, 5 PHDR | Filtro `if#2`, mapeo XInput real, overrides Kirby/Tenkaichi 3, HOME en Classic. |
| `FAKEMOTE.app` (`83c3b99`, `d2x-g5pro/` y `sd-ready/`) | `26ce87b4581c070645c6ffbaa4ca3ed24ae2c88084df2c8370f8f4ccac71a53a` | 34,628 B, 5 PHDR | **Solo XInput (`2345:E02F`)**. Arranque seguro sin cuelgue de USB Loader GX. No incluye `switch_pro.c`. Respaldo: `backups/FAKEMOTE_2026-12-20_83c3b99_xinput_only_26ce87b4.app`. |
| `FAKEMOTE.app` (`fakemote/build/`, 21 dic 00:55 Linux) | `b97219eb38d3cf4a5a4aa70eaab143742f297ff791b0b88918a91bb1f7e2c8b6` | 36,048 B, 5 PHDR | **Incluye `switch_pro.c` (`057E:2009`)**: botones, sticks y acelerómetro (sin giro-IR; HOME deshabilitado temporalmente). Respaldo: `backups/FAKEMOTE_2026-12-21_linux_switch_no_gyro_b97219eb.app`. |
| `FAKEMOTE.app` (`fakemote/build-win/`, 21 dic 17:30 Win) | `48171ff7e0b0eff9ac5c7e6404f133572d16426891d07c33c675e45759e43db4` | 36,048 B, 5 PHDR | **Incluye `switch_pro.c` (`057E:2009`)**, compilado con devkitARM Windows (mismo código sin giro-IR). Respaldo: `backups/FAKEMOTE_2026-12-21_win_switch_no_gyro_48171ff7.app`. |
| `wii-g5pro-tester.dol` (actual, 21 dic 19:03) | `5db46070c6dedd70a4d9ace57880148c8f8dce902354c5960d516bb28bad152f` | 389,312 B | Tester nativo Wii con handshake Switch Pro `057E:2009` (`wii-g5pro-tester/wii-g5pro-tester.dol`). Nota: `wii-g5pro-tester/sd-ready/` aún tiene una copia vieja (`41cab608…`). |
| `wii-debug-server` 0.10.3 | `2701cb76084f5929dc19995d96a89b56876c34e9d01de9f4704ebc8c794fa76c` | 540,448 B | DOL en `wii-debug-server/` y `sd-ready/apps/wii-debug-server/boot.dol`. |
| Original en `~/Descargas/FAKEMOTE.app` | `aacbcf401d47332cf8d423aa14356967643f6f0f1a12124c2c4a27107c7244c2` | 31,440 B | Intacto; no modificar. |

Copias del build actual de `FAKEMOTE.app`: `sd-ready/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app` y `d2x-g5pro/d2x-v11-beta3/FAKEMOTE.app`.

## Mapeo correcto verificado

Fuente de verdad única: **`docs/MAPEO_CORRECTO_G5PRO_WII.md`** (verificada botón por botón el 2026-12-19).

Reporte XInput real del dongle `2345:E02F` (`00 14`, 20 bytes, **sin handshake**):

| Byte(s) | Campo |
|---|---|
| 2 | D-pad (`0x01` arriba, `0x02` abajo, `0x04` izq, `0x08` der), START (`0x10`), BACK (`0x20`), L3 (`0x40`), R3 (`0x80`) |
| 3 | L1 (`0x01`), R1 (`0x02`), HOME (`0x04`), B (`0x10`), A (`0x20`), Y (`0x40`), X (`0x80`) — A/B y X/Y invertidos respecto a XInput estándar (layout tipo Switch) |
| 4–5 | Gatillos analógicos L2 y R2 (`0x00–0xFF`) |
| 6–13 | Sticks LX, LY, RX, RY (`s16 LE`; derecha/arriba positivos) |
| 14–19 | Cola no usada (`04 11 07 80 80 80` en reposo) |

- El handshake XInput `{01,03,06}` al EP OUT `0x01` devuelve `-5` y deja las lecturas IN en `-5`: **no usarlo**.
- En el driver EGC los botones físicos se mapean a posiciones EGC: A físico→SOUTH, B→EAST, X→WEST, Y→NORTH; HOME→GUIDE; gatillos >64→LEFT/RIGHT_PADDLE1.
- El modo HID `0x04` (32 bytes) queda solo como fallback histórico en el driver y en los `.ini` de Nintendont.

## Hallazgo del dongle compuesto y fix de "2 Wiimotes"

El dongle `2345:E02F` expone tres interfaces:

- **if#0**: vendor `ff/5d/01` (EP 0x81/0x01), visible en `/dev/usb/ven`.
- **if#1**: HID `03/01/02` (EP 0x82), teclado/ratón.
- **if#2**: HID `03/01/00` (EP 0x83), **gamepad real** (reporte XInput `00 14`).

`/dev/usb/hid` de cIOS presenta cada interfaz como un dispositivo distinto. El backend `fakemote/embedded-game-controller/embedded-game-controller/backends/ogc.c` ahora adjunta en HID solo `if#2` para `2345:E02F` (y `if#0` para `2345:E02E`), evitando crear dos `input_device`/fake Wiimotes. El worker VEN sigue aceptando solo Rock Candy (`0x0E6F:0x011F`).

## Configuración

### Nintendont

Perfiles en `sd-ready/controllers/2345_E02E.ini` y `sd-ready/controllers/2345_E02F.ini` (reporte HID `0x04`, modo alterno; `Polltype=1`, `DPAD=0`, `DigitalLR=1`, `MultiIn=1`, `MultiInValue=04`).

### USB Loader GX

Configs canónicas en `sd-ready/apps/usbloader_gx/`:

- `GXGlobal.cfg`: `LoaderIOS=252`, `cios=252`, **`autoios=1` (CUSTOM)**, `BlockIOSReload=2`, `NINUSBHID=1`.
- `GXGameSettings.cfg`: `ios:252; autoios:1; iosreloadblock:1; vipatch:1; patchFix480p:1; NINUSBHID:1` para `S72E01`, `RSBE01`, `SM2E01`, `SUKE01`, `RMKW01` y `RDSE70`/`RDSPAF`/`RDSJAF`, entre otros.

**Regla crítica:** en USB Loader GX `autoios=0` significa AUTO y `1` significa CUSTOM. Con AUTO el loader puede elegir un cIOS sin FAKEMOTE (p. ej. base 56 para Smash) y el mando no funciona en el juego aunque sí en el menú.

### Overrides por Title ID (Fakemote)

En `fakemote/source/input_device.c`:

- Kirby `S72E01`/`S72P01`/`S72J01` → `WIIMOTE_EXT_NONE` + `sideways=true` (Wiimote lateral).
- Tenkaichi 3 `RDSE70`/`RDSPAF`/`RDSJAF` → `WIIMOTE_EXT_CLASSIC` + `sideways=false`.
- En modo Classic se inyectan GUIDE y L3 como HOME del núcleo.
- El combo BACK+START cicla extensiones (Nunchuk → Classic Wii U Pro → Classic → Wiimote lateral → Wiimote normal).

## Instalación en la Wii

1. Copiar el contenido de `sd-ready/` a la raíz de la SD (o al menos `apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`, configs de USB Loader GX y `controllers/`).
2. Homebrew Channel → **d2x cIOS Installer**: base **58**, **d2x-v11-beta3**, slot **252**, revisión **65535** → instalar. Cada vez que se cambia `FAKEMOTE.app` hay que reinstalar el cIOS manualmente.
3. Abrir USB Loader GX con IOS 252 y **Auto IOS = Custom** (`autoios=1`).
4. Para diagnóstico: abrir **Wii Debug Server** desde HBC (corre en IOS 252) y usar `./bin/wii-cli 192.168.1.109 info`.

## Wii Debug Server (v0.10.3)

- Fuente: `wii-debug-server/source/main.c`; DOL en `wii-debug-server/wii-debug-server.dol` y `sd-ready/apps/wii-debug-server/boot.dol`.
- Red: puerto TCP `7331`; web/API en `http://192.168.1.109:7331/` (`/api/status`, `/api/log`, `/api/titles`, `/api/usb`, `/api/btn`).
- Comandos: `HELP`, `INFO`, `CURRENT_TITLE`, `USB_SCAN`, `USB_BTN`, `USB_READ*`, `USB_WRITE*`, `LOG_DUMP`, `LOG_CLEAR`, `LS/GET/PUT/RM`, `NAND_LS/NAND_GET`, `TITLES`, `TMD`, `LAUNCH*`, `WPAD_STATUS`, etc.
- `USB_BTN` decodifica el reporte XInput real (`00 14`, 20 bytes, sin handshake).
- Al entrar a USB Loader GX o a un juego se recarga el IOS y el server se cierra; hay que reabrirlo desde HBC.

Compilar:

```bash
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
export PATH="$DEVKITPPC/bin:$DEVKITPRO/tools/bin:$PATH"
make -C wii-debug-server
```

Para compilar Fakemote se necesita `stripios` (hay una copia funcional en `bin/stripios`; instalar en `$DEVKITPRO/tools/bin` o usar el que corresponda) y CMake con devkitPPC; ver `fakemote/README.md`.

## Estructura del repo

- `fakemote/` — código fuente Fakemote + `embedded-game-controller` (vendorizado, incluye driver `machenike_g5pro.c` y backend `ogc.c`).
- `sd-ready/` — archivos listos para copiar a la SD (apps, configs de USB Loader GX, perfiles de Nintendont).
- `d2x-g5pro/` — paquete del instalador d2x con `FAKEMOTE.app`.
- `wii-debug-server/` — servidor de depuración (fuente, DOL, README).
- `wii-cli/` y `bin/wii-cli` — cliente CLI para el debug server.
- `bin/stripios` — utilidad para compilar el módulo FAKEMOTE.
- `docs/MAPEO_CORRECTO_G5PRO_WII.md` — mapeo canónico verificado.
- `docs/CONTEXTO_COMPLETO.md` — contexto completo y bitácora del proyecto.
- `machenike-g5pro/ESTADO_G5PRO_WII.md` — estado resumido y pasos en consola.
- `backups/` — respaldos locales ignorados por git (no se suben).

## Notas y seguridad

- No hay tokens ni credenciales en el repo; el remote local usa un PAT que no se versiona ni se expone.
- `~/Descargas/FAKEMOTE.app` original debe permanecer intacto (`aacbcf40…`).
- Antes de instalar un `FAKEMOTE.app` nuevo verificar **5 PHDR** (`readelf -h`) y tamaño ~31–35 KB.
- En USB: lecturas de 32 bytes; `ret=-5` es timeout/error intermitente; nunca pedir 64 bytes.
- `wii-cli put` puede fallar con `Resource temporarily unavailable (os error 11)`; reintentar o copiar por SD montada.

## Créditos

- Fakemote y embedded-game-controller (upstream: xerpi / embedded-game-controller).
- Diagnóstico y pruebas locales en consola Wii (OpenCode + sesión previa DeepSeek Harness).
