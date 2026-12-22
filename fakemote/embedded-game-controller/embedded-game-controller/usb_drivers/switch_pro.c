#include "driver_api.h"
#include "utils.h"

/*
 * Machenike G5 Pro en modo Switch (dongle 057e:2009), protocolo Switch Pro.
 * Basado en el protocolo verificado del repo del usuario:
 * https://github.com/Lolovonito/machenike-g5-pro-gyro-pc
 * Coexiste con el driver XInput/DInput (2345:e02f/e02e); no lo modifica.
 */

#define SWITCH_PRO_VID 0x057e
#define SWITCH_PRO_PID 0x2009

/* TEMP: HOME (bit 12 -> GUIDE) desmapeado por completo para que Fn+Home del
 * G5 Pro active el giro sin pulsar HOME en el cIOS. Restaurar al terminar. */

#define SW_RID_CMD 0x01
#define SW_RID_FULL 0x30
#define SW_RID_SIMPLE 0x3f

/* El dongle G5 Pro en Modo Switch expone EP IN 0x82 / EP OUT 0x02
 * (verificado en Wii IOS 58: HID if#0, ep=0x82 IN, ep=0x02 OUT).
 * Un Switch Pro original usa 0x81/0x01. */
#define SW_EP_IN  (EGC_USB_ENDPOINT_IN | 2)
#define SW_EP_OUT (EGC_USB_ENDPOINT_OUT | 2)

#define SW_STEP_USB1 0
#define SW_STEP_USB2 1
#define SW_STEP_USB3 2
#define SW_STEP_USB4 3
#define SW_STEP_SUB0 4
#define SW_STEP_SUB1 5
#define SW_STEP_SUB2 6
#define SW_STEP_SUB3 7
#define SW_STEP_SUB4 8
#define SW_STEP_DONE 9

struct switch_pro_priv_t {
    u8 packet_num;
    u8 init_step;
    u8 init_tries;
    u8 wait_ticks;
    u8 gyro_seq;
    bool got_full;
    bool in_pending;
    bool initialized;
};

_Static_assert(sizeof(struct switch_pro_priv_t) <= EGC_INPUT_DEVICE_PRIVATE_DATA_SIZE,
               "switch_pro_priv_t too large");

static const egc_device_id_t s_device_ids[] = {
    {SWITCH_PRO_VID, SWITCH_PRO_PID},
};

static const egc_device_description_t s_device_description = {
    .available_buttons = BIT(EGC_GAMEPAD_BUTTON_SOUTH) | BIT(EGC_GAMEPAD_BUTTON_EAST) |
                         BIT(EGC_GAMEPAD_BUTTON_WEST) | BIT(EGC_GAMEPAD_BUTTON_NORTH) |
                         BIT(EGC_GAMEPAD_BUTTON_DPAD_UP) | BIT(EGC_GAMEPAD_BUTTON_DPAD_DOWN) |
                         BIT(EGC_GAMEPAD_BUTTON_DPAD_LEFT) | BIT(EGC_GAMEPAD_BUTTON_DPAD_RIGHT) |
                         BIT(EGC_GAMEPAD_BUTTON_LEFT_SHOULDER) |
                         BIT(EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER) |
                         BIT(EGC_GAMEPAD_BUTTON_LEFT_PADDLE1) |
                         BIT(EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1) |
                         BIT(EGC_GAMEPAD_BUTTON_LEFT_STICK) |
                         BIT(EGC_GAMEPAD_BUTTON_RIGHT_STICK) | BIT(EGC_GAMEPAD_BUTTON_START) |
                         BIT(EGC_GAMEPAD_BUTTON_BACK) | BIT(EGC_GAMEPAD_BUTTON_GUIDE) |
                         BIT(EGC_GAMEPAD_BUTTON_MISC1),
    .available_axes = BIT(EGC_GAMEPAD_AXIS_LEFTX) | BIT(EGC_GAMEPAD_AXIS_LEFTY) |
                      BIT(EGC_GAMEPAD_AXIS_RIGHTX) | BIT(EGC_GAMEPAD_AXIS_RIGHTY),
    .type = EGC_DEVICE_TYPE_GAMEPAD,
    .vendor_id = SWITCH_PRO_VID,
    .product_id = SWITCH_PRO_PID,
    .num_touch_points = 0,
    .num_leds = 0,
    .num_accelerometers = 1,
    .num_gyroscopes = 1,
    .has_rumble = false,
};

