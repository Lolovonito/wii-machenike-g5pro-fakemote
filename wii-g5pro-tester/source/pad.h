#ifndef PAD_H
#define PAD_H

#include <gctypes.h>

typedef enum {
    PAD_KIND_NONE = 0,
    PAD_KIND_SWITCH,
    PAD_KIND_XINPUT,
    PAD_KIND_DINPUT,
    PAD_KIND_HID04,
} pad_kind_t;

/* Botones logicos con etiquetas fisicas del G5 Pro / equivalentes Switch */
#define PAD_BTN_A       (1u << 0)
#define PAD_BTN_B       (1u << 1)
#define PAD_BTN_X       (1u << 2)
#define PAD_BTN_Y       (1u << 3)
#define PAD_BTN_L       (1u << 4)   /* L1 / L */
#define PAD_BTN_R       (1u << 5)   /* R1 / R */
#define PAD_BTN_ZL      (1u << 6)   /* L2 / ZL (digital, umbral >64) */
#define PAD_BTN_ZR      (1u << 7)   /* R2 / ZR (digital, umbral >64) */
#define PAD_BTN_UP      (1u << 8)
#define PAD_BTN_DOWN    (1u << 9)
#define PAD_BTN_LEFT    (1u << 10)
#define PAD_BTN_RIGHT   (1u << 11)
#define PAD_BTN_PLUS    (1u << 12)  /* Start / + */
#define PAD_BTN_MINUS   (1u << 13)  /* Back / - */
#define PAD_BTN_HOME    (1u << 14)
#define PAD_BTN_CAPTURE (1u << 15)  /* Capture / Misc */
#define PAD_BTN_L3      (1u << 16)
#define PAD_BTN_R3      (1u << 17)

typedef struct {
    pad_kind_t kind;
    u16 vid, pid;
    u8 ep_in, ep_out;
    int connected;
    int iface;

    /* handshake / diagnostico */
    int hs_mode;        /* 0=none, 1=USB 64B, 2=USB 2B */
    int hs_ok;
    int hs_acks;
    int ack_count, nack_count;
    u8 last_ack_subcmd;
    int last_ack_ok;
    int hs_retries;

    u8 raw[64];
    int report_len;
    u8 last_rid;
    u32 report_count;
    u32 cnt_30, cnt_21, cnt_3f, cnt_other, err_count;
    u32 reconnects;
    int last_error;
    float report_rate;
    double last_report_ts;

    u32 buttons;
    float stick_lx, stick_ly;   /* -1..1, +Y arriba */
    float stick_rx, stick_ry;
    u16 raw_lx, raw_ly, raw_rx, raw_ry;
    int sticks_u12;             /* 1 = crudos 0..4095 (Switch) */
    float l2, r2;               /* 0..1 */
    int battery;                /* 0..8, -1 = no disponible */
    int charging;

    int has_imu;
    int imu_active;
    int simple_mode;
    int samples_count;          /* 3 en 0x30 completo */
    float accel[3];             /* g */
    float gyro[3];              /* dps, sin bias */
    s16 raw_accel[3];
    s16 raw_gyro[3];
    float samples[3][6];        /* ax,ay,az,gx,gy,gz por muestra */
    float gyro_bias[3];
    float imu_zero_time;
} pad_state_t;

void pad_init(void);
void pad_shutdown(void);
void pad_poll(void);
void pad_reconnect(void);
pad_state_t *pad_get(void);
const char *pad_kind_name(pad_kind_t k);

/* Log de eventos USB (ring buffer; idx 0 = mas reciente) */
void pad_log(const char *fmt, ...);
int pad_log_count(void);
const char *pad_log_line(int idx);

#endif
