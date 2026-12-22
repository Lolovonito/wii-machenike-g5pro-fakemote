#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <malloc.h>

#include <gccore.h>
#include <ogc/usb.h>
#include <ogc/cache.h>
#include <ogc/lwp_watchdog.h>

#include "pad.h"

#define READ_PENDING   (-9999)
#define SWITCH_VID     0x057e
#define SWITCH_PID     0x2009
#define G5_VID         0x2345
#define G5_PID_XINPUT  0xe02f
#define G5_PID_DINPUT  0xe02e

#define GYRO_SCALE     0.06103f
#define ACCEL_SCALE    0.000244f

#define PAD_LOG_MAX    12
#define PAD_LOG_LEN    104

static pad_state_t g_pad;
static int g_usb_inited = 0;
static s32 g_fd = -1;
static u8 g_rx_buf[64] ATTRIBUTE_ALIGN(32);
static u8 g_tx[64] ATTRIBUTE_ALIGN(32);
static volatile s32 g_rx_ret = READ_PENDING;
static volatile int g_rx_active = 0;
static volatile u32 g_gen = 1;
static double g_last_rx = 0.0;
static double g_next_probe = 0.0;
static double g_rate_t0 = 0.0;
static u32 g_rate_n = 0;
static int g_err_streak = 0;

static char g_log[PAD_LOG_MAX][PAD_LOG_LEN];
static int g_log_head = 0;
static int g_log_count = 0;

static double now_sec(void)
{
    return (double)gettime() / (double)PPC_TIMER_CLOCK;
}

void pad_log(const char *fmt, ...)
{
    double t = now_sec();
    u32 sec = (u32)t;
    u32 cs = (u32)((t - (double)sec) * 100.0);
    int n;
    va_list ap;

    if (cs > 99)
        cs = 99;
    n = snprintf(g_log[g_log_head], PAD_LOG_LEN, "[%4u.%02u] ", (unsigned)(sec % 10000), (unsigned)cs);
    if (n < 0)
        n = 0;
    if (n > PAD_LOG_LEN - 1)
        n = PAD_LOG_LEN - 1;
    va_start(ap, fmt);
    vsnprintf(g_log[g_log_head] + n, PAD_LOG_LEN - n, fmt, ap);
    va_end(ap);
    g_log[g_log_head][PAD_LOG_LEN - 1] = 0;
    g_log_head = (g_log_head + 1) % PAD_LOG_MAX;
    if (g_log_count < PAD_LOG_MAX)
        g_log_count++;
}

int pad_log_count(void)
{
    return g_log_count;
}

const char *pad_log_line(int idx)
{
    int pos;
    if (idx < 0 || idx >= g_log_count)
        return "";
    pos = (g_log_head - 1 - idx + PAD_LOG_MAX * 2) % PAD_LOG_MAX;
    return g_log[pos];
}

const char *pad_kind_name(pad_kind_t k)
{
    switch (k) {
    case PAD_KIND_SWITCH: return "Switch";
    case PAD_KIND_XINPUT: return "XInput";
    case PAD_KIND_DINPUT: return "DInput";
    case PAD_KIND_HID04:  return "HID 04";
    default:              return "none";
    }
}

static void clear_pad_state(void)
{
    u32 rec = g_pad.reconnects;
    int lerr = g_pad.last_error;

    memset(&g_pad, 0, sizeof(g_pad));
    g_pad.kind = PAD_KIND_NONE;
    g_pad.battery = -1;
    g_pad.reconnects = rec;
    g_pad.last_error = lerr;
}

static s32 usb_read_cb(s32 result, void *userdata)
{
    if ((u32)(uintptr_t)userdata == g_gen)
        g_rx_ret = result;
    return result;
}

/* Descarta cualquier lectura pendiente (cambia la generacion para que los
 * callbacks viejos se ignoren). Llamar antes de cerrar un dispositivo. */
static void discard_read_state(void)
{
    g_gen++;
    g_rx_active = 0;
    g_rx_ret = READ_PENDING;
}

/* Garantiza una unica transferencia IN pendiente. */
static int ensure_read(s32 fd, u8 ep, u16 len)
{
    s32 r;

    if (g_rx_active)
        return 0;
    if (len > 64)
        len = 64;
    memset(g_rx_buf, 0, 64);
    DCInvalidateRange(g_rx_buf, 64);
    g_rx_ret = READ_PENDING;
    g_rx_active = 1;
    r = USB_ReadIntrMsgAsync(fd, ep, len, g_rx_buf, usb_read_cb, (void *)(uintptr_t)g_gen);
    if (r < 0) {
        g_rx_active = 0;
        g_rx_ret = READ_PENDING;
        return (int)r;
    }
    return 0;
}

/* Espera un reporte con timeout. Devuelve bytes (>0) en g_rx_buf, 0 timeout,
 * <0 error. Si vence el timeout la transferencia sigue pendiente y se reutiliza
 * en la siguiente llamada (nunca se lanzan lecturas simultaneas). */
static int sync_wait_report(s32 fd, u8 ep, u16 len, int timeout_ms)
{
    double t0 = now_sec();

    for (;;) {
        s32 res;
        if (!g_rx_active && g_rx_ret == READ_PENDING) {
            s32 r = ensure_read(fd, ep, len);
            if (r < 0)
                return (int)r;
        }
        if (g_rx_ret != READ_PENDING) {
            res = g_rx_ret;
            g_rx_active = 0;
            g_rx_ret = READ_PENDING;
            if (res > 0) {
                DCInvalidateRange(g_rx_buf, 64);
                if (res > 64)
                    res = 64;
            }
            return (int)res;
        }
        if ((now_sec() - t0) * 1000.0 >= (double)timeout_ms)
            return 0;
        usleep(1000);
    }
}

