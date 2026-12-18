# Sesión DeepSeek Harness — revisión completa (retrospectiva)

> Fuente revisada: sesión local DeepSeek Harness  
> `session_id`: `session-f81c3d12-462b-4dc3-9d27-fc5dc7503a1b`  
> Archivo: `/home/ada/.dsh/sessions/--home-ada-Documentos-deepseek-harness-default-workspace--/session-f81c3d12-462b-4dc3-9d27-fc5dc7503a1b/session.v4.jsonl.zstd`  
> CWD de la sesión: `/home/ada/Documentos/deepseek-harness/default-workspace`  
> Fecha (epoch ms en sesión): 2026-12-17 (zona America/Mazatlan en este entorno)  
> Nota: la UI web `http://127.0.0.1:3080/` pide token; el contexto completo se revisó descomprimiendo el `.jsonl.zstd` local.

## Objetivo de la sesión (DSH)

Hacer que el Machenike G5 Pro (dongle 2.4G, visto como `2345:E02F`) funcione al 100% en Wii:
- Menú/juegos Wii vía **Fakemote** (cIOS 252, d2x-v11-beta3 base 58).
- Juegos GameCube vía **Nintendont** (`sd:/controllers/*.ini`).
- Smash Bros Brawl sin error de disco/IOS incorrecto.
- Debug server para diagnóstico por red.

## Hallazgos clave (confirmados por DSH)

### 1) El gamepad real del E02F es HID interfaz 2 (report 0x04)
- `USB_HID_DESC` en IOS252 mostró:
  - if#0: vendor `ff/5d/01` EP `0x81/0x01` (XInput-like/vendor).
  - if#1: HID `03/01/02` EP `0x82` (teclado/ratón, report IDs 2/5/6).
  - if#2: HID `03/01/00` EP `0x83` (**gamepad**, report ID `0x04`, 32 bytes).
- Las lecturas `04 11 07 ...` observadas por EP 0x82 salían del gamepad (confusión de interfaz en lectura HID); la interfaz correcta a adjuntar para el gamepad es **if#2**.
- Conclusión DSH: “Tu filtro `iface_num!=1` adjunta if#1 (ratón). Corrige a `iface_num==2` y para e02f no uses is_xinput/handshake XInput; lee 32 bytes y parsea report 0x04”.

### 2) `autoios` en USB Loader GX: 0=AUTO, 1=CUSTOM (error crítico de config)
- DSH inspeccionó código fuente de USB Loader GX (`source/settings/SettingsEnums.h`, `GameBooter.cpp`):
  - `GAME_IOS_AUTO = 0`
  - `GAME_IOS_CUSTOM = 1`
- La config puesta como `autoios:0` significaba **AUTO**, no “apagado”. En AUTO, el loader selecciona cIOS por base IOS solicitada por el juego (TMD), pudiendo ignorar `ios:252`.
- Ejemplo crítico: Smash Bros Brawl (RSBE01) fuerza/requested IOS base 56 en lógica AUTO; AUTO podía elegir un cIOS base 56 **sin FAKEMOTE**, mientras el menú corría en 252. Esto explica “funciona en menú / no en juego”.
- Corrección: `autoios=1` (CUSTOM) global y por juego, con `ios=252`.

### 3) Block IOS Reload
- `BlockIOSReload` (global) = 2 (Auto). Con d2x v11 >= v6, Auto habilita bloqueo. `iosreloadblock:1` por juego se mantuvo para Brawl.
- Para que el bloqueo sea efectivo y se use el cIOS con FAKEMOTE, el juego debe lanzarse con el IOS correcto (252) y no ser re-seleccionado por AUTO.

### 4) Debug server / diagnóstico
- WPAD_STATUS mejorado para mostrar `WPAD_Probe` (probe/type/held/down) — útil para ver si el Wiimote falso se conecta a nivel WPAD.
- Monitor USB en vivo en pantalla (`monitor_usb_gamepad`) fue útil para ver bytes, pero **causó conflicto/inestabilidad** al correr en el loop principal junto con FAKEMOTE/USB; se retiró del loop. Diagnóstico se hace por comandos `wii-cli`.
- Debug server v0.7/v0.7.1 corre bajo IOS 252 (reload a 252 en arranque).

### 5) SD no montada en PC / flujo de despliegue
- La SD no estaba montada en `/run/media/ada/4A21-0000` en varios momentos; DSH indicó subir con `wii-cli` a `sd:/`.
- `wii-cli put` puede fallar con `Resource temporarily unavailable (os error 11)`; alternativa: montar SD y copiar.

