# Machenike G5 Pro en Wii (Fakemote + Nintendont) — estado y pasos

## Resumen
- Mando: Machenike G5 Pro (dongle 2.4G). En la Wii se ve como `2345:E02F` (USB HID vendor/gamepad).
- Hallazgo clave (USB_HID_DESC en IOS252): el gamepad real es **interfaz HID 2, endpoint IN 0x83, report ID `0x04`, 32 bytes**. La interfaz 1 (EP 0x82) es teclado/ratón (reports 2/5/6).
- Resultado confirmado por el usuario: funciona en **menú de USB Loader GX** y en **juegos de GameCube (Nintendont)**. Falta que funcione en **juegos de Wii** (requiere reinstalar cIOS 252, ver abajo).

## Qué se corrigió (raíz)
1. **Fakemote (driver `machenike_g5pro.c`)**: parseo del report HID `0x04` (32 bytes) con ejes LX/LY/RX/RY y botones (A/B/X/Y, L1/R1/L2/R2, START/BACK/HOME/L3/R3). Sin handshake XInput para `E02F` en esta ruta.
2. **Backend OGC (`backends/ogc.c`)**: para `2345:E02F` se adjunta la **interfaz 2** (gamepad) y no la 1 (ratón). Se usa transferencia intr HID correcta (`host_fd == ven_fd` solo para vendor real).
3. **Nintendont (`sd-ready/controllers/`)**: `2345_E02E.ini` y `2345_E02F.ini` con `Polltype=1`, `DPAD=1`, `DigitalLR=1`, `MultiIn=1`, `MultiInValue=04` y mapeo por bytes del report `0x04` (ej. A=`7,01`, B=`7,02`, X=`7,04`, Y=`7,08`, L=`8,10`, R=`8,80`, Z/R2=`8,20`, Start=`8,08`, Home=`8,40`, sticks 3/4/5/6).
4. **USB Loader GX (`usbloader_gx_cfg/`)**: `LoaderIOS=252`, `cios=252`, `NINUSBHID=1`. **Importante**: `autoios` debe ser `1` (**CUSTOM**). En USB Loader GX `0=AUTO` y `1=CUSTOM` (no “apagado”); con AUTO puede ignorar el IOS 252. También `GXGameSettings.cfg` (S72E01/RSBE01): `ios:252; autoios:1; iosreloadblock:1; vipatch:1; patchFix480p:1`.

## Fuente de los cambios de código
- `machenike-g5pro/driver/machenike_g5pro.c` — driver HID report 0x04 (gamepad E02F, if#2).
- `machenike-g5pro/driver/ogc.c` — backend OGC: adjunta if#2 para E02F y usa transfer ven/hid correcta.
- `wii-debug-server/source/main.c` — monitor USB en vivo en pantalla.
5. **Wii Debug Server** (`wii-debug-server`): test USB en vivo en pantalla (`[TEST USB]`) que lee el mando por USB y muestra bytes (reemplaza el test WPAD Bluetooth que no aplica a Fakemote).

## Builds / artefactos
- `FAKEMOTE.app` (nuevo, el que funciona): SHA256 `2aa9159a89ab70395c2289a5a7d19fec80ddb6684378c4813f344bf92e31c796` (31360 bytes). Copiado a `sd-ready/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app` y subido a la SD (`sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`).
- Debug server v0.7 (IOS252, `<ios version="252"/>`) con monitor USB en vivo; `boot.dol` subido a `sd:/apps/wii-debug-server/`.

## Cómo hacerlo funcionar en juegos de WII (paso manual en la consola)
> GameCube ya funciona (Nintendont lee el `.ini` directo). El menú de USB Loader GX también. Los juegos de Wii usan el módulo **FAKEMOTE dentro del cIOS 252**, así que hay que reinstalar el cIOS con el `FAKEMOTE.app` nuevo:

1. En la Wii abre **d2x cIOS Installer**.
2. Selecciona: base **58**, cIOS **d2x-v11-beta3**, slot **252**, revisión **65535** (instalación offline; WADs en la SD: `IOS38/56/57/58 v4123/v5661/v5918/v6175`).
3. Instalar (reescribe el slot 252 con el FAKEMOTE nuevo que ya está en `sd:/apps/d2x-cios-installer/d2x-v11-beta3/FAKEMOTE.app`).
4. Abre USB Loader GX y lanza el juego de Wii con **IOS 252** y **Auto IOS = Custom** (`iosreloadblock=1`). (Las configs global/per-juego ya están preparadas en `usbloader_gx_cfg/`.)
5. Verificar: en un juego de Wii el mando responde. Si no, abrir el debug server (HBC) y confirmar en `[TEST USB]` que los bytes cambian al mover el mando.

## Notas
- **Star Fox 64 (WAD/VC/N64)** no usa cIOS 252/Fakemote: depende del modo del mando, no de este driver.
- `2345:E02F` también expone if#0 (vendor ff/5d/01) e if#1 (teclado/ratón). El gamepad para juegos es if#2/report `0x04`.
- SYSCONF (`BT.DINF`) y pairing de “Fake Wiimote” los gestiona Fakemote al cargar el cIOS; si un juego no responde, revisar que realmente corre bajo 252 y que el cIOS se reinstaló con el `FAKEMOTE.app` nuevo.
- No se commitean binarios/build salvo los de `sd-ready`/configs necesarios; los `.dol/.elf/.o` del debug server están en el árbol pero idealmente no versionarlos.
