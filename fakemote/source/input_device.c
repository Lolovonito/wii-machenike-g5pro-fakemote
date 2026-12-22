#include "input_device.h"
#include "button_map.h"
#include "egc.h"
#include "fake_wiimote.h"
#include "ipc.h"
#include "syscalls.h"
#include "types.h"
#include "utils.h"
#include "wiimote.h"

/* HOME mapeado al botón físico HOME (GUIDE / L3 en Classic). */
#define FAKEMOTE_MAP_HOME 1

/* Title ID -> required Wiimote extension for games that don't work with the
 * default plain Wiimote. Kirby's Dream Collection needs a sideways Wiimote;
 * Dragon Ball Budokai Tenkaichi 3 needs a Classic Controller.
 *
 * The title_id stored here uses the low 32 bits of the Wii title ID, which
 * corresponds to the first 4 ASCII characters of the game code (e.g.
 * S72E01 -> 0x53373245). Games not in this table default to WIIMOTE_EXT_NONE
 * (plain Wiimote), the most compatible choice. The user can cycle extensions
 * with BACK+START at any time. */
struct ext_override {
    u64 title_id;
    enum wiimote_ext_e ext;
    bool sideways;
};

static const struct ext_override ext_overrides[] = {
    /* Kirby's Dream Collection / 20th Anniversary: sideways Wiimote only */
    { 0x0001000053373245ULL, WIIMOTE_EXT_NONE, true },   /* S72E01 USA */
    { 0x0001000053373250ULL, WIIMOTE_EXT_NONE, true },   /* S72P01 PAL */
    { 0x000100005337324aULL, WIIMOTE_EXT_NONE, true },   /* S72J01 JPN */

    /* Dragon Ball Z: Budokai Tenkaichi 3: Classic Controller.
 * Game IDs (first 4 ASCII chars): RDSE70 USA, RDSPAF PAL, RDSJAF JPN. */
    { 0x0001000052445345ULL, WIIMOTE_EXT_CLASSIC, false }, /* RDSE70 USA */
    { 0x0001000052445350ULL, WIIMOTE_EXT_CLASSIC, false }, /* RDSPAF PAL */
    { 0x000100005244534aULL, WIIMOTE_EXT_CLASSIC, false }, /* RDSJAF JPN */

    /* New Super Mario Bros Wii: plain Wiimote (default) */
    { 0x00010000534d3245ULL, WIIMOTE_EXT_NONE, false },   /* SM2E01 USA */
    { 0x00010000534d3250ULL, WIIMOTE_EXT_NONE, false },   /* SM2P01 PAL */

    /* Kirby's Return to Dream Land: plain Wiimote (default) */
    { 0x00010000534b5245ULL, WIIMOTE_EXT_NONE, false },   /* SKRE01 USA */
    { 0x00010000534b5250ULL, WIIMOTE_EXT_NONE, false },   /* SKRP01 PAL */

    /* Mario Kart Wii: sideways Wiimote (Wii Wheel grip) */
    { 0x00010000524d4b45ULL, WIIMOTE_EXT_NONE, true },    /* RMKE01 USA */
    { 0x00010000524d4b50ULL, WIIMOTE_EXT_NONE, true },    /* RMKP01 PAL */
    { 0x00010000524d4b4aULL, WIIMOTE_EXT_NONE, true },    /* RMKJ01 JPN */
    { 0x00010000524d4b57ULL, WIIMOTE_EXT_NONE, true },    /* RMKW01 Wiimmfi/custom */
    { 0x00010000524d4b43ULL, WIIMOTE_EXT_NONE, true },    /* RMKC01 */

    /* Super Smash Bros Brawl: plain Wiimote (default) */
    { 0x0001000052534245ULL, WIIMOTE_EXT_NONE, false },   /* RSBE01 USA */
    { 0x0001000052534250ULL, WIIMOTE_EXT_NONE, false },   /* RSBP01 PAL */
};

static u64 current_title_id(void);

/* Look up the extension override for the currently running title.
 * Returns WIIMOTE_EXT_NONE and sideways=false if no override exists. */
__attribute__((optimize("Os")))
static void lookup_ext_override(u64 title_id, enum wiimote_ext_e *ext, bool *sideways)
{
    *ext = WIIMOTE_EXT_NONE;
    *sideways = false;
    for (size_t i = 0; i < ARRAY_SIZE(ext_overrides); i++) {
        if (ext_overrides[i].title_id == title_id) {
            *ext = ext_overrides[i].ext;
            *sideways = ext_overrides[i].sideways;
            return;
        }
    }
}

