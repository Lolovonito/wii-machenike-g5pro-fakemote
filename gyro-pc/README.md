# Machenike G5 Pro · Test de giroscopio para PC

Aplicación de escritorio en Python (Tkinter + hidapi) para **ver en vivo** lo que entrega el IMU del mando **Machenike G5 Pro en modo Switch**. En ese modo el mando se presenta como un *Nintendo Switch Pro Controller* (`057E:2009`) por Bluetooth y habla el protocolo HID de Nintendo, así que la app sirve también para otros mandos compatibles con ese modo.

> Proyecto independiente, sin relación con Machenike ni con Nintendo. Sirve para diagnosticar y visualizar el sensor de movimiento, no para jugar.

## Qué hace

- Detecta el mando automáticamente (`057E:2009`, uso `0x0001/0x0005`) y se reconecta si se pierde.
- Envía el handshake de Pro Controller: modo de reporte completo `0x30`, sensibilidad del IMU `±2000 °/s` y `±8 g`, IMU activado, vibración y LED de jugador. Registra los ACK/NACK de cada subcomando.
- Lee los reportes `0x30` (~160–480 Hz según cómo agrupe Windows los paquetes de Bluetooth) y decodifica botones, sticks, batería y las **3 muestras IMU** de cada reporte.
- Grafica en tiempo real el giroscopio en los tres ejes y dibuja un cubo 3D con la orientación (filtro Mahony con corrección por acelerómetro).
- Muestra botones y sticks del mando en un diagrama en vivo.
- Detecta el caso de **IMU en cero** (el mando responde pero las muestras llegan a 0) y muestra una guía con los pasos para activarlo.
- Tiene modo demo con datos simulados y autopruebas internas.

## Requisitos

- Windows 10/11 (probado en Windows 11, pantalla 1920×1080).
- El mando emparejado por **Bluetooth en modo Switch**; también funciona por USB-C si el mando expone el mismo HID.
- Python 3.10 o superior con Tkinter (probado con Python 3.14) y el paquete `hidapi`.

```powershell
py -m pip install -r requirements.txt
```

## Cómo ejecutar

```powershell
py gyro_test.py            # mando real
py gyro_test.py --demo     # datos simulados, sin mando
py gyro_test.py --selftest # pruebas internas (20/20)
py gyro_test.py --verbose  # registro detallado (subcomandos y reportes desconocidos)
```

También puedes hacer doble clic en `iniciar.bat` (detecta `py` o `python` y fija UTF-8).

Si Steam está abierto con soporte de Switch Pro Controller, puede quedarse con el dispositivo; ciérralo o desactiva ese soporte antes de usar la app.

![Modo real con aviso de IMU en cero](docs/screenshot-real.png)

## Interfaz

- **Cabecera**: estado de conexión, batería, frecuencia de reportes y badge del IMU (`IMU OK`, `IMU 0` o `IMU DEMO`).
- **Gráficas**: ventana de 6 s con autoescala 1-2-5, en °/s. X/Roll rojo, Y/Pitch verde, Z/Yaw azul. Muestran también el valor actual, mínimo y máximo.
- **Orientación 3D**: cubo con ejes X (rojo, adelante), Y (verde, izquierda) y Z (azul, arriba). El yaw integra solo el giroscopio y deriva lentamente porque no hay magnetómetro.
- **Mando**: botones y sticks en vivo; el LED del chip IMU indica si hay datos.
- **Registro**: conexión, handshake, ACKs, diagnóstico de IMU en cero.
- **Pie**: barra de estado y FPS/repeticiones por segundo.

## Controles

| Botón | Acción |
| --- | --- |
| Reconectar | Vuelve a abrir el dispositivo (tras cambiar de Bluetooth a USB, por ejemplo). |
| Calibrar | Con el mando plano y quieto mide el sesgo del giroscopio durante 1.5 s y reinicia la orientación. |
| Reiniciar vista | Borra gráficas, orientación y estadísticas. |
| Pausa / Reanudar | Congela gráficas y orientación (sigue leyendo el mando). |
| Demo: ON/OFF | Activa datos simulados sin mando. |
| Ayuda IMU | Abre/cierra la guía de diagnóstico (`Esc` para cerrar). |

