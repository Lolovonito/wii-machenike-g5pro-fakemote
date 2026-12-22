import math
import queue
import random
import struct
import threading
import time

VID = 0x057E
PID = 0x2009

GYRO_SCALE = 0.06103
ACCEL_SCALE = 0.000244

REPORT_SUBCMD = 0x21
REPORT_FULL = 0x30
REPORT_SIMPLE = 0x3F

NEUTRAL_RUMBLE = bytes([0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40])

INIT_SEQUENCE = (
    (0x03, b"\x30"),
    (0x41, bytes([0x03, 0x00, 0x01, 0x01])),
    (0x40, b"\x01"),
    (0x48, b"\x01"),
    (0x30, b"\x01"),
)

SUBCOMMAND_NAMES = {
    0x02: "info del dispositivo",
    0x03: "modo de reporte",
    0x30: "LED de jugador",
    0x40: "activar IMU",
    0x41: "sensibilidad del IMU",
    0x43: "lectura SPI",
    0x48: "vibración",
}

BUTTON_BITS = (
    ("Y", 3, 0x01),
    ("X", 3, 0x02),
    ("B", 3, 0x04),
    ("A", 3, 0x08),
    ("R", 3, 0x40),
    ("ZR", 3, 0x80),
    ("Minus", 4, 0x01),
    ("Plus", 4, 0x02),
    ("RStick", 4, 0x04),
    ("LStick", 4, 0x08),
    ("Home", 4, 0x10),
    ("Capture", 4, 0x20),
    ("Down", 5, 0x01),
    ("Up", 5, 0x02),
    ("Right", 5, 0x04),
    ("Left", 5, 0x08),
    ("L", 5, 0x40),
    ("ZL", 5, 0x80),
)

BUTTON_NAMES = tuple(name for name, _, _ in BUTTON_BITS)


def build_subcommand(counter, subcmd, args=b""):
    pkt = bytearray(49)
    pkt[0] = 0x01
    pkt[1] = counter & 0x0F
    pkt[2:10] = NEUTRAL_RUMBLE
    pkt[10] = subcmd
    pkt[11:11 + len(args)] = args
    return bytes(pkt)


def parse_standard_report(data):
    if data is None or len(data) < 13:
        return None
    rid = data[0]
    if rid not in (0x21, 0x30, 0x31, 0x32, 0x33):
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
    out = {
        "id": rid,
        "timer": data[1],
        "battery": batt,
        "battery_level": min((batt & 0xF0) >> 4, 8),
        "charging": bool(batt & 0x10),
        "buttons": buttons,
        "sticks": sticks,
        "vibrator": data[12],
        "raw_samples": (),
        "samples": (),
    }
    if rid == REPORT_SUBCMD and len(data) >= 49:
        out["ack"] = {
            "ack": bool(data[13] & 0x80),
            "type": data[13] & 0x7F,
            "subcmd": data[14],
            "data": bytes(data[15:49]),
        }
    if rid in (0x30, 0x31, 0x32, 0x33) and len(data) >= 49:
        raw = []
        samples = []
        for i in range(3):
            ax, ay, az, gx, gy, gz = struct.unpack_from("<6h", data, 13 + i * 12)
            raw.append((ax, ay, az, gx, gy, gz))
            samples.append((
                ax * ACCEL_SCALE,
                ay * ACCEL_SCALE,
                az * ACCEL_SCALE,
                gx * GYRO_SCALE,
                gy * GYRO_SCALE,
                gz * GYRO_SCALE,
            ))
        out["raw_samples"] = tuple(raw)
        out["samples"] = tuple(samples)
    return out


def parse_simple_report(data):
    if data is None or len(data) < 12 or data[0] != REPORT_SIMPLE:
        return None
    b1, b2 = data[1], data[2]
    buttons = {name: False for name in BUTTON_NAMES}
    for name, mask in (("Down", 0x01), ("Right", 0x02), ("Left", 0x04), ("Up", 0x08)):
        buttons[name] = bool(b1 & mask)
    for name, mask in (
        ("Minus", 0x01),
        ("Plus", 0x02),
        ("LStick", 0x04),
        ("RStick", 0x08),
        ("Home", 0x10),
        ("Capture", 0x20),
    ):
        buttons[name] = bool(b2 & mask)
    if b2 & 0x40:
        buttons["L"] = True
        buttons["R"] = True
    if b2 & 0x80:
        buttons["ZL"] = True
        buttons["ZR"] = True
    sticks = {
        "lx": int.from_bytes(data[4:6], "little") >> 4,
        "ly": int.from_bytes(data[6:8], "little") >> 4,
        "rx": int.from_bytes(data[8:10], "little") >> 4,
        "ry": int.from_bytes(data[10:12], "little") >> 4,
    }
    return {
        "id": REPORT_SIMPLE,
        "buttons": buttons,
        "sticks": sticks,
        "hat": data[3],
    }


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


