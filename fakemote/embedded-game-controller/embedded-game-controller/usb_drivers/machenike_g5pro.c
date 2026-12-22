#include "driver_api.h"
#include "utils.h"

/* Mode 1: DInput HID (2345:e02e) - 11 bytes, Report ID 0x07 */
struct g5pro_hid_report {
    u8 report_id; /* 0x07 */
    u8 left_x;
    u8 left_y;
    u8 right_x;
    u8 right_y;
    u8 hat;       /* low nibble: 0..7 D-Pad, 8/0xF neutral */
    u8 buttons_lo;
    u8 buttons_hi;
    u8 r2_analog;
    u8 l2_analog;
    u8 padding;
} ATTRIBUTE_PACKED;

struct g5pro_xinput_report {
    u8 msg_type;       /* 0x00 */
    u8 msg_len;        /* 0x14 (20) */
    u8 dpad_buttons;   /* 0x01 UP 0x02 DOWN 0x04 LEFT 0x08 RIGHT
                          0x10 START 0x20 BACK 0x40 L3 0x80 R3 */
    u8 face_buttons;   /* 0x01 L1 0x02 R1 0x04 HOME
                          A/B y X/Y invertidos (tipo Switch):
                          0x10 B 0x20 A 0x40 Y 0x80 X */
    u8 trigger_l;      /* L2 analógico 0..255 */
    u8 trigger_r;      /* R2 analógico 0..255 */
    u8 lx_lo, lx_hi;
    u8 ly_lo, ly_hi;
    u8 rx_lo, rx_hi;
    u8 ry_lo, ry_hi;
    u8 reserved[6];
} ATTRIBUTE_PACKED;

struct g5pro_priv_t {
    bool is_xinput;
};
static_assert(sizeof(struct g5pro_priv_t) <= EGC_INPUT_DEVICE_PRIVATE_DATA_SIZE);

enum g5pro_buttons_e {
    G5_BTN_SOUTH = 0,
    G5_BTN_EAST,
    G5_BTN_C,
    G5_BTN_NORTH,
    G5_BTN_WEST,
    G5_BTN_Z,
    G5_BTN_L1,
    G5_BTN_R1,
    G5_BTN_L2,
    G5_BTN_R2,
    G5_BTN_BACK,
    G5_BTN_START,
    G5_BTN_HOME,
    G5_BTN_L3,
    G5_BTN_R3,
    G5_BTN_EXTRA,
    G5_BTN_UP,
    G5_BTN_DOWN,
    G5_BTN_LEFT,
    G5_BTN_RIGHT,
    G5_BTN_COUNT
};

static const egc_gamepad_button_e s_button_map[G5_BTN_COUNT] = {
    [G5_BTN_SOUTH] = EGC_GAMEPAD_BUTTON_SOUTH,
    [G5_BTN_EAST]  = EGC_GAMEPAD_BUTTON_EAST,
    [G5_BTN_NORTH] = EGC_GAMEPAD_BUTTON_NORTH,
    [G5_BTN_WEST]  = EGC_GAMEPAD_BUTTON_WEST,
    [G5_BTN_L1]    = EGC_GAMEPAD_BUTTON_LEFT_SHOULDER,
    [G5_BTN_R1]    = EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    [G5_BTN_L2]    = EGC_GAMEPAD_BUTTON_LEFT_PADDLE1,
    [G5_BTN_R2]    = EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1,
    [G5_BTN_BACK]  = EGC_GAMEPAD_BUTTON_BACK,
    [G5_BTN_START] = EGC_GAMEPAD_BUTTON_START,
    [G5_BTN_HOME]  = EGC_GAMEPAD_BUTTON_GUIDE,
    [G5_BTN_L3]    = EGC_GAMEPAD_BUTTON_LEFT_STICK,
    [G5_BTN_R3]    = EGC_GAMEPAD_BUTTON_RIGHT_STICK,
    [G5_BTN_UP]    = EGC_GAMEPAD_BUTTON_DPAD_UP,
    [G5_BTN_DOWN]  = EGC_GAMEPAD_BUTTON_DPAD_DOWN,
    [G5_BTN_LEFT]  = EGC_GAMEPAD_BUTTON_DPAD_LEFT,
    [G5_BTN_RIGHT] = EGC_GAMEPAD_BUTTON_DPAD_RIGHT,
};