#define MAX_INPUT_DEVS  2
#define RECONNECT_DELAY 200 /* 1s @ 200Hz */

static const struct {
    u16 wiimote_button_map[EGC_GAMEPAD_BUTTON_COUNT];
    u8 nunchuk_button_map[EGC_GAMEPAD_BUTTON_COUNT];
    u8 nunchuk_analog_axis_map[EGC_GAMEPAD_AXIS_COUNT];
    u16 classic_button_map[EGC_GAMEPAD_BUTTON_COUNT];
    u8 classic_analog_axis_map[EGC_GAMEPAD_AXIS_COUNT];
} input_mappings = {
	.wiimote_button_map = {
		[EGC_GAMEPAD_BUTTON_NORTH] = WIIMOTE_BUTTON_ONE,
		[EGC_GAMEPAD_BUTTON_EAST] = WIIMOTE_BUTTON_B,
		[EGC_GAMEPAD_BUTTON_SOUTH] = WIIMOTE_BUTTON_A,
		[EGC_GAMEPAD_BUTTON_WEST] = WIIMOTE_BUTTON_TWO,
		[EGC_GAMEPAD_BUTTON_DPAD_UP] = WIIMOTE_BUTTON_UP,
		[EGC_GAMEPAD_BUTTON_DPAD_DOWN] = WIIMOTE_BUTTON_DOWN,
		[EGC_GAMEPAD_BUTTON_DPAD_LEFT] = WIIMOTE_BUTTON_LEFT,
		[EGC_GAMEPAD_BUTTON_DPAD_RIGHT] = WIIMOTE_BUTTON_RIGHT,
		[EGC_GAMEPAD_BUTTON_START] = WIIMOTE_BUTTON_PLUS,
		[EGC_GAMEPAD_BUTTON_BACK] = WIIMOTE_BUTTON_MINUS,
#if FAKEMOTE_MAP_HOME
		[EGC_GAMEPAD_BUTTON_GUIDE] = WIIMOTE_BUTTON_HOME,
#endif
	},
	.nunchuk_button_map = {
		[EGC_GAMEPAD_BUTTON_LEFT_SHOULDER] = NUNCHUK_BUTTON_C,
		[EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER] = NUNCHUK_BUTTON_Z,
	},
	.nunchuk_analog_axis_map = {
		[EGC_GAMEPAD_AXIS_LEFTX] = BM_NUNCHUK_ANALOG_AXIS_X,
		[EGC_GAMEPAD_AXIS_LEFTY] = BM_NUNCHUK_ANALOG_AXIS_Y,
	},
	.classic_button_map = {
		[EGC_GAMEPAD_BUTTON_NORTH] = CLASSIC_CTRL_BUTTON_X,
		[EGC_GAMEPAD_BUTTON_EAST] = CLASSIC_CTRL_BUTTON_A,
		[EGC_GAMEPAD_BUTTON_SOUTH] = CLASSIC_CTRL_BUTTON_B,
		[EGC_GAMEPAD_BUTTON_WEST] = CLASSIC_CTRL_BUTTON_Y,
		[EGC_GAMEPAD_BUTTON_DPAD_UP] = CLASSIC_CTRL_BUTTON_UP,
		[EGC_GAMEPAD_BUTTON_DPAD_DOWN] = CLASSIC_CTRL_BUTTON_DOWN,
		[EGC_GAMEPAD_BUTTON_DPAD_LEFT] = CLASSIC_CTRL_BUTTON_LEFT,
		[EGC_GAMEPAD_BUTTON_DPAD_RIGHT] = CLASSIC_CTRL_BUTTON_RIGHT,
		[EGC_GAMEPAD_BUTTON_START] = CLASSIC_CTRL_BUTTON_PLUS,
		[EGC_GAMEPAD_BUTTON_BACK] = CLASSIC_CTRL_BUTTON_MINUS,
		[EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1] = CLASSIC_CTRL_BUTTON_ZR,
		[EGC_GAMEPAD_BUTTON_LEFT_PADDLE1] = CLASSIC_CTRL_BUTTON_ZL,
		[EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER] = CLASSIC_CTRL_BUTTON_FULL_R,
		[EGC_GAMEPAD_BUTTON_LEFT_SHOULDER] = CLASSIC_CTRL_BUTTON_FULL_L,
#if FAKEMOTE_MAP_HOME
		[EGC_GAMEPAD_BUTTON_GUIDE] = CLASSIC_CTRL_BUTTON_HOME,
#endif
	},
	.classic_analog_axis_map = {
		[EGC_GAMEPAD_AXIS_LEFTX] = BM_CLASSIC_ANALOG_AXIS_LEFT_X,
		[EGC_GAMEPAD_AXIS_LEFTY] = BM_CLASSIC_ANALOG_AXIS_LEFT_Y,
		[EGC_GAMEPAD_AXIS_RIGHTX] = BM_CLASSIC_ANALOG_AXIS_RIGHT_X,
		[EGC_GAMEPAD_AXIS_RIGHTY] = BM_CLASSIC_ANALOG_AXIS_RIGHT_Y,
	},
};

