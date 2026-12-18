# Wii Debug Server

Servidor TCP para diagnóstico remoto de la Wii por Wi‑Fi/LAN. Pensado para depurar el control **Machenike G5 Pro** (Fakemote/Nintendont) y el estado del cIOS.

## Estado actual
- Versión: **0.9.1**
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
| `INFO` | Info de IOS/memoria. |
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
| `USB_READ_ID <vid> <pid> <ep> <len> <count>` | Lee por VID/PID. |
| `USB_READ_ALL <vid> <pid> <ep> <len> <count>` | Lee todos los dispositivos. |
| `USB_WRITE <vid> <pid> <ep> <hex...>` | Escribe interrupt OUT. |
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
- El reporte `0x04` (32 bytes) del Machenike G5 Pro `2345:E02F` es el gamepad; reportes `00/...` son otros HID del mismo dongle (mezcla normal).
