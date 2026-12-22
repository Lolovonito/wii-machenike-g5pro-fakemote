#include "button_map.h"
#include "egc.h"
#include "internals.h"

static bool s_sensor_bar_position_top = false;

static inline u8 s16_to_u8(s16 value)
{
    return 0x80 + (value >> 8);
}

__attribute__((optimize("Os")))
void bm_map_wiimote(
    /* Inputs */
    int num_buttons, u32 buttons,
    /* Mapping tables */
    const u16 *wiimote_button_map,
    /* Outputs */
    u16 *wiimote_buttons)
{
    for (int i = 0; i < num_buttons; i++) {
        if (buttons & 1)
            *wiimote_buttons |= wiimote_button_map[i];
        buttons >>= 1;
    }
}

__attribute__((optimize("Os")))
void bm_map_nunchuk(
    /* Inputs */
    int num_buttons, u32 buttons, int num_analog_axis, const s16 *analog_axis, u16 ax, u16 ay,
    u16 az,
    /* Mapping tables */
    const u8 *nunchuk_button_map, const u8 *nunchuk_analog_axis_map,
    /* Outputs */
    struct wiimote_extension_data_format_nunchuk_t *nunchuk)
{
    u8 nunchuk_buttons = 0;
    u8 nunchuk_analog_axis[BM_NUNCHUK_ANALOG_AXIS__NUM] = { 0 };

    for (int i = 0; i < num_buttons; i++) {
        if (buttons & 1)
            nunchuk_buttons |= nunchuk_button_map[i];
        buttons >>= 1;
    }

    for (int i = 0; i < num_analog_axis; i++) {
        if (nunchuk_analog_axis_map[i])
            nunchuk_analog_axis[nunchuk_analog_axis_map[i] - 1] = s16_to_u8(analog_axis[i]);
    }

    bm_nunchuk_format(nunchuk, nunchuk_buttons, nunchuk_analog_axis, ax, ay, az);
}

__attribute__((optimize("Os")))
void bm_map_classic(
    /* Inputs */
    int num_buttons, u32 buttons, int num_analog_axis, const s16 *analog_axis,
    /* Mapping tables */
    const u16 *classic_button_map, const u8 *classic_analog_axis_map,
    /* Outputs */
    struct wiimote_extension_data_format_classic_t *classic)
{
    u16 classic_buttons = 0;
    u8 classic_analog_axis[BM_CLASSIC_ANALOG_AXIS__NUM] = { 0 };

    for (int i = 0; i < num_buttons; i++) {
        if (buttons & 1)
            classic_buttons |= classic_button_map[i];
        buttons >>= 1;
    }

    for (int i = 0; i < num_analog_axis; i++) {
        if (classic_analog_axis_map[i])
            classic_analog_axis[classic_analog_axis_map[i] - 1] = s16_to_u8(analog_axis[i]);
    }

    bm_classic_format(classic, classic_buttons, classic_analog_axis);
}

static inline void map_ir_dot(struct ir_dot_t ir_dots[static IR_MAX_DOTS],
                              const struct ir_dot_t *dot)
{
    s16 vert_offset = s_sensor_bar_position_top ? IR_VERTICAL_OFFSET : -IR_VERTICAL_OFFSET;

    ir_dots[0].x = (IR_DOT_CENTER_MIN_X + (IR_DOT_CENTER_MAX_X - dot->x)) - IR_HORIZONTAL_OFFSET;
    ir_dots[0].y = dot->y + vert_offset;
    ir_dots[1].x = (IR_DOT_CENTER_MIN_X + (IR_DOT_CENTER_MAX_X - dot->x)) + IR_HORIZONTAL_OFFSET;
    ir_dots[1].y = dot->y + vert_offset;
}

__attribute__((optimize("Os")))
void bm_map_ir_direct(
    /* Inputs */
    s16 x, s16 y,
    /* Outputs */
    struct ir_dot_t ir_dots[static IR_MAX_DOTS])
{
    struct ir_dot_t dot;