static const u8 ir_analog_axis_map[EGC_GAMEPAD_AXIS_COUNT] = {
    [EGC_GAMEPAD_AXIS_RIGHTX] = BM_IR_AXIS_X,
    [EGC_GAMEPAD_AXIS_RIGHTY] = BM_IR_AXIS_Y,
};

static const enum bm_ir_emulation_mode_e ir_emu_modes[] = {
    BM_IR_EMULATION_MODE_DIRECT,
    BM_IR_EMULATION_MODE_RELATIVE_ANALOG_AXIS,
    BM_IR_EMULATION_MODE_ABSOLUTE_ANALOG_AXIS,
    BM_IR_EMULATION_MODE_GYRO,
};

static struct input_device_t {
    egc_input_device_t *device;
    /* NULL if no assigned fake Wiimote */
    fake_wiimote_t *assigned_wiimote;
    u32 reconnect_delay;
    u32 switch_mapping_combo;
    u32 switch_ir_emu_mode_combo;
    u32 recenter_ir_combo;
    enum bm_ir_emulation_mode_e ir_emu_mode;
    struct bm_ir_emulation_state_t ir_emu_state;
    bool switch_mapping;
    bool switch_ir_emu_mode;
    bool recenter_ir;
    bool sideways;
    u8 extension;
    u8 ir_emu_mode_idx;
    u32 last_buttons;
} input_devices[MAX_INPUT_DEVS];

static inline bool has_button(egc_input_device_t *device, egc_gamepad_button_e button)
{
    return device->desc->available_buttons & BIT(button);
}

static input_device_t *input_device_from_egc(egc_input_device_t *device)
{
    for (int i = 0; i < ARRAY_SIZE(input_devices); i++)
        if (input_devices[i].device == device)
            return &input_devices[i];
    return NULL;
}

void input_devices_init(void)
{
    for (int i = 0; i < ARRAY_SIZE(input_devices); i++)
        input_devices[i].device = NULL;
}

