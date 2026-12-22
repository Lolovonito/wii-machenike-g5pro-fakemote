import math
import sys
from collections import deque

from gyro_core import BUTTON_NAMES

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


def hex_to_rgb(color):
    color = color.lstrip("#")
    return int(color[0:2], 16), int(color[2:4], 16), int(color[4:6], 16)


def rgb_to_hex(rgb):
    return "#%02x%02x%02x" % tuple(max(0, min(255, int(round(c)))) for c in rgb)


def shade(color, factor):
    r, g, b = hex_to_rgb(color)
    return rgb_to_hex((r * factor, g * factor, b * factor))


def round_rect_points(x1, y1, x2, y2, r):
    r = max(0.0, min(r, (x2 - x1) / 2.0, (y2 - y1) / 2.0))
    return [
        x1 + r, y1, x2 - r, y1, x2, y1, x2, y1 + r,
        x2, y2 - r, x2, y2, x2 - r, y2, x1 + r, y2,
        x1, y2, x1, y2 - r, x1, y1 + r, x1, y1,
    ]


def round_rect(canvas, x1, y1, x2, y2, r, **kw):
    return canvas.create_polygon(round_rect_points(x1, y1, x2, y2, r), smooth=True, splinesteps=18, **kw)


def nice_ceil(v, minimum=30.0):
    v = max(v, minimum)
    exp = math.floor(math.log10(v))
    base = 10.0 ** exp
    for m in (1.0, 2.0, 5.0, 10.0):
        if v <= m * base * (1.0 + 1e-9):
            return m * base
    return 10.0 * base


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
        round_rect(c, self.x, self.y, self.x + self.w, self.y + self.h, 12, fill=PANEL, outline=BORDER, width=1)
        c.create_text(self.x + 16, self.y + 20, text=title, anchor="w", font=F_GRAPH_TITLE, fill=self.color)
        self.val_item = c.create_text(self.x + self.w - 18, self.y + 20, text="—", anchor="e", font=F_GRAPH_VAL, fill=self.color)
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
            self.tick_items.append(c.create_text(self.px0 - 10, yy, text="", anchor="e", font=F_TICK, fill=DIM))
        for frac, label, anchor in ((0.0, "-6 s", "w"), (2.0 / 6.0, "-4 s", "center"), (4.0 / 6.0, "-2 s", "center"), (1.0, "ahora", "e")):
            xx = self.px0 + (self.px1 - self.px0) * frac
            c.create_text(xx, self.py1 + 12, text=label, anchor=anchor, font=F_TINY, fill=DIM)
        self.fill_item = c.create_polygon(0, 0, 0, 0, 0, 0, fill=self.dim, outline="", state="hidden")
        self.line_item = c.create_line(0, 0, 0, 0, fill=self.color, width=2.2, capstyle="round", joinstyle="round", state="hidden")
        self.dot_item = c.create_oval(0, 0, 0, 0, fill=self.color, outline="", state="hidden")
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
            if py < self.py0 - 3:
                py = self.py0 - 3
            elif py > self.py1 + 3:
                py = self.py1 + 3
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