    if (x < 0) {
        bm_ir_dots_set_out_of_screen(ir_dots);
        return;
    }

    dot.x = IR_DOT_CENTER_MIN_X +
            ((int)x * (IR_DOT_CENTER_MAX_X - IR_DOT_CENTER_MIN_X)) / EGC_GAMEPAD_TOUCH_RES;
    dot.y = IR_DOT_CENTER_MIN_Y +
            ((int)y * (IR_DOT_CENTER_MAX_Y - IR_DOT_CENTER_MIN_Y)) / EGC_GAMEPAD_TOUCH_RES;
    map_ir_dot(ir_dots, &dot);
}

__attribute__((optimize("Os")))
void bm_map_ir_analog_axis(
    /* Inputs */
    enum bm_ir_emulation_mode_e mode, struct bm_ir_emulation_state_t *state, int num_analog_axis,
    const s16 *analog_axis, const u8 *ir_analog_axis_map,
    /* Outputs */
    struct ir_dot_t ir_dots[static IR_MAX_DOTS])
{
    struct ir_dot_t dot;

    for (int i = 0; i < num_analog_axis; i++) {
        if (ir_analog_axis_map[i]) {
            s16 val = analog_axis[i];

            if (mode == BM_IR_EMULATION_MODE_RELATIVE_ANALOG_AXIS) {
                /* EGC axes are full-range s16 (-32768..32767) updated at 200 Hz.
                 * Dividing by 4096 matches the old 8-bit scaling (a few pixels
                 * per tick at full tilt) and gives a natural ~12.5% dead zone. */
                state->position[ir_analog_axis_map[i] - 1] += val / 4096;
            } else if (mode == BM_IR_EMULATION_MODE_ABSOLUTE_ANALOG_AXIS) {
                u16 center = (ir_analog_axis_map[i] == BM_IR_AXIS_X) ? IR_CENTER_X : IR_CENTER_Y;
                state->position[ir_analog_axis_map[i] - 1] = center + val / 256;
            }
        }
    }

    if (state->position[BM_IR_AXIS_X - 1] < IR_DOT_CENTER_MIN_X)
        state->position[BM_IR_AXIS_X - 1] = IR_DOT_CENTER_MIN_X;
    else if (state->position[BM_IR_AXIS_X - 1] > IR_DOT_CENTER_MAX_X)
        state->position[BM_IR_AXIS_X - 1] = IR_DOT_CENTER_MAX_X;

    if (state->position[BM_IR_AXIS_Y - 1] < IR_DOT_CENTER_MIN_Y)
        state->position[BM_IR_AXIS_Y - 1] = IR_DOT_CENTER_MIN_Y;
    else if (state->position[BM_IR_AXIS_Y - 1] > IR_DOT_CENTER_MAX_Y)
        state->position[BM_IR_AXIS_Y - 1] = IR_DOT_CENTER_MAX_Y;

    dot.x = state->position[BM_IR_AXIS_X - 1];
    dot.y = IR_DOT_CENTER_MIN_Y + (IR_DOT_CENTER_MAX_Y - state->position[BM_IR_AXIS_Y - 1]);
    map_ir_dot(ir_dots, &dot);
}

/* Soft deadzone (inspirada en PepoMote engine.rs): 0 dentro de +-dz, lineal fuera. */
static inline s32 bm_soft_deadzone(s32 v, s32 dz)
{
    if (v > dz)
        return v - dz;
    if (v < -dz)
        return v + dz;
    return 0;
}