void input_device_handle_added(egc_input_device_t *device, void *userdata)
{
    /* Find a free input device slot */
    for (int i = 0; i < ARRAY_SIZE(input_devices); i++) {
        if (!input_devices[i].device) {
            input_devices[i].device = device;
            /* No assigned fake Wiimote yet */
            input_devices[i].assigned_wiimote = NULL;
            input_devices[i].reconnect_delay = 0;
            /* Start as a plain Wiimote: the most compatible choice. Games that
             * need a Nunchuk/Classic/sideways layout get it from the title-ID
             * override table in input_device_assign_wiimote() / resume(). */
            input_devices[i].extension = WIIMOTE_EXT_NONE;
            input_devices[i].sideways = false;
            input_devices[i].last_buttons = 0;
            /* ir_emu_modes[] index: gyro (Switch Pro), direct (touchpad) or relative (analog stick) */
            if (device->desc->num_gyroscopes > 0)
                input_devices[i].ir_emu_mode_idx = 3;
            else if (device->desc->num_touch_points > 0)
                input_devices[i].ir_emu_mode_idx = 0;
            else
                input_devices[i].ir_emu_mode_idx = 1;
            /* Start with the pointer centered instead of at the minimum corner */
            memset(&input_devices[i].ir_emu_state, 0, sizeof(input_devices[i].ir_emu_state));
            bm_ir_emulation_state_reset(&input_devices[i].ir_emu_state);
            input_devices[i].recenter_ir = false;
            input_devices[i].recenter_ir_combo =
                BIT(EGC_GAMEPAD_BUTTON_LEFT_STICK) | BIT(EGC_GAMEPAD_BUTTON_RIGHT_STICK);

            if (has_button(device, EGC_GAMEPAD_BUTTON_BACK) &&
                has_button(device, EGC_GAMEPAD_BUTTON_START)) {
                input_devices[i].switch_mapping_combo =
                    BIT(EGC_GAMEPAD_BUTTON_BACK) | BIT(EGC_GAMEPAD_BUTTON_START);
            } else {
                /* TODO; figure out another combination */
                input_devices[i].switch_mapping_combo = 0;
            }

            if (has_button(device, EGC_GAMEPAD_BUTTON_RIGHT_STICK) &&
                has_button(device, EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {
                input_devices[i].switch_ir_emu_mode_combo =
                    BIT(EGC_GAMEPAD_BUTTON_RIGHT_STICK) | BIT(EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER);
            } else {
                /* TODO; figure out another combination */
                input_devices[i].switch_ir_emu_mode_combo = 0;
            }
            break;
        }
    }
}

void input_device_handle_removed(egc_input_device_t *device, void *userdata)
{
    input_device_t *input_device = input_device_from_egc(device);
    if (!input_device)
        return;

    fake_wiimote_t *wiimote = input_device->assigned_wiimote;

    /* Check and disconnect if a fake wiimote is assigned to this input device */
    if (wiimote) {
        /* First unassign the input device so that disconnect() doesn't send USB requests */
        fake_wiimote_release_input_device(wiimote);
        fake_wiimote_disconnect(wiimote);
    }
    input_device->device = NULL;
}

void input_devices_tick(void)
{
    for (int i = 0; i < ARRAY_SIZE(input_devices); i++) {
        if (input_devices[i].device && !input_devices[i].assigned_wiimote) {
            if (input_devices[i].reconnect_delay > 0)
                input_devices[i].reconnect_delay--;
        }
    }
}

input_device_t *input_device_get_unassigned(void)
{
    for (int i = 0; i < ARRAY_SIZE(input_devices); i++) {
        if (input_devices[i].device && !input_devices[i].assigned_wiimote &&
            input_devices[i].reconnect_delay == 0) {
            return &input_devices[i];
        }
    }

    return NULL;
}

enum wiimote_ext_e input_device_get_extension(input_device_t *input_device)
{
    return input_device->extension;
}

static inline u8 calc_g5_mode(enum wiimote_ext_e ext, bool sideways)
{
    if (ext == WIIMOTE_EXT_NUNCHUK)
        return 1;
    if (ext == WIIMOTE_EXT_CLASSIC_WIIU_PRO)
        return 2;
    if (ext == WIIMOTE_EXT_CLASSIC)
        return 3;
    return sideways ? 4 : 0;
}

void input_device_assign_wiimote(input_device_t *input_device, fake_wiimote_t *wiimote)
{
    /* Apply the extension override for the currently running title before
     * fake_wiimote_init_state() reads it, so the game sees the correct
     * controller layout from the first status report. */
    enum wiimote_ext_e ext;
    bool sideways;
    lookup_ext_override(current_title_id(), &ext, &sideways);
    input_device->extension = ext;
    input_device->sideways = sideways;
    input_device->assigned_wiimote = wiimote;
    /* Apply immediately so the game sees the correct controller from the
     * first report, even if init_state already ran. */
    wiimote->g5_mode = calc_g5_mode(ext, sideways);
    fake_wiimote_set_extension(wiimote, ext);
}

void input_device_release_wiimote(input_device_t *input_device)
{
    input_device->assigned_wiimote = NULL;
    input_device->reconnect_delay = RECONNECT_DELAY;
    egc_input_device_suspend(input_device->device);
}

/* The title ES says is running, 0 if it doesn't say (homebrew, early boot).
 * Tries read-only then read-write, since a cIOS module may not be allowed to
 * open /dev/es read-only. */
static u64 current_title_id(void)
{
    static u64 title ATTRIBUTE_ALIGN(32);
    static u64 last_title_id;
    static ioctlv vec ATTRIBUTE_ALIGN(32);
    s32 fd = os_open("/dev/es", IOS_OPEN_READ);

    if (fd < 0)
        fd = os_open("/dev/es", IOS_OPEN_RW);
    if (fd < 0)
        return last_title_id;

    vec.data = &title;
    vec.len = sizeof(title);
    title = 0;
    s32 ret = os_ioctlv(fd, 0x20, 0, 1, &vec); /* ES_GetTitleID */
    os_close(fd);
    if (ret < 0)
        return last_title_id;
    /* A successful read with no title (homebrew) clears the cached ID, while
     * a failed read keeps the last valid one so the per-title override is not
     * lost during the loader -> game transition. */
    last_title_id = title;
    return last_title_id;
}

int input_device_resume(input_device_t *input_device)
{
    fake_wiimote_t *wiimote = input_device->assigned_wiimote;

    /* Apply the extension override for the currently running title before the
     * game reads the status, so it accepts the controller. */
    enum wiimote_ext_e ext;
    bool sideways;
    lookup_ext_override(current_title_id(), &ext, &sideways);
    input_device->extension = ext;
    input_device->sideways = sideways;
    if (wiimote) {
        fake_wiimote_set_g5_mode(wiimote, calc_g5_mode(ext, sideways));
        fake_wiimote_set_extension(wiimote, ext);
    }
    return egc_input_device_resume(input_device->device);
}

int input_device_suspend(input_device_t *input_device)
{
    return egc_input_device_suspend(input_device->device);
}

int input_device_set_leds(input_device_t *input_device, int leds)
{
    return egc_input_device_set_leds(input_device->device, leds);
}

int input_device_set_rumble(input_device_t *input_device, bool rumble_on)
{
    return egc_input_device_set_rumble(input_device->device,
                                       rumble_on ? EGC_RUMBLE_MAX : EGC_RUMBLE_OFF);
}

/* A Wii Remote held sideways (e.g. Kirby's Dream Collection): the D-pad is
 * turned 90 degrees, and the face buttons under the right thumb are 1/2
 * instead of A/B. L1/L2 still send A/B so menus that ask for them work. */
__attribute__((optimize("Os")))
static void map_wiimote_sideways(u32 buttons, const s16 *axes, u16 *out)
{
    u16 mapped = 0;

    if (buttons & BIT(EGC_GAMEPAD_BUTTON_SOUTH))
        mapped |= WIIMOTE_BUTTON_TWO;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_EAST))
        mapped |= WIIMOTE_BUTTON_ONE;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_NORTH))
        mapped |= WIIMOTE_BUTTON_ONE;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_WEST))
        mapped |= WIIMOTE_BUTTON_TWO;
    if (buttons & (BIT(EGC_GAMEPAD_BUTTON_LEFT_SHOULDER) |
                   BIT(EGC_GAMEPAD_BUTTON_RIGHT_SHOULDER)))
        mapped |= WIIMOTE_BUTTON_A;
    if (buttons & (BIT(EGC_GAMEPAD_BUTTON_LEFT_PADDLE1) |
                   BIT(EGC_GAMEPAD_BUTTON_RIGHT_PADDLE1)))
        mapped |= WIIMOTE_BUTTON_B;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_START))
        mapped |= WIIMOTE_BUTTON_PLUS;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_BACK))
        mapped |= WIIMOTE_BUTTON_MINUS;
