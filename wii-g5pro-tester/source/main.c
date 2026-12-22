#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include <gccore.h>
#include <wiiuse/wpad.h>
#include <ogc/ios.h>
#include <ogc/lwp_watchdog.h>

#include "pad.h"
#include "gfx.h"
#include "imu.h"

/* Paleta (0xRRGGBBAA) */
#define C_BG          GFX_RGB(11, 15, 20)
#define C_HEADER      GFX_RGB(14, 20, 28)
#define C_PANEL       GFX_RGB(18, 24, 32)
#define C_BODY        GFX_RGB(22, 29, 39)
#define C_BORDER      GFX_RGB(35, 44, 56)
#define C_GRID        GFX_RGB(27, 36, 48)
#define C_ZERO        GFX_RGB(45, 58, 75)
#define C_TEXT        GFX_RGB(230, 237, 243)
#define C_MUTED       GFX_RGB(125, 139, 156)
#define C_DIM         GFX_RGB(86, 101, 122)
#define C_X           GFX_RGB(255, 107, 107)
#define C_Y           GFX_RGB(69, 212, 131)
#define C_Z           GFX_RGB(90, 167, 255)
#define C_AMBER       GFX_RGB(255, 176, 32)
#define C_ACTIVE_OUT  GFX_RGB(255, 224, 163)
#define C_GREEN       GFX_RGB(63, 185, 80)
#define C_RED         GFX_RGB(248, 81, 73)
#define C_PURPLE      GFX_RGB(181, 140, 255)
#define C_BTN_FILL    GFX_RGB(26, 35, 48)
#define C_BTN_OUT     GFX_RGB(51, 65, 79)
#define C_ACTIVE_TEXT GFX_RGB(16, 21, 28)

#define GRAPH_N 300
#define GRAPH_WINDOW 6.0f

typedef struct {
    float t;
    float g[3];
} gyro_sample_t;

static pad_state_t *g_pad;
static imu_orient_t g_orient;
static gyro_sample_t g_graph[GRAPH_N];
static int g_graph_head = 0;
static int g_graph_count = 0;
static float g_gyro_scale = 100.0f;
static float g_gyro_view[3];
static float g_bias[3];

static u32 g_last_report_count = 0;
static double g_last_report_time = 0.0;
static pad_kind_t g_last_kind = PAD_KIND_NONE;
static float g_fps = 0.0f;
static double g_fps_t0 = 0.0;
static u32 g_fps_n = 0;

static int g_page = 0;
static int g_calib_active = 0;
static float g_calib_t = 0.0f;
static double g_calib_sum[3];
static int g_calib_n = 0;

static double now_sec(void)
{
    return (double)gettime() / (double)PPC_TIMER_CLOCK;
}

static inline float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void fmt_f1(char *out, size_t n, float v, int force_sign)
{
    int neg = (v < 0.0f);
    float a = neg ? -v : v;
    int q = (int)(a * 10.0f + 0.5f);
    snprintf(out, n, "%s%d.%d", neg ? "-" : (force_sign ? "+" : ""), q / 10, q % 10);
}

static void fmt_f2(char *out, size_t n, float v, int force_sign)
{
    int neg = (v < 0.0f);
    float a = neg ? -v : v;
    int q = (int)(a * 100.0f + 0.5f);
    snprintf(out, n, "%s%d.%02d", neg ? "-" : (force_sign ? "+" : ""), q / 100, q % 100);
}

static void fmt_f3(char *out, size_t n, float v)
{
    int neg = (v < 0.0f);
    float a = neg ? -v : v;
    int q = (int)(a * 1000.0f + 0.5f);
    snprintf(out, n, "%s%d.%03d", neg ? "-" : "", q / 1000, q % 1000);
}

static float nice_ceil(float v)
{
    float base = 1.0f;
    if (v < 30.0f)
        v = 30.0f;
    while (base * 10.0f <= v)
        base *= 10.0f;
    if (v <= base)
        return base;
    if (v <= 2.0f * base)
        return 2.0f * base;
    if (v <= 5.0f * base)
        return 5.0f * base;
    return 10.0f * base;
}

static void clear_graph(void)
{
    g_graph_head = 0;
    g_graph_count = 0;
    g_gyro_view[0] = g_gyro_view[1] = g_gyro_view[2] = 0.0f;
    g_gyro_scale = 100.0f;
}

static void push_graph(double now, const float g[3])
{
    gyro_sample_t *s = &g_graph[g_graph_head];
    s->t = (float)now;
    s->g[0] = g[0];
    s->g[1] = g[1];
    s->g[2] = g[2];
    g_graph_head = (g_graph_head + 1) % GRAPH_N;
    if (g_graph_count < GRAPH_N)
        g_graph_count++;
}

static void start_calibration(void)
{
    pad_state_t *p = pad_get();
    if (!p->connected || p->kind != PAD_KIND_SWITCH) {
        pad_log("Calibrar: conecta el G5 Pro en Modo Switch");
        return;
    }
    if (!p->has_imu) {
        pad_log("Calibrar: aun no llegan reportes 0x30");
        return;
    }
    g_calib_active = 1;
    g_calib_t = 1.5f;
    g_calib_sum[0] = g_calib_sum[1] = g_calib_sum[2] = 0.0;
    g_calib_n = 0;
    pad_log("Calibrando: mando quieto 1.5 s");
}