/* Puntero IR por giroscopio en punto fijo (zero libm, Starlet ARM9 sin FPU).
 * - Solo integra paquetes USB NUEVOS (seq != gyro_last_seq): nunca repite
 *   muestras viejas ni calibra sobre (0,0,0) durante el handshake.
 * - Calibración de sesgo por ventana de 16 paquetes (~240 ms) sin división:
 *   - Semilla inicial: exige quietud real (span YZ <= 16, X <= 36 LSB).
 *   - Ajuste continuo: SOLO estando congelado, sin rumble y cerca del sesgo
 *     actual (|mean - bias| <= 16 LSB), para que ningún paneo lento ni giro
 *     de muñeca corrompa jamás el cero.
 * - Congelación y deadzone evaluadas únicamente sobre los ejes del puntero
 *   (Y y Z), ignorando el ruido extra del eje X (roll). */
#define GYRO_WIN_PKTS         16
#define GYRO_WIN_SPAN_YZ_LSB  12
#define GYRO_WIN_SPAN_X_LSB   32
#define GYRO_TRIM_MAX_LSB     64
#define GYRO_FREEZE_ENTER_LSB 26
#define GYRO_FREEZE_EXIT_LSB  40
#define GYRO_FREEZE_PKTS      8
#define GYRO_DEADZONE_LSB     14

