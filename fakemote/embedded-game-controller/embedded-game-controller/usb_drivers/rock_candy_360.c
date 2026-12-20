#include "driver_api.h"
#include "utils.h"

enum rc_buttons_e {
    RC_BTN_SOUTH = 0,
    RC_BTN_EAST,
    RC_BTN_NORTH,
    RC_BTN_WEST,
    RC_BTN_L1,
    RC_BTN_R1,
    RC_BTN_L2,
    RC_BTN_R2,
    RC_BTN_BACK,
    RC_BTN_START,
    RC_BTN_HOME,
    RC_BTN_L3,
    RC_BTN_R3,
    RC_BTN_UP,
    RC_BTN_DOWN,
    RC_BTN_LEFT,
    RC_BTN_RIGHT,
    RC_BTN_COUNT
};

static const egc_gamepad_button_e s_button_map[RC_BTN_COUNT] = {
    [RC_BTN_SOUTH] = EGC_GAMEPAD_BUTTON_SOUTH,
    [RC_BTN_EAST]  = EGC_GAMEPAD_BUTTON_EAST,
    [RC_BTN_NORTH] = EGC_GAMEPAD_BUTTON_NORTH,
    [RC_BTN_WEST]  = EGC_GAMEPAD_BUTTON_WEST,
    [RC_BTN_L1]    = EGC_GAMEPAD_BUTTON_LEFT_SHOULDER,
    [RC_BTN_R1]    = EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    [RC_BTN_L2]    = EGC_GAMEPAD_BUTTON_LEFT_PADDLE1,
    [RC_BTN_R2]    = EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1,
    [RC_BTN_BACK]  = EGC_GAMEPAD_BUTTON_BACK,
    [RC_BTN_START] = EGC_GAMEPAD_BUTTON_START,
    [RC_BTN_HOME]  = EGC_GAMEPAD_BUTTON_GUIDE,
    [RC_BTN_L3]    = EGC_GAMEPAD_BUTTON_LEFT_STICK,
    [RC_BTN_R3]    = EGC_GAMEPAD_BUTTON_RIGHT_STICK,
    [RC_BTN_UP]    = EGC_GAMEPAD_BUTTON_DPAD_UP,
    [RC_BTN_DOWN]  = EGC_GAMEPAD_BUTTON_DPAD_DOWN,
    [RC_BTN_LEFT]  = EGC_GAMEPAD_BUTTON_DPAD_LEFT,
    [RC_BTN_RIGHT] = EGC_GAMEPAD_BUTTON_DPAD_RIGHT,
};

static const egc_device_description_t s_device_description = {
    .vendor_id = 0x0E6F,
    .product_id = 0x011F,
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
        BIT(EGC_GAMEPAD_AXIS_RIGHTY) |
        BIT(EGC_GAMEPAD_AXIS_LEFT_TRIGGER) |
        BIT(EGC_GAMEPAD_AXIS_RIGHT_TRIGGER),
    .type = EGC_DEVICE_TYPE_GAMEPAD,
    .num_touch_points = 0,
    .num_leds = 4,
    .num_accelerometers = 0,
    .has_rumble = true,
};

static int rc_request_data(egc_input_device_t *device);
static void rc_send_led(egc_input_device_t *device);