static void finish_calibration(void)
{
    g_calib_active = 0;
    if (g_calib_n < 30) {
        pad_log("Calibracion cancelada: %d muestras", g_calib_n);
        return;
    }
    {
        int i;
        char b0[16], b1[16], b2[16];
        for (i = 0; i < 3; i++) {
            g_bias[i] = (float)(g_calib_sum[i] / (double)g_calib_n);
            g_pad->gyro_bias[i] = g_bias[i];
        }
        fmt_f2(b0, sizeof(b0), g_bias[0], 1);
        fmt_f2(b1, sizeof(b1), g_bias[1], 1);
        fmt_f2(b2, sizeof(b2), g_bias[2], 1);
        imu_orient_reset(&g_orient);
        pad_log("Calibracion lista: sesgo %s %s %s dps", b0, b1, b2);
    }
}

static void reset_view(void)
{
    imu_orient_reset(&g_orient);
    clear_graph();
    pad_log("Vista reiniciada");
}

static void update_state(void)
{
    pad_state_t *p = g_pad;
    double now = now_sec();
    int i;

    /* FPS de la interfaz */
    if (g_fps_t0 == 0.0)
        g_fps_t0 = now;
    g_fps_n++;
    if (now - g_fps_t0 >= 0.5) {
        g_fps = (float)((double)g_fps_n / (now - g_fps_t0));
        g_fps_t0 = now;
        g_fps_n = 0;
    }

    if (p->kind != g_last_kind) {
        g_last_kind = p->kind;
        g_last_report_count = p->report_count;
        g_last_report_time = now;
        imu_orient_reset(&g_orient);
        g_calib_active = 0;
        clear_graph();
        g_bias[0] = g_bias[1] = g_bias[2] = 0.0f;
        p->gyro_bias[0] = p->gyro_bias[1] = p->gyro_bias[2] = 0.0f;
    }

    if (p->report_count == g_last_report_count)
        return;

    {
        double dt_rep = (g_last_report_time > 0.0) ? (now - g_last_report_time) : (1.0 / 160.0);
        g_last_report_count = p->report_count;
        g_last_report_time = now;

        if (p->kind == PAD_KIND_SWITCH && p->samples_count == 3) {
            float dt_sample = (float)(dt_rep / 3.0);
            if (dt_sample < 0.0005f) dt_sample = 0.0005f;
            if (dt_sample > 0.02f) dt_sample = 0.02f;

            if (g_calib_active) {
                for (i = 0; i < 3; i++) {
                    g_calib_sum[0] += p->samples[i][3];
                    g_calib_sum[1] += p->samples[i][4];
                    g_calib_sum[2] += p->samples[i][5];
                    g_calib_n++;
                }
                g_calib_t -= (float)dt_rep;
                if (g_calib_t <= 0.0f)
                    finish_calibration();
            }

            for (i = 0; i < 3; i++) {
                imu_orient_update(&g_orient,
                                  p->samples[i][3] - g_bias[0],
                                  p->samples[i][4] - g_bias[1],
                                  p->samples[i][5] - g_bias[2],
                                  p->samples[i][0],
                                  p->samples[i][1],
                                  p->samples[i][2],
                                  dt_sample);
            }

            g_gyro_view[0] = p->gyro[0] - g_bias[0];
            g_gyro_view[1] = p->gyro[1] - g_bias[1];
            g_gyro_view[2] = p->gyro[2] - g_bias[2];
            push_graph(now, g_gyro_view);
        }
    }
}

/* ---------- Helpers de dibujo ---------- */

static void draw_panel(float x, float y, float w, float h, const char *title)
{
    gfx_rect(x, y, w, h, C_PANEL);
    gfx_rect_line(x, y, w, h, 1.0f, C_BORDER);
    if (title)
        gfx_text((int)x + 10, (int)y + 6, 13, C_MUTED, title);
}

static void draw_pill(float x, float y, float w, float h, const char *text,
                      int active, int size)
{
    u32 fill = active ? C_AMBER : C_BTN_FILL;
    u32 border = active ? C_ACTIVE_OUT : C_BTN_OUT;
    u32 fg = active ? C_ACTIVE_TEXT : C_MUTED;
    int tw = gfx_text_width(text, size);
    int tx = (int)(x + (w - (float)tw) * 0.5f);
    int ty = (int)(y + (h - (float)size) * 0.5f) - 1;

    gfx_rect(x, y, w, h, fill);
    gfx_rect_line(x, y, w, h, 1.0f, border);
    gfx_text(tx, ty, size, fg, text);
}

static void draw_round_button(float cx, float cy, float r, const char *label,
                              int active, int size)
{
    u32 fill = active ? C_AMBER : C_BTN_FILL;
    u32 border = active ? C_ACTIVE_OUT : C_BTN_OUT;
    u32 fg = active ? C_ACTIVE_TEXT : C_TEXT;
    int tw = gfx_text_width(label, size);
    int th = size;

    gfx_circle(cx, cy, r, fill);
    gfx_circle_line(cx, cy, r, border);
    gfx_text((int)(cx - (float)tw * 0.5f), (int)(cy - (float)th * 0.5f) - 1, size, fg, label);
}

static void draw_bar(float x, float y, float w, float h, float frac, u32 fill_col)
{
    float f = clampf(frac, 0.0f, 1.0f);
    gfx_rect(x, y, w, h, C_BTN_FILL);
    gfx_rect_line(x, y, w, h, 1.0f, C_BORDER);
    if (f > 0.005f)
        gfx_rect(x + 2.0f, y + 2.0f, (w - 4.0f) * f, h - 4.0f, fill_col);
}