__attribute__((optimize("Os")))
void bm_map_ir_gyro(struct bm_ir_emulation_state_t *state, s16 gx, s16 gy, s16 gz,
                    u8 seq, bool rumble_on, struct ir_dot_t ir_dots[static IR_MAX_DOTS])
{
    struct ir_dot_t dot;

    if (seq != 0 && seq != state->gyro_last_seq) {
        s32 raw[3] = { gx, gy, gz };
        s32 g[3] = { 0, 0, 0 };
        s32 max_yz = 0;
        state->gyro_last_seq = seq;

        /* Exact (0,0,0) = IMU apagado (antes de Fn+Home); nunca calibrar ni mover. */
        if (gx == 0 && gy == 0 && gz == 0) {
            state->gyro_bias_seeded = false;
            state->gyro_win_count = 0;
            state->gyro_frozen = true;
            goto emit_dot;
        }

        if (state->gyro_bias_seeded) {
            for (int i = 1; i < 3; i++) {
                g[i] = raw[i] - (state->gyro_bias_q4[i] >> 4);
                s32 a = g[i] < 0 ? -g[i] : g[i];
                if (a > max_yz)
                    max_yz = a;
            }
        }

        /* Ventana de quietud: permite re-centrar el cero si quedó un pequeño
         * sesgo (max_yz < 64) y hay quietud real (span YZ <= 12 LSB). */
        bool allow_win = !rumble_on && (!state->gyro_bias_seeded || state->gyro_frozen || max_yz < 64);
        if (allow_win) {
            if (state->gyro_win_count == 0) {
                for (int i = 0; i < 3; i++) {
                    state->gyro_win_sum[i] = raw[i];
                    state->gyro_win_min[i] = (s16)raw[i];
                    state->gyro_win_max[i] = (s16)raw[i];
                }
                state->gyro_win_count = 1;
            } else {
                for (int i = 0; i < 3; i++) {
                    state->gyro_win_sum[i] += raw[i];
                    if (raw[i] < state->gyro_win_min[i])
                        state->gyro_win_min[i] = (s16)raw[i];
                    if (raw[i] > state->gyro_win_max[i])
                        state->gyro_win_max[i] = (s16)raw[i];
                }
                if (++state->gyro_win_count >= GYRO_WIN_PKTS) {
                    s32 sx = state->gyro_win_max[0] - state->gyro_win_min[0];
                    s32 sy = state->gyro_win_max[1] - state->gyro_win_min[1];
                    s32 sz = state->gyro_win_max[2] - state->gyro_win_min[2];
                    if (sx <= GYRO_WIN_SPAN_X_LSB && sy <= GYRO_WIN_SPAN_YZ_LSB &&
                        sz <= GYRO_WIN_SPAN_YZ_LSB) {
                        for (int i = 0; i < 3; i++) {
                            /* GYRO_WIN_PKTS == 16 => sum en Q0 == mean en Q4. */
                            s32 mean_q4 = state->gyro_win_sum[i];
                            if (!state->gyro_bias_seeded) {
                                state->gyro_bias_q4[i] = mean_q4;
                            } else {
                                s32 diff = mean_q4 - state->gyro_bias_q4[i];
                                if (diff >= -(GYRO_TRIM_MAX_LSB << 4) &&
                                    diff <= (GYRO_TRIM_MAX_LSB << 4))
                                    state->gyro_bias_q4[i] += diff >> 3;
                            }
                        }
                        if (!state->gyro_bias_seeded) {
                            state->gyro_bias_seeded = true;
                            state->gyro_frozen = true;
                            state->gyro_still_pkts = GYRO_FREEZE_PKTS;
                        }
                    }
                    state->gyro_win_count = 0;
                }
            }
        } else {
            state->gyro_win_count = 0;
        }

        if (state->gyro_bias_seeded) {
            if (state->gyro_frozen) {
                if (max_yz > GYRO_FREEZE_EXIT_LSB) {
                    state->gyro_frozen = false;
                    state->gyro_still_pkts = 0;
                    state->gyro_win_count = 0;
                }
            } else {
                if (max_yz < GYRO_FREEZE_ENTER_LSB) {
                    if (++state->gyro_still_pkts >= GYRO_FREEZE_PKTS)
                        state->gyro_frozen = true;
                } else {
                    state->gyro_still_pkts = 0;
                }
            }

            if (!state->gyro_frozen) {
                /* 1 paquete Switch Pro ≈ 3 muestras × 5 ms: factor 4.5 (x9 >> 1). */
                s32 dyaw = bm_soft_deadzone(-g[2], GYRO_DEADZONE_LSB);
                s32 dpitch = bm_soft_deadzone(-g[1], GYRO_DEADZONE_LSB);

                state->gyro_pos_q8[BM_IR_AXIS_X - 1] += (dyaw * 9) >> 1;
                state->gyro_pos_q8[BM_IR_AXIS_Y - 1] += (dpitch * 9) >> 1;
            }
        }
    }

emit_dot:;
    s32 min_x = (s32)IR_DOT_CENTER_MIN_X << 8;
    s32 max_x = (s32)IR_DOT_CENTER_MAX_X << 8;
    s32 min_y = (s32)IR_DOT_CENTER_MIN_Y << 8;
    s32 max_y = (s32)IR_DOT_CENTER_MAX_Y << 8;

    if (state->gyro_pos_q8[BM_IR_AXIS_X - 1] < min_x)
        state->gyro_pos_q8[BM_IR_AXIS_X - 1] = min_x;
    else if (state->gyro_pos_q8[BM_IR_AXIS_X - 1] > max_x)
        state->gyro_pos_q8[BM_IR_AXIS_X - 1] = max_x;

    if (state->gyro_pos_q8[BM_IR_AXIS_Y - 1] < min_y)
        state->gyro_pos_q8[BM_IR_AXIS_Y - 1] = min_y;
    else if (state->gyro_pos_q8[BM_IR_AXIS_Y - 1] > max_y)
        state->gyro_pos_q8[BM_IR_AXIS_Y - 1] = max_y;

    s32 px = state->gyro_pos_q8[BM_IR_AXIS_X - 1] >> 8;
    s32 py = state->gyro_pos_q8[BM_IR_AXIS_Y - 1] >> 8;
    state->position[BM_IR_AXIS_X - 1] = (u16)px;
    state->position[BM_IR_AXIS_Y - 1] = (u16)py;

    dot.x = (u16)px;
    dot.y = (u16)(IR_DOT_CENTER_MIN_Y + (IR_DOT_CENTER_MAX_Y - py));
    map_ir_dot(ir_dots, &dot);
}

void bm_set_sensor_bar_position_top(bool on_top)
{
    s_sensor_bar_position_top = on_top;
}
