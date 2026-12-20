# Contexto completo del proyecto (para retomar por otra IA/sesión)

Última actualización: 2026-12-20 (America/Mazatlan).  
Repo: `Lolovonito/wii-machenike-g5pro-fakemote` (rama `main`).  
Ruta local: `/home/ada/Proyectos/wii-tools`.

> **Estado al corte (2026-12-20):** el usuario reinstaló cIOS 252 con el build `eb78023d…` y probó en consola. **Dragon Ball Z: Budokai Tenkaichi 3 ya detecta el G5 (Classic Controller) y muestra 1 solo jugador** (corregido el doble Wiimote). **Kirby's Dream Collection sigue sin responder a ningún botón.** Con **GameCube + G5 al mismo tiempo, ambos controlan al jugador 1** en Tenkaichi 3 y USB Loader GX. Smash Brawl sigue pendiente por "insertar disco" y hay un crash menor a media partida en Tenkaichi 3.

## 1) Objetivo

Hacer funcionar el control **Machenike G5 Pro** (dongle 2.4G USB, `2345:E02F`) al 100% en Nintendo Wii:
- **Juegos de Wii (USB Loader GX)**: vía Fakemote en cIOS 252.
- **GameCube**: vía Nintendont (`controllers/*.ini`).
- **Kirby's Dream Collection**: que responda a botones.
- **GC + G5 simultáneos**: que cada control sea un jugador independiente (no ambos P1).
- **Smash Bros Brawl**: arrancar normal (sin pedir disco) y con control funcional.

## 2) Estado real confirmado

- **OK**: menú USB Loader GX detecta el mando.
- **OK**: juegos de GameCube funcionan (Nintendont).
- **OK**: `wii-debug-server` 0.10.3 (`2701cb76…`, 540,448 B) y mapeo XInput real verificados.
- **OK**: cIOS 252 reinstalado por el usuario con el build `eb78023d…`; en Tenkaichi 3 el G5 funciona como Classic Controller y aparece **1 solo jugador** (el doble Wiimote quedó corregido).
- **FALLA**: Kirby's Dream Collection (`S72E01`): ningún botón responde. El override a Wiimote lateral (`WIIMOTE_EXT_NONE` + `sideways=true`) no está funcionando en el juego; falta diagnosticar (¿Title ID real?, ¿reportes/status/IR?, ¿mapeo lateral?).
- **PENDIENTE**: GC + G5 simultáneos comparten P1 en Tenkaichi 3 y USB Loader GX. Investigar asignación de jugadores/LEDs/orden de fake Wiimotes o si es comportamiento del juego/loader.
- **PENDIENTE**: error de "insertar disco" en Smash Brawl (sin diagnosticar).
- **PENDIENTE**: crash a media partida en Tenkaichi 3 (el usuario lo calificó como "nada grave"; sin diagnóstico).
- **No aplica a Fakemote**: Star Fox 64 WAD (VC) — no usa cIOS 252.

## 3) Causa de los 2 Wiimotes y fix

- El dongle `2345:E02F` es compuesto. `/dev/usb/hid` de cIOS presenta **cada interfaz como un dispositivo distinto**:
  - **if#0**: vendor `ff/5d/01` EP 0x81/0x01 (XInput; visible en `/dev/usb/ven`).
  - **if#1**: HID `03/01/02` EP 0x82 (teclado/ratón) — no es el gamepad.
  - **if#2**: HID `03/01/00` EP 0x83 (gamepad, reporte XInput real `00 14`; en modo HID previo reporte `0x04`).
- El build `58f4edcb…` no filtraba la interfaz: adjuntaba if#1 e if#2, creaba dos `egc_input_device_t` y activaba dos `fake_wiimotes` (`MAX_INPUT_DEVS=2`, `MAX_FAKE_WIIMOTES=2`). Eso explicaba "2 controles conectados todo el tiempo" y el P1 duplicado.
- **Fix en `fakemote/embedded-game-controller/embedded-game-controller/backends/ogc.c`**: `usb_hid_v5_get_descriptors` devuelve `iface_num` (busca descriptor de interfaz HID en la salida de `GETDEVPARAMS`) y `handle_device_change_reply` solo adjunta en HID:
  - `E02F` si `iface_num == 2` (gamepad), descartando if#1.
  - `E02E` si `iface_num == 0`.