/* ---------- Header / footer ---------- */

static void draw_header(void)
{
    pad_state_t *p = g_pad;
    char buf[64];
    int x = 632;

    gfx_rect(0, 0, GFX_W, 32, C_HEADER);
    gfx_rect(0, 32, GFX_W, 1, C_BORDER);
    gfx_text(10, 7, 18, C_TEXT, "G5 PRO TESTER");

    if (p->connected) {
        const char *name = pad_kind_name(p->kind);
        if (p->report_rate > 0.5f) {
            snprintf(buf, sizeof(buf), "%d Hz", (int)(p->report_rate + 0.5f));
        } else {
            snprintf(buf, sizeof(buf), "-- Hz");
        }
        {
            u32 col = (p->report_rate >= 60.0f) ? C_GREEN :
                      (p->report_rate >= 20.0f ? C_AMBER : C_MUTED);
            int w = gfx_text_width(buf, 12);
            gfx_text_right(x, 9, 12, col, buf);
            x -= w + 16;
        }
        if (p->battery >= 0) {
            snprintf(buf, sizeof(buf), "BAT %d/8%s", p->battery, p->charging ? " CHG" : "");
            {
                u32 col = p->charging ? C_GREEN :
                          (p->battery <= 2 ? C_RED : C_TEXT);
                int w = gfx_text_width(buf, 12);
                gfx_text_right(x, 9, 12, col, buf);
                x -= w + 16;
            }
        } else {
            int w = gfx_text_width("BAT --", 12);
            gfx_text_right(x, 9, 12, C_DIM, "BAT --");
            x -= w + 16;
        }
        {
            snprintf(buf, sizeof(buf), "%s %04X:%04X", name, p->vid, p->pid);
            {
                int w = gfx_text_width(buf, 12);
                int px = x - w - 16;
                gfx_rect((float)px, 8.0f, (float)(w + 16), 17.0f, GFX_RGB(20, 45, 30));
                gfx_rect_line((float)px, 8.0f, (float)(w + 16), 17.0f, 1.0f, C_GREEN);
                gfx_circle((float)px + 8.0f, 16.5f, 3.0f, C_GREEN);
                gfx_text(px + 14, 10, 12, C_GREEN, buf);
            }
        }
    } else {
        const char *msg = "BUSCANDO MANDO...";
        int w = gfx_text_width(msg, 12);
        int px = 632 - w - 16;
        gfx_rect((float)px, 8.0f, (float)(w + 16), 17.0f, GFX_RGB(48, 34, 12));
        gfx_rect_line((float)px, 8.0f, (float)(w + 16), 17.0f, 1.0f, C_AMBER);
        gfx_text(px + 8, 10, 12, C_AMBER, msg);
    }
}

static void draw_footer(void)
{
    char buf[128];
    int w;

    gfx_rect(0, 456, GFX_W, 24, C_HEADER);
    gfx_rect(0, 456, GFX_W, 1, C_BORDER);
    snprintf(buf, sizeof(buf), "HOME salir  1 calibrar  2 reset  A reconectar  +/- pag %d/2", g_page + 1);
    gfx_text(10, 463, 11, C_MUTED, buf);
    snprintf(buf, sizeof(buf), "FPS %d", (int)(g_fps + 0.5f));
    w = gfx_text_width(buf, 11);
    gfx_text(632 - w, 463, 11, C_DIM, buf);
}

/* ---------- Panel mando ---------- */

