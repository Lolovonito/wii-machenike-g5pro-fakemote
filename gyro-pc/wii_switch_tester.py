#!/usr/bin/env python3
"""Prueba gráfica en tiempo real del Machenike G5 Pro en Modo Switch (057E:2009).

Se conecta al Wii Debug Server (TCP 7331), hace el handshake del Switch Pro,
lee los reportes 0x30 con giroscopio y acelerómetro, y los muestra gráficamente:
  - 3 gráficas de giroscopio (°/s) con ventana de 6 s
  - Cubo 3D con orientación (filtro Mahony + acelerómetro)
  - Diagrama del mando con botones y sticks en vivo
  - Registro de eventos y barra de estado

Modos:
  - Real: lee del servidor Wii vía TCP (USB_READ_ID 057e 2009)
  - Demo: datos simulados sin mando ni servidor

Requisitos: Python 3 con tkinter. No necesita hidapi.
"""

import argparse
import math
import queue
import socket
import sys
import threading
import time
from collections import deque

import tkinter as tk

# ── Constantes del protocolo Switch Pro ──────────────────────────────────────

VID = 0x057E
PID = 0x2009
EP_IN = 0x82
EP_OUT = 0x02

REPORT_FULL = 0x30
REPORT_SUBCMD = 0x21
REPORT_SIMPLE = 0x3F

GYRO_SCALE = 0.06103   # °/s por LSB (±2000 °/s)
ACCEL_SCALE = 0.000244  # g por LSB (±8 g)

NEUTRAL_RUMBLE = bytes([0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40])

# Subcomandos del handshake (estilo cIOS fallback B, 49 bytes cada uno)
HANDSHAKE_SUBCMDS = (
    (0x03, b"\x30"),        # modo reporte completo 0x30
    (0x41, bytes([0x03, 0x00, 0x01, 0x01])),  # sensibilidad IMU ±2000 dps / ±8 g
    (0x40, b"\x01"),        # activar IMU
    (0x48, b"\x01"),        # vibración
    (0x30, b"\x01"),        # LED jugador
)

# Paquetes 0x80 xx de 64 bytes (estilo SDL) previos a los subcomandos
HANDSHAKE_PREFIXES = (
    (0x02, "modo reporte full"),
    (0x03, "configurar IMU"),
    (0x02, "reconfirmar"),
    (0x04, "activar"),
)

# Bits de botones en bytes 3-5 del reporte 0x30 (3 bytes, little-endian bitfield)
BUTTON_BITS = (
    ("Y", 3, 0x01), ("X", 3, 0x02), ("B", 3, 0x04), ("A", 3, 0x08),
    ("R", 3, 0x40), ("ZR", 3, 0x80),
    ("Minus", 4, 0x01), ("Plus", 4, 0x02), ("RStick", 4, 0x04),
    ("LStick", 4, 0x08), ("Home", 4, 0x10), ("Capture", 4, 0x20),
    ("Down", 5, 0x01), ("Up", 5, 0x02), ("Right", 5, 0x04),
    ("Left", 5, 0x08), ("L", 5, 0x40), ("ZL", 5, 0x80),
)
BUTTON_NAMES = tuple(n for n, _, _ in BUTTON_BITS)

# ── Colores y estilos (mismas que gyro_widgets.py para consistencia) ─────────

BG = "#0b0f14"
HEADER_BG = "#0e141c"
PANEL = "#121820"
BORDER = "#232c38"
GRID = "#1b2430"
GRID_ZERO = "#2d3a4b"
TEXT = "#e6edf3"
MUTED = "#7d8b9c"
DIM = "#56657a"
X_COLOR = "#ff6b6b"
Y_COLOR = "#45d483"
Z_COLOR = "#5aa7ff"
X_DIM = "#3a1b1e"
Y_DIM = "#143322"
Z_DIM = "#152a45"
AMBER = "#ffb020"
GREEN = "#3fb950"
RED = "#f85149"
PURPLE = "#b58cff"
BTN_FILL = "#1a2330"
BTN_OUTLINE = "#33414f"
BTN_HOVER = "#243140"
BTN_TEXT = "#d7dee7"
BTN_ACTIVE_FILL = "#ffb020"
BTN_ACTIVE_OUTLINE = "#ffe0a3"
BTN_ACTIVE_TEXT = "#10151c"

UI_FONT = "Segoe UI" if sys.platform == "win32" else "DejaVu Sans"
MONO_FONT = "Consolas" if sys.platform == "win32" else "DejaVu Sans Mono"

F_TITLE = (UI_FONT, -22, "bold")
F_SUB = (UI_FONT, -12)
F_PANEL = (UI_FONT, -12, "bold")
F_PANEL_SUB = (UI_FONT, -11)
F_GRAPH_TITLE = (UI_FONT, -13, "bold")
F_GRAPH_VAL = (MONO_FONT, -21, "bold")
F_TICK = (MONO_FONT, -10)
F_SMALL = (UI_FONT, -11)
F_TINY = (UI_FONT, -10)
F_MONO = (MONO_FONT, -11)
F_BTN = (UI_FONT, -12, "bold")
F_PILL = (UI_FONT, -12, "bold")
F_RATE = (MONO_FONT, -13, "bold")
F_BADGE = (UI_FONT, -11, "bold")
F_OVER_ICON = (UI_FONT, -18, "bold")
F_OVER_TITLE = (UI_FONT, -20, "bold")
F_OVER_BODY = (UI_FONT, -13)
F_OVER_STEP_T = (UI_FONT, -14, "bold")
F_OVER_STEP_D = (UI_FONT, -13)
F_READOUT = (MONO_FONT, -15, "bold")
F_CUBE_LBL = (UI_FONT, -12, "bold")
F_CTRL_BTN = (UI_FONT, -11, "bold")
F_CTRL_TINY = (UI_FONT, -9, "bold")

# ── Utilidades gráficas ──────────────────────────────────────────────────────

def round_rect_points(x1, y1, x2, y2, r):
    r = max(0.0, min(r, (x2 - x1) / 2.0, (y2 - y1) / 2.0))
    return [
        x1 + r, y1, x2 - r, y1, x2, y1, x2, y1 + r,
        x2, y2 - r, x2, y2, x2 - r, y2, x1 + r, y2,
        x1, y2, x1, y2 - r, x1, y1 + r, x1, y1,
    ]


def round_rect(canvas, x1, y1, x2, y2, r, **kw):
    return canvas.create_polygon(
        round_rect_points(x1, y1, x2, y2, r), smooth=True, splinesteps=18, **kw
    )


def nice_ceil(v, minimum=30.0):
    v = max(v, minimum)
    exp = math.floor(math.log10(v))
    base = 10.0 ** exp
    for m in (1.0, 2.0, 5.0, 10.0):
        if v <= m * base * (1.0 + 1e-9):
            return m * base
    return 10.0 * base


# ── Filtro Mahony (misma lógica que gyro_core.py) ────────────────────────────

def quat_mul(a, b):
    aw, ax, ay, az = a
    bw, bx, by, bz = b
    return (
        aw * bw - ax * bx - ay * by - az * bz,
        aw * bx + ax * bw + ay * bz - az * by,
        aw * by - ax * bz + ay * bw + az * bx,
        aw * bz + ax * by - ay * bx + az * bw,
    )


def quat_conj(q):
    return (q[0], -q[1], -q[2], -q[3])


class Orientation:
    def __init__(self, kp=1.0, ki=0.03):
        self.kp = kp
        self.ki = ki
        self.reset()

    def reset(self):
        self.q = [1.0, 0.0, 0.0, 0.0]
        self.integral = [0.0, 0.0, 0.0]

    def update(self, gx_dps, gy_dps, gz_dps, ax_g, ay_g, az_g, dt):
        if dt <= 0.0:
            return
        wx = math.radians(gx_dps)
        wy = math.radians(gy_dps)
        wz = math.radians(gz_dps)
        qw, qx, qy, qz = self.q
        anorm = math.sqrt(ax_g * ax_g + ay_g * ay_g + az_g * az_g)
        if anorm > 0.05:
            ax, ay, az = ax_g / anorm, ay_g / anorm, az_g / anorm
            vx = 2.0 * (qx * qz - qw * qy)
            vy = 2.0 * (qw * qx + qy * qz)
            vz = qw * qw - qx * qx - qy * qy + qz * qz
            ex = ay * vz - az * vy
            ey = az * vx - ax * vz
            ez = ax * vy - ay * vx
            lim = 0.2
            for i, e in enumerate((ex, ey, ez)):
                self.integral[i] += self.ki * e * dt
                self.integral[i] = max(-lim, min(lim, self.integral[i]))
            wx += self.kp * ex + self.integral[0]
            wy += self.kp * ey + self.integral[1]
            wz += self.kp * ez + self.integral[2]
        h = 0.5 * dt
        nw = qw + h * (-qx * wx - qy * wy - qz * wz)
        nx = qx + h * (qw * wx + qy * wz - qz * wy)
        ny = qy + h * (qw * wy - qx * wz + qz * wx)
        nz = qz + h * (qw * wz + qx * wy - qy * wx)
        n = math.sqrt(nw * nw + nx * nx + ny * ny + nz * nz)
        if n > 0.0:
            self.q = [nw / n, nx / n, ny / n, nz / n]

    def matrix(self):
        w, x, y, z = self.q
        return (
            (1 - 2 * (y * y + z * z), 2 * (x * y - w * z), 2 * (x * z + w * y)),
            (2 * (x * y + w * z), 1 - 2 * (x * x + z * z), 2 * (y * z - w * x)),
            (2 * (x * z - w * y), 2 * (y * z + w * x), 1 - 2 * (x * x + y * y)),
        )

    def gravity_body(self):
        w, x, y, z = self.q
        return (
            2.0 * (x * z - w * y),
            2.0 * (w * x + y * z),
            w * w - x * x - y * y + z * z,
        )

    def euler_deg(self):
        r = self.matrix()
        r20 = r[2][0]
        r21, r22 = r[2][1], r[2][2]
        roll = math.degrees(math.atan2(r21, r22))
        pitch = math.degrees(math.asin(max(-1.0, min(1.0, -r20))))
        yaw = math.degrees(math.atan2(r[1][0], r[0][0]))
        return roll, pitch, yaw