def quat_angle_deg(a, b):
    rel = quat_mul(quat_conj(a), b)
    w = min(1.0, abs(rel[0]))
    return math.degrees(2.0 * math.acos(w))


def quat_from_euler(roll, pitch, yaw):
    cr, sr = math.cos(roll / 2.0), math.sin(roll / 2.0)
    cp, sp = math.cos(pitch / 2.0), math.sin(pitch / 2.0)
    cy, sy = math.cos(yaw / 2.0), math.sin(yaw / 2.0)
    return (
        cr * cp * cy + sr * sp * sy,
        sr * cp * cy - cr * sp * sy,
        cr * sp * cy + sr * cp * sy,
        cr * cp * sy - sr * sp * cy,
    )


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
                if self.integral[i] > lim:
                    self.integral[i] = lim
                elif self.integral[i] < -lim:
                    self.integral[i] = -lim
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
        r00, r10, r20 = r[0][0], r[1][0], r[2][0]
        r21, r22 = r[2][1], r[2][2]
        roll = math.degrees(math.atan2(r21, r22))
        pitch = math.degrees(math.asin(max(-1.0, min(1.0, -r20))))
        yaw = math.degrees(math.atan2(r10, r00))
        return roll, pitch, yaw


DEMO_BUTTON_CYCLE = 8.0
DEMO_BUTTON_EVENTS = (
    (0.20, 0.80, ("A",)),
    (0.90, 1.50, ("B",)),
    (1.60, 2.20, ("X",)),
    (2.30, 2.90, ("Y",)),
    (3.00, 3.60, ("R", "ZR")),
    (3.70, 4.30, ("L", "ZL")),
    (4.40, 4.90, ("Up",)),
    (4.90, 5.40, ("Right",)),
    (5.40, 5.90, ("Down",)),
    (5.90, 6.40, ("Left",)),
    (6.50, 6.95, ("Plus",)),
    (7.00, 7.35, ("Minus",)),
    (7.40, 7.65, ("Home",)),
    (7.65, 7.90, ("Capture",)),
    (0.00, 0.20, ("LStick",)),
    (2.90, 3.00, ("RStick",)),
)


