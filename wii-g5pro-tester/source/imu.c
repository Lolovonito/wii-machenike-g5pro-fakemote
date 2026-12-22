#include <math.h>
#include <string.h>
#include "imu.h"

#define IMU_PI 3.14159265358979323846f
#define IMU_DEG2RAD (IMU_PI / 180.0f)
#define IMU_RAD2DEG (180.0f / IMU_PI)

void imu_orient_init(imu_orient_t *o, float kp, float ki)
{
    o->kp = kp;
    o->ki = ki;
    imu_orient_reset(o);
}

void imu_orient_reset(imu_orient_t *o)
{
    o->q[0] = 1.0f;
    o->q[1] = 0.0f;
    o->q[2] = 0.0f;
    o->q[3] = 0.0f;
    o->integral[0] = 0.0f;
    o->integral[1] = 0.0f;
    o->integral[2] = 0.0f;
}

void imu_orient_update(imu_orient_t *o,
                       float gx_dps, float gy_dps, float gz_dps,
                       float ax_g, float ay_g, float az_g,
                       float dt)
{
    float wx, wy, wz;
    float qw, qx, qy, qz;
    float nw, nx, ny, nz, n;
    float anorm;

    if (dt <= 0.0f)
        return;

    wx = gx_dps * IMU_DEG2RAD;
    wy = gy_dps * IMU_DEG2RAD;
    wz = gz_dps * IMU_DEG2RAD;
    qw = o->q[0];
    qx = o->q[1];
    qy = o->q[2];
    qz = o->q[3];

    anorm = sqrtf(ax_g * ax_g + ay_g * ay_g + az_g * az_g);
    if (anorm > 0.05f) {
        float ax = ax_g / anorm;
        float ay = ay_g / anorm;
        float az = az_g / anorm;
        float vx = 2.0f * (qx * qz - qw * qy);
        float vy = 2.0f * (qw * qx + qy * qz);
        float vz = qw * qw - qx * qx - qy * qy + qz * qz;
        float ex = ay * vz - az * vy;
        float ey = az * vx - ax * vz;
        float ez = ax * vy - ay * vx;
        float lim = 0.2f;
        float e[3] = { ex, ey, ez };
        int i;

        for (i = 0; i < 3; i++) {
            o->integral[i] += o->ki * e[i] * dt;
            if (o->integral[i] > lim)
                o->integral[i] = lim;
            else if (o->integral[i] < -lim)
                o->integral[i] = -lim;
        }
        wx += o->kp * ex + o->integral[0];
        wy += o->kp * ey + o->integral[1];
        wz += o->kp * ez + o->integral[2];
    }

    {
        float h = 0.5f * dt;
        nw = qw + h * (-qx * wx - qy * wy - qz * wz);
        nx = qx + h * (qw * wx + qy * wz - qz * wy);
        ny = qy + h * (qw * wy - qx * wz + qz * wx);
        nz = qz + h * (qw * wz + qx * wy - qy * wx);
        n = sqrtf(nw * nw + nx * nx + ny * ny + nz * nz);
        if (n > 0.0f) {
            o->q[0] = nw / n;
            o->q[1] = nx / n;
            o->q[2] = ny / n;
            o->q[3] = nz / n;
        }
    }
}

void imu_orient_matrix(const imu_orient_t *o, float m[3][3])
{
    float w = o->q[0], x = o->q[1], y = o->q[2], z = o->q[3];

    m[0][0] = 1.0f - 2.0f * (y * y + z * z);
    m[0][1] = 2.0f * (x * y - w * z);
    m[0][2] = 2.0f * (x * z + w * y);
    m[1][0] = 2.0f * (x * y + w * z);
    m[1][1] = 1.0f - 2.0f * (x * x + z * z);
    m[1][2] = 2.0f * (y * z - w * x);
    m[2][0] = 2.0f * (x * z - w * y);
    m[2][1] = 2.0f * (y * z + w * x);
    m[2][2] = 1.0f - 2.0f * (x * x + y * y);
}

void imu_orient_euler(const imu_orient_t *o, float *roll, float *pitch, float *yaw)
{
    float m[3][3];
    float r20, s;

    imu_orient_matrix(o, m);
    r20 = m[2][0];
    s = -r20;
    if (s > 1.0f) s = 1.0f;
    if (s < -1.0f) s = -1.0f;

    if (roll)
        *roll = atan2f(m[2][1], m[2][2]) * IMU_RAD2DEG;
    if (pitch)
        *pitch = asinf(s) * IMU_RAD2DEG;
    if (yaw)
        *yaw = atan2f(m[1][0], m[0][0]) * IMU_RAD2DEG;
}
