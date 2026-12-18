# Contexto completo del proyecto (para retomar por otra IA/sesión)

Última actualización: 2026-12-17 (America/Mazatlan).  
Repo: `Lolovonito/wii-machenike-g5pro-fakemote` (rama `main`).  
Ruta local: `/home/ada/Proyectos/wii-tools`.

## 1) Objetivo

Hacer funcionar el control **Machenike G5 Pro** (dongle 2.4G USB, `2345:E02F`) al 100% en Nintendo Wii:
- **Wii (juegos de disco/USB Loader GX)**: vía Fakemote en cIOS 252.
- **GameCube**: vía Nintendont (`controllers/*.ini`).
- **Smash Bros Brawl**: arrancar normal (sin pedir disco) y con control funcional.

## 2) Estado real confirmado

- **OK**: menú USB Loader GX detecta el mando.
- **OK**: juegos de GameCube funcionan (Nintendont).
- **PENDIENTE (manual en consola)**: juegos de Wii. Falta reinstalar cIOS 252 con el `FAKEMOTE.app` nuevo.
- **No aplica a Fakemote**: Star Fox 64 WAD (VC) — no usa cIOS 252.

## 3) Diagnóstico raíz (definitivo)

### USB / HID
- Dongle `2345:E02F` (VID/PID).
- if#0: vendor `ff/5d/01` EP 0x81/0x01.
- if#1: HID mouse/keyboard EP 0x82 (reports 2/5/6) — **no es el gamepad**.
- if#2: HID gamepad EP 0x83, **report ID 0x04, 32 bytes** — **este es el gamepad**.

### Fix aplicado (código)
- `fakemote/embedded-game-controller/embedded-game-controller/backends/ogc.c`: adjuntar if#2 para E02F.
- `fakemote/embedded-game-controller/embedded-game-controller/usb_drivers/machenike_g5pro.c`: parsear report 0x04 (32B), ejes 3-6, botones 7-9, sin XInput handshake.
- Copias de referencia en `machenike-g5pro/driver/`.

### Mapeo report 0x04
```
[0]=0x04 [1]=0x11 [2]=0x07
[3]=LX [4]=LY [5]=RX [6]=RY
[7]=A(01) B(02) X(04) Y(08)
[8]=START(08) L1(10) L2(20) HOME(40) R1(80)
[9]=L3(01) R3(02) BACK(10) R2(20)  (según capturas)
```

## 4) Configs

### Nintendont
- `sd-ready/controllers/2345_E02E.ini`
- `sd-ready/controllers/2345_E02F.ini`
- Claves: `Polltype=1 DPAD=1 DigitalLR=1 MultiIn=1 MultiInValue=04` + mapeo por bytes.

### USB Loader GX
- `usbloader_gx_cfg/GXGlobal.cfg`: `LoaderIOS=252`, `cios=252`, `autoios=1` (**CUSTOM**), `BlockIOSReload=2`, `NINUSBHID=1`.
- `usbloader_gx_cfg/GXGameSettings.cfg`: RSBE01/S72E01 con `ios:252; autoios:1; iosreloadblock:1; vipatch:1; patchFix480p:1` (RSBE01 ocarina:0).
- **Regla crítica**: en USB Loader GX `0=AUTO, 1=CUSTOM`. AUTO puede elegir un cIOS sin FAKEMOTE (ej. base 56 para Smash) => control no funciona en juego aunque sí en menú.

## 5) Artefactos / builds

- FAKEMOTE fix: SHA256 `2aa9159a89ab70395c2289a5a7d19fec80ddb6684378c4813f344bf92e31c796`, 31360 bytes.
- Ubicación SD (Wii): `sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app` (subido por wii-cli).
- Ubicación repo: `sd-ready/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app` (copiar a SD si se usa montaje).
- Debug server: v0.7.1, IOS252, `wii-debug-server/`.

## 6) Qué hizo DeepSeek Harness (resumen de sesión revisada)

Sesión local revisada: `/home/ada/.dsh/sessions/--home-ada-Documentos-deepseek-harness-default-workspace--/session-f81c3d12-462b-4dc3-9d27-fc5dc7503a1b/session.v4.jsonl.zstd` (2.2MB, ~818 registros extraídos; digest en `/tmp/dsh_digest.md` durante análisis).

Aportes clave de DSH:
- Confirmó por descriptor HID que el gamepad es if#2 EP 0x83 report 0x04 (if#1 es mouse/teclado).
- Detectó el bug conceptual `autoios 0=AUTO / 1=CUSTOM` leyendo el código fuente de USB Loader GX.
- Recomendó no usar monitor USB en loop por conflicto; usar wii-cli.
- Indicó que la SD no estaba montada y que había que subir por `wii-cli`.
- Validó que el build nuevo no estaba instalado en cIOS 252 (solo en SD) y que faltaba reinstalar.

## 7) Lo que falta (pasos exactos)

1. En Wii: d2x cIOS Installer → base 58 / d2x-v11-beta3 / slot 252 / rev 65535 → instalar.
2. USB Loader GX: juego Wii con IOS 252 + Auto IOS=Custom + iosreloadblock=1.
3. Probar Smash Brawl (RSBE01). 
4. Si falla: abrir debug server, `./bin/wii-cli 192.168.1.109 usb-scan` y capturar reportes; confirmar TMD slot 252.

## 8) Problemas conocidos / trampas

- `wii-cli put` puede dar `os error 11` (Resource temporarily unavailable): reintentar o copiar por SD montada.
- No confundir E02E vs E02F ni if#1 vs if#2.
- `autoios=0` NO significa desactivado: significa AUTO.
- Star Fox 64 WAD (VC) no prueba Fakemote.
- El monitor USB en loop del debug server puede interferir; mantener diagnóstico por red.

## 9) Archivos importantes

- `README.md` — guía principal.
- `docs/CONTEXTO_COMPLETO.md` — este archivo.
- `docs/SESION_DEEPSEEK_HARNESS.md` — retrospectiva DSH.
- `machenike-g5pro/ESTADO_G5PRO_WII.md` — estado operativo.
- `machenike-g5pro/driver/*.c` — copias de driver/backend.
- `sd-ready/controllers/2345_E02*.ini` — perfiles Nintendont.
- `usbloader_gx_cfg/GXGlobal.cfg`, `GXGameSettings.cfg` — configs loader.
- `wii-debug-server/source/main.c` — server diagnóstico.

## 10) Credenciales / seguridad

- No hay secretos en el repo. El token de DSH se recibió en chat y no se guardó. El remote git contiene PAT en `.git/config` local (no commiteado); evitar exponerlo.