- El worker VEN sigue aceptando solo Rock Candy (`0x0E6F:0x011F`), así que no adjunta el if#0 del G5.
- Se eliminó `log_to_sd()` de `ogc.c`: era código muerto y no puede enlazarse (el módulo IOS se compila con `-nostdlib`, sin libc/FAT).

## 4) Mapeo del control (XInput real)

- **Fuente de verdad:** `docs/MAPEO_CORRECTO_G5PRO_WII.md` (copia en `~/Descargas/MAPEO_CORRECTO_G5PRO_WII_2026-12-19.md`, SHA-256 `307d6ab8…`).
- Reporte `00 14` de 20 bytes: botones en bytes 2–3 (A/B y X/Y tipo Switch), gatillos analógicos en bytes 4–5, sticks `s16 LE` en bytes 6–13. **Sin handshake** (`01 03 06` devuelve `-5` y deja lecturas en `-5`).
- En `machenike_g5pro.c` los botones físicos se mapean a posiciones EGC: A físico→SOUTH, B→EAST, X→WEST, Y→NORTH; HOME→GUIDE; gatillos >64 → LEFT/RIGHT_PADDLE1.
- El modo alterno HID `0x04` queda como fallback histórico; no es el mapeo principal.

## 5) Configs

### Nintendont
- `sd-ready/controllers/2345_E02E.ini`, `2345_E02F.ini` (mapeo reporte HID `0x04`, modo alterno).

### USB Loader GX
- `sd-ready/apps/usbloader_gx/GXGlobal.cfg`: `LoaderIOS=252`, `cios=252`, **`autoios=1` (CUSTOM)**, `BlockIOSReload=2`, `NINUSBHID=1`.
- `sd-ready/apps/usbloader_gx/GXGameSettings.cfg`: RSBE01/S72E01/RDSE70 y otros con `ios:252; autoios:1; iosreloadblock:1; vipatch:1; patchFix480p:1`.
- **Regla crítica**: en USB Loader GX `0=AUTO, 1=CUSTOM`. AUTO puede elegir un cIOS sin FAKEMOTE (p. ej. base 56 para `RSB*`) => control no funciona en juego aunque sí en menú.
- `DMLNoDisc2:1` en `RSBE01` es sobrante (opción de GameCube/DML) y probablemente irrelevante para el error de Smash; confirmar en consola.

## 6) Overrides por Title ID en Fakemote

En `fakemote/source/input_device.c`:
- Kirby `S72E01`/`S72P01`/`S72J01` → `WIIMOTE_EXT_NONE` + `sideways=true`.
- Tenkaichi 3 `RDSE70`/`RDSPAF`/`RDSJAF` → `WIIMOTE_EXT_CLASSIC` + `sideways=false`.
- Smash `RSBE01`/`RSBP01`, Mario Kart, NSMB Wii, Kirby Return to Dream Land → `WIIMOTE_EXT_NONE` normal.
- En modo Classic se inyecta GUIDE y L3 como HOME del núcleo.
- Combo BACK+START cicla extensiones.

## 7) Artefactos / builds

