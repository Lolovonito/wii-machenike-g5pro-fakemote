#!/usr/bin/env bash
# Lanzador para Linux/CachyOS: usa Tk y python-hidapi (hidraw) locales al proyecto.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

if [[ ! -x .venv/bin/python ]]; then
    echo "Falta .venv. Ejecuta ./preparar_entorno.sh una vez." >&2
    exit 1
fi
if [[ ! -f .runtime/tk/usr/lib/libtk8.6.so ]]; then
    echo "Falta Tk local en .runtime/tk. Ejecuta ./preparar_entorno.sh una vez." >&2
    exit 1
fi
if [[ ! -f .runtime/pyhidapi/hid.cpython-314-x86_64-linux-gnu.so ]]; then
    echo "Falta python-hidapi local en .runtime/pyhidapi. Ejecuta ./preparar_entorno.sh una vez." >&2
    exit 1
fi

export LD_LIBRARY_PATH="$PWD/.runtime/tk/usr/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export TCL_LIBRARY="/usr/lib/tcl8.6"
export TK_LIBRARY="$PWD/.runtime/tk/usr/lib/tk8.6"
export PYTHONPATH="$PWD/.runtime/pyhidapi${PYTHONPATH:+:$PYTHONPATH}"

exec "$PWD/.venv/bin/python" gyro_test.py "$@"