static inline struct switch_pro_priv_t *switch_pro_priv(egc_input_device_t *device)
{
    return (struct switch_pro_priv_t *)device->private_data;
}

static inline s16 sw_stick_axis(u16 raw)
{
    return (s16)((s32)raw - 2048) * 16;
}

static inline s16 sw_accel_to_wii(s32 raw)
{
    /* Switch: 4096 LSB/g. Wiimote 10-bit: 0x200 = 0g, 0x268 ~= 1g (104 cuentas/g). */
    s32 v = 0x200 + (raw * 104) / 4096;
    if (v < 0)
        v = 0;
    if (v > 0x3FF)
        v = 0x3FF;
    return (s16)v;
}

static void switch_pro_request_data(egc_input_device_t *device);
static void intr_transfer_cb(egc_usb_transfer_t *transfer);

__attribute__((optimize("Os")))
static bool switch_pro_report_input(egc_input_device_t *device, const u8 *d, u16 len)
{
    struct egc_input_state_t state;
    u32 b;
    s16 ax, ay, az;
    u16 lx, ly, rx, ry;
    const u8 *s;

    if (len < 13)
        return false;

    if (d[0] == 0x21)
        return false;

    memset(&state, 0, sizeof(state));

    if (d[0] == SW_RID_SIMPLE && len >= 12) {
        /* Fallback simple HID: botones + sticks 16-bit (sin IMU). */
        b = d[3] | ((u32)d[4] << 8) | ((u32)d[5] << 16);
        state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTX] = (s16)(d[6] | (d[7] << 8));
        state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTY] = (s16)(d[8] | (d[9] << 8));
        state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTX] = (s16)(d[10] | (d[11] << 8));
        state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTY] = 0;
    } else if ((d[0] == SW_RID_FULL || d[0] == 0x31 || d[0] == 0x32 || d[0] == 0x33) &&
               len >= 13) {
        b = d[3] | ((u32)d[4] << 8) | ((u32)d[5] << 16);

        lx = (u16)(d[6] | ((d[7] & 0x0F) << 8));
        ly = (u16)((d[7] >> 4) | (d[8] << 4));
        rx = (u16)(d[9] | ((d[10] & 0x0F) << 8));
        ry = (u16)((d[10] >> 4) | (d[11] << 4));

        state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTX] = sw_stick_axis(lx);
        state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTY] = sw_stick_axis(ly);
        state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTX] = sw_stick_axis(rx);
        state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTY] = sw_stick_axis(ry);

        if (len >= 49) {
            /* 3 muestras IMU de 12 B (offset 13, 25, 37): promediar giroscopio
             * y usar acelerómetro de la muestra más reciente (muestra 2). */
            s32 gx_sum = 0, gy_sum = 0, gz_sum = 0;
            for (int i = 0; i < 3; i++) {
                s = &d[13 + i * 12];
                gx_sum += (s16)(s[6] | (s[7] << 8));
                gy_sum += (s16)(s[8] | (s[9] << 8));
                gz_sum += (s16)(s[10] | (s[11] << 8));
            }
            state.gamepad.gyro.x = (s16)(gx_sum / 3);
            state.gamepad.gyro.y = (s16)(gy_sum / 3);
            state.gamepad.gyro.z = (s16)(gz_sum / 3);
            {
                struct switch_pro_priv_t *priv = switch_pro_priv(device);
                priv->gyro_seq = (priv->gyro_seq == 255) ? 1 : (u8)(priv->gyro_seq + 1);
                state.gamepad.gyro.seq = priv->gyro_seq;
            }

            s = &d[37];
            ax = (s16)(s[0] | (s[1] << 8));
            ay = (s16)(s[2] | (s[3] << 8));
            az = (s16)(s[4] | (s[5] << 8));
            /* Mapeo a ejes Wiimote normal (puntero recto en USB Loader GX).
             * En modo lateral/volante, input_device.c rota este acelerómetro 90°. */
            state.gamepad.accelerometer[0].x = sw_accel_to_wii(-(s32)ay);
            state.gamepad.accelerometer[0].y = sw_accel_to_wii((s32)ax);
            state.gamepad.accelerometer[0].z = sw_accel_to_wii((s32)az);
        }
    } else {
        return false;
    }

    if (b & BIT(0))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_WEST);
    if (b & BIT(1))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_NORTH);
    if (b & BIT(2))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_SOUTH);
    if (b & BIT(3))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_EAST);
    if (b & BIT(6))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    if (b & BIT(7))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1);
    if (b & BIT(8))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_BACK);
    if (b & BIT(9))  state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_START);
    if (b & BIT(10)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_RIGHT_STICK);
    if (b & BIT(11)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_LEFT_STICK);
    if (b & BIT(12)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_GUIDE);
    if (b & BIT(13)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_MISC1);
    if (b & BIT(16)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_DOWN);
    if (b & BIT(17)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_UP);
    if (b & BIT(18)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_RIGHT);
    if (b & BIT(19)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_LEFT);
    if (b & BIT(22)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_LEFT_SHOULDER);
    if (b & BIT(23)) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_LEFT_PADDLE1);

    egc_device_driver_report_input(device, &state);
    return d[0] == SW_RID_FULL || d[0] == 0x31 || d[0] == 0x32 || d[0] == 0x33;
}

