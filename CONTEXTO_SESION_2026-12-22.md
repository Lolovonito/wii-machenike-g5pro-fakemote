# CONTEXTO COMPLETO DE SESIÓN - Prueba gráfica G5 Pro Modo Switch
**Fecha:** 2026-12-22  
**Ruta de trabajo:** /mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto/  
**Servidor Wii:** 192.168.1.109:7331 (estado: NO RESPONDE - conexión rechazada)  
**Estado del DOL tester de Wii:** Compilado y listo localmente, pendiente de subir cuando el servidor esté levantado

---

## 1. LO MÁS RECIENTE (esta sesión)

### 1.1 App gráfica PC (wii_switch_tester.py) - CREADA
Ubicación: `/mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto/gyro-pc/wii_switch_tester.py`  
Lanzador: `/mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto/gyro-pc/iniciar_switch.sh`

- Se conecta al servidor Wii TCP 7331
- Handshake Switch Pro (paquetes 0x80 xx de 64 bytes + subcomandos 49 bytes)
- Lectura de reportes 0x30 con giroscopio y acelerómetro
- 3 gráficas en tiempo real (GIRO X/Y/Z °/s, ventana 6s, autoescala)
- Cubo 3D de orientación (filtro Mahony + acelerómetro)
- Diagrama del mando con botones y sticks en vivo
- Registro de eventos y barra de estado
- Modos: Real (servidor Wii) y Demo (sin servidor)
- Verificada ejecutándose 15s en modo real sin errores (exit 124 = timeout normal)
- Verificada ejecutándose 4s en modo demo sin errores

**Nota:** El usuario indicó que no quiere el tester de PC, quiere el tester de Wii.

---

### 1.2 Tester de Wii (wii-g5pro-tester) - MODIFICADO Y COMPILADO
Ubicación fuente: `/mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto/wii-g5pro-tester/source/`  
DOL compilado: `/mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto/wii-g5pro-tester/wii-g5pro-tester.dol`

**Problema detectado:** El tester de Wii solo detectaba XInput y no modo Switch. El handshake de Switch fallaba siempre porque:

1. `switch_handshake64` esperaba ACK `0x81 0x02` al enviar `0x80 0x02`, pero el G5 Pro responde `0x81 0x01 0x00 0x03` (nunca `0x81 0x02`)
2. No iniciaba lectura async antes de enviar comandos, perdiendo reportes 0x30
3. Usaba endpoints 0x81/0x01 por defecto (incorrectos para Switch que usa 0x82/0x02)
4. `try_connect` abandonaba Switch al fallar y pasaba al dongle XInput, sin reintentar

**Cambios realizados en `pad.c`:**

#### `switch_handshake64` (reescrita completa):
- Inicia `ensure_read()` ANTES de enviar comandos del handshake
- Envía 4 paquetes `0x80 xx` de 64 bytes (sin exigir ACK)
- Envía 5 subcomandos de 64 bytes (estilo cIOS fallback B / SDL)
- Espera hasta 2.0s recibiendo reportes, confirma éxito al recibir `0x30`/`0x31`/`0x32`/`0x33`/`0x3F` o `0x21` con ACK
- Re-lanza lectura async después de cada reporte procesado

#### `switch_handshake2b` (simplificada):
- Llama a `switch_handshake64` (mismo enfoque, sin paquetes 0x80 previos)

#### `open_switch` (reescrita completa):
- Endpoints por defecto: 0x82 IN / 0x02 OUT (correctos para Switch Pro)
- Si hay descriptor USB, usa `find_switch_eps` para descubrirlos
- `clear_pad_state()` antes de configurar
- Reintenta handshake 3 veces antes de rendirse
- Si falla después de 3 intentos, retorna -1 sin abandonar al dongle

#### `try_connect` (reescrita completa):
- **Pass 0:** Solo dispositivos Switch (057E:2009). Si hay uno, SOLO intenta Switch, no pasa al dongle
- **Pass 1:** Solo dongles (2345:E02E/E02F), y solo si no se encontró Switch
- Si no hay Switch, intenta dongles como antes

**Estado del DOL:** Compilado exitosamente, SHA-256: `eedc602866a23acfe5ee2438912ad1589c77efb0f84501c96c3f051e0558b947`  
**Pendiente:** Subir a la Wii cuando el servidor esté levantado en 192.168.1.109:7331

---

### 1.3 Estado del servidor Wii
- IP: 192.168.1.109
- Puerto: 7331 TCP
- Estado actual: **CONEXIÓN RECHAZADA** (os error 111)
- El debug server se cierra al entrar a USB Loader GX o juegos; debe levantarse desde Homebrew Channel
- Antes de cerrarse, se verificó:
  - `PING` → `PONG` ✓
  - `USB_SCAN` detecta `057e:2009` en modo Switch (EP `0x82` IN) ✓
  - `USB_READ_ID 057e 2009 82 64 N` devuelve reportes `0x30` con giroscopio vivo ✓
  - Handshake vía TCP funciona (paquetes 0x80 xx de 64 bytes + subcomandos 49 bytes) ✓

---

## 2. ARCHIVOS CREADOS/MODIFICADO EN ESTA SESIÓN

### Creados:
| Archivo | Descripción |
|---------|-------------|
| `gyro-pc/wii_switch_tester.py` | App gráfica PC en tiempo real para Modo Switch (Python/tkinter) |
| `gyro-pc/iniciar_switch.sh` | Lanzador del tester PC |