class CubeView:
    def __init__(self, canvas, x, y, w, h):
        self.c = canvas
        self.cx = x + w / 2.0
        self.cy = y + 140.0
        self.scale = 45.0
        self.cam = 5.0
        self.face_items = {}
        for name, a, b, cc, d, n, base in FACE_DEFS:
            item = canvas.create_polygon(0, 0, 0, 0, 0, 0, 0, 0, fill=base, outline="#0b0f14", width=1.5, joinstyle="round")
            self.face_items[name] = item
        self.axis_items = []
        for label, vec, color in AXES:
            line = canvas.create_line(0, 0, 0, 0, fill=color, width=2.6, capstyle="round")
            dot = canvas.create_oval(0, 0, 0, 0, fill=color, outline="")
            txt = canvas.create_text(0, 0, text=label, font=F_CUBE_LBL, fill=color)
            self.axis_items.append((label, vec, line, dot, txt))
        self.readout_items = []
        for i, (label, color) in enumerate((("ROLL", X_COLOR), ("PITCH", Y_COLOR), ("YAW", Z_COLOR))):
            col_x = x + w * (0.2 + 0.3 * i)
            canvas.create_text(col_x, y + h - 58, text=label, font=F_TINY, fill=MUTED, anchor="center")
            item = canvas.create_text(col_x, y + h - 38, text="—", font=F_READOUT, fill=color, anchor="center")
            self.readout_items.append(item)
        canvas.create_text(x + w / 2.0, y + h - 14, text="Yaw deriva sin magnetómetro", font=F_TINY, fill=DIM, anchor="center")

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

    def _round_btn(self, name, cx, cy, w, h, r, label=None, font=F_CTRL_BTN):
        x, y = self._pt(cx, cy)
        shape = round_rect(self.c, x - w / 2.0, y - h / 2.0, x + w / 2.0, y + h / 2.0, r,
                           fill="#1b2532", outline="#36455a", width=1.5)
        txt = None
        if label:
            txt = self.c.create_text(x, y, text=label, font=font, fill="#cfd8e3", anchor="center")
        self.items[name] = {"shape": shape, "text": txt, "icon": None, "pressed": False}
        return shape, txt

    def _build(self):
        c = self.c
        sil = [
            (-96, -74), (96, -74), (128, -64), (140, -34), (138, 10), (132, 50), (118, 74),
            (98, 82), (80, 72), (68, 42), (50, 26), (0, 30), (-50, 26), (-68, 42), (-80, 72),
            (-98, 82), (-118, 74), (-132, 50), (-138, 10), (-140, -34), (-128, -64),
        ]
        pts = []
        for px, py in sil:
            pts.extend(self._pt(px, py))
        c.create_polygon(pts, smooth=True, splinesteps=24, fill="#141c26", outline="#2c3948", width=2)

        self._round_btn("ZL", -91, -86, 66, 14, 5, "ZL", F_CTRL_TINY)
        self._round_btn("ZR", 91, -86, 66, 14, 5, "ZR", F_CTRL_TINY)
        self._round_btn("L", -90, -72, 56, 12, 5, "L", F_CTRL_TINY)
        self._round_btn("R", 90, -72, 56, 12, 5, "R", F_CTRL_TINY)

        for name, sx, sy in (("LStick", -88, -18), ("RStick", 44, 30)):
            x, y = self._pt(sx, sy)
            base = c.create_oval(x - 23, y - 23, x + 23, y + 23, fill="#10161e", outline="#36455a", width=2)
            self.items[name] = {"shape": base, "text": None, "icon": None, "pressed": False}
        lx, ly = self._pt(-88, -18)
        self.knob_l = c.create_oval(lx - 14, ly - 14, lx + 14, ly + 14, fill="#263345", outline="#4a5d75", width=1.5)
        rx, ry = self._pt(44, 30)
        self.knob_r = c.create_oval(rx - 14, ry - 14, rx + 14, ry + 14, fill="#263345", outline="#4a5d75", width=1.5)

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
        self.items["Capture"]["icon"] = c.create_oval(ix - 3, iy - 3, ix + 3, iy + 3, outline="#cfd8e3", width=1.5)
        self._round_btn("Home", 20, 8, 21, 21, 10)
        ix, iy = self._pt(20, 8)
        self.items["Home"]["icon"] = c.create_oval(ix - 4, iy - 4, ix + 4, iy + 4, outline="#cfd8e3", width=1.5)

        chip_x, chip_y = self._pt(0, -20)
        round_rect(c, chip_x - 24, chip_y - 12, chip_x + 24, chip_y + 12, 6, fill="#0e141c", outline="#2c3948", width=1.5)
        self.led = c.create_oval(chip_x - 17, chip_y - 4, chip_x - 9, chip_y + 4, fill="#3a4757", outline="")
        c.create_text(chip_x + 7, chip_y, text="IMU", font=F_CTRL_TINY, fill=MUTED, anchor="center")

        self.readout = c.create_text(self.cx, self.y + self.h - 14, text="L 2048,2048  ·  R 2048,2048", font=F_MONO, fill=DIM, anchor="center")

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
                c.itemconfigure(item["shape"], fill=fill, outline=outline, width=width)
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
                c.coords(knob, x + dx - 14, y + dy - 14, x + dx + 14, y + dy + 14)
            c.itemconfigure(self.readout, text=f"L {sticks['lx']:04d},{sticks['ly']:04d}  ·  R {sticks['rx']:04d},{sticks['ry']:04d}")
        if led_color != self._led_key:
            self._led_key = led_color
            c.itemconfigure(self.led, fill=led_color)
