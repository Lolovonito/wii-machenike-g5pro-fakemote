#!/usr/bin/env bash
# Instala la regla udev del mando (requiere sudo una sola vez).
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
sudo install -m 644 99-machenike-g5pro.rules /etc/udev/rules.d/99-machenike-g5pro.rules
sudo udevadm control --reload-rules
sudo udevadm trigger --subsystem-match=hidraw
echo "Regla instalada. Desconecta y reconecta el mando si ya estaba conectado."