# ── Cliente TCP del servidor Wii ─────────────────────────────────────────────

class WiiClient:
    """Cliente TCP minimalista para Wii Debug Server (puerto 7331)."""

    def __init__(self, host, port=7331, timeout=8):
        self.host = host
        self.port = port
        self.timeout = timeout
        self.sock = None
        self.file = None
        self.connected = False

    def connect(self):
        try:
            self.sock = socket.create_connection((self.host, self.port), timeout=self.timeout)
            self.sock.settimeout(self.timeout)
            self.file = self.sock.makefile("r")
            self.connected = True
            return True
        except OSError as exc:
            self.connected = False
            return str(exc)

    def close(self):
        self.connected = False
        try:
            if self.file:
                self.file.close()
        except OSError:
            pass
        try:
            if self.sock:
                self.sock.close()
        except OSError:
            pass

    def send_cmd(self, cmd):
        if not self.connected:
            return None
        try:
            self.sock.sendall((cmd + "\n").encode())
            line = self.file.readline()
            if not line:
                self.connected = False
                return None
            return line.strip()
        except (OSError, socket.timeout):
            self.connected = False
            return None

    def read_lines_until_end(self, max_lines=64):
        """Lee líneas hasta encontrar 'END' o timeout."""
        lines = []
        for _ in range(max_lines):
            try:
                line = self.file.readline()
            except (OSError, socket.timeout):
                break
            if not line:
                break
            line = line.strip()
            if line == "END":
                break
            lines.append(line)
        return lines


# ── Lectura de reportes Switch Pro vía servidor Wii ──────────────────────────

class SwitchReader(threading.Thread):
    """Hilo que se conecta al servidor Wii, hace handshake y lee reportes 0x30."""

    def __init__(self, events, host, verbose=False, demo=False):
        super().__init__(daemon=True, name="SwitchReader")
        self.events = events
        self.host = host
        self.verbose = verbose
        self.demo = demo
        self.stop_event = threading.Event()
        self.reconnect_event = threading.Event()
        self._last_status = None

    def stop(self):
        self.stop_event.set()

    def request_reconnect(self):
        self.reconnect_event.set()

    def _status(self, state, info=None):
        key = (state, info if isinstance(info, str) else None)
        if key == self._last_status:
            return
        self._last_status = key
        self.events.put(("status", state, info))

    def _log(self, level, text):
        self.events.put(("log", level, text))

    def _wait(self, seconds):
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            if self.stop_event.is_set():
                return True
            if self.reconnect_event.is_set():
                self.reconnect_event.clear()
                return False
            time.sleep(0.05)
        return self.stop_event.is_set()

    def run(self):
        if self.demo:
            self._run_demo()
            return
        while not self.stop_event.is_set():
            err = self._run_real()
            if self.stop_event.is_set():
                break
            self._status("disconnected", "Servidor Wii desconectado; reintentando…")
            if self._wait(1.5):
                break
        self.events.put(("status", "stopped", None))

    # ---------- modo demo (sin servidor ni mando) ----------
    def _run_demo(self):
        self._status("demo", None)
        self._log("info", "Modo demo: datos simulados (sin servidor Wii)")
        t = 0.0
        dt = 1.0 / 160.0
        while not self.stop_event.is_set():
            if self.reconnect_event.is_set():
                self.reconnect_event.clear()
                return
            gx = 1.6 * math.sin(0.7 * t) + 0.5 * math.sin(1.9 * t + 0.4)
            gy = 1.2 * math.sin(0.9 * t + 1.0) + 0.4 * math.sin(2.3 * t)
            gz = 1.5 * math.sin(0.5 * t) + 0.5 * math.sin(1.3 * t + 2.0)
            ax = -math.sin(t * 0.3)
            ay = 0.0
            az = math.cos(t * 0.3)
            buttons = {}
            phase = t % 8.0
            for start, end, names in (
                (0.2, 0.8, ("A",)), (0.9, 1.5, ("B",)), (1.6, 2.2, ("X",)),
                (2.3, 2.9, ("Y",)), (3.0, 3.6, ("R", "ZR")),
                (3.7, 4.3, ("L", "ZL")), (4.4, 4.9, ("Up",)),
                (4.9, 5.4, ("Right",)), (5.4, 5.9, ("Down",)),
                (5.9, 6.4, ("Left",)), (6.5, 6.95, ("Plus",)),
                (7.0, 7.35, ("Minus",)), (7.4, 7.65, ("Home",)),
                (7.65, 7.9, ("Capture",)), (0.0, 0.2, ("LStick",)),
                (2.9, 3.0, ("RStick",)),
            ):
                if start <= phase < end:
                    for name in names:
                        buttons[name] = True
            sticks = {
                "lx": int(2048 + 1500 * math.sin(0.9 * t)),
                "ly": int(2048 + 1500 * math.sin(1.3 * t + 0.7)),
                "rx": int(2048 + 1400 * math.sin(1.1 * t + 2.0)),
                "ry": int(2048 + 1400 * math.sin(0.8 * t + 1.0)),
            }
            for k in BUTTON_NAMES:
                buttons.setdefault(k, False)
            for k in ("lx", "ly", "rx", "ry"):
                sticks.setdefault(k, 2048)
            samples = (
                (ax, ay, az, gx, gy, gz),
                (ax, ay, az, gx, gy, gz),
                (ax, ay, az, gx, gy, gz),
            )
            report = {
                "id": REPORT_FULL,
                "timer": int(t * 10) & 0xFF,
                "battery": 0x61,
                "battery_level": 6,
                "charging": False,
                "buttons": buttons,
                "sticks": sticks,
                "vibrator": 0,
                "raw_samples": samples,
                "samples": tuple(
                    (a[0] * ACCEL_SCALE, a[1] * ACCEL_SCALE, a[2] * ACCEL_SCALE,
                     g[3] * GYRO_SCALE, g[4] * GYRO_SCALE, g[5] * GYRO_SCALE)
                    for a, g in zip(samples, samples)
                ),
            }
            self.events.put(("report", b"\x30" + bytes([0, 0x61, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]), time.monotonic()))
            self.events.put(("parsed", report, time.monotonic()))
            t += dt
            end = time.monotonic() + dt
            while time.monotonic() < end and not self.stop_event.is_set():
                if self.reconnect_event.is_set():
                    self.reconnect_event.clear()
                    return
                time.sleep(0.005)
        self._status("stopped", None)

    # ---------- modo real (servidor Wii TCP) ----------
    def _run_real(self):
        client = WiiClient(self.host)
        err = client.connect()
        if err is not True:
            self._status("error", f"No se pudo conectar al servidor Wii: {err}")
            return

        self._status("connected", {"product": "Machenike G5 Pro (Switch Pro 057E:2009)"})
        self._log("ok", f"Conectado a {self.host}:7331")

        # Handshake Switch Pro
        ok = self._handshake(client)
        if not ok:
            self._log("warn", "Handshake incompleto; intentando leer igual")
        self._status("handshake_done", None)
        self._log("info", "Handshake Switch Pro enviado; leyendo reportes 0x30…")

        # Bucle de lectura
        while not self.stop_event.is_set():
            if self.reconnect_event.is_set():
                self.reconnect_event.clear()
                return
            lines = client.read_lines_until_end(max_lines=8)
            if not lines:
                # Sin datos: enviar una lectura explícita
                resp = client.send_cmd(f"USB_READ_ID {VID:04x} {PID:04x} {EP_IN:02x} 64 1")
                if resp is None:
                    self._log("error", "Conexión perdida con el servidor Wii")
                    return
                if not resp.startswith("OK"):
                    self._log("warn", f"USB_READ_ID: {resp[:80]}")
                    time.sleep(0.1)
                    continue
                # Leer las líneas de datos del reporte
                data_lines = client.read_lines_until_end(max_lines=8)
                for line in data_lines:
                    self._process_report_line(line)
            else:
                for line in lines:
                    self._process_report_line(line)

        client.close()

    def _handshake(self, client):
        """Envía el handshake completo del Switch Pro."""
        # 1. Paquetes 0x80 xx de 64 bytes (estilo SDL)
        for subcmd, desc in HANDSHAKE_PREFIXES:
            pkt = bytes([subcmd]) + b"\x00" * 63
            resp = client.send_cmd(f"USB_WRITE 0 {VID:04x} {PID:04x} {EP_OUT:02x} {pkt.hex()}")
            if self.verbose:
                self._log("info", f"→ 0x80{subcmd:02X} ({desc}): {resp}")
            time.sleep(0.08)

        # 2. Subcomandos de 49 bytes (estilo cIOS fallback B)
        counter = 0
        for subcmd, args in HANDSHAKE_SUBCMDS:
            pkt = bytearray(49)
            pkt[0] = 0x01
            pkt[1] = counter & 0x0F
            pkt[2:10] = NEUTRAL_RUMBLE
            pkt[10] = subcmd
            pkt[11:11 + len(args)] = args
            counter += 1
            resp = client.send_cmd(f"USB_WRITE 0 {VID:04x} {PID:04x} {EP_OUT:02x} {bytes(pkt).hex()}")
            if self.verbose:
                self._log("info", f"→ subcmd 0x{subcmd:02X}: {resp}")
            time.sleep(0.08)
        return True

    def _process_report_line(self, line):
        """Procesa una línea de datos de reporte USB del servidor."""
        if not line or not line.startswith("  ["):
            return
        # Formato: "  [N] ret=64 data=30b16100..."
        try:
            idx_data = line.index("data=")
            hexstr = line[idx_data + 5:].strip()
            data = bytes.fromhex(hexstr)
        except (ValueError, IndexError):
            return
        if len(data) < 13 or data[0] != REPORT_FULL:
            return
        parsed = self._parse_report(data)
        if parsed:
            self.events.put(("report", data, time.monotonic()))
            self.events.put(("parsed", parsed, time.monotonic()))

    def _parse_report(self, data):
        """Parsea un reporte 0x30 de 64 bytes del Switch Pro."""
        if len(data) < 13:
            return None
        batt = data[2]
        buttons = {name: bool(data[bi] & mask) for name, bi, mask in BUTTON_BITS}
        b6, b7, b8, b9, b10, b11 = data[6:12]
        sticks = {
            "lx": b6 | ((b7 & 0x0F) << 8),
            "ly": (b7 >> 4) | (b8 << 4),
            "rx": b9 | ((b10 & 0x0F) << 8),
            "ry": (b10 >> 4) | (b11 << 4),
        }
        # 3 muestras IMU en bytes 13..48 (12 bytes cada una)
        samples = []
        raw = []
        for i in range(3):
            off = 13 + i * 12
            if off + 12 > len(data):
                break
            ax, ay, az, gx, gy, gz = self._le16(data, off), self._le16(data, off + 2), self._le16(data, off + 4), \
                                     self._le16(data, off + 6), self._le16(data, off + 8), self._le16(data, off + 10)
            raw.append((ax, ay, az, gx, gy, gz))
            samples.append((
                ax * ACCEL_SCALE, ay * ACCEL_SCALE, az * ACCEL_SCALE,
                gx * GYRO_SCALE, gy * GYRO_SCALE, gz * GYRO_SCALE,
            ))
        return {
            "id": REPORT_FULL,
            "timer": data[1],
            "battery": batt,
            "battery_level": min((batt & 0xF0) >> 4, 8),
            "charging": bool(batt & 0x10),
            "buttons": buttons,
            "sticks": sticks,
            "vibrator": data[12] if len(data) > 12 else 0,
            "raw_samples": tuple(raw),
            "samples": tuple(samples),
        }

    @staticmethod
    def _le16(b, off):
        v = b[off] | (b[off + 1] << 8)
        if v & 0x8000:
            v -= 0x10000
        return v


