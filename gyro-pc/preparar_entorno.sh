#!/usr/bin/env bash
# Recrea el entorno local en Linux/CachyOS sin instalar paquetes en el sistema:
# venv + Tk 8.6 + python-hidapi con backend hidraw (necesario para Bluetooth).
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"

if [[ ! -x .venv/bin/python ]]; then
    /usr/bin/python3 -m venv .venv
fi
.venv/bin/pip install --quiet --upgrade pip

tmpdir="$(mktemp -d /tmp/opencode/gyro-pc.XXXXXX)"
trap 'rm -rf "$tmpdir"' EXIT

if [[ ! -f .runtime/tk/usr/lib/libtk8.6.so ]]; then
    mkdir -p .runtime/tk
    curl -fsSL --max-time 120 -o "$tmpdir/tk.pkg.tar.zst" \
        "https://geo.mirror.pkgbuild.com/extra/os/x86_64/tk-8.6.16-1-x86_64.pkg.tar.zst"
    tar --zstd -xf "$tmpdir/tk.pkg.tar.zst" -C .runtime/tk usr/lib
fi

if [[ ! -f .runtime/pyhidapi/hid.cpython-314-x86_64-linux-gnu.so ]]; then
    mkdir -p .runtime/pyhidapi
    curl -fsSL --max-time 120 -o "$tmpdir/pyhidapi.pkg.tar.zst" \
        "https://geo.mirror.pkgbuild.com/extra/os/x86_64/python-hidapi-0.14.0-7-x86_64.pkg.tar.zst"
    tar --zstd -xf "$tmpdir/pyhidapi.pkg.tar.zst" -C "$tmpdir" \
        usr/lib/python3.14/site-packages/hid.cpython-314-x86_64-linux-gnu.so
    cp "$tmpdir/usr/lib/python3.14/site-packages/hid.cpython-314-x86_64-linux-gnu.so" .runtime/pyhidapi/
fi
echo "Entorno listo. Ejecuta ./iniciar.sh"
