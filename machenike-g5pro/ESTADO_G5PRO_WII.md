# Machenike G5 Pro en Wii (Fakemote + Nintendont) — estado y pasos

## Resumen
- Mando: Machenike G5 Pro (dongle 2.4G). En la Wii se ve como `2345:E02F`.
- **Mapeo correcto verificado (2026-12-19):** reporte XInput real `00 14` (20 bytes): botones en bytes 2–3, gatillos en 4–5, sticks `s16 LE` en 6–13, **sin handshake**. Ver `docs/MAPEO_CORRECTO_G5PRO_WII.md` (copia en `~/Descargas/`).
- **Causa de los "2 Wiimotes falsos" (2026-12-20):** `/dev/usb/hid` presenta cada interfaz del dongle compuesto como dispositivo separado: `if#1` teclado/ratón (EP 0x82) e `if#2` gamepad (EP 0x83). El backend `ogc.c` del build `58f4edcb…` adjuntaba ambas y creaba dos `input_device` → dos fake Wiimotes.
- **Fix (build `eb78023d…`):** `ogc.c` filtra en HID por número de interfaz: `2345:E02F` solo `if#2`; `2345:E02E` solo `if#0`. VEN sigue solo para Rock Candy (`0x0E6F:0x011F`).
- **Probado en consola:** cIOS 252 reinstalado con `eb78023d…`; Dragon Ball Tenkaichi 3 detecta el G5 como Classic Controller y muestra **1 solo jugador** (doble Wiimote corregido).

## Pendientes activos
1. **Kirby's Dream Collection (`S72E01`)**: ningún botón responde. El override a Wiimote lateral (`NONE` + `sideways`) no funciona aún en el juego; investigar Title ID real, reportes/status/IR y mapeo lateral.
2. **GC + G5 simultáneos**: ambos controlan al jugador 1 en Tenkaichi 3 y USB Loader GX. Falta que cada control sea un jugador independiente (revisar asignación/LEDs/orden de fake Wiimotes o limitación del juego/loader).
3. **Smash Bros Brawl (`RSBE01`)**: error de "insertar disco" sin diagnosticar.
4. **Tenkaichi 3**: crash menor a media partida (sin diagnóstico; el usuario lo consideró "nada grave").

## Fuente de los cambios de código (canónica en el repo)
- `fakemote/source/input_device.c` — overrides por Title ID (Kirby lateral, Tenkaichi 3 Classic), mapeo `map_wiimote_sideways`, HOME en Classic, asignación de Wiimote.
- `fakemote/source/fake_wiimote.c` / `fake_wiimote_mgr.c` — Wiimote fake, extensiones, LEDs y asignación.
- `fakemote/embedded-game-controller/embedded-game-controller/usb_drivers/machenike_g5pro.c` — driver XInput real (bytes 2–3, 4–5, 6–13), sin handshake; conserva parseo HID `0x04`/`0x07` como fallback.
- `fakemote/embedded-game-controller/embedded-game-controller/backends/ogc.c` — filtro de interfaz `if#2` para `E02F` / `if#0` para `E02E`, workers HID y VEN.
- `wii-debug-server/source/main.c` — **0.10.3**: `USB_SCAN` HID+VEN, `USB_BTN` con mapeo XInput real sin handshake.

## Builds / artefactos
- **FAKEMOTE actual:** `eb78023d8528d5bcc22c7ef5a7750fa6ac1c3cfa1e9cb5d3e7c1fb1c2aaa35f2`, 34,308 B, 5 PHDR.
  - `sd-ready/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`
  - `d2x-g5pro/d2x-v11-beta3/FAKEMOTE.app`
  - Instalado en el cIOS 252 de la consola.
- FAKEMOTE anterior sin filtro: `58f4edcb…` (34,148 B), respaldo local en `backups/` (ignorado por git).
- `wii-debug-server` 0.10.3: `2701cb76…`, 540,448 B, en `wii-debug-server/wii-debug-server.dol` y `sd-ready/apps/wii-debug-server/boot.dol`.
- Configs USB Loader GX: `sd-ready/apps/usbloader_gx/GXGlobal.cfg` (`LoaderIOS=252`, `cios=252`, `autoios=1` CUSTOM, `BlockIOSReload=2`, `NINUSBHID=1`) y `GXGameSettings.cfg`.

## Cómo instalar / probar en la Wii (paso manual)
1. En la Wii abre **d2x cIOS Installer**.
2. Selecciona: base **58**, cIOS **d2x-v11-beta3**, slot **252**, revisión **65535**.
3. Instalar (usa el `FAKEMOTE.app` que debe estar en `sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`).
4. Abre USB Loader GX y lanza el juego de Wii con **IOS 252** y **Auto IOS = Custom** (`autoios=1`).
5. Probar: con solo el G5 Pro debe haber **1 Wiimote**; Tenkaichi 3 (Classic + HOME), Kirby (Wiimote lateral) y Smash Brawl.

## Notas
- **Star Fox 64 (WAD/VC/N64)** no usa cIOS 252/Fakemote: depende del modo del mando, no de este driver.
- No confundir `E02E` vs `E02F` ni `if#1` vs `if#2`.
- En USB Loader GX `autoios=0` significa AUTO (puede elegir un cIOS sin FAKEMOTE, p. ej. base 56 para `RSB*`); debe quedar `autoios=1` (CUSTOM).
- La SD no estaba montada en PC; subir por `wii-cli put` o copiar desde `sd-ready/`.
- No hay secretos en el repo; no subir credenciales.