static void draw_controller_panel(void)
{
    pad_state_t *p = g_pad;
    u32 b = p->buttons;
    float body_x = 26.0f, body_y = 90.0f, body_w = 272.0f, body_h = 158.0f;

    draw_panel(8, 38, 308, 232, "MANDO");

    /* ZL / ZR (barras) */
    gfx_text(38, 63, 11, C_MUTED, "ZL");
    draw_bar(58, 64, 92, 10, p->l2, C_AMBER);
    draw_bar(190, 64, 92, 10, p->r2, C_AMBER);
    gfx_text(288, 63, 11, C_MUTED, "ZR");

    /* L / R */
    draw_pill(44, 75, 58, 14, "L", (b & PAD_BTN_L) != 0, 10);
    draw_pill(238, 75, 58, 14, "R", (b & PAD_BTN_R) != 0, 10);

    /* Cuerpo */
    gfx_rect(body_x, body_y, body_w, body_h, C_BODY);
    gfx_rect_line(body_x, body_y, body_w, body_h, 1.0f, C_BORDER);

    /* Stick izquierdo */
    {
        float cx = 86.0f, cy = 148.0f, r = 25.0f;
        float px = cx + p->stick_lx * 16.0f;
        float py = cy - p->stick_ly * 16.0f;
        int active = (fabsf(p->stick_lx) > 0.12f || fabsf(p->stick_ly) > 0.12f);
        gfx_circle(cx, cy, r, C_BTN_FILL);
        gfx_circle_line(cx, cy, r, (b & PAD_BTN_L3) ? C_AMBER : C_BTN_OUT);
        if (b & PAD_BTN_L3)
            gfx_circle_line(cx, cy, r + 2.0f, C_AMBER);
        gfx_circle(px, py, 6.0f, active ? C_AMBER : C_MUTED);
        gfx_text_center((int)cx, 115, 9, C_DIM, "L");
        gfx_text_center((int)cx, 174, 9, (b & PAD_BTN_L3) ? C_AMBER : C_DIM, "L3");
    }

    /* Stick derecho */
    {
        float cx = 238.0f, cy = 212.0f, r = 23.0f;
        float px = cx + p->stick_rx * 14.0f;
        float py = cy - p->stick_ry * 14.0f;
        int active = (fabsf(p->stick_rx) > 0.12f || fabsf(p->stick_ry) > 0.12f);
        gfx_circle(cx, cy, r, C_BTN_FILL);
        gfx_circle_line(cx, cy, r, (b & PAD_BTN_R3) ? C_AMBER : C_BTN_OUT);
        if (b & PAD_BTN_R3)
            gfx_circle_line(cx, cy, r + 2.0f, C_AMBER);
        gfx_circle(px, py, 6.0f, active ? C_AMBER : C_MUTED);
        gfx_text_center((int)cx, 178, 9, C_DIM, "R");
    }

    /* D-pad */
    draw_pill(77, 184, 18, 18, "^", (b & PAD_BTN_UP) != 0, 11);
    draw_pill(77, 218, 18, 18, "v", (b & PAD_BTN_DOWN) != 0, 11);
    draw_pill(60, 201, 18, 18, "<", (b & PAD_BTN_LEFT) != 0, 11);
    draw_pill(94, 201, 18, 18, ">", (b & PAD_BTN_RIGHT) != 0, 11);

    /* Botones de cara */
    draw_round_button(256.0f, 148.0f, 11.0f, "A", (b & PAD_BTN_A) != 0, 12);
    draw_round_button(238.0f, 166.0f, 11.0f, "B", (b & PAD_BTN_B) != 0, 12);
    draw_round_button(238.0f, 130.0f, 11.0f, "X", (b & PAD_BTN_X) != 0, 12);
    draw_round_button(220.0f, 148.0f, 11.0f, "Y", (b & PAD_BTN_Y) != 0, 12);

    /* Botones centrales */
    draw_pill(134, 110, 24, 16, "-", (b & PAD_BTN_MINUS) != 0, 13);
    draw_pill(166, 110, 24, 16, "+", (b & PAD_BTN_PLUS) != 0, 13);
    draw_pill(146, 138, 32, 16, "HOME", (b & PAD_BTN_HOME) != 0, 9);
    draw_pill(134, 162, 56, 16, "CAPTURE", (b & PAD_BTN_CAPTURE) != 0, 9);
}

/* ---------- Panel gatillos / sistema ---------- */

static void draw_system_panel(void)
{
    pad_state_t *p = g_pad;
    u32 b = p->buttons;
    char buf[64];
    char f1[16];
    int i, pct;

    draw_panel(8, 274, 308, 178, "GATILLOS Y SISTEMA");

    /* Barras analogicas */
    gfx_text(18, 304, 11, C_TEXT, "ZL/L2");
    draw_bar(64, 303, 156, 12, p->l2, C_AMBER);
    pct = (int)(clampf(p->l2, 0.0f, 1.0f) * 100.0f + 0.5f);
    snprintf(buf, sizeof(buf), "%d%%", pct);
    gfx_text_right(306, 304, 11, pct > 2 ? C_AMBER : C_DIM, buf);

    gfx_text(18, 324, 11, C_TEXT, "ZR/R2");
    draw_bar(64, 323, 156, 12, p->r2, C_AMBER);
    pct = (int)(clampf(p->r2, 0.0f, 1.0f) * 100.0f + 0.5f);
    snprintf(buf, sizeof(buf), "%d%%", pct);
    gfx_text_right(306, 324, 11, pct > 2 ? C_AMBER : C_DIM, buf);

    /* Botones de sistema */
    draw_pill(18, 348, 68, 18, "START", (b & PAD_BTN_PLUS) != 0, 10);
    draw_pill(94, 348, 68, 18, "BACK", (b & PAD_BTN_MINUS) != 0, 10);
    draw_pill(170, 348, 68, 18, "HOME", (b & PAD_BTN_HOME) != 0, 10);
    draw_pill(246, 348, 60, 18, "CAPTURE", (b & PAD_BTN_CAPTURE) != 0, 9);

    draw_pill(18, 372, 68, 18, "L1", (b & PAD_BTN_L) != 0, 10);
    draw_pill(94, 372, 68, 18, "R1", (b & PAD_BTN_R) != 0, 10);
    draw_pill(170, 372, 68, 18, "L3", (b & PAD_BTN_L3) != 0, 10);
    draw_pill(246, 372, 60, 18, "R3", (b & PAD_BTN_R3) != 0, 10);

    /* Bateria */
    gfx_text(18, 402, 11, C_MUTED, "BATERIA");
    if (p->battery >= 0) {
        for (i = 0; i < 8; i++) {
            u32 col = (i < p->battery) ? (p->battery <= 2 ? C_RED : C_GREEN) : C_BTN_FILL;
            gfx_rect(82.0f + (float)i * 20.0f, 401.0f, 16.0f, 11.0f, col);
            gfx_rect_line(82.0f + (float)i * 20.0f, 401.0f, 16.0f, 11.0f, 1.0f, C_BORDER);
        }
        if (p->charging)
            gfx_text(246, 402, 10, C_GREEN, "CHG");
    } else {
        gfx_text(82, 402, 11, C_DIM, "N/D (solo Switch)");
    }

    /* Tasa / estado IMU */
    snprintf(buf, sizeof(buf), "Tasa %d Hz  len %d  ID %02X", (int)(p->report_rate + 0.5f),
             p->report_len, p->last_rid);
    gfx_text(18, 422, 10, C_DIM, buf);

    if (!p->connected) {
        gfx_text(18, 437, 10, C_DIM, "Conecta USB-C (Switch) o dongle 2.4G");
    } else if (p->kind != PAD_KIND_SWITCH) {
        gfx_text(18, 437, 10, C_MUTED, "Sin giroscopio en XInput/DInput");
    } else if (g_calib_active) {
        gfx_text(18, 437, 10, C_AMBER, "CALIBRANDO... no muevas el mando");
    } else if (!p->has_imu) {
        gfx_text(18, 437, 10, C_AMBER, "IMU: esperando reporte 0x30...");
    } else if (!p->imu_active) {
        gfx_text(18, 437, 10, C_AMBER, "IMU en cero: pulsa Fn+Home en el mando");
    } else {
        fmt_f1(f1, sizeof(f1), p->gyro_bias[0], 1);
        snprintf(buf, sizeof(buf), "IMU activo  biasX %s dps", f1);
        gfx_text(18, 437, 10, C_GREEN, buf);
    }
}

