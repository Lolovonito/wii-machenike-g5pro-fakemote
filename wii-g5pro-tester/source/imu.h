#ifndef IMU_H
#define IMU_H

/* Filtro Mahony (sin magnetometro), portado de gyro-pc/gyro_core.py */
typedef struct {
    float q[4];        /* w, x, y, z */
    float integral[3];
    float kp;
    float ki;
} imu_orient_t;

void imu_orient_init(imu_orient_t *o, float kp, float ki);
void imu_orient_reset(imu_orient_t *o);
void imu_orient_update(imu_orient_t *o,
                       float gx_dps, float gy_dps, float gz_dps,
                       float ax_g, float ay_g, float az_g,
                       float dt);
void imu_orient_matrix(const imu_orient_t *o, float m[3][3]);
void imu_orient_euler(const imu_orient_t *o, float *roll, float *pitch, float *yaw);

#endif