- **FAKEMOTE actual (fix if#2):** `eb78023d8528d5bcc22c7ef5a7750fa6ac1c3cfa1e9cb5d3e7c1fb1c2aaa35f2`, **34,308 bytes, 5 PHDR**.
  - `sd-ready/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`
  - `d2x-g5pro/d2x-v11-beta3/FAKEMOTE.app`
  - Instalado en cIOS 252 de la consola por el usuario.
- FAKEMOTE anterior sin filtro: `58f4edcb…` (34,148 B), respaldo local en `backups/` (ignorado por git).
- `wii-debug-server` 0.10.3: `2701cb76…`, 540,448 B, en `wii-debug-server/wii-debug-server.dol` y `sd-ready/apps/wii-debug-server/boot.dol`.
- `~/Descargas/FAKEMOTE.app` original intacto: `aacbcf40…`, 31,440 B; no modificar.

## 8) Repo limpio (2026-12-20)

- `fakemote/` ahora está **vendorizado** como archivos normales del repo (antes era un gitlink sin `.gitmodules` que no mostraba el código nuevo). Incluye `embedded-game-controller` con driver y backend modificados.
- Se eliminaron del repo: `diag/`, `usbloader_gx_cfg/` (duplicado; configs canónicas en `sd-ready/apps/usbloader_gx/`), `docs/SESION_DEEPSEEK_HARNESS.md` (retrospectiva vieja), `wii-cli/target/`, `wii-debug-server/build/`, `wii-debug-server/wii-debug-server.elf`, copias duplicadas en `machenike-g5pro/driver/` y notas HID viejas.
- `.gitignore` raíz ignora `backups/`, builds y artefactos.
- `backups/` local conserva builds anteriores y bundles de historial de fakemote/egc (no se suben).

## 9) Pasos siguientes

1. **Kirby's Dream Collection**: confirmar Title ID real que ve el juego (`S72E01` u otro), si `current_title_id()` devuelve el valor esperado bajo cIOS, y si el override se aplica a tiempo. Probar overrides alternos (Classic, Nunchuk, Wiimote normal) y revisar reportes `0x30`/status/IR/`map_wiimote_sideways`. Si hace falta, instrumentar diagnóstico en la Wii.
2. **GC + G5 como jugadores independientes**: revisar cómo asignan P1/P2 Tenkaichi 3 y USB Loader GX; revisar LEDs (`input_device_set_leds`), índice/orden de `fake_wiimotes[]`, `MAX_FAKE_WIIMOTES 2` y si el GC en puerto 1 siempre es P1 nativo.
3. **Smash Brawl**: diagnosticar "insertar disco".
4. **Crash de Tenkaichi 3**: si vuelve a ocurrir, capturar condiciones/log.
5. Tras cambios de código: compilar en `fakemote/build`, verificar 5 PHDR/tamaño/sha256, actualizar copias en `sd-ready/` y `d2x-g5pro/`, subir por `wii-cli put`, reinstalar cIOS 252 manualmente y probar.

## 10) Problemas conocidos / trampas

- `wii-cli put` puede dar `os error 11` (Resource temporarily unavailable): reintentar o copiar por SD montada.
- No confundir E02E vs E02F ni if#1 vs if#2.
- `autoios=0` NO significa desactivado: significa AUTO.
- Lecturas USB: pedir 32 bytes; `ret=-5` es timeout/error intermitente; nunca usar 64 bytes.
- El monitor USB en loop del debug server puede interferir; mantener diagnóstico por red.
- No tocar `/home/ada/Descargas/FAKEMOTE.app` ni credenciales ajenas en `~/Descargas/`.
- Al entrar a USB Loader GX/juego se cierra el debug server; reabrirlo desde HBC.

## 11) Archivos importantes

- `README.md` — guía principal.
- `docs/CONTEXTO_COMPLETO.md` — este archivo.
- `docs/MAPEO_CORRECTO_G5PRO_WII.md` — mapeo canónico verificado.
- `fakemote/source/input_device.c` — overrides por Title ID, mapeo sideways, reportes.
- `fakemote/source/fake_wiimote.c`, `fakemote/source/fake_wiimote_mgr.c` — Wiimote fake y asignación.
- `fakemote/embedded-game-controller/embedded-game-controller/usb_drivers/machenike_g5pro.c` — driver XInput/HID.
- `fakemote/embedded-game-controller/embedded-game-controller/backends/ogc.c` — backend USB (filtro if#2/if#0).
- `sd-ready/apps/usbloader_gx/GXGlobal.cfg`, `GXGameSettings.cfg` — configs loader.
- `sd-ready/controllers/2345_E02*.ini` — perfiles Nintendont.
- `wii-debug-server/source/main.c` — server diagnóstico.
- `machenike-g5pro/ESTADO_G5PRO_WII.md` — estado resumido.

## 12) Credenciales / seguridad

- No hay secretos en el repo. El remote git contiene un PAT en `.git/config` local (no commiteado); no exponerlo. Antes de commit/push revisar `.gitignore`, `git status` y `git diff`.