# ── Gráficas de giroscopio ───────────────────────────────────────────────────

class GyroGraph:
    WINDOW = 6.0

    def __init__(self, canvas, x, y, w, h, title, color, dim_color):
        self.c = canvas
        self.x, self.y, self.w, self.h = x, y, w, h
        self.color = color
        self.dim = dim_color
        self.history = deque()
        self.scale = 100.0
        self.value = None
        self.fresh = False
        self.px0 = x + 62
        self.px1 = x + w - 20
        self.py0 = y + 42
        self.py1 = y + h - 22
        self.zero_y = (self.py0 + self.py1) / 2.0
        self.half_h = (self.py1 - self.py0) / 2.0
        self._build(title)

    def _build(self, title):
        c = self.c
        round_rect(c, self.x, self.y, self.x + self.w, self.y + self.h, 12,
                   fill=PANEL, outline=BORDER, width=1)
        c.create_text(self.x + 16, self.y + 20, text=title, anchor="w",
                      font=F_GRAPH_TITLE, fill=self.color)
        self.val_item = c.create_text(
            self.x + self.w - 18, self.y + 20, text="—", anchor="e",
            font=F_GRAPH_VAL, fill=self.color)
        for i in range(5):
            yy = self.py0 + (self.py1 - self.py0) * i / 4.0
            col = GRID_ZERO if i == 2 else GRID
            c.create_line(self.px0, yy, self.px1, yy, fill=col, width=1)
        for i in range(7):
            xx = self.px0 + (self.px1 - self.px0) * i / 6.0
            c.create_line(xx, self.py0, xx, self.py1, fill=GRID, width=1)
        self.tick_items = []
        for i in range(5):
            yy = self.py0 + (self.py1 - self.py0) * i / 4.0
            self.tick_items.append(c.create_text(
                self.px0 - 10, yy, text="", anchor="e", font=F_TICK, fill=DIM))
        for frac, label, anchor in ((0.0, "-6 s", "w"), (2 / 6, "-4 s", "center"),
                                     (4 / 6, "-2 s", "center"), (1.0, "ahora", "e")):
            xx = self.px0 + (self.px1 - self.px0) * frac
            c.create_text(xx, self.py1 + 12, text=label, anchor=anchor,
                          font=F_TINY, fill=DIM)
        self.fill_item = c.create_polygon(0, 0, 0, 0, fill=self.dim, outline="",
                                          state="hidden")
        self.line_item = c.create_line(0, 0, 0, 0, fill=self.color, width=2.2,
                                       capstyle="round", joinstyle="round",
                                       state="hidden")
        self.dot_item = c.create_oval(0, 0, 0, 0, fill=self.color, outline="",
                                      state="hidden")
        self._apply_scale()

    def _apply_scale(self):
        s = self.scale
        labels = (s, s / 2.0, 0.0, -s / 2.0, -s)
        for item, v in zip(self.tick_items, labels):
            self.c.itemconfigure(item, text="0" if v == 0 else f"{v:+.0f}")

    def reset(self):
        self.history.clear()
        self.value = None
        self.fresh = False
        self.scale = 100.0
        self._apply_scale()
        self.c.itemconfigure(self.val_item, text="—")
        for item in (self.fill_item, self.line_item, self.dot_item):
            self.c.itemconfigure(item, state="hidden")

    def set_data(self, t, value):
        self.history.append((t, value))
        cutoff = t - self.WINDOW - 0.5
        while self.history and self.history[0][0] < cutoff:
            self.history.popleft()
        if len(self.history) > 4000:
            while len(self.history) > 3000:
                self.history.popleft()
        self.value = value
        self.fresh = True

    def clear_value(self):
        self.value = None
        self.fresh = False

    def draw(self, t_now):
        if self.history:
            tmin = t_now - self.WINDOW
            maxabs = 0.0
            for t, v in self.history:
                if t >= tmin:
                    a = abs(v)
                    if a > maxabs:
                        maxabs = a
            if maxabs * 1.12 > self.scale:
                self.scale = nice_ceil(maxabs * 1.12)
                self._apply_scale()
            elif self.scale > 50.0 and maxabs * 2.4 < self.scale:
                new_scale = nice_ceil(max(maxabs * 1.35, 30.0))
                if new_scale < self.scale:
                    self.scale = new_scale
                    self._apply_scale()
        if self.fresh and self.value is not None:
            self.c.itemconfigure(self.val_item, text=f"{self.value:+.1f} °/s")
        else:
            self.c.itemconfigure(self.val_item, text="—")
        tmin = t_now - self.WINDOW
        pts = []
        w_px = self.px1 - self.px0
        for t, v in self.history:
            if t < tmin - 0.05:
                continue
            fx = (t - tmin) / self.WINDOW
            px = self.px0 + fx * w_px
            py = self.zero_y - (v / self.scale) * self.half_h
            py = max(self.py0 - 3, min(self.py1 + 3, py))
            pts.extend((px, py))
        if len(pts) >= 4:
            self.c.coords(self.line_item, *pts)
            self.c.itemconfigure(self.line_item, state="normal")
            fill = pts + [pts[-2], self.zero_y, pts[0], self.zero_y]
            self.c.coords(self.fill_item, *fill)
            self.c.itemconfigure(self.fill_item, state="normal")
            lx, ly = pts[-2], pts[-1]
            if self.fresh and lx <= self.px1 + 0.5:
                self.c.coords(self.dot_item, lx - 3.5, ly - 3.5, lx + 3.5, ly + 3.5)
                self.c.itemconfigure(self.dot_item, state="normal")
            else:
                self.c.itemconfigure(self.dot_item, state="hidden")
        else:
            for item in (self.line_item, self.fill_item, self.dot_item):
                self.c.itemconfigure(item, state="hidden")


# ── Cubo 3D de orientación ───────────────────────────────────────────────────

FACE_DEFS = (
    ("+X", (1, -1, -1), (1, 1, -1), (1, 1, 1), (1, -1, 1), (1, 0, 0), "#d65a5a"),
    ("-X", (-1, -1, -1), (-1, -1, 1), (-1, 1, 1), (-1, 1, -1), (-1, 0, 0), "#8f3f3f"),
    ("+Y", (-1, 1, -1), (-1, 1, 1), (1, 1, 1), (1, 1, -1), (0, 1, 0), "#48bb7a"),
    ("-Y", (-1, -1, -1), (1, -1, -1), (1, -1, 1), (-1, -1, 1), (0, -1, 0), "#2f7a52"),
    ("+Z", (-1, -1, 1), (1, -1, 1), (1, 1, 1), (-1, 1, 1), (0, 0, 1), "#5a9be6"),
    ("-Z", (-1, -1, -1), (-1, 1, -1), (1, 1, -1), (1, -1, -1), (0, 0, -1), "#3a6aa8"),
)
AXES = (
    ("X", (1.0, 0.0, 0.0), X_COLOR),
    ("Y", (0.0, 1.0, 0.0), Y_COLOR),
    ("Z", (0.0, 0.0, 1.0), Z_COLOR),
)
LIGHT = (-0.33, 0.55, 0.77)