static void parse_xinput_report(egc_input_device_t *device, const u8 *data, u16 len)
{
    if (len < 20) return;

    u16 btn_low = data[2];
    u16 btn_high = data[3];
    u32 buttons = 0;

    if (btn_low & 0x01) buttons |= BIT(RC_BTN_UP);
    if (btn_low & 0x02) buttons |= BIT(RC_BTN_DOWN);
    if (btn_low & 0x04) buttons |= BIT(RC_BTN_LEFT);
    if (btn_low & 0x08) buttons |= BIT(RC_BTN_RIGHT);
    if (btn_low & 0x10) buttons |= BIT(RC_BTN_START);
    if (btn_low & 0x20) buttons |= BIT(RC_BTN_BACK);
    if (btn_low & 0x40) buttons |= BIT(RC_BTN_L3);
    if (btn_low & 0x80) buttons |= BIT(RC_BTN_R3);

    if (btn_high & 0x01) buttons |= BIT(RC_BTN_L1);
    if (btn_high & 0x02) buttons |= BIT(RC_BTN_R1);
    if (btn_high & 0x04) buttons |= BIT(RC_BTN_HOME);
    if (btn_high & 0x10) buttons |= BIT(RC_BTN_SOUTH);
    if (btn_high & 0x20) buttons |= BIT(RC_BTN_EAST);
    if (btn_high & 0x40) buttons |= BIT(RC_BTN_WEST);
    if (btn_high & 0x80) buttons |= BIT(RC_BTN_NORTH);

    if (data[4] > 64) buttons |= BIT(RC_BTN_L2);
    if (data[5] > 64) buttons |= BIT(RC_BTN_R2);

    struct egc_input_state_t state;
    memset(&state, 0, sizeof(state));
    state.gamepad.buttons = egc_device_driver_map_buttons(buttons, RC_BTN_COUNT, s_button_map);
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTX] = (s16)(data[6] | (data[7] << 8));
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFTY] = (s16)(data[8] | (data[9] << 8));
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTX] = (s16)(data[10] | (data[11] << 8));
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHTY] = (s16)(data[12] | (data[13] << 8));
    state.gamepad.axes[EGC_GAMEPAD_AXIS_LEFT_TRIGGER] = data[4];
    state.gamepad.axes[EGC_GAMEPAD_AXIS_RIGHT_TRIGGER] = data[5];

    egc_device_driver_report_input(device, &state);
}

static void intr_transfer_cb(egc_usb_transfer_t *transfer)
{
    egc_input_device_t *device = transfer->device;

    if (transfer->status == EGC_USB_TRANSFER_STATUS_COMPLETED && transfer->data) {
        parse_xinput_report(device, transfer->data, transfer->length);
    }

    rc_send_led(device);
    rc_request_data(device);
}

static int rc_request_data(egc_input_device_t *device)
{
    const egc_usb_transfer_t *transfer = egc_device_driver_issue_intr_transfer_async(
        device, EGC_USB_ENDPOINT_IN | 1, NULL, 32, intr_transfer_cb);
    return transfer != NULL ? 0 : -1;
}

static void noop_transfer_cb(egc_usb_transfer_t *transfer)
{
    (void)transfer;
}

static void rc_send_led(egc_input_device_t *device)
{
    static u8 led_packet[32] = { 0x01, 0x03, 0x02 };
    egc_device_driver_issue_intr_transfer_async(
        device, EGC_USB_ENDPOINT_OUT | 2, led_packet, sizeof(led_packet), noop_transfer_cb);
}

static void rc_send_magic(egc_input_device_t *device)
{
    static u8 dummy[20];
    egc_device_driver_issue_ctrl_transfer_async(
        device, 0xC1, 0x01, 0x0100, 0x0000, dummy, sizeof(dummy), noop_transfer_cb);
}

static bool rc_driver_ops_probe(u16 vid, u16 pid)
{
    static const egc_device_id_t compatible[] = {
        { 0x0E6F, 0x011F },
    };
    return egc_device_driver_is_compatible(vid, pid, compatible, ARRAY_SIZE(compatible));
}

static int rc_driver_ops_init(egc_input_device_t *device, u16 vid, u16 pid)
{
    (void)vid;
    (void)pid;
    device->desc = &s_device_description;
    rc_send_led(device);
    rc_send_magic(device);
    rc_request_data(device);
    egc_device_driver_set_timer(device, 100000, 100000);
    return 0;
}

static bool rc_driver_ops_timer(egc_input_device_t *device)
{
    rc_send_led(device);
    rc_request_data(device);
    return false;
}

const egc_device_driver_t rock_candy_usb_device_driver = {
    .probe = rc_driver_ops_probe,
    .init = rc_driver_ops_init,
    .timer = rc_driver_ops_timer,
};
