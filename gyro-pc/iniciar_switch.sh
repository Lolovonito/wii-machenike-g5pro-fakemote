#!/usr/bin/env bash
# Lanzador para la prueba gráfica del G5 Pro en Modo Switch (vía Wii Debug Server TCP 7331).
# Se conecta al servidor Wii, hace el handshake del Switch Pro y grafica el giroscopio en tiempo real.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

HOST="${WII_HOST:-192.168.1.109}"

if [[ ! -x .venv/bin/python ]]; then
    echo "Falta .venv. Ejecuta ./preparar_entorno.sh una vez." >&2
    exit 1
fi
if [[ ! -f .runtime/tk/usr/lib/libtk8.6.so ]]; then
    echo "Falta Tk local en .runtime/tk. Ejecuta ./preparar_entorno.sh una vez." >&2
    exit 1
fi

export LD_LIBRARY_PATH="$PWD/.runtime/tk/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export TCL_LIBRARY="/usr/lib/tcl8.6"
export TK_LIBRARY="$PWD/.runtime/tk/usr/lib/tk8.6"

echo "Conectando a servidor Wii $HOST:7331 (Modo Switch 057E:2009)…"
exec "$PWD/.venv/bin/python" wii_switch_tester.py --host "$HOST" "$@"
