# Machenike G5 Pro (USB Dongle `2345:e02e`) — HID Report Map

Extraído directamente del `report_descriptor` (97 bytes) de `0003:2345:E02E.0006`:

- **VID / PID:** `0x2345` / `0xE02E`
- **Protocolo:** USB HID (`Class 0x03`, `Subclass 0x00`, `Protocol 0x00`)
- **Endpoints:**
  - Interface 0: `0x01` OUT (32 bytes), `0x81` IN (32 bytes, 8 ms)
  - Interface 1: `0x83` IN (32 bytes, 10 ms) — multimedia/teclas extra

## Estructura del paquete de entrada (11 bytes, Report ID `0x07`)

| Offset | Tamaño | Campo HID | Rango / Valores |
|---|---|---|---|
| `0` | 1 byte | Report ID | `0x07` |
| `1` | 1 byte | Left Stick X (`0x30`) | `0x00`..`0xFF` (centro ~`0x80`) |
| `2` | 1 byte | Left Stick Y (`0x31`) | `0x00`..`0xFF` (centro ~`0x80`) |
| `3` | 1 byte | Right Stick X (`0x32`) | `0x00`..`0xFF` (centro ~`0x80`) |
| `4` | 1 byte | Right Stick Y (`0x35`) | `0x00`..`0xFF` (centro ~`0x80`) |
| `5` | 4 bits bajos | D-Pad Hat Switch (`0x39`) | `0`=N, `1`=NE, `2`=E, `3`=SE, `4`=S, `5`=SW, `6`=W, `7`=NW, `8`/`0xF`=centro |
| `6` | 1 byte | Botones 1..8 | Bitmask `0x01..0x80` |
| `7` | 1 byte | Botones 9..16 | Bitmask `0x01..0x80` |
| `8` | 1 byte | Gatillo R2 (`0xC4` Accelerator) | `0x00`..`0xFF` |
| `9` | 1 byte | Gatillo L2 (`0xC5` Brake) | `0x00`..`0xFF` |
| `10` | 1 byte | Padding | `0x00` |