class DemoSource:
    def __init__(self, seed=7):
        self.rng = random.Random(seed)
        self.t = 0.0
        self.q = [1.0, 0.0, 0.0, 0.0]
        self.timer = 0
        self.report_dt = 1.0 / 160.0

    def _omega(self, t):
        wx = 1.60 * math.sin(0.7 * t) + 0.50 * math.sin(1.9 * t + 0.4)
        wy = 1.20 * math.sin(0.9 * t + 1.0) + 0.40 * math.sin(2.3 * t)
        wz = 1.50 * math.sin(0.5 * t) + 0.50 * math.sin(1.3 * t + 2.0)
        return wx, wy, wz

    def _integrate_true(self, omega, dt):
        wx, wy, wz = omega
        qw, qx, qy, qz = self.q
        h = 0.5 * dt
        nw = qw + h * (-qx * wx - qy * wy - qz * wz)
        nx = qx + h * (qw * wx + qy * wz - qz * wy)
        ny = qy + h * (qw * wy - qx * wz + qz * wx)
        nz = qz + h * (qw * wz + qx * wy - qy * wx)
        n = math.sqrt(nw * nw + nx * nx + ny * ny + nz * nz)
        self.q = [nw / n, nx / n, ny / n, nz / n]

    def step(self, report_dt=None):
        rdt = report_dt if report_dt else self.report_dt
        sdt = rdt / 3.0
        samples = []
        raw = []
        gauss = self.rng.gauss
        for _ in range(3):
            self.t += sdt
            omega = self._omega(self.t)
            self._integrate_true(omega, sdt)
            w, x, y, z = self.q
            gx_b = 2.0 * (x * z - w * y)
            gy_b = 2.0 * (w * x + y * z)
            gz_b = w * w - x * x - y * y + z * z
            ax = gx_b + gauss(0.0, 0.015)
            ay = gy_b + gauss(0.0, 0.015)
            az = gz_b + gauss(0.0, 0.015)
            wx = math.degrees(omega[0]) + gauss(0.0, 0.6)
            wy = math.degrees(omega[1]) + gauss(0.0, 0.6)
            wz = math.degrees(omega[2]) + gauss(0.0, 0.6)
            raw.append((
                int(round(ax / ACCEL_SCALE)),
                int(round(ay / ACCEL_SCALE)),
                int(round(az / ACCEL_SCALE)),
                int(round(wx / GYRO_SCALE)),
                int(round(wy / GYRO_SCALE)),
                int(round(wz / GYRO_SCALE)),
            ))
            samples.append((ax, ay, az, wx, wy, wz))
        self.timer = (self.timer + 1) & 0xFF
        phase = self.t % DEMO_BUTTON_CYCLE
        buttons = {name: False for name in BUTTON_NAMES}
        for start, end, names in DEMO_BUTTON_EVENTS:
            if start <= phase < end:
                for name in names:
                    buttons[name] = True
        t = self.t
        sticks = {
            "lx": max(0, min(4095, int(round(2048 + 1500 * math.sin(0.9 * t))))),
            "ly": max(0, min(4095, int(round(2048 + 1500 * math.sin(1.3 * t + 0.7))))),
            "rx": max(0, min(4095, int(round(2048 + 1400 * math.sin(1.1 * t + 2.0))))),
            "ry": max(0, min(4095, int(round(2048 + 1400 * math.sin(0.8 * t + 1.0))))),
        }
        return {
            "id": REPORT_FULL,
            "timer": self.timer,
            "battery": 0x61,
            "battery_level": 6,
            "charging": False,
            "buttons": buttons,
            "sticks": sticks,
            "vibrator": 0,
            "raw_samples": tuple(raw),
            "samples": tuple(samples),
        }


class DeviceReader(threading.Thread):
    def __init__(self, events, verbose=False, poll_interval=0.05):
        super().__init__(daemon=True, name="DeviceReader")
        self.events = events
        self.verbose = verbose
        self.poll_interval = poll_interval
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

    @staticmethod
    def _find_device(hid):
        try:
            devs = hid.enumerate(VID, PID)
        except Exception:
            return None
        if not devs:
            return None
        for d in devs:
            if d.get("usage_page") == 0x0001 and d.get("usage") == 0x0005:
                return d
        for d in devs:
            if d.get("interface_number", 0) == 0:
                return d
        return devs[0]

    def run(self):
        try:
            import hid
        except Exception as exc:
            self._status("error", f"Falta el paquete hidapi: {exc}")
            return
        while not self.stop_event.is_set():
            info = self._find_device(hid)
            if info is None:
                self._status("searching", None)
                if self._wait(1.0):
                    break
                continue
            try:
                dev = hid.device()
                dev.open_path(info["path"])
            except Exception as exc:
                self._status("disconnected", f"No se pudo abrir el mando: {exc}")
                if self._wait(1.5):
                    break
                continue
            self.reconnect_event.clear()
            self._status("connected", {
                "product": info.get("product_string") or "Wireless Gamepad",
                "serial": info.get("serial_number") or "",
            })
            reconnect_requested = False
            try:
                self._handshake(dev)
                reconnect_requested = self._read_loop(dev)
            except Exception as exc:
                if not self.stop_event.is_set():
                    self._log("error", f"Error de comunicación: {exc}")
            finally:
                try:
                    dev.close()
                except Exception:
                    pass
            if self.stop_event.is_set():
                break
            if reconnect_requested:
                self._last_status = None
                continue
            self._status("disconnected", "Mando desconectado")
            if self._wait(1.0):
                break
        self.events.put(("status", "stopped", None))

    def _handshake(self, dev):
        counter = 0
        for subcmd, args in INIT_SEQUENCE:
            pkt = build_subcommand(counter, subcmd, args)
            counter += 1
            n = dev.write(pkt)
            if self.verbose:
                self._log("info", f"→ subcmd 0x{subcmd:02X} {args.hex(' ')} ({n} bytes)")
            time.sleep(0.05)
        self._log("info", "Handshake enviado: modo full, IMU ±2000 dps / ±8 g")

    def _read_loop(self, dev):
        last_data = time.monotonic()
        timeout_ms = int(self.poll_interval * 1000)
        while not self.stop_event.is_set():
            if self.reconnect_event.is_set():
                self.reconnect_event.clear()
                self._log("info", "Reconectando con el mando…")
                return True
            try:
                data = dev.read(64, timeout_ms)
            except Exception as exc:
                if self.stop_event.is_set():
                    return False
                self._log("error", f"Lectura fallida: {exc}")
                return False
            now = time.monotonic()
            if data:
                last_data = now
                rid = data[0]
                if rid == REPORT_SUBCMD and len(data) >= 15:
                    ack = bool(data[13] & 0x80)
                    sub = data[14]
                    name = SUBCOMMAND_NAMES.get(sub, "subcomando")
                    self._log("ok" if ack else "warn", f"{'ACK' if ack else 'NACK'} 0x{sub:02X} · {name}")
                elif rid in (REPORT_FULL, 0x31, 0x32, 0x33, REPORT_SIMPLE):
                    self.events.put(("report", bytes(data), now))
                elif self.verbose:
                    self._log("info", f"Reporte 0x{rid:02X} ({len(data)} bytes)")
            elif now - last_data > 3.0:
                self._log("warn", "Sin datos del mando durante 3 s; reintentando")
                return False
        return False


