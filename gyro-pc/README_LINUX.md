# Test de giroscopio en Linux (CachyOS/Arch)

Port local de la app para probar el Machenike G5 Pro en **Modo Switch** (`057E:2009`) desde esta PC. El original para Windows sigue intacto (`iniciar.bat`, `requirements.txt`).

## Preparar una sola vez

```bash
./preparar_entorno.sh
```

Crea `.venv` y descarga en `.runtime/` los binarios que no están instalados en el sistema:

- `tk 8.6.16` (libtk + `tk.tcl`), porque el sistema solo tiene Tcl.
- `python-hidapi 0.14.0` enlazado a `libhidapi-hidraw`, porque el wheel de PyPI usa libusb y no ve dispositivos Bluetooth/HID.

## Permisos del mando

```bash
sudo ./instalar_udev.sh
```

Instala `99-machenike-g5pro.rules`, que da acceso a `/dev/hidraw*` del `057e:2009` (USB o Bluetooth) al usuario del escritorio (`MODE=0660`, `GROUP=users`, `TAG+=uaccess`). Solo hace falta una vez; si el mando ya estaba conectado, la regla se aplica al recargar udev (si no, desconéctalo y reconéctalo).

## Ejecutar

```bash
./iniciar.sh            # mando real
./iniciar.sh --demo     # datos simulados
./iniciar.sh --selftest # 20/20 pruebas
./iniciar.sh --verbose  # registro detallado
```

Con el mando en Modo Switch (Bluetooth o dongle USB), pulsa **Fn + Home** para activar el giroscopio. Si el mando no abre, revisa que `/dev/hidraw*` tenga ACL/grupo `users` (`ls -l /dev/hidraw*`).

## Cambios respecto al original

- Fuentes: `DejaVu Sans` / `DejaVu Sans Mono` fuera de Windows.
- `ctypes.windll` (DPI) solo se ejecuta en Windows.
- `_find_device` acepta la interfaz 0 cuando `hidapi` no reporta `usage_page/usage`.
- Título actualizado a `USB/Bluetooth · 057E:2009`.
- Lanzador `iniciar.sh` que fija `LD_LIBRARY_PATH`, `TCL_LIBRARY`, `TK_LIBRARY` y `PYTHONPATH` a los binarios locales.