### Modificados:
| Archivo | Cambios |
|---------|---------|
| `wii-g5pro-tester/source/pad.c` | Reescritura de `switch_handshake64`, `open_switch`, `try_connect` para modo Switch |
| `wii-g5pro-tester/wii-g5pro-tester.dol` | Binario compilado (listo para subir a SD) |

---

## 3. ARCHIVOS DEL PROYECTO (estructura completa)

```
/mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto/
├── gyro-pc/
│   ├── wii_switch_tester.py      <-- NUEVO: tester gráfico PC (Modo Switch)
│   ├── iniciar_switch.sh         <-- NUEVO: lanzador tester PC
│   ├── iniciar.sh                <-- lanzador original gyro-pc
│   ├── gyro_core.py
│   ├── gyro_test.py
│   ├── gyro_widgets.py
│   ├── requirements.txt
│   ├── docs/
│   ├── .runtime/                 <-- Tk runtime (libtk8.6.so)
│   └── .venv/                    <-- Entorno Python con hidapi + tkinter
├── wii-g5pro-tester/
│   ├── source/
│   │   ├── pad.c                 <-- MODIFICADO: lógica conexión Switch
│   │   ├── pad.h
│   │   ├── gfx.c
│   │   ├── gfx.h
│   │   ├── imu.c
│   │   ├── imu.h
│   │   └── main.c
│   ├── wii-g5pro-tester.dol      <-- COMPILADO: listo para subir a Wii SD
│   ├── Makefile
│   └── build/
├── wii-debug-server/
│   ├── source/main.c
│   ├── client/wii_client.py
│   └── wii-debug-server.dol
├── wii-cli/
│   ├── src/main.rs
│   └── bin/wii-cli               <-- cliente para subir archivos a Wii
├── wii-g5pro-tester/
│   └── source/
└── docs/
    ├── CONTEXTO_COMPLETO.md
    └── MAPEO_CORRECTO_G5PRO_WII.md
```

---

## 4. CÓMO PROBAR EL TESTER DE WII (pendiente)

### Requisitos previos en la Wii:
1. Servidor Wii debug-server levantado en Homebrew Channel (puerto 7331)
2. Mando G5 Pro encendido en **Modo Switch** (057E:2009)
3. SD con `sd:/apps/wii-g5pro-tester/boot.dol`

### Pasos:
1. Levantar `wii-debug-server` desde HBC
2. Desde Linux, subir el DOL:
   ```bash
   cd /mnt/01DD0706F8B23650/wii-g5pro-continuacion-2026-12-21/proyecto
   ./bin/wii-cli 192.168.1.109 put wii-g5pro-tester/wii-g5pro-tester.dol sd:/apps/wii-g5pro-tester/boot.dol
   ```
3. En la Wii, lanzar el tester desde HBC (`sd:/apps/wii-g5pro-tester/boot.dol`)

### Qué se espera ver:
- **Header:** "Switch 057E:2009" con luz verde (conectado)
- **Página 1:** Botones y sticks reaccionando, cubo 3D moviéndose al inclinar el mando, 3 gráficas de giroscopio
- **Página 2 (`+/-`):** Diagnóstico USB mostrando reportes `0x30`, ACKs, tasa de reportes
- Si IMU en cero: pulsa **Fn + Home** en el mando, luego **1** para calibrar

### Si sigue sin detectar:
- Revisar página 2 para ver último error y reportes recibidos
- El tester reintenta handshake 3 veces automáticamente
- Si falla, registrará "Switch: handshake fallo despues de 3 intentos"

---

## 5. PROTOCOLO SWITCH PRO VERIFICADO (vía servidor Wii TCP)

### Handshake que funciona (verificado en Python):
1. 4 paquetes `0x80 xx` de 64 bytes: `0x02`, `0x03`, `0x02`, `0x04` (con 20ms entre cada uno)
2. 5 subcomandos de 64 bytes (estilo cIOS fallback B):
   - `0x03` + `0x30` (modo reporte full 0x30)
   - `0x41` + `0x03 0x00 0x01 0x01` (sensibilidad IMU ±2000 dps, ±8 g)
   - `0x40` + `0x01` (activar IMU)
   - `0x48` + `0x01` (vibración)
   - `0x30` + `0x01` (LED jugador 1)
3. Después del handshake, llegan reportes `0x30` de 64 bytes con 3 muestras IMU cada uno

### Formato reporte 0x30 (64 bytes):
- Byte 0: `0x30` (report ID)
- Byte 1: timer
- Byte 2: batería (nibble alto = nivel, bit 4 = charging)
- Bytes 3-5: botones (bitfield)
- Bytes 6-11: sticks LX, LY, RX, RY (12-bit)
- Bytes 13-48: 3 muestras IMU (12 bytes cada una: AX,AY,AZ,GX,GY,GZ en s16 LE)
- Escalas: Giro = 0.06103 °/s por LSB (±2000 dps), Acel = 0.000244 g por LSB (±8 g)

---

## 6. NOTAS IMPORTANTES

- **No se subió el DOL a la Wii** porque el servidor no responde (conexión rechazada en puerto 7331)
- El DOL compilado está en `wii-g5pro-tester/wii-g5pro-tester.dol` listo para subir
- El tester de PC (`wii_switch_tester.py`) funciona pero el usuario pidió específicamente el tester de Wii
- La app PC fue creada como referencia pero no es el objetivo principal
- Los cambios en `pad.c` son los más críticos: hacen que el tester de Wii realmente detecte el modo Switch en lugar de solo XInput