static const egc_device_description_t s_device_description = {
    .vendor_id = 0x2345,
    .product_id = 0xe02f,
    .available_buttons =
        BIT(EGC_GAMEPAD_BUTTON_DPAD_UP) |
        BIT(EGC_GAMEPAD_BUTTON_DPAD_DOWN) |
        BIT(EGC_GAMEPAD_BUTTON_DPAD_LEFT) |
        BIT(EGC_GAMEPAD_BUTTON_DPAD_RIGHT) |
        BIT(EGC_GAMEPAD_BUTTON_NORTH) |
        BIT(EGC_GAMEPAD_BUTTON_EAST) |
        BIT(EGC_GAMEPAD_BUTTON_SOUTH) |
        BIT(EGC_GAMEPAD_BUTTON_WEST) |
        BIT(EGC_GAMEPAD_BUTTON_LEFT_SHOULDER) |
        BIT(EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER) |
        BIT(EGC_GAMEPAD_BUTTON_LEFT_PADDLE1) |
        BIT(EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1) |
        BIT(EGC_GAMEPAD_BUTTON_BACK) |
        BIT(EGC_GAMEPAD_BUTTON_START) |
        BIT(EGC_GAMEPAD_BUTTON_GUIDE) |
        BIT(EGC_GAMEPAD_BUTTON_LEFT_STICK) |
        BIT(EGC_GAMEPAD_BUTTON_RIGHT_STICK),
    .available_axes =
        BIT(EGC_GAMEPAD_AXIS_LEFTX) |
        BIT(EGC_GAMEPAD_AXIS_LEFTY) |
        BIT(EGC_GAMEPAD_AXIS_RIGHTX) |
        BIT(EGC_GAMEPAD_AXIS_RIGHTY),
    .type = EGC_DEVICE_TYPE_GAMEPAD,
    .num_touch_points = 0,
    .num_leds = 0,
    .num_accelerometers = 0,
    .has_rumble = false,
};

static int g5pro_request_data(egc_input_device_t *device);

static inline s16 read_le16(u8 lo, u8 hi)
{
    return (s16)((u16)lo | ((u16)hi << 8));
}

static inline u32 hat_to_bits(u8 hat)
{
    switch (hat & 0x0f) {
    case 0: return BIT(G5_BTN_UP);
    case 1: return BIT(G5_BTN_UP) | BIT(G5_BTN_RIGHT);
    case 2: return BIT(G5_BTN_RIGHT);
    case 3: return BIT(G5_BTN_RIGHT) | BIT(G5_BTN_DOWN);
    case 4: return BIT(G5_BTN_DOWN);
    case 5: return BIT(G5_BTN_DOWN) | BIT(G5_BTN_LEFT);
    case 6: return BIT(G5_BTN_LEFT);
    case 7: return BIT(G5_BTN_LEFT) | BIT(G5_BTN_UP);
    default: return 0;
    }
}

static void parse_xinput_report(egc_input_device_t *device, const u8 *data, u16 len)
{
    if (len < sizeof(struct g5pro_xinput_report))
        return;
    const struct g5pro_xinput_report *r = (const void *)data;
    if (r->msg_type != 0x00 || r->msg_len < 0x14)
        return;

    u32 b = 0;
    if (r->dpad_buttons & 0x01) b |= BIT(G5_BTN_UP);
    if (r->dpad_buttons & 0x02) b |= BIT(G5_BTN_DOWN);
    if (r->dpad_buttons & 0x04) b |= BIT(G5_BTN_LEFT);
    if (r->dpad_buttons & 0x08) b |= BIT(G5_BTN_RIGHT);
    if (r->dpad_buttons & 0x10) b |= BIT(G5_BTN_START);
    if (r->dpad_buttons & 0x20) b |= BIT(G5_BTN_BACK);
    if (r->dpad_buttons & 0x40) b |= BIT(G5_BTN_L3);
    if (r->dpad_buttons & 0x80) b |= BIT(G5_BTN_R3);

    if (r->face_buttons & 0x01) b |= BIT(G5_BTN_L1);
    if (r->face_buttons & 0x02) b |= BIT(G5_BTN_R1);
    if (r->face_buttons & 0x04) b |= BIT(G5_BTN_HOME);
    /* El dongle entrega A/B y X/Y intercambiados: mapear botones físicos. */
    if (r->face_buttons & 0x10) b |= BIT(G5_BTN_EAST);  /* B físico */
    if (r->face_buttons & 0x20) b |= BIT(G5_BTN_SOUTH); /* A físico */
    if (r->face_buttons & 0x40) b |= BIT(G5_BTN_NORTH); /* Y físico */
    if (r->face_buttons & 0x80) b |= BIT(G5_BTN_WEST);  /* X físico */

    if (r->trigger_l > 64) b |= BIT(G5_BTN_L2);
    if (r->trigger_r > 64) b |= BIT(G5_BTN_R2);

    struct egc_input_state_t state;
    state.gamepad.buttons = egc_device_driver_map_buttons(b, G5_BTN_COUNT, s_button_map);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTX] = read_le16(r->lx_lo, r->lx_hi);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTY] = read_le16(r->ly_lo, r->ly_hi);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTX] = read_le16(r->rx_lo, r->rx_hi);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTY] = read_le16(r->ry_lo, r->ry_hi);
    egc_device_driver_report_input(device, &state);
}