static void intr_transfer_cb(egc_usb_transfer_t *transfer)
{
    egc_input_device_t *device = transfer->device;
    struct switch_pro_priv_t *priv = switch_pro_priv(device);

    priv->in_pending = false;

    if (transfer->status == EGC_USB_TRANSFER_STATUS_COMPLETED && transfer->length > 0) {
        if (transfer->length >= 2 && transfer->data[0] == 0x81 && transfer->data[1] == 0x01 &&
            priv->init_step == SW_STEP_DONE) {
            priv->got_full = false;
            priv->init_step = SW_STEP_USB1;
            priv->wait_ticks = 0;
            egc_device_driver_set_timer(device, 50 * 1000, 50 * 1000);
        } else if (switch_pro_report_input(device, transfer->data, transfer->length)) {
            priv->got_full = true;
        }
    }

    if (transfer->status != EGC_USB_TRANSFER_STATUS_UNSET)
        switch_pro_request_data(device);
}

static void switch_pro_request_data(egc_input_device_t *device)
{
    struct switch_pro_priv_t *priv = switch_pro_priv(device);
    if (priv->in_pending)
        return;
    if (egc_device_driver_issue_intr_transfer_async(device, SW_EP_IN, NULL,
                                                    64, intr_transfer_cb)) {
        priv->in_pending = true;
    } else {
        /* Nunca usar repeat=0 porque mataría el timer del handshake. */
        egc_device_driver_set_timer(device, 50 * 1000, 50 * 1000);
    }
}

static void out_transfer_cb(egc_usb_transfer_t *transfer)
{
    (void)transfer;
}

static bool switch_pro_send_raw(egc_input_device_t *device, const u8 *buf, u16 len)
{
    return egc_device_driver_issue_intr_transfer_async(device, SW_EP_OUT, (void *)buf,
                                                       len, out_transfer_cb) != NULL;
}

static bool switch_pro_send_subcmd(egc_input_device_t *device, u8 subcmd, const u8 *args, u8 len)
{
    struct switch_pro_priv_t *priv = switch_pro_priv(device);
    u8 buf[49];
    static const u8 rumble_neutral[8] = {0x00, 0x01, 0x40, 0x40, 0x00, 0x01, 0x40, 0x40};

    memset(buf, 0, sizeof(buf));
    buf[0] = SW_RID_CMD;
    buf[1] = priv->packet_num++;
    memcpy(&buf[2], rumble_neutral, 8);
    buf[10] = subcmd;
    if (len > 0 && args) {
        if (len > 38)
            len = 38;
        memcpy(&buf[11], args, len);
    }
    return switch_pro_send_raw(device, buf, sizeof(buf));
}

