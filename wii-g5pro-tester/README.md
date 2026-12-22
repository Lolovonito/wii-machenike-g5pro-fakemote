# Wii G5 Pro Tester

Homebrew para Wii (devkitPPC/libogc, IOS 252) que sirve para probar el **Machenike G5 Pro** en consola: botones, sticks, gatillos, bateria y, en Modo Switch, el giroscopio/acelerometro con graficas y cubo 3D.

## Deteccion automatica

| Dispositivo | VID:PID | Protocolo | IMU |
|---|---|---|---|
| G5 Pro Modo Switch (USB-C) | `057e:2009` | Switch Pro: handshake USB `80 02/03/02/04` + subcomandos `03 30`, `41 03 00 01 01`, `40 01`, `48 01`, `30 01` | Si (`0x30`, 3 muestras de 12 B) |
| Dongle 2.4G XInput | `2345:e02f` | Reporte `00 14` de 20 B | No |
| G5 Pro DInput | `2345:e02e` | Reporte `0x07` de 11 B | No |
| Fallback HID | `2345:e02e/e02f` | Reporte `0x04` | No |

- Switch se prueba primero con handshake estilo SDL (paquetes de 64 B esperando ACK `0x81`/`0x21`). Si no hay ACK a `80 02`, reintenta estilo cIOS (2 B para `80 xx` y 49 B para subcomandos) y lo indica en pantalla.
- El dongle compuesto se sondea abriendo cada entrada de `USB_GetDeviceList` y probando endpoints IN candidatos (`0x81`, `0x83`, `0x82`) con timeout corto. No se envia handshake al dongle.
- Reconexion automatica y boton A del Wiimote para forzar reconexion.

## Controles (Wiimote)

- **HOME**: salir.
- **1**: calibrar giroscopio (1.5 s con el mando quieto).
- **2**: reiniciar vista (orientacion, grafica y bias no se tocan).
- **A**: reconectar el mando USB.
- **+ / -**: cambiar entre pantalla principal y diagnostico USB/protocolo.

## Compilar

```bash
export DEVKITPRO=/opt/devkitpro
export DEVKITPPC=$DEVKITPRO/devkitPPC
export PATH=$DEVKITPPC/bin:$DEVKITPRO/tools/bin:$PATH
make
```

Genera `wii-g5pro-tester.dol`. Para instalarlo en la SD:

```
sd:/apps/wii-g5pro-tester/boot.dol
sd:/apps/wii-g5pro-tester/meta.xml
sd:/apps/wii-g5pro-tester/icon.png
```

## Notas

- El giroscopio solo esta disponible en Modo Switch (USB-C o dongle en modo Switch). En el G5 Pro hay que activar el IMU con **Fn + Home**; si los reportes `0x30` llegan con muestras en cero, la app lo avisa.
- El dongle 2.4G (`2345:e02f`) es XInput y no entrega giroscopio; la app muestra botones, sticks y gatillos.
- La app hace `IOS_ReloadIOS(252)` al inicio, igual que `wii-debug-server`.
- La pagina de diagnostico muestra handshake, contadores por tipo de reporte, ultimo reporte en hex, cuaterniones y log de eventos.