## Si el IMU llega en cero

Síntoma: el mando aparece como **Conectado**, llegan reportes `0x30` y el mando ACKea los subcomandos, pero las 3 muestras de acelerómetro y giroscopio de cada reporte son `0`. La app lo detecta tras 1.5 s y abre un aviso con estos pasos:

1. **Fn + R3** — mantén Fn y pulsa R3 (clic del stick derecho) para activar el «sensor de movimiento analógico».
2. **Back + A + Home** — con el mando plano y quieto, pulsa la combinación y espera a que se apague (calibración de movimiento); enciéndelo y pulsa Reconectar.
3. **Cable USB-C** — conecta por USB y pulsa Reconectar; si por USB sí hay datos, el problema está en el enlace Bluetooth o en el firmware.
4. **Steam** — en modo Switch, Steam Input reconoce el Pro Controller y su giroscopio; si en Steam tampoco responde, revisa el firmware con la app oficial de Machenike.

En la app oficial de Machenike (pestaña **Detección de Movimiento**) revisa que el deslizador de sensibilidad no esté en `0` y usa **Calibración de detección de movimiento** + **Guardar**.

## Notas del protocolo (verificado con este mando)

- **Reporte `0x30`** (48 bytes de datos): `[0]=0x30`, `[1]=timer`, `[2]=batería` (nivel en nibble alto, `min(nivel, 8)`, bit `0x10` = cargando), `[3..5]=botones`, `[6..11]=sticks` de 12 bit (centro `0x800`), `[12]=vibración`, `[13..48]=3 muestras IMU` de 12 bytes cada una (accel X,Y,Z int16 LE + gyro X,Y,Z int16 LE).
- **Escalas**: giro `0.06103 °/s` por LSB (±2000 °/s), acelerómetro `0.000244 g` por LSB (±8 g).
- **Subcomandos** por output report `0x01` (49 bytes): contador en `[1]`, rumble neutro `00 01 40 40 00 01 40 40`, subcomando en `[10]`, argumentos en `[11..]`. Los ACK llegan en reportes `0x21` (`[13]` bit `0x80` = ACK, `[14]` = subcomando).
- **Handshake usado**: `0x03 0x30` (modo full), `0x41 03 00 01 01` (sensibilidad), `0x40 01` (activar IMU), `0x48 01` (vibración), `0x30 01` (LED).
- **Ejes del cuerpo**: X adelante (roll), Y izquierda (pitch), Z arriba (yaw). Para dibujar se aplica `(X, Y, Z) → (-Y, Z, -X)`.
- **Ritmo real**: aunque el mando envíe a ritmo constante, Windows/Bluetooth entrega los reportes en ráfagas (p. ej. 10 seguidos y pausas de 20–100 ms). Por eso la app calcula la frecuencia con una ventana móvil de 1 s y usa ese promedio para el `dt` de integración, en lugar de medir el intervalo instantáneo entre paquetes.
- **ACK de `0x40`**: el mando ACKea `0x40` si se envía solo, pero a veces se pierde en la secuencia rápida del handshake; no implica que el IMU esté activo (las muestras pueden seguir en 0).
- **Filtro**: Mahony con `kp=1.0`, `ki=0.03` e integral limitado a ±0.2; integración con `dt_reporte / 3` y corrección `e = a × v` usando `v = Rᵀẑ`.

Referencias: [Nintendo Switch Reverse Engineering](https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering) y `SDL_hidapi_switch.c` de SDL.

## Archivos

- `gyro_core.py` — constantes del protocolo, construcción de subcomandos, parseo de reportes, filtro `Orientation`, `DemoSource`, `DeviceReader` (hilo con cola y reconexión) y `selftest`.
- `gyro_widgets.py` — colores y fuentes, `GyroGraph`, `CubeView` y `ControllerView`.
- `gyro_test.py` — ventana principal (`App`), lógica de la interfaz y línea de comandos.
- `iniciar.bat` — lanzador para Windows.
- `requirements.txt` — dependencia `hidapi`.
- `docs/` — capturas de la app.

## Licencia

[MIT](LICENSE) © 2026 Lolovonito