/* ---------- Panel grafica de giroscopio ---------- */

static void draw_graph_panel(void)
{
    pad_state_t *p = g_pad;
    const float px0 = 356.0f, px1 = 622.0f, py0 = 82.0f, py1 = 164.0f;
    float cy = (py0 + py1) * 0.5f;
    float half = (py1 - py0) * 0.5f;
    float now = (float)now_sec();
    float t_start = now - GRAPH_WINDOW;
    char buf[32];
    int i, k;
    static float pts[GRAPH_N * 2];

    draw_panel(324, 38, 308, 142, "GIROSCOPIO (deg/s)");

    /* Valores actuales */
    fmt_f1(buf, sizeof(buf), g_gyro_view[0], 1);
    gfx_text(334, 60, 12, C_X, "X");
    gfx_text(346, 60, 12, C_X, buf);
    fmt_f1(buf, sizeof(buf), g_gyro_view[1], 1);
    gfx_text(414, 60, 12, C_Y, "Y");
    gfx_text(426, 60, 12, C_Y, buf);
    fmt_f1(buf, sizeof(buf), g_gyro_view[2], 1);
    gfx_text(494, 60, 12, C_Z, "Z");
    gfx_text(506, 60, 12, C_Z, buf);

    /* Auto-escala con el maximo de la ventana visible */
    {
        float maxv = 0.0f;
        int start = (g_graph_head - g_graph_count + GRAPH_N) % GRAPH_N;
        for (k = 0; k < g_graph_count; k++) {
            int idx = (start + k) % GRAPH_N;
            int a;
            if (g_graph[idx].t < t_start)
                continue;
            for (a = 0; a < 3; a++) {
                float av = fabsf(g_graph[idx].g[a]);
                if (av > maxv)
                    maxv = av;
            }
        }
        g_gyro_scale = nice_ceil(maxv * 1.15f);
    }

    snprintf(buf, sizeof(buf), "+/- %d", (int)(g_gyro_scale + 0.5f));
    gfx_text_right(622, 46, 10, C_DIM, buf);

    /* Rejilla */
    for (i = 0; i < 5; i++) {
        float y = py0 + (py1 - py0) * (float)i / 4.0f;
        gfx_rect(px0, y, px1 - px0, 1.0f, i == 2 ? C_ZERO : C_GRID);
    }
    for (i = 0; i < 7; i++) {
        float x = px0 + (px1 - px0) * (float)i / 6.0f;
        gfx_rect(x, py0, 1.0f, py1 - py0, C_GRID);
    }

    /* Etiquetas de escala */
    for (i = 0; i < 5; i++) {
        float v = g_gyro_scale * (1.0f - (float)i * 0.5f);
        float y = py0 + (py1 - py0) * (float)i / 4.0f;
        if (fabsf(v) < 0.01f)
            snprintf(buf, sizeof(buf), "0");
        else
            snprintf(buf, sizeof(buf), "%+d", (int)(v + (v < 0 ? -0.5f : 0.5f)));
        gfx_text_right(350, (int)y - 5, 9, C_DIM, buf);
    }
    gfx_text((int)px0, (int)py1 + 3, 9, C_DIM, "-6s");
    gfx_text_center((int)(px0 + (px1 - px0) * 2.0f / 6.0f), (int)py1 + 3, 9, C_DIM, "-4s");
    gfx_text_center((int)(px0 + (px1 - px0) * 4.0f / 6.0f), (int)py1 + 3, 9, C_DIM, "-2s");
    gfx_text_right((int)px1, (int)py1 + 3, 9, C_DIM, "ahora");

    /* Series */
    if (g_graph_count < 2) {
        if (p->connected && p->kind == PAD_KIND_SWITCH && p->simple_mode)
            gfx_text_center((int)((px0 + px1) * 0.5f), (int)cy - 6, 12, C_AMBER, "MODO SIMPLE (sin IMU)");
        else
            gfx_text_center((int)((px0 + px1) * 0.5f), (int)cy - 6, 12, C_DIM, "SIN DATOS IMU");
        return;
    }

    {
        static const u32 cols[3] = { C_X, C_Y, C_Z };
        int start = (g_graph_head - g_graph_count + GRAPH_N) % GRAPH_N;
        int first = 1;

        for (k = 0; k < g_graph_count; k++) {
            int idx = (start + k) % GRAPH_N;
            if (g_graph[idx].t >= t_start) {
                first = 0;
                break;
            }
        }
        if (first)
            return;

        for (i = 0; i < 3; i++) {
            int npts = 0;
            float prev_t = 0.0f;
            int have_prev = 0;

            for (k = 0; k < g_graph_count; k++) {
                int idx = (start + k) % GRAPH_N;
                float t = g_graph[idx].t;
                float v, x, y;
                if (t < t_start)
                    continue;
                if (have_prev && (t - prev_t) > 0.5f) {
                    if (npts >= 2)
                        gfx_line_strip(pts, npts, cols[i]);
                    npts = 0;
                }
                v = clampf(g_graph[idx].g[i] / g_gyro_scale, -1.0f, 1.0f);
                x = px0 + (t - t_start) / GRAPH_WINDOW * (px1 - px0);
                y = cy - v * half;
                if (x < px0) x = px0;
                if (x > px1) x = px1;
                pts[npts * 2] = x;
                pts[npts * 2 + 1] = y;
                npts++;
                prev_t = t;
                have_prev = 1;
            }
            if (npts >= 2)
                gfx_line_strip(pts, npts, cols[i]);
        }
    }
}