#if FAKEMOTE_MAP_HOME
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_GUIDE))
        mapped |= WIIMOTE_BUTTON_HOME;
#endif

    /* Turned D-pad: its up is the Wii Remote's right, and so on. */
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_DPAD_UP))
        mapped |= WIIMOTE_BUTTON_RIGHT;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_DPAD_DOWN))
        mapped |= WIIMOTE_BUTTON_LEFT;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_DPAD_LEFT))
        mapped |= WIIMOTE_BUTTON_UP;
    if (buttons & BIT(EGC_GAMEPAD_BUTTON_DPAD_RIGHT))
        mapped |= WIIMOTE_BUTTON_DOWN;

    /* The left stick works as the D-pad too. EGC's Y axis is positive up. */
    if (axes[EGC_GAMEPAD_AXIS_LEFTY] > 16384)
        mapped |= WIIMOTE_BUTTON_RIGHT;
    else if (axes[EGC_GAMEPAD_AXIS_LEFTY] < -16384)
        mapped |= WIIMOTE_BUTTON_LEFT;
    if (axes[EGC_GAMEPAD_AXIS_LEFTX] < -16384)
        mapped |= WIIMOTE_BUTTON_UP;
    else if (axes[EGC_GAMEPAD_AXIS_LEFTX] > 16384)
        mapped |= WIIMOTE_BUTTON_DOWN;

    *out = mapped;
}