static bool switch_pro_send_usb_cmd(egc_input_device_t *device, u8 cmd)
{
    u8 buf[2] = {0x80, cmd};
    return switch_pro_send_raw(device, buf, sizeof(buf));
}

__attribute__((optimize("Os")))
static bool switch_pro_driver_ops_timer(egc_input_device_t *device)
{
    struct switch_pro_priv_t *priv = switch_pro_priv(device);
    static const u8 imu_sens[4] = {0x03, 0x00, 0x01, 0x01};
    static const u8 on = 0x01;
    static const u8 full = 0x30;

    if (!priv->in_pending)
        switch_pro_request_data(device);

    if (priv->init_step < SW_STEP_DONE) {
        bool sent = false;
        switch (priv->init_step) {
        case SW_STEP_USB1:
            sent = switch_pro_send_usb_cmd(device, 0x02);
            break;
        case SW_STEP_USB2:
            sent = switch_pro_send_usb_cmd(device, 0x03);
            break;
        case SW_STEP_USB3:
            sent = switch_pro_send_usb_cmd(device, 0x02);
            break;
        case SW_STEP_USB4:
            sent = switch_pro_send_usb_cmd(device, 0x04);
            break;
        case SW_STEP_SUB0:
            sent = switch_pro_send_subcmd(device, 0x03, &full, 1);
            break;
        case SW_STEP_SUB1:
            sent = switch_pro_send_subcmd(device, 0x41, imu_sens, sizeof(imu_sens));
            break;
        case SW_STEP_SUB2:
            sent = switch_pro_send_subcmd(device, 0x40, &on, 1);
            break;
        case SW_STEP_SUB3:
            sent = switch_pro_send_subcmd(device, 0x48, &on, 1);
            break;
        case SW_STEP_SUB4:
            sent = switch_pro_send_subcmd(device, 0x30, &on, 1);
            break;
        default:
            sent = true;
            break;
        }
        if (sent) {
            priv->init_step++;
            if (priv->init_step >= SW_STEP_DONE)
                priv->wait_ticks = 30;
        }
        return true;
    }

    if (priv->wait_ticks > 0) {
        priv->wait_ticks--;
        if (priv->wait_ticks > 0)
            return true;
        if (!priv->got_full) {
            priv->init_tries++;
            priv->init_step = SW_STEP_USB1;
            return true;
        }
    }

    return !priv->in_pending || !priv->got_full;
}

static bool switch_pro_driver_ops_probe(u16 vid, u16 pid)
{
    return egc_device_driver_is_compatible(vid, pid, s_device_ids, ARRAY_SIZE(s_device_ids));
}

static int switch_pro_driver_ops_init(egc_input_device_t *device, u16 vid, u16 pid)
{
    struct switch_pro_priv_t *priv = switch_pro_priv(device);

    (void)vid;
    (void)pid;

    device->desc = &s_device_description;
    /* egc_input_device_resume() vuelve a llamar init() sobre un dispositivo ya
     * activo; no duplicar transfers IN ni resetear un handshake sano. */
    if (priv->initialized && priv->in_pending && priv->got_full)
        return 0;
    if (!priv->initialized) {
        memset(priv, 0, sizeof(*priv));
        priv->initialized = true;
    } else if (!priv->got_full) {
        priv->init_step = SW_STEP_USB1;
        priv->wait_ticks = 0;
    }

    switch_pro_request_data(device);
    egc_device_driver_set_timer(device, 50 * 1000, 50 * 1000);
    return 0;
}

static int switch_pro_driver_ops_disconnect(egc_input_device_t *device)
{
    struct switch_pro_priv_t *priv = switch_pro_priv(device);
    priv->in_pending = false;
    priv->got_full = false;
    priv->initialized = false;
    return 0;
}

const egc_device_driver_t switch_pro_usb_device_driver = {
    .probe = switch_pro_driver_ops_probe,
    .init = switch_pro_driver_ops_init,
    .disconnect = switch_pro_driver_ops_disconnect,
    .set_leds = NULL,
    .set_rumble = NULL,
    .timer = switch_pro_driver_ops_timer,
};