def selftest(verbose=True):
    try:
        import sys
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    except Exception:
        pass
    results = []

    def check(name, cond, detail=""):
        ok = bool(cond)
        results.append((name, ok, detail))
        if verbose:
            line = ("  OK   " if ok else "  FAIL ") + name
            if detail:
                line += " · " + detail
            print(line)
        return ok

    def close(a, b, tol):
        return abs(a - b) <= tol

    raw = bytearray(49)
    raw[0] = 0x30
    raw[1] = 0x7F
    raw[2] = 0x71
    raw[3] = 0x0D
    raw[4] = 0x12
    raw[5] = 0x84
    raw[6:12] = bytes([0x00, 0x08, 0x00, 0xFF, 0x0F, 0x00])
    samples_raw = (
        (4096, 0, -8192, 16384, -8192, 4096),
        (0, 4096, 0, -32768, 0, 0),
        (-4096, 0, 4096, 0, 0, -16384),
    )
    for i, vals in enumerate(samples_raw):
        struct.pack_into("<6h", raw, 13 + i * 12, *vals)
    p = parse_standard_report(bytes(raw))
    check("parse 0x30 devuelve datos", p is not None and p["id"] == 0x30)
    check("timer", p["timer"] == 0x7F)
    check("batería nivel 7 y cargando", p["battery_level"] == 7 and p["charging"] is True,
          f"nivel={p['battery_level']} carga={p['charging']}")
    check("botones pulsados", all(p["buttons"][n] for n in ("A", "B", "Y", "Plus", "Home", "ZL", "Right")))
    check("botones sueltos", not any(p["buttons"][n] for n in ("X", "L", "ZR", "Down", "Up", "Left", "Capture")))
    check("sticks decodificados", p["sticks"] == {"lx": 2048, "ly": 0, "rx": 4095, "ry": 0}, str(p["sticks"]))
    check("3 muestras IMU", len(p["samples"]) == 3)
    s0 = p["samples"][0]
    check("escala accel/gyro",
          close(s0[0], 0.999424, 1e-4) and close(s0[2], -1.998848, 1e-4)
          and close(s0[3], 999.91552, 1e-3) and close(s0[5], 249.97888, 1e-3), str(s0))
    check("muestra 2 gyro X saturado", close(p["samples"][1][3], -32768 * GYRO_SCALE, 0.01), str(p["samples"][1][3]))

    raw21 = bytearray(49)
    raw21[0] = 0x21
    raw21[13] = 0x80
    raw21[14] = 0x40
    p21 = parse_standard_report(bytes(raw21))
    check("ACK 0x21 simple", p21["ack"]["ack"] is True and p21["ack"]["subcmd"] == 0x40 and p21["ack"]["type"] == 0)
    raw21[13] = 0x00
    raw21[14] = 0x03
    p21 = parse_standard_report(bytes(raw21))
    check("NACK 0x21", p21["ack"]["ack"] is False and p21["ack"]["subcmd"] == 0x03)

    simple = bytes([0x3F, 0x09, 0x52, 0x00, 0x00, 0x80, 0x00, 0x80, 0xFF, 0x7F, 0x00, 0x00])
    ps = parse_simple_report(simple)
    check("parse 0x3F", ps is not None and ps["buttons"]["Down"] and ps["buttons"]["Up"]
          and ps["buttons"]["Plus"] and ps["buttons"]["Home"]
          and ps["buttons"]["L"] and ps["buttons"]["R"] and not ps["buttons"]["A"])
    check("sticks 0x3F", ps["sticks"] == {"lx": 2048, "ly": 2048, "rx": 2047, "ry": 0}, str(ps["sticks"]))

    pkt = build_subcommand(0x1B, 0x40, b"\x01")
    check("build_subcommand", len(pkt) == 49 and pkt[0] == 0x01 and pkt[1] == 0x0B
          and pkt[2:10] == NEUTRAL_RUMBLE and pkt[10] == 0x40 and pkt[11] == 0x01 and pkt[12] == 0)

    dt = 1.0 / 480.0
    orient = Orientation()
    for _ in range(960):
        orient.update(0.0, 0.0, 90.0, 0.0, 0.0, 0.0, dt)
    roll, pitch, yaw = orient.euler_deg()
    check("integración yaw 90 °/s × 2 s ≈ 180°", close(abs(yaw), 180.0, 0.5), f"yaw={yaw:.2f} roll={roll:.2f} pitch={pitch:.2f}")

    orient.reset()
    ang = math.radians(30.0)
    ax, ay, az = -math.sin(ang), 0.0, math.cos(ang)
    for _ in range(int(4.0 / dt)):
        orient.update(0.0, 0.0, 0.0, ax, ay, az, dt)
    vx, vy, vz = orient.gravity_body()
    roll, pitch, yaw = orient.euler_deg()
    check("corrección con acelerómetro converge a 30°",
          close(vx, ax, 0.02) and close(vz, az, 0.02) and close(pitch, 30.0, 1.5),
          f"v=({vx:.3f},{vy:.3f},{vz:.3f}) pitch={pitch:.2f}")

    orient.reset()
    q_yaw = quat_from_euler(0.0, 0.0, math.radians(120.0))
    for _ in range(int(1.0 / dt)):
        orient.update(0.0, 0.0, 120.0, 0.0, 0.0, 1.0, dt)
    check("yaw puro con gravedad en Z", quat_angle_deg(orient.q, q_yaw) < 1.0,
          f"error={quat_angle_deg(orient.q, q_yaw):.2f}°")

    demo = DemoSource()
    filt = Orientation()
    rdt = 1.0 / 160.0
    sdt = rdt / 3.0
    max_err = 0.0
    for _ in range(int(6.0 / rdt)):
        rep = demo.step(rdt)
        for (ax, ay, az, gx, gy, gz) in rep["samples"]:
            filt.update(gx, gy, gz, ax, ay, az, sdt)
        err = quat_angle_deg(demo.q, filt.q)
        if err > max_err:
            max_err = err
    check("filtro sigue la orientación simulada (6 s)", max_err < 5.0, f"error máx={max_err:.2f}°")

    demo = DemoSource()
    rep = demo.step(rdt)
    nonzero = any(any(v != 0 for v in s) for s in rep["raw_samples"])
    check("demo genera IMU distinto de cero", nonzero and len(rep["samples"]) == 3)
    buttons_seen = set()
    for _ in range(int(DEMO_BUTTON_CYCLE / rdt)):
        r = demo.step(rdt)
        for k, v in r["buttons"].items():
            if v:
                buttons_seen.add(k)
    check("demo recorre botones", {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "Up", "Down", "Left", "Right"} <= buttons_seen,
          f"{len(buttons_seen)} botones")

    failed = [name for name, ok, _ in results if not ok]
    if verbose:
        print(f"\n{len(results) - len(failed)}/{len(results)} pruebas OK")
        if failed:
            print("Fallaron: " + ", ".join(failed))
    return not failed


if __name__ == "__main__":
    raise SystemExit(0 if selftest() else 1)