def body_to_display(R, v):
    wx = R[0][0] * v[0] + R[0][1] * v[1] + R[0][2] * v[2]
    wy = R[1][0] * v[0] + R[1][1] * v[1] + R[1][2] * v[2]
    wz = R[2][0] * v[0] + R[2][1] * v[1] + R[2][2] * v[2]
    return (-wy, wz, -wx)


def shade(color, factor):
    r, g, b = int(color[1:3], 16), int(color[3:5], 16), int(color[5:7], 16)
    return "#%02x%02x%02x" % (
        max(0, min(255, int(r * factor))),
        max(0, min(255, int(g * factor))),
        max(0, min(255, int(b * factor))),
    )


class CubeView:
    def __init__(self, canvas, x, y, w, h):
        self.c = canvas
        self.cx = x + w / 2.0
        self.cy = y + 140.0
        self.scale = 45.0
        self.cam = 5.0
        self.face_items = {}
        for name, a, b, cc, d, n, base in FACE_DEFS:
            item = canvas.create_polygon(0, 0, 0, 0, 0, 0, 0, 0, fill=base,
                                         outline="#0b0f14", width=1.5,
                                         joinstyle="round")
            self.face_items[name] = item
        self.axis_items = []
        for label, vec, color in AXES:
            line = canvas.create_line(0, 0, 0, 0, fill=color, width=2.6,
                                      capstyle="round")
            dot = canvas.create_oval(0, 0, 0, 0, fill=color, outline="")
            txt = canvas.create_text(0, 0, text=label, font=F_CUBE_LBL,
                                     fill=color)
            self.axis_items.append((label, vec, line, dot, txt))
        self.readout_items = []
        for i, (label, color) in enumerate((("ROLL", X_COLOR),
                                            ("PITCH", Y_COLOR),
                                            ("YAW", Z_COLOR))):
            col_x = x + w * (0.2 + 0.3 * i)
            canvas.create_text(col_x, y + h - 58, text=label, font=F_TINY,
                               fill=MUTED, anchor="center")
            item = canvas.create_text(col_x, y + h - 38, text="—",
                                      font=F_READOUT, fill=color,
                                      anchor="center")
            self.readout_items.append(item)
        canvas.create_text(x + w / 2.0, y + h - 14,
                           text="Yaw deriva sin magnetómetro",
                           font=F_TINY, fill=DIM, anchor="center")

    def _project(self, p):
        f = self.cam / (self.cam - p[2])
        return self.cx + p[0] * f * self.scale, self.cy - p[1] * f * self.scale

    def draw(self, R):
        c = self.c
        order = []
        for name, a, b, cc, d, n, base in FACE_DEFS:
            pts = [body_to_display(R, v) for v in (a, b, cc, d)]
            nd = body_to_display(R, n)
            light = max(0.0, nd[0] * LIGHT[0] + nd[1] * LIGHT[1] + nd[2] * LIGHT[2])
            factor = 0.42 + 0.58 * light
            scr = [self._project(p) for p in pts]
            depth = sum(p[2] for p in pts) / 4.0
            order.append((depth, name, scr, shade(base, factor)))
        order.sort(key=lambda t: t[0])
        for depth, name, scr, col in order:
            item = self.face_items[name]
            c.coords(item, *[v for p in scr for v in p])
            c.itemconfigure(item, fill=col)
            c.tag_raise(item)
        for label, vec, line, dot, txt in self.axis_items:
            dx, dy, dz = body_to_display(R, vec)
            tip = self._project((dx * 1.5, dy * 1.5, dz * 1.5))
            c.coords(line, self.cx, self.cy, tip[0], tip[1])
            c.coords(dot, tip[0] - 3.2, tip[1] - 3.2, tip[0] + 3.2, tip[1] + 3.2)
            lbl = self._project((dx * 1.72, dy * 1.72, dz * 1.72))
            c.coords(txt, lbl[0], lbl[1])
            c.tag_raise(line)
            c.tag_raise(dot)
            c.tag_raise(txt)


# ── Diagrama del mando ───────────────────────────────────────────────────────

class ControllerView:
    def __init__(self, canvas, x, y, w, h):
        self.c = canvas
        self.x, self.y, self.w, self.h = x, y, w, h
        self.cx = x + w / 2.0
        self.cy = y + 138.0
        self.items = {}
        self._btn_key = None
        self._stick_key = None
        self._led_key = None
        self._build()

    def _pt(self, px, py):
        return self.cx + px, self.cy + py

    def _round_btn(self, name, cx, cy, wdt, hgt, r, label=None,
                   font=F_CTRL_BTN):
        x, y = self._pt(cx, cy)
        shape = round_rect(self.c, x - wdt / 2.0, y - hgt / 2.0,
                           x + wdt / 2.0, y + hgt / 2.0, r,
                           fill="#1b2532", outline="#36455a", width=1.5)
        txt = None
        if label:
            txt = self.c.create_text(x, y, text=label, font=font,
                                     fill="#cfd8e3", anchor="center")
        self.items[name] = {"shape": shape, "text": txt, "icon": None,
                            "pressed": False}
        return shape, txt

    def _build(self):
        c = self.c
        sil = [
            (-96, -74), (96, -74), (128, -64), (140, -34), (138, 10),
            (132, 50), (118, 74), (98, 82), (80, 72), (68, 42), (50, 26),
            (0, 30), (-50, 26), (-68, 42), (-80, 72), (-98, 82),
            (-118, 74), (-132, 50), (-138, 10), (-140, -34), (-128, -64),
        ]
        pts = []
        for px, py in sil:
            pts.extend(self._pt(px, py))
        c.create_polygon(pts, smooth=True, splinesteps=24, fill="#141c26",
                         outline="#2c3948", width=2)

        self._round_btn("ZL", -91, -86, 66, 14, 5, "ZL", F_CTRL_TINY)
        self._round_btn("ZR", 91, -86, 66, 14, 5, "ZR", F_CTRL_TINY)
        self._round_btn("L", -90, -72, 56, 12, 5, "L", F_CTRL_TINY)
        self._round_btn("R", 90, -72, 56, 12, 5, "R", F_CTRL_TINY)

        for name, sx, sy in (("LStick", -88, -18), ("RStick", 44, 30)):
            x, y = self._pt(sx, sy)
            base = c.create_oval(x - 23, y - 23, x + 23, y + 23,
                                 fill="#10161e", outline="#36455a", width=2)
            self.items[name] = {"shape": base, "text": None, "icon": None,
                                "pressed": False}
        lx, ly = self._pt(-88, -18)
        self.knob_l = c.create_oval(lx - 14, ly - 14, lx + 14, ly + 14,
                                    fill="#263345", outline="#4a5d75",
                                    width=1.5)
        rx, ry = self._pt(44, 30)
        self.knob_r = c.create_oval(rx - 14, ry - 14, rx + 14, ry + 14,
                                    fill="#263345", outline="#4a5d75",
                                    width=1.5)

        self._round_btn("Up", -42, 16, 15, 15, 5, "▲", F_CTRL_TINY)
        self._round_btn("Down", -42, 48, 15, 15, 5, "▼", F_CTRL_TINY)
        self._round_btn("Left", -58, 32, 15, 15, 5, "◀", F_CTRL_TINY)
        self._round_btn("Right", -26, 32, 15, 15, 5, "▶", F_CTRL_TINY)

        self._round_btn("X", 86, -41, 22, 22, 11, "X", F_CTRL_BTN)
        self._round_btn("A", 109, -18, 22, 22, 11, "A", F_CTRL_BTN)
        self._round_btn("B", 86, 5, 22, 22, 11, "B", F_CTRL_BTN)
        self._round_btn("Y", 63, -18, 22, 22, 11, "Y", F_CTRL_BTN)

        self._round_btn("Minus", -24, -50, 18, 14, 4, "−", F_CTRL_BTN)
        self._round_btn("Plus", 24, -50, 18, 14, 4, "+", F_CTRL_BTN)

        self._round_btn("Capture", -20, 8, 15, 15, 4)
        ix, iy = self._pt(-20, 8)
        self.items["Capture"]["icon"] = c.create_oval(ix - 3, iy - 3,
                                                       ix + 3, iy + 3,
                                                       outline="#cfd8e3",
                                                       width=1.5)
        self._round_btn("Home", 20, 8, 21, 21, 10)
        ix, iy = self._pt(20, 8)
        self.items["Home"]["icon"] = c.create_oval(ix - 4, iy - 4,
                                                    ix + 4, iy + 4,
                                                    outline="#cfd8e3",
                                                    width=1.5)

        chip_x, chip_y = self._pt(0, -20)
        round_rect(c, chip_x - 24, chip_y - 12, chip_x + 24, chip_y + 12, 6,
                   fill="#0e141c", outline="#2c3948", width=1.5)
        self.led = c.create_oval(chip_x - 17, chip_y - 4, chip_x - 9,
                                 chip_y + 4, fill="#3a4757", outline="")
        c.create_text(chip_x + 7, chip_y, text="IMU", font=F_CTRL_TINY,
                      fill=MUTED, anchor="center")

        self.readout = c.create_text(self.cx, self.y + self.h - 14,
                                     text="L 2048,2048  ·  R 2048,2048",
                                     font=F_MONO, fill=DIM, anchor="center")

    def update(self, buttons, sticks, led_color):
        c = self.c
        btn_key = tuple(bool(buttons.get(n, False)) for n in BUTTON_NAMES)
        if btn_key != self._btn_key:
            self._btn_key = btn_key
            for name in BUTTON_NAMES:
                item = self.items[name]
                pressed = bool(buttons.get(name, False))
                if pressed == item["pressed"]:
                    continue
                item["pressed"] = pressed
                if pressed and name in ("LStick", "RStick"):
                    fill, outline, fg, width = "#3b2c10", AMBER, "#cfd8e3", 3.0
                elif pressed:
                    fill, outline, fg, width = AMBER, "#ffe0a3", "#10151c", 2.0
                elif name in ("LStick", "RStick"):
                    fill, outline, fg, width = "#10161e", "#36455a", "#cfd8e3", 2.0
                else:
                    fill, outline, fg, width = "#1b2532", "#36455a", "#cfd8e3", 1.5
                c.itemconfigure(item["shape"], fill=fill, outline=outline,
                                width=width)
                if item["text"] is not None:
                    c.itemconfigure(item["text"], fill=fg)
                if item["icon"] is not None:
                    c.itemconfigure(item["icon"], outline=fg)
        stick_key = (sticks["lx"], sticks["ly"], sticks["rx"], sticks["ry"])
        if stick_key != self._stick_key:
            self._stick_key = stick_key
            for knob, sx, sy, hx, hy in (
                (self.knob_l, -88, -18, sticks["lx"], sticks["ly"]),
                (self.knob_r, 44, 30, sticks["rx"], sticks["ry"]),
            ):
                dx = (hx - 2048) / 2048.0 * 9.0
                dy = -(hy - 2048) / 2048.0 * 9.0
                x, y = self._pt(sx, sy)
                c.coords(knob, x + dx - 14, y + dy - 14,
                         x + dx + 14, y + dy + 14)
            c.itemconfigure(self.readout,
                            text=f"L {sticks['lx']:04d},{sticks['ly']:04d}  ·  R {sticks['rx']:04d},{sticks['ry']:04d}")
        if led_color != self._led_key:
            self._led_key = led_color
            c.itemconfigure(self.led, fill=led_color)


