#pragma once

#include <stdint.h>

void device_motion_begin();
// Poll at 50 Hz; true once per shake gesture, independently of sensor publishing.
bool device_motion_loop(uint32_t now);
// Fresh accel/gyro in the existing g, deg/s order; does not read the IMU again.
bool device_motion_read(float values[6], uint32_t now);