static int start_async_read(u8 ep, u16 len)
{
    return ensure_read(g_fd, ep, len);
}

static void update_rate(double now)
{
    if (g_rate_t0 == 0.0) {
        g_rate_t0 = now;
        g_rate_n = 0;
    }
    g_rate_n++;
    if (now - g_rate_t0 >= 0.5) {
        g_pad.report_rate = (float)((double)g_rate_n / (now - g_rate_t0));
        g_rate_t0 = now;
        g_rate_n = 0;
    }
}

static inline float clampf(float v, float lo, float hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static inline s16 rd_le16(const u8 *p)
{
    return (s16)((u16)p[0] | ((u16)p[1] << 8));
}

static void parse_switch_buttons(const u8 *d, int len)
{
    u32 btn = 0;
    u8 b3, b4, b5;
    u16 lx, ly, rx, ry;
    u8 batt;
    int lvl;

    if (len < 13)
        return;
    b3 = d[3];
    b4 = d[4];
    b5 = d[5];

    if (b3 & 0x01) btn |= PAD_BTN_Y;
    if (b3 & 0x02) btn |= PAD_BTN_X;
    if (b3 & 0x04) btn |= PAD_BTN_B;
    if (b3 & 0x08) btn |= PAD_BTN_A;
    if (b3 & 0x40) btn |= PAD_BTN_R;
    if (b3 & 0x80) btn |= PAD_BTN_ZR;
    if (b4 & 0x01) btn |= PAD_BTN_MINUS;
    if (b4 & 0x02) btn |= PAD_BTN_PLUS;
    if (b4 & 0x04) btn |= PAD_BTN_R3;
    if (b4 & 0x08) btn |= PAD_BTN_L3;
    if (b4 & 0x10) btn |= PAD_BTN_HOME;
    if (b4 & 0x20) btn |= PAD_BTN_CAPTURE;
    if (b5 & 0x01) btn |= PAD_BTN_DOWN;
    if (b5 & 0x02) btn |= PAD_BTN_UP;
    if (b5 & 0x04) btn |= PAD_BTN_RIGHT;
    if (b5 & 0x08) btn |= PAD_BTN_LEFT;
    if (b5 & 0x40) btn |= PAD_BTN_L;
    if (b5 & 0x80) btn |= PAD_BTN_ZL;

    g_pad.buttons = btn;
    lx = (u16)(d[6] | ((d[7] & 0x0F) << 8));
    ly = (u16)((d[7] >> 4) | (d[8] << 4));
    rx = (u16)(d[9] | ((d[10] & 0x0F) << 8));
    ry = (u16)((d[10] >> 4) | (d[11] << 4));
    g_pad.raw_lx = lx;
    g_pad.raw_ly = ly;
    g_pad.raw_rx = rx;
    g_pad.raw_ry = ry;
    g_pad.sticks_u12 = 1;
    g_pad.stick_lx = clampf(((float)lx - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.stick_ly = clampf(((float)ly - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.stick_rx = clampf(((float)rx - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.stick_ry = clampf(((float)ry - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.l2 = (btn & PAD_BTN_ZL) ? 1.0f : 0.0f;
    g_pad.r2 = (btn & PAD_BTN_ZR) ? 1.0f : 0.0f;

    batt = d[2];
    lvl = (batt >> 4) & 0x0F;
    if (lvl > 8)
        lvl = 8;
    g_pad.battery = lvl;
    g_pad.charging = (batt & 0x10) ? 1 : 0;
}

static void parse_switch_simple(const u8 *d, int len)
{
    u32 btn = 0;
    u8 b1, b2, hat;
    u16 lx, ly, rx, ry;

    if (len < 12)
        return;
    b1 = d[1];
    b2 = d[2];
    hat = d[3] & 0x0F;

    if (b1 & 0x01) btn |= PAD_BTN_DOWN;
    if (b1 & 0x02) btn |= PAD_BTN_RIGHT;
    if (b1 & 0x04) btn |= PAD_BTN_LEFT;
    if (b1 & 0x08) btn |= PAD_BTN_UP;
    if (b2 & 0x01) btn |= PAD_BTN_MINUS;
    if (b2 & 0x02) btn |= PAD_BTN_PLUS;
    if (b2 & 0x04) btn |= PAD_BTN_L3;
    if (b2 & 0x08) btn |= PAD_BTN_R3;
    if (b2 & 0x10) btn |= PAD_BTN_HOME;
    if (b2 & 0x20) btn |= PAD_BTN_CAPTURE;
    if (b2 & 0x40) btn |= PAD_BTN_L | PAD_BTN_R;
    if (b2 & 0x80) btn |= PAD_BTN_ZL | PAD_BTN_ZR;

    /* Hat: 0=arriba, 1=arriba+derecha, ... 8/15=neutro */
    if (hat < 8) {
        if (hat == 0 || hat == 1 || hat == 7) btn |= PAD_BTN_UP;
        if (hat == 1 || hat == 2 || hat == 3) btn |= PAD_BTN_RIGHT;
        if (hat == 3 || hat == 4 || hat == 5) btn |= PAD_BTN_DOWN;
        if (hat == 5 || hat == 6 || hat == 7) btn |= PAD_BTN_LEFT;
    }

    g_pad.buttons = btn;
    lx = (u16)(((u16)d[4] | ((u16)d[5] << 8)) >> 4);
    ly = (u16)(((u16)d[6] | ((u16)d[7] << 8)) >> 4);
    rx = (u16)(((u16)d[8] | ((u16)d[9] << 8)) >> 4);
    ry = (u16)(((u16)d[10] | ((u16)d[11] << 8)) >> 4);
    g_pad.raw_lx = lx;
    g_pad.raw_ly = ly;
    g_pad.raw_rx = rx;
    g_pad.raw_ry = ry;
    g_pad.sticks_u12 = 1;
    g_pad.stick_lx = clampf(((float)lx - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.stick_ly = clampf(((float)ly - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.stick_rx = clampf(((float)rx - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.stick_ry = clampf(((float)ry - 2048.0f) / 2048.0f, -1.0f, 1.0f);
    g_pad.l2 = (btn & PAD_BTN_ZL) ? 1.0f : 0.0f;
    g_pad.r2 = (btn & PAD_BTN_ZR) ? 1.0f : 0.0f;
}

static void parse_xinput(const u8 *d, int len)
{
    u32 btn = 0;
    u8 b1, b2;
    s16 lx, ly, rx, ry;

    if (len < 20 || d[0] != 0x00 || d[1] < 0x14)
        return;
    b1 = d[2];
    b2 = d[3];

    if (b1 & 0x01) btn |= PAD_BTN_UP;
    if (b1 & 0x02) btn |= PAD_BTN_DOWN;
    if (b1 & 0x04) btn |= PAD_BTN_LEFT;
    if (b1 & 0x08) btn |= PAD_BTN_RIGHT;
    if (b1 & 0x10) btn |= PAD_BTN_PLUS;
    if (b1 & 0x20) btn |= PAD_BTN_MINUS;
    if (b1 & 0x40) btn |= PAD_BTN_L3;
    if (b1 & 0x80) btn |= PAD_BTN_R3;

    if (b2 & 0x01) btn |= PAD_BTN_L;
    if (b2 & 0x02) btn |= PAD_BTN_R;
    if (b2 & 0x04) btn |= PAD_BTN_HOME;
    /* Layout tipo Switch del dongle: B=0x10, A=0x20, Y=0x40, X=0x80 */
    if (b2 & 0x10) btn |= PAD_BTN_B;
    if (b2 & 0x20) btn |= PAD_BTN_A;
    if (b2 & 0x40) btn |= PAD_BTN_Y;
    if (b2 & 0x80) btn |= PAD_BTN_X;

    g_pad.l2 = (float)d[4] / 255.0f;
    g_pad.r2 = (float)d[5] / 255.0f;
    if (d[4] > 64) btn |= PAD_BTN_ZL;
    if (d[5] > 64) btn |= PAD_BTN_ZR;
    g_pad.buttons = btn;

    lx = rd_le16(d + 6);
    ly = rd_le16(d + 8);
    rx = rd_le16(d + 10);
    ry = rd_le16(d + 12);
    g_pad.raw_lx = (u16)lx;
    g_pad.raw_ly = (u16)ly;
    g_pad.raw_rx = (u16)rx;
    g_pad.raw_ry = (u16)ry;
    g_pad.sticks_u12 = 0;
    g_pad.stick_lx = clampf((float)lx / 32767.0f, -1.0f, 1.0f);
    g_pad.stick_ly = clampf((float)ly / 32767.0f, -1.0f, 1.0f);
    g_pad.stick_rx = clampf((float)rx / 32767.0f, -1.0f, 1.0f);
    g_pad.stick_ry = clampf((float)ry / 32767.0f, -1.0f, 1.0f);
}

static void parse_dinput(const u8 *d, int len)
{
    u32 btn = 0;
    u8 hat;

    if (len < 11 || d[0] != 0x07)
        return;
    hat = d[5] & 0x0F;
    switch (hat) {
    case 0: btn |= PAD_BTN_UP; break;
    case 1: btn |= PAD_BTN_UP | PAD_BTN_RIGHT; break;
    case 2: btn |= PAD_BTN_RIGHT; break;
    case 3: btn |= PAD_BTN_RIGHT | PAD_BTN_DOWN; break;
    case 4: btn |= PAD_BTN_DOWN; break;
    case 5: btn |= PAD_BTN_DOWN | PAD_BTN_LEFT; break;
    case 6: btn |= PAD_BTN_LEFT; break;
    case 7: btn |= PAD_BTN_LEFT | PAD_BTN_UP; break;
    default: break;
    }

    if (d[6] & 0x01) btn |= PAD_BTN_A;
    if (d[6] & 0x02) btn |= PAD_BTN_B;
    if (d[6] & 0x08) btn |= PAD_BTN_Y;
    if (d[6] & 0x10) btn |= PAD_BTN_X;
    if (d[6] & 0x40) btn |= PAD_BTN_L;
    if (d[6] & 0x80) btn |= PAD_BTN_R;
    if (d[7] & 0x01) btn |= PAD_BTN_ZL;
    if (d[7] & 0x02) btn |= PAD_BTN_ZR;
    if (d[7] & 0x04) btn |= PAD_BTN_MINUS;
    if (d[7] & 0x08) btn |= PAD_BTN_PLUS;
    if (d[7] & 0x10) btn |= PAD_BTN_HOME;
    if (d[7] & 0x20) btn |= PAD_BTN_L3;
    if (d[7] & 0x40) btn |= PAD_BTN_R3;

    g_pad.l2 = (float)d[9] / 255.0f;
    g_pad.r2 = (float)d[8] / 255.0f;
    if (d[9] > 64) btn |= PAD_BTN_ZL;
    if (d[8] > 64) btn |= PAD_BTN_ZR;
    g_pad.buttons = btn;

    g_pad.raw_lx = d[1];
    g_pad.raw_ly = d[2];
    g_pad.raw_rx = d[3];
    g_pad.raw_ry = d[4];
    g_pad.sticks_u12 = 0;
    g_pad.stick_lx = clampf(((float)d[1] - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_pad.stick_ly = clampf(((float)d[2] - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_pad.stick_rx = clampf(((float)d[3] - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_pad.stick_ry = clampf(((float)d[4] - 128.0f) / 127.0f, -1.0f, 1.0f);
}

static void parse_hid04(const u8 *d, int len)
{
    u32 btn = 0;
    u8 lx, ly, rx, ry;

    if (len < 10 || d[0] != 0x04)
        return;
    lx = d[3];
    ly = (u8)(255 - d[4]);
    rx = d[5];
    ry = (u8)(255 - d[6]);

    if (d[7] & 0x01) btn |= PAD_BTN_A;
    if (d[7] & 0x02) btn |= PAD_BTN_B;
    if (d[7] & 0x04) btn |= PAD_BTN_X;
    if (d[7] & 0x08) btn |= PAD_BTN_Y;
    if (d[7] & 0x40) btn |= PAD_BTN_LEFT;
    if (d[7] & 0x80) btn |= PAD_BTN_RIGHT;
    if (d[8] & 0x01) btn |= PAD_BTN_UP;
    if (d[8] & 0x02) btn |= PAD_BTN_DOWN;
    if (d[8] & 0x08) btn |= PAD_BTN_PLUS;
    if (d[8] & 0x10) btn |= PAD_BTN_L;
    if (d[8] & 0x20) btn |= PAD_BTN_ZL;
    if (d[8] & 0x80) btn |= PAD_BTN_R;
    if (len > 9) {
        if (d[9] & 0x01) btn |= PAD_BTN_ZR;
        if (d[9] & 0x02) btn |= PAD_BTN_R3;
        if (d[9] & 0x10) btn |= PAD_BTN_MINUS;
        if (d[9] & 0x80) btn |= PAD_BTN_HOME;
    }
    if (len > 10 && (d[10] & 0x40))
        btn |= PAD_BTN_L3;

    g_pad.l2 = (btn & PAD_BTN_ZL) ? 1.0f : 0.0f;
    g_pad.r2 = (btn & PAD_BTN_ZR) ? 1.0f : 0.0f;
    g_pad.buttons = btn;
    g_pad.raw_lx = lx;
    g_pad.raw_ly = ly;
    g_pad.raw_rx = rx;
    g_pad.raw_ry = ry;
    g_pad.sticks_u12 = 0;
    g_pad.stick_lx = clampf(((float)lx - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_pad.stick_ly = clampf(((float)ly - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_pad.stick_rx = clampf(((float)rx - 128.0f) / 127.0f, -1.0f, 1.0f);
    g_pad.stick_ry = clampf(((float)ry - 128.0f) / 127.0f, -1.0f, 1.0f);
}

static void process_report(const u8 *d, int len, double now)
{
    double prev_ts = g_pad.last_report_ts;
    double dt;

    if (len <= 0)
        return;
    if (len > 64)
        len = 64;

    g_pad.last_report_ts = now;
    g_pad.report_len = len;
    g_pad.last_rid = d[0];
    g_pad.report_count++;
    memcpy(g_pad.raw, d, (size_t)len);
    update_rate(now);

    dt = (prev_ts > 0.0) ? (now - prev_ts) : 0.016;
    if (dt < 0.001) dt = 0.001;
    if (dt > 0.2) dt = 0.2;

    switch (g_pad.kind) {
    case PAD_KIND_SWITCH: {
        u8 rid = d[0];
        if (rid == 0x21) {
            g_pad.cnt_21++;
            if (len >= 15) {
                g_pad.last_ack_ok = (d[13] & 0x80) ? 1 : 0;
                g_pad.last_ack_subcmd = d[14];
                if (g_pad.last_ack_ok)
                    g_pad.ack_count++;
                else
                    g_pad.nack_count++;
            }
            if (len >= 13)
                parse_switch_buttons(d, len);
            g_pad.samples_count = 0;
        } else if (rid == 0x30 || rid == 0x31 || rid == 0x32 || rid == 0x33) {
            g_pad.cnt_30++;
            g_pad.simple_mode = 0;
            parse_switch_buttons(d, len);
            if (len >= 49) {
                int i, any = 0;
                for (i = 0; i < 3; i++) {
                    const u8 *s = d + 13 + i * 12;
                    s16 ax = rd_le16(s + 0);
                    s16 ay = rd_le16(s + 2);
                    s16 az = rd_le16(s + 4);
                    s16 gx = rd_le16(s + 6);
                    s16 gy = rd_le16(s + 8);
                    s16 gz = rd_le16(s + 10);
                    if (ax || ay || az || gx || gy || gz)
                        any = 1;
                    g_pad.samples[i][0] = (float)ax * ACCEL_SCALE;
                    g_pad.samples[i][1] = (float)ay * ACCEL_SCALE;
                    g_pad.samples[i][2] = (float)az * ACCEL_SCALE;
                    g_pad.samples[i][3] = (float)gx * GYRO_SCALE;
                    g_pad.samples[i][4] = (float)gy * GYRO_SCALE;
                    g_pad.samples[i][5] = (float)gz * GYRO_SCALE;
                    if (i == 2) {
                        g_pad.raw_accel[0] = ax;
                        g_pad.raw_accel[1] = ay;
                        g_pad.raw_accel[2] = az;
                        g_pad.raw_gyro[0] = gx;
                        g_pad.raw_gyro[1] = gy;
                        g_pad.raw_gyro[2] = gz;
                        g_pad.accel[0] = g_pad.samples[i][0];
                        g_pad.accel[1] = g_pad.samples[i][1];
                        g_pad.accel[2] = g_pad.samples[i][2];
                        g_pad.gyro[0] = g_pad.samples[i][3];
                        g_pad.gyro[1] = g_pad.samples[i][4];
                        g_pad.gyro[2] = g_pad.samples[i][5];
                    }
                }
                g_pad.has_imu = 1;
                g_pad.samples_count = 3;
                if (any) {
                    g_pad.imu_active = 1;
                    g_pad.imu_zero_time = 0.0f;
                } else if (!g_pad.imu_active) {
                    g_pad.imu_zero_time += (float)dt;
                }
            } else {
                g_pad.samples_count = 0;
            }
        } else if (rid == 0x3F) {
            g_pad.cnt_3f++;
            g_pad.simple_mode = 1;
            g_pad.samples_count = 0;
            parse_switch_simple(d, len);
        } else {
            g_pad.cnt_other++;
            g_pad.samples_count = 0;
        }
        break;
    }
    case PAD_KIND_XINPUT:
        if (len >= 20 && d[0] == 0x00 && d[1] == 0x14) {
            parse_xinput(d, len);
        } else if (len >= 11 && d[0] == 0x07) {
            g_pad.kind = PAD_KIND_DINPUT;
            parse_dinput(d, len);
        } else if (len >= 10 && d[0] == 0x04) {
            g_pad.kind = PAD_KIND_HID04;
            parse_hid04(d, len);
        } else {
            g_pad.cnt_other++;
        }
        break;
    case PAD_KIND_DINPUT:
        if (len >= 11 && d[0] == 0x07)
            parse_dinput(d, len);
        else if (len >= 20 && d[0] == 0x00 && d[1] == 0x14) {
            g_pad.kind = PAD_KIND_XINPUT;
            parse_xinput(d, len);
        } else if (len >= 10 && d[0] == 0x04) {
            g_pad.kind = PAD_KIND_HID04;
            parse_hid04(d, len);
        } else {
            g_pad.cnt_other++;
        }
        break;
    case PAD_KIND_HID04:
        if (len >= 10 && d[0] == 0x04)
            parse_hid04(d, len);
        else if (len >= 20 && d[0] == 0x00 && d[1] == 0x14) {
            g_pad.kind = PAD_KIND_XINPUT;
            parse_xinput(d, len);
        } else if (len >= 11 && d[0] == 0x07) {
            g_pad.kind = PAD_KIND_DINPUT;
            parse_dinput(d, len);
        } else {
            g_pad.cnt_other++;
        }
        break;
    default:
        break;
    }
}

/* Espera un reporte que cumpla el criterio:
 * kind 0: 0x81 con [1]==cmd
 * kind 1: 0x21 con [14]==cmd (1 ACK, -1 NACK)
 * kind 2: cualquier 0x30..0x33 / 0x3F / 0x21
 * Devuelve 1 exito, 0 timeout, -1 NACK, -2 error. */
static int wait_report_match(s32 fd, u8 ep, u16 len, int timeout_ms, int kind, u8 cmd)
{
    double t0 = now_sec();
    for (;;) {
        int el = (int)((now_sec() - t0) * 1000.0);
        int remain = timeout_ms - el;
        int n;
        if (remain <= 0)
            return 0;
        n = sync_wait_report(fd, ep, len, remain);
        if (n == 0)
            return 0;
        if (n < 0)
            return -2;
        if (kind == 0) {
            if (n >= 2 && g_rx_buf[0] == 0x81 && g_rx_buf[1] == cmd)
                return 1;
        } else if (kind == 1) {
            if (n >= 15 && g_rx_buf[0] == 0x21 && g_rx_buf[14] == cmd)
                return (g_rx_buf[13] & 0x80) ? 1 : -1;
        } else {
            u8 rid = g_rx_buf[0];
            if (rid == 0x30 || rid == 0x31 || rid == 0x32 || rid == 0x33 ||
                rid == 0x3F || rid == 0x21)
                return 1;
        }
    }
}

static int switch_send_usb(s32 fd, u8 ep_out, u8 cmd)
{
    memset(g_tx, 0, 64);
    g_tx[0] = 0x80;
    g_tx[1] = cmd;
    DCFlushRange(g_tx, 64);
    return (int)USB_WriteIntrMsg(fd, ep_out, 64, g_tx);
}

static int switch_send_subcmd64(s32 fd, u8 ep_out, u8 counter, u8 subcmd,
                                const u8 *args, int arglen)
{
    static const u8 rumble[8] = { 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40 };
    memset(g_tx, 0, 64);
    g_tx[0] = 0x01;
    g_tx[1] = counter & 0x0F;
    memcpy(g_tx + 2, rumble, 8);
    g_tx[10] = subcmd;
    if (arglen > 38)
        arglen = 38;
    if (arglen > 0 && args)
        memcpy(g_tx + 11, args, (size_t)arglen);
    DCFlushRange(g_tx, 64);
    return (int)USB_WriteIntrMsg(fd, ep_out, 64, g_tx);
}

static int switch_send_subcmd49(s32 fd, u8 ep_out, u8 counter, u8 subcmd,
                                const u8 *args, int arglen)
{
    static const u8 rumble[8] = { 0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40 };
    memset(g_tx, 0, 64);
    g_tx[0] = 0x01;
    g_tx[1] = counter & 0x0F;
    memcpy(g_tx + 2, rumble, 8);
    g_tx[10] = subcmd;
    if (arglen > 38)
        arglen = 38;
    if (arglen > 0 && args)
        memcpy(g_tx + 11, args, (size_t)arglen);
    DCFlushRange(g_tx, 64);
    return (int)USB_WriteIntrMsg(fd, ep_out, 49, g_tx);
}

typedef struct {
    u8 cmd;
    u8 args[4];
    u8 n;
} sw_seq_t;

static const sw_seq_t g_sw_seq[] = {
    { 0x03, { 0x30, 0x00, 0x00, 0x00 }, 1 }, /* modo full */
    { 0x41, { 0x03, 0x00, 0x01, 0x01 }, 4 }, /* IMU +/-2000 dps, +/-8 g */
    { 0x40, { 0x01, 0x00, 0x00, 0x00 }, 1 }, /* activar IMU */
    { 0x48, { 0x01, 0x00, 0x00, 0x00 }, 1 }, /* vibracion on */
    { 0x30, { 0x01, 0x00, 0x00, 0x00 }, 1 }, /* LED jugador 1 */
};

static int switch_handshake64(s32 fd, u8 ep_in, u8 ep_out, pad_state_t *st)
{
    static const u8 cmds[] = { 0x02, 0x03, 0x02, 0x04 };
    int i;
    int counter = 0;
    double t0;
    int got_report = 0;

    /* Iniciar lectura async ANTES de enviar comandos, para no perder
     * reportes que lleguen durante el handshake. */
    if (ensure_read(fd, ep_in, 64) < 0) {
        st->hs_retries++;
        return -1;
    }

    /* Paquetes 0x80 xx de 64 bytes (estilo SDL). El G5 Pro no devuelve
     * 0x81 0x02, asi que no se exige ACK; solo se envian para configurar. */
    for (i = 0; i < 4; i++) {
        switch_send_usb(fd, ep_out, cmds[i]);
        usleep(20000);
    }

    /* Subcomandos de 64 bytes (estilo cIOS fallback B / SDL).
     * No se exige ACK; solo se confirman los reportes 0x30 que llegan
     * despues (se verifica leyendo un reporte al final). */
    for (i = 0; i < (int)(sizeof(g_sw_seq) / sizeof(g_sw_seq[0])); i++) {
        int sr;
        for (;;) {
            sr = switch_send_subcmd64(fd, ep_out, (u8)counter, g_sw_seq[i].cmd,
                                      g_sw_seq[i].args, g_sw_seq[i].n);
            counter = (counter + 1) & 0x0F;
            if (sr >= 0)
                break;
            st->hs_retries++;
            usleep(20000);
        }
        usleep(20000);
    }

    /* Esperar a que lleguen reportes 0x30 (confirmacion de que el IMU esta activo). */
    t0 = now_sec();
    while ((now_sec() - t0) < 2.0) {
        int remain = (int)((2.0 - (now_sec() - t0)) * 1000.0);
        int n;
        u8 rid;
        if (remain < 10)
            remain = 10;
        n = sync_wait_report(fd, ep_in, 64, remain);
        if (n == 0)
            break;
        if (n < 0) {
            /* Re-lanzar lectura y continuar esperando */
            if (ensure_read(fd, ep_in, 64) < 0)
                break;
            continue;
        }
        DCInvalidateRange(g_rx_buf, 64);
        rid = g_rx_buf[0];
        got_report = 1;
        if (rid == 0x30 || rid == 0x31 || rid == 0x32 || rid == 0x33 ||
            rid == 0x3F) {
            st->hs_acks = 1;
            return 0;
        }
        if (rid == 0x21 && n >= 15 && (g_rx_buf[13] & 0x80)) {
            st->ack_count++;
            st->hs_acks++;
            return 0;
        }
        /* Re-lanzar lectura para el siguiente reporte */
        if (ensure_read(fd, ep_in, 64) < 0)
            break;
    }
    return got_report ? 0 : -1;
}

static int switch_handshake2b(s32 fd, u8 ep_in, u8 ep_out, pad_state_t *st)
{
    /* Fallback 2B: mismo enfoque que 64B pero sin paquetes 0x80 previos.
     * No se usa en la practica porque el G5 Pro necesita 64B. */
    return switch_handshake64(fd, ep_in, ep_out, st);
}

static int collect_in_eps(const usb_devdesc *udd, u8 *eps, int max)
{
    int n = 0;
    int c, j, k;
    for (c = 0; c < udd->bNumConfigurations; c++) {
        const usb_configurationdesc *cfg = &udd->configurations[c];
        for (j = 0; j < cfg->bNumInterfaces; j++) {
            const usb_interfacedesc *ifc = &cfg->interfaces[j];
            for (k = 0; k < ifc->bNumEndpoints; k++) {
                const usb_endpointdesc *ep = &ifc->endpoints[k];
                u8 addr = ep->bEndpointAddress;
                int dup = 0, q;
                if (!(addr & 0x80))
                    continue;
                if ((ep->bmAttributes & 0x03) != USB_ENDPOINT_INTERRUPT)
                    continue;
                for (q = 0; q < n; q++) {
                    if (eps[q] == addr) { dup = 1; break; }
                }
                if (!dup && n < max)
                    eps[n++] = addr;
            }
        }
    }
    return n;
}

static void find_switch_eps(const usb_devdesc *udd, int have_desc, u8 *ep_in, u8 *ep_out)
{
    int c, j, k;
    u8 in_hid = 0, in_any = 0, out_any = 0;

    *ep_in = 0x81;
    *ep_out = 0x01;
    if (!have_desc)
        return;
    for (c = 0; c < udd->bNumConfigurations; c++) {
        const usb_configurationdesc *cfg = &udd->configurations[c];
        for (j = 0; j < cfg->bNumInterfaces; j++) {
            const usb_interfacedesc *ifc = &cfg->interfaces[j];
            for (k = 0; k < ifc->bNumEndpoints; k++) {
                const usb_endpointdesc *ep = &ifc->endpoints[k];
                u8 addr = ep->bEndpointAddress;
                if ((ep->bmAttributes & 0x03) != USB_ENDPOINT_INTERRUPT)
                    continue;
                if (addr & 0x80) {
                    if (!in_any)
                        in_any = addr;
                    if (!in_hid && ifc->bInterfaceClass == USB_CLASS_HID)
                        in_hid = addr;
                } else {
                    if (!out_any)
                        out_any = addr;
                }
            }
        }
    }
    if (in_hid) *ep_in = in_hid;
    else if (in_any) *ep_in = in_any;
    if (out_any) *ep_out = out_any;
}

static pad_kind_t classify_dongle(const u8 *d, int len)
{
    if (len >= 20 && d[0] == 0x00 && d[1] == 0x14)
        return PAD_KIND_XINPUT;
    if (len >= 11 && d[0] == 0x07)
        return PAD_KIND_DINPUT;
    if (len >= 10 && d[0] == 0x04)
        return PAD_KIND_HID04;
    return PAD_KIND_NONE;
}

static void close_device(const char *reason)
{
    int was;
    discard_read_state();
    if (g_fd != -1)
        USB_CloseDevice(&g_fd);
    g_fd = -1;
    was = g_pad.connected;
    clear_pad_state();
    if (was) {
        g_pad.reconnects++;
        pad_log("Desconectado: %s", reason);
    }
}

static int open_switch(s32 fd, const usb_devdesc *udd, int have_desc, double now)
{
    u8 ep_in = 0x82, ep_out = 0x02;
    int mode = 1;
    int r;
    int attempt;
    pad_state_t *st = &g_pad;

    /* Endpoints conocidos del Switch Pro (0x82 IN / 0x02 OUT).
     * Si no se pudo leer el descriptor, se usan estos valores por defecto
     * porque 0x81/0x01 no son correctos para este dispositivo. */
    if (have_desc) {
        find_switch_eps(udd, have_desc, &ep_in, &ep_out);
        USB_FreeDescriptors((usb_devdesc *)udd);
    }

    clear_pad_state();
    st->kind = PAD_KIND_SWITCH;
    st->vid = SWITCH_VID;
    st->pid = SWITCH_PID;
    st->ep_in = ep_in;
    st->ep_out = ep_out;

    /* Reintentar handshake varias veces antes de rendirse */
    for (attempt = 0; attempt < 3; attempt++) {
        if (attempt > 0) {
            usleep(200000);
            discard_read_state();
        }
        r = switch_handshake64(fd, ep_in, ep_out, st);
        if (r == 0)
            break;
        pad_log("Switch: intento handshake %d fallo", attempt + 1);
    }
    if (r != 0) {
        pad_log("Switch: handshake fallo despues de 3 intentos");
        return -1;
    }

    g_fd = fd;
    g_last_rx = now;
    g_rate_t0 = 0.0;
    g_rate_n = 0;
    g_err_streak = 0;
    st->connected = 1;
    st->hs_mode = mode;
    st->hs_ok = 1;
    st->battery = -1;
    if (start_async_read(ep_in, 64) != 0) {
        pad_log("Switch: error al iniciar lectura");
        g_fd = -1;
        clear_pad_state();
        return -1;
    }
    pad_log("Switch 057e:2009 ep=%02x/%02x handshake 64B (%d ACK)", ep_in, ep_out,
            st->hs_acks);
    return 0;
}

static int dongle_candidates(const usb_devdesc *udd, int have_desc, u8 *cand, int max)
{
    int n = 0;
    if (have_desc)
        n = collect_in_eps(udd, cand, max);
    if (n == 0) {
        static const u8 fb[] = { 0x81, 0x83, 0x82 };
        int i;
        for (i = 0; i < 3 && i < max; i++)
            cand[i] = fb[i];
        n = 3;
    }
    return n;
}

static int probe_dongle_ep(s32 fd, u8 ep, u16 vid, u16 pid, double now)
{
    int tries;

    for (tries = 0; tries < 2; tries++) {
        int r = sync_wait_report(fd, ep, 32, 110);
        pad_kind_t kind;
        if (r == 0) {
            g_pad.last_error = -2;
            return -1;
        }
        if (r < 0) {
            g_pad.last_error = r;
            return -1;
        }
        kind = classify_dongle(g_rx_buf, r);
        if (kind == PAD_KIND_NONE) {
            g_pad.last_error = -3;
            continue;
        }
        g_fd = fd;
        g_last_rx = now;
        g_rate_t0 = 0.0;
        g_rate_n = 0;
        g_err_streak = 0;
        g_pad.kind = kind;
        g_pad.vid = vid;
        g_pad.pid = pid;
        g_pad.ep_in = ep;
        g_pad.ep_out = 0;
        g_pad.connected = 1;
        g_pad.battery = -1;
        process_report(g_rx_buf, r, now);
        if (start_async_read(ep, 32) != 0) {
            pad_log("Dongle: error al iniciar lectura ep=%02x", ep);
            g_fd = -1;
            clear_pad_state();
            return -1;
        }
        pad_log("%s %04x:%04x ep=%02x len=%d", pad_kind_name(kind), vid, pid, ep, r);
        return 0;
    }
    return -1;
}

static int try_connect(double now)
{
    usb_device_entry *devs;
    u8 count = 0;
    int pass;
    u8 i;
    int found_switch = 0;

    devs = (usb_device_entry *)memalign(32, 16 * sizeof(usb_device_entry));
    if (!devs)
        return -1;
    memset(devs, 0, 16 * sizeof(usb_device_entry));
    if (USB_GetDeviceList(devs, 16, 0, &count) < 0) {
        free(devs);
        return -1;
    }

    /* Pass 0: dispositivos Switch (057E:2009). Si hay uno, solo se intenta
     * Switch (no se pasa al dongle) para no abandonar el modo Switch. */
    for (i = 0; i < count; i++) {
        u16 vid = devs[i].vid;
        u16 pid = devs[i].pid;
        int is_switch = (vid == SWITCH_VID && pid == SWITCH_PID);
        s32 fd = -1;
        usb_devdesc udd;
        int have_desc;

        if (!is_switch)
            continue;
        found_switch = 1;
        if (USB_OpenDevice(devs[i].device_id, vid, pid, &fd) != 0 || fd == -1)
            continue;
        memset(&udd, 0, sizeof(udd));
        have_desc = (USB_GetDescriptors(fd, &udd) == 0) ? 1 : 0;

        {
            int r = open_switch(fd, &udd, have_desc, now);
            if (have_desc)
                USB_FreeDescriptors(&udd);
            if (r == 0) {
                free(devs);
                return 0;
            }
            discard_read_state();
            USB_CloseDevice(&fd);
        }
    }

    /* Si no hay dispositivo Switch, intentar dongles (pass 1) */
    if (!found_switch) {
        for (i = 0; i < count; i++) {
            u16 vid = devs[i].vid;
            u16 pid = devs[i].pid;
            int is_dongle = (vid == G5_VID && (pid == G5_PID_XINPUT || pid == G5_PID_DINPUT));
            s32 fd = -1;
            usb_devdesc udd;
            int have_desc;

            if (!is_dongle)
                continue;
            if (USB_OpenDevice(devs[i].device_id, vid, pid, &fd) != 0 || fd == -1)
                continue;
            memset(&udd, 0, sizeof(udd));
            have_desc = (USB_GetDescriptors(fd, &udd) == 0) ? 1 : 0;

            {
                u8 cand[8];
                int nc = dongle_candidates(&udd, have_desc, cand, 8);
                int ci;
                if (have_desc)
                    USB_FreeDescriptors(&udd);
                for (ci = 0; ci < nc; ci++) {
                    if (ci > 0) {
                        discard_read_state();
                        USB_CloseDevice(&fd);
                        fd = -1;
                        if (USB_OpenDevice(devs[i].device_id, vid, pid, &fd) != 0 || fd == -1)
                            break;
                    }
                    if (probe_dongle_ep(fd, cand[ci], vid, pid, now) == 0) {
                        free(devs);
                        return 0;
                    }
                }
                discard_read_state();
                if (fd != -1)
                    USB_CloseDevice(&fd);
            }
        }
    }

    free(devs);
    return -1;
}

static double rx_timeout(void)
{
    return (g_pad.kind == PAD_KIND_SWITCH) ? 3.0 : 8.0;
}

void pad_init(void)
{
    memset(&g_pad, 0, sizeof(g_pad));
    g_pad.kind = PAD_KIND_NONE;
    g_pad.battery = -1;
    g_usb_inited = 0;
    g_fd = -1;
    g_rx_ret = READ_PENDING;
    g_rx_active = 0;
    g_gen = 1;
    g_last_rx = 0.0;
    g_next_probe = 0.0;
    g_rate_t0 = 0.0;
    g_rate_n = 0;
    g_err_streak = 0;
    g_log_head = 0;
    g_log_count = 0;
}

void pad_shutdown(void)
{
    discard_read_state();
    if (g_fd != -1)
        USB_CloseDevice(&g_fd);
    g_fd = -1;
    if (g_usb_inited) {
        USB_Deinitialize();
        g_usb_inited = 0;
    }
}

void pad_reconnect(void)
{
    if (g_fd != -1 || g_pad.connected) {
        close_device("reconexion manual");
    }
    g_next_probe = 0.0;
    pad_log("Reconectando...");
}

pad_state_t *pad_get(void)
{
    return &g_pad;
}

void pad_poll(void)
{
    double now = now_sec();
    double timeout;

    if (!g_usb_inited) {
        if (USB_Initialize() >= 0) {
            g_usb_inited = 1;
            pad_log("USB inicializado");
        } else {
            g_next_probe = now + 1.0;
            return;
        }
    }

    if (g_fd == -1) {
        if (now >= g_next_probe) {
            if (try_connect(now) != 0)
                g_next_probe = now_sec() + 0.8;
        }
        return;
    }

    if (g_rx_ret == READ_PENDING) {
        timeout = rx_timeout();
        if (now - g_last_rx > timeout) {
            close_device("timeout sin datos");
            g_next_probe = now + 0.4;
        }
        return;
    }

    {
        s32 res = g_rx_ret;
        g_rx_active = 0;
        g_rx_ret = READ_PENDING;
        if (res > 0) {
            int len = (int)res;
            DCInvalidateRange(g_rx_buf, 64);
            if (len > 64)
                len = 64;
            g_last_rx = now;
            g_err_streak = 0;
            process_report(g_rx_buf, len, now);
            if (g_fd != -1) {
                u16 rlen = (g_pad.kind == PAD_KIND_SWITCH) ? 64 : 32;
                int sr = start_async_read(g_pad.ep_in, rlen);
                if (sr != 0) {
                    g_pad.err_count++;
                    g_pad.last_error = sr;
                    close_device("error al relanzar lectura");
                    g_next_probe = now + 0.4;
                }
            }
        } else {
            g_pad.err_count++;
            g_pad.last_error = (int)res;
            g_err_streak++;
            if (g_err_streak >= 8) {
                close_device("errores de lectura");
                g_next_probe = now + 0.4;
            } else {
                u16 rlen = (g_pad.kind == PAD_KIND_SWITCH) ? 64 : 32;
                int sr = start_async_read(g_pad.ep_in, rlen);
                if (sr != 0) {
                    g_pad.err_count++;
                    g_pad.last_error = sr;
                    close_device("error de lectura");
                    g_next_probe = now + 0.4;
                }
            }
        }
    }
}