# ── Aplicación principal ─────────────────────────────────────────────────────

class App:
    DEMO_REPORT_DT = 1.0 / 160.0
    ZERO_IMU_SECONDS = 1.5
    CALIB_SECONDS = 1.5
    FRAME_MS = 16

    ZERO_CONTENT = {
        "title": "IMU EN CERO: el mando no envía datos de movimiento",
        "intro": "El mando está conectado y acepta los subcomandos (modo full, IMU activado), pero las 3 muestras de acelerómetro y giroscopio de cada reporte 0x30 llegan a 0.",
        "steps": (
            ("1 · Activa la función de movimiento",
             "Mantén pulsado Fn y pulsa R3 (clic del stick derecho) o Fn + Home en Modo Switch."),
            ("2 · Calibra el sensor de movimiento",
             "Coloca el mando plano y quieto, pulsa Back + A + Home y espera a que se apague. Vuelve a encenderlo y pulsa Reconectar."),
            ("3 · Prueba por cable USB-C",
             "Conecta el mando por USB y pulsa Reconectar. Si por USB sí llegan datos, el problema está en el enlace Bluetooth o en el firmware."),
            ("4 · Comprueba el sensor con Steam",
             "En modo Switch, Steam Input reconoce el Pro Controller y su giroscopio."),
        ),
        "foot1": "Este aviso desaparece automáticamente cuando llegan muestras distintas de cero.",
        "foot2": "Diagnóstico: el mando responde a los subcomandos, pero las 3 muestras IMU de cada reporte 0x30 son 0.",
    }
    GUIDE_CONTENT = {
        "title": "GUÍA RÁPIDA DEL GIROSCOPIO (MODO SWITCH)",
        "intro": "El IMU está enviando datos: mueve el mando y comprueba que el cubo y las gráficas reaccionan.",
        "steps": (
            ("1 · Calibra el giroscopio",
             "Coloca el mando plano y quieto y pulsa Calibrar: se mide el sesgo durante 1.5 s y se reinicia la orientación."),
            ("2 · Cómo leer el cubo",
             "X (rojo) apunta hacia delante, Y (verde) a la izquierda y Z (azul) hacia arriba. El yaw integra solo el giroscopio y deriva despacio; roll y pitch se corrigen con el acelerómetro."),
            ("3 · Escalas del sensor",
             "Giro: ±2000 °/s (0.06103 °/s por LSB). Acelerómetro: ±8 g (0.000244 g por LSB). Cada gráfica se autoescala en una ventana de 6 segundos."),
            ("4 · Si el IMU llega en cero",
             "Mantén Fn y pulsa R3 o Fn + Home para activar el sensor de movimiento; si sigue en cero, calibra con Back + A + Home o prueba por cable USB-C."),
        ),
        "foot1": "Pulsa Ayuda IMU o Esc para cerrar esta guía.",
        "foot2": "La orientación se reinicia con Reiniciar vista o al calibrar.",
    }

    def __init__(self, root, host, demo=False, verbose=False):
        self.root = root
        self.host = host
        self.verbose = verbose
        self.root.title("Machenike G5 Pro · Test Modo Switch (Wii Debug Server)")
        self.root.configure(bg=BG)
        self.root.resizable(False, False)
        sw = root.winfo_screenwidth()
        sh = root.winfo_screenheight()
        px = max(0, (sw - 1280) // 2)
        py = max(0, (sh - 820) // 2 - 12)
        root.geometry(f"1280x820+{px}+{py}")
        self.canvas = tk.Canvas(root, width=1280, height=820, bg=BG,
                                highlightthickness=0)
        self.canvas.pack()

        self.events = queue.Queue()
        self.reader = None
        self.conn_state = "init"
        self.connected = False
        self.demo_active = False
        self.demo = None
        self.paused = False
        self.paused_at = None
        self.orient = Orientation()
        self.bias = [0.0, 0.0, 0.0]
        self.calib = None
        self.cur_gyro = None
        self.last_samples = None
        self.last_report_ts = None
        self.prev_report_ts = None
        self.report_rate = 0.0
        self._rate_times = deque()
        self.report_count = 0
        self.nonzero_reports = 0
        self.first_full_ts = None
        self.imu_zero = False
        self.imu_active = False
        self.buttons = {n: False for n in BUTTON_NAMES}
        self.sticks = {"lx": 2048, "ly": 2048, "rx": 2048, "ry": 2048}
        self.battery = None
        self.charging = False
        self.log_lines = deque(maxlen=8)
        self._log_dirty = True
        self.overlay_mode = None
        self.zero_ack = False
        self._overlay_key = "unset"
        self.status_text = "Iniciando…"
        self.fps = 0.0
        self.hover_key = None
        self._header_key = None
        self._stats_key = None
        self._status_key = None
        self._ctrl_key = None
        self._calib_key = None
        self._readout_key = None
        self.button_defs = {}
        self.button_items = {}

        self._build_ui()
        self._bind()
        self.last_tick = time.monotonic()
        if demo:
            self.start_demo()
        else:
            self.add_log("info", f"Conectando a servidor Wii {host}:7331 (Modo Switch 057E:2009)…")
            self.status_text = f"Conectando a {host}…"
            self.start_reader()
        self.root.after(self.FRAME_MS, self.tick)

    # ---------- UI ----------
    def _panel(self, x, y, w, h, title=None, subtitle=None):
        c = self.canvas
        round_rect(c, x, y, x + w, y + h, 12, fill=PANEL, outline=BORDER, width=1)
        if title:
            c.create_text(x + 16, y + 19, text=title, anchor="w",
                          font=F_PANEL, fill=TEXT)
        if subtitle:
            c.create_text(x + w - 16, y + 19, text=subtitle, anchor="e",
                          font=F_PANEL_SUB, fill=DIM)

    def _build_ui(self):
        c = self.canvas
        c.create_rectangle(0, 0, 1280, 54, fill=HEADER_BG, outline="")
        c.create_line(0, 54, 1280, 54, fill=BORDER)
        c.create_text(20, 19, text="Machenike G5 Pro", anchor="w",
                      font=F_TITLE, fill=TEXT)
        c.create_text(20, 40,
                      text=f"Test Modo Switch · Servidor Wii {self.host}:7331 (057E:2009)",
                      anchor="w", font=F_SUB, fill=MUTED)

        self.pill_bg = round_rect(c, 790, 13, 992, 41, 14, fill="#1a2029",
                                  outline="#33414f", width=1)
        self.pill_dot = c.create_oval(804, 23, 813, 32, fill=MUTED, outline="")
        self.pill_text = c.create_text(822, 27, text="Iniciando…", anchor="w",
                                       font=F_PILL, fill=TEXT)

        c.create_rectangle(1006, 20, 1040, 34, outline=MUTED, width=1.5)
        c.create_rectangle(1040, 24, 1044, 30, fill=MUTED, outline="")
        self.batt_fill = c.create_rectangle(1009, 23, 1010, 31, fill=GREEN,
                                            outline="")
        self.batt_text = c.create_text(1052, 27, text="—", anchor="w",
                                       font=F_PILL, fill=TEXT)

        self.rate_text = c.create_text(1168, 27, text="— Hz", anchor="e",
                                       font=F_RATE, fill=MUTED)

        self.imu_bg = round_rect(c, 1178, 13, 1264, 41, 14, fill="#1a2029",
                                 outline="#33414f", width=1)
        self.imu_text = c.create_text(1221, 27, text="IMU —", anchor="center",
                                      font=F_BADGE, fill=MUTED)

        gx, gw, gh = 16, 862, 172
        self.graphs = [
            GyroGraph(c, gx, 66, gw, gh, "GIRO X · ROLL (°/s)", X_COLOR, X_DIM),
            GyroGraph(c, gx, 248, gw, gh, "GIRO Y · PITCH (°/s)", Y_COLOR, Y_DIM),
            GyroGraph(c, gx, 430, gw, gh, "GIRO Z · YAW (°/s)", Z_COLOR, Z_DIM),
        ]

        self._panel(16, 612, 862, 182, "REGISTRO")
        self.stats_text = c.create_text(16 + 862 - 16, 612 + 19, text="",
                                        anchor="e", font=F_MONO, fill=DIM)
        self.log_items = []
        for i in range(8):
            self.log_items.append(c.create_text(32, 612 + 42 + i * 17,
                                                text="", anchor="w",
                                                font=F_MONO, fill=MUTED))

        self._build_overlay()

        rx, rw = 892, 372
        self._panel(rx, 66, rw, 316, "ORIENTACIÓN 3D", "Mahony + acelerómetro")
        self.cube = CubeView(c, rx, 66, rw, 316)
        self._panel(rx, 392, rw, 260, "MANDO", "botones y sticks en vivo")
        self.controller = ControllerView(c, rx, 392, rw, 260)
        self._panel(rx, 662, rw, 132, "CONTROLES")
        self._build_controls(rx, 662, rw, 132)

        c.create_rectangle(0, 800, 1280, 820, fill="#080b10", outline="")
        c.create_line(0, 800, 1280, 800, fill=BORDER)
        self.status_item = c.create_text(16, 810, text="", anchor="w",
                                         font=F_SMALL, fill=MUTED)
        self.fps_item = c.create_text(1264, 810, text="", anchor="e",
                                      font=F_MONO, fill=DIM)

    def _build_overlay(self):
        c = self.canvas
        x0, y0, x1, y1 = 16, 66, 878, 602
        self.ov = {}
        self.ov["bg"] = round_rect(c, x0, y0, x1, y1, 14, fill="#1a1408",
                                   outline=AMBER, width=2, tags="overlay")
        ix, iy = x0 + 46, y0 + 44
        c.create_polygon(ix, iy - 17, ix + 19, iy + 14, ix - 19, iy + 14,
                         fill=AMBER, outline="#ffe0a3", width=1.5,
                         joinstyle="round", tags="overlay")
        c.create_text(ix, iy + 2, text="!", font=F_OVER_ICON, fill="#1a1408",
                      tags="overlay")
        self.ov["title"] = c.create_text(x0 + 78, y0 + 44, text="",
                                         anchor="w", font=F_OVER_TITLE,
                                         fill=AMBER, tags="overlay")
        self.ov["intro"] = c.create_text(x0 + 34, y0 + 80, text="",
                                         anchor="nw",
                                         width=(x1 - x0) - 68, font=F_OVER_BODY,
                                         fill=TEXT, tags="overlay",
                                         justify="left")
        c.create_line(x0 + 34, y0 + 136, x1 - 34, y0 + 136, fill="#4a3a1c",
                      tags="overlay")
        self.ov["steps"] = []
        for i in range(4):
            ty = y0 + 150 + i * 74
            t = c.create_text(x0 + 34, ty, text="", anchor="nw",
                              font=F_OVER_STEP_T, fill="#ffd27a", tags="overlay")
            d = c.create_text(x0 + 34, ty + 25, text="", anchor="nw",
                              width=(x1 - x0) - 100, font=F_OVER_STEP_D,
                              fill="#c9d1d9", tags="overlay", justify="left")
            self.ov["steps"].append((t, d))
        c.create_line(x0 + 34, y0 + 452, x1 - 34, y0 + 452, fill="#4a3a1c",
                      tags="overlay")
        self.ov["foot1"] = c.create_text(x0 + 34, y0 + 470, text="",
                                         anchor="w", font=F_SMALL, fill=MUTED,
                                         tags="overlay")
        self.ov["foot2"] = c.create_text(x0 + 34, y0 + 492, text="",
                                         anchor="w", font=F_SMALL, fill=MUTED,
                                         tags="overlay")
        round_rect(c, x1 - 176, y1 - 42, x1 - 30, y1 - 12, 8, fill=BTN_FILL,
                   outline=BTN_OUTLINE, width=1.5, tags=("overlay", "overlay_hide"))
        c.create_text(x1 - 103, y1 - 27, text="Ocultar (Esc)", font=F_BTN,
                      fill=BTN_TEXT, anchor="center",
                      tags=("overlay", "overlay_hide"))

    def _build_controls(self, x, y, w, h):
        c = self.canvas
        specs = (
            ("reconnect", "Reconectar", 0, 0),
            ("calibrate", "Calibrar", 1, 0),
            ("reset_view", "Reiniciar vista", 2, 0),
            ("pause", "Pausa", 0, 1),
            ("demo", "Demo: OFF", 1, 1),
            ("help", "Ayuda IMU", 2, 1),
        )
        bw, bh, gap = 108, 32, 8
        for key, label, col, row in specs:
            bx = x + 14 + col * (bw + gap)
            by = y + 30 + row * (bh + 8)
            rect = round_rect(c, bx, by, bx + bw, by + bh, 9, fill=BTN_FILL,
                              outline=BTN_OUTLINE, width=1.5,
                              tags=("btn", "btn:" + key))
            txt = c.create_text(bx + bw / 2.0, by + bh / 2.0, text=label,
                                font=F_BTN, fill=BTN_TEXT, anchor="center",
                                tags=("btn", "btn:" + key))
            self.button_defs[key] = (bx, by, bx + bw, by + bh)
            self.button_items[key] = {"rect": rect, "text": txt,
                                      "label": label, "active": False}
        c.tag_bind("btn", "<Button-1>", self._on_btn_click)
        self.calib_bg = round_rect(c, x + 14, y + 112, x + w - 14, y + 118,
                                   3, fill="#1a2330", outline="",
                                   state="hidden")
        self.calib_fill = round_rect(c, x + 14, y + 112, x + 16, y + 118, 3,
                                     fill=AMBER, outline="", state="hidden")

    def _bind(self):
        self.canvas.bind("<Motion>", self._on_motion)
        self.canvas.bind("<Leave>", lambda e: self._set_hover(None))
        self.canvas.tag_bind("overlay_hide", "<Button-1>",
                             lambda e: self.hide_overlay())
        self.root.bind("<Escape>", lambda e: self.hide_overlay())

    def _style_button(self, key):
        it = self.button_items[key]
        active = it["active"]
        hover = (self.hover_key == key) and not active
        if active:
            fill, outline, fg = BTN_ACTIVE_FILL, BTN_ACTIVE_OUTLINE, BTN_ACTIVE_TEXT
        elif hover:
            fill, outline, fg = BTN_HOVER, "#4a5b70", TEXT
        else:
            fill, outline, fg = BTN_FILL, BTN_OUTLINE, BTN_TEXT
        self.canvas.itemconfigure(it["rect"], fill=fill, outline=outline)
        self.canvas.itemconfigure(it["text"], text=it["label"], fill=fg)

    def _set_button_state(self, key, label=None, active=None):
        it = self.button_items[key]
        if label is not None:
            it["label"] = label
        if active is not None:
            it["active"] = active
        self._style_button(key)

    def _set_hover(self, key):
        if key == self.hover_key:
            return
        old = self.hover_key
        self.hover_key = key
        if old:
            self._style_button(old)
        if key:
            self._style_button(key)
        try:
            self.canvas.configure(cursor="hand2" if key else "")
        except Exception:
            pass

    def _on_motion(self, event):
        key = None
        for k, (x1, y1, x2, y2) in self.button_defs.items():
            if x1 <= event.x <= x2 and y1 <= event.y <= y2:
                key = k
                break
        self._set_hover(key)

    def _on_btn_click(self, event):
        for key, (x1, y1, x2, y2) in self.button_defs.items():
            if x1 <= event.x <= x2 and y1 <= event.y <= y2:
                self.on_button(key)
                return

    def on_button(self, key):
        if key == "reconnect":
            self.action_reconnect()
        elif key == "calibrate":
            self.start_calibration()
        elif key == "reset_view":
            self.action_reset_view()
        elif key == "pause":
            self.action_pause()
        elif key == "demo":
            self.action_demo()
        elif key == "help":
            self.action_help()

    # ---------- eventos / conexión ----------
    def add_log(self, level, text):
        self.log_lines.append((level, text))
        self._log_dirty = True

    def start_reader(self):
        self.stop_reader()
        self.events = queue.Queue()
        self.conn_state = "init"
        self.reader = SwitchReader(self.events, self.host,
                                   verbose=self.verbose, demo=self.demo_active)
        self.reader.start()

    def stop_reader(self):
        r = self.reader
        self.reader = None
        if r is not None:
            r.stop()
            r.join(timeout=0.5)

    def start_demo(self):
        self.stop_reader()
        self.events = queue.Queue()
        self.demo_active = True
        self.reader = SwitchReader(self.events, self.host,
                                   verbose=self.verbose, demo=True)
        self.reader.start()
        self.conn_state = "demo"
        self.connected = False
        self.add_log("info", "Modo demo activado: movimiento y botones simulados")
        self.status_text = "Modo demo: datos simulados (sin mando físico)"

    def stop_demo_and_connect(self):
        self.demo_active = False
        self.reset_stream_state()
        self.add_log("info", "Saliendo del modo demo; conectando al servidor Wii…")
        self.status_text = f"Conectando a {self.host}…"
        self.start_reader()

    def action_demo(self):
        if self.demo_active:
            self.stop_demo_and_connect()
        else:
            self.start_demo()

    def reset_stream_state(self):
        self.orient.reset()
        self.bias = [0.0, 0.0, 0.0]
        self.calib = None
        self.cur_gyro = None
        self.last_samples = None
        self.last_report_ts = None
        self.prev_report_ts = None
        self.report_rate = 0.0
        self._rate_times.clear()
        self.report_count = 0
        self.nonzero_reports = 0
        self.first_full_ts = None
        self.imu_zero = False
        self.imu_active = False
        self.buttons = {n: False for n in BUTTON_NAMES}
        self.sticks = {"lx": 2048, "ly": 2048, "rx": 2048, "ry": 2048}
        self.battery = None
        self.charging = False
        self.overlay_mode = None
        self.zero_ack = False
        for g in self.graphs:
            g.reset()

    def _clear_device_state(self):
        self.connected = False
        self.calib = None
        self.cur_gyro = None
        self.last_report_ts = None
        self.prev_report_ts = None
        self.report_rate = 0.0
        self._rate_times.clear()
        self.imu_zero = False
        self.imu_active = False
        self.first_full_ts = None
        self.buttons = {n: False for n in BUTTON_NAMES}
        self.sticks = {"lx": 2048, "ly": 2048, "rx": 2048, "ry": 2048}
        self.battery = None
        self.charging = False
        if self.overlay_mode == "auto":
            self.overlay_mode = None

    def drain_events(self):
        while True:
            try:
                ev = self.events.get_nowait()
            except queue.Empty:
                break
            kind = ev[0]
            if kind == "report":
                pass  # los datos ya vienen por 'parsed'
            elif kind == "parsed":
                self._process_parsed(ev[1], ev[2])
            elif kind == "status":
                self.handle_status(ev[1], ev[2])
            elif kind == "log":
                self.add_log(ev[1], ev[2])

    def handle_status(self, state, info):
        if state == "demo":
            self.conn_state = "demo"
            self.status_text = "Modo demo: datos simulados (sin mando físico)"
            return
        if state == "connected":
            self.conn_state = "connected"
            self.connected = True
            self.reset_stream_state()
            name = (info or {}).get("product") or "Machenike G5 Pro"
            self.add_log("ok", f"Conectado: {name}")
            self.status_text = "Mando conectado; configurando el IMU…"
        elif state == "handshake_done":
            self.status_text = "Handshake enviado; leyendo reportes 0x30…"
        elif state == "disconnected":
            self.conn_state = "disconnected"
            self._clear_device_state()
            self.add_log("warn", str(info or "Servidor Wii desconectado"))
            self.status_text = "Servidor desconectado; reintentando…"
        elif state == "error":
            self.conn_state = "error"
            self._clear_device_state()
            self.add_log("error", str(info))
            self.status_text = "Error de conexión al servidor Wii"
        elif state == "stopped":
            pass

    def _process_parsed(self, p, ts):
        if self.conn_state not in ("connected", "demo"):
            return
        self.prev_report_ts = ts
        self._rate_times.append(ts)
        while self._rate_times and ts - self._rate_times[0] > 1.0:
            self._rate_times.popleft()
        if len(self._rate_times) >= 8:
            span = ts - self._rate_times[0]
            if span >= 0.25:
                self.report_rate = (len(self._rate_times) - 1) / span
        self.last_report_ts = ts
        self.report_count += 1
        self.buttons = p["buttons"]
        self.sticks = p["sticks"]
        self.battery = p["battery_level"]
        self.charging = p["charging"]
        nonzero = any(any(v != 0 for v in s) for s in p["raw_samples"])
        if nonzero:
            self.nonzero_reports += 1
            if not self.imu_active:
                self.add_log("ok", "IMU activo: ya llegan muestras de movimiento")
            self.imu_active = True
            if self.imu_zero:
                self.imu_zero = False
                self.zero_ack = False
                self.status_text = "IMU activo"
                if self.overlay_mode == "auto":
                    self.overlay_mode = None
        else:
            if self.first_full_ts is None:
                self.first_full_ts = ts
            if (not self.imu_active and
                    (ts - self.first_full_ts) >= self.ZERO_IMU_SECONDS and
                    not self.imu_zero):
                self.imu_zero = True
                self.zero_ack = False
                self.add_log("warn", "IMU en cero: 1.5 s de reportes 0x30 sin datos del sensor")
                self.status_text = "El mando responde, pero el IMU llega en cero · pulsa Ayuda IMU"
        samples = p["samples"]
        self.last_samples = samples[-1]
        self.cur_gyro = (
            samples[-1][3] - self.bias[0],
            samples[-1][4] - self.bias[1],
            samples[-1][5] - self.bias[2],
        )
        if self.calib is not None:
            for s in samples:
                self.calib["samples"].append((s[3], s[4], s[5]))
            if ts >= self.calib["end"]:
                self.finish_calibration()
        if not self.paused:
            rate = self.report_rate if self.report_rate > 10.0 else 160.0
            dt_sample = max(0.0005, min(1.0 / (rate * 3.0), 0.02))
            bx, by, bz = self.bias
            for ax, ay, az, gx, gy, gz in samples:
                self.orient.update(gx - bx, gy - by, gz - bz, ax, ay, az, dt_sample)

    def _data_fresh(self, now):
        if self.demo_active:
            return True
        return (self.connected and self.last_report_ts is not None
                and (now - self.last_report_ts) < 0.6)

    def start_calibration(self):
        if self.calib is not None:
            return
        if self.paused:
            self.add_log("warn", "Reanuda antes de calibrar")
            return
        if self.demo_active:
            self.bias = [0.0, 0.0, 0.0]
            self.orient.reset()
            self.add_log("info", "Demo: orientación reiniciada (sesgo 0)")
            self.status_text = "Demo: orientación reiniciada"
            return
        if not self.connected:
            self.add_log("warn", "No hay mando conectado para calibrar")
            return
        now = time.monotonic()
        self.calib = {"start": now, "end": now + self.CALIB_SECONDS, "samples": []}
        self.add_log("info", "Calibrando giroscopio: mantén el mando plano y quieto (1.5 s)")
        self.status_text = "Calibrando giroscopio… no muevas el mando"

    def finish_calibration(self):
        cal = self.calib
        self.calib = None
        samples = cal["samples"]
        if len(samples) < 30:
            self.add_log("warn", "Calibración cancelada: muy pocas muestras")
            self.status_text = "Calibración cancelada"
            return
        n = len(samples)
        bx = sum(s[0] for s in samples) / n
        by = sum(s[1] for s in samples) / n
        bz = sum(s[2] for s in samples) / n
        self.bias = [bx, by, bz]
        self.orient.reset()
        if self.imu_zero:
            self.add_log("warn", "Calibración terminada, pero el IMU sigue en cero")
            self.status_text = "El IMU sigue en cero"
        else:
            self.add_log("ok", f"Calibración lista · sesgo {bx:+.2f}, {by:+.2f}, {bz:+.2f} °/s")
            self.status_text = "Calibración completada; orientación reiniciada (mando plano)"

    def action_reconnect(self):
        if self.demo_active:
            self.stop_demo_and_connect()
            return
        if self.reader is not None and self.reader.is_alive():
            self.reader.request_reconnect()
            self.add_log("info", "Reconectando al servidor Wii…")
            self.status_text = "Reconectando…"
        else:
            self.add_log("info", f"Conectando al servidor Wii {self.host}…")
            self.status_text = f"Conectando a {self.host}…"
            self.start_reader()

    def action_reset_view(self):
        for g in self.graphs:
            g.reset()
        self.orient.reset()
        self.add_log("info", "Vista reiniciada: gráficas y orientación a cero")
        self.status_text = "Vista reiniciada"

    def action_pause(self):
        self.paused = not self.paused
        if self.paused:
            self.paused_at = time.monotonic()
            self.add_log("info", "Pausa activada: gráficas y orientación congeladas")
            self.status_text = "En pausa"
        else:
            self.paused_at = None
            self.add_log("info", "Pausa desactivada")
            self.status_text = "Reanudado"

    def action_help(self):
        if self.overlay_mode is None:
            self.overlay_mode = "manual"
        else:
            self.overlay_mode = None
            if self.imu_zero:
                self.zero_ack = True

    def hide_overlay(self):
        if self.overlay_mode is None:
            return
        self.overlay_mode = None
        if self.imu_zero:
            self.zero_ack = True

    # ---------- bucle principal ----------
    def tick(self):
        now = time.monotonic()
        dt = now - self.last_tick
        self.last_tick = now
        if dt > 0.0:
            inst = 1.0 / dt
            self.fps = inst if self.fps <= 0.0 else self.fps * 0.9 + inst * 0.1
        self.drain_events()
        if self.calib is not None and (now - self.calib["start"]) > (self.CALIB_SECONDS + 2.0):
            self.calib = None
            self.add_log("warn", "Calibración cancelada: el mando dejó de enviar datos")
        if self.imu_zero and not self.zero_ack and self.overlay_mode is None:
            self.overlay_mode = "auto"
        if (not self.imu_zero) and self.overlay_mode == "auto":
            self.overlay_mode = None
        fresh = self._data_fresh(now)
        t_now = self.paused_at if (self.paused and self.paused_at is not None) else now
        for i, g in enumerate(self.graphs):
            if not self.paused:
                if fresh and self.cur_gyro is not None:
                    g.set_data(now, self.cur_gyro[i])
                else:
                    g.clear_value()
            g.draw(t_now)
        self._update_overlay()
        self._update_cube(fresh)
        self._update_controller()
        self._update_header()
        self._update_controls(now)
        self._update_log_panel()
        self._update_status_bar()
        self.root.after(self.FRAME_MS, self.tick)

    def _update_overlay(self):
        if self.overlay_mode is None:
            key = None
        else:
            key = "zero" if self.imu_zero else "guide"
        if key == self._overlay_key:
            return
        self._overlay_key = key
        c = self.canvas
        if key is None:
            c.itemconfigure("overlay", state="hidden")
            return
        content = self.ZERO_CONTENT if key == "zero" else self.GUIDE_CONTENT
        c.itemconfigure("overlay", state="normal")
        c.itemconfigure(self.ov["title"], text=content["title"],
                        fill=AMBER if key == "zero" else GREEN)
        c.itemconfigure(self.ov["bg"], outline=AMBER if key == "zero" else GREEN)
        c.itemconfigure(self.ov["intro"], text=content["intro"])
        for (t_item, d_item), (title, desc) in zip(self.ov["steps"], content["steps"]):
            c.itemconfigure(t_item, text=title)
            c.itemconfigure(d_item, text=desc)
        c.itemconfigure(self.ov["foot1"], text=content["foot1"])
        c.itemconfigure(self.ov["foot2"], text=content["foot2"])

    def _update_cube(self, fresh):
        self.cube.draw(self.orient.matrix())
        live = fresh and (self.imu_active or self.demo_active) and not self.imu_zero
        if live:
            roll, pitch, yaw = self.orient.euler_deg()
            key = (round(roll, 1), round(pitch, 1), round(yaw, 1))
        else:
            key = None
        if key == self._readout_key:
            return
        self._readout_key = key
        if key is None:
            texts = ("—", "—", "—")
        else:
            texts = (f"{key[0]:+.1f}°", f"{key[1]:+.1f}°", f"{key[2]:+.1f}°")
        for item, txt in zip(self.cube.readout_items, texts):
            self.canvas.itemconfigure(item, text=txt)

    def _update_controller(self):
        active = self.connected or self.demo_active
        buttons = self.buttons if active else {n: False for n in BUTTON_NAMES}
        sticks = self.sticks if active else {"lx": 2048, "ly": 2048,
                                             "rx": 2048, "ry": 2048}
        if self.demo_active:
            led = PURPLE
        elif not self.connected:
            led = "#3a4757"
        elif self.imu_zero:
            led = RED
        elif self.imu_active:
            led = GREEN
        else:
            led = AMBER
        self.controller.update(buttons, sticks, led)

    def _update_header(self):
        if self.demo_active:
            pill = ("DEMO", PURPLE, "#d6c2ff", "#1e1730", "#3d2f63")
        elif self.paused:
            pill = ("En pausa", "#c9d1d9", "#c9d1d9", "#1a2029", "#33414f")
        elif self.conn_state == "connected":
            pill = ("Conectado", GREEN, "#7ee2a0", "#12261b", "#1f4d33")
        elif self.conn_state in ("searching", "init"):
            pill = ("Conectando al servidor…", AMBER, "#ffd27a", "#2a1f0c", "#5a4416")
        elif self.conn_state == "error":
            pill = ("Error", RED, "#ff9a92", "#2a1212", "#5a2420")
        else:
            pill = ("Desconectado", RED, "#ff9a92", "#2a1212", "#5a2420")
        if self.demo_active:
            imu = ("IMU DEMO", PURPLE, "#1e1730", "#3d2f63")
        elif not self.connected:
            imu = ("IMU —", MUTED, "#1a2029", "#33414f")
        elif self.imu_zero:
            imu = ("IMU 0", RED, "#2a1212", "#5a2420")
        elif self.imu_active:
            imu = ("IMU OK", GREEN, "#12261b", "#1f4d33")
        else:
            imu = ("IMU …", AMBER, "#2a1f0c", "#5a4416")
        batt = self.battery if (self.connected or self.demo_active) else None
        rate = self.report_rate if (self.connected or self.demo_active) and self.report_rate > 0.5 else 0.0
        key = (pill, imu, batt, self.charging, round(rate))
        if key == self._header_key:
            return
        self._header_key = key
        c = self.canvas
        c.itemconfigure(self.pill_bg, fill=pill[3], outline=pill[4])
        c.itemconfigure(self.pill_dot, fill=pill[1])
        c.itemconfigure(self.pill_text, text=pill[0], fill=pill[2])
        c.itemconfigure(self.imu_bg, fill=imu[2], outline=imu[3])
        c.itemconfigure(self.imu_text, text=imu[0], fill=imu[1])
        if batt is None:
            c.coords(self.batt_fill, 1009, 23, 1010, 31)
            c.itemconfigure(self.batt_fill, fill="#33414f")
            c.itemconfigure(self.batt_text, text="—", fill=MUTED)
        else:
            frac = max(0.0, min(1.0, batt / 8.0))
            wpx = max(2.0, 28.0 * frac)
            col = GREEN if batt >= 5 else (AMBER if batt >= 3 else RED)
            if self.charging:
                col = AMBER
            c.coords(self.batt_fill, 1009, 23, 1009 + wpx, 31)
            c.itemconfigure(self.batt_fill, fill=col)
            c.itemconfigure(self.batt_text, text=f"{int(round(frac * 100))}%", fill=TEXT)
        if rate <= 0.0:
            c.itemconfigure(self.rate_text, text="— Hz", fill=MUTED)
        else:
            col = GREEN if rate >= 80 else (AMBER if rate >= 20 else MUTED)
            c.itemconfigure(self.rate_text, text=f"{rate:.0f} Hz", fill=col)

    def _update_controls(self, now):
        key = (self.paused, self.demo_active, self.overlay_mode is not None,
               self.calib is not None)
        if key != self._ctrl_key:
            self._ctrl_key = key
            self._set_button_state("pause", label="Reanudar" if self.paused else "Pausa",
                                   active=self.paused)
            self._set_button_state("demo", label="Demo: ON" if self.demo_active else "Demo: OFF",
                                   active=self.demo_active)
            self._set_button_state("help", label="Ayuda IMU",
                                   active=self.overlay_mode is not None)
        c = self.canvas
        if self.calib is None:
            if self._calib_key is not None:
                self._calib_key = None
                c.itemconfigure(self.calib_bg, state="hidden")
                c.itemconfigure(self.calib_fill, state="hidden")
            return
        frac = max(0.0, min(1.0, (now - self.calib["start"]) / self.CALIB_SECONDS))
        pct = int(round(frac * 100))
        if pct == self._calib_key:
            return
        self._calib_key = pct
        x1, x2 = 892 + 14, 892 + 372 - 14
        c.itemconfigure(self.calib_bg, state="normal")
        if frac < 0.03:
            c.itemconfigure(self.calib_fill, state="hidden")
        else:
            c.coords(self.calib_fill, *round_rect_points(x1, 774,
                                                         x1 + (x2 - x1) * frac, 780, 3))
            c.itemconfigure(self.calib_fill, state="normal")

    def _update_log_panel(self):
        c = self.canvas
        stats = f"0x30: {self.report_count}  ·  IMU≠0: {self.nonzero_reports}  ·  {self.report_rate:.0f} Hz"
        if stats != self._stats_key:
            self._stats_key = stats
            c.itemconfigure(self.stats_text, text=stats)
        if self._log_dirty:
            self._log_dirty = False
            colors = {"info": MUTED, "ok": GREEN, "warn": AMBER, "error": RED,
                      "accent": "#58a6ff"}
            lines = list(self.log_lines)
            for i, item in enumerate(self.log_items):
                if i < len(lines):
                    level, text = lines[i]
                    if len(text) > 112:
                        text = text[:111] + "…"
                    c.itemconfigure(item, text=text,
                                    fill=colors.get(level, MUTED))
                else:
                    c.itemconfigure(item, text="", fill=MUTED)

    def _update_status_bar(self):
        left = ("PAUSA · " if self.paused else "") + self.status_text
        right = f"FPS {self.fps:.0f}  ·  {self.report_rate:.0f} rep/s  ·  {self.report_rate * 3.0:.0f} muestras/s"
        if (left, right) != self._status_key:
            self._status_key = (left, right)
            self.canvas.itemconfigure(self.status_item, text=left,
                                      fill=AMBER if self.paused else MUTED)
            self.canvas.itemconfigure(self.fps_item, text=right)

    def on_close(self):
        self.stop_reader()
        try:
            self.root.destroy()
        except Exception:
            pass


def main():
    parser = argparse.ArgumentParser(
        description="Prueba gráfica en tiempo real del G5 Pro en Modo Switch vía Wii Debug Server")
    parser.add_argument("--host", default="192.168.1.109",
                        help="IP del servidor Wii (default: 192.168.1.109)")
    parser.add_argument("--port", type=int, default=7331,
                        help="Puerto del servidor Wii (default: 7331)")
    parser.add_argument("--demo", action="store_true",
                        help="usar datos simulados sin servidor ni mando")
    parser.add_argument("--verbose", action="store_true",
                        help="registrar todos los subcomandos y reportes")
    args = parser.parse_args()

    try:
        root = tk.Tk()
    except tk.TclError as exc:
        print(f"No se pudo iniciar la interfaz gráfica: {exc}")
        raise SystemExit(1)
    app = App(root, args.host, demo=args.demo, verbose=args.verbose)
    root.protocol("WM_DELETE_WINDOW", app.on_close)
    root.mainloop()


if __name__ == "__main__":
    main()