__attribute__((optimize("Os")))
bool input_device_report_input(input_device_t *input_device)
{
    const egc_input_state_t *input = &input_device->device->state;
    fake_wiimote_t *wiimote = input_device->assigned_wiimote;
    u16 wiimote_buttons = 0;
    union wiimote_extension_data_t extension_data;
    struct ir_dot_t ir_dots[IR_MAX_DOTS];
    enum bm_ir_emulation_mode_e ir_emu_mode;
    static int title_retry_counter;

    if (bm_check_switch_mapping(input->gamepad.buttons, &input_device->switch_mapping,
                                input_device->switch_mapping_combo)) {
        if (input_device->extension == WIIMOTE_EXT_NONE && !input_device->sideways) {
            input_device->extension = WIIMOTE_EXT_NUNCHUK;
        } else if (input_device->extension == WIIMOTE_EXT_NUNCHUK) {
            input_device->extension = WIIMOTE_EXT_CLASSIC_WIIU_PRO;
        } else if (input_device->extension == WIIMOTE_EXT_CLASSIC_WIIU_PRO) {
            input_device->extension = WIIMOTE_EXT_CLASSIC;
        } else if (input_device->extension == WIIMOTE_EXT_CLASSIC) {
            /* Plain Wiimote, held sideways (Kirby's Dream Collection and
             * other games calibrated for it): same extension, new mapping. */
            input_device->extension = WIIMOTE_EXT_NONE;
            input_device->sideways = true;
        } else {
            input_device->extension = WIIMOTE_EXT_NONE;
            input_device->sideways = false;
        }
        fake_wiimote_set_g5_mode(wiimote,
                                 calc_g5_mode(input_device->extension, input_device->sideways));
        fake_wiimote_set_extension(wiimote, input_device->extension);
        return false;
    } else if (input_device->recenter_ir_combo &&
               bm_check_switch_mapping(input->gamepad.buttons, &input_device->recenter_ir,
                                       input_device->recenter_ir_combo)) {
        bm_ir_emulation_state_reset(&input_device->ir_emu_state);
        input_device->switch_ir_emu_mode = true;
    } else if (!(input->gamepad.buttons & BIT(EGC_GAMEPAD_BUTTON_LEFT_STICK)) &&
               bm_check_switch_mapping(input->gamepad.buttons, &input_device->switch_ir_emu_mode,
                                       input_device->switch_ir_emu_mode_combo)) {
        input_device->ir_emu_mode_idx =
            (input_device->ir_emu_mode_idx + 1) % ARRAY_SIZE(ir_emu_modes);
        /* Direct mode is only supported if we have a touchpad */
        if (ir_emu_modes[input_device->ir_emu_mode_idx] == BM_IR_EMULATION_MODE_DIRECT &&
            input_device->device->desc->num_touch_points == 0) {
            input_device->ir_emu_mode_idx =
                (input_device->ir_emu_mode_idx + 1) % ARRAY_SIZE(ir_emu_modes);
        }
        if (ir_emu_modes[input_device->ir_emu_mode_idx] == BM_IR_EMULATION_MODE_GYRO &&
            input_device->device->desc->num_gyroscopes == 0) {
            input_device->ir_emu_mode_idx =
                (input_device->ir_emu_mode_idx + 1) % ARRAY_SIZE(ir_emu_modes);
        }
        bm_ir_emulation_state_reset(&input_device->ir_emu_state);
    }

    /* Identify the running title (ES) and apply the full extension override
     * so the game accepts the controller. Re-read on a button press and
     * periodically: the title may not be readable the moment the Wiimote is
     * assigned or across the loader -> game transition, and some games only
     * accept the correct extension from their first report. */
    if (input_device->extension == WIIMOTE_EXT_NONE && !input_device->sideways) {
        bool due = input->gamepad.buttons &&
                   input->gamepad.buttons != input_device->last_buttons;
        if (++title_retry_counter >= 30) {
            title_retry_counter = 0;
            due = true;
        }
        if (due) {
            enum wiimote_ext_e ext;
            bool sideways;
            lookup_ext_override(current_title_id(), &ext, &sideways);
            if (ext != WIIMOTE_EXT_NONE || sideways) {
                input_device->extension = ext;
                input_device->sideways = sideways;
                fake_wiimote_set_g5_mode(wiimote, calc_g5_mode(ext, sideways));
                fake_wiimote_set_extension(wiimote, ext);
            }
        }
    }
    input_device->last_buttons = input->gamepad.buttons;

    if (input_device->extension == WIIMOTE_EXT_NUNCHUK ||
        (input_device->extension == WIIMOTE_EXT_NONE && !input_device->sideways)) {
        bm_map_wiimote(EGC_GAMEPAD_BUTTON_COUNT, input->gamepad.buttons,
                       input_mappings.wiimote_button_map, &wiimote_buttons);
    } else if (input_device->extension == WIIMOTE_EXT_NONE) {
        map_wiimote_sideways(input->gamepad.buttons, input->gamepad.axes, &wiimote_buttons);
    }

    if (input_device->device->desc->num_accelerometers > 0) {
        u16 ax = input->gamepad.accelerometer[0].x;
        u16 ay = input->gamepad.accelerometer[0].y;
        u16 az = input->gamepad.accelerometer[0].z;
        if (input_device->sideways) {
            fake_wiimote_report_accelerometer(wiimote, az, (u16)(0x3FF - ax), (u16)(0x3FF - ay));
        } else {
            fake_wiimote_report_accelerometer(wiimote, ax, ay, az);
        }
    }

    ir_emu_mode = ir_emu_modes[input_device->ir_emu_mode_idx];
    if (ir_emu_mode == BM_IR_EMULATION_MODE_NONE) {
        bm_ir_dots_set_out_of_screen(ir_dots);
    } else {
        if (ir_emu_mode == BM_IR_EMULATION_MODE_DIRECT) {
            bm_map_ir_direct(input->gamepad.touch_points[0].x, input->gamepad.touch_points[0].y,
                             ir_dots);
        } else if (ir_emu_mode == BM_IR_EMULATION_MODE_GYRO) {
            bm_map_ir_gyro(&input_device->ir_emu_state, input->gamepad.gyro.x,
                           input->gamepad.gyro.y, input->gamepad.gyro.z, input->gamepad.gyro.seq,
                           wiimote->rumble_on, ir_dots);
        } else {
            bm_map_ir_analog_axis(ir_emu_mode, &input_device->ir_emu_state, EGC_GAMEPAD_AXIS_COUNT,
                                  input->gamepad.axes, ir_analog_axis_map, ir_dots);
        }
    }

    fake_wiimote_report_ir_dots(wiimote, ir_dots);

    if (input_device->extension == WIIMOTE_EXT_NONE) {
        fake_wiimote_report_input(wiimote, wiimote_buttons);
    } else if (input_device->extension == WIIMOTE_EXT_NUNCHUK) {
        bm_map_nunchuk(EGC_GAMEPAD_BUTTON_COUNT, input->gamepad.buttons, EGC_GAMEPAD_AXIS_COUNT,
                       input->gamepad.axes, 0, 0, 0, input_mappings.nunchuk_button_map,
                       input_mappings.nunchuk_analog_axis_map, &extension_data.nunchuk);
        fake_wiimote_report_input_ext(wiimote, wiimote_buttons, &extension_data,
                                      sizeof(extension_data.nunchuk));
    } else if (input_device->extension == WIIMOTE_EXT_CLASSIC || input_device->extension == WIIMOTE_EXT_CLASSIC_WIIU_PRO) {
        bm_map_classic(EGC_GAMEPAD_BUTTON_COUNT, input->gamepad.buttons, EGC_GAMEPAD_AXIS_COUNT,
                       input->gamepad.axes, input_mappings.classic_button_map,
                       input_mappings.classic_analog_axis_map, &extension_data.classic);
        /* En un Wiimote real el núcleo (bytes 0-1) siempre reporta sus propios
         * botones, incl. HOME, aunque haya un Classic conectado. En Classic
         * fakemote dejaba el núcleo en 0, así que el HOME no llegaba al juego.
         * Poblar el núcleo con HOME (Guide y L3). NO añadir cara/d-pad/shoulders
         * al núcleo aquí para no crear entradas fantasma. */
        wiimote_buttons = 0;
#if FAKEMOTE_MAP_HOME
        if (input->gamepad.buttons & BIT(EGC_GAMEPAD_BUTTON_GUIDE))
            wiimote_buttons |= WIIMOTE_BUTTON_HOME;
#endif
        fake_wiimote_report_input_ext(wiimote, wiimote_buttons, &extension_data.classic,
                                      sizeof(extension_data.classic));
    }
    return true;
}