static void parse_hid_report_04(egc_input_device_t *device, const u8 *buf, u16 len)
{
    if (len < 10 || buf[0] != 0x04)
        return;

    struct egc_input_state_t state;
    memset(&state, 0, sizeof(state));

    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTX] = (s16)((int)buf[3] * 257 - 32768);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTY] = (s16)((int)(255 - buf[4]) * 257 - 32768);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTX] = (s16)((int)buf[5] * 257 - 32768);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTY] = (s16)((int)(255 - buf[6]) * 257 - 32768);

    if (buf[7] & 0x01) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_SOUTH);
    if (buf[7] & 0x02) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_EAST);
    if (buf[7] & 0x04) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_WEST);
    if (buf[7] & 0x08) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_NORTH);
    if (buf[7] & 0x40) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_LEFT);
    if (buf[7] & 0x80) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_RIGHT);

    if (buf[8] & 0x01) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_UP);
    if (buf[8] & 0x02) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_DPAD_DOWN);
    if (buf[8] & 0x08) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_START);
    if (buf[8] & 0x10) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_LEFT_SHOULDER);
    if (buf[8] & 0x20) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_LEFT_PADDLE1);
    if (buf[8] & 0x80) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER);

    if (len > 9) {
        if (buf[9] & 0x01) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1);
        if (buf[9] & 0x02) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_RIGHT_STICK);
        if (buf[9] & 0x10) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_BACK);
        if (buf[9] & 0x80) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_GUIDE);
    }

    if (len > 10) {
        if (buf[10] & 0x40) state.gamepad.buttons |= BIT(EGC_GAMEPAD_BUTTON_LEFT_STICK);
    }

    egc_device_driver_report_input(device, &state);
}

static void parse_hid_report(egc_input_device_t *device, const u8 *data, u16 len)
{
    if (len >= 10 && data[0] == 0x04) {
        parse_hid_report_04(device, data, len);
        return;
    }
    if (len < sizeof(struct g5pro_hid_report))
        return;
    const struct g5pro_hid_report *r = (const void *)data;
    if (r->report_id != 0x07)
        return;

    u32 buttons = (r->buttons_lo | ((u32)r->buttons_hi << 8));
    buttons |= hat_to_bits(r->hat);
    if (r->l2_analog > 64) buttons |= BIT(G5_BTN_L2);
    if (r->r2_analog > 64) buttons |= BIT(G5_BTN_R2);

    struct egc_input_state_t state;
    memset(&state, 0, sizeof(state));
    state.gamepad.buttons = egc_device_driver_map_buttons(buttons, G5_BTN_COUNT, s_button_map);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTX] = egc_u8_to_s16(r->left_x);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTY] = egc_u8_to_s16(r->left_y);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTX] = egc_u8_to_s16(r->right_x);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTY] = egc_u8_to_s16(r->right_y);
    egc_device_driver_report_input(device, &state);
}

/* No enviar handshake por ep 0x01: el dongle ya entrega XInput y el write
 * devuelve -5 (igual que en wii-debug-server 0.10.3 sin handshake). */
static int g5pro_request_data(egc_input_device_t *device);

static void intr_transfer_cb(egc_usb_transfer_t *transfer)
{
    egc_input_device_t *device = transfer->device;
    struct g5pro_priv_t *priv = (struct g5pro_priv_t *)device->private_data;

    if (transfer->status == EGC_USB_TRANSFER_STATUS_COMPLETED && transfer->data) {
        const u8 *d = transfer->data;
        if (transfer->length >= 2 && d[0] == 0x00 && d[1] == 0x14) {
            priv->is_xinput = true;
            parse_xinput_report(device, d, transfer->length);
        } else {
            priv->is_xinput = false;
            parse_hid_report(device, d, transfer->length);
        }
    }

    if (g5pro_request_data(device) != 0) {
        egc_device_driver_set_timer(device, 10000, 0);
    }
}

static int g5pro_request_data(egc_input_device_t *device)
{
    const egc_usb_transfer_t *transfer = egc_device_driver_issue_intr_transfer_async(
        device, EGC_USB_ENDPOINT_IN | 1, NULL, 32, intr_transfer_cb);
    return transfer != NULL ? 0 : -1;
}

static bool g5pro_driver_ops_probe(u16 vid, u16 pid)
{
    static const egc_device_id_t compatible[] = {
        { 0x2345, 0xe02e },
        { 0x2345, 0xe02f },
        { 0x0079, 0x181c },
    };
    return egc_device_driver_is_compatible(vid, pid, compatible, ARRAY_SIZE(compatible));
}

static int g5pro_driver_ops_init(egc_input_device_t *device, u16 vid, u16 pid)
{
    struct g5pro_priv_t *priv = (struct g5pro_priv_t *)device->private_data;
    (void)vid;
    (void)pid;
    priv->is_xinput = false;
    device->desc = &s_device_description;
    g5pro_request_data(device);
    return 0;
}

static bool g5pro_driver_ops_timer(egc_input_device_t *device)
{
    if (g5pro_request_data(device) != 0) {
        return true;
    }
    return false;
}

const egc_device_driver_t g5pro_usb_device_driver = {
    .probe = g5pro_driver_ops_probe,
    .init = g5pro_driver_ops_init,
    .timer = g5pro_driver_ops_timer,
};