/* ---------- Panel orientacion / acelerometro ---------- */

static void draw_orient_panel(void)
{
    pad_state_t *p = g_pad;
    float m[3][3];
    float roll = 0.0f, pitch = 0.0f, yaw = 0.0f;
    float mag_a = 0.0f, mag_g = 0.0f;
    char buf[32];
    int i;

    draw_panel(324, 184, 308, 138, "ORIENTACION 3D");

    imu_orient_matrix(&g_orient, m);
    gfx_cube(378.0f, 254.0f, 22.0f, m);
    gfx_text_center(382, 308, 8, C_DIM, "Yaw deriva sin magnetometro");

    imu_orient_euler(&g_orient, &roll, &pitch, &yaw);

    /* Roll / Pitch / Yaw */
    gfx_text_center(462, 206, 9, C_MUTED, "ROLL");
    gfx_text_center(526, 206, 9, C_MUTED, "PITCH");
    gfx_text_center(590, 206, 9, C_MUTED, "YAW");
    fmt_f1(buf, sizeof(buf), roll, 1);
    gfx_text_center(462, 220, 14, C_X, buf);
    fmt_f1(buf, sizeof(buf), pitch, 1);
    gfx_text_center(526, 220, 14, C_Y, buf);
    fmt_f1(buf, sizeof(buf), yaw, 1);
    gfx_text_center(590, 220, 14, C_Z, buf);

    gfx_rect(444, 240, 178, 1, C_BORDER);
    gfx_text(444, 246, 10, C_MUTED, "ACELEROMETRO (g)");

    for (i = 0; i < 3; i++) {
        static const char *lbl[3] = { "AX", "AY", "AZ" };
        static const u32 cols[3] = { C_X, C_Y, C_Z };
        float y = 262.0f + (float)i * 16.0f;
        float v = clampf(p->accel[i] / 2.0f, -1.0f, 1.0f);
        float bx = 472.0f, bw = 112.0f, mid = bx + bw * 0.5f;

        gfx_text(444, (int)y - 1, 10, cols[i], lbl[i]);
        gfx_rect(bx, y, bw, 8.0f, C_BTN_FILL);
        gfx_rect_line(bx, y, bw, 8.0f, 1.0f, C_BORDER);
        gfx_rect(mid - 1.0f, y + 1.0f, 2.0f, 6.0f, C_ZERO);
        if (v >= 0.0f)
            gfx_rect(mid, y + 2.0f, (bw * 0.5f - 2.0f) * v, 4.0f, cols[i]);
        else
            gfx_rect(mid + (bw * 0.5f - 2.0f) * v, y + 2.0f, -(bw * 0.5f - 2.0f) * v, 4.0f, cols[i]);
        fmt_f2(buf, sizeof(buf), p->accel[i], 1);
        gfx_text_right(622, (int)y - 1, 10, cols[i], buf);
    }

    mag_a = sqrtf(p->accel[0] * p->accel[0] + p->accel[1] * p->accel[1] + p->accel[2] * p->accel[2]);
    mag_g = sqrtf(g_gyro_view[0] * g_gyro_view[0] + g_gyro_view[1] * g_gyro_view[1] +
                  g_gyro_view[2] * g_gyro_view[2]);
    fmt_f2(buf, sizeof(buf), mag_a, 0);
    gfx_text(444, 311, 10, C_MUTED, "|a|");
    gfx_text(464, 311, 10, C_TEXT, buf);
    gfx_text(494, 311, 10, C_MUTED, "g");
    fmt_f1(buf, sizeof(buf), mag_g, 0);
    gfx_text(530, 311, 10, C_MUTED, "|g|");
    gfx_text(550, 311, 10, C_TEXT, buf);
    gfx_text(584, 311, 10, C_MUTED, "dps");
}

/* ---------- Panel estado / diagnostico resumido ---------- */