### 6) Estado de builds/hashes observado por DSH
- Build vieja en SD/cIOS: FAKEMOTE 31260/31264 bytes.
- Build nueva (fix if#2/report 0x04): `FAKEMOTE.app` SHA256 `2aa9159a89ab70395c2289a5a7d19fec80ddb6684378c4813f344bf92e31c796` (31360 bytes).
- DSH advirtió: “la build 31484 no está en la SD (sigue 31260) ni en cIOS 252 (31264)”. Luego se recompiló a 31360 (2aa9...) y se subió.

## Acciones realizadas (cronología consolidada)

1. **Inspección de configs y código USB Loader GX** (clonado temporal en `/tmp/ulgx_src`): se confirmó semántica de `autoios` y selección de IOS en `GameBooter.cpp`.
2. **Diagnóstico USB HID**: se identificó if#2/EP 0x83/report 0x04 como gamepad real; if#1 como mouse/teclado.
3. **Fix driver Fakemote** (`machenike_g5pro.c`):
   - Parseo de report `0x04` (32 bytes), ejes LX/LY/RX/RY bytes 3-6, botones en bytes 7-9.
   - `priv->is_xinput=false` para ruta E02F HID; sin handshake XInput.
   - `g5pro_request_data` lee EP IN `0x81` (endpoint lógico HID) con len 32.
4. **Fix backend OGC** (`ogc.c`): adjuntar `iface_num == 2` para `2345:E02F`; no adjuntar como ven excepto el caso ven específico existente.
5. **Build FAKEMOTE**: generado `FAKEMOTE.app` (2aa9..., 31360 B).
6. **Subida a SD por `wii-cli`**: `sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app` (confirmado 31360). También se subieron INIs.
7. **Configs Nintendont**: `sd-ready/controllers/2345_E02E.ini` y `2345_E02F.ini` con mapeo report 0x04.
8. **Configs USB Loader GX**: corregidas a `autoios=1` (CUSTOM), IOS 252, iosreloadblock=1.
9. **Debug server**: v0.7.1, IOS252, WPAD_STATUS con probe; monitor USB retirado del loop.
10. **Prueba real (usuario)**: “funciono en el menú de usb loader gx y en los juegos de gamecube pero no con wii, aun no he reinstalado el cIOS”. También funcionó en Star Fox 64 WAD cambiando modo con combinación de botones (esto es VC, no Fakemote/cIOS 252).

## Por qué NO funciona aún en juegos Wii (causa actual)

- El cIOS 252 instalado en NAND todavía contiene el FAKEMOTE viejo (antes del fix if#2/report 0x04) o no se reinstaló tras copiar el nuevo.
- GameCube funciona porque Nintendont usa el `.ini` + HID directo, no el módulo FAKEMOTE del cIOS.
- El menú USB Loader GX funciona por soporte HID propio del loader.
- Los juegos de Wii cargados por USB Loader GX usan cIOS 252 → necesitan el FAKEMOTE nuevo dentro del slot 252.

## Lo que falta (acción manual en consola)

1. Reinstalar cIOS 252 con d2x cIOS Installer:
   - base **58**, cIOS **d2x-v11-beta3**, slot **252**, rev **65535**.
   - (el `FAKEMOTE.app` nuevo ya está en la SD en la ruta del instalador).
2. En USB Loader GX: lanzar juego Wii con **IOS 252** y **Auto IOS = Custom** (`autoios=1`), `iosreloadblock=1`.
3. Probar en juego (Smash Brawl RSBE01 / S72E01). Si no responde: abrir debug server, verificar `[TEST USB]` / `usb-scan` / capturas.

## Comandos útiles (referencia)

```bash
# ping / estado
./bin/wii-cli 192.168.1.109 ping
./bin/wii-cli 192.168.1.109 ios-info
./bin/wii-cli 192.168.1.109 tmd 00000001000000fc

# USB
./bin/wii-cli 192.168.1.109 usb-scan
./bin/wii-cli 192.168.1.109 usb-hid-desc 2345 e02f

# subir archivos a SD de la Wii
./bin/wii-cli 192.168.1.109 put <local> sd:/ruta/destino
```

## Nota sobre “Star Fox 64 WAD”
Star Fox 64 en WAD es título VC/N64; no usa cIOS 252/Fakemote. Que funcione cambiando modo con combinación de botones del mando es coherente con el modo del propio control, no valida Fakemote para Wii disc/USB Loader.
