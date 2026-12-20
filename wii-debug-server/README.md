# Wii Debug Server

Servidor TCP para diagnóstico remoto de la Wii por Wi‑Fi/LAN. Pensado para depurar el control **Machenike G5 Pro** (`2345:E02F`) con Fakemote/Nintendont y el estado del cIOS.

## Estado actual
- Versión: **0.10.3**
- IOS: **252** (se recarga a IOS 252 al iniciar)
- Puerto: **7331**
- Pantalla: muestra estado del servidor y estado de cliente (**CONECTADO/DESCONECTADO**, cambia color/texto, no lista historial).

## Uso
1. Copia `wii-debug-server.dol` a `sd:/apps/wii-debug-server/boot.dol` y `meta.xml` junto.
2. Abre desde Homebrew Channel (con red activa).
3. Conéctate desde PC: `./bin/wii-cli 192.168.1.109 ping` o `nc 192.168.1.109 7331`.
4. Envía `HELP` para ver comandos.

> Nota: al entrar a USB Loader GX / un juego se recarga el IOS y el server se cierra. Vuelve al HBC para reabrirlo.

## Comandos (TCP, una línea por comando)
| Comando | Descripción |
|---|---|
| `PING` | Responde `PONG`. |
| `HELP` | Lista comandos disponibles. |
| `INFO` | Info de IOS/memoria/versión. |
| `CURRENT_TITLE` / `TITLE_CURRENT` | ID del título actual vía `ES_GetTitleID`. |
| `LOG_DUMP` / `LOG_CLEAR` | Volcar/limpiar el registro de eventos en RAM (con timestamps). |
| `LS <path>` | Lista directorio SD/USB (ej. `LS sd:/`). |
| `GET <path>` | Descarga/lee archivo. |
| `PUT <size> <path>` | Recibe `<size>` bytes y los guarda. |
| `RM <path>` / `MKDIR <path>` / `RMDIR <path>` | Gestión de archivos. |
| `NAND_LS <path>` / `NAND_GET <path>` | Lectura NAND (solo lectura). |
| `MEM <hex_addr> <len>` | Lee memoria. |
| `MEM_WRITE <hex_addr> <len>` | Escribe memoria. |
| `POKE32 <hex_addr> <hex_val>` | Escribe u32. |
| `TITLES` | Lista títulos instalados. |
| `TMD <title_id_hex>` | Muestra TMD (ej. `TMD 00000001000000fc` para IOS252). |
| `USB_SCAN` | Escanea USB HID/VEN. |
| `USB_HID_DESC` | Descriptores HID. |
| `USB_READ <cls> <vid> <pid> <ep> <len> <count>` | Lee interrupt IN. |
| `USB_READ_ID <vid> <pid> <ep> <len> <count>` | Lee por VID/PID (`<dev_id> <ep> <len> <count>` también válido). |
| `USB_READ_ALL <vid> <pid> <ep> <len> <count>` | Lee todos los dispositivos. |
| `USB_READ_RID <vid> <pid> <ep> <len> <count> <rid>` | Lee y filtra por report ID. |
| `USB_WRITE <cls> <vid> <pid> <ep> <hex...>` | Escribe interrupt OUT (buffer alineado a 32). |
| `USB_WRITE_ID <dev_id> <ep> <hex...>` | Escribe interrupt OUT por `dev_id`. |
| `USB_BTN [vid] [pid] [ep] [count] [hid]` | Decodifica botones del G5 Pro (reporte XInput real `00 14`, 20 B; botones en bytes 2–3, HOME=`byte3 0x04`, default `2345:e02f` ep `0x81`). Lee 32 B **sin handshake**. |
| `HTTP` | Interfaz web y API en el mismo puerto 7331: `/`, `/api/status`, `/api/log`, `/api/titles`, `/api/usb`, `/api/btn`. |
| `WPAD_STATUS` | Estado WPAD (probe/type/held/down). |
| `LAUNCH <title_id_hex>` | Lanza título por ID. |
| `LAUNCH_DOL <path>` | Carga y ejecuta un DOL (ej. `sd:/apps/usbloader_gx/boot.dol`). |
| `LAUNCH_HBC` | Lanza el Homebrew Channel. |
| `LAUNCH_USBLOADER` | Abre USB Loader GX (busca su `boot.dol` en SD/USB). |
| `RESTART_SELF [path]` | Reinicia este server (por defecto `sd:/apps/wii-debug-server/boot.dol`). |
| `WII_MENU` | Regresa al menú de Wii. |
| `IOS_RELOAD <num>` | Recarga IOS. |
| `REBOOT` / `POWEROFF` / `MENU` | Reinicia / apaga / menú sistema. |
| `EXIT` | Sale al loader (HBC). |
| `QUIT` | Cierra la sesión del cliente. |

## Build
```bash
export DEVKITPRO=/opt/devkitpro DEVKITPPC=/opt/devkitpro/devkitPPC
export PATH="$DEVKITPPC/bin:$DEVKITPRO/tools/bin:$PATH"
make -C wii-debug-server
```

## Notas
- El reporte XInput real del Machenike G5 Pro `2345:E02F` es `00 14` (20 bytes; se pide leyendo 32): botones en bytes 2–3 (A/B y X/Y invertidos tipo Switch), gatillos en bytes 4–5, sticks `s16 LE` en bytes 6–13. Ver `docs/MAPEO_CORRECTO_G5PRO_WII.md`.
- **No enviar handshake XInput** (`01 03 06` a ep `0x01`): devuelve `-5` y deja las lecturas IN en `-5` en el mismo `fd`.
- **0.10.1**: en libogc 3.2.1 los `device_id` USB V5 (p. ej. `0xe6180025`) son `s32` negativos y `USB_OpenDevice` los devuelve tal cual en `fd`. Las comprobaciones deben ser `fd == -1` (no `fd < 0`).
- **0.10.2**:
  - Corrige el cuelgue del servidor cuando el callback de `USB_ReadIntrMsgAsync` devolvía error (p. ej. `-5`): `hex_dump` recibía `(u32)-5` (~4 GiB). Ahora `hex_dump` está acotado y todos los `USB_READ*` validan/acotan `len`, `count` y resultados negativos.
  - `USB_BTN` y `/api/btn` leen 32 bytes (no 64) y reportan `async_err`/`read_err` reales.
  - `USB_WRITE` / `USB_WRITE_ID` usan buffer `memalign(32, 256)` (libogc exige `rpData` alineado a 32) y liberan/cierran correctamente en errores.
  - `USB_SCAN` ya imprime `ep`, `attr`, `maxps` e `ivl` de cada endpoint.
- **0.10.3**:
  - Elimina el handshake XInput `01 03 06` (devolvía `-5` y rompía las lecturas siguientes).
  - Decodificación corregida del reporte XInput real (bytes 2–3, 4–5, 6–13).
  - `USB_SCAN` lista tanto `/dev/usb/hid` (clase HID) como `/dev/usb/ven` (clase 0); el dongle compuesto `2345:E02F` aparece como dos dispositivos HID separados (`if#1` teclado/ratón e `if#2` gamepad).