static void draw_status_panel(void)
{
    pad_state_t *p = g_pad;
    char buf[64], f0[16], f1[16], f2[16];
    int y = 350;

    draw_panel(324, 326, 308, 126, "ESTADO IMU");

    if (g_calib_active) {
        float frac = 1.0f - clampf(g_calib_t / 1.5f, 0.0f, 1.0f);
        gfx_text(334, y, 11, C_AMBER, "CALIBRANDO... mando quieto");
        draw_bar(334, 366, 288, 12, frac, C_AMBER);
        y += 30;
    } else if (!p->connected) {
        gfx_text(334, y, 11, C_MUTED, "Sin mando conectado");
        y += 15;
    } else if (p->kind != PAD_KIND_SWITCH) {
        gfx_text(334, y, 11, C_MUTED, "Modo sin giroscopio");
        y += 15;
    } else if (p->simple_mode) {
        gfx_text(334, y, 11, C_AMBER, "Reporte simple 0x3F (sin IMU)");
        y += 15;
    } else if (!p->has_imu) {
        gfx_text(334, y, 11, C_AMBER, "Esperando reporte 0x30...");
        y += 15;
    } else if (!p->imu_active) {
        gfx_text(334, y, 11, C_AMBER, "IMU en cero: pulsa Fn+Home");
        y += 15;
    } else {
        gfx_text(334, y, 11, C_GREEN, "IMU activo: 3 muestras/reporte");
        y += 15;
    }

    fmt_f2(f0, sizeof(f0), g_bias[0], 1);
    fmt_f2(f1, sizeof(f1), g_bias[1], 1);
    fmt_f2(f2, sizeof(f2), g_bias[2], 1);
    snprintf(buf, sizeof(buf), "Bias X %s  Y %s  Z %s", f0, f1, f2);
    gfx_text(334, y, 11, C_MUTED, buf);
    y += 15;

    {
        float mag_a = sqrtf(p->accel[0] * p->accel[0] + p->accel[1] * p->accel[1] +
                            p->accel[2] * p->accel[2]);
        float mag_g = sqrtf(g_gyro_view[0] * g_gyro_view[0] + g_gyro_view[1] * g_gyro_view[1] +
                            g_gyro_view[2] * g_gyro_view[2]);
        fmt_f1(f0, sizeof(f0), mag_a, 0);
        fmt_f1(f1, sizeof(f1), mag_g, 0);
        snprintf(buf, sizeof(buf), "|a| %s g   |g| %s deg/s", f0, f1);
        gfx_text(334, y, 11, C_TEXT, buf);
        y += 15;
    }

    if (p->kind == PAD_KIND_SWITCH) {
        snprintf(buf, sizeof(buf), "USB handshake %s  ACK %d  NACK %d",
                 p->hs_mode == 1 ? "64B" : (p->hs_mode == 2 ? "2B" : "--"),
                 p->ack_count, p->nack_count);
        gfx_text(334, y, 10, C_DIM, buf);
    } else if (p->connected) {
        snprintf(buf, sizeof(buf), "%s  %d B/reporte  ep 0x%02X", pad_kind_name(p->kind),
                 p->report_len, p->ep_in);
        gfx_text(334, y, 10, C_DIM, buf);
    } else {
        gfx_text(334, y, 10, C_DIM, "USB: esperando dispositivo 057E:2009");
    }
    y += 14;
    snprintf(buf, sizeof(buf), "Errores %u  reconex %u  otros %u", (unsigned)p->err_count,
             (unsigned)p->reconnects, (unsigned)p->cnt_other);
    gfx_text(334, y, 10, C_DIM, buf);
}

/* ---------- Pagina diagnostico ---------- */

static void draw_diag_page(void)
{
    pad_state_t *p = g_pad;
    char buf[320];
    char f0[16], f1[16], f2[16], f3[16];
    int y, i, j;
    float q0, q1, q2, q3;

    draw_panel(8, 38, 624, 270, NULL);
    gfx_text(18, 46, 15, C_TEXT, "DIAGNOSTICO USB / PROTOCOLO");

    y = 72;
    if (p->connected) {
        snprintf(buf, sizeof(buf), "Dispositivo: %s  %04X:%04X  ep IN 0x%02X  ep OUT 0x%02X",
                 pad_kind_name(p->kind), p->vid, p->pid, p->ep_in, p->ep_out);
    } else {
        snprintf(buf, sizeof(buf), "Dispositivo: ninguno (buscando 057E:2009 / 2345:E02F / E02E)");
    }
    gfx_text(18, y, 12, C_TEXT, buf);
    y += 17;

    if (p->kind == PAD_KIND_SWITCH) {
        snprintf(buf, sizeof(buf),
                 "Handshake: %s  ok=%d  ACK=%d  NACK=%d  reintentos=%d  ultimo_subcmd=0x%02X (%s)",
                 p->hs_mode == 1 ? "USB 64B" : (p->hs_mode == 2 ? "USB 2B" : "--"),
                 p->hs_ok, p->ack_count, p->nack_count, p->hs_retries,
                 p->last_ack_subcmd, p->last_ack_ok ? "ACK" : "NACK");
    } else {
        snprintf(buf, sizeof(buf), "Handshake: no aplica (XInput/DInput no requieren write)");
    }
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    snprintf(buf, sizeof(buf),
             "Reportes: %u  [0x30=%u  0x21=%u  0x3F=%u  otros=%u]  len=%d  ID=0x%02X",
             (unsigned)p->report_count, (unsigned)p->cnt_30, (unsigned)p->cnt_21,
             (unsigned)p->cnt_3f, (unsigned)p->cnt_other, p->report_len, p->last_rid);
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    snprintf(buf, sizeof(buf),
             "Tasa: %d.%d Hz  errores=%u  reconexiones=%u  ultimo_error=%d",
             (int)p->report_rate, (int)((p->report_rate - (float)(int)p->report_rate) * 10.0f + 0.5f) % 10,
             (unsigned)p->err_count, (unsigned)p->reconnects, p->last_error);
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    snprintf(buf, sizeof(buf),
             "Botones: 0x%05X  Sticks: LX=%u LY=%u RX=%u RY=%u %s",
             (unsigned)p->buttons, (unsigned)p->raw_lx, (unsigned)p->raw_ly,
             (unsigned)p->raw_rx, (unsigned)p->raw_ry,
             p->sticks_u12 ? "(12-bit)" : "(raw)");
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    fmt_f2(f0, sizeof(f0), p->imu_zero_time, 0);
    snprintf(buf, sizeof(buf),
             "IMU: has=%d activo=%d simple=%d zero=%s s  muestras=%d",
             p->has_imu, p->imu_active, p->simple_mode, f0, p->samples_count);
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    snprintf(buf, sizeof(buf),
             "Raw accel: %d %d %d   Raw gyro: %d %d %d",
             p->raw_accel[0], p->raw_accel[1], p->raw_accel[2],
             p->raw_gyro[0], p->raw_gyro[1], p->raw_gyro[2]);
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    fmt_f2(f0, sizeof(f0), g_bias[0], 1);
    fmt_f2(f1, sizeof(f1), g_bias[1], 1);
    fmt_f2(f2, sizeof(f2), g_bias[2], 1);
    snprintf(buf, sizeof(buf), "Bias: X %s  Y %s  Z %s deg/s", f0, f1, f2);
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    q0 = g_orient.q[0]; q1 = g_orient.q[1]; q2 = g_orient.q[2]; q3 = g_orient.q[3];
    fmt_f3(f0, sizeof(f0), q0);
    fmt_f3(f1, sizeof(f1), q1);
    fmt_f3(f2, sizeof(f2), q2);
    fmt_f3(f3, sizeof(f3), q3);
    snprintf(buf, sizeof(buf), "Quat: w=%s x=%s y=%s z=%s", f0, f1, f2, f3);
    gfx_text(18, y, 12, C_MUTED, buf);
    y += 17;

    snprintf(buf, sizeof(buf), "Ultimo reporte (%d B):", p->report_len);
    gfx_text(18, y, 12, C_TEXT, buf);
    y += 15;

    for (i = 0; i < 4; i++) {
        int pos = 18;
        pos += snprintf(buf, sizeof(buf), "%02X: ", i * 16);
        for (j = 0; j < 16; j++) {
            int idx = i * 16 + j;
            if (idx < p->report_len && idx < 64)
                pos += snprintf(buf + pos, sizeof(buf) - (size_t)pos, "%02X ", p->raw[idx]);
            else
                pos += snprintf(buf + pos, sizeof(buf) - (size_t)pos, "   ");
        }
        gfx_text(18, y, 11, C_MUTED, buf);
        y += 14;
    }

    /* Eventos */
    draw_panel(8, 312, 624, 140, "EVENTOS");
    y = 334;
    for (i = 0; i < 9; i++) {
        const char *line = pad_log_line(i);
        if (!line[0])
            break;
        gfx_text(18, y, 10, i == 0 ? C_TEXT : C_MUTED, line);
        y += 13;
    }
}

/* ---------- Bucle principal ---------- */

int main(int argc, char **argv)
{
    s32 ios_ret;

    (void)argc;
    (void)argv;

    ios_ret = IOS_ReloadIOS(58);
    gfx_init();
    WPAD_Init();
    pad_init();
    imu_orient_init(&g_orient, 1.0f, 0.03f);
    clear_graph();
    g_bias[0] = g_bias[1] = g_bias[2] = 0.0f;
    g_pad = pad_get();
    g_last_kind = PAD_KIND_NONE;
    g_last_report_count = 0;
    g_last_report_time = 0.0;

    if (ios_ret < 0)
        pad_log("Aviso: IOS_ReloadIOS(58) devolvio %d", (int)ios_ret);
    else
        pad_log("IOS 58 cargado (sin FAKEMOTE)");

    while (1) {
        u32 down = 0;
        int slot;

        WPAD_ScanPads();
        for (slot = 0; slot < 4; slot++)
            down |= WPAD_ButtonsDown(slot);

        if (down & WPAD_BUTTON_HOME)
            break;
        if (down & WPAD_BUTTON_1)
            start_calibration();
        if (down & WPAD_BUTTON_2)
            reset_view();
        if (down & WPAD_BUTTON_A)
            pad_reconnect();
        if (down & (WPAD_BUTTON_PLUS | WPAD_BUTTON_MINUS))
            g_page ^= 1;

        pad_poll();
        update_state();

        gfx_begin_frame();
        draw_header();
        if (g_page == 0) {
            draw_controller_panel();
            draw_system_panel();
            draw_graph_panel();
            draw_orient_panel();
            draw_status_panel();
        } else {
            draw_diag_page();
        }
        draw_footer();
        gfx_end_frame();
    }

    pad_shutdown();
    WPAD_Shutdown();
    gfx_shutdown();
    return 0;
}